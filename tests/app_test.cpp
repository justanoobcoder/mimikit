#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "app/app_core.hpp"
#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "fakes.hpp"
#include "image/image_state.hpp"
#include "mimikit/image.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

constexpr WindowMetrics kMetrics = {.size = {.width = 100, .height = 80},
                                    .pixel_size = {.width = 100, .height = 80}};

enum class Broken : uint8_t { kNothing, kRenderer, kFonts, kPreferredRenderer };

struct Fixture {
  explicit Fixture(Broken broken = Broken::kNothing,
                   Prop<ColorScheme> scheme = ColorScheme::kSystem,
                   Prop<std::optional<Color>> accent = {},
                   Prop<std::optional<Color>> background = {}, TitleBarLabels title_bar = {},
                   Prop<std::optional<Color>> sidebar = {}, Prop<std::optional<Color>> text = {},
                   bool quit_with_last_window = true, Prop<float> zoom = 1) {
    auto fake_platform = std::make_unique<FakePlatform>(&log.events);
    auto thread = std::make_unique<RenderThread>(
      [this, broken](std::vector<Error>& late) -> std::expected<std::unique_ptr<Renderer>, Error> {
        if (broken == Broken::kRenderer) {
          return std::unexpected(Error{"no GPU"});
        }
        if (broken == Broken::kPreferredRenderer) {
          late.push_back({"another renderer"});
        }
        return std::make_unique<FakeRenderer>(&log, true);
      },
      // Short, so that a test can wait longer than the render thread does before it releases.
      std::chrono::milliseconds(1));
    platform = fake_platform.get();
    render_thread = thread.get();
    auto fonts = std::make_unique<CountingProvider>();
    fonts->broken = broken == Broken::kFonts;
    app = std::make_unique<AppCore>(
      std::move(fake_platform), std::move(thread), std::move(fonts),
      AppOptions{.id = "dev.mimikit.test",
                 .on_error = [this](const Error& error) { errors.push_back(error.message); },
                 .on_warning =
                   [this](const Error& warning) {
                     warnings.push_back(warning.message);
                     warned_on = std::this_thread::get_id();
                   },
                 .color_scheme = std::move(scheme),
                 .accent = std::move(accent),
                 .background = std::move(background),
                 .sidebar = std::move(sidebar),
                 .text = std::move(text),
                 .zoom = std::move(zoom),
                 .title_bar = std::move(title_bar),
                 .quit_with_last_window = quit_with_last_window});
  }

  void Open(const std::function<Element()>& build = [] { return Text("text"); }) const {
    app->OpenWindow({.title = "test", .min_size = {30, 20}}, build);
  }
  // Shows a window its first frame, so that the next change draws one.
  void Show(size_t window) const {
    platform->delegate(window).OnConfigure(kMetrics);
    platform->delegate(window).OnFrameDone();
  }
  // The frames drawn so far.
  size_t Frames() const {
    Finish(*render_thread);
    return log.sizes.size();
  }

  // Runs what waits and returns the background of the last frame, after which its window may
  // draw the next one.
  Color Background(size_t window) const {
    CHECK(app->Run() == EXIT_SUCCESS);
    Finish(*render_thread);
    platform->delegate(window).OnFrameDone();
    return log.backgrounds.back();
  }

  // Runs what is posted, waiting for the workers, until `done`.
  void RunUntil(const std::function<bool()>& done) const {
    while (!done()) {
      platform->WaitForTask();
      CHECK(app->Run() == EXIT_SUCCESS);
    }
  }

  // Spawns as App::Spawn does.
  template <typename Work, typename Done>
  void Spawn(Work work, Done done) const {
    app->Spawn(std::make_unique<detail::FunctionJob<Work, Done>>(std::move(work), std::move(done)));
  }

  DrawLog log;
  std::vector<std::string> errors;
  std::vector<std::string> warnings;
  std::thread::id warned_on;
  FakePlatform* platform = nullptr;
  RenderThread* render_thread = nullptr;
  std::unique_ptr<AppCore> app;
};

TEST_CASE("Run returns at once without a window") {
  Fixture f;
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.platform->runs == 0);
}

TEST_CASE("a window gets the app's id and its own title, and its content is drawn") {
  Fixture f;
  f.Open();
  REQUIRE(f.platform->windows().size() == 1);
  CHECK(f.platform->windows().front().app_id == "dev.mimikit.test");
  CHECK(f.platform->windows().front().title == "test");
  CHECK(f.platform->windows().front().limits.min_size == Size{30, 20});
  f.Show(0);
  CHECK(f.Frames() == 1);
  CHECK(f.errors.empty());
}

TEST_CASE("the title of a window follows a signal, without a frame, until the window closes") {
  Fixture f;
  const Signal<std::string> name{std::string("a")};
  int opened = 0;
  // An effect that opens a window does not follow its title.
  const Effect opener([&f, &opened, name] {
    ++opened;
    f.app->OpenWindow({.title = [name] { return name.get() + ".txt"; }},
                      [] { return Text("text"); });
  });
  CHECK(f.platform->windows().front().title == "a.txt");
  f.Show(0);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  const size_t frames = f.Frames();
  f.log.events.Take();
  name.set("b");
  CHECK(opened == 1);
  CHECK(f.log.events.Take() == std::vector<std::string>{"title b.txt"});
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.Frames() == frames);

  f.platform->delegate(0).OnCloseRequested();
  CHECK(f.app->Run() == EXIT_SUCCESS);
  // The last owner of the window is the render thread, whose events would come in between.
  Finish(*f.render_thread);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  f.log.events.Take();
  name.set("c");
  CHECK(f.log.events.Take().empty());
}

TEST_CASE("a warning of the renderer reaches the app on the UI thread, and is no failure") {
  Fixture f;
  f.Open();
  f.log.warnings = {{"no glyph"}, {"no picture"}};
  f.Show(0);
  CHECK(f.Frames() == 1);
  CHECK(f.warnings.empty());
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.warnings == std::vector<std::string>{"no glyph", "no picture"});
  CHECK(f.warned_on == std::this_thread::get_id());
  CHECK(f.errors.empty());
}

TEST_CASE("a warning from creating the renderer reaches the app, and is no failure") {
  Fixture f(Broken::kPreferredRenderer);
  f.Open();
  f.Show(0);
  Finish(*f.render_thread);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.warnings == std::vector<std::string>{"another renderer"});
  CHECK(f.errors.empty());
}

TEST_CASE("a click reaches the widget, and its effects run before the dispatch ends") {
  Fixture f;
  const Signal<int> clicks(0);
  f.Open([clicks] {
    return Button({.label = "text", .on_click = [clicks] { clicks.set(clicks.Peek() + 1); }});
  });
  f.Show(0);
  int seen = 0;
  const Effect watch([&seen, clicks] { seen = clicks.get(); });
  WindowDelegate& window = f.platform->delegate(0);
  const Point middle{.x = 50, .y = 40};
  window.OnPointer(
    {.action = PointerAction::kPress, .position = middle, .button = PointerButton::kPrimary});
  window.OnPointer(
    {.action = PointerAction::kRelease, .position = middle, .button = PointerButton::kPrimary});
  CHECK(seen == 1);
  window.OnFocusChange(true);
  window.OnKey({.key = Key::kEnter});
  CHECK(seen == 2);
}

TEST_CASE("a file dialog belongs to the window that was used last, and answers in a batch") {
  Fixture f;
  f.Open();
  f.Open();
  const auto show = [&f](FileDialogDone done) {
    f.app->ShowFileDialog({.save = true, .title = "Save", .name = "a"}, std::move(done));
  };
  show([](const FilesResult& /*result*/, std::optional<size_t> /*filter*/) {});
  CHECK(f.platform->file_dialogs[0].parent == nullptr);
  CHECK(f.platform->file_dialogs[0].options.save);
  CHECK(f.platform->file_dialogs[0].options.name == "a");

  f.platform->delegate(1).OnFocusChange(true);
  f.platform->delegate(1).OnFocusChange(false);
  const Signal<int> value(0);
  int runs = 0;
  const Effect effect([&runs, value] {
    static_cast<void>(value.get());
    ++runs;
  });
  show([value](const FilesResult& result, std::optional<size_t> /*filter*/) {
    REQUIRE(result);
    CHECK(*result == std::vector<std::string>{"/a"});
    value.set(1);
    value.set(2);
  });
  CHECK(f.platform->file_dialogs[1].parent == f.platform->window(1));
  f.Show(0);
  f.platform->delegate(0).OnPointer(
    {.action = PointerAction::kPress, .button = PointerButton::kPrimary});
  show([](const FilesResult& /*result*/, std::optional<size_t> /*filter*/) {});
  CHECK(f.platform->file_dialogs[2].parent == f.platform->window(0));
  f.platform->file_dialogs[1].done(std::vector<std::string>{"/a"}, std::nullopt);
  CHECK(runs == 2);

  f.platform->delegate(0).OnCloseRequested();
  CHECK(f.app->Run() == EXIT_SUCCESS);
  show([](const FilesResult& /*result*/, std::optional<size_t> /*filter*/) {});
  CHECK(f.platform->file_dialogs[3].parent == nullptr);
}

TEST_CASE("a link belongs to the window that was used last, and a failure is a warning") {
  Fixture f;
  f.Open();
  f.platform->delegate(0).OnFocusChange(true);
  f.app->OpenUrl("https://example.org", {});
  REQUIRE(f.platform->links.size() == 1);
  CHECK(f.platform->links[0].parent == f.platform->window(0));
  CHECK(f.platform->links[0].url == "https://example.org");
  f.platform->links[0].done({});
  CHECK(f.warnings.empty());
  SUBCASE("without a function to tell") {
    f.app->OpenUrl("a", {});
    f.platform->links[1].done(std::unexpected(Error{"no browser"}));
    CHECK(f.warnings == std::vector<std::string>{"no browser"});
  }
  SUBCASE("with one") {
    std::string told;
    f.app->OpenUrl("a", [&told](const std::expected<void, Error>& result) {
      told = result ? "opened" : result.error().message;
    });
    f.platform->links[1].done(std::unexpected(Error{"no browser"}));
    CHECK(told == "no browser");
    CHECK(f.warnings.empty());
  }
  CHECK(f.errors.empty());
}

