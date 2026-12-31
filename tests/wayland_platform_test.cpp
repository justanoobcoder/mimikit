#include "platform/wayland/wayland_platform.hpp"

#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <wayland-client.h>

#include "core/text_input.hpp"
#include "fake_compositor.hpp"
#include "platform/platform.hpp"
#include "text/text_editor.hpp"
#include "xdg-shell-server-protocol.h"

namespace mimikit {
namespace {

using testing::FakeCompositor;
using testing::FakeState;

// Nothing here may reach the user's session bus. The tests that need a bus start their own.
[[maybe_unused]] const int kNoSessionBus =
  setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/bus", 1);

// Records a window's events and ends `Run` after each.
class Recorder final : public WindowDelegate {
 public:
  explicit Recorder(Platform& platform) : platform_(platform) {}

  void OnConfigure(const WindowMetrics& metrics) override {
    configures.push_back(metrics);
    platform_.Quit();
  }
  void OnFrameDone() override {
    ++frames_done;
    platform_.Quit();
  }
  void OnCloseRequested() override {
    ++close_requests;
    if (on_close) {
      on_close();
    }
    platform_.Quit();
  }
  void OnFullscreen(bool fullscreen) override { told_fullscreen.push_back(fullscreen); }
  void OnMaximized(bool maximized) override { told_maximized.push_back(maximized); }
  void OnPointer(const PointerEvent& event) override {
    pointer_events.push_back(event);
    platform_.Quit();
  }
  void OnScroll(const ScrollEvent& event) override {
    scroll_events.push_back(event);
    platform_.Quit();
  }
  bool OnFilesOver(std::optional<Point> position) override {
    files_over.push_back(position);
    platform_.Quit();
    return position && position->x < 50;
  }
  void OnFilesDropped(Point position, const std::vector<std::string>& paths) override {
    dropped_at = position;
    dropped.push_back(paths);
    platform_.Quit();
  }
  void OnKey(const KeyEvent& event) override {
    key_events.push_back(event);
    if (on_key) {
      on_key(event);
    }
    platform_.Quit();
  }
  void OnFocusChange(bool focused) override {
    focus_changes.push_back(focused);
    platform_.Quit();
  }
  void OnTextInput(const TextInputEdit& edit) override {
    edits.push_back(edit);
    if (on_edit) {
      on_edit(edit);
    }
    platform_.Quit();
  }
  void OnTextInputLost() override {
    ++text_inputs_lost;
    platform_.Quit();
  }
  void OnPaste(const std::string& text) override {
    pasted.push_back(text);
    if (on_paste) {
      on_paste(text);
    }
    platform_.Quit();
  }

  std::vector<WindowMetrics> configures;
  int frames_done = 0;
  int close_requests = 0;
  std::vector<bool> told_fullscreen;
  std::vector<bool> told_maximized;
  std::vector<PointerEvent> pointer_events;
  std::vector<ScrollEvent> scroll_events;
  std::vector<std::optional<Point>> files_over;  // Taken in the left half.
  std::vector<std::vector<std::string>> dropped;
  Point dropped_at{};
  std::vector<KeyEvent> key_events;
  std::vector<bool> focus_changes;
  std::vector<TextInputEdit> edits;
  std::function<void(const TextInputEdit&)> on_edit;
  std::function<void(const KeyEvent&)> on_key;
  std::function<void(const std::string&)> on_paste;
  std::function<void()> on_close;
  int text_inputs_lost = 0;
  std::vector<std::string> pasted;

 private:
  Platform& platform_;
};

// Runs the event loop until something calls `Quit`, or fails the test after a few seconds.
std::expected<void, Error> Run(Platform& platform) {
  bool timed_out = false;
  std::expected<void, Error> result;
  {
    const std::jthread watchdog([&platform, &timed_out](const std::stop_token& stop) {
      std::mutex mutex;
      std::condition_variable_any stopped;
      std::unique_lock lock(mutex);
      stopped.wait_for(lock, stop, std::chrono::seconds(5), [] { return false; });
      if (!stop.stop_requested()) {
        platform.Post([&platform, &timed_out] {
          timed_out = true;
          platform.Quit();
        });
      }
    });
    result = platform.Run();
  }
  CHECK_FALSE(timed_out);
  return result;
}

// A keymap with the keys the tests press, so that no installed xkeyboard-config is needed. Its
// key codes are those of evdev plus 8.
constexpr const char* kKeymap = R"(xkb_keymap {
  xkb_keycodes {
    minimum = 8;
    maximum = 255;
    <ESC> = 9; <TAB> = 23; <RTRN> = 36; <LFSH> = 50; <AC01> = 38; <SPCE> = 65;
    <BKSP> = 22; <AD06> = 29; <AC03> = 40; <AB01> = 52; <AB02> = 53; <AB03> = 54; <AB04> = 55;
    <AB07> = 58; <KPDL> = 91; <DELE> = 119; <FK10> = 76; <COMP> = 135;
    <KP7> = 79; <KP8> = 80; <KP9> = 81; <KP4> = 83; <KP6> = 85; <KP1> = 87; <KP2> = 88;
    <KP3> = 89; <KPEN> = 104; <HOME> = 110; <UP> = 111; <PGUP> = 112; <LEFT> = 113;
    <RGHT> = 114; <END> = 115; <DOWN> = 116; <PGDN> = 117;
    <TLDE> = 49; <AE12> = 21; <FK01> = 67; <FK12> = 96; <AC11> = 48; <RALT> = 108;
  };
  xkb_types {
    type "ONE_LEVEL" { modifiers = none; map[none] = Level1; };
    type "TWO_LEVEL" { modifiers = Shift; map[Shift] = Level2; };
    type "ALT_GR" { modifiers = Mod5; map[Mod5] = Level2; };
  };
  xkb_compatibility {};
  xkb_symbols {
    key <ESC> { [ Escape ] };
    key <TAB> { type = "TWO_LEVEL", symbols[Group1] = [ Tab, ISO_Left_Tab ] };
    key <RTRN> { [ Return ] };
    key <LFSH> { repeat = no, symbols[Group1] = [ Shift_L ] };
    // The second group is Russian.
    key <AC01> { type = "TWO_LEVEL", symbols[Group1] = [ a, A ],
                 symbols[Group2] = [ Cyrillic_ef, Cyrillic_EF ] };
    key <AB03> { type = "TWO_LEVEL", symbols[Group1] = [ c, C ],
                 symbols[Group2] = [ Cyrillic_es, Cyrillic_ES ] };
    // A second Latin layout with another letter here, as Dvorak has.
    key <AB07> { symbols[Group1] = [ m ], symbols[Group2] = [ v ] };
    key <AC03> { type = "ALT_GR", symbols[Group1] = [ d, dstroke ] };
    key <AD06> { [ y ] };
    key <AB01> { [ z ] };
    key <AB02> { [ x ] };
    key <AB04> { [ v ] };
    key <BKSP> { [ BackSpace ] };
    key <DELE> { [ Delete ] };
    key <FK10> { [ F10 ] };
    key <COMP> { [ Menu ] };
    key <TLDE> { type = "TWO_LEVEL", symbols[Group1] = [ grave, asciitilde ] };
    key <AE12> { type = "TWO_LEVEL", symbols[Group1] = [ equal, plus ] };
    key <FK01> { [ F1 ] };
    key <FK12> { [ F12 ] };
    key <AC11> { [ dead_acute ] };
    key <RALT> { [ Multi_key ] };
    key <KPDL> { [ KP_Delete ] };
    key <SPCE> { type = "TWO_LEVEL", symbols[Group1] = [ space, nobreakspace ] };
    key <KP7> { [ KP_Home ] };
    key <KP8> { [ KP_Up ] };
    key <KP9> { [ KP_Prior ] };
    key <KP4> { [ KP_Left ] };
    key <KP6> { [ KP_Right ] };
    key <KP1> { [ KP_End ] };
    key <KP2> { [ KP_Down ] };
    key <KP3> { [ KP_Next ] };
    key <KPEN> { [ KP_Enter ] };
    key <HOME> { [ Home ] };
    key <UP> { [ Up ] };
    key <PGUP> { [ Prior ] };
    key <LEFT> { [ Left ] };
    key <RGHT> { [ Right ] };
    key <END> { [ End ] };
    key <DOWN> { [ Down ] };
    key <PGDN> { [ Next ] };
    modifier_map Shift { <LFSH> };
  };
};
)";

// Modifier masks, the same in every keymap.
constexpr uint32_t kShift = 1;
constexpr uint32_t kControl = 4;
constexpr uint32_t kAlt = 8;
constexpr uint32_t kSuper = 64;
constexpr uint32_t kAltGr = 128;  // Mod5.

// A compositor, a platform connected to it and one window the compositor has seen.
struct Session {
  explicit Session(const testing::FakeOptions& options = {}, float title_bar_height = 0)
      : compositor(options) {
    auto created = CreateWaylandPlatform();
    REQUIRE(created);
    platform = std::move(*created);
    recorder = std::make_unique<Recorder>(*platform);
    auto made = platform->CreateWindow({.app_id = "dev.example.test",
                                        .title = "Tiếng Việt",
                                        .size = {101, 51},
                                        .limits = {.min_size = {80, 40},
                                                   .title_bar_height = title_bar_height,
                                                   .title_bar_min_width = title_bar_height * 3}},
                                       recorder.get());
    REQUIRE(made);
    window = std::move(*made);
    Flush();
    REQUIRE(compositor.WaitFor([](const FakeState& state) { return state.commits == 1; }));
  }

  void Flush() const {
    wl_display_flush(static_cast<wl_display*>(window->native_surface().display));
  }

  // Does what the render thread does with a frame: the closure, then the commit of the present.
  void Present(std::move_only_function<void()> before_present,
               const PlatformWindow* target = nullptr) const {
    const NativeSurface native = (target != nullptr ? target : window.get())->native_surface();
    std::thread([&before_present, native] {
      before_present();
      wl_surface_commit(static_cast<wl_surface*>(native.surface));
      wl_display_flush(static_cast<wl_display*>(native.display));
    }).join();
  }

  // Handles everything the compositor has sent, and lets it handle what that made the client send.
  void Sync() {
    const size_t pongs = compositor.state().pongs.size();
    compositor.Ping(1);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (compositor.state().pongs.size() == pongs) {
      REQUIRE(std::chrono::steady_clock::now() < deadline);
      // Quits on the second turn of the loop, after events were read. A delegate may end `Run`
      // before that, so a task of an earlier round must not quit a later one.
      const int current = ++round;
      platform->Post([this, current] {
        platform->Post([this, current] {
          if (current == round) {
            platform->Quit();
          }
        });
      });
      REQUIRE(platform->Run());
    }
    ++round;
  }

  uint32_t Configure(int32_t width, int32_t height) {
    const uint32_t serial = compositor.Configure(width, height);
    CHECK(Run(*platform));
    return serial;
  }

  // Destroyed bottom up, as the platform requires of its windows.
  FakeCompositor compositor;
  std::unique_ptr<Platform> platform;
  std::unique_ptr<Recorder> recorder;
  std::unique_ptr<PlatformWindow> window;
  int round = 0;  // Of `Sync`.
};

TEST_CASE("the initial commit has no buffer and describes the window") {
  Session session;
  const FakeState state = session.compositor.state();
  CHECK(state.buffer_attaches == 0);
  CHECK(state.app_id == "dev.example.test");
  CHECK(state.min_size == std::pair{80, 40});
  CHECK(state.title == "Tiếng Việt");
  CHECK(state.decoration_mode == 2);  // Server side.
  CHECK(state.acked_serials.empty());
  CHECK(session.recorder->configures.empty());
}

TEST_CASE("the title changes while the window is open, and a long one is cut") {
  Session session;
  session.window->SetTitle("Ghi chú");
  session.Sync();
  CHECK(session.compositor.state().title == "Ghi chú");
  // Of 3 bytes each, so that the limit is inside of one.
  std::string title;
  for (int i = 0; i < 2000; ++i) {
    title += "ế";
  }
  session.window->SetTitle(title);
  session.Sync();
  CHECK(session.compositor.state().title == title.substr(0, 3999));
  CHECK(session.compositor.state().commits == 1);
}

TEST_CASE("a window that belongs to another one says so before it is shown") {
  Session session;
  Recorder recorder(*session.platform);
  const auto child =
    session.platform->CreateWindow({.size = {50, 50}, .parent = session.window.get()}, &recorder);
  REQUIRE(child);
  session.Sync();
  CHECK(session.compositor.state().parents == std::vector{0});
  CHECK(session.compositor.state().commits == 2);
}

TEST_CASE("a window is activated with the token that the app got") {
  Session session;
  session.window->Activate("given");
  session.Sync();
  CHECK(session.compositor.state().activations == std::vector<std::string>{"activate given 0"});
}

// It comes from other programs, and the compositor would end the connection.
TEST_CASE("a token that is too long for a message is ignored") {
  Session session;
  session.window->Activate(std::string(5000, 'a'));
  session.Sync();
  CHECK(session.compositor.state().activations.empty());
}

TEST_CASE("without a token the compositor is asked for one, for the latest input") {
  Session session({.keymap = kKeymap});
  Recorder recorder(*session.platform);
  auto other = session.platform->CreateWindow({.size = {50, 50}}, &recorder);
  REQUIRE(other);
  std::vector<std::string> expected;
  SUBCASE("in a window with the keyboard") {
    session.Sync();
    session.compositor.Target(0);
    session.compositor.KeyboardEnter();
    const uint32_t serial = session.compositor.Key(KEY_A, true);
    session.Sync();
    (*other)->Activate({});
    expected = {"token " + std::to_string(serial) + " 0", "activate token0 1"};
  }
  SUBCASE("without any") {
    (*other)->Activate({});
    expected = {"token", "activate token0 1"};
  }
  SUBCASE("only the latest one counts") {
    (*other)->Activate({});
    (*other)->Activate({});
    expected = {"token", "token", "activate token1 1"};
  }
  SUBCASE("for a window that closes before the answer") {
    (*other)->Activate({});
    other->reset();
    expected = {"token"};
  }
  session.Sync();
  session.Sync();
  CHECK(session.compositor.state().activations == expected);
}

TEST_CASE("without xdg-activation nothing happens") {
  Session session({.activation = false});
  session.window->Activate("given");
  session.window->Activate({});
  session.Sync();
  CHECK(session.compositor.state().activations.empty());
}

TEST_CASE("the first window gets the token that the app was started with, and children do not") {
  setenv("XDG_ACTIVATION_TOKEN", "launch", 1);
  Session session;
  CHECK(std::getenv("XDG_ACTIVATION_TOKEN") == nullptr);
  Recorder recorder(*session.platform);
  const auto second = session.platform->CreateWindow({.size = {50, 50}}, &recorder);
  REQUIRE(second);
  session.Sync();
  CHECK(session.compositor.state().activations == std::vector<std::string>{"activate launch 0"});
}

TEST_CASE("a configure is acked by the frame that follows it, and frame done comes back") {
  Session session;
  const uint32_t serial = session.Configure(0, 0);
  REQUIRE(session.recorder->configures.size() == 1);
  CHECK(session.recorder->configures[0] ==
        WindowMetrics{.size = {101, 51}, .pixel_size = {101, 51}, .scale = 1});

  // The first frame is dropped before it is drawn, so the second one carries the ack.
  const auto dropped = session.window->PrepareCommit();
  session.Present(session.window->PrepareCommit());
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 2; }));
  CHECK(session.compositor.state().acked_serials == std::vector{serial});
  CHECK(session.compositor.state().frame_requests == 1);

  session.compositor.FinishFrames();
  CHECK(Run(*session.platform));
  CHECK(session.recorder->frames_done == 1);

  // A serial is acked once.
  session.Present(session.window->PrepareCommit());
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 3; }));
  CHECK(session.compositor.state().acked_serials == std::vector{serial});
}

TEST_CASE("a frame carries the state it was made for, not a newer one") {
  Session session;
  const uint32_t first = session.Configure(200, 100);
  auto frame = session.window->PrepareCommit();
  const uint32_t second = session.Configure(300, 150);

  session.Present(std::move(frame));
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 2; }));
  CHECK(session.compositor.state().acked_serials == std::vector{first});
  CHECK(session.compositor.state().viewport_destination == std::pair<int32_t, int32_t>{200, 100});

  session.Present(session.window->PrepareCommit());
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 3; }));
  CHECK(session.compositor.state().acked_serials == std::vector{first, second});
  CHECK(session.compositor.state().viewport_destination == std::pair<int32_t, int32_t>{300, 150});
}

TEST_CASE("a detached delegate hears nothing more") {
  Session session;
  session.Configure(0, 0);
  session.Present(session.window->PrepareCommit());
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 2; }));
  session.window->DetachDelegate();

  session.compositor.Configure(300, 150);
  session.compositor.PreferredScale(180);
  session.compositor.FinishFrames();
  session.compositor.Close();
  // The pong shows that the events before the ping were handled.
  session.compositor.Ping(9);
  std::function<void()> until_pong = [&] {
    if (session.compositor.state().pongs.empty()) {
      session.platform->Post([&] { until_pong(); });
    } else {
      session.platform->Quit();
    }
  };
  session.platform->Post([&] { until_pong(); });
  CHECK(Run(*session.platform));
  CHECK(session.recorder->configures.size() == 1);
  CHECK(session.recorder->frames_done == 0);
  CHECK(session.recorder->close_requests == 0);
}

