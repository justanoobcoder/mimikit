#include "app/window.hpp"

#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <doctest/doctest.h>

#include "app/render_thread.hpp"
#include "fakes.hpp"

namespace mimikit {
namespace {

constexpr WindowMetrics kSmall = {
  .size = {.width = 100, .height = 80}, .pixel_size = {.width = 125, .height = 100}, .scale = 1.25};
constexpr WindowMetrics kLarge = {
  .size = {.width = 200, .height = 80}, .pixel_size = {.width = 250, .height = 100}, .scale = 1.25};

enum class Failure : std::uint8_t { kNone, kRenderer, kTarget };

struct Fixture {
  explicit Fixture(Failure failure = Failure::kNone,
                   std::chrono::milliseconds idle = RenderThread::kIdleBeforeRelease)
      : render_thread(
          [this, failure](std::vector<Error>&) -> std::expected<std::unique_ptr<Renderer>, Error> {
            if (failure == Failure::kRenderer) {
              return std::unexpected(Error{"no GPU"});
            }
            return std::make_unique<FakeRenderer>(&log, failure != Failure::kTarget);
          },
          idle) {
    auto created = Window::Create(platform, render_thread, {},
                                  {.paint =
                                     [this](const WindowMetrics&, Frame&) {
                                       ++paints;
                                       if (animate) {
                                         window->Invalidate();
                                       }
                                     },
                                   .on_close_requested = [this] { ++closes; },
                                   .on_error = [this](const Error& e) { error = e.message; }});
    REQUIRE(created.has_value());
    window = std::move(*created);
  }

  void Finish() { mimikit::Finish(render_thread); }

  DrawLog log;
  FakePlatform platform{&log.events};
  bool animate = false;
  int paints = 0;
  int closes = 0;
  std::string error;
  RenderThread render_thread;
  std::unique_ptr<Window> window;
};

TEST_CASE("a window draws nothing before it is configured") {
  Fixture f;
  f.window->Invalidate();
  CHECK(f.paints == 0);
}

TEST_CASE("a frame is drawn on the render thread and committed") {
  Fixture f;
  f.platform.delegate().OnConfigure(kSmall);
  f.Finish();
  CHECK(f.log.sizes == std::vector{kSmall.pixel_size});
  CHECK(f.log.threads.front() != std::this_thread::get_id());
  CHECK(f.platform.commits() == 1);
}

TEST_CASE("changes while a frame is in flight become one frame") {
  Fixture f;
  f.platform.delegate().OnConfigure(kSmall);
  f.window->Invalidate();
  f.platform.delegate().OnConfigure(kLarge);
  CHECK(f.paints == 1);

  f.platform.delegate().OnFrameDone();
  CHECK(f.paints == 2);
  f.Finish();
  CHECK(f.log.sizes == std::vector{kSmall.pixel_size, kLarge.pixel_size});
}

TEST_CASE("an unchanged window stops drawing") {
  Fixture f;
  f.platform.delegate().OnConfigure(kSmall);
  f.platform.delegate().OnFrameDone();
  f.platform.delegate().OnFrameDone();
  CHECK(f.paints == 1);
}

TEST_CASE("a configure with the same metrics still draws, because the platform waits for it") {
  Fixture f;
  f.platform.delegate().OnConfigure(kSmall);
  f.platform.delegate().OnFrameDone();
  f.platform.delegate().OnConfigure(kSmall);
  CHECK(f.paints == 2);
}

TEST_CASE("a close request reaches the owner") {
  Fixture f;
  f.platform.delegate().OnCloseRequested();
  CHECK(f.closes == 1);
}

TEST_CASE("a drawing error reaches the owner on the UI thread") {
  Fixture f;
  f.log.fail = true;
  f.platform.delegate().OnConfigure(kSmall);
  f.Finish();
  CHECK(f.error.empty());
  REQUIRE(f.platform.Run().has_value());
  CHECK(f.error == "draw failed");
}

TEST_CASE("a renderer that cannot start is reported by the window") {
  Fixture f(Failure::kRenderer);
  f.platform.delegate().OnConfigure(kSmall);
  f.Finish();
  REQUIRE(f.platform.Run().has_value());
  CHECK(f.error == "no GPU");
}

TEST_CASE("an error that arrives after the window is gone is dropped") {
  Fixture f;
  f.log.fail = true;
  f.platform.delegate().OnConfigure(kSmall);
  f.Finish();
  f.window.reset();
  REQUIRE(f.platform.Run().has_value());
  CHECK(f.error.empty());
}

TEST_CASE("a target that cannot be created is reported by the window") {
  Fixture f(Failure::kTarget);
  f.Finish();
  REQUIRE(f.platform.Run().has_value());
  CHECK(f.error == "no surface");
}

TEST_CASE("a change made while painting draws another frame") {
  Fixture f;
  f.animate = true;
  f.platform.delegate().OnConfigure(kSmall);
  CHECK(f.paints == 1);
  f.platform.delegate().OnFrameDone();
  CHECK(f.paints == 2);
}

TEST_CASE("closing a window detaches the delegate, then destroys the target, then the window") {
  Fixture f;
  f.Finish();
  f.log.events.Take();
  f.window.reset();
  f.Finish();
  // The second target is the one `Finish` makes.
  CHECK(f.log.events.Take() == std::vector<std::string>{"delegate", "target", "target"});
  // The platform's window belongs to the UI thread.
  REQUIRE(f.platform.Run().has_value());
  CHECK(f.log.events.Take() == std::vector<std::string>{"window"});
}

TEST_CASE("an idle render thread has the renderer release what it does not need, once") {
  Fixture f(Failure::kNone, std::chrono::milliseconds(1));
  // The last job there is: only a release after it counts, and none can come after that one.
  f.render_thread.RemoveTarget(f.render_thread.AddTarget({}, [](const Error&) {}),
                               [&f] { f.log.widgets_gone = true; });
  for (int i = 0; i < 3000 && !f.log.released_after_widgets; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  REQUIRE(f.log.released_after_widgets);
  const int releases = f.log.releases;
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK(f.log.releases == releases);
}

// As between the frames of an animation. A time that never passes stands for one that has not yet,
// and ending the thread must not wait for it.
TEST_CASE("the renderer is not asked to release as soon as the render thread runs out of work") {
  Fixture f(Failure::kNone, std::chrono::hours(1));
  f.platform.delegate().OnConfigure(kSmall);
  f.Finish();
  f.Finish();
  CHECK(f.log.releases == 0);
}

TEST_CASE("closing a window does not wait for the render thread") {
  Fixture f;
  std::mutex busy;
  std::unique_lock lock(busy);
  // Occupies the render thread until the window is gone; a wait would never end.
  f.render_thread.RemoveTarget(f.render_thread.AddTarget({}, [](const Error&) {}),
                               [&busy] { const std::scoped_lock wait(busy); });
  f.platform.delegate().OnConfigure(kSmall);
  f.window.reset();
  lock.unlock();
  f.Finish();
  // The frame still in the queue is not drawn, or the closed window would flash up.
  CHECK(f.paints == 1);
  CHECK(f.log.sizes.empty());
}

}  // namespace
}  // namespace mimikit