TEST_CASE("a file is opened by a worker and handed over, and a failure is a warning") {
  Fixture f;
  f.Open();
  f.platform->delegate(0).OnFocusChange(true);
  const std::filesystem::path directory =
    std::filesystem::temp_directory_path() / ("mimikit-app-test-" + std::to_string(getpid()));
  std::filesystem::create_directory(directory);
  const std::string path = directory / "a.txt";
  std::ofstream(path) << "text";
  f.app->OpenPath(path, {});
  f.RunUntil([&f] { return !f.platform->links.empty(); });
  CHECK(f.platform->links[0].parent == f.platform->window(0));
  CHECK(f.platform->links[0].url == "file with text");
  for (const std::string& wrong : {directory.string(), path + "x", path + std::string("\0x", 2)}) {
    CAPTURE(wrong);
    std::string told;
    f.app->OpenPath(wrong, [&told](const std::expected<void, Error>& result) {
      told = result ? "opened" : result.error().message;
    });
    f.RunUntil([&told] { return !told.empty(); });
    CHECK(told.starts_with("cannot open the file: "));
  }
  f.app->OpenPath(path + "x", {});
  f.RunUntil([&f] { return !f.warnings.empty(); });
  CHECK(f.platform->links.size() == 1);
  CHECK(f.errors.empty());
  std::filesystem::remove_all(directory);
}

TEST_CASE("an app can keep a window open that the user closes, and close it itself") {
  const Fixture f;
  const Signal<bool> open(true);
  const Signal<bool> dirty(true);
  int asked = 0;
  f.app->OpenWindow({.open = open,
                     .on_close =
                       [&asked, dirty] {
                         ++asked;
                         return !dirty.Peek();
                       }},
                    [] { return Text("text"); });
  f.Show(0);
  f.platform->delegate(0).OnCloseRequested();
  f.app->Run();
  CHECK(asked == 1);
  CHECK(open.Peek());
  CHECK(f.platform->quits == 0);
  SUBCASE("once the user may") {
    dirty.set(false);
    f.platform->delegate(0).OnCloseRequested();
    // It closes already.
    f.platform->delegate(0).OnCloseRequested();
    CHECK(asked == 2);
  }
  SUBCASE("by its signal, without being asked") {
    open.set(false);
    CHECK(asked == 1);
  }
  f.app->Run();
  CHECK_FALSE(open.Peek());
  CHECK(f.platform->quits == 1);
  open.set(true);  // Opens nothing, and finds no window.
  open.set(false);
}

TEST_CASE("a window is fullscreen as its signal says, which follows the window system") {
  Fixture f;
  const Signal<bool> fullscreen(false);
  std::vector<bool> seen;
  f.app->OpenWindow({.fullscreen = fullscreen}, [] { return Text("text"); });
  const Effect watch([&seen, fullscreen] { seen.push_back(fullscreen.get()); });
  const auto requests = [&f] {
    std::vector<std::string> taken = f.log.events.Take();
    std::erase_if(taken, [](const std::string& event) { return !event.contains("fullscreen"); });
    return taken;
  };
  using Requests = std::vector<std::string>;
  CHECK_FALSE(f.platform->windows()[0].fullscreen);
  f.Show(0);
  CHECK(requests().empty());

  WindowDelegate& system = f.platform->delegate(0);
  fullscreen.set(true);
  CHECK(requests() == Requests{"fullscreen"});
  SUBCASE("granted, then left by the app") {
    system.OnFullscreen(true);
    fullscreen.set(false);
    system.OnFullscreen(false);
    CHECK(requests() == Requests{"no fullscreen"});
    CHECK(seen == std::vector{false, true, false});
  }
  SUBCASE("refused, without asking again") {
    system.OnFullscreen(false);
    CHECK(requests().empty());
    CHECK(seen == std::vector{false, true, false});
  }
  SUBCASE("ended and started by the window system") {
    system.OnFullscreen(true);
    system.OnFullscreen(false);
    system.OnFullscreen(true);
    CHECK(requests().empty());
    CHECK(seen == std::vector{false, true, false, true});
  }
  SUBCASE("a change back in the same update asks for nothing") {
    {
      const Batch batch;
      fullscreen.set(false);
      fullscreen.set(true);
    }
    CHECK(requests().empty());
  }
}

TEST_CASE("a window is maximized as its signal says, which follows the window system") {
  Fixture f;
  const Signal<bool> maximized(true);
  f.app->OpenWindow({.maximized = maximized}, [] { return Text("text"); });
  const auto requests = [&f] {
    std::vector<std::string> taken = f.log.events.Take();
    std::erase_if(taken, [](const std::string& event) { return !event.contains("maximized"); });
    return taken;
  };
  using Requests = std::vector<std::string>;
  CHECK(f.platform->windows()[0].maximized);
  f.Show(0);
  CHECK(requests().empty());

  WindowDelegate& system = f.platform->delegate(0);
  system.OnMaximized(false);
  CHECK_FALSE(maximized.Peek());
  system.OnMaximized(true);
  CHECK(maximized.Peek());
  CHECK(requests().empty());
  maximized.set(false);
  CHECK(requests() == Requests{"not maximized"});
  maximized.set(true);
  CHECK(requests() == Requests{"maximized"});
  system.OnMaximized(false);  // It refuses.
  CHECK_FALSE(maximized.Peek());
  CHECK(requests().empty());
}

TEST_CASE("a window hides a pointer that rests only if its options say so") {
  for (const bool hide : {false, true}) {
    CAPTURE(hide);
    Fixture f;
    f.app->OpenWindow({.fullscreen = Signal<bool>(true), .hide_idle_pointer = hide},
                      [] { return Text("text"); });
    f.Show(0);
    f.platform->timers.clear();
    f.platform->delegate(0).OnPointer({.action = PointerAction::kMove, .position = {1, 1}});
    CHECK(f.platform->timers.size() == (hide ? 1 : 0));
  }
}

TEST_CASE("a window can open fullscreen, and its signal does nothing once it is closed") {
  Fixture f;
  const Signal<bool> fullscreen(true);
  const Signal<bool> open(true);
  f.app->OpenWindow({.open = open, .fullscreen = fullscreen}, [] { return Text("text"); });
  CHECK(f.platform->windows()[0].fullscreen);
  // Such as an app that leaves it when the window closes.
  const Effect leave([open, fullscreen] {
    if (!open.get()) {
      fullscreen.set(false);
    }
  });
  open.set(false);
  f.app->Run();
  fullscreen.set(true);
  CHECK(f.errors.empty());
}

TEST_CASE("a window that cannot be shown any more, or never could, is not open") {
  Fixture f;
  const Signal<bool> open(true);
  f.platform->fail_create = true;
  f.app->OpenWindow({.open = open, .on_close = [] { return false; }}, [] { return Text("text"); });
  CHECK_FALSE(open.Peek());
  CHECK(f.errors.size() == 1);
}

TEST_CASE("an app that is asked to close a window sees what an input method was composing") {
  const Fixture f;
  const Signal<std::string> value{std::string()};
  std::string seen;
  bool dirty = false;
  const Effect track([&dirty, value] { dirty = !value.get().empty(); });
  f.app->OpenWindow({.on_close =
                       [&seen, &dirty, value] {
                         seen = value.Peek();
                         return !dirty;
                       }},
                    [value] { return TextField({.value = value}); });
  f.Show(0);
  WindowDelegate& window = f.platform->delegate(0);
  window.OnFocusChange(true);
  window.OnKey({.key = Key::kTab});
  window.OnTextInput({.preedit = "vi\u1ec7t"});
  window.OnCloseRequested();
  CHECK(seen == "vi\u1ec7t");
  CHECK(dirty);
  f.app->Run();
  CHECK(f.platform->quits == 0);
}

TEST_CASE("the shape a widget wants for the pointer reaches its window") {
  Log log;
  const Fixture f;
  f.Open([&log] {
    auto widget = std::make_unique<Control>(&log, "text");
    widget->shape = CursorShape::kText;
    return Element(std::move(widget));
  });
  f.Show(0);
  f.platform->delegate().OnPointer({.position = {.x = 5, .y = 5}});
  CHECK(f.platform->cursors() == std::vector{CursorShape::kText});
}

// A field that asks for whatever it is told to by key, and records what it gets.
class FakeField : public Control, public TextInputClient {
 public:
  explicit FakeField(Log* log) : Control(log, "field"), log_(log) {}

  TextInputClient* text_input() override { return this; }
  bool OnKey(const KeyEvent& event) override {
    if (event.key == Key::kC) {
      SetClipboard(ClipboardKind::kClipboard, "copied");
    } else if (event.key == Key::kV) {
      RequestPaste(ClipboardKind::kClipboard);
    } else {
      TextInputChanged(TextChangeCause::kOther);
    }
    return true;
  }
  void OnTextInput(const TextInputEdit& edit) override { log_->push_back("edit " + edit.commit); }
  void OnTextInputLost() override { log_->emplace_back("lost"); }
  void OnPaste(std::string_view text) override { log_->push_back("got " + std::string(text)); }

  const std::string& text() const override { return text_; }
  TextSelection selection() const override { return {}; }
  Rect GetCaretRect() const override { return {}; }
  bool password() const override { return false; }
  bool multiline() const override { return false; }

 private:
  Log* log_;
  std::string text_;
};