TEST_CASE("a size from the compositor is kept when the next configure leaves it open") {
  Session session;
  session.Configure(640, 0);
  const uint32_t serial = session.Configure(0, 0);
  REQUIRE(session.recorder->configures.size() == 2);
  // Unchanged metrics are reported too, because the configure waits for a frame.
  CHECK(session.recorder->configures[0] == session.recorder->configures[1]);
  CHECK(session.recorder->configures[1].size == Size{640, 51});

  session.Present(session.window->PrepareCommit());
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 2; }));
  CHECK(session.compositor.state().acked_serials == std::vector{serial});
}

TEST_CASE("a fractional scale sizes the buffer and the viewport") {
  Session session;
  session.compositor.PreferredScale(150);
  session.Configure(0, 0);
  // The scale sent before the first configure was only stored.
  REQUIRE(session.recorder->configures.size() == 1);
  CHECK(session.recorder->configures[0] ==
        WindowMetrics{.size = {101, 51}, .pixel_size = {126, 64}, .scale = 1.25F});
  session.Present(session.window->PrepareCommit());
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 2; }));
  CHECK(session.compositor.state().viewport_destination == std::pair<int32_t, int32_t>{101, 51});

  session.compositor.PreferredScale(180);
  CHECK(Run(*session.platform));
  REQUIRE(session.recorder->configures.size() == 2);
  CHECK(session.recorder->configures[1].pixel_size == PixelSize{152, 77});

  // The same scale again changes nothing.
  session.compositor.PreferredScale(180);
  session.compositor.Close();
  CHECK(Run(*session.platform));
  CHECK(session.recorder->configures.size() == 2);
}

TEST_CASE("close requests reach the delegate and pings are answered") {
  Session session;
  session.compositor.Ping(7);
  session.compositor.Close();
  CHECK(Run(*session.platform));
  CHECK(session.recorder->close_requests == 1);
  CHECK(session.compositor.WaitFor(
    [](const FakeState& state) { return state.pongs == std::vector<uint32_t>{7}; }));
}

TEST_CASE("a window destroyed with a frame pending hears nothing more") {
  Session session;
  session.Configure(0, 0);
  session.Present(session.window->PrepareCommit());
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 2; }));

  // From a posted task, as the window's documentation asks.
  session.platform->Post([&session] {
    session.window.reset();
    session.platform->Quit();
  });
  CHECK(Run(*session.platform));
  REQUIRE(
    session.compositor.WaitFor([](const FakeState& state) { return state.destroyed.size() == 6; }));
  CHECK(session.compositor.state().destroyed ==
        std::vector<std::string>{"wp_fractional_scale_v1", "wp_viewport",
                                 "zxdg_toplevel_decoration_v1", "xdg_toplevel", "xdg_surface",
                                 "wl_surface"});

  session.compositor.FinishFrames();
  session.platform->Post([&session] { session.platform->Quit(); });
  CHECK(Run(*session.platform));
  CHECK(session.recorder->frames_done == 0);
}

TEST_CASE("the optional globals may be missing") {
  Session session({.viewporter = false, .fractional_scale = false, .decoration = false});
  const uint32_t serial = session.Configure(200, 100);
  REQUIRE(session.recorder->configures.size() == 1);
  CHECK(session.recorder->configures[0].size == Size{200, 100});
  CHECK(session.recorder->configures[0].pixel_size == PixelSize{200, 100});
  session.Present(session.window->PrepareCommit());
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 2; }));
  CHECK(session.compositor.state().acked_serials == std::vector{serial});
  CHECK(session.compositor.state().decoration_mode == 0);
}

TEST_CASE("a viewporter without fractional scales is not used") {
  Session session({.fractional_scale = false});
  session.Configure(0, 0);
  session.Present(session.window->PrepareCommit());
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 2; }));
  CHECK(session.compositor.state().viewport_destination == std::pair<int32_t, int32_t>{0, 0});
}

TEST_CASE("a compositor without the required globals is an error") {
  SUBCASE("wl_compositor") {
    const FakeCompositor compositor({.compositor = false});
    const auto platform = CreateWaylandPlatform();
    REQUIRE_FALSE(platform);
    CHECK(platform.error().message.contains("wl_compositor"));
  }
  SUBCASE("xdg_wm_base") {
    const FakeCompositor compositor({.wm_base_version = 0});
    const auto platform = CreateWaylandPlatform();
    REQUIRE_FALSE(platform);
    CHECK(platform.error().message.contains("xdg_wm_base"));
  }
}

TEST_CASE("no compositor is an error") {
  REQUIRE(unsetenv("WAYLAND_SOCKET") == 0);
  REQUIRE(setenv("WAYLAND_DISPLAY", "/nonexistent/wayland-0", 1) == 0);
  CHECK_FALSE(CreateWaylandPlatform());
}

TEST_CASE("a lost connection ends Run with an error") {
  Session session;
  session.compositor.Disconnect();
  const auto result = Run(*session.platform);
  REQUIRE_FALSE(result);
  CHECK(result.error().message.contains("lost the connection"));
}

TEST_CASE("a protocol error names the interface and the code") {
  Session session;
  session.compositor.PostSurfaceError(3);
  const auto result = Run(*session.platform);
  REQUIRE_FALSE(result);
  CHECK(result.error().message == "Wayland protocol error on xdg_surface, code 3");
}

// A session whose window may get input, with the pointer and keyboard already made.
struct InputSession : Session {
  explicit InputSession(const testing::FakeOptions& options = {.keymap = kKeymap})
      : Session(options) {
    Configure(0, 0);
    Sync();
  }

  // Sends one pointer frame's events, then handles them.
  void Frame() {
    compositor.PointerFrame();
    Sync();
  }

  void Press(uint32_t key) {
    compositor.Key(key, true);
    compositor.Key(key, false);
  }

  const std::vector<PointerEvent>& pointer() const { return recorder->pointer_events; }
  const std::vector<ScrollEvent>& scrolls() const { return recorder->scroll_events; }
  const std::vector<KeyEvent>& keys() const { return recorder->key_events; }
  const std::vector<bool>& focus() const { return recorder->focus_changes; }
};

void CheckPointer(const PointerEvent& event, PointerAction action, Point position,
                  PointerButton button = PointerButton::kNone) {
  CHECK(event.kind == PointerKind::kMouse);
  CHECK(event.id == 0);
  CHECK(event.action == action);
  if (action != PointerAction::kLeave) {
    CHECK(event.position == position);
  }
  CHECK(event.button == button);
}

TEST_CASE("the pointer enters, moves, clicks and leaves") {
  InputSession session;
  session.compositor.PointerEnter(10, 20);
  session.Frame();
  session.compositor.PointerMotion(11.5, 21);
  session.Frame();
  session.compositor.PointerButton(BTN_LEFT, true);
  session.Frame();
  // Outside the window, which the held button allows.
  session.compositor.PointerMotion(-30, 400);
  session.Frame();
  session.compositor.PointerButton(BTN_LEFT, false);
  session.Frame();
  session.compositor.PointerLeave();
  session.Frame();

  REQUIRE(session.pointer().size() == 6);
  CheckPointer(session.pointer()[0], PointerAction::kMove, {10, 20});
  CheckPointer(session.pointer()[1], PointerAction::kMove, {11.5F, 21});
  CheckPointer(session.pointer()[2], PointerAction::kPress, {11.5F, 21}, PointerButton::kPrimary);
  CheckPointer(session.pointer()[3], PointerAction::kMove, {-30, 400});
  CheckPointer(session.pointer()[4], PointerAction::kRelease, {-30, 400}, PointerButton::kPrimary);
  CheckPointer(session.pointer()[5], PointerAction::kLeave, {});
}

TEST_CASE("the other buttons are told apart") {
  InputSession session;
  session.compositor.PointerEnter(1, 2);
  session.compositor.PointerButton(BTN_RIGHT, true);
  session.compositor.PointerButton(BTN_MIDDLE, true);
  session.compositor.PointerButton(BTN_SIDE, true);
  session.Frame();
  REQUIRE(session.pointer().size() == 4);
  CHECK(session.pointer()[1].button == PointerButton::kSecondary);
  CHECK(session.pointer()[2].button == PointerButton::kMiddle);
  CHECK(session.pointer()[3].button == PointerButton::kOther);
}

TEST_CASE("pointer events wait for their frame") {
  InputSession session;
  session.compositor.PointerEnter(1, 2);
  session.compositor.PointerButton(BTN_LEFT, true);
  session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 5);
  session.Sync();
  CHECK(session.pointer().empty());
  CHECK(session.scrolls().empty());
  session.Frame();
  REQUIRE(session.pointer().size() == 2);
  CHECK(session.pointer()[0].action == PointerAction::kMove);
  CHECK(session.pointer()[1].action == PointerAction::kPress);
  CHECK(session.scrolls().size() == 1);
}

TEST_CASE("a pointer too old for frames delivers at once") {
  InputSession session({.seat_version = 4, .keymap = kKeymap});
  session.compositor.PointerEnter(1, 2);
  session.compositor.PointerButton(BTN_LEFT, true);
  session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 5);
  session.compositor.PointerAxis(WL_POINTER_AXIS_HORIZONTAL_SCROLL, -3);
  session.compositor.PointerLeave();
  session.Sync();
  REQUIRE(session.pointer().size() == 3);
  CHECK(session.pointer()[2].action == PointerAction::kLeave);
  REQUIRE(session.scrolls().size() == 2);
  CHECK(session.scrolls()[0].delta == Point{0, 5});
  CHECK(session.scrolls()[1].delta == Point{-3, 0});
}

TEST_CASE("a wheel scrolls by notches, not by the axis value") {
  SUBCASE("in 120ths, from version 8") {
    InputSession session;
    session.compositor.PointerEnter(3, 4);
    session.Frame();
    // A high resolution wheel: two parts of a notch in one frame.
    session.compositor.PointerAxisValue120(WL_POINTER_AXIS_VERTICAL_SCROLL, 30);
    session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 3.75);
    session.compositor.PointerAxisValue120(WL_POINTER_AXIS_VERTICAL_SCROLL, 30);
    session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 3.75);
    session.compositor.PointerAxisValue120(WL_POINTER_AXIS_HORIZONTAL_SCROLL, -120);
    session.compositor.PointerAxis(WL_POINTER_AXIS_HORIZONTAL_SCROLL, -15);
    session.Frame();
    REQUIRE(session.scrolls().size() == 1);
    CHECK(session.scrolls()[0].position == Point{3, 4});
    CHECK(session.scrolls()[0].delta == Point{-48, 24});
    CHECK(session.scrolls()[0].wheel);
  }
  SUBCASE("in whole steps, before version 8") {
    InputSession session({.seat_version = 5, .keymap = kKeymap});
    session.compositor.PointerEnter(3, 4);
    session.compositor.PointerAxisDiscrete(WL_POINTER_AXIS_VERTICAL_SCROLL, -2);
    session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, -30);
    session.Frame();
    REQUIRE(session.scrolls().size() == 1);
    CHECK(session.scrolls()[0].delta == Point{0, -96});
    CHECK(session.scrolls()[0].wheel);
  }
}

TEST_CASE("Shift turns the wheel to the side, but not the fingers") {
  constexpr uint32_t kShiftMask = 1;
  InputSession session;
  session.compositor.KeyboardEnter();
  session.compositor.Modifiers(kShiftMask);
  session.compositor.PointerEnter(3, 4);
  session.compositor.PointerAxisValue120(WL_POINTER_AXIS_VERTICAL_SCROLL, 120);
  session.Frame();
  session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 5);
  session.Frame();
  // A wheel that goes to the side by itself stays there.
  session.compositor.PointerAxisValue120(WL_POINTER_AXIS_HORIZONTAL_SCROLL, 120);
  session.Frame();
  // The other modifiers change nothing, nor does Shift once the keyboard is elsewhere.
  session.compositor.KeyboardLeave();
  session.compositor.PointerAxisValue120(WL_POINTER_AXIS_VERTICAL_SCROLL, 120);
  session.Frame();
  REQUIRE(session.scrolls().size() == 4);
  CHECK(session.scrolls()[0].delta == Point{48, 0});
  CHECK(session.scrolls()[0].wheel);
  CHECK(session.scrolls()[1].delta == Point{0, 5});
  CHECK(session.scrolls()[2].delta == Point{48, 0});
  CHECK(session.scrolls()[3].delta == Point{0, 48});
}

TEST_CASE("continuous scrolling takes the axis values, both in one event") {
  InputSession session;
  session.compositor.PointerEnter(3, 4);
  session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 2.5);
  session.compositor.PointerAxis(WL_POINTER_AXIS_HORIZONTAL_SCROLL, -1.25);
  session.Frame();
  REQUIRE(session.scrolls().size() == 1);
  CHECK(session.scrolls()[0].delta == Point{-1.25F, 2.5F});
  CHECK_FALSE(session.scrolls()[0].wheel);

  // Nothing of a frame carries over to the next.
  session.compositor.PointerAxis(WL_POINTER_AXIS_HORIZONTAL_SCROLL, 4);
  session.Frame();
  session.Frame();
  REQUIRE(session.scrolls().size() == 2);
  CHECK(session.scrolls()[1].delta == Point{4, 0});
}

// Fingers that move down by `step` every 10 ms, from `time` on, for `count` frames.
void Swipe(InputSession& session, int count, double step, uint32_t time,
           uint32_t source = WL_POINTER_AXIS_SOURCE_FINGER) {
  for (int i = 0; i < count; ++i) {
    session.compositor.PointerAxisSource(source);
    session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, step, time);
    session.compositor.PointerAxis(WL_POINTER_AXIS_HORIZONTAL_SCROLL, step / 4, time);
    session.Frame();
    time += 10;
  }
}

void Lift(InputSession& session, uint32_t time) {
  for (const uint32_t axis : {WL_POINTER_AXIS_VERTICAL_SCROLL, WL_POINTER_AXIS_HORIZONTAL_SCROLL}) {
    session.compositor.PointerAxisSource(WL_POINTER_AXIS_SOURCE_FINGER);
    session.compositor.PointerAxisStop(axis, time);
    session.Frame();
  }
}

TEST_CASE("fingers that leave the touchpad while they move say how fast they were") {
  InputSession session;
  session.compositor.PointerEnter(3, 4);
  uint32_t start = 1000;
  SUBCASE("") {}
  SUBCASE("while the time wraps around") { start = 0U - 95; }
  // Slow first, which is too long ago to count.
  Swipe(session, 5, 1, start - 200);
  Swipe(session, 20, 8, start);
  Lift(session, start + 200);
  // The stop of the second axis says nothing more.
  REQUIRE(session.scrolls().size() == 26);
  CHECK(session.scrolls()[24].velocity == Point{});
  CHECK(session.scrolls()[25].delta == Point{});
  CHECK(session.scrolls()[25].position == Point{3, 4});
  CHECK(session.scrolls()[25].velocity.y == doctest::Approx(800));
  CHECK(session.scrolls()[25].velocity.x == doctest::Approx(200));
  CHECK(session.scrolls()[24].fingers);
  CHECK_FALSE(session.scrolls()[24].lifted);
  CHECK(session.scrolls()[25].fingers);
  CHECK(session.scrolls()[25].lifted);
}

TEST_CASE("nothing goes on after fingers that rested, one movement, another window or no fingers") {
  InputSession session;
  session.compositor.PointerEnter(3, 4);
  size_t moves = 10;
  bool lifted = false;  // What was swiped still has to know.
  SUBCASE("rested") {
    lifted = true;
    Swipe(session, 10, 8, 1000);
    Lift(session, 1090 + 51);
  }
  SUBCASE("one movement") {
    moves = 1;
    lifted = true;
    Swipe(session, 1, 8, 1000);
    Lift(session, 1005);
  }
  SUBCASE("another window") {
    Swipe(session, 10, 8, 1000);
    session.compositor.PointerLeave();
    session.compositor.PointerEnter(3, 4);
    Lift(session, 1100);
  }
  SUBCASE("no window") {
    Swipe(session, 10, 8, 1000);
    session.compositor.PointerLeave();
    Lift(session, 1100);
    session.compositor.PointerEnter(3, 4);
    session.Frame();
  }
  SUBCASE("no fingers") {
    Swipe(session, 10, 8, 1000, WL_POINTER_AXIS_SOURCE_CONTINUOUS);
    Lift(session, 1100);
  }
  REQUIRE(session.scrolls().size() == moves + (lifted ? 1 : 0));
  CHECK(session.scrolls().back().lifted == lifted);
  CHECK(std::ranges::all_of(session.scrolls(),
                            [](const ScrollEvent& event) { return event.velocity == Point{}; }));
}

