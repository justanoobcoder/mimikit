#include "platform/wayland/wayland_platform.hpp"

#include <linux/input-event-codes.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <wayland-client.h>

#include "fake_compositor.hpp"
#include "platform/platform.hpp"

namespace mimikit {
namespace {

using testing::FakeCompositor;
using testing::FakeState;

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
    platform_.Quit();
  }
  void OnPointer(const PointerEvent& event) override {
    pointer_events.push_back(event);
    platform_.Quit();
  }
  void OnScroll(const ScrollEvent& event) override {
    scroll_events.push_back(event);
    platform_.Quit();
  }
  void OnKey(const KeyEvent& event) override {
    key_events.push_back(event);
    platform_.Quit();
  }
  void OnFocusChange(bool focused) override {
    focus_changes.push_back(focused);
    platform_.Quit();
  }

  std::vector<WindowMetrics> configures;
  int frames_done = 0;
  int close_requests = 0;
  std::vector<PointerEvent> pointer_events;
  std::vector<ScrollEvent> scroll_events;
  std::vector<KeyEvent> key_events;
  std::vector<bool> focus_changes;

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

// A compositor, a platform connected to it and one window the compositor has seen.
struct Session {
  explicit Session(const testing::FakeOptions& options = {}) : compositor(options) {
    auto created = CreateWaylandPlatform();
    REQUIRE(created);
    platform = std::move(*created);
    recorder = std::make_unique<Recorder>(*platform);
    auto made = platform->CreateWindow(
      {.app_id = "dev.example.test", .title = "Tiếng Việt", .size = {101, 51}}, recorder.get());
    REQUIRE(made);
    window = std::move(*made);
    Flush();
    REQUIRE(compositor.WaitFor([](const FakeState& state) { return state.commits == 1; }));
  }

  void Flush() const {
    wl_display_flush(static_cast<wl_display*>(window->native_surface().display));
  }

  // Does what the render thread does with a frame: the closure, then the commit of the present.
  void Present(std::move_only_function<void()> before_present) const {
    const NativeSurface native = window->native_surface();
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
  CHECK(state.title == "Tiếng Việt");
  CHECK(state.decoration_mode == 2);  // Server side.
  CHECK(state.acked_serials.empty());
  CHECK(session.recorder->configures.empty());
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
  CHECK(session.recorder->configures[0] ==
        WindowMetrics{.size = {200, 100}, .pixel_size = {200, 100}, .scale = 1});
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
    const FakeCompositor compositor({.wm_base = false});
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

// A session whose window may get input, with the pointer already made.
struct InputSession : Session {
  explicit InputSession(const testing::FakeOptions& options = {})
      : Session(options) {
    Configure(0, 0);
    Sync();
  }

  // Sends one pointer frame's events, then handles them.
  void Frame() {
    compositor.PointerFrame();
    Sync();
  }

  const std::vector<PointerEvent>& pointer() const { return recorder->pointer_events; }
  const std::vector<ScrollEvent>& scrolls() const { return recorder->scroll_events; }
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
  InputSession session({.seat_version = 4});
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
  }
  SUBCASE("in whole steps, before version 8") {
    InputSession session({.seat_version = 5});
    session.compositor.PointerEnter(3, 4);
    session.compositor.PointerAxisDiscrete(WL_POINTER_AXIS_VERTICAL_SCROLL, -2);
    session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, -30);
    session.Frame();
    REQUIRE(session.scrolls().size() == 1);
    CHECK(session.scrolls()[0].delta == Point{0, -96});
  }
}

TEST_CASE("continuous scrolling takes the axis values, both in one event") {
  InputSession session;
  session.compositor.PointerEnter(3, 4);
  session.compositor.PointerAxis(WL_POINTER_AXIS_VERTICAL_SCROLL, 2.5);
  session.compositor.PointerAxis(WL_POINTER_AXIS_HORIZONTAL_SCROLL, -1.25);
  session.Frame();
  REQUIRE(session.scrolls().size() == 1);
  CHECK(session.scrolls()[0].delta == Point{-1.25F, 2.5F});

  // Nothing of a frame carries over to the next.
  session.compositor.PointerAxis(WL_POINTER_AXIS_HORIZONTAL_SCROLL, 4);
  session.Frame();
  session.Frame();
  REQUIRE(session.scrolls().size() == 2);
  CHECK(session.scrolls()[1].delta == Point{4, 0});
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

TEST_CASE("without cursor-shape the pointer works and no cursor is set") {
  InputSession session({.cursor_shape = false});
  session.compositor.PointerEnter(1, 1);
  session.Frame();
  CHECK(session.pointer().size() == 1);
  CHECK(session.compositor.state().cursor_shapes.empty());
}

TEST_CASE("a compositor without a seat still shows windows") {
  InputSession session({.seat_version = 0});
  CHECK(session.recorder->configures.size() == 1);
  CHECK(session.compositor.state().pointers == 0);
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

}  // namespace
}  // namespace mimikit