TEST_CASE("a text field reaches its window, and what the window sends reaches the field") {
  Log log;
  Fixture f;
  f.Open([&log] {
    return Column({}, Element(std::make_unique<FakeField>(&log)),
                  Element(std::make_unique<Control>(&log, "other")));
  });
  f.Show(0);
  f.log.events.Take();
  WindowDelegate& window = f.platform->delegate(0);
  window.OnTextInput({.commit = "nobody"});
  window.OnKey({.key = Key::kTab});
  window.OnKey({.key = Key::kC});
  window.OnKey({.key = Key::kV});
  window.OnKey({.key = Key::kLeft});
  CHECK(f.log.events.Take() == Log{"text input", "copy copied", "paste", "text changed"});
  log.clear();
  window.OnTextInput({.commit = "a"});
  window.OnPaste("b");
  window.OnTextInputLost();
  CHECK(log == Log{"edit a", "got b", "lost"});
  // The answer comes after the focus has moved on.
  window.OnKey({.key = Key::kV});
  window.OnKey({.key = Key::kTab});
  CHECK(f.log.events.Take() == Log{"paste", "no text input"});
  log.clear();
  window.OnPaste("late");
  CHECK(log.empty());
}

TEST_CASE("assistive technology reads and uses a window, and hears of its changes") {
  Fixture f;
  const Signal<std::string> label("one");
  f.Open([label] { return Button({.label = label, .on_click = [label] { label.set("two"); }}); });
  const auto& window = static_cast<const FakePlatformWindow&>(*f.platform->window(0));
  REQUIRE(window.accessible != nullptr);
  CHECK(window.accessible_changes == 0);
  f.Show(0);
  CHECK(window.accessible_changes == 1);
  f.platform->delegate(0).OnFocusChange(true);
  CHECK(window.accessible_changes == 2);
  const AccessibleTree tree = window.accessible->GetAccessibleTree();
  CHECK(tree.active);
  REQUIRE(tree.nodes.size() == 2);
  CHECK(window.accessible->Perform(tree.nodes[1].id, {}));
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(window.accessible_changes == 3);
  CHECK(window.accessible->GetAccessibleTree().nodes[1].name == "two");
}

TEST_CASE("a popup that assistive technology opens is a window of its own to it") {
  Fixture f;
  f.Open([] { return Select({.items = std::vector<std::string>{"a", "b"}}); });
  f.Show(0);
  AccessibleSource& source = *static_cast<FakePlatformWindow&>(*f.platform->window(0)).accessible;
  const AccessibleId select = source.GetAccessibleTree().nodes[1].id;
  CHECK(source.Perform(select, {}));
  REQUIRE(f.platform->popups.size() == 1);
  f.Show(1);
  const auto& popup = static_cast<const FakePlatformWindow&>(*f.platform->window(1));
  REQUIRE(popup.accessible != nullptr);
  CHECK(popup.accessible->GetAccessibleTree().nodes[1].role == Role::kList);
  CHECK(popup.accessible_changes == 1);
  f.platform->delegate(1).OnFocusChange(true);
  CHECK(popup.accessible_changes == 2);
  CHECK(source.GetAccessibleTree().nodes[1].states.expanded);
  // The window system closes it, as where no input asked for it.
  f.platform->delegate(1).OnCloseRequested();
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(!source.GetAccessibleTree().nodes[1].states.expanded);
  CHECK(f.errors.empty());
}

TEST_CASE("a window does not open smaller than its smallest size") {
  const Fixture f;
  f.app->OpenWindow({.size = {100, 500}, .min_size = {300, 200}}, [] { return Text("a"); });
  CHECK(f.platform->windows().front().size == Size{300, 500});
}

TEST_CASE("a window that is not resizable has its size as the only one") {
  const Fixture f;
  f.app->OpenWindow({.size = {100, 500}, .min_size = {300, 200}, .resizable = false},
                    [] { return Text("a"); });
  const WindowLimits& limits = f.platform->windows().front().limits;
  CHECK(limits.min_size == Size{300, 500});
  CHECK(limits.fixed);
  f.app->OpenWindow({.size = {}, .resizable = false}, [] { return Text("a"); });
  CHECK(f.platform->windows().back().limits.min_size == Size{1, 1});
}

TEST_CASE("Run ends when the last window has closed") {
  Fixture f;
  f.Open();
  f.Open();
  f.platform->delegate(0).OnCloseRequested();
  f.platform->delegate(0).OnCloseRequested();
  // The window is not destroyed inside its own callback.
  CHECK(f.log.events.Take().empty());
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.platform->quits == 0);

  f.platform->delegate(1).OnCloseRequested();
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.platform->quits == 1);
  // Nothing is left to run.
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.platform->runs == 2);
}

TEST_CASE("a change asks for a frame in a later task") {
  Fixture f;
  const Signal<std::string> text("one");
  f.Open([text] { return Text(text); });
  f.Show(0);
  text.set("two");
  CHECK(f.Frames() == 1);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.Frames() == 2);
}

TEST_CASE("a signal shared by two windows redraws both") {
  Fixture f;
  const Signal<std::string> text("one");
  f.Open([text] { return Text(text); });
  f.Open([text] { return Text(text); });
  f.Show(0);
  f.Show(1);
  f.app->Post([text] { text.set("two"); });
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.Frames() == 4);
}

// The widgets hold bitmaps, whose textures are only freed when the renderer releases after them.
TEST_CASE("the renderer is asked to release after the widgets of a closed window are gone") {
  Fixture f;
  f.Open();
  f.Open([&f] {
    // Stands for a bitmap. Slow, so that the render thread is idle before it is gone.
    const std::shared_ptr<void> held(nullptr, [&f](void*) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      f.log.widgets_gone = true;
    });
    return Button({.label = "text", .on_click = [held] {}});
  });
  f.platform->delegate(1).OnCloseRequested();
  CHECK(f.app->Run() == EXIT_SUCCESS);
  REQUIRE(f.log.widgets_gone);
  for (int i = 0; i < 500 && !f.log.released_after_widgets; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  CHECK(f.log.released_after_widgets);
}

TEST_CASE("a change to a window that has closed is harmless") {
  Fixture f;
  const Signal<std::string> text("one");
  f.Open([text] { return Text(text); });
  f.Open();
  f.Show(0);
  // Closing would drop the first frame if it still waited.
  REQUIRE(f.Frames() == 1);
  f.platform->delegate(0).OnCloseRequested();
  text.set("two");
  CHECK(f.app->Run() == EXIT_SUCCESS);
  text.set("three");
  CHECK(f.Frames() == 1);
}

TEST_CASE("a posted task is one batch, whose effects run before the next task") {
  Fixture f;
  f.Open();
  const Signal<int> value(0);
  std::vector<int> seen;
  const Effect effect([&seen, value] { seen.push_back(value.get()); });
  std::vector<int> between;
  f.app->Post([&seen, value] {
    value.set(1);
    value.set(2);
    CHECK(seen == std::vector{0});
  });
  f.app->Post([&] { between = seen; });
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(between == std::vector{0, 2});
}

TEST_CASE("a task after a delay is one batch, and can be cancelled until it runs") {
  Fixture fixture;
  const Signal<int> first{0};
  const Signal<int> second{0};
  std::vector<int> sums;
  const Effect effect([&] { sums.push_back(first.get() + second.get()); });
  const auto held = std::make_shared<int>(0);
  Timer timer;
  timer.Cancel();  // Of no task.
  const auto before = std::chrono::steady_clock::now();
  timer = fixture.app->PostAfter(std::chrono::seconds(2), [&, held] {
    timer.Cancel();  // Too late.
    first.set(1);
    second.set(2);
  });
  REQUIRE(fixture.platform->timers.size() == 1);
  CHECK(fixture.platform->timers[0].first >= before + std::chrono::seconds(2));
  CHECK(held.use_count() == 2);

  SUBCASE("it runs, once the Timer is dropped too") {
    const Timer copy = std::exchange(timer, Timer());
    fixture.platform->timers[0].second();
    CHECK(sums == std::vector<int>{0, 3});
    copy.Cancel();
  }
  SUBCASE("cancelled, its task is destroyed at once") {
    timer.Cancel();
    CHECK(held.use_count() == 1);
    fixture.platform->timers[0].second();
    CHECK(sums == std::vector<int>{0});
  }
  SUBCASE("the longest delay is far away") {
    fixture.app->PostAfter(std::chrono::milliseconds::max(), [] {});
    CHECK(fixture.platform->timers[1].first > before + std::chrono::hours(24));
  }
  SUBCASE("it is gone with the app") {
    fixture.app.reset();
    CHECK(held.use_count() == 1);
    timer.Cancel();
  }
}

TEST_CASE("build runs at once, in a batch, and subscribes nothing") {
  Fixture f;
  const Signal<bool> open(false);
  const Signal<int> read(0);
  int runs = 0;
  int builds = 0;
  int followed = 0;
  const Effect follower([&followed, read] { followed = read.get(); });
  const Effect opener([&, open] {
    ++runs;
    if (open.get()) {
      f.Open([&, read] {
        ++builds;
        const int before = read.get();
        read.set(before + 1);
        CHECK(followed == before);
        return Text("new");
      });
    }
  });
  open.set(true);
  CHECK(builds == 1);
  CHECK(followed == 1);
  CHECK(runs == 2);
  CHECK(f.platform->windows().size() == 1);
  read.set(5);
  CHECK(runs == 2);
}

TEST_CASE("a window can be opened from a posted task") {
  Fixture f;
  f.Open();
  f.app->Post([&f] { f.Open(); });
  CHECK(f.app->Run() == EXIT_SUCCESS);
  REQUIRE(f.platform->windows().size() == 2);
  f.Show(1);
  CHECK(f.Frames() == 1);
}

TEST_CASE("a window that cannot be created is reported") {
  Fixture f;
  f.platform->fail_create = true;
  f.Open();
  CHECK(f.errors == std::vector<std::string>{"no window"});
  CHECK(f.app->Run() == EXIT_FAILURE);
}