TEST_CASE("every entry sets the default cursor with its serial") {
  InputSession session;
  const uint32_t first = session.compositor.PointerEnter(1, 1);
  session.compositor.PointerLeave();
  const uint32_t second = session.compositor.PointerEnter(2, 2);
  session.Frame();
  // 1 is the default arrow.
  CHECK(session.compositor.state().cursor_shapes ==
        std::vector<std::pair<uint32_t, uint32_t>>{{first, 1}, {second, 1}});
}

TEST_CASE("a window's cursor is set while it has the pointer, and on every entry") {
  InputSession session;
  using Shapes = std::vector<std::pair<uint32_t, uint32_t>>;
  // 1 is the default arrow, 4 the hand, 9 the text cursor.
  const uint32_t first = session.compositor.PointerEnter(1, 1);
  session.Frame();
  session.window->SetCursor(CursorShape::kText);
  session.Sync();
  CHECK(session.compositor.state().cursor_shapes == Shapes{{first, 1}, {first, 9}});

  session.compositor.PointerLeave();
  session.Frame();
  // Only remembered without the pointer.
  session.window->SetCursor(CursorShape::kDefault);
  session.window->SetCursor(CursorShape::kText);
  session.Sync();
  CHECK(session.compositor.state().cursor_shapes.size() == 2);
  const uint32_t second = session.compositor.PointerEnter(2, 2);
  session.Frame();
  CHECK(session.compositor.state().cursor_shapes == Shapes{{first, 1}, {first, 9}, {second, 9}});
  session.window->SetCursor(CursorShape::kPointer);
  session.Sync();
  CHECK(session.compositor.state().cursor_shapes.back() == std::pair{second, 4U});

  session.window->SetCursor(CursorShape::kHidden);
  session.Sync();
  CHECK(session.compositor.state().cursor_shapes.back() == std::pair{second, 0U});
  session.window->SetCursor(CursorShape::kPointer);
  session.Sync();
  CHECK(session.compositor.state().cursor_shapes.back() == std::pair{second, 4U});
}

TEST_CASE("without cursor-shape the pointer works and no cursor is set") {
  InputSession session({.cursor_shape = false, .keymap = kKeymap});
  session.compositor.PointerEnter(1, 1);
  session.Frame();
  session.window->SetCursor(CursorShape::kText);
  session.window->SetCursor(CursorShape::kHidden);  // It could not be shown again.
  session.Sync();
  CHECK(session.pointer().size() == 1);
  CHECK(session.compositor.state().cursor_shapes.empty());
}

TEST_CASE("Shift+Tab is Tab with shift, and modifiers are reported") {
  InputSession session;
  session.compositor.KeyboardEnter();
  session.Press(KEY_TAB);
  session.compositor.Modifiers(kShift);
  session.Press(KEY_TAB);
  session.compositor.Modifiers(kControl | kAlt | kSuper);
  session.compositor.Key(KEY_A, true);
  session.Sync();
  REQUIRE(session.keys().size() == 5);
  CHECK(session.keys()[0].key == Key::kTab);
  CHECK(session.keys()[0].modifiers == KeyModifiers{});
  CHECK(session.keys()[0].pressed);
  CHECK_FALSE(session.keys()[1].pressed);
  CHECK(session.keys()[2].key == Key::kTab);
  CHECK(session.keys()[2].modifiers == KeyModifiers{.shift = true});
  CHECK(session.keys()[4].key == Key::kA);
  CHECK(session.keys()[4].modifiers == KeyModifiers{.control = true, .alt = true, .super = true});
}

TEST_CASE("the keys widgets act on are told apart, on the keypad too") {
  InputSession session;
  session.compositor.KeyboardEnter();
  const std::vector<std::pair<uint32_t, Key>> expected = {
    {KEY_ENTER, Key::kEnter},   {KEY_KPENTER, Key::kEnter}, {KEY_SPACE, Key::kSpace},
    {KEY_ESC, Key::kEscape},    {KEY_LEFT, Key::kLeft},     {KEY_RIGHT, Key::kRight},
    {KEY_UP, Key::kUp},         {KEY_DOWN, Key::kDown},     {KEY_HOME, Key::kHome},
    {KEY_END, Key::kEnd},       {KEY_PAGEUP, Key::kPageUp}, {KEY_PAGEDOWN, Key::kPageDown},
    {KEY_KP4, Key::kLeft},      {KEY_KP6, Key::kRight},     {KEY_KP8, Key::kUp},
    {KEY_KP2, Key::kDown},      {KEY_KP7, Key::kHome},      {KEY_KP1, Key::kEnd},
    {KEY_KP9, Key::kPageUp},    {KEY_KP3, Key::kPageDown},  {KEY_BACKSPACE, Key::kBackspace},
    {KEY_DELETE, Key::kDelete}, {KEY_KPDOT, Key::kDelete},  {KEY_A, Key::kA},
    {KEY_C, Key::kC},           {KEY_V, Key::kV},           {KEY_X, Key::kX},
    {KEY_Y, Key::kY},           {KEY_Z, Key::kZ},           {KEY_COMPOSE, Key::kMenu},
    {KEY_F10, Key::kF10},
  };
  for (const auto& [code, key] : expected) {
    session.compositor.Key(code, true);
  }
  session.Sync();
  REQUIRE(session.keys().size() == expected.size());
  for (size_t i = 0; i < expected.size(); ++i) {
    CAPTURE(expected[i].first);
    CHECK(session.keys()[i].key == expected[i].second);
  }
}

TEST_CASE("a pressed key has the name that shortcuts give it, also with modifiers") {
  InputSession session;
  session.compositor.KeyboardEnter();
  struct Case {
    uint32_t modifiers = 0;
    uint32_t code = 0;
    std::string symbol{};
  };
  const std::vector<Case> cases = {
    {0, KEY_A, "a"},
    {kShift, KEY_A, "a"},
    {kControl, KEY_GRAVE, "`"},
    {kControl | kAlt, KEY_EQUAL, "="},
    {kControl | kShift, KEY_EQUAL, "+"},
    {kSuper, KEY_SPACE, " "},
    {kControl, KEY_A, "a"},
    {kAlt, KEY_F1, "F1"},
    {0, KEY_F10, "F10"},
    {0, KEY_F12, "F12"},
    {kControl, KEY_LEFTSHIFT, ""},
    {kControl, KEY_ENTER, ""},
    {kControl, KEY_BACKSPACE, ""},
    {kControl, KEY_DELETE, ""},
    {kControl, KEY_ESC, ""},
    {kControl, KEY_LEFT, ""},
  };
  for (const Case& pressed : cases) {
    session.compositor.Modifiers(pressed.modifiers);
    session.Press(pressed.code);
  }
  session.Sync();
  REQUIRE(session.keys().size() == 2 * cases.size());
  for (size_t i = 0; i < cases.size(); ++i) {
    CAPTURE(i);
    CHECK(session.keys()[2 * i].symbol == cases[i].symbol);
    CHECK(session.keys()[(2 * i) + 1].symbol.empty());
  }
}

// The sequences of the test, in place of those of the locale.
class ComposeFile {
 public:
  ComposeFile() {
    std::ofstream(path_) << "<dead_acute> <a> : \"á\" aacute\n"
                            "<dead_acute> <A> : \"Á\" Aacute\n"
                            "<dead_acute> <space> : \"'\" apostrophe\n"
                            "<Multi_key> <c> <c> : \"č̣\"\n";
    setenv("XCOMPOSEFILE", path_.c_str(), 1);
  }
  ComposeFile(const ComposeFile&) = delete;
  ComposeFile& operator=(const ComposeFile&) = delete;
  ~ComposeFile() {
    unsetenv("XCOMPOSEFILE");
    std::filesystem::remove(path_);
  }

 private:
  const std::string path_ =
    std::filesystem::temp_directory_path() / ("mimikit-compose-" + std::to_string(getpid()));
};

TEST_CASE("dead keys and Compose put letters together") {
  const ComposeFile file;
  InputSession session;
  session.compositor.KeyboardEnter();
  // Returns the presses since the last call that typed something or are keys of their own.
  size_t seen = 0;
  const auto typed = [&] {
    session.Sync();
    std::string all;
    for (; seen < session.keys().size(); ++seen) {
      const KeyEvent& event = session.keys()[seen];
      all += event.pressed ? event.text : "";
      all += event.pressed && event.key == Key::kBackspace ? "<" : "";
    }
    return all;
  };
  session.Press(KEY_APOSTROPHE);
  CHECK(typed().empty());
  session.Press(KEY_A);
  CHECK(typed() == "á");
  session.Press(KEY_A);
  CHECK(typed() == "a");

  // Shift does not end a sequence.
  session.Press(KEY_APOSTROPHE);
  session.compositor.Key(KEY_LEFTSHIFT, true);
  session.compositor.Modifiers(kShift);
  session.Press(KEY_A);
  session.compositor.Key(KEY_LEFTSHIFT, false);
  session.compositor.Modifiers(0);
  CHECK(typed() == "Á");

  // The space that ends one presses no button.
  session.Press(KEY_APOSTROPHE);
  session.Press(KEY_SPACE);
  CHECK(typed() == "'");
  CHECK(session.keys().back().key == Key::kUnknown);

  session.Press(KEY_RIGHTALT);
  session.Press(KEY_C);
  session.Press(KEY_C);
  CHECK(typed() == "č̣");

  // A key that does not go on with it counts for itself, and Backspace only takes it back.
  session.Press(KEY_APOSTROPHE);
  session.Press(KEY_D);
  CHECK(typed() == "d");
  session.Press(KEY_APOSTROPHE);
  session.Press(KEY_BACKSPACE);
  CHECK(typed().empty());
  session.Press(KEY_BACKSPACE);
  CHECK(typed() == "<");

  // Another focus starts anew.
  session.Press(KEY_APOSTROPHE);
  session.compositor.KeyboardLeave();
  session.compositor.KeyboardEnter();
  session.Press(KEY_A);
  CHECK(typed() == "a");
}

TEST_CASE("the focus comes and goes, and keys held when it came are not reported") {
  InputSession session;
  session.compositor.KeyboardEnter({KEY_ENTER});
  session.compositor.Key(KEY_ENTER, false);
  session.compositor.Key(KEY_SPACE, true);
  session.compositor.KeyboardLeave();
  // Not ours without the focus.
  session.compositor.Key(KEY_SPACE, false);
  session.Sync();
  CHECK(session.focus() == std::vector{true, false});
  REQUIRE(session.keys().size() == 1);
  CHECK(session.keys()[0].key == Key::kSpace);
  CHECK(session.keys()[0].pressed);

  // The release of a key pressed before the focus left is not reported either.
  session.compositor.KeyboardEnter({KEY_SPACE});
  session.compositor.Key(KEY_SPACE, false);
  session.Sync();
  CHECK(session.focus() == std::vector{true, false, true});
  CHECK(session.keys().size() == 1);
}

TEST_CASE("a key is released as the key it was pressed as") {
  InputSession session;
  session.compositor.KeyboardEnter();
  session.compositor.Key(KEY_SPACE, true);
  // Space gives another symbol with shift, which is not a key of its own.
  session.compositor.Modifiers(kShift);
  session.compositor.Key(KEY_SPACE, false);
  session.Sync();
  REQUIRE(session.keys().size() == 2);
  CHECK(session.keys()[1].key == Key::kSpace);
  CHECK_FALSE(session.keys()[1].pressed);
  CHECK(session.keys()[1].modifiers == KeyModifiers{.shift = true});
}

TEST_CASE("without a keymap that compiles there is focus but no keys") {
  std::string keymap;
  SUBCASE("no keymap") {}
  SUBCASE("a broken one") { keymap = "xkb_keymap {"; }
  InputSession session({.keymap = keymap});
  session.compositor.KeyboardEnter();
  session.compositor.Modifiers(kShift);
  session.Press(KEY_TAB);
  session.Sync();
  CHECK(session.focus() == std::vector{true});
  CHECK(session.keys().empty());
}

TEST_CASE("lost capabilities end what they were doing, and may come back") {
  InputSession session;
  session.compositor.PointerEnter(1, 1);
  session.compositor.PointerButton(BTN_LEFT, true);
  session.compositor.KeyboardEnter();
  session.Frame();
  session.compositor.SetCapabilities(0);
  session.Sync();
  REQUIRE(session.pointer().size() == 3);
  CHECK(session.pointer()[2].action == PointerAction::kLeave);
  CHECK(session.focus() == std::vector{true, false});
  CHECK(session.compositor.state().destroyed ==
        std::vector<std::string>{"wp_cursor_shape_device_v1", "wl_pointer", "wl_keyboard"});

  session.compositor.SetCapabilities(WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);
  session.Sync();
  CHECK(session.compositor.state().pointers == 2);
  CHECK(session.compositor.state().keyboards == 2);
  const uint32_t serial = session.compositor.PointerEnter(5, 6);
  session.compositor.KeyboardEnter();
  session.Press(KEY_TAB);
  session.Frame();
  CHECK(session.pointer().size() == 4);
  CHECK(session.focus() == std::vector{true, false, true});
  CHECK(session.keys().size() == 2);
  CHECK(session.compositor.state().cursor_shapes.back().first == serial);
}

TEST_CASE("a window destroyed under the pointer and with the focus hears nothing more") {
  InputSession session;
  session.compositor.PointerEnter(1, 1);
  session.compositor.KeyboardEnter();
  session.Frame();
  // Left waiting for its frame.
  session.compositor.PointerButton(BTN_LEFT, true);
  session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 5);
  session.Sync();
  session.window.reset();

  SUBCASE("events that name no surface") {}
  // Sent before the compositor knows, so the client reads them with a null surface.
  SUBCASE("events that name the dead surface") {
    session.compositor.PointerLeave();
    session.compositor.PointerEnter(2, 2);
    session.compositor.KeyboardLeave();
    session.compositor.KeyboardEnter();
  }
  session.compositor.PointerMotion(3, 3);
  session.Press(KEY_TAB);
  session.Frame();
  CHECK(session.pointer().size() == 1);
  CHECK(session.scrolls().empty());
  CHECK(session.keys().empty());
  CHECK(session.focus() == std::vector{true});
}

TEST_CASE("scrolling of a destroyed window is not added to the next one") {
  InputSession session;
  Recorder other(*session.platform);
  auto made = session.platform->CreateWindow(
    {.app_id = "dev.example.test", .title = "other", .size = {100, 50}}, &other);
  REQUIRE(made);
  session.Sync();
  session.compositor.Configure(0, 0);
  session.Sync();
  session.compositor.Target(0);
  session.compositor.PointerEnter(1, 1);
  session.Frame();
  // Left waiting for its frame.
  session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 5);
  session.Sync();
  session.window.reset();
  session.Frame();

  session.compositor.Target(1);
  session.compositor.PointerEnter(2, 2);
  session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 7);
  session.Frame();
  REQUIRE(other.scroll_events.size() == 1);
  CHECK(other.scroll_events[0].delta == Point{0, 7});
}

TEST_CASE("no input reaches a delegate before its first configure or once detached") {
  Session session({.keymap = kKeymap});
  session.Sync();
  const auto send = [&session] {
    session.compositor.PointerEnter(1, 1);
    session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 5);
    session.compositor.PointerFrame();
    session.compositor.KeyboardEnter();
    session.compositor.Key(KEY_TAB, true);
    session.compositor.KeyboardLeave();
    session.compositor.PointerLeave();
    session.compositor.PointerFrame();
    session.Sync();
  };
  SUBCASE("before the first configure") {}
  SUBCASE("detached") {
    session.Configure(0, 0);
    session.window->DetachDelegate();
  }
  send();
  CHECK(session.recorder->pointer_events.empty());
  CHECK(session.recorder->scroll_events.empty());
  CHECK(session.recorder->key_events.empty());
  CHECK(session.recorder->focus_changes.empty());
}

TEST_CASE("a compositor without a seat still shows windows") {
  InputSession session({.seat_version = 0});
  CHECK(session.recorder->configures.size() == 1);
  CHECK(session.compositor.state().pointers == 0);
}

TEST_CASE("an old seat is released with what it has") {
  InputSession session({.seat_version = 2, .keymap = kKeymap});
  session.compositor.KeyboardEnter();
  session.Press(KEY_TAB);
  // A wl_keyboard before version 3 has no release request.
  session.compositor.SetCapabilities(0);
  session.Sync();
  CHECK(session.keys().size() == 2);
  CHECK(session.focus() == std::vector{true, false});
}

// Lets the client see a change of the globals, bind what is new, hear from that, and bind the
// devices of a seat. It binds after it has answered, so each step takes a Sync of its own.
void SyncSeats(Session& session) {
  session.Sync();
  session.Sync();
  session.Sync();
}

