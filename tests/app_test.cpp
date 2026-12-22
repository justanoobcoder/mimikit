#include <cstdlib>
#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "app/app_core.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "fakes.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

constexpr WindowMetrics kMetrics = {.size = {.width = 100, .height = 80},
                                    .pixel_size = {.width = 100, .height = 80}};

enum class Broken : uint8_t { kNothing, kRenderer, kFonts };

struct Fixture {
  explicit Fixture(Broken broken = Broken::kNothing,
                   Prop<ColorScheme> scheme = ColorScheme::kSystem) {
    auto fake_platform = std::make_unique<FakePlatform>(&log.events);
    auto thread = std::make_unique<RenderThread>(
      [this, broken]() -> std::expected<std::unique_ptr<Renderer>, Error> {
        if (broken == Broken::kRenderer) {
          return std::unexpected(Error{"no GPU"});
        }
        return std::make_unique<FakeRenderer>(&log, true);
      });
    platform = fake_platform.get();
    render_thread = thread.get();
    auto fonts = std::make_unique<CountingProvider>();
    fonts->broken = broken == Broken::kFonts;
    app = std::make_unique<AppCore>(
      std::move(fake_platform), std::move(thread), std::move(fonts),
      AppOptions{.id = "dev.mimikit.test",
                 .on_error = [this](const Error& error) { errors.push_back(error.message); },
                 .color_scheme = std::move(scheme)});
  }

  void Open(const std::function<Element()>& build = [] { return Text("text"); }) const {
    app->OpenWindow({.title = "test"}, build);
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

  DrawLog log;
  std::vector<std::string> errors;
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
  f.Show(0);
  CHECK(f.Frames() == 1);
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
      SetClipboard("copied");
    } else if (event.key == Key::kV) {
      RequestPaste();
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

TEST_CASE("Quit ends Run and leaves the windows open") {
  Fixture f;
  f.Open();
  f.app->Post([&f] { f.app->Quit(); });
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.platform->quits == 1);
  f.Show(0);
  CHECK(f.Frames() == 1);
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
  REQUIRE(f.platform->color_scheme);
  const size_t frames = f.Frames();

  f.platform->color_scheme(true);
  CHECK(f.Background(0) == kDarkTheme.background);
  CHECK(f.Frames() == frames + 2);
  CHECK(f.log.backgrounds.at(frames) == kDarkTheme.background);
  // The same answer again draws nothing.
  f.platform->delegate(1).OnFrameDone();
  f.platform->color_scheme(true);
  CHECK(f.app->Run() == EXIT_SUCCESS);
  CHECK(f.Frames() == frames + 2);
  CHECK(seen == std::vector{false, true});
}

TEST_CASE("a window opened after the system turned dark is dark") {
  const Fixture f;
  f.platform->color_scheme(true);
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
    f.platform->color_scheme(!dark);
    CHECK(f.Background(0) == expected);
    CHECK(f.Frames() == 1);
    CHECK(f.app->dark().Peek() == dark);
  }
}

TEST_CASE("a color scheme that the app changes is followed") {
  const Signal<ColorScheme> scheme(ColorScheme::kLight);
  const Fixture f(Broken::kNothing, scheme);
  f.platform->color_scheme(true);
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

}  // namespace
}  // namespace mimikit