TEST_CASE("a lost connection is reported") {
  Fixture f;
  f.Open();
  f.platform->lose_connection = true;
  CHECK(f.app->Run() == EXIT_FAILURE);
  CHECK(f.errors == std::vector<std::string>{"connection lost"});
}

TEST_CASE("a renderer that cannot start closes each window with a report") {
  Fixture f(Broken::kRenderer);
  f.Open();
  f.Open();
  Finish(*f.render_thread);
  CHECK(f.app->Run() == EXIT_FAILURE);
  CHECK(f.errors == std::vector<std::string>{"no GPU", "no GPU"});
  CHECK(f.platform->quits == 1);
}

TEST_CASE("a window that fails to draw twice is reported once") {
  Fixture f;
  f.Open();
  f.log.fail = true;
  f.platform->delegate().OnConfigure(kMetrics);
  f.platform->delegate().OnFrameDone();
  f.platform->delegate().OnConfigure(kMetrics);
  Finish(*f.render_thread);
  CHECK(f.app->Run() == EXIT_FAILURE);
  CHECK(f.errors == std::vector<std::string>{"draw failed"});
}

TEST_CASE("text without a font is reported, and the window stays") {
  Fixture f(Broken::kFonts);
  f.Open();
  f.platform->delegate().OnConfigure(kMetrics);
  CHECK(f.errors == std::vector<std::string>{"no fonts"});
  CHECK(f.app->Run() == EXIT_FAILURE);
  CHECK(f.platform->quits == 0);
}

TEST_CASE("Run can go on without a window until Quit") {
  Fixture f(Broken::kNothing, ColorScheme::kSystem, {}, {}, {}, {}, {}, false);
  bool ran = false;
  f.app->Post([&ran] { ran = true; });
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(ran);
  f.Open();
  f.platform->delegate().OnCloseRequested();
  CHECK(f.app->Run() == EXIT_SUCCESS);
  Finish(*f.render_thread);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  // Gone while the app is still there, and nothing has ended the platform's Run.
  CHECK(std::ranges::contains(f.log.events.Take(), "window"));
  CHECK(f.platform->quits == 0);
  f.app->Quit();
  const int runs = f.platform->runs;
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.platform->runs == runs);
}

TEST_CASE("an app copies through the window that was used last") {
  Fixture f;
  f.app->SetClipboard("nowhere");
  f.Open();
  f.Open();
  f.Show(0);
  f.platform->delegate(0).OnFocusChange(true);
  f.log.events.Take();
  f.app->SetClipboard("text");
  CHECK(f.log.events.Take() == std::vector<std::string>{"copy text"});
}

TEST_CASE("Quit ends Run and leaves the windows open") {
  Fixture f;
  f.Open();
  f.app->Post([&f] { f.app->Quit(); });
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.platform->quits == 1);
  f.Show(0);
  CHECK(f.Frames() == 1);
}

TEST_CASE("a held button is let go of when Run ends, before the app is destroyed") {
  Fixture f;
  const Signal<bool> pressed(false);
  f.Open([pressed] { return Button({.label = "text", .pressed = pressed}); });
  f.Show(0);
  std::vector<bool> told;
  const Effect follow([&told, pressed] { told.push_back(pressed.get()); });
  WindowDelegate& window = f.platform->delegate(0);
  const auto send = [&window](PointerAction action) {
    window.OnPointer(
      {.action = action, .position = {.x = 50, .y = 40}, .button = PointerButton::kPrimary});
  };
  send(PointerAction::kPress);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  REQUIRE(pressed.Peek());
  SUBCASE("while it is held") {
    f.app->Post([&f] { f.app->Quit(); });
  }
  SUBCASE("released in the same turn of the loop") {
    f.app->Post([&f, &send] {
      f.app->Quit();
      send(PointerAction::kRelease);
    });
  }
  SUBCASE("the connection is lost") { f.platform->lose_connection = true; }
  static_cast<void>(f.app->Run());
  CHECK(told == std::vector{false, true, false});
}

TEST_CASE("Run goes on when a window is opened just after the last one closed") {
  Fixture f;
  f.Open();
  bool ran = false;
  f.app->Post([&f, &ran] {
    f.platform->delegate().OnCloseRequested();
    // Runs after the task that closes the window, in the same turn of the loop.
    f.app->Post([&f, &ran] {
      f.Open();
      f.app->Post([&ran] { ran = true; });
    });
  });
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.platform->windows().size() == 2);
  CHECK(ran);
}

TEST_CASE("Quit before Run holds for the next Run only, also without a window") {
  Fixture f;
  bool ran = false;
  f.app->Post([&ran] { ran = true; });
  f.app->Quit();
  SUBCASE("with a window") {
    f.Open();
    CHECK(f.app->Run() == EXIT_SUCCESS);
    CHECK_FALSE(ran);
  }
  SUBCASE("without one") {
    CHECK(f.app->Run() == EXIT_SUCCESS);
    f.Open();
  }
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(ran);
}

TEST_CASE("tasks posted by another thread run on the UI thread, in order") {
  Fixture f;
  f.Open();
  std::vector<int> order;
  const std::thread::id ui = std::this_thread::get_id();
  std::thread worker([&] {
    for (int i = 0; i < 100; ++i) {
      f.app->Post([&order, ui, i] {
        CHECK(std::this_thread::get_id() == ui);
        order.push_back(i);
      });
    }
  });
  while (order.size() < 100) {
    CHECK(f.app->Run() == EXIT_SUCCESS);
  }
  worker.join();
  CHECK(order.front() == 0);
  CHECK(order.back() == 99);
}

TEST_CASE("destroying the app closes its windows, the platform's last") {
  Fixture f;
  const Signal<std::string> text("one");
  f.Open([text] { return Text(text); });
  f.Show(0);
  CHECK(f.Frames() == 1);
  f.log.events.Take();
  // A task that was never run, and a frame that was asked for.
  text.set("two");
  f.app.reset();
  CHECK(f.log.events.Take() == std::vector<std::string>{"delegate", "target", "window"});
  text.set("three");
}

TEST_CASE("the windows and App::dark follow the system's color scheme") {
  const Fixture f;
  std::vector<bool> seen;
  const Effect watch([&seen, dark = f.app->dark()] { seen.push_back(dark.get()); });
  f.Open();
  f.Open();
  f.Show(0);
  f.Show(1);
  CHECK(f.Background(0) == kLightTheme.background);
  REQUIRE(f.platform->settings);
  const size_t frames = f.Frames();

  f.platform->settings({.dark = true});
  CHECK(f.Background(0) == kDarkTheme.background);
  CHECK(f.Frames() == frames + 2);
  CHECK(f.log.backgrounds.at(frames) == kDarkTheme.background);
  // The same answer again draws nothing.
  f.platform->delegate(1).OnFrameDone();
  f.platform->settings({.dark = true});
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.Frames() == frames + 2);
  CHECK(seen == std::vector{false, true});
}

TEST_CASE("the windows and App::reduced_motion are told of a choice for less motion") {
  for (const bool reduced : {false, true}) {
    CAPTURE(reduced);
    const Fixture f;
    const Computed<bool> asked = f.app->reduced_motion();
    const Signal<bool> on(false);
    f.Open([on] { return Switch({.on = on}); });
    f.Show(0);
    f.platform->settings({.reduced_motion = reduced});
    CHECK(asked.Peek() == reduced);
    const size_t frames = f.Frames();
    on.set(true);
    CHECK(f.app->Run() == EXIT_SUCCESS);
    f.platform->delegate(0).OnFrameDone();
    // More than one while the knob is on its way.
    CHECK((f.Frames() - frames == 1) == reduced);
  }
}

TEST_CASE("a window opened after the system turned dark is dark") {
  const Fixture f;
  f.platform->settings({.dark = true});
  f.Open();
  f.Show(0);
  CHECK(f.Background(0) == kDarkTheme.background);
}

TEST_CASE("a forced color scheme ignores the system") {
  for (const bool dark : {false, true}) {
    const Fixture f(Broken::kNothing, dark ? ColorScheme::kDark : ColorScheme::kLight);
    const Color expected = dark ? kDarkTheme.background : kLightTheme.background;
    f.Open();
    f.Show(0);
    CHECK(f.Background(0) == expected);
    f.platform->settings({.dark = !dark});
    CHECK(f.Background(0) == expected);
    CHECK(f.Frames() == 1);
    CHECK(f.app->dark().Peek() == dark);
  }
}

TEST_CASE("a background of the app is followed, in place of that of the scheme") {
  const Color black{};
  const Signal<std::optional<Color>> background(black);
  const Fixture f(Broken::kNothing, ColorScheme::kDark, Color{.red = 1}, background);
  f.Open();
  f.Show(0);
  CHECK(f.Background(0) == black);
  background.set(std::nullopt);
  CHECK(f.Background(0) == kDarkTheme.background);
}

TEST_CASE("a sidebar and a text of the app are followed, in place of those of the scheme") {
  const Color green{.green = 1};
  const Color blue{.blue = 1};
  const Signal<std::optional<Color>> sidebar(green);
  const Signal<std::optional<Color>> text(blue);
  const Fixture f(Broken::kNothing, ColorScheme::kDark, {}, {}, {}, sidebar, text);
  const Signal<ThemeColor> shown(ThemeColor::kSidebar);
  f.Open([shown] { return Box({.fill = shown}, Text("")); });
  f.Show(0);
  CHECK(f.Background(0) == kDarkTheme.background);
  CHECK(f.log.fills.back() == green);
  sidebar.set(std::nullopt);
  CHECK(f.Background(0) == kDarkTheme.background);
  CHECK(f.log.fills.back() == kDarkTheme.sidebar);
  shown.set(ThemeColor::kText);
  CHECK(f.Background(0) == kDarkTheme.background);
  CHECK(f.log.fills.back() == blue);
  text.set(std::nullopt);
  CHECK(f.Background(0) == kDarkTheme.background);
  CHECK(f.log.fills.back() == kDarkTheme.text);
}