TEST_CASE("a seat that goes ends what it was doing, and the next one is used") {
  InputSession session({.keymap = kKeymap, .repeat_rate = 200, .repeat_delay = 20});
  session.compositor.PointerEnter(1, 1);
  session.compositor.PointerButton(BTN_LEFT, true);
  session.compositor.KeyboardEnter();
  session.compositor.Key(KEY_A, true);
  session.Frame();
  session.compositor.RemoveSeat(0);
  SyncSeats(session);
  REQUIRE_FALSE(session.pointer().empty());
  CHECK(session.pointer().back().action == PointerAction::kLeave);
  CHECK(session.focus() == std::vector{true, false});
  const std::vector<std::string> destroyed = session.compositor.state().destroyed;
  for (const char* gone : {"wl_seat", "wl_pointer", "wl_keyboard", "wp_cursor_shape_device_v1"}) {
    CHECK(std::ranges::count(destroyed, gone) == 1);
  }
  const size_t keys = session.keys().size();
  std::this_thread::sleep_for(std::chrono::milliseconds(40));
  session.Sync();
  CHECK(session.keys().size() == keys);

  session.compositor.AddSeat();
  SyncSeats(session);
  CHECK(session.compositor.state().seat_binds == std::vector{0, 1});
  const uint32_t serial = session.compositor.PointerEnter(5, 6);
  session.compositor.KeyboardEnter();
  session.Press(KEY_TAB);
  session.Frame();
  CHECK(session.focus() == std::vector{true, false, true});
  CHECK(session.keys().size() == keys + 2);
  CHECK(session.compositor.state().cursor_shapes.back().first == serial);
}

TEST_CASE("a seat that was announced earlier takes over from the one that goes") {
  InputSession session;
  session.compositor.AddSeat();
  session.compositor.AddSeat();
  SyncSeats(session);
  CHECK(session.compositor.state().seat_binds == std::vector{0});
  // One that is not in use goes without a trace.
  session.compositor.RemoveSeat(1);
  SyncSeats(session);
  CHECK(session.compositor.state().destroyed.empty());
  session.compositor.RemoveSeat(0);
  SyncSeats(session);
  CHECK(session.compositor.state().seat_binds == std::vector{0, 2});
  session.compositor.KeyboardEnter();
  session.Press(KEY_TAB);
  session.Sync();
  CHECK(session.keys().size() == 2);
}

TEST_CASE("no seat is bound that goes in the same burst as the one in use") {
  InputSession session;
  session.compositor.AddSeat();
  session.compositor.AddSeat();
  SyncSeats(session);
  // Both are read before the loop looks.
  session.compositor.RemoveSeat(0);
  session.compositor.RemoveSeat(1);
  SyncSeats(session);
  CHECK(session.compositor.state().seat_binds == std::vector{0, 2});
}

TEST_CASE("a press carries the text it types, and a release none") {
  InputSession session;
  session.compositor.KeyboardEnter();
  session.Press(KEY_A);
  session.compositor.Modifiers(kShift);
  session.compositor.Key(KEY_A, true);
  session.compositor.Modifiers(kAltGr);
  session.compositor.Key(KEY_D, true);
  session.compositor.Modifiers(0);
  for (const uint32_t code : {KEY_SPACE, KEY_ENTER, KEY_TAB, KEY_BACKSPACE, KEY_DELETE, KEY_ESC}) {
    session.compositor.Key(code, true);
  }
  session.Sync();
  REQUIRE(session.keys().size() == 10);
  CHECK(session.keys()[0].text == "a");
  CHECK(session.keys()[1].text.empty());
  CHECK(session.keys()[2].text == "A");
  CHECK(session.keys()[3].text == "đ");
  CHECK(session.keys()[4].text == " ");
  for (size_t i = 5; i < session.keys().size(); ++i) {
    CAPTURE(i);
    CHECK(session.keys()[i].text.empty());
  }
}

TEST_CASE("a command modifier takes the text, and finds the letter behind another layout") {
  InputSession session;
  session.compositor.KeyboardEnter();
  session.compositor.Modifiers(0, 1);
  session.Press(KEY_C);
  for (const uint32_t modifier : {kControl, kAlt, kSuper}) {
    session.compositor.Modifiers(modifier, 1);
    session.compositor.Key(KEY_C, true);
    session.compositor.Key(KEY_C, false);
  }
  // A Latin letter stays what its layout says, although another layout has v on the key.
  session.compositor.Modifiers(kControl);
  session.compositor.Key(KEY_M, true);
  session.Sync();
  REQUIRE(session.keys().size() == 9);
  CHECK(session.keys()[0].key == Key::kUnknown);
  CHECK(session.keys()[0].text == "с");  // Cyrillic.
  for (const size_t i : {2, 4, 6}) {
    CAPTURE(i);
    CHECK(session.keys()[i].key == Key::kC);
    CHECK(session.keys()[i].text.empty());
    CHECK(session.keys()[i + 1].key == Key::kC);
  }
  CHECK(session.keys()[8].key == Key::kUnknown);
}

// An input session whose keys repeat soon.
struct RepeatSession : InputSession {
  explicit RepeatSession(int32_t rate = 200, int32_t delay = 20)
      : InputSession({.keymap = kKeymap, .repeat_rate = rate, .repeat_delay = delay}) {
    compositor.KeyboardEnter();
    Sync();
  }

  // Runs the loop until the window has had `count` key events.
  void WaitForKeys(size_t count) {
    while (keys().size() < count) {
      const size_t before = keys().size();
      REQUIRE(Run(*platform));
      REQUIRE(keys().size() > before);
    }
  }

  // Gives a repetition that should have stopped the time to show.
  void CheckNoMoreKeys() {
    Sync();
    const size_t count = keys().size();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    Sync();
    CHECK(keys().size() == count);
  }
};

TEST_CASE("a held key repeats until it is released") {
  RepeatSession session;
  session.compositor.Key(KEY_A, true);
  session.WaitForKeys(3);
  CHECK_FALSE(session.keys()[0].repeated);
  CHECK(session.keys()[2].repeated);
  CHECK(session.keys()[2].pressed);
  CHECK(session.keys()[2].key == Key::kA);
  CHECK(session.keys()[2].text == "a");

  // A modifier does not end it, and applies to what follows.
  session.compositor.Key(KEY_LEFTSHIFT, true);
  session.compositor.Modifiers(kShift);
  session.Sync();
  session.WaitForKeys(session.keys().size() + 1);
  CHECK(session.keys().back().key == Key::kA);
  CHECK(session.keys().back().text == "A");
  CHECK(session.keys().back().modifiers == KeyModifiers{.shift = true});

  session.compositor.Key(KEY_A, false);
  session.CheckNoMoreKeys();
  CHECK_FALSE(session.keys().back().pressed);
}

TEST_CASE("the loss of the focus ends the repetition") {
  RepeatSession session;
  session.compositor.Key(KEY_A, true);
  session.WaitForKeys(2);
  session.compositor.KeyboardLeave();
  session.CheckNoMoreKeys();
}

TEST_CASE("a release that has arrived wins over a repetition that is due") {
  RepeatSession session(200, 200);
  session.compositor.Key(KEY_A, true);
  session.Sync();
  session.compositor.Key(KEY_A, false);
  std::this_thread::sleep_for(std::chrono::milliseconds(220));
  session.Sync();
  CHECK(session.keys().size() == 2);
}

TEST_CASE("a modifier does not repeat, and nothing does at rate 0") {
  SUBCASE("a modifier") {
    RepeatSession session;
    session.compositor.Key(KEY_LEFTSHIFT, true);
    session.CheckNoMoreKeys();
    CHECK(session.keys().size() == 1);
  }
  SUBCASE("rate 0") {
    RepeatSession session(0);
    session.compositor.Key(KEY_A, true);
    session.CheckNoMoreKeys();
    CHECK(session.keys().size() == 1);
  }
}

TEST_CASE("a second press of a held key repeats it, and one release ends it") {
  InputSession session;
  session.compositor.KeyboardEnter();
  session.compositor.Key(KEY_A, true);
  session.compositor.Key(KEY_A, true);
  session.compositor.Key(KEY_A, false);
  // Nothing is held any more.
  session.compositor.Key(KEY_A, false);
  session.Sync();
  REQUIRE(session.keys().size() == 3);
  CHECK_FALSE(session.keys()[0].repeated);
  CHECK(session.keys()[1].repeated);
  CHECK_FALSE(session.keys()[2].pressed);
}

TEST_CASE("presses close in time and space are counted") {
  InputSession session;
  session.compositor.PointerEnter(10, 10);
  uint32_t time = 0xFFFFFF00;  // The times wrap around during the test.
  const auto click = [&session, &time](uint32_t after, uint32_t button = BTN_LEFT) {
    time += after;
    session.compositor.PointerButton(button, true, time);
    session.compositor.PointerButton(button, false, time);
    session.Frame();
    const PointerEvent& press = session.pointer()[session.pointer().size() - 2];
    CHECK(session.pointer().back().clicks == 0);
    return press.clicks;
  };
  CHECK(click(0) == 1);
  CHECK(click(100) == 2);
  CHECK(click(400) == 3);
  CHECK(click(401) == 1);
  CHECK(click(10, BTN_RIGHT) == 1);
  CHECK(click(10) == 1);
  // 4 pixels from the previous press, then more.
  session.compositor.PointerMotion(14, 10);
  CHECK(click(10) == 2);
  session.compositor.PointerMotion(17, 13);
  CHECK(click(10) == 1);
}

TEST_CASE("a press after a move of the window is no double click") {
  InputSession session;
  session.compositor.PointerEnter(10, 10);
  session.compositor.PointerButton(BTN_LEFT, true, 1);
  session.Frame();
  session.window->StartMove();
  session.compositor.PointerLeave();
  session.compositor.PointerEnter(10, 10);
  session.compositor.PointerButton(BTN_LEFT, true, 100);
  session.Frame();
  CHECK(session.pointer().back().clicks == 1);
}

TEST_CASE("pointer events carry the modifiers while the window has the keyboard") {
  InputSession session;
  session.compositor.KeyboardEnter();
  session.compositor.Modifiers(kShift);
  session.compositor.PointerEnter(1, 1);
  session.Frame();
  session.compositor.KeyboardLeave();
  session.compositor.PointerMotion(2, 2);
  session.Frame();
  REQUIRE(session.pointer().size() == 2);
  CHECK(session.pointer()[0].modifiers == KeyModifiers{.shift = true});
  CHECK(session.pointer()[1].modifiers == KeyModifiers{});
}

// A focused text field in a window that a real protocol connection gives edits and keys.
class FieldSession : public InputSession, public TextInputClient {
 public:
  explicit FieldSession(uint32_t version = 1)
      : InputSession({.text_input_version = version, .keymap = kKeymap}) {
    recorder->on_edit = [this](const TextInputEdit& edit) {
      editor.ApplyEdit(edit);
      window->TextInputChanged(TextChangeCause::kInputMethod);
    };
    recorder->on_key = [this](const KeyEvent& event) {
      if (event.pressed && event.key == Key::kBackspace) {
        editor.Delete(CaretMotion::kPrevious);
        window->TextInputChanged(TextChangeCause::kOther);
      }
    };
  }

  const std::string& text() const override { return editor.text(); }
  TextSelection selection() const override { return editor.selection(); }
  Rect GetCaretRect() const override { return caret; }
  bool password() const override { return secret; }
  bool multiline() const override { return tall; }

  // The requests of the text input since the last call.
  std::vector<std::string> Requests() {
    Sync();
    std::vector<std::string> all = compositor.state().text_input;
    std::vector<std::string> fresh(all.begin() + static_cast<ptrdiff_t>(seen_), all.end());
    seen_ = all.size();
    return fresh;
  }

  TextEditor editor;
  Rect caret{.x = 10, .y = 20, .width = 1, .height = 16};
  bool secret = false;
  bool tall = false;

 private:
  size_t seen_ = 0;
};

using Requests = std::vector<std::string>;

TEST_CASE("a focused text field is told to the input method when the text input enters") {
  FieldSession session;
  session.window->SetTextInput(&session);
  CHECK(session.Requests().empty());
  session.compositor.TextInputEnter();
  CHECK(session.Requests() ==
        Requests{"enable", "text  0 0", "type 0 0", "rect 10 20 1 16", "commit"});
  session.window->SetTextInput(nullptr);
  session.platform->Post([] {});
  CHECK(session.Requests() == Requests{"disable", "commit"});
}

TEST_CASE("a password field is told as one, and version 2 that the preedit is shown") {
  uint32_t version = 1;
  std::string type;
  SUBCASE("version 1") { type = "type 192 8"; }
  SUBCASE("version 2") {
    version = 2;
    type = "type 4288 8";
  }
  FieldSession session(version);
  session.secret = true;
  session.window->SetTextInput(&session);
  session.compositor.TextInputEnter();
  CHECK(session.Requests() == Requests{"enable", type, "rect 10 20 1 16", "commit"});
}

TEST_CASE("a field of several lines is told as one") {
  FieldSession session;
  session.tall = true;
  session.window->SetTextInput(&session);
  session.compositor.TextInputEnter();
  CHECK(session.Requests() ==
        Requests{"enable", "text  0 0", "type 512 0", "rect 10 20 1 16", "commit"});
}

TEST_CASE("Backspaces forwarded by an input method and the commit after them stay in order") {
  uint32_t version = 1;
  SUBCASE("version 1") {}
  SUBCASE("version 2") { version = 2; }
  FieldSession session(version);
  session.editor.SetText("xin chao");
  session.window->SetTextInput(&session);
  session.compositor.KeyboardEnter();
  session.compositor.TextInputEnter();
  session.Requests();
  // All of it arrives in one go.
  for (int i = 0; i < 2; ++i) {
    session.compositor.Key(KEY_BACKSPACE, true);
    session.compositor.Key(KEY_BACKSPACE, false);
  }
  session.compositor.CommitString("ào");
  session.compositor.TextInputDone();
  Requests texts = session.Requests();
  std::erase_if(texts, [](const std::string& request) { return !request.starts_with("text "); });
  CHECK(session.editor.text() == "xin chào");
  // The input method had not seen the reports of the keys when it sent the commit, so its serial is
  // old, and the result waits for the next done.
  CHECK(texts == Requests{"text xin cha 7 7", "text xin ch 6 6"});
  session.compositor.TextInputDone();
  CHECK(session.Requests().front() == "text xin chào 9 9");
}

TEST_CASE("surrounding text is deleted, the commit goes in and the preedit is set, on done") {
  FieldSession session;
  session.editor.SetText("chao");
  session.window->SetTextInput(&session);
  session.compositor.TextInputEnter();
  session.Requests();
  session.compositor.Preedit("n", 1, 1);
  session.compositor.CommitString("ào ");
  session.compositor.DeleteSurrounding(2, 0);
  session.Sync();
  CHECK(session.recorder->edits.empty());
  session.compositor.TextInputDone();
  CHECK(session.Requests() == Requests{"text chào  6 6", "type 0 0", "rect 10 20 1 16", "commit"});
  CHECK(session.editor.text() == "chào ");
  CHECK(session.editor.preedit() == "n");
  CHECK(session.editor.preedit_cursor() == TextRange{.begin = 1, .end = 1});
}

TEST_CASE("a done with an old serial is applied but not answered") {
  FieldSession session;
  session.window->SetTextInput(&session);
  session.compositor.TextInputEnter();
  session.Requests();
  session.editor.Insert("a");
  session.window->TextInputChanged(TextChangeCause::kOther);
  session.platform->Post([] {});
  CHECK(session.Requests().front() == "cause 1");
  session.compositor.CommitString("b");
  session.compositor.TextInputDone(1);
  CHECK(session.Requests().empty());
  CHECK(session.editor.text() == "ab");
  session.compositor.TextInputDone();
  CHECK(session.Requests().front() == "text ab 2 2");
}

TEST_CASE("a caret moved by painting is told before the frame is committed") {
  FieldSession session;
  session.Configure(0, 0);
  session.window->SetTextInput(&session);
  session.compositor.TextInputEnter();
  session.Requests();
  session.caret.y = 40;
  const auto frame = session.window->PrepareCommit();
  session.Flush();
  REQUIRE(session.compositor.WaitFor(
    [](const FakeState& state) { return state.text_input_commits == 2; }));
  CHECK(session.Requests() == Requests{"text  0 0", "type 0 0", "rect 10 40 1 16", "commit"});
}

TEST_CASE("a text pasted from another client is told to the input method at once") {
  FieldSession session;
  session.recorder->on_paste = [&session](const std::string& text) {
    session.editor.Paste(text);
    session.window->TextInputChanged(TextChangeCause::kOther);
  };
  session.window->SetTextInput(&session);
  session.compositor.TextInputEnter();
  session.compositor.OfferSelection({"UTF8_STRING"});
  session.Requests();
  session.window->RequestPaste(ClipboardKind::kClipboard);
  session.Flush();
  const int fd = session.compositor.TakeReceiveFd();
  REQUIRE(fd >= 0);
  REQUIRE(write(fd, "dán", 4) == 4);
  close(fd);
  // Until the paste has arrived. No task may run after it, as those are followed by a flush.
  CHECK(Run(*session.platform));
  session.Flush();
  REQUIRE(session.compositor.WaitFor(
    [](const FakeState& state) { return state.text_input_commits == 2; }));
  CHECK(session.Requests() ==
        Requests{"cause 1", "text dán 4 4", "type 0 0", "rect 10 20 1 16", "commit"});
}

TEST_CASE("the composition ends when the text input leaves, and nothing is sent after it") {
  FieldSession session;
  session.window->SetTextInput(&session);
  session.compositor.TextInputEnter();
  session.Requests();
  session.compositor.TextInputLeave();
  CHECK(session.Requests().empty());
  CHECK(session.recorder->text_inputs_lost == 1);
  session.window->TextInputChanged(TextChangeCause::kOther);
  session.platform->Post([] {});
  CHECK(session.Requests().empty());
}

