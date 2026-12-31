// As the tests of an app: the public headers and the two libraries only.

#include "mimikit/testing.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/mimikit.hpp"

namespace mimikit::testing {
namespace {

using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;

using Texts = std::vector<std::string>;

// The fonts that all tests have, for sizes that are the same everywhere.
void UseTestFonts() {
  static const bool kDone = [] {
    const char* const fonts = std::getenv("MIMIKIT_TEST_FONTS");
    REQUIRE(fonts != nullptr);
    const std::filesystem::path directory = std::filesystem::temp_directory_path();
    const std::string config = (directory / "mimikit-testing-fonts.conf").string();
    std::ofstream(config) << "<fontconfig><dir>" << fonts << "</dir><cachedir>"
                          << (directory / "mimikit-test-fontconfig").string()
                          << "</cachedir><alias><family>sans-serif</family><prefer><family>DejaVu "
                             "Sans</family></prefer></alias></fontconfig>";
    return setenv("FONTCONFIG_FILE", config.c_str(), 1) == 0;
  }();
  REQUIRE(kDone);
}

// An app, and what went wrong in its test.
struct Fixture {
  explicit Fixture(AppOptions options = {}) : test(Create(std::move(options), *failures)) {}

  static TestApp Create(AppOptions options, std::vector<Failure>& failures) {
    UseTestFonts();
    auto made = TestApp::Create(
      {.app = std::move(options),
       .on_failure = [&failures](const Failure& failure) { failures.push_back(failure); }});
    REQUIRE(made.has_value());
    return std::move(*made);
  }

  TestWindow Open(const std::function<Element()>& build, WindowOptions options = {}) {
    if (options.title.is_constant() && options.title.get().empty()) {
      options.title = "test";
    }
    test.app().OpenWindow(std::move(options), build);
    return test.windows().back();
  }
  // Returns the message of the only failure since the last call, or an empty one.
  std::string TakeFailure() const {
    CHECK(failures->size() <= 1);
    const std::vector<Failure> taken = std::exchange(*failures, {});
    return taken.empty() ? "" : taken[0].message;
  }