TEST_CASE("a window runs its shortcuts") {
  const Fixture f;
  int pressed = 0;
  f.app->OpenWindow(
    {.title = "test", .shortcuts = {{.keys = {.key = "/"}, .on_press = [&pressed] { ++pressed; }}}},
    [] { return Text("text"); });
  f.Show(0);
  f.platform->delegate(0).OnKey({.text = "/", .symbol = "/"});
  CHECK(pressed == 1);
}

TEST_CASE("an accent of the app is followed, in both color schemes") {
  const Signal<ColorScheme> scheme(ColorScheme::kLight);
  const Signal<std::optional<Color>> accent(Color{.red = 1});
  const Fixture f(Broken::kNothing, scheme, accent);
  f.Open([] { return Box({.fill = ThemeColor::kAccent}, Text("")); });
  f.Show(0);
  CHECK(f.Background(0) == kLightTheme.background);
  CHECK(f.log.fills.back() == Color{.red = 1});
  accent.set(Color{.green = 1});
  CHECK(f.Background(0) == kLightTheme.background);
  CHECK(f.log.fills.back() == Color{.green = 1});
  scheme.set(ColorScheme::kDark);
  CHECK(f.Background(0) == kDarkTheme.background);
  CHECK(f.log.fills.back() == Color{.green = 1});
  accent.set(std::nullopt);
  CHECK(f.Background(0) == kDarkTheme.background);
  CHECK(f.log.fills.back() == kDarkTheme.accent);
}

TEST_CASE("a color scheme that the app changes is followed") {
  const Signal<ColorScheme> scheme(ColorScheme::kLight);
  const Fixture f(Broken::kNothing, scheme);
  f.platform->settings({.dark = true});
  f.Open();
  f.Show(0);
  CHECK(f.Background(0) == kLightTheme.background);
  scheme.set(ColorScheme::kDark);
  CHECK(f.Background(0) == kDarkTheme.background);
  scheme.set(ColorScheme::kLight);
  CHECK(f.Background(0) == kLightTheme.background);
  scheme.set(ColorScheme::kSystem);
  CHECK(f.Background(0) == kDarkTheme.background);
}

// An app with one window that holds a Select, whose popup, once opened, is window 1.
struct PopupFixture : Fixture {
  explicit PopupFixture(Prop<float> zoom = 1)
      : Fixture(Broken::kNothing, ColorScheme::kSystem, {}, {}, {}, {}, {}, true, std::move(zoom)) {
    Open([this] {
      return Column({.align = Align::kStart},
                    Select({.items = std::vector<std::string>{"a", "b"}, .selected = selected}),
                    Button({.label = "text", .on_click = [this] { ++clicks; }}));
    });
    Show(0);
    platform->delegate(0).OnFocusChange(true);
    platform->delegate(0).OnKey({.key = Key::kTab});
  }

  void Type(Key key) const { platform->delegate(0).OnKey({.key = key}); }
  void Run() const { CHECK(app->Run() == EXIT_SUCCESS); }
  // Runs what waits until the closed popup is gone: its last owner is the render thread.
  void Settle() const {
    Run();
    Finish(*render_thread);
    Run();
  }

  Signal<int> selected{0};
  int clicks = 0;
};

TEST_CASE("the popup of a Select is a window that gets the keys, and its choice closes it") {
  PopupFixture f;
  f.Type(Key::kEnter);
  REQUIRE(f.platform->popups.size() == 1);
  CHECK(f.platform->popups[0].anchor.width > 0);
  f.Show(1);
  REQUIRE(f.Frames() == 2);
  CHECK(f.log.backgrounds.back().alpha == 0);
  // As from a window system that leaves the focus where it is.
  f.Type(Key::kDown);
  f.Type(Key::kEnter);
  CHECK(f.selected.Peek() == 1);
  f.Settle();
  f.Type(Key::kUp);
  CHECK(f.selected.Peek() == 0);
  f.Type(Key::kEnter);
  CHECK(f.platform->popups.size() == 2);
}

TEST_CASE("a press in its window closes a popup and does nothing else") {
  PopupFixture f;
  f.Type(Key::kEnter);
  f.Show(1);
  WindowDelegate& window = f.platform->delegate(0);
  const auto click = [&window] {
    const Point button{.x = 10, .y = 45};
    window.OnPointer({.position = button});
    window.OnPointer(
      {.action = PointerAction::kPress, .position = button, .button = PointerButton::kPrimary});
    window.OnPointer(
      {.action = PointerAction::kRelease, .position = button, .button = PointerButton::kPrimary});
  };
  click();
  CHECK(f.clicks == 0);
  f.Settle();
  click();
  CHECK(f.clicks == 1);
}

TEST_CASE("a click on a MenuButton closes its open menu and does not open it again") {
  PopupFixture f;
  f.Open([] {
    return Column({.align = Align::kStart},
                  MenuButton({.label = "File",
                              .items = [] { return std::vector<MenuItem>{{.label = "Open"}}; }}));
  });
  f.Show(1);
  WindowDelegate& window = f.platform->delegate(1);
  const auto click = [&window] {
    const Point button{.x = 10, .y = 10};
    window.OnPointer({.position = button});
    window.OnPointer(
      {.action = PointerAction::kPress, .position = button, .button = PointerButton::kPrimary});
    window.OnPointer(
      {.action = PointerAction::kRelease, .position = button, .button = PointerButton::kPrimary});
  };
  click();
  REQUIRE(f.platform->popups.size() == 1);
  f.Show(2);
  click();
  f.Settle();
  CHECK(f.platform->popups.size() == 1);
  click();
  CHECK(f.platform->popups.size() == 2);
}

TEST_CASE("a window knows where the pointer went while it had a popup") {
  PopupFixture f;
  f.Open([&f] {
    return Column({.align = Align::kStart},
                  Select({.items = std::vector<std::string>{"a", "b"}, .selected = f.selected}),
                  TextField({.value = Signal<std::string>(std::string())}));
  });
  f.Show(1);
  WindowDelegate& window = f.platform->delegate(1);
  window.OnFocusChange(true);
  window.OnKey({.key = Key::kTab});
  window.OnKey({.key = Key::kEnter});
  REQUIRE(f.platform->popups.size() == 1);
  f.Show(2);
  window.OnPointer({.position = {.x = 10, .y = 45}});  // On the field.
  f.Settle();
  window.OnFrameDone();
  CHECK(f.platform->cursors().empty());
  window.OnKey({.key = Key::kEscape});
  f.Settle();
  window.OnFrameDone();
  CHECK(f.platform->cursors() == std::vector{CursorShape::kText});
}

TEST_CASE("the wheel scrolls a window with a popup, which follows what opened it") {
  PopupFixture f;
  // A window of 200 by 100 with more below the Select, so that it scrolls.
  f.Open([&f] {
    return Scroll(
      Column({.align = Align::kStart}, Text("above"),
             Select({.items = std::vector<std::string>{"a", "b"}, .selected = f.selected}),
             Column({.padding = 200}, Text("below"))));
  });
  f.Show(1);
  f.platform->delegate(1).OnFocusChange(true);
  f.platform->delegate(1).OnKey({.key = Key::kTab});
  f.platform->delegate(1).OnKey({.key = Key::kEnter});
  REQUIRE(f.platform->popups.size() == 1);
  f.Show(2);
  f.Run();
  Finish(*f.render_thread);
  f.platform->delegate(1).OnFrameDone();
  f.platform->delegate(2).OnFrameDone();
  f.log.events.Take();

  f.platform->delegate(1).OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 5}});
  f.Run();
  Finish(*f.render_thread);
  const int y = static_cast<int>(f.platform->popups[0].anchor.y) - 5;
  std::vector<std::string> events = f.log.events.Take();
  std::erase(events, "target");  // Of Finish.
  CHECK(events == std::vector<std::string>{"reposition " + std::to_string(y)});
  f.platform->delegate(1).OnFrameDone();

  // The window system configures the popup anew, which takes a frame even without a change.
  const size_t frames = f.Frames();
  f.platform->delegate(2).OnConfigure(kMetrics);
  CHECK(f.Frames() == frames + 1);
}

TEST_CASE("a popup closes when it loses the focus, and with its window") {
  PopupFixture f;
  f.Type(Key::kEnter);
  f.Show(1);
  f.platform->delegate(1).OnFocusChange(true);
  f.platform->delegate(1).OnFocusChange(false);
  f.Settle();
  f.Type(Key::kEnter);
  REQUIRE(f.platform->popups.size() == 2);
  f.platform->delegate(2).OnCloseRequested();
  f.platform->delegate(0).OnCloseRequested();
  f.Settle();
  f.Open();
  f.Show(3);
  f.Run();
}

TEST_CASE("closing a window closes its popup first") {
  PopupFixture f;
  f.Type(Key::kEnter);
  f.Show(1);
  f.platform->delegate(0).OnCloseRequested();
  f.Settle();
  CHECK(f.platform->quits == 1);
}

TEST_CASE("a popup that cannot be opened is reported, and can be tried again") {
  PopupFixture f;
  f.platform->fail_create = true;
  f.Type(Key::kEnter);
  CHECK(f.errors == std::vector<std::string>{"no window"});
  f.app->Run();
  f.platform->fail_create = false;
  f.Type(Key::kEnter);
  CHECK(f.platform->popups.size() == 2);  // The first try counts too.
}

TEST_CASE("a press in another window of the app closes a popup, and is used there") {
  PopupFixture f;
  f.Open();
  f.Show(1);
  f.Type(Key::kEnter);
  f.platform->delegate(1).OnPointer({.action = PointerAction::kPress,
                                     .position = {.x = 5, .y = 5},
                                     .button = PointerButton::kPrimary});
  f.Settle();
  f.Type(Key::kDown);
  CHECK(f.selected.Peek() == 1);
}