TEST_CASE("a detached or destroyed window leaves the text input nothing to use") {
  FieldSession session;
  session.window->SetTextInput(&session);
  session.compositor.TextInputEnter();
  session.Requests();
  session.window->DetachDelegate();
  session.compositor.CommitString("a");
  session.compositor.TextInputDone();
  session.Sync();
  CHECK(session.recorder->edits.empty());
  session.window.reset();
  session.compositor.CommitString("a");
  session.compositor.TextInputDone();
  session.compositor.TextInputLeave();
  session.Sync();
  CHECK(session.recorder->edits.empty());
}

TEST_CASE("a seat that goes ends the composition, and the next one composes in the same field") {
  FieldSession session;
  session.window->SetTextInput(&session);
  session.compositor.KeyboardEnter();
  session.compositor.TextInputEnter();
  session.Requests();
  session.compositor.Preedit("chao", 4, 4);
  session.compositor.TextInputDone();
  session.Requests();
  session.compositor.RemoveSeat(0);
  SyncSeats(session);
  CHECK(session.recorder->text_inputs_lost == 1);
  CHECK(std::ranges::count(session.compositor.state().destroyed, "zwp_text_input_v3") == 1);
  // The field keeps the preedit as text.
  CHECK(session.editor.FinishPreedit());
  session.window->TextInputChanged(TextChangeCause::kOther);
  CHECK(session.Requests().empty());

  session.compositor.AddSeat();
  SyncSeats(session);
  session.compositor.KeyboardEnter();
  session.compositor.TextInputEnter();
  // No disable first: the new text input was never enabled.
  CHECK(session.Requests() ==
        Requests{"enable", "text chao 4 4", "type 0 0", "rect 10 20 1 16", "commit"});
  session.compositor.CommitString("!");
  session.compositor.TextInputDone();
  // Answered, so the serial counts from the start again.
  CHECK(session.Requests() == Requests{"text chao! 5 5", "type 0 0", "rect 10 20 1 16", "commit"});
}

// Runs the loop with the events that `send` causes already read from the socket, as when the
// render thread has read them: they are then dispatched before the loop sleeps.
void RunWithQueued(Session& session, const std::function<void()>& send) {
  session.platform->Post([&session, &send] {
    auto* display = static_cast<wl_display*>(session.window->native_surface().display);
    send();
    REQUIRE(wl_display_prepare_read(display) == 0);
    REQUIRE(wl_display_read_events(display) == 0);
  });
  CHECK(Run(*session.platform));
}

TEST_CASE("what a close request changes is told to the input method at once") {
  FieldSession session;
  session.window->SetTextInput(&session);
  session.compositor.TextInputEnter();
  session.Requests();
  session.recorder->on_close = [&session] {
    session.editor.SetText("đóng");
    session.window->TextInputChanged(TextChangeCause::kOther);
  };
  RunWithQueued(session, [&session] { session.compositor.Close(); });
  CHECK(session.compositor.WaitFor(
    [](const FakeState& state) { return state.text_input_commits == 2; }));
}

TEST_CASE("without text-input-v3 a text field does nothing") {
  FieldSession session(0);
  session.window->SetTextInput(&session);
  session.window->TextInputChanged(TextChangeCause::kOther);
  CHECK(session.Requests().empty());
}

TEST_CASE("posted tasks run in order, from any thread, without starving events") {
  Session session;
  Platform& platform = *session.platform;
  std::vector<int> ran;
  platform.Post([&ran] { ran.push_back(1); });
  platform.Post([&ran, &platform] {
    ran.push_back(2);
    platform.Quit();
  });
  // The tasks were waiting before `Run`.
  CHECK(Run(platform));
  CHECK(ran == std::vector{1, 2});

  // A task that always posts itself again must not keep the configure from arriving.
  std::function<void()> again = [&platform, &again] { platform.Post([&again] { again(); }); };
  platform.Post([&again] { again(); });
  session.Configure(0, 0);
  CHECK(session.recorder->configures.size() == 1);
  again = [] {};

  // A post from another thread wakes a sleeping loop.
  std::thread poster([&platform] { platform.Post([&platform] { platform.Quit(); }); });
  CHECK(Run(platform));
  poster.join();
}

TEST_CASE("timed tasks run at their time and in its order, and wake a sleeping loop") {
  Session session;
  Platform& platform = *session.platform;
  const auto start = std::chrono::steady_clock::now();
  std::vector<int> ran;
  platform.PostAt(start + std::chrono::milliseconds(30), [&ran, &platform] {
    ran.push_back(3);
    platform.Quit();
  });
  platform.PostAt(start + std::chrono::milliseconds(10), [&ran, &platform, start] {
    ran.push_back(1);
    // Due already, but only in the next turn of the loop.
    platform.PostAt(start, [&ran] { ran.push_back(2); });
  });
  CHECK(Run(platform));
  CHECK(ran == std::vector{1, 2, 3});
  CHECK(std::chrono::steady_clock::now() >= start + std::chrono::milliseconds(30));
}

// The limit of a paste.
constexpr size_t kMegabyte = size_t{1} << 20;

// Reads `fd` to its end and closes it.
std::string Drain(int fd) {
  std::string text;
  std::array<char, 4096> buffer{};
  ssize_t count = 0;
  while ((count = read(fd, buffer.data(), buffer.size())) > 0) {
    text.append(buffer.data(), static_cast<size_t>(count));
  }
  CHECK(count == 0);
  close(fd);
  return text;
}

// Writes `text` to `fd` and closes it. The reader may stop early, so it blocks SIGPIPE for this
// thread, which must be a thread of its own.
void Feed(int fd, const std::string& text) {
  sigset_t pipe_signal;
  sigemptyset(&pipe_signal);
  sigaddset(&pipe_signal, SIGPIPE);
  pthread_sigmask(SIG_BLOCK, &pipe_signal, nullptr);
  size_t written = 0;
  while (written < text.size()) {
    const ssize_t count = write(fd, text.data() + written, text.size() - written);
    if (count <= 0) {
      break;
    }
    written += static_cast<size_t>(count);
  }
  close(fd);
}

// Returns whether the pipe that `write_end` feeds has no reader left.
bool ReaderGone(int write_end) {
  pollfd polled = {.fd = write_end, .events = POLLOUT, .revents = 0};
  return poll(&polled, 1, 0) == 1 && (polled.revents & POLLERR) != 0;
}

struct ClipboardSession : InputSession {
  explicit ClipboardSession(const testing::FakeOptions& options = {.keymap = kKeymap})
      : InputSession(options) {}

  void Copy(std::string text) {
    window->SetClipboard(ClipboardKind::kClipboard, std::move(text));
    Sync();
  }

  void Offer(const std::vector<std::string>& types = {"text/plain;charset=utf-8"}) {
    compositor.OfferSelection(types);
    Sync();
  }

  // Asks for the clipboard and returns the descriptor the owner was given.
  int RequestPaste() {
    window->RequestPaste(ClipboardKind::kClipboard);
    Flush();
    const int fd = compositor.TakeReceiveFd();
    REQUIRE(fd >= 0);
    return fd;
  }

  // Runs the loop while another thread reads a copy to its end.
  std::string ReadCopy(int fd) {
    std::string text;
    std::thread reader([this, fd, &text] {
      text = Drain(fd);
      platform->Post([this] { platform->Quit(); });
    });
    CHECK(Run(*platform));
    reader.join();
    return text;
  }

  // Runs the loop while another thread writes `text` for a paste, until it is delivered.
  void Answer(int fd, const std::string& text) {
    const size_t before = pasted().size();
    std::thread writer([fd, &text] { Feed(fd, text); });
    while (pasted().size() == before) {
      REQUIRE(Run(*platform));
    }
    writer.join();
  }

  const std::vector<std::string>& pasted() const { return recorder->pasted; }
};

// More than a pipe holds.
std::string LongText() {
  std::string text;
  while (text.size() < 300'000) {
    text += "Tiếng Việt " + std::to_string(text.size()) + "\n";
  }
  return text;
}

TEST_CASE("copied text is offered as text, with the serial of the latest input, and sent") {
  ClipboardSession session;
  uint32_t serial = session.compositor.KeyboardEnter();
  SUBCASE("keyboard enter") {}
  SUBCASE("key press") {
    serial = session.compositor.Key(KEY_A, true);
    session.compositor.Key(KEY_A, false);
  }
  SUBCASE("button press") {
    session.compositor.PointerEnter(1, 1);
    serial = session.compositor.PointerButton(BTN_LEFT, true);
    session.compositor.PointerButton(BTN_LEFT, false);
    session.compositor.PointerFrame();
  }
  session.Sync();
  session.Copy("Xin chào");
  const FakeState state = session.compositor.state();
  CHECK(state.selection_serials == std::vector{serial});
  REQUIRE(state.source_types.size() == 6);
  CHECK(std::vector(state.source_types.begin(), state.source_types.begin() + 5) ==
        std::vector<std::string>{"text/plain;charset=utf-8", "UTF8_STRING", "text/plain", "STRING",
                                 "TEXT"});
  // By which the client knows its own selection.
  CHECK(state.source_types.back().starts_with("application/x-mimikit-"));
  CHECK(session.ReadCopy(session.compositor.ReadSelection()) == "Xin chào");
  CHECK(session.ReadCopy(session.compositor.ReadSelection()) == "Xin chào");
}

TEST_CASE("an empty copy sends nothing") {
  ClipboardSession session;
  session.Copy("");
  CHECK(session.ReadCopy(session.compositor.ReadSelection()).empty());
}

TEST_CASE("long copies wait for their readers, several at once") {
  ClipboardSession session;
  const std::string text = LongText();
  session.Copy(text);
  const int first = session.compositor.ReadSelection();
  const int second = session.compositor.ReadSelection();
  // Both pipes fill up while nothing reads them.
  session.Sync();
  // What is under way outlives the selection.
  session.compositor.CancelSelection();
  session.Sync();
  CHECK(session.ReadCopy(second) == text);
  CHECK(session.ReadCopy(first) == text);
}

TEST_CASE("the oldest copy is given up when too many wait") {
  ClipboardSession session;
  const std::string text = LongText();
  session.Copy(text);
  std::vector<int> readers(17);
  for (int& reader : readers) {
    reader = session.compositor.ReadSelection();
  }
  session.Sync();
  CHECK(Drain(readers.front()).size() < text.size());
  CHECK(session.ReadCopy(readers[1]) == text);
  for (size_t i = 2; i < readers.size(); ++i) {
    close(readers[i]);
  }
  session.Sync();
}

TEST_CASE("a reader that closes early does no harm") {
  struct sigaction before{};
  REQUIRE(sigaction(SIGPIPE, nullptr, &before) == 0);
  REQUIRE(before.sa_handler == SIG_DFL);  // So a SIGPIPE would end the tests.
  ClipboardSession session;
  session.Copy(LongText());
  SUBCASE("before the first write") { close(session.compositor.ReadSelection()); }
  SUBCASE("while the rest waits") {
    const int reader = session.compositor.ReadSelection();
    session.Sync();
    close(reader);
  }
  session.Sync();
  struct sigaction after{};
  REQUIRE(sigaction(SIGPIPE, nullptr, &after) == 0);
  CHECK(after.sa_handler == SIG_DFL);
  sigset_t mask;
  REQUIRE(pthread_sigmask(SIG_SETMASK, nullptr, &mask) == 0);
  CHECK(sigismember(&mask, SIGPIPE) == 0);
  CHECK(session.ReadCopy(session.compositor.ReadSelection()) == LongText());
}

TEST_CASE("text is pasted from another client, in the best type it offers") {
  ClipboardSession session;
  session.Offer({"image/png", "STRING", "UTF8_STRING", "text/html"});
  const int fd = session.RequestPaste();
  CHECK(session.compositor.state().received_types == std::vector<std::string>{"UTF8_STRING"});
  CHECK((fcntl(fd, F_GETFL) & O_NONBLOCK) == 0);
  const std::string text = LongText();
  session.Answer(fd, text);
  CHECK(session.pasted() == std::vector{text});
}

TEST_CASE("a paste longer than a megabyte is cut between code points") {
  ClipboardSession session;
  session.Offer();
  std::string text(kMegabyte - 1, 'a');
  SUBCASE("inside a code point") {
    session.Answer(session.RequestPaste(), text + "é and more");
    CHECK(session.pasted() == std::vector{text});
  }
  SUBCASE("exactly a megabyte") {
    text += 'b';
    session.Answer(session.RequestPaste(), text);
    CHECK(session.pasted() == std::vector{text});
  }
}

TEST_CASE("this client's own text is pasted in a later turn, without a pipe") {
  ClipboardSession session;
  session.Copy("mine");
  // The compositor offers the client its own selection too.
  session.Offer(session.compositor.state().source_types);
  session.window->RequestPaste(ClipboardKind::kClipboard);
  CHECK(session.pasted().empty());
  CHECK(Run(*session.platform));
  CHECK(session.pasted() == std::vector<std::string>{"mine"});
  CHECK(session.compositor.state().received_types.empty());

  // Once another client takes the selection, its owner is asked.
  session.compositor.CancelSelection();
  session.Sync();
  session.Answer(session.RequestPaste(), "theirs");
  CHECK(session.pasted() == std::vector<std::string>{"mine", "theirs"});
}

TEST_CASE("a copy that the compositor refused is not pasted") {
  ClipboardSession session;
  // The compositor says nothing about a serial that is too old. What it offers next, such as when
  // the window gets the focus again, is another client's selection.
  session.Copy("refused");
  session.Offer();
  session.Answer(session.RequestPaste(), "theirs");
  CHECK(session.pasted() == std::vector<std::string>{"theirs"});
}

TEST_CASE("a refused copy is not taken for an earlier one that a clipboard manager kept") {
  ClipboardSession session;
  session.Copy("first");
  // The manager takes the selection over, with every type it was offered.
  const std::vector<std::string> types = session.compositor.state().source_types;
  session.compositor.CancelSelection();
  session.Offer(types);
  session.Copy("refused");
  // As when the window gets the focus again.
  session.Offer(types);
  session.Answer(session.RequestPaste(), "first");
  CHECK(session.pasted() == std::vector<std::string>{"first"});
}

// Copies `text` while the compositor's naming of a selection with `types` is read, but not yet
// dispatched, then pastes once it is, and before the compositor has seen the copy.
void CopyAndPasteOver(ClipboardSession& session, const std::vector<std::string>& types,
                      const std::string& text) {
  session.platform->Post([&session, &types, &text] {
    auto* display = static_cast<wl_display*>(session.window->native_surface().display);
    session.compositor.OfferSelection(types);
    REQUIRE(wl_display_prepare_read(display) == 0);
    REQUIRE(wl_display_read_events(display) == 0);
    session.window->SetClipboard(ClipboardKind::kClipboard, text);
    REQUIRE(wl_display_dispatch_pending(display) >= 0);
    session.window->RequestPaste(ClipboardKind::kClipboard);
  });
  session.Sync();
}

TEST_CASE("the news of an earlier copy does not take the paste from the next one") {
  ClipboardSession session;
  session.Copy("one");
  CopyAndPasteOver(session, session.compositor.state().source_types, "two");
  CHECK(session.pasted() == std::vector<std::string>{"two"});
  CHECK(session.compositor.state().received_types.empty());
}

TEST_CASE("another client's selection from before a copy counts once the copy is answered") {
  ClipboardSession session;
  CopyAndPasteOver(session, {"text/plain;charset=utf-8"}, "mine");
  CHECK(session.pasted() == std::vector<std::string>{"mine"});
  CHECK(session.compositor.state().received_types.empty());
  // Once more, as the answer to the copy may come after that to the last one.
  session.Sync();
  // The compositor names no selection for the copy, so it refused it.
  session.Answer(session.RequestPaste(), "theirs");
  CHECK(session.pasted() == std::vector<std::string>{"mine", "theirs"});
}

TEST_CASE("a copy replaces one that the compositor has not answered") {
  ClipboardSession session;
  session.window->SetClipboard(ClipboardKind::kClipboard, "one");
  // The answer to the first copy comes for a callback that is gone by then.
  session.window->SetClipboard(ClipboardKind::kClipboard, "two");
  session.Sync();
  session.Offer(session.compositor.state().source_types);
  session.window->RequestPaste(ClipboardKind::kClipboard);
  CHECK(Run(*session.platform));
  CHECK(session.pasted() == std::vector<std::string>{"two"});
}

TEST_CASE("a paste right after a copy gives the copied text, whatever was offered before") {
  ClipboardSession session;
  session.Offer();
  session.Copy(LongText());
  // Also when the news of another client's selection was still on its way at the copy.
  SUBCASE("at once") {}
  SUBCASE("after an older offer and then its own") {
    session.Offer();
    session.Offer(session.compositor.state().source_types);
  }
  session.window->RequestPaste(ClipboardKind::kClipboard);
  CHECK(Run(*session.platform));
  CHECK(session.pasted() == std::vector{LongText()});
  CHECK(session.compositor.state().received_types.empty());
}