  std::unique_ptr<std::vector<Failure>> failures = std::make_unique<std::vector<Failure>>();
  TestApp test;
};

TEST_CASE("a test clicks and types, and reads what the window then has") {
  Fixture f;
  const Signal<Texts> items(Texts{});
  const Signal<std::string> draft("");
  const TestWindow window = f.Open([items, draft] {
    const auto add = [items, draft] {
      items.Update([&draft](Texts& all) { all.push_back(draft.Peek()); });
      draft.set("");
    };
    return Column({}, TextField({.value = draft, .placeholder = "New item", .on_submit = add}),
                  Button({.label = "Add", .on_click = add}),
                  Text([items] { return std::to_string(items.get().size()) + " items"; }));
  });
  CHECK(window.is_open());
  CHECK(window.active());
  CHECK(window.title() == "test");
  CHECK(window.size() == Size{640, 480});
  CHECK(window.Has({.name = "0 items"}));
  window.Click({.role = Role::kTextField});
  window.Type("Xin chào Đà");
  CHECK(window.Get({.role = Role::kTextField}).text == "Xin chào Đà");
  CHECK(window.Get({.role = Role::kTextField}).focused);
  window.Click({.role = Role::kButton, .name = "Add"});
  CHECK(window.Has({.name = "1 items"}));
  window.Click({.role = Role::kTextField});
  window.Type("Milk\n");
  CHECK(items.Peek() == Texts{"Xin chào Đà", "Milk"});
  CHECK(window.Get({.name_contains = "items"}).name == "2 items");
  CHECK(f.failures->empty());
}

TEST_CASE("a call that cannot be done says why, and where, and does nothing") {
  Fixture f;
  int clicks = 0;
  const Signal<bool> asking(false);
  const TestWindow window = f.Open([&clicks, asking] {
    return Column({}, Text("Hello"), Button({.label = "Send", .on_click = [&clicks] { ++clicks; }}),
                  Button({.label = "Twice"}), Button({.label = "Twice"}),
                  Button({.label = "Off", .on_click = [&clicks] { ++clicks; }, .disabled = true}),
                  Dialog({.open = asking, .title = "Sure?"}, [asking] {
                    return Button({.label = "Yes", .on_click = [asking] { asking.set(false); }});
                  }));
  });

  window.Click({.role = Role::kButton, .name = "Sent"});
  REQUIRE(f.failures->size() == 1);
  CHECK(f.failures->at(0).where.line() == __LINE__ - 2);
  CHECK(std::string_view(f.failures->at(0).where.file_name()).ends_with("testing_test.cpp"));
  CHECK(f.TakeFailure() ==
        "there is no button \"Sent\" in the window \"test\", which has:\n" + window.Tree());
  CHECK(window.Tree() ==
        "  text \"Hello\"\n"
        "  button \"Send\"\n"
        "  button \"Twice\"\n"
        "  button \"Twice\"\n"
        "  button \"Off\", disabled\n");

  CHECK(window.Get({.name = "Twice"}).name.empty());
  CHECK(f.TakeFailure().starts_with("there are 2 of: widget \"Twice\" in"));
  CHECK(window.Get({.name = "Twice", .nth = 1}).role == Role::kButton);
  CHECK(window.Has({.name = "Twice", .nth = 1}));
  CHECK_FALSE(window.Has({.name = "Twice", .nth = 2}));
  CHECK(window.All({.role = Role::kButton}).size() == 4);
  CHECK(f.failures->empty());

  window.Click({.name = "Off"});
  CHECK(f.TakeFailure() == "the widget \"Off\" is disabled");

  asking.set(true);
  f.test.Settle();
  window.Click({.name = "Send"});
  CHECK(f.TakeFailure().starts_with("the widget \"Send\" cannot be reached with the mouse"));
  CHECK(clicks == 0);
  const TestWindow dialog = window.Within({.role = Role::kDialog});
  CHECK(dialog.Tree() == "  text \"Sure?\"\n  button \"Yes\", focused\n");
  CHECK_FALSE(dialog.Has({.name = "Send"}));
  dialog.Click({.name = "Yes"});
  CHECK_FALSE(window.Has({.role = Role::kDialog}));
  CHECK_FALSE(dialog.Has({}));
  window.Click({.name = "Send"});
  CHECK(clicks == 1);

  window.Press({.key = "Return"});
  CHECK(f.TakeFailure() == "there is no key \"Return\"");
  window.Compose("a");
  CHECK(f.TakeFailure().starts_with("what has the focus takes no input method"));
  const TestWindow nothing = window.Within({.name = "nothing"});
  CHECK(f.TakeFailure().starts_with("there is no widget \"nothing\""));
  CHECK_FALSE(nothing.Has({}));
}

TEST_CASE("an error of the app is a failure, unless the test takes it") {
  UseTestFonts();
  const std::string usual = std::getenv("FONTCONFIG_FILE");
  const std::string config =
    (std::filesystem::temp_directory_path() / "mimikit-testing-no-fonts.conf").string();
  std::ofstream(config) << "<fontconfig></fontconfig>";
  std::vector<std::string> errors;
  std::vector<Failure> failures;
  for (const bool takes : {false, true}) {
    setenv("FONTCONFIG_FILE", config.c_str(), 1);
    AppOptions options;
    if (takes) {
      options.on_error = [&errors](const Error& error) { errors.push_back(error.message); };
    }
    std::optional<TestApp> test = Fixture::Create(std::move(options), failures);
    test->app().OpenWindow({}, [] { return Text("text"); });
    test->Settle();
    test.reset();
    setenv("FONTCONFIG_FILE", usual.c_str(), 1);
  }
  std::filesystem::remove(config);
  CHECK(errors.size() == 1);
  REQUIRE(failures.size() == 1);
  CHECK(failures[0].message == "the App reported an error: " + errors[0]);
}

TEST_CASE("time only passes when told") {
  Fixture f;
  const ToastHandle toasts;
  std::vector<int> ran;
  const TestWindow window = f.Open([toasts] { return Toaster(toasts, Text("text")); });
  toasts.Show({.text = "Saved", .duration = 3s});
  f.test.app().PostAfter(200ms, [&] {
    ran.push_back(1);
    f.test.app().PostAfter(100ms, [&] { ran.push_back(2); });
  });
  f.test.Settle();
  CHECK(window.Has({.name = "Saved"}));
  std::this_thread::sleep_for(5ms);
  f.test.Settle();
  CHECK(ran.empty());
  f.test.Advance(299ms);
  CHECK(ran == std::vector{1});
  f.test.Advance(1ms);
  CHECK(ran == std::vector{1, 2});
  f.test.Advance(2s);
  CHECK(window.Has({.name = "Saved"}));
  f.test.Advance(2s);
  CHECK_FALSE(window.Has({.name = "Saved"}));
  f.test.Advance(-5s);
  CHECK(f.failures->empty());
}

TEST_CASE("an animation without end neither holds Settle up nor stops") {
  Fixture f;
  const TestWindow window =
    f.Open([] { return Column({}, LoadingLine({.accessible_name = "Loading"}), Text("text")); });
  f.test.Settle();
  f.test.Advance(1s);
  CHECK(window.Has({.name = "text"}));
  CHECK(f.failures->empty());
}

TEST_CASE("jobs run in order, and other threads can be waited for") {
  Fixture f;
  std::vector<int> done;
  const std::thread::id here = std::this_thread::get_id();
  for (const int job : {1, 2, 3}) {
    f.test.app().Spawn(
      [job, here] {
        CHECK(std::this_thread::get_id() == here);
        return job;
      },
      [&done](int result) { done.push_back(result); });
  }
  CHECK(done.empty());
  f.test.Settle();
  CHECK(done == std::vector{1, 2, 3});

  std::thread other([&] {
    std::this_thread::sleep_for(20ms);
    f.test.app().Post([&done] { done.push_back(4); });
  });
  CHECK(f.test.WaitUntil([&done] { return done.size() == 4; }));
  other.join();
  CHECK_FALSE(f.test.WaitUntil([] { return false; }, 10ms));
  CHECK(f.failures->empty());
}

TEST_CASE("another thread pushes frames into a video while it is shown") {
  Fixture f;
  const VideoStream stream = VideoStream::Create(f.test.app());
  const TestWindow window =
    f.Open([stream] { return Video(stream, {.accessible_name = "Front door"}); });
  std::atomic<int> failed = 0;
  std::atomic<bool> done = false;
  std::thread decoder([&] {
    const std::vector<std::byte> pixels(size_t{8} * 8 * 4);
    for (int i = 0; i < 200; ++i) {
      failed += stream.PushFrame(pixels, 8, 8, 32, VideoFormat::kBgra8) ? 0 : 1;
    }
    done = true;
  });
  CHECK(f.test.WaitUntil([&done] { return done.load(); }));
  decoder.join();
  f.test.Settle();
  CHECK(failed == 0);
  CHECK(window.Has({.role = Role::kImage, .name = "Front door"}));
  CHECK(f.failures->empty());
}

TEST_CASE("an app that posts without end does not hang the test") {
  Fixture f;
  std::function<void()> again = [&] { f.test.app().Post(again); };
  again();
  f.test.Settle();
  CHECK(f.TakeFailure().starts_with("the app does not settle"));
  f.test.Advance(1s);
  CHECK(f.TakeFailure().starts_with("the app does not settle"));
  CHECK_FALSE(f.test.WaitUntil([] { return true; }));
  CHECK(f.TakeFailure().starts_with("the app does not settle"));

  Fixture timers;
  std::function<void()> soon = [&] { timers.test.app().PostAfter(0ms, soon); };
  soon();
  timers.test.Advance(1ms);
  CHECK(timers.TakeFailure().starts_with("the app does not settle"));
}

TEST_CASE("keys and shortcuts, with a popup too") {
  Fixture f;
  std::vector<std::string> pressed;
  const Signal<int> chosen(0);
  const auto shortcut = [&pressed](const Shortcut& keys) {
    return WindowShortcut{.keys = keys,
                          .on_press = [&pressed, keys] { pressed.push_back(ShortcutLabel(keys)); }};
  };
  const TestWindow window = f.Open(
    [chosen] {
      return Column(
        {},
        Select({.items = Texts{"Small", "Medium", "Large"},
                .selected = chosen,
                .accessible_name = "Size"}),
        ContextMenu(Text("Mail"), [chosen] {
          return std::vector<MenuItem>{{.label = "Reset", .on_click = [chosen] { chosen.set(0); }}};
        }));
    },
    {.shortcuts = {shortcut({.control = true, .key = "k"}), shortcut({.key = "?"}),
                   shortcut({.key = "F5"}), shortcut({.control = true, .key = "Enter"}),
                   shortcut({.control = true, .shift = true, .key = "k"})}});
  window.Press({.control = true, .key = "k"}, 2);
  window.Type("?");
  window.Press({.key = "F5"});
  window.Press({.control = true, .key = "Enter"});
  window.Press({.control = true, .shift = true, .key = "k"});
  CHECK(pressed == Texts{"Ctrl + K", "Ctrl + K", "?", "F5", "Ctrl + Enter", "Ctrl + Shift + K"});

  window.Click({.role = Role::kSelect});
  CHECK(window.Get({.role = Role::kSelect}).expanded);
  CHECK(window.active());
  window.Click({.name = "Large"});
  CHECK(chosen.Peek() == 2);
  CHECK_FALSE(window.Get({.role = Role::kSelect}).expanded);
  window.Press({.key = "Enter"});
  window.Press({.key = "Up"});
  window.Press({.key = "Enter"});
  CHECK(chosen.Peek() == 1);

  window.Click({.name = "Mail"}, {.button = MouseButton::kRight});
  CHECK(window.Has({.role = Role::kMenuItem, .name = "Reset"}));
  // What is behind the menu cannot be clicked.
  window.Click({.role = Role::kSelect});
  CHECK(f.TakeFailure().contains("an open menu"));
  window.Press({.key = "Escape"});
  CHECK_FALSE(window.Has({.role = Role::kMenuItem}));
  window.Click({.name = "Mail"}, {.button = MouseButton::kRight});
  window.Click({.name = "Reset"});
  CHECK(chosen.Peek() == 0);
  CHECK(f.failures->empty());
}

TEST_CASE("an input method writes, and the clipboard works") {
  Fixture f;
  const Signal<std::string> value("");
  const TestWindow window = f.Open([value] { return TextField({.value = value}); });
  window.Click({.role = Role::kTextField});
  window.Compose("vie");
  CHECK(value.Peek().empty());
  window.Compose("viê");
  window.Commit("việt");
  CHECK(value.Peek() == "việt");
  window.Press({.control = true, .key = "a"});
  window.Press({.control = true, .key = "c"});
  CHECK(f.test.clipboard() == "việt");
  f.test.SetClipboard("nam");
  window.Press({.key = "End"});
  window.Press({.control = true, .key = "v"});
  CHECK(value.Peek() == "việtnam");
  window.Click({.role = Role::kTextField}, {.count = 2});
  window.Type("A");
  CHECK(value.Peek() == "A");
  f.test.app().SetClipboard("by the app");
  CHECK(f.test.clipboard() == "by the app");
  CHECK(f.failures->empty());
}

TEST_CASE("what is out of view is scrolled to") {
  Fixture f;
  int clicks = 0;
  const TestWindow window = f.Open(
    [&clicks] {
      std::vector<Element> rows;
      rows.reserve(51);
      for (int i = 0; i < 50; ++i) {
        rows.push_back(Text("row " + std::to_string(i)));
      }
      rows.push_back(Button({.label = "Last", .on_click = [&clicks] { ++clicks; }}));
      return Scroll(Column({}, std::move(rows)));
    },
    {.size = {200, 200}});
  CHECK_FALSE(window.Get({.name = "Last"}).visible);
  window.Click({.name = "Last"});
  CHECK(clicks == 1);
  CHECK(window.Get({.name = "Last"}).visible);
  window.Scroll({.name = "Last"}, {.y = -10000});
  CHECK(window.Get({.name = "row 0"}).visible);
  CHECK_FALSE(window.Get({.name = "Last"}).visible);
  window.Resize({200, 3000});
  CHECK(window.size() == Size{200, 3000});
  CHECK(window.Get({.name = "Last"}).visible);
  CHECK(f.failures->empty());
}

TEST_CASE("a window that is not resizable keeps its size") {
  Fixture f;
  const TestWindow window =
    f.Open([] { return Text("text"); }, {.size = {300, 200}, .resizable = false});
  window.Resize({400, 100});
  CHECK(window.size() == Size{300, 200});
  CHECK(f.failures->empty());
}

TEST_CASE("a window is fullscreen when the app or the desktop wants it") {
  Fixture f;
  const Signal<bool> full(false);
  const auto build = [full] { return Text([full] { return full.get() ? "video" : "list"; }); };
  const WindowOptions options = {
    .size = {300, 200},
    .shortcuts = {{.keys = {.key = "F11"}, .on_press = [full] { full.set(!full.Peek()); }}},
    .fullscreen = full};
  SUBCASE("the app") {
    const TestWindow window = f.Open(build, options);
    CHECK_FALSE(window.fullscreen());
    window.Press({.key = "F11"});
    CHECK(window.fullscreen());
    CHECK(window.size() == Size{1920, 1080});
    CHECK(window.Has({.name = "video"}));
    window.Press({.key = "F11"});
    CHECK_FALSE(window.fullscreen());
    CHECK(window.size() == Size{300, 200});
  }
  SUBCASE("the desktop") {
    const TestWindow window = f.Open(build, options);
    window.SetFullscreen(true);
    CHECK(full.Peek());
    CHECK(window.Has({.name = "video"}));
    window.Resize({400, 250});
    CHECK(window.size() == Size{1920, 1080});
    window.SetFullscreen(false);
    CHECK_FALSE(full.Peek());
    CHECK(window.Has({.name = "list"}));
    CHECK(window.size() == Size{400, 250});
  }
  SUBCASE("from the start, and refused") {
    full.set(true);
    const TestWindow window = f.Open(build, options);
    CHECK(window.size() == Size{1920, 1080});
    window.SetFullscreen(false);
    CHECK_FALSE(full.Peek());
    CHECK(window.size() == Size{300, 200});
  }
  CHECK(f.failures->empty());
}

TEST_CASE("a window is maximized when the app or the desktop wants it") {
  Fixture f;
  const Signal<bool> full(false);
  const Signal<bool> maximized(true);
  const TestWindow window = f.Open(
    [] { return Text("text"); }, {.size = {300, 200}, .fullscreen = full, .maximized = maximized});
  CHECK(window.maximized());
  CHECK(window.size() == Size{1920, 1080});
  window.SetFullscreen(true);
  window.SetFullscreen(false);
  CHECK(window.size() == Size{1920, 1080});
  window.SetMaximized(false);
  CHECK_FALSE(window.maximized());
  CHECK_FALSE(maximized.Peek());
  CHECK(window.size() == Size{300, 200});
  window.SetMaximized(true);
  CHECK(maximized.Peek());
  // Told once it is not fullscreen any more, as on a real desktop.
  window.SetFullscreen(true);
  window.SetMaximized(false);
  CHECK(maximized.Peek());
  window.SetFullscreen(false);
  CHECK_FALSE(maximized.Peek());
  CHECK(window.size() == Size{300, 200});
  CHECK(f.failures->empty());
}

TEST_CASE("a click on a row does not hit the button in it") {
  Fixture f;
  const Signal<Texts> names(Texts{"a", "b", "c"});
  int removed = 0;
  Texts opened;
  const TestWindow window = f.Open([&, names] {
    return ListView(
      names, [](const std::string& name) { return name; },
      [&removed](const Signal<std::string>& name) {
        return Row({}, Grow(Text([name] { return name.get(); })),
                   Button({.label = "Remove", .on_click = [&removed] { ++removed; }}),
                   Grow(Text("")));
      },
      {.on_activate = [&opened](const std::string& name) { opened.push_back(name); }});
  });
  window.Click({.role = Role::kListItem, .name = "a"}, {.count = 2});
  CHECK(removed == 0);
  CHECK(opened == Texts{"a"});
  window.Within({.role = Role::kListItem, .name = "b"}).Click({.name = "Remove"});
  CHECK(removed == 1);
  CHECK(f.failures->empty());
}

TEST_CASE("a row is dragged to the place of another") {
  Fixture f;
  const Signal<Texts> names(Texts{"a", "b", "c"});
  const TestWindow window = f.Open([names] {
    return Reorderable(
      names, [](const std::string& name) { return name; },
      [](const Signal<std::string>& name) {
        return DragHandle(Text([name] { return name.get(); }));
      },
      {.on_move = [names](size_t from, size_t to) {
        names.Update([from, to](Texts& all) { MoveItem(all, from, to); });
      }});
  });
  window.Drag({.name = "a"}, {.name = "c"});
  f.test.Advance(1s);
  CHECK(names.Peek() == Texts{"b", "c", "a"});
  INFO(window.Tree());
  CHECK(f.failures->empty());
}

TEST_CASE("a slider is dragged by a distance, and a tooltip comes after a while") {
  Fixture f;
  const Signal<double> volume(0);
  const TestWindow window = f.Open([volume] {
    return Column({}, Slider({.value = volume, .accessible_name = "Volume"}),
                  Tooltip(Button({.label = "Send"}), "Sends it"));
  });
  window.DragBy({.role = Role::kSlider}, {.x = 100});
  CHECK(volume.Peek() > 0.5);
  CHECK(window.Get({.role = Role::kSlider}).value.value_or(0) == doctest::Approx(volume.Peek()));
  window.Hover({.name = "Send"});
  CHECK(window.Get({.name = "Send"}).description == "Sends it");
  f.test.Advance(2s);
  CHECK(f.failures->empty());
}

TEST_CASE("the mouse and a key are held until they are released") {
  Fixture f;
  int clicks = 0;
  const Signal<bool> hovered(false);
  const Signal<bool> pressed(false);
  const TestWindow window = f.Open([&clicks, hovered, pressed] {
    return Column(
      {}, HoverArea(
            hovered,
            Button({.label = "Send", .on_click = [&clicks] { ++clicks; }, .pressed = pressed})));
  });
  window.MoveMouse({.x = 1});
  CHECK(f.TakeFailure() == "the mouse is not in the window \"test\"");
  window.HoldMouse({.name = "Send"});
  CHECK(clicks == 0);
  CHECK(pressed.Peek());
  f.test.Advance(5s);
  CHECK(pressed.Peek());
  window.ReleaseMouse();
  CHECK_FALSE(pressed.Peek());
  CHECK(clicks == 1);
  // Back on it before it is let go, and then not.
  window.HoldMouse({.name = "Send"});
  window.MoveMouse({.y = 10000});
  CHECK_FALSE(hovered.Peek());
  window.MoveMouse({.y = -10000});
  window.ReleaseMouse();
  CHECK(clicks == 2);
  window.HoldMouse({.name = "Send"});
  window.MoveMouse({.y = 100});
  window.ReleaseMouse();
  CHECK(clicks == 2);
  window.HoldMouse({.name = "Send"});
  window.LeaveMouse();
  CHECK_FALSE(hovered.Peek());
  window.Hover({.name = "Send"});
  CHECK(hovered.Peek());
  window.MoveMouse({.y = 10000});  // Out of the window.
  CHECK_FALSE(hovered.Peek());
  window.ReleaseMouse();
  CHECK_FALSE(f.TakeFailure().empty());
  CHECK(clicks == 2);
  // Space clicks once it is up.
  window.HoldKey({.key = " "});
  CHECK(clicks == 2);
  CHECK(pressed.Peek());
  window.ReleaseKey();
  CHECK(clicks == 3);
  CHECK_FALSE(pressed.Peek());
  window.ReleaseKey();
  CHECK(clicks == 3);
  CHECK(f.failures->empty());
}

TEST_CASE("controls over a video hide while the mouse rests") {
  Fixture f;
  const VideoStream feed = VideoStream::Create(f.test.app());
  const Signal<bool> used(false);
  int below = 0;
  const TestWindow window = f.Open([&feed, used, &below] {
    return HoverArea({.hovered = used, .idle_after = 3s},
                     Stack({.horizontal = Align::kStart, .vertical = Align::kStart}, Video(feed),
                           Clickable({.on_click = [&below] { ++below; }},
                                     Box({.width = 300, .height = 200}, Text("below"))),
                           Fade(used, Button({.label = "Play"}))));
  });
  CHECK_FALSE(window.Has({.name = "Play"}));
  window.Click({.role = Role::kButton, .name = "below"});
  CHECK(below == 1);
  CHECK(window.Has({.name = "Play"}));
  window.Click({.name = "Play"});
  CHECK(below == 1);
  f.test.Advance(2900ms);
  CHECK(window.Has({.name = "Play"}));
  window.MoveMouse({.x = 1});
  f.test.Advance(2900ms);
  CHECK(window.Has({.name = "Play"}));
  // It stays while it is held.
  window.HoldMouse({.name = "Play"});
  f.test.Advance(10s);
  CHECK(window.Has({.name = "Play"}));
  window.ReleaseMouse();
  f.test.Advance(3s);
  CHECK_FALSE(window.Has({.name = "Play"}));
  window.MoveMouse({.x = 1});
  CHECK(window.Has({.name = "Play"}));
  CHECK(f.failures->empty());
}

TEST_CASE("files are dropped where they are taken") {
  Fixture f;
  Texts dropped;
  const TestWindow window = f.Open([&dropped] {
    return Column(
      {},
      DropArea({.on_drop = [&dropped](const Texts& paths) { dropped = paths; }}, Text("Drop here")),
      Text("Not here"));
  });
  window.DropFiles({.name = "Drop here"}, {"/a.txt", "/b.txt"});
  CHECK(dropped == Texts{"/a.txt", "/b.txt"});
  dropped.clear();
  window.DropFiles({.name = "Not here"}, {"/a.txt"});
  CHECK(f.TakeFailure() == "nothing takes files there");
  CHECK(dropped.empty());
}

TEST_CASE("several windows, of which one is active") {
  Fixture f;
  const Signal<bool> dirty(true);
  const Signal<bool> open(true);
  const WindowHandle handle;
  const TestWindow first = f.Open([] { return TextField({.value = Signal<std::string>("")}); },
                                  {.title = "first", .handle = handle});
  const TestWindow second =
    f.Open([] { return Text("text"); },
           {.open = open, .on_close = [dirty] { return !dirty.Peek(); }, .title = "second"});
  CHECK(f.test.windows().size() == 2);
  CHECK(second.active());
  CHECK_FALSE(first.active());
  first.Type("a");
  CHECK(f.TakeFailure() == "the window \"first\" is not active, so it gets no keys");
  f.test.window();
  CHECK(f.TakeFailure() == "2 windows are open. All windows:\n  \"first\"\n  \"second\"\n");
  CHECK(f.test.window("first").title() == "first");
  f.test.window("third");
  CHECK(f.TakeFailure().starts_with("0 windows with the title \"third\" are open"));

  first.Click({.role = Role::kTextField});
  CHECK(first.active());
  CHECK(handle.active());
  first.Type("a");
  CHECK(first.Get({.role = Role::kTextField}).text == "a");
  second.SetActive(true);
  CHECK_FALSE(handle.active());
  handle.Activate();
  f.test.Settle();
  CHECK(first.active());
  first.SetActive(false);
  CHECK_FALSE(first.active());

  second.Close();
  CHECK(second.is_open());
  dirty.set(false);
  second.SetActive(true);
  second.Close();
  CHECK_FALSE(second.is_open());
  CHECK_FALSE(open.Peek());
  CHECK(second.title().empty());
  CHECK_FALSE(second.Has({}));
  CHECK(f.failures->empty());
  second.Click({.name = "text"});
  CHECK(f.TakeFailure() == "the window is closed");
  CHECK(f.test.window().title() == "first");
  CHECK(first.active());  // The one below.
}

TEST_CASE("the system around the app is played by the test") {
  Fixture f;
  std::optional<FilesResult> files;
  std::optional<FileResult> file;
  int told = 0;
  f.Open([] { return Text("text"); });
  App& app = f.test.app();

  CHECK_FALSE(f.test.file_dialog());
  app.OpenFiles({.title = "Attach"}, [&files](FilesResult result) { files = std::move(result); });
  app.SaveFile({.title = "Save", .name = "a.eml"},
               [&file](FileResult result) { file = std::move(result); });
  REQUIRE(f.test.file_dialog());
  CHECK(f.test.file_dialog()->title == "Attach");
  CHECK(f.test.file_dialog()->multiple);
  f.test.AnswerFileDialog(Texts{"/a", "/b"});
  REQUIRE((files && *files));
  CHECK(**files == Texts{"/a", "/b"});
  CHECK(f.test.file_dialog()->name == "a.eml");
  CHECK(f.test.file_dialog()->save);
  f.test.AnswerFileDialog(Texts{});
  REQUIRE((file && *file));
  CHECK_FALSE(**file);
  f.test.AnswerFileDialog(Texts{});
  CHECK(f.TakeFailure() == "no file dialog is open");

  const std::filesystem::path path =
    std::filesystem::temp_directory_path() / "mimikit_testing_test.txt";
  std::ofstream(path) << "text";
  app.OpenUrl("https://example.org",
              [&told](const std::expected<void, Error>& result) { told += result ? 1 : 0; });
  app.OpenPath(path.string());
  CHECK(f.test.TakeOpened() ==
        Texts{"https://example.org", std::filesystem::canonical(path).string()});
  CHECK(f.test.TakeOpened().empty());
  CHECK(told == 1);
  std::filesystem::remove(path);

  CHECK_FALSE(app.dark().Peek());
  f.test.SetDark(true);
  f.test.SetReducedMotion(true);
  CHECK(app.dark().Peek());
  CHECK(app.reduced_motion().Peek());
  CHECK(f.failures->empty());
}

TEST_CASE("a zoomed window is used where it is shown") {
  Fixture f({.zoom = 2});
  int clicks = 0;
  const TestWindow window = f.Open([&clicks] {
    return Column({}, Text("text"), Button({.label = "Send", .on_click = [&clicks] { ++clicks; }}));
  });
  window.Click({.name = "Send"});
  CHECK(clicks == 1);
  CHECK(f.failures->empty());
}

TEST_CASE("the pointer stays where it is on the screen while the zoom changes") {
  const Signal<float> zoom(1.0F);
  const Signal<bool> first(false);
  const Signal<bool> second(false);
  Fixture f({.zoom = zoom});
  const TestWindow window = f.Open([first, second] {
    return Column({}, HoverArea(first, Box({.height = 100}, Text("first"))),
                  HoverArea(second, Box({.height = 100}, Text("second"))));
  });
  window.Hover({.name = "second"});
  CHECK(!first.Peek());
  CHECK(second.Peek());
  zoom.set(2);
  f.test.Advance(0ms);
  CHECK(first.Peek());
  CHECK(!second.Peek());
  CHECK(f.failures->empty());
}

TEST_CASE("what is posted runs before a timer that is due, as in a window") {
  Fixture f;
  std::vector<std::string> ran;
  f.test.app().PostAfter(0ms, [&ran] { ran.emplace_back("timer"); });
  f.test.app().Post([&ran] { ran.emplace_back("task"); });
  f.test.Advance(0ms);
  CHECK(ran == std::vector<std::string>{"task", "timer"});
}

TEST_CASE("a test may wait without a limit") {
  Fixture f;
  bool done = false;
  f.test.app().Post([&done] { done = true; });
  CHECK(f.test.WaitUntil([&done, calls = 0]() mutable { return done && ++calls > 1; },
                         std::chrono::milliseconds::max()));
}

TEST_CASE("a TestApp may be moved, and its App stays") {
  Fixture f;
  App& app = f.test.app();
  const TestWindow window = f.Open([] { return Text("text"); });
  TestApp moved = std::move(f.test);
  CHECK(&moved.app() == &app);
  CHECK(window.Has({.name = "text"}));
}

TEST_CASE("what is under a scrollbar is not clicked there") {
  Fixture f;
  int clicks = 0;
  for (const float width : {8.0F, 40.0F}) {
    CAPTURE(width);
    clicks = 0;
    const TestWindow window = f.Open(
      [&clicks, width] {
        return Scroll(
          Column({},
                 Row({}, Grow(Text("")),
                     Clickable({.on_click = [&clicks] { ++clicks; }, .accessible_name = "edge"},
                               Box({.width = width, .height = 20}, Text("")))),
                 Box({.height = 1000}, Text(""))));
      },
      {.size = {200, 200}});
    window.Click({.name = "edge"});
    if (width == 8) {
      CHECK(clicks == 0);
      CHECK(f.TakeFailure().contains("cannot be reached with the mouse"));
    } else {
      CHECK(clicks == 1);
      CHECK(f.failures->empty());
    }
  }
}

TEST_CASE("what comes under the mouse when it arrives is not clicked instead") {
  Fixture f;
  int opened = 0;
  int deleted = 0;
  const Signal<bool> hovered(false);
  const TestWindow window = f.Open([&, hovered] {
    return Column(
      {.align = Align::kStart},
      HoverArea(hovered,
                Stack({},
                      Clickable({.on_click = [&opened] { ++opened; }, .accessible_name = "row"},
                                Box({.width = 44, .height = 34}, Text(""))),
                      If(hovered, [&deleted] {
                        return Box({.width = 40, .height = 30},
                                   Button({.label = "X", .on_click = [&deleted] { ++deleted; }}));
                      }))));
  });
  window.Click({.name = "row"});
  CHECK(opened == 1);
  CHECK(deleted == 0);
  window.Click({.name = "X"});
  CHECK(deleted == 1);
  CHECK(f.failures->empty());
}

TEST_CASE("fingers on the touchpad scroll and swipe") {
  Fixture f;
  int archived = 0;
  const TestWindow window = f.Open([&archived] {
    return Swipeable({.trailing = {{.label = "Archive", .on_action = [&archived] { ++archived; }}}},
                     Box({.width = 400, .height = 60}, Text("mail")));
  });
  CHECK_FALSE(window.Get({.name = "Archive"}).visible);
  window.Scroll({.name = "mail"}, {.x = 100});
  f.test.Advance(1s);
  CHECK(window.Get({.name = "Archive"}).visible);
  window.Click({.name = "Archive"});
  CHECK(archived == 1);
  CHECK(f.failures->empty());
}

TEST_CASE("text that would go to another window is a failure") {
  Fixture f;
  const TestWindow window = f.Open([&f] {
    return TextField({.on_submit = [&f] {
      f.test.app().OpenWindow({.title = "other"}, [] { return Text("other"); });
    }});
  });
  window.Click({.role = Role::kTextField});
  window.Type("a\nbcd");
  CHECK(f.TakeFailure() == "the window is no longer active, so \"bcd\" was not typed");
  window.SetActive(true);
  window.Type("b\n");
  CHECK(f.failures->empty());
}

TEST_CASE("a closed window leaves the front to the one used before it") {
  Fixture f;
  const auto text = [] { return Text("text"); };
  const TestWindow first = f.Open(text, {.title = "first"});
  const TestWindow second = f.Open(text, {.title = "second"});
  first.SetActive(true);
  const TestWindow third = f.Open(text, {.title = "third"});
  third.Close();
  CHECK(first.active());
  first.Close();
  CHECK(second.active());
}

TEST_CASE("a drag ends where the user can see it") {
  Fixture f;
  const TestWindow window = f.Open(
    [] {
      return Scroll(
        Column({}, Button({.label = "from"}), Box({.height = 600}, Text("")), Text("to")));
    },
    {.size = {200, 200}});
  window.Drag({.name = "from"}, {.name = "to"});
  CHECK(f.TakeFailure() == "the widget \"to\" to drag to is out of view, or something covers it");
}

TEST_CASE("one of several choices is clicked") {
  Fixture f;
  const Signal<int> tab(0);
  const Signal<int> color(0);
  const auto dot = [] { return Box({.width = 30, .height = 30}, Text("")); };
  const TestWindow window = f.Open([tab, color, dot] {
    return Column({}, Segmented({.items = {"one", "two"}, .selected = tab}),
                  ChoiceGrid({.items = {{"red", dot}, {"blue", dot}}, .selected = color}));
  });
  window.Click({.name = "two"});
  CHECK(tab.Peek() == 1);
  window.Click({.name = "blue"});
  CHECK(color.Peek() == 1);
  CHECK(f.failures->empty());
}

TEST_CASE("a window that a click makes active may look different then") {
  Fixture f;
  int clicks = 0;
  const WindowHandle handle;
  const TestWindow window = f.Open(
    [&clicks, handle] {
      return Column({},
                    If([handle] { return handle.active(); },
                       [] { return Box({.height = 100}, Text("banner")); }),
                    Button({.label = "Go", .on_click = [&clicks] { ++clicks; }}));
    },
    {.title = "first", .handle = handle});
  f.Open([] { return Text("text"); }, {.title = "second"});
  CHECK_FALSE(window.Has({.name = "banner"}));
  window.Click({.name = "Go"});
  CHECK(clicks == 1);
  CHECK(window.active());
  CHECK(f.failures->empty());
}

TEST_CASE("a drag does not end on what is covered") {
  Fixture f;
  const Signal<double> value(0);
  const TestWindow window = f.Open([value] {
    return Column(
      {}, Text("behind"), Dialog({.open = Signal<bool>(true), .title = "Volume"}, [value] {
        return Column({}, Slider({.value = value, .accessible_name = "slider"}), Text("end"));
      }));
  });
  window.Drag({.name = "slider"}, {.name = "behind"});
  CHECK(f.TakeFailure().starts_with("the widget \"behind\" to drag to"));
  CHECK(value.Peek() == 0);
  window.Drag({.name = "slider"}, {.name = "end"});
  CHECK(value.Peek() > 0);
  CHECK(f.failures->empty());
}

}  // namespace
}  // namespace mimikit::testing