TEST_CASE("an app that ends with an open popup destroys it before its window") {
  PopupFixture f;
  const auto open = [&f] {
    f.Open([&f] {
      return Select({.items = std::vector<std::string>{"a", "b"}, .selected = f.selected});
    });
  };
  open();
  // One window after the other until the popup is number 14. A std::unordered_map of libstdc++ with
  // so few entries lists it after its window, number 2.
  for (size_t i = 2; i < 13; ++i) {
    open();
    f.platform->delegate(i).OnCloseRequested();
    f.Settle();
  }
  f.Show(1);
  f.platform->delegate(1).OnFocusChange(true);
  f.platform->delegate(1).OnKey({.key = Key::kTab});
  f.platform->delegate(1).OnKey({.key = Key::kEnter});
  f.Settle();
  REQUIRE(f.platform->popups.size() == 1);
  f.log.events.Take();
  f.app.reset();
  std::vector<std::string> gone = f.log.events.Take();
  std::erase_if(gone,
                [](const std::string& event) { return event != "window" && event != "popup"; });
  REQUIRE(gone.size() == 3);
  CHECK(gone.front() == "popup");
}

// Jobs wait at it until the test lets them through.
class Gate {
 public:
  void Pass() {
    std::unique_lock lock(mutex_);
    ++arrived_;
    changed_.notify_all();
    changed_.wait(lock, [this] { return open_ > 0; });
    --open_;
  }
  void Open(int jobs) {
    const std::scoped_lock lock(mutex_);
    open_ += jobs;
    changed_.notify_all();
  }
  void AwaitArrivals(int jobs) {
    std::unique_lock lock(mutex_);
    changed_.wait(lock, [this, jobs] { return arrived_ >= jobs; });
  }

 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  int arrived_ = 0;
  int open_ = 0;
};

// Calls a function when the job that holds it is destroyed.
class OnDestroy {
 public:
  explicit OnDestroy(std::function<void()> run) : run_(std::move(run)) {}
  OnDestroy(OnDestroy&& other) noexcept : run_(std::exchange(other.run_, nullptr)) {}
  OnDestroy(const OnDestroy&) = delete;
  OnDestroy& operator=(const OnDestroy&) = delete;
  OnDestroy& operator=(OnDestroy&&) = delete;
  ~OnDestroy() {
    if (run_) {
      run_();
    }
  }

 private:
  std::function<void()> run_;
};

TEST_CASE("the result of a job reaches done on the UI thread, inside a Batch") {
  Fixture f;
  f.Open();
  const Signal<int> first(0);
  const Signal<int> second(0);
  std::vector<int> sums;
  const Effect watch([&sums, first, second] { sums.push_back(first.get() + second.get()); });
  std::thread::id worker;
  std::thread::id finisher;
  f.Spawn([] { return std::this_thread::get_id(); },
          [&](std::thread::id id) {
            worker = id;
            finisher = std::this_thread::get_id();
            first.set(1);
            second.set(2);
          });
  f.RunUntil([&finisher] { return finisher != std::thread::id(); });
  CHECK(finisher == std::this_thread::get_id());
  CHECK(worker != finisher);
  CHECK(sums == std::vector{0, 3});
}

TEST_CASE("an image is decoded by the workers, and then drawn") {
  Fixture f;
  const ImageSource source =
    ImageSource::Bytes(R"(<svg xmlns="http://www.w3.org/2000/svg" width="4" height="4"/>)");
  f.Open([source] { return Image(source); });
  f.Show(0);
  CHECK(f.Frames() == 1);
  f.RunUntil([&f] { return f.Frames() == 2; });
  CHECK(source.state()->natural_size() == PixelSize{4, 4});
  CHECK(f.errors.empty());
}

TEST_CASE("done of a job without a result takes no argument") {
  Fixture f;
  f.Open();
  bool worked = false;
  bool finished = false;
  f.Spawn([&worked] { worked = true; }, [&finished] { finished = true; });
  f.RunUntil([&finished] { return finished; });
  CHECK(worked);
}

TEST_CASE("the functions and the result of a job need only be movable") {
  struct Result {
    explicit Result(int number) : value(std::make_unique<int>(number)) {}
    std::unique_ptr<int> value;
  };
  Fixture f;
  f.Open();
  int got = 0;
  f.Spawn(
    [number = std::make_unique<int>(2)] { return Result(*number); },
    [&got, factor = std::make_unique<int>(3)](Result result) { got = *result.value * *factor; });
  f.RunUntil([&got] { return got != 0; });
  CHECK(got == 6);
}

TEST_CASE("at most four jobs run at once, and the others start in the order spawned") {
  Fixture f;
  f.Open();
  Gate busy;
  Gate last;
  std::mutex mutex;
  std::set<std::thread::id> threads;  // Guarded by `mutex`.
  std::vector<int> started;           // Guarded by `mutex`.
  int finished = 0;
  const auto spawn = [&](Gate* gate, int number) {
    f.Spawn(
      [&, gate, number] {
        {
          const std::scoped_lock lock(mutex);
          threads.insert(std::this_thread::get_id());
          started.push_back(number);
        }
        if (gate != nullptr) {
          gate->Pass();
        }
      },
      [&finished] { ++finished; });
  };
  spawn(&busy, 0);
  spawn(&busy, 0);
  spawn(&busy, 0);
  spawn(&last, 0);
  busy.AwaitArrivals(3);
  last.AwaitArrivals(1);
  for (int number = 1; number <= 5; ++number) {
    spawn(nullptr, number);
  }
  // One thread is free for the jobs that wait.
  last.Open(1);
  f.RunUntil([&finished] { return finished == 6; });
  {
    const std::scoped_lock lock(mutex);
    CHECK(started == std::vector{0, 0, 0, 0, 1, 2, 3, 4, 5});
    CHECK(threads.size() == 4);
  }
  busy.Open(3);
  f.RunUntil([&finished] { return finished == 9; });
}

TEST_CASE("a job spawned from done runs on the thread that is idle") {
  Fixture f;
  f.Open();
  std::vector<std::thread::id> threads;
  std::function<void()> spawn = [&] {
    f.Spawn([] { return std::this_thread::get_id(); },
            [&](std::thread::id id) {
              threads.push_back(id);
              if (threads.size() < 3) {
                spawn();
              }
            });
  };
  spawn();
  f.RunUntil([&threads] { return threads.size() == 3; });
  CHECK(std::set(threads.begin(), threads.end()).size() == 1);
}

TEST_CASE("destroying the app waits for the jobs that run, and drops those that wait") {
  Gate gate;
  int finished = 0;
  std::mutex mutex;
  bool ran_queued = false;
  Fixture f;
  for (int i = 0; i < 4; ++i) {
    f.Spawn(
      [&] {
        gate.Pass();
        const std::scoped_lock lock(mutex);
        ++finished;
      },
      [] {});
  }
  gate.AwaitArrivals(4);
  // Lets the running ones go only once the app drops this one.
  f.Spawn([&ran_queued] { ran_queued = true; }, [open = OnDestroy([&gate] { gate.Open(4); })] {});
  f.app.reset();
  CHECK(finished == 4);
  CHECK_FALSE(ran_queued);
}

TEST_CASE("a job is destroyed on the UI thread, whether or not it ran") {
  Gate gate;
  std::mutex mutex;
  std::vector<std::thread::id> destroyed;  // Guarded by `mutex`.
  const auto probe = [&] {
    return OnDestroy([&] {
      const std::scoped_lock lock(mutex);
      destroyed.push_back(std::this_thread::get_id());
    });
  };
  Fixture f;
  f.Open();
  bool finished = false;
  f.Spawn([held = probe()] {}, [&finished, held = probe()] { finished = true; });
  f.RunUntil([&finished] { return finished; });
  // One that has finished, but whose done never runs.
  f.Spawn([held = probe()] {}, [held = probe()] {});
  f.platform->WaitForTask();
  // Four that run while the app is destroyed, and one that waits.
  for (int i = 0; i < 4; ++i) {
    f.Spawn([&gate, held = probe()] { gate.Pass(); }, [held = probe()] {});
  }
  gate.AwaitArrivals(4);
  f.Spawn([held = probe()] {}, [held = probe(), open = OnDestroy([&gate] { gate.Open(4); })] {});
  f.app.reset();
  const std::scoped_lock lock(mutex);
  CHECK(destroyed == std::vector(14, std::this_thread::get_id()));
}

// Asks for a new frame during its first few.
class Moving : public Widget {
 public:
  Moving() : Widget(Role::kGroup) {}

  void Paint(Painter& /*painter*/) override {
    if (++paints < 3) {
      RequestPaint();
    }
  }

  using Widget::RequestPaintAt;

  int paints = 0;

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {.width = 10, .height = 10};
  }
};

TEST_CASE("a widget that asks for a frame while it is painted gets one after each frame shown") {
  Fixture f;
  auto owned = std::make_unique<Moving>();
  Moving* moving = owned.get();
  f.Open([&owned] { return Element(std::move(owned)); });
  f.platform->delegate().OnConfigure(kMetrics);
  CHECK(moving->paints == 1);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(moving->paints == 1);  // The first frame was not shown yet.
  f.platform->delegate().OnFrameDone();
  CHECK(moving->paints == 2);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  f.platform->delegate().OnFrameDone();
  CHECK(moving->paints == 3);
  // Nothing goes on once it stops asking.
  CHECK(f.app->Run() == EXIT_SUCCESS);
  f.platform->delegate().OnFrameDone();
  CHECK(moving->paints == 3);
}