TEST_CASE("an owner that never writes holds up nothing, and the next paste replaces it") {
  ClipboardSession session;
  session.Offer();
  const int first = session.RequestPaste();
  session.compositor.KeyboardEnter();
  session.compositor.Key(KEY_A, true);
  session.Sync();
  CHECK(session.keys().size() == 1);
  CHECK(session.pasted().empty());
  CHECK_FALSE(ReaderGone(first));

  const int second = session.RequestPaste();
  CHECK(ReaderGone(first));
  close(first);
  session.Answer(second, "second");
  CHECK(session.pasted() == std::vector<std::string>{"second"});
}

TEST_CASE("a window that is destroyed or detached gives up its paste") {
  ClipboardSession session;
  session.Offer();
  const int fd = session.RequestPaste();
  SUBCASE("destroyed") { session.window.reset(); }
  SUBCASE("detached") { session.window->DetachDelegate(); }
  CHECK(ReaderGone(fd));
  close(fd);
  session.Sync();
  CHECK(session.pasted().empty());
}

TEST_CASE("a destroyed window's paste of its own text is dropped") {
  ClipboardSession session;
  session.Copy("mine");
  session.window->RequestPaste(ClipboardKind::kClipboard);
  session.window.reset();
  session.Sync();
  CHECK(session.pasted().empty());
}

TEST_CASE("without text on the clipboard there is no answer") {
  ClipboardSession session;
  SUBCASE("no selection") {}
  SUBCASE("no text type") { session.Offer({"image/png", "text/html"}); }
  session.window->RequestPaste(ClipboardKind::kClipboard);
  session.Sync();
  CHECK(session.compositor.state().received_types.empty());
  CHECK(session.pasted().empty());
}

TEST_CASE("a drag of text is never accepted, and its offer is destroyed when it leaves") {
  ClipboardSession session;
  session.Offer();
  session.compositor.DragEnter({"text/plain"});
  session.Sync();
  CHECK(std::ranges::count(session.compositor.state().destroyed, "wl_data_offer") == 0);
  session.compositor.DragLeave();
  session.Sync();
  CHECK(std::ranges::count(session.compositor.state().destroyed, "wl_data_offer") == 1);
  CHECK(session.compositor.state().accepts == 0);
  // The clipboard is as it was, and a new selection destroys the old offer.
  session.Answer(session.RequestPaste(), "still here");
  session.Offer();
  CHECK(std::ranges::count(session.compositor.state().destroyed, "wl_data_offer") == 2);
}

TEST_CASE("files that are dropped on a window are told once their list has come") {
  testing::FakeOptions options = {.keymap = kKeymap};
  std::vector<std::string> requests = {"accept text/uri-list", "actions 1 1"};
  std::vector<std::string> refusal = {"accept none", "actions 0 0"};
  std::string finish = "finish";
  SUBCASE("version 3") {}
  SUBCASE("version 3, when the compositor allows no action") {
    options.refuse_drag_action = true;
    finish.clear();  // It would be an error.
  }
  SUBCASE("version 3, from a client that names no actions") { options.source_actions = 0; }
  SUBCASE("version 1, without actions") {
    options.data_device_version = 1;
    requests.pop_back();
    refusal.pop_back();
    finish.clear();
  }
  ClipboardSession session(options);
  FakeCompositor& compositor = session.compositor;
  compositor.DragEnter({"text/plain", "text/uri-list"}, 10, 20);
  compositor.DragMotion(11, 20);
  session.Sync();
  CHECK(compositor.state().drags == requests);
  // Refused where the window does not take them, and taken again.
  compositor.DragMotion(60, 20);
  session.Sync();
  std::vector<std::string> expected = requests;
  expected.append_range(refusal);
  CHECK(compositor.state().drags == expected);
  compositor.DragMotion(12.5, 20);
  session.Sync();
  expected.append_range(requests);
  CHECK(compositor.state().drags == expected);
  CHECK(session.recorder->files_over ==
        std::vector<std::optional<Point>>{{{10, 20}}, {{11, 20}}, {{60, 20}}, {{12.5, 20}}});

  compositor.Drop();
  session.Sync();
  CHECK(session.recorder->files_over.back() == std::nullopt);
  const int fd = compositor.TakeReceiveFd();
  REQUIRE(fd >= 0);
  CHECK(compositor.state().received_types.back() == "text/uri-list");
  // In two parts, and nothing before the end.
  REQUIRE(write(fd, "file:///a%20", 12) == 12);
  session.Sync();
  CHECK(session.recorder->dropped.empty());
  REQUIRE(write(fd, "b\r\nhttps://c\r\nfile:///d\r\n", 26) == 26);
  close(fd);
  while (session.recorder->dropped.empty()) {
    REQUIRE(Run(*session.platform));
  }
  session.Sync();
  CHECK(session.recorder->dropped == std::vector<std::vector<std::string>>{{"/a b", "/d"}});
  CHECK(session.recorder->dropped_at == Point{12.5, 20});
  if (!finish.empty()) {
    expected.push_back(finish);
  }
  CHECK(compositor.state().drags == expected);
  CHECK(std::ranges::count(compositor.state().destroyed, "wl_data_offer") == 1);
}

TEST_CASE("files that are not dropped on a window, or never come, are not told") {
  ClipboardSession session;
  FakeCompositor& compositor = session.compositor;
  size_t offers = 1;
  SUBCASE("they leave") {
    compositor.DragEnter({"text/uri-list"}, 10, 10);
    compositor.DragLeave();
    session.Sync();
    CHECK(session.recorder->files_over.back() == std::nullopt);
  }
  SUBCASE("dropped where they are refused") {
    compositor.DragEnter({"text/uri-list"}, 60, 10);
    compositor.Drop();
    session.Sync();
    CHECK(compositor.state().received_types.empty());
  }
  SUBCASE("the window is gone while the list is on its way") {
    compositor.DragEnter({"text/uri-list"}, 10, 10);
    compositor.Drop();
    session.Sync();
    const int fd = compositor.TakeReceiveFd();
    session.window->DetachDelegate();
    session.Sync();
    // Nobody reads any more, which is told to the other app by a signal without this.
    close(fd);
  }
  SUBCASE("the window is gone while they are over it") {
    compositor.DragEnter({"text/uri-list"}, 10, 10);
    session.Sync();
    session.window->DetachDelegate();
    compositor.DragMotion(11, 10);
    compositor.Drop();
    session.Sync();
    CHECK(compositor.state().drags.back() == "actions 0 0");
  }
  SUBCASE("the seat goes") {
    compositor.DragEnter({"text/uri-list"}, 10, 10);
    session.Sync();
    compositor.RemoveSeat(0);
    session.Sync();
    CHECK(session.recorder->files_over.back() == std::nullopt);
  }
  SUBCASE("the list is too long") {
    compositor.DragEnter({"text/uri-list"}, 10, 10);
    compositor.Drop();
    session.Sync();
    // It ends with a closed pipe, which must not end this process.
    std::thread writer([fd = compositor.TakeReceiveFd()] {
      Feed(fd, "file:///a\n" + std::string(size_t{17} << 20, 'a'));
    });
    while (std::ranges::count(compositor.state().destroyed, "wl_data_offer") == 0) {
      session.Sync();
    }
    writer.join();
  }
  SUBCASE("another drop comes before the list of the first one") {
    compositor.DragEnter({"text/uri-list"}, 10, 10);
    compositor.Drop();
    compositor.DragEnter({"text/uri-list"}, 20, 10);
    compositor.Drop();
    session.Sync();
    close(compositor.TakeReceiveFd());
    close(compositor.TakeReceiveFd());
    session.Sync();  // Reads the end. The next one hears that the offer is gone.
    offers = 2;
  }
  session.Sync();
  CHECK(session.recorder->dropped.empty());
  CHECK(static_cast<size_t>(std::ranges::count(compositor.state().destroyed, "wl_data_offer")) ==
        offers);
}

TEST_CASE("files that were dropped arrive also if the seat goes before their list has come") {
  ClipboardSession session;
  session.compositor.DragEnter({"text/uri-list"}, 10, 10);
  session.compositor.Drop();
  session.Sync();
  session.compositor.RemoveSeat(0);
  session.Sync();
  std::thread writer([fd = session.compositor.TakeReceiveFd()] { Feed(fd, "file:///a"); });
  while (session.recorder->dropped.empty()) {
    REQUIRE(Run(*session.platform));
  }
  writer.join();
  CHECK(session.recorder->dropped == std::vector<std::vector<std::string>>{{"/a"}});
}

TEST_CASE("files that can only be moved are refused") {
  ClipboardSession session({.source_actions = 2, .keymap = kKeymap});
  session.compositor.DragEnter({"text/uri-list"}, 10, 10);
  session.compositor.Drop();
  session.Sync();
  CHECK(session.compositor.state().accepts == 0);
  CHECK(session.recorder->files_over.back() == std::nullopt);
  CHECK(session.compositor.state().received_types.empty());
}

TEST_CASE("the clipboard works whichever of the seat and its manager comes first") {
  testing::FakeOptions options = {.keymap = kKeymap};
  SUBCASE("seat first") {}
  SUBCASE("manager first") { options.data_device_first = true; }
  SUBCASE("version 1") { options.data_device_version = 1; }
  ClipboardSession session(options);
  CHECK(session.compositor.state().data_devices == 1);
  session.Copy("text");
  CHECK(session.ReadCopy(session.compositor.ReadSelection()) == "text");
}

TEST_CASE("without a data device manager or a seat the clipboard does nothing") {
  testing::FakeOptions options = {.keymap = kKeymap};
  SUBCASE("no manager") { options.data_device_version = 0; }
  SUBCASE("no seat") { options.seat_version = 0; }
  ClipboardSession session(options);
  session.Copy("text");
  session.window->RequestPaste(ClipboardKind::kClipboard);
  session.Sync();
  CHECK(session.compositor.state().selection_serials.empty());
  CHECK(session.pasted().empty());
}

TEST_CASE("the clipboard moves to the next seat") {
  ClipboardSession session;
  session.compositor.KeyboardEnter();
  session.Sync();
  session.Copy("mine");
  session.compositor.RemoveSeat(0);
  SyncSeats(session);
  const std::vector<std::string> destroyed = session.compositor.state().destroyed;
  for (const char* gone : {"wl_data_device", "wl_data_source", "zwp_primary_selection_device_v1"}) {
    CHECK(std::ranges::count(destroyed, gone) == 1);
  }
  session.window->RequestPaste(ClipboardKind::kClipboard);
  session.Copy("nowhere");

  session.compositor.AddSeat();
  SyncSeats(session);
  CHECK(session.compositor.state().data_devices == 2);
  session.Offer();
  session.Answer(session.RequestPaste(), "theirs");
  CHECK(session.pasted() == std::vector<std::string>{"theirs"});
}

TEST_CASE("the primary selection is copied and pasted beside the clipboard") {
  ClipboardSession session;
  session.Copy("clipboard");
  const uint32_t serial = session.compositor.KeyboardEnter();
  session.Sync();
  session.window->SetClipboard(ClipboardKind::kPrimary, "chọn");
  session.Sync();
  CHECK(session.compositor.state().primary_serials == std::vector{serial});
  CHECK(session.ReadCopy(session.compositor.ReadPrimary()) == "chọn");
  CHECK(session.ReadCopy(session.compositor.ReadSelection()) == "clipboard");
  // This client's own comes back through the compositor.
  session.window->RequestPaste(ClipboardKind::kPrimary);
  session.Flush();
  session.Answer(session.compositor.TakeReceiveFd(), "chọn");
  CHECK(session.pasted() == std::vector<std::string>{"chọn"});

  // Another client takes it.
  session.compositor.CancelPrimary();
  session.compositor.OfferPrimary({"text/html", "UTF8_STRING"});
  session.Sync();
  session.window->RequestPaste(ClipboardKind::kPrimary);
  session.Flush();
  const int fd = session.compositor.TakeReceiveFd();
  REQUIRE(fd >= 0);
  CHECK(session.compositor.state().received_types.back() == "UTF8_STRING");
  session.Answer(fd, "theirs");
  CHECK(session.pasted() == std::vector<std::string>{"chọn", "theirs"});
  session.window->RequestPaste(ClipboardKind::kClipboard);
  session.Sync();
  CHECK(session.pasted().back() == "clipboard");
}

TEST_CASE("a primary selection that is larger than a pipe comes back whole") {
  ClipboardSession session;
  std::string text;
  for (int i = 0; text.size() < 300'000; ++i) {
    text += std::to_string(i) + " ";
  }
  session.window->SetClipboard(ClipboardKind::kPrimary, text);
  session.Sync();
  session.Sync();  // The offer that the compositor answers with may miss the first one.
  session.window->RequestPaste(ClipboardKind::kPrimary);
  session.Flush();
  const int fd = session.compositor.TakeReceiveFd();
  REQUIRE(fd >= 0);
  session.compositor.SendPrimaryTo(fd);
  while (session.pasted().empty()) {
    REQUIRE(Run(*session.platform));
  }
  CHECK(session.pasted()[0] == text);
}

TEST_CASE("a primary selection that the compositor ignored does not hide that of another client") {
  ClipboardSession session({.refuse_primary = true, .keymap = kKeymap});
  session.window->SetClipboard(ClipboardKind::kPrimary, "ignored");
  session.Sync();
  session.compositor.OfferPrimary({"text/plain"});
  session.Sync();
  session.window->RequestPaste(ClipboardKind::kPrimary);
  session.Flush();
  const int fd = session.compositor.TakeReceiveFd();
  REQUIRE(fd >= 0);
  session.Answer(fd, "theirs");
  CHECK(session.pasted() == std::vector<std::string>{"theirs"});
}

TEST_CASE("without a primary selection the middle button pastes nothing") {
  testing::FakeOptions options = {.keymap = kKeymap};
  SUBCASE("no manager") { options.primary_selection = false; }
  SUBCASE("no seat") { options.seat_version = 0; }
  SUBCASE("the compositor ignores it") { options.refuse_primary = true; }
  ClipboardSession session(options);
  session.window->SetClipboard(ClipboardKind::kPrimary, "text");
  session.Sync();
  session.window->RequestPaste(ClipboardKind::kPrimary);
  session.Sync();
  CHECK(session.pasted().empty());
}

// A window that has been configured, with input, and popups to open in it.
struct PopupSession : InputSession {
  struct Popup {
    std::unique_ptr<Recorder> recorder;
    std::unique_ptr<PlatformWindow> window;
  };

  using InputSession::InputSession;

  // A press of the primary button in the window, returning its serial.
  uint32_t Click() {
    compositor.PointerEnter(1, 1);
    const uint32_t serial = compositor.PointerButton(BTN_LEFT, true);
    compositor.PointerButton(BTN_LEFT, false);
    Frame();
    return serial;
  }

  Popup Open(const PopupOptions& options = {.anchor = {0, 0, 10, 10}, .size = {80, 40}},
             PlatformWindow* parent = nullptr) {
    Popup popup{.recorder = std::make_unique<Recorder>(*platform), .window = nullptr};
    auto made =
      platform->CreatePopup(parent != nullptr ? *parent : *window, options, popup.recorder.get());
    REQUIRE(made);
    popup.window = std::move(*made);
    Sync();
    return popup;
  }

  // Configures the popup that the compositor's events go to.
  void Shown(int32_t width = 80, int32_t height = 40) {
    compositor.Configure(width, height);
    Sync();
  }
};

TEST_CASE("a window copies and pastes for an item of its popup, which has the keyboard") {
  PopupSession session;
  session.compositor.KeyboardEnter();
  session.compositor.OfferSelection({"text/plain;charset=utf-8"});
  session.Sync();
  const auto popup = session.Open();
  session.compositor.KeyboardLeave();
  session.compositor.Target(1);
  session.Shown();
  // The press that chooses, on the popup.
  const uint32_t serial = session.Click();
  SUBCASE("copy") {
    session.window->SetClipboard(ClipboardKind::kClipboard, "copied");
    session.Sync();
    CHECK(session.compositor.state().selection_serials == std::vector{serial});
  }
  SUBCASE("paste") {
    session.window->RequestPaste(ClipboardKind::kClipboard);
    session.Flush();
    const int fd = session.compositor.TakeReceiveFd();
    REQUIRE(fd >= 0);
    std::thread writer([fd] { Feed(fd, "pasted"); });
    while (session.recorder->pasted.empty()) {
      REQUIRE(Run(*session.platform));
    }
    writer.join();
    CHECK(session.recorder->pasted == std::vector<std::string>{"pasted"});
    CHECK(popup.recorder->pasted.empty());
  }
}

TEST_CASE("a popup is placed below its anchor, or where the compositor has room") {
  PopupSession session;
  const auto popup = session.Open({.anchor = {10.5F, 20.25F, 30, 10}, .size = {80, 40}});
  const FakeState state = session.compositor.state();
  REQUIRE(state.popups.size() == 1);
  CHECK(state.popups[0].parent == 0);
  CHECK(state.popups[0].size == std::pair<int32_t, int32_t>{80, 40});
  CHECK(state.popups[0].anchor_rect == std::array<int32_t, 4>{10, 20, 31, 11});
  CHECK(state.popups[0].anchor == XDG_POSITIONER_ANCHOR_BOTTOM_LEFT);
  CHECK(state.popups[0].gravity == XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
  CHECK(state.popups[0].constraint_adjustment == (XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y |
                                                  XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
                                                  XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y));
  CHECK(state.commits == 2);
  CHECK(state.buffer_attaches == 0);
  // The positioner is not needed once the popup is made.
  CHECK(state.destroyed == std::vector<std::string>{"xdg_positioner"});
}

TEST_CASE("an anchor is cut to the parent, and nothing is empty") {
  PopupSession session;
  const auto wide = session.Open({.anchor = {-5, 40, 200, 30}, .size = {0, 0}});
  const auto outside = session.Open({.anchor = {300, -20, 0, 0}, .size = {80, 40}});
  const FakeState state = session.compositor.state();
  REQUIRE(state.popups.size() == 2);
  CHECK(state.popups[0].anchor_rect == std::array<int32_t, 4>{0, 40, 101, 11});
  CHECK(state.popups[0].size == std::pair<int32_t, int32_t>{1, 1});
  CHECK(state.popups[1].anchor_rect == std::array<int32_t, 4>{100, 0, 1, 1});
}

TEST_CASE("a popup has the size the compositor gives it") {
  PopupSession session;
  const auto popup = session.Open();
  CHECK(popup.recorder->configures.empty());
  const uint32_t serial = session.compositor.Configure(80, 25);
  session.Sync();
  REQUIRE(popup.recorder->configures.size() == 1);
  CHECK(popup.recorder->configures[0] ==
        WindowMetrics{.size = {80, 25}, .pixel_size = {80, 25}, .scale = 1});
  CHECK(session.recorder->configures.size() == 1);

  session.Present(popup.window->PrepareCommit(), popup.window.get());
  REQUIRE(session.compositor.WaitFor([](const FakeState& state) { return state.commits == 3; }));
  CHECK(session.compositor.state().acked_serials == std::vector{serial});
  CHECK(session.compositor.state().viewport_destination == std::pair<int32_t, int32_t>{80, 25});
}

TEST_CASE("a popup is moved next to a new anchor") {
  PopupSession session;
  session.Configure(200, 100);
  const auto popup = session.Open();
  // Made smaller by the compositor than asked for.
  session.Shown(80, 30);
  session.Present(popup.window->PrepareCommit(), popup.window.get());
  REQUIRE(popup.window->Reposition({190.5F, 60, 30, 10}));
  session.Sync();
  const FakeState moved = session.compositor.state();
  REQUIRE(moved.repositions.size() == 1);
  const testing::FakePopup& asked = moved.repositions[0];
  CHECK(asked.size == std::pair<int32_t, int32_t>{80, 40});
  CHECK(asked.parent_size == std::pair<int32_t, int32_t>{200, 100});
  CHECK(asked.anchor_rect == std::array<int32_t, 4>{190, 60, 10, 10});
  CHECK(asked.anchor == moved.popups[0].anchor);
  CHECK(asked.gravity == moved.popups[0].gravity);
  CHECK(asked.constraint_adjustment == moved.popups[0].constraint_adjustment);
  CHECK(std::ranges::count(moved.destroyed, "xdg_positioner") == 2);

  // The same metrics still ask for a frame, which acks them.
  session.compositor.Repositioned();
  const uint32_t serial = session.compositor.Configure(80, 30);
  session.Sync();
  REQUIRE(popup.recorder->configures.size() == 2);
  CHECK(popup.recorder->configures[1] == popup.recorder->configures[0]);
  session.Present(popup.window->PrepareCommit(), popup.window.get());
  REQUIRE(session.compositor.WaitFor(
    [serial](const FakeState& state) { return state.acked_serials.back() == serial; }));
}

TEST_CASE("a popup cannot be moved before version 3, nor once closed, and a window never") {
  uint32_t version = 3;
  SUBCASE("version 1") { version = 1; }
  SUBCASE("version 2") { version = 2; }
  SUBCASE("closed") {}
  PopupSession session({.wm_base_version = version, .keymap = kKeymap});
  CHECK_FALSE(session.window->Reposition({0, 0, 10, 10}));
  const auto popup = session.Open();
  if (version == 3) {
    session.compositor.PopupDone();
    session.Sync();
  }
  CHECK_FALSE(popup.window->Reposition({0, 20, 10, 10}));
  session.Sync();
  CHECK(session.compositor.state().repositions.empty());
}

TEST_CASE("a popup grabs with the serial of the latest press") {
  PopupSession session;
  uint32_t serial = 0;
  SUBCASE("a button") { serial = session.Click(); }
  SUBCASE("a key") {
    session.compositor.KeyboardEnter();
    serial = session.compositor.Key(KEY_SPACE, true);
    session.compositor.Key(KEY_SPACE, false);
  }
  SUBCASE("not the keyboard's entry after it") {
    serial = session.Click();
    session.compositor.KeyboardEnter();
  }
  session.Sync();
  const auto popup = session.Open();
  REQUIRE(session.compositor.state().popups.size() == 1);
  CHECK(session.compositor.state().popups[0].grab_serial == serial);
}

TEST_CASE("a popup open while the seat goes leaves the next seat free to grab") {
  PopupSession session;
  session.Click();
  const auto old = session.Open();
  session.compositor.RemoveSeat(0);
  SyncSeats(session);
  session.compositor.AddSeat();
  SyncSeats(session);
  // Without a press of the new seat there is nothing to grab with.
  const auto silent = session.Open();
  CHECK(session.compositor.state().popups.back().grab_serial == 0);

  session.compositor.Target(0);
  const uint32_t serial = session.Click();
  const auto popup = session.Open();
  CHECK(session.compositor.state().popups.back().grab_serial == serial);
}

TEST_CASE("without a press or a seat a popup opens without a grab") {
  testing::FakeOptions options{.keymap = kKeymap};
  SUBCASE("no press yet") {}
  SUBCASE("no seat") { options.seat_version = 0; }
  PopupSession session(options);
  session.compositor.KeyboardEnter();
  session.Sync();
  const auto popup = session.Open();
  REQUIRE(session.compositor.state().popups.size() == 1);
  CHECK(session.compositor.state().popups[0].grab_serial == 0);
}

TEST_CASE("a click that closes a popup is not the first half of a double click") {
  PopupSession session;
  session.Click();
  auto popup = session.Open();
  session.compositor.Target(0);
  constexpr uint32_t kTime = 1000;
  const auto press = [&session] {
    session.compositor.PointerButton(BTN_LEFT, true, kTime);
    session.compositor.PointerButton(BTN_LEFT, false, kTime);
    session.Frame();
    return session.pointer()[session.pointer().size() - 2].clicks;
  };
  press();
  CHECK(press() > 1);
  popup.window.reset();
  CHECK(press() == 1);
  CHECK(press() == 2);
}

TEST_CASE("a popup that the compositor closes is reported once") {
  PopupSession session;
  const auto popup = session.Open();
  session.compositor.PopupDone();
  session.compositor.PopupDone();
  session.Sync();
  CHECK(popup.recorder->close_requests == 1);
  CHECK(session.recorder->close_requests == 0);
}

TEST_CASE("what closing a popup changes is told to the input method at once") {
  PopupSession session;
  struct Field final : TextInputClient {
    const std::string& text() const override { return value; }
    TextSelection selection() const override { return {}; }
    Rect GetCaretRect() const override { return {}; }
    bool password() const override { return false; }
    bool multiline() const override { return false; }

    std::string value;
  } field;
  session.window->SetTextInput(&field);
  session.compositor.TextInputEnter();
  session.Sync();
  const auto popup = session.Open();
  popup.recorder->on_close = [&session, &field] {
    field.value = "đóng";
    session.window->TextInputChanged(TextChangeCause::kOther);
  };
  RunWithQueued(session, [&session] { session.compositor.PopupDone(); });
  CHECK(session.compositor.WaitFor(
    [](const FakeState& state) { return state.text_input_commits == 2; }));
}

TEST_CASE("a detached popup is not told that it was closed") {
  PopupSession session;
  const auto popup = session.Open();
  popup.window->DetachDelegate();
  session.compositor.PopupDone();
  session.Sync();
  CHECK(popup.recorder->close_requests == 0);
}

TEST_CASE("nested popups grab in turn, and tasks destroy them topmost first") {
  PopupSession session;
  session.Click();
  auto first = session.Open();
  session.Shown();
  auto second = session.Open({.anchor = {0, 0, 10, 10}, .size = {50, 30}}, first.window.get());
  const FakeState opened = session.compositor.state();
  REQUIRE(opened.popups.size() == 2);
  CHECK(opened.popups[1].parent == 1);
  CHECK(opened.popups[1].grab_serial != 0);

  // As `Window` does, all in one turn of the loop.
  for (auto* window : {&second.window, &first.window, &session.window}) {
    session.platform->Post([owned = std::move(*window)] {});
  }
  session.platform->Post([&session] { session.platform->Quit(); });
  CHECK(Run(*session.platform));
  REQUIRE(session.compositor.WaitFor(
    [](const FakeState& state) { return std::ranges::count(state.destroyed, "wl_surface") == 3; }));
  std::vector<std::string> roles;
  for (const std::string& name : session.compositor.state().destroyed) {
    if (name == "xdg_popup" || name == "xdg_toplevel") {
      roles.push_back(name);
    }
  }
  CHECK(roles == std::vector<std::string>{"xdg_popup", "xdg_popup", "xdg_toplevel"});
  // Fails if the compositor raised an error.
  session.Sync();
}

TEST_CASE("a popup only grabs on top of the popup that has the grab") {
  PopupSession session;
  session.Click();
  const auto first = session.Open();
  SUBCASE("beside it, without a grab") {
    const auto second = session.Open();
    CHECK(session.compositor.state().popups[1].grab_serial == 0);
  }
  SUBCASE("beside it once it is closed, with one") {
    session.compositor.PopupDone();
    session.Sync();
    const auto second = session.Open();
    CHECK(session.compositor.state().popups[1].grab_serial != 0);
  }
  SUBCASE("on a popup without a grab, without one") {
    session.Shown();
    const auto beside = session.Open();
    session.Shown();
    const auto child =
      session.Open({.anchor = {0, 0, 1, 1}, .size = {10, 10}}, beside.window.get());
    CHECK(session.compositor.state().popups[2].grab_serial == 0);
  }
}

TEST_CASE("a popup cannot be opened in a window that is not shown") {
  Recorder* recorder = nullptr;
  const PopupOptions options{.anchor = {0, 0, 10, 10}, .size = {80, 40}};
  SUBCASE("before the parent's first configure") {
    Session session;
    recorder = session.recorder.get();
    CHECK_FALSE(session.platform->CreatePopup(*session.window, options, recorder));
  }
  SUBCASE("in a popup that the compositor closed") {
    PopupSession session;
    const auto popup = session.Open();
    session.Shown();
    session.compositor.PopupDone();
    session.Sync();
    CHECK_FALSE(session.platform->CreatePopup(*popup.window, options, session.recorder.get()));
  }
}

TEST_CASE("the keyboard and the pointer go to a popup and come back") {
  PopupSession session;
  session.compositor.KeyboardEnter();
  session.Click();
  auto popup = session.Open();
  session.Shown();
  const size_t parent_events = session.pointer().size();

  session.compositor.KeyboardLeave();
  session.compositor.PointerLeave();
  session.compositor.Target(1);
  session.compositor.KeyboardEnter();
  session.compositor.PointerEnter(3, 4);
  session.compositor.Key(KEY_DOWN, true);
  session.Frame();
  CHECK(session.focus() == std::vector{true, false});
  CHECK(popup.recorder->focus_changes == std::vector{true});
  CHECK(popup.recorder->key_events.size() == 1);
  REQUIRE(popup.recorder->pointer_events.size() == 1);
  CHECK(popup.recorder->pointer_events[0].position == Point{3, 4});
  REQUIRE(session.pointer().size() == parent_events + 1);
  CHECK(session.pointer().back().action == PointerAction::kLeave);

  popup.window.reset();
  SUBCASE("events that name the dead popup") {
    session.compositor.KeyboardLeave();
    session.compositor.PointerLeave();
  }
  SUBCASE("only the parent's") {}
  session.compositor.Target(0);
  session.compositor.KeyboardEnter();
  session.compositor.PointerEnter(5, 6);
  session.compositor.Key(KEY_TAB, true);
  session.Frame();
  CHECK(session.focus() == std::vector{true, false, true});
  REQUIRE(session.keys().size() == 1);
  CHECK(session.keys()[0].key == Key::kTab);
  CHECK(session.pointer().back().position == Point{5, 6});
}

TEST_CASE("a popup starts with its parent's scale, until it has its own") {
  PopupSession session;
  session.compositor.PreferredScale(150);
  session.Sync();
  const auto popup = session.Open();
  session.Shown();
  REQUIRE(popup.recorder->configures.size() == 1);
  CHECK(popup.recorder->configures[0] ==
        WindowMetrics{.size = {80, 40}, .pixel_size = {100, 50}, .scale = 1.25F});
  session.compositor.PreferredScale(180);
  session.Sync();
  REQUIRE(popup.recorder->configures.size() == 2);
  CHECK(popup.recorder->configures[1].pixel_size == PixelSize{120, 60});
  CHECK(session.recorder->configures.back().scale == 1.25F);
}

constexpr float kBarHeight = 30;
constexpr uint32_t kClientSide = 1;  // Of zxdg_toplevel_decoration_v1.
constexpr uint32_t kServerSide = 2;
constexpr EdgeSet kAllEdges = {.top = true, .bottom = true, .left = true, .right = true};

// A window with a title bar height, whose compositor has no xdg-decoration unless said.
struct BarSession : Session {
  explicit BarSession(const testing::FakeOptions& options = {.decoration = false})
      : Session(options, kBarHeight) {}

  // Configures, handles it, presents a frame for it and returns the metrics that it brought.
  WindowMetrics Next(int32_t width = 0, int32_t height = 0,
                     const std::vector<uint32_t>& states = {}) {
    const size_t seen = recorder->configures.size();
    compositor.Configure(width, height, states);
    Sync();
    REQUIRE(recorder->configures.size() == seen + 1);
    Present(window->PrepareCommit());
    Sync();
    return recorder->configures.back();
  }
};

TEST_CASE("without xdg-decoration the app draws the title bar, which adds to its sizes") {
  BarSession session;
  CHECK(session.compositor.state().min_size == std::pair{90, 70});
  const WindowMetrics metrics = session.Next();
  CHECK(metrics.size == Size{101, 81});
  CHECK(metrics.pixel_size == PixelSize{101, 81});
  CHECK(metrics.frame == WindowFrameState{.title_bar = true, .resizable = kAllEdges});
}

TEST_CASE("a compositor that draws the title bar leaves the sizes as they are") {
  BarSession session({});
  SUBCASE("saying so") { session.compositor.DecorationMode(kServerSide); }
  SUBCASE("saying nothing") {}
  const WindowMetrics metrics = session.Next();
  CHECK(metrics.size == Size{101, 51});
  CHECK(metrics.frame == WindowFrameState{});
  CHECK(session.compositor.state().min_size == std::pair{80, 40});
}

TEST_CASE("the decoration mode applies with the next configure, and keeps the content's height") {
  BarSession session({});
  session.compositor.DecorationMode(kClientSide);
  CHECK(session.Next().size == Size{101, 81});
  CHECK(session.compositor.state().min_size == std::pair{90, 70});

  session.compositor.DecorationMode(kServerSide);
  session.Sync();
  CHECK(session.recorder->configures.size() == 1);
  CHECK(session.compositor.state().min_size == std::pair{90, 70});
  const WindowMetrics metrics = session.Next();
  CHECK(metrics.size == Size{101, 51});
  CHECK_FALSE(metrics.frame.title_bar);
  CHECK(session.compositor.state().min_size == std::pair{80, 40});
}

TEST_CASE("a window is no smaller than its title bar, also if the app sets no limit") {
  BarSession session;
  Recorder recorder(*session.platform);
  const auto window = session.platform->CreateWindow(
    {.size = {50, 100}, .limits = {.title_bar_height = kBarHeight, .title_bar_min_width = 90}},
    &recorder);
  REQUIRE(window);
  session.Sync();
  session.compositor.Configure(0, 0);
  session.Sync();
  REQUIRE(recorder.configures.size() == 1);
  CHECK(recorder.configures[0].size == Size{90, 130});
  CHECK(session.compositor.state().min_size == std::pair{90, 30});
}

TEST_CASE("the least size changes with the frame that has the title bar") {
  BarSession session({});
  session.compositor.DecorationMode(kClientSide);
  session.compositor.Configure(0, 0);
  session.Sync();
  CHECK(session.compositor.state().min_size == std::pair{80, 40});
  session.Present(session.window->PrepareCommit());
  session.Sync();
  CHECK(session.compositor.state().min_size == std::pair{90, 70});
}

TEST_CASE("a title bar that comes while maximized adds to the size that is restored") {
  BarSession session({});
  CHECK(session.Next(300, 200).size == Size{300, 200});
  CHECK(session.Next(800, 600, {XDG_TOPLEVEL_STATE_MAXIMIZED}).size == Size{800, 600});
  session.compositor.DecorationMode(kClientSide);
  CHECK(session.Next(800, 600, {XDG_TOPLEVEL_STATE_MAXIMIZED}).size == Size{800, 600});
  CHECK(session.Next().size == Size{300, 230});
}

TEST_CASE("the states of the window reach the app, and a maximized one cannot be resized") {
  BarSession session;
  CHECK(session.Next(0, 0, {XDG_TOPLEVEL_STATE_ACTIVATED}).frame ==
        WindowFrameState{.title_bar = true, .active = true, .resizable = kAllEdges});
  CHECK(session.Next(800, 600, {XDG_TOPLEVEL_STATE_MAXIMIZED}).frame ==
        WindowFrameState{.title_bar = true, .maximized = true});
  const WindowMetrics fullscreen = session.Next(1000, 700, {XDG_TOPLEVEL_STATE_FULLSCREEN});
  CHECK(fullscreen.frame == WindowFrameState{});
  CHECK(fullscreen.size == Size{1000, 700});
  CHECK(session.compositor.state().min_size == std::pair{80, 40});
}

TEST_CASE("a tiled edge cannot be resized") {
  BarSession session;
  const WindowMetrics metrics =
    session.Next(0, 0, {XDG_TOPLEVEL_STATE_TILED_LEFT, XDG_TOPLEVEL_STATE_TILED_TOP});
  CHECK(metrics.frame.resizable == EdgeSet{.bottom = true, .right = true});
}

TEST_CASE("a size left open is the one the window had while floating") {
  BarSession session;
  CHECK(session.Next(300, 200).size == Size{300, 200});
  CHECK(session.Next(800, 600, {XDG_TOPLEVEL_STATE_MAXIMIZED}).size == Size{800, 600});
  CHECK(session.Next().size == Size{300, 200});
  CHECK(session.Next(1000, 700, {XDG_TOPLEVEL_STATE_FULLSCREEN}).size == Size{1000, 700});
  CHECK(session.Next().size == Size{300, 200});
  CHECK(session.Next(400, 600, {XDG_TOPLEVEL_STATE_TILED_LEFT}).size == Size{400, 600});
  CHECK(session.Next().size == Size{300, 200});
}

TEST_CASE("a window that is too small for its new limits grows, unless it is told its size") {
  BarSession session;
  CHECK(session.Next(300, 200).size == Size{300, 200});
  session.window->SetLimits({.min_size = {400, 100}, .title_bar_height = 60});
  REQUIRE(session.recorder->configures.size() == 2);
  CHECK(session.recorder->configures.back().size == Size{400, 200});
  session.Present(session.window->PrepareCommit());
  session.Sync();
  CHECK(session.compositor.state().min_size == std::pair{400, 160});
  CHECK(session.compositor.state().viewport_destination == std::pair<int32_t, int32_t>{400, 200});
  // The compositor may still say the old size, such as when the window gets the focus.
  CHECK(session.Next(300, 200, {XDG_TOPLEVEL_STATE_ACTIVATED}).size == Size{400, 200});
  // While the user resizes it, the window is no larger than it is told.
  CHECK(session.Next(300, 200, {XDG_TOPLEVEL_STATE_RESIZING}).size == Size{300, 200});
  CHECK(session.Next(300, 200).size == Size{400, 200});

  CHECK(session.Next(500, 300, {XDG_TOPLEVEL_STATE_TILED_LEFT}).size == Size{500, 300});
  const size_t seen = session.recorder->configures.size();
  session.window->SetLimits({.min_size = {700, 500}});
  CHECK(session.recorder->configures.size() == seen);
  CHECK(session.Next().size == Size{700, 500});
  // Smaller ones leave it as it is.
  session.window->SetLimits({.min_size = {70, 50}});
  CHECK(session.recorder->configures.size() == seen + 1);
}

TEST_CASE("a window of a fixed size keeps it, unless the compositor says otherwise") {
  BarSession session;
  CHECK(session.compositor.state().max_size == std::pair{0, 0});
  Recorder recorder(*session.platform);
  const WindowLimits limits = {.min_size = {200, 100}, .fixed = true, .title_bar_height = 30};
  const auto window =
    session.platform->CreateWindow({.size = {200, 100}, .limits = limits}, &recorder);
  REQUIRE(window);
  const auto next = [&](int32_t width, int32_t height, const std::vector<uint32_t>& states = {}) {
    session.compositor.Configure(width, height, states);
    session.Sync();
    REQUIRE_FALSE(recorder.configures.empty());
    session.Present((*window)->PrepareCommit(), window->get());
    session.Sync();
    return recorder.configures.back();
  };
  session.Sync();
  const WindowMetrics first = next(0, 0);
  CHECK(first.size == Size{200, 130});
  CHECK(first.frame == WindowFrameState{.title_bar = true, .can_maximize = false});
  CHECK(session.compositor.state().min_size == std::pair{200, 130});
  CHECK(session.compositor.state().max_size == std::pair{200, 130});
  CHECK(next(500, 400).size == Size{200, 130});
  CHECK(next(500, 400, {XDG_TOPLEVEL_STATE_TILED_LEFT}).size == Size{500, 400});
  const WindowMetrics maximized = next(800, 600, {XDG_TOPLEVEL_STATE_MAXIMIZED});
  CHECK(maximized.size == Size{800, 600});
  CHECK(maximized.frame.can_maximize);
  CHECK(next(0, 0).size == Size{200, 130});

  for (const Size size : {Size{300, 150}, Size{100, 50}}) {
    CAPTURE(size.width);
    (*window)->SetLimits({.min_size = size, .fixed = true});
    CHECK(recorder.configures.back().size == size);
    session.Present((*window)->PrepareCommit(), window->get());
    session.Sync();
    const std::pair sent{static_cast<int32_t>(size.width), static_cast<int32_t>(size.height)};
    CHECK(session.compositor.state().min_size == sent);
    CHECK(session.compositor.state().max_size == sent);
  }
}

constexpr uint32_t kFullscreen = XDG_TOPLEVEL_STATE_FULLSCREEN;

TEST_CASE("a window asks for the whole screen and is told what comes of it") {
  using Requests = std::vector<std::string>;
  using Told = std::vector<bool>;
  BarSession session;
  CHECK(session.Next(300, 200).size == Size{300, 200});
  session.compositor.FinishFrames();
  session.Sync();
  session.Sync();
  Told& told = session.recorder->told_fullscreen;
  told.clear();

  session.window->SetFullscreen(true);
  session.Sync();
  CHECK(session.compositor.state().window_requests == Requests{"fullscreen"});
  CHECK(told.empty());
  SUBCASE("it gets it, and its size back") {
    CHECK(session.Next(1000, 700, {kFullscreen}).size == Size{1000, 700});
    CHECK(told == Told{true});
    session.window->SetFullscreen(false);
    session.Sync();
    CHECK(session.compositor.state().window_requests.back() == "unfullscreen");
    CHECK(session.Next().size == Size{300, 200});
    CHECK(told == Told{true, false});
  }
  SUBCASE("the compositor refuses") {
    session.Next(300, 200);
    CHECK(told == Told{false});
    CHECK(session.compositor.state().window_requests == Requests{"fullscreen"});
  }
  SUBCASE("the compositor ends it") {
    session.Next(1000, 700, {kFullscreen});
    session.Next();
    CHECK(told == Told{true, false});
    CHECK(session.compositor.state().window_requests == Requests{"fullscreen"});
  }
}

TEST_CASE("a configure from before a request for fullscreen is no answer to it") {
  using Told = std::vector<bool>;
  BarSession session;
  session.Next(300, 200);
  session.compositor.FinishFrames();
  session.Sync();
  session.Sync();
  Told& told = session.recorder->told_fullscreen;
  told.clear();

  SUBCASE("asking once") {
    session.compositor.Configure(300, 200);
    session.window->SetFullscreen(true);
  }
  SUBCASE("asking again and again") {
    session.window->SetFullscreen(true);
    session.window->SetFullscreen(false);
    session.Flush();
    REQUIRE(session.compositor.WaitFor(
      [](const FakeState& state) { return state.window_requests.size() == 2; }));
    session.compositor.Configure(1000, 700, {kFullscreen});
    session.compositor.Configure(300, 200);
    session.window->SetFullscreen(true);
  }
  session.Sync();
  CHECK(told.empty());
  session.Next(1000, 700, {kFullscreen});
  CHECK(told == Told{true});
}

TEST_CASE("a compositor without fullscreen windows ignores the request, which is no") {
  BarSession session({.wm_base_version = 5, .decoration = false});
  session.compositor.Capabilities({XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE});
  session.Next(300, 200);
  session.compositor.FinishFrames();
  session.Sync();
  session.Sync();
  session.recorder->told_fullscreen.clear();
  session.window->SetFullscreen(true);
  session.Sync();
  session.Sync();
  CHECK(session.recorder->told_fullscreen == std::vector{false});
}

TEST_CASE("a window that opens fullscreen is told no only once it is on the screen") {
  using Told = std::vector<bool>;
  BarSession session;
  Recorder recorder(*session.platform);
  const auto window =
    session.platform->CreateWindow({.size = {50, 100}, .fullscreen = true}, &recorder);
  REQUIRE(window);
  session.Sync();
  CHECK(session.compositor.state().window_requests == std::vector<std::string>{"fullscreen"});
  SUBCASE("a compositor that does it at once") {
    session.compositor.Configure(1000, 700, {kFullscreen});
    session.Sync();
    CHECK(recorder.told_fullscreen == Told{true});
  }
  SUBCASE("a compositor that waits for the first frame") {
    session.compositor.Configure(0, 0);
    session.Sync();
    session.Present((*window)->PrepareCommit(), window->get());
    session.Sync();
    CHECK(recorder.told_fullscreen.empty());
    SUBCASE("and does it") {
      // The order of sway.
      session.compositor.FinishFrames();
      session.compositor.Configure(1000, 700, {kFullscreen});
      session.Sync();
      session.Sync();  // For the answer to what the first one made the window ask.
      CHECK(recorder.told_fullscreen == Told{true});
    }
    SUBCASE("and refuses") {
      session.compositor.FinishFrames();
      session.Sync();
      session.Sync();
      CHECK(recorder.told_fullscreen == Told{false});
    }
  }
}

constexpr uint32_t kMaximized = XDG_TOPLEVEL_STATE_MAXIMIZED;

TEST_CASE("a window asks to be maximized and is told what comes of it") {
  using Requests = std::vector<std::string>;
  using Told = std::vector<bool>;
  BarSession session;
  session.Next(300, 200);
  session.compositor.FinishFrames();
  session.Sync();
  session.Sync();
  Told& told = session.recorder->told_maximized;
  told.clear();

  // One from before the request is no answer.
  session.compositor.Configure(300, 200);
  session.window->SetMaximized(true);
  session.Sync();
  CHECK(session.compositor.state().window_requests == Requests{"maximize"});
  CHECK(told.empty());
  SUBCASE("it is, and gets its size back") {
    CHECK(session.Next(800, 600, {kMaximized}).size == Size{800, 600});
    CHECK(told == Told{true});
    session.window->SetMaximized(false);
    session.Sync();
    CHECK(session.compositor.state().window_requests.back() == "unmaximize");
    CHECK(session.Next().size == Size{300, 200});
    CHECK(told == Told{true, false});
  }
  SUBCASE("the compositor refuses") {
    session.Next(300, 200);
    CHECK(told == Told{false});
  }
  SUBCASE("while fullscreen it is not told that it is not") {
    session.Next(800, 600, {kMaximized});
    session.Next(1000, 700, {kFullscreen});
    CHECK(told == Told{true});
    session.Next(1000, 700, {kFullscreen, kMaximized});
    CHECK(told == Told{true, true});
    session.Next(300, 200);
    CHECK(told == Told{true, true, false});
  }
  SUBCASE("a request for fullscreen meanwhile does not lose the answer") {
    session.recorder->told_fullscreen.clear();
    session.window->SetFullscreen(true);
    session.Sync();
    session.Next(800, 600, {kMaximized});
    CHECK(told == Told{true});
    CHECK(session.recorder->told_fullscreen == Told{false});
  }
}

TEST_CASE("a compositor that cannot maximize ignores the request, which is no") {
  BarSession session({.wm_base_version = 5, .decoration = false});
  session.compositor.Capabilities({XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN});
  session.Next(300, 200);
  session.compositor.FinishFrames();
  session.Sync();
  session.Sync();
  session.recorder->told_maximized.clear();
  session.window->SetMaximized(true);
  session.Sync();
  session.Sync();
  CHECK(session.recorder->told_maximized == std::vector{false});
}

TEST_CASE("a window that opens maximized is told no only once it is on the screen") {
  using Told = std::vector<bool>;
  BarSession session;
  Recorder recorder(*session.platform);
  const auto window =
    session.platform->CreateWindow({.size = {50, 100}, .maximized = true}, &recorder);
  REQUIRE(window);
  session.Sync();
  CHECK(session.compositor.state().window_requests == std::vector<std::string>{"maximize"});
  SUBCASE("a compositor that does it") {
    session.compositor.Configure(800, 600, {kMaximized});
    session.Sync();
    CHECK(recorder.told_maximized == Told{true});
  }
  SUBCASE("a compositor that ignores it") {
    session.compositor.Configure(0, 0);
    session.Sync();
    session.Present((*window)->PrepareCommit(), window->get());
    session.Sync();
    CHECK(recorder.told_maximized.empty());
    session.compositor.FinishFrames();
    session.Sync();
    session.Sync();
    CHECK(recorder.told_maximized == Told{false});
  }
}

TEST_CASE("the window manager can do everything until it says what it can") {
  BarSession session({.wm_base_version = 5, .decoration = false});
  WindowFrameState frame = session.Next().frame;
  CHECK(frame.can_minimize);
  CHECK(frame.can_maximize);
  CHECK(frame.has_menu);

  session.compositor.Capabilities({XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE});
  frame = session.Next().frame;
  CHECK_FALSE(frame.can_minimize);
  CHECK(frame.can_maximize);
  CHECK_FALSE(frame.has_menu);
}

TEST_CASE("the requests of a title bar carry the latest button press") {
  InputSession session;
  using Requests = std::vector<std::string>;
  session.compositor.PointerEnter(1, 1);
  session.compositor.KeyboardEnter();
  session.Press(KEY_A);
  session.Frame();
  // A key is no press of a button.
  session.window->StartMove();
  session.window->StartResize(WindowEdge::kTopLeft);
  session.window->ShowMenu({1, 1});
  session.Sync();
  CHECK(session.compositor.state().window_requests.empty());

  const uint32_t serial = session.compositor.PointerButton(BTN_LEFT, true);
  session.Press(KEY_A);
  session.Frame();
  session.window->StartMove();
  session.window->StartResize(WindowEdge::kTopLeft);
  session.window->ShowMenu({2.6F, 3});
  session.window->Minimize();
  session.window->ToggleMaximized();
  session.Sync();
  const std::string sent = std::to_string(serial);
  CHECK(session.compositor.state().window_requests ==
        Requests{"move " + sent, "resize " + sent + " 5", "menu " + sent + " 3 3", "minimize",
                 "maximize"});

  session.compositor.Configure(800, 600, {XDG_TOPLEVEL_STATE_MAXIMIZED});
  session.Sync();
  session.window->ToggleMaximized();
  session.Sync();
  CHECK(session.compositor.state().window_requests.back() == "unmaximize");
}

TEST_CASE("a popup has no title bar and its requests do nothing") {
  PopupSession session({.decoration = false, .keymap = kKeymap});
  session.Click();
  const auto popup = session.Open();
  session.Shown();
  REQUIRE(popup.recorder->configures.size() == 1);
  CHECK(popup.recorder->configures[0].frame == WindowFrameState{});
  popup.window->StartMove();
  popup.window->StartResize(WindowEdge::kRight);
  popup.window->Minimize();
  popup.window->ToggleMaximized();
  popup.window->SetFullscreen(true);
  popup.window->SetMaximized(true);
  popup.window->ShowMenu({1, 1});
  session.Sync();
  CHECK(session.compositor.state().window_requests.empty());
}

TEST_CASE("each shape for resizing has its cursor") {
  InputSession session;
  const uint32_t serial = session.compositor.PointerEnter(1, 1);
  session.Frame();
  for (const CursorShape shape :
       {CursorShape::kResizeHorizontal, CursorShape::kResizeVertical,
        CursorShape::kResizeDiagonalDown, CursorShape::kResizeDiagonalUp}) {
    session.window->SetCursor(shape);
  }
  session.Sync();
  // 1 is the default arrow; 26 to 29 are ew, ns, nesw and nwse.
  CHECK(session.compositor.state().cursor_shapes ==
        std::vector<std::pair<uint32_t, uint32_t>>{
          {serial, 1}, {serial, 26}, {serial, 27}, {serial, 29}, {serial, 28}});
}

}  // namespace
}  // namespace mimikit