TEST_CASE("a widget can ask for a frame at a time, also if its window is gone by then") {
  Fixture f;
  auto owned = std::make_unique<Moving>();
  Moving* moving = owned.get();
  moving->paints = 5;  // It asks for nothing itself.
  f.Open([&owned] { return Element(std::move(owned)); });
  f.Show(0);
  const auto when = std::chrono::steady_clock::now() + std::chrono::hours(1);
  moving->RequestPaintAt(when);
  moving->RequestPaintAt(when);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(moving->paints == 6);
  REQUIRE(f.platform->timers.size() == 2);
  CHECK(f.platform->timers[0].first == when);
  f.platform->timers[0].second();
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(moving->paints == 7);
  f.platform->delegate().OnCloseRequested();
  CHECK(f.app->Run() == EXIT_SUCCESS);
  f.platform->timers[1].second();
}

TEST_CASE("an item of a context menu may open a window or quit") {
  Fixture f;
  bool quit = false;
  f.Open([&f, &quit] {
    return ContextMenu(Text("text"), [&f, &quit] {
      return std::vector<MenuItem>{{.label = "item", .on_click = [&f, &quit] {
                                      if (quit) {
                                        f.app->Quit();
                                      } else {
                                        f.Open();
                                      }
                                    }}};
    });
  });
  f.Show(0);
  SUBCASE("a window") {}
  SUBCASE("quit") { quit = true; }
  f.platform->delegate(0).OnPointer({.action = PointerAction::kPress,
                                     .position = {.x = 5, .y = 5},
                                     .button = PointerButton::kSecondary});
  REQUIRE(f.platform->popups.size() == 1);
  f.Show(1);
  f.platform->delegate(1).OnKey({.key = Key::kDown});
  f.platform->delegate(1).OnKey({.key = Key::kEnter});
  CHECK(f.platform->windows().size() == (quit ? 2 : 3));
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.errors.empty());
}

TEST_CASE("the menu of a text field pastes into its window, with the labels of the app") {
  DrawLog log;
  auto platform = std::make_unique<FakePlatform>(&log.events);
  FakePlatform* const fake = platform.get();
  const Signal<std::string> value{std::string()};
  AppCore app(std::move(platform),
              std::make_unique<RenderThread>(
                [&log](std::vector<Error>&) -> std::expected<std::unique_ptr<Renderer>, Error> {
                  return std::make_unique<FakeRenderer>(&log, true);
                }),
              std::make_unique<CountingProvider>(), {.text_menu = {.paste = std::string(60, 'm')}});
  app.OpenWindow({}, [value] { return TextField({.value = value}); });
  WindowDelegate& window = fake->delegate(0);
  window.OnConfigure(kMetrics);
  window.OnFocusChange(true);
  log.events.Take();
  window.OnPointer({.action = PointerAction::kPress,
                    .position = {.x = 5, .y = 5},
                    .button = PointerButton::kSecondary});
  REQUIRE(fake->popups.size() == 1);
  CHECK(fake->popups[0].size.width == style::kMenuMaxWidth);
  // The popup takes the keys and the focus.
  window.OnFocusChange(false);
  window.OnKey({.key = Key::kDown});
  window.OnKey({.key = Key::kEnter});
  std::vector<std::string> events = log.events.Take();
  CHECK(std::ranges::count(events, "paste") == 1);
  window.OnPaste("pasted");
  CHECK(value.Peek() == "pasted");
}

constexpr float kBar = style::kTitleBarHeight;
// The middles of the buttons of the title bar of a window that is 300 wide.
constexpr Point kCloseButton{.x = 282, .y = 18};
constexpr Point kMaximizeButton{.x = 250, .y = 18};
constexpr Point kMinimizeButton{.x = 218, .y = 18};

// Of a window of 300 by 200 that the window system leaves to the app to frame, or not.
WindowMetrics Metrics(bool title_bar, bool active = true) {
  WindowMetrics metrics{.size = {.width = 300, .height = 200},
                        .pixel_size = {.width = 300, .height = 200}};
  if (title_bar) {
    metrics.frame = {.title_bar = true,
                     .active = active,
                     .resizable = {.top = true, .bottom = true, .left = true, .right = true}};
  }
  return metrics;
}

// Runs what waits and reports the frames as shown, until the window is idle.
void Settle(const Fixture& f, size_t window) {
  for (int i = 0; i < 2; ++i) {
    CHECK(f.app->Run() == EXIT_SUCCESS);
    Finish(*f.render_thread);
    f.platform->delegate(window).OnFrameDone();
  }
}

void Configure(const Fixture& f, size_t window, const WindowMetrics& metrics) {
  f.platform->delegate(window).OnConfigure(metrics);
  Settle(f, window);
}

void Press(WindowDelegate& window, Point at, PointerButton button = PointerButton::kPrimary) {
  window.OnPointer({.position = at});
  window.OnPointer({.action = PointerAction::kPress, .position = at, .button = button});
}

void Click(WindowDelegate& window, Point at) {
  Press(window, at);
  window.OnPointer(
    {.action = PointerAction::kRelease, .position = at, .button = PointerButton::kPrimary});
}

TEST_CASE("a window tells the height of its title bar, which a popup has none of") {
  Fixture f;
  f.Open([] { return Select({.items = std::vector<std::string>{"a", "b"}}); });
  CHECK(f.platform->windows()[0].limits.title_bar_height == kBar);
  Configure(f, 0, Metrics(true));
  f.platform->delegate(0).OnKey({.key = Key::kTab});
  f.platform->delegate(0).OnKey({.key = Key::kEnter});
  REQUIRE(f.platform->windows().size() == 2);
  CHECK(f.platform->windows()[1].limits.title_bar_height == 0);
}

TEST_CASE("a title bar comes and goes with what the window system says") {
  Fixture f;
  Probed content;
  Probe* const probe = content.probe;
  const Signal<bool> open(false);
  Probed inside(100, 500);
  Probe* const dialog = inside.probe;
  std::optional<Element> element(std::move(inside.element));
  f.Open([&] {
    return Column({.align = Align::kStretch}, Grow(std::move(content.element)),
                  Dialog({.open = open, .padding = 0}, [&element] { return std::move(*element); }));
  });
  Configure(f, 0, Metrics(false));
  CHECK(probe->bounds().y == 0);

  Configure(f, 0, Metrics(true));
  CHECK(probe->bounds().y == kBar);
  CHECK(probe->bounds().height == 200 - kBar);
  f.app->Post([open] { open.set(true); });
  Settle(f, 0);
  CHECK(dialog->bounds().y == kBar + style::kDialogMargin);

  // While the pointer is on a button.
  f.platform->delegate(0).OnPointer({.position = kCloseButton});
  Settle(f, 0);
  Configure(f, 0, Metrics(false));
  CHECK(probe->bounds().y == 0);
  CHECK(dialog->bounds().y == style::kDialogMargin);
  Click(f.platform->delegate(0), kCloseButton);
  Settle(f, 0);
  CHECK(f.platform->quits == 0);

  Configure(f, 0, Metrics(true));
  CHECK(probe->bounds().y == kBar);
  CHECK(dialog->bounds().y == kBar + style::kDialogMargin);
  // A button of the bar works while a dialog is open.
  Click(f.platform->delegate(0), kCloseButton);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.platform->quits == 1);
}

TEST_CASE("the close button of a title bar closes the window as a close request does") {
  Fixture f;
  f.Open();
  f.Open();
  Configure(f, 0, Metrics(true));
  f.log.events.Take();
  Click(f.platform->delegate(0), kCloseButton);
  // The window is not destroyed inside its own callback.
  CHECK(f.log.events.Take().empty());
  CHECK(f.app->Run() == EXIT_SUCCESS);
  Finish(*f.render_thread);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  const std::vector<std::string> events = f.log.events.Take();
  CHECK(std::ranges::count(events, "window") == 1);
  CHECK(f.platform->quits == 0);
}

TEST_CASE("the title bar moves, resizes, minimizes and maximizes the window and opens its menu") {
  Fixture f;
  f.Open([] { return Column({}); });
  Configure(f, 0, Metrics(true));
  WindowDelegate& window = f.platform->delegate(0);
  const auto asked = [&f] {
    std::vector<std::string> events = f.log.events.Take();
    std::erase_if(events, [](const std::string& event) {
      return event == "target";  // Of Finish.
    });
    return events;
  };
  static_cast<void>(asked());
  Click(window, kMinimizeButton);
  CHECK(asked() == std::vector<std::string>{"minimize"});
  Click(window, kMaximizeButton);
  CHECK(asked() == std::vector<std::string>{"toggle maximized"});
  Press(window, {.x = 100, .y = 18});
  window.OnPointer({.position = {.x = 140, .y = 18}});
  CHECK(asked() == std::vector<std::string>{"move"});
  Press(window, {.x = 2, .y = 100});
  CHECK(asked() == std::vector<std::string>{"resize"});
  Press(window, {.x = 100, .y = 18}, PointerButton::kSecondary);
  CHECK(asked() == std::vector<std::string>{"menu"});
}

TEST_CASE("the buttons of a title bar have the names that the app gives them") {
  Fixture f(Broken::kNothing, ColorScheme::kSystem, {}, {},
            {.minimize = "Thu nhỏ", .maximize = "Phóng to", .close = "Đóng"});
  f.Open([] { return Column({}); });
  Configure(f, 0, Metrics(true));
  AccessibleSource& source = *static_cast<FakePlatformWindow&>(*f.platform->window(0)).accessible;
  std::vector<std::string> names;
  for (const AccessibleNode& node : source.GetAccessibleTree().nodes) {
    if (node.role == Role::kButton) {
      names.push_back(node.name);
    }
  }
  CHECK(names == std::vector<std::string>{"Thu nhỏ", "Phóng to", "Đóng"});
}

TEST_CASE("a title bar shows the title of its window, and a new one takes one frame") {
  Fixture f;
  const Signal<std::string> name{std::string("ab")};
  f.app->OpenWindow({.title = name}, [] { return Column({}); });
  Configure(f, 0, Metrics(true));
  REQUIRE_FALSE(f.log.glyphs.empty());
  CHECK(f.log.glyphs.back() == 2);
  const size_t frames = f.Frames();
  f.log.events.Take();
  name.set("abcd");
  Settle(f, 0);
  CHECK(f.Frames() == frames + 1);
  CHECK(f.log.glyphs.back() == 4);
  CHECK(std::ranges::count(f.log.events.Take(), "title abcd") == 1);

  f.app->OpenWindow({.title = "abc"}, [] { return Column({}); });
  Configure(f, 1, Metrics(true));
  CHECK(f.log.glyphs.back() == 3);
}

TEST_CASE("a window with a title bar that gets or loses the focus draws one frame") {
  Fixture f;
  f.Open();
  Configure(f, 0, Metrics(true, false));
  for (const bool active : {true, false}) {
    const size_t frames = f.Frames();
    Configure(f, 0, Metrics(true, active));
    CHECK(f.Frames() == frames + 1);
  }
  // Also as the bar comes and goes.
  for (const bool title_bar : {false, true}) {
    const size_t frames = f.Frames();
    Configure(f, 0, Metrics(title_bar));
    CHECK(f.Frames() == frames + 1);
  }
}

TEST_CASE("a click on the title bar closes a popup and does nothing else") {
  Fixture f;
  f.Open([] { return Select({.items = std::vector<std::string>{"a", "b"}}); });
  Configure(f, 0, Metrics(true));
  WindowDelegate& window = f.platform->delegate(0);
  window.OnKey({.key = Key::kTab});
  window.OnKey({.key = Key::kEnter});
  REQUIRE(f.platform->popups.size() == 1);
  f.Show(1);
  f.log.events.Take();
  Click(window, kCloseButton);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  Finish(*f.render_thread);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  const std::vector<std::string> events = f.log.events.Take();
  CHECK(std::ranges::count(events, "popup") == 1);
  CHECK(std::ranges::count(events, "window") == 0);
  CHECK(f.platform->quits == 0);
}

TEST_CASE("a handle tells whether its window is active, until that has closed") {
  auto f = std::make_unique<Fixture>();
  const WindowHandle handle;
  std::vector<bool> told;
  const Effect effect([&told, handle] { told.push_back(handle.active()); });
  const auto configure = [&f](size_t window, bool active) {
    WindowMetrics metrics = kMetrics;
    metrics.frame.active = active;
    f->platform->delegate(window).OnConfigure(metrics);
  };
  f->app->OpenWindow({.handle = handle}, [] { return Text("text"); });
  configure(0, true);
  // Also without a frame, which the first one still waits for.
  configure(0, false);
  configure(0, true);
  CHECK(told == std::vector{false, true, false, true});
  SUBCASE("closed") {
    f->platform->delegate(0).OnCloseRequested();
    CHECK(f->app->Run() == EXIT_SUCCESS);
    CHECK(told.back() == false);
    f->app->OpenWindow({.handle = handle}, [] { return Text("text"); });
    configure(1, true);
    CHECK(told.back());
  }
  SUBCASE("given to a second window, before the first one closes") {
    f->app->OpenWindow({.handle = handle}, [] { return Text("text"); });
    configure(1, false);
    configure(0, true);
    CHECK(!told.back());
    configure(1, true);
    f->platform->delegate(0).OnCloseRequested();
    CHECK(f->app->Run() == EXIT_SUCCESS);
    CHECK(told.back());
  }
  SUBCASE("the app is gone") {
    f.reset();
    CHECK(told.back());
  }
}

TEST_CASE("a window belongs to its parent if that is open") {
  const Fixture f;
  const WindowHandle main;
  const auto build = [] { return Text("text"); };
  f.app->OpenWindow({.parent = main}, build);
  f.app->OpenWindow({.handle = main}, build);
  f.app->OpenWindow({.parent = main}, build);
  f.platform->delegate(1).OnCloseRequested();
  CHECK(f.app->Run() == EXIT_SUCCESS);
  f.app->OpenWindow({.parent = main}, build);
  const std::vector<PlatformWindowOptions>& made = f.platform->windows();
  REQUIRE(made.size() == 4);
  CHECK(made[0].parent == nullptr);
  CHECK(made[1].parent == nullptr);
  CHECK(made[2].parent == f.platform->window(1));
  CHECK(made[3].parent == nullptr);
}

TEST_CASE("a handle activates its window while that is open") {
  auto f = std::make_unique<Fixture>();
  const WindowHandle handle;
  handle.Activate("early");
  f->app->OpenWindow({.handle = handle}, [] { return Text("text"); });
  handle.Activate("token");
  CHECK(f->log.events.Take() == std::vector<std::string>{"activate token"});
  SUBCASE("closed") {
    f->platform->delegate(0).OnCloseRequested();
    CHECK(f->app->Run() == EXIT_SUCCESS);
  }
  SUBCASE("without the app") { f.reset(); }
  handle.Activate();
  if (f) {
    CHECK(!std::ranges::contains(f->log.events.Take(), "activate "));
  }
}

TEST_CASE("a handle takes the focus from a button, so that its keys go to the window") {
  auto f = std::make_unique<Fixture>();
  const WindowHandle handle;
  int clicks = 0;
  int opened = 0;
  handle.ClearFocus();  // Not open yet.
  f->app->OpenWindow(
    {.shortcuts = {{.keys = {.key = "Enter"}, .on_press = [&opened] { ++opened; }},
                   {.keys = {.key = "j"},
                    .on_press = [handle] { handle.ClearFocus(); },
                    .repeats = true}},
     .handle = handle},
    [&clicks] { return Button({.label = "a", .on_click = [&clicks] { ++clicks; }}); });
  f->Show(0);
  const auto press = [&f](const KeyEvent& event) { f->platform->delegate(0).OnKey(event); };
  press({.key = Key::kTab, .pressed = true});
  press({.key = Key::kEnter, .pressed = true});
  CHECK(clicks == 1);
  press({.symbol = "j"});
  press({.symbol = "j", .repeated = true});  // Without a focus to take.
  press({.key = Key::kEnter, .pressed = true});
  CHECK(clicks == 1);
  CHECK(opened == 1);
  // Tab finds the button again.
  press({.key = Key::kTab, .pressed = true});
  press({.key = Key::kEnter, .pressed = true});
  CHECK(clicks == 2);
  f.reset();
  handle.ClearFocus();
}

TEST_CASE("files that are dropped on a window reach its widgets") {
  const Fixture f;
  std::vector<std::string> dropped;
  f.Open([&dropped] {
    return Row(
      {},
      DropArea({.on_drop = [&dropped](const std::vector<std::string>& paths) { dropped = paths; }},
               Box({.width = 50, .height = 50}, Text("text"))));
  });
  f.Show(0);
  CHECK(f.platform->delegate(0).OnFilesOver(Point{10, 10}));
  CHECK(!f.platform->delegate(0).OnFilesOver(Point{90, 10}));
  f.platform->delegate(0).OnFilesDropped({10, 10}, {"/a"});
  CHECK(dropped == std::vector<std::string>{"/a"});
}

TEST_CASE("the zoom of the app is followed by its windows, in a later task and within limits") {
  const Signal<float> zoom{1.5F};
  PopupFixture f(zoom);
  CHECK(f.platform->windows()[0].limits.min_size == Size{45, 30});
  const auto& window = static_cast<const FakePlatformWindow&>(*f.platform->window(0));
  f.Type(Key::kEnter);
  REQUIRE(f.platform->popups.size() == 1);
  f.log.events.Take();
  zoom.set(2);
  CHECK(f.log.events.Take().empty());
  f.Settle();
  // The popup was made for another place, and does not move there.
  const Log events = f.log.events.Take();
  CHECK(std::ranges::count(events, "popup") == 1);
  CHECK(std::ranges::count(events, "limits") == 1);
  CHECK(std::ranges::count(events, "reposition 0") == 0);
  CHECK(window.limits.min_size == Size{60, 40});
  zoom.set(100);
  f.Run();
  CHECK(window.limits.min_size == Size{90, 60});
  zoom.set(0);
  f.Run();
  CHECK(window.limits.min_size == Size{15, 10});
  zoom.set(std::nanf(""));
  f.Run();
  CHECK(window.limits.min_size == Size{30, 20});
  zoom.set(2);
  f.Open();
  CHECK(f.platform->windows().back().limits.min_size == Size{60, 40});
}

TEST_CASE("without worker threads a job runs when told, and finishes as a task") {
  EventLog events;
  auto fake = std::make_unique<FakePlatform>(&events);
  FakePlatform& platform = *fake;
  DrawLog log;
  AppCore app(std::move(fake),
              std::make_unique<RenderThread>(
                [&log](std::vector<Error>&) -> std::expected<std::unique_ptr<Renderer>, Error> {
                  return std::make_unique<FakeRenderer>(&log, true);
                }),
              std::make_unique<CountingProvider>(), {}, 0);
  std::vector<std::string> steps;
  const auto spawn = [&](const std::string& name) {
    auto work = [&steps, name] {
      steps.push_back(name + " runs");
      return name;
    };
    auto done = [&steps](const std::string& result) { steps.push_back(result + " is done"); };
    app.Spawn(std::make_unique<detail::FunctionJob<decltype(work), decltype(done)>>(
      std::move(work), std::move(done)));
  };
  spawn("first");
  spawn("second");
  CHECK(steps.empty());
  CHECK(app.RunNextJob());
  CHECK(steps == std::vector<std::string>{"first runs"});
  CHECK(app.RunNextJob());
  CHECK_FALSE(app.RunNextJob());
  CHECK(platform.Run().has_value());
  CHECK(steps ==
        std::vector<std::string>{"first runs", "second runs", "first is done", "second is done"});
}

}  // namespace
}  // namespace mimikit
