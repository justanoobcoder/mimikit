#include "app/window.hpp"

#include <deque>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "app/render_thread.hpp"

namespace mimikit {
namespace {

constexpr WindowMetrics kSmall = {
  .size = {.width = 100, .height = 80}, .pixel_size = {.width = 125, .height = 100}, .scale = 1.25};
constexpr WindowMetrics kLarge = {
  .size = {.width = 200, .height = 80}, .pixel_size = {.width = 250, .height = 100}, .scale = 1.25};

class FakePlatformWindow final : public PlatformWindow {
 public:
  explicit FakePlatformWindow(int* commits) : commits_(commits) {}

  NativeSurface native_surface() const override { return {}; }
  std::move_only_function<void()> PrepareCommit() override {
    return [commits = commits_] { ++*commits; };
  }

 private:
  int* commits_;
};

// A window system driven by the test, which calls the delegate itself.
class FakePlatform final : public Platform {
 public:
  std::expected<std::unique_ptr<PlatformWindow>, Error> CreateWindow(
    const WindowOptions& /*options*/, WindowDelegate* delegate) override {
    delegate_ = delegate;
    return std::make_unique<FakePlatformWindow>(&commits_);
  }
  std::expected<void, Error> Run() override {
    std::deque<std::move_only_function<void()>> tasks;
    {
      const std::scoped_lock lock(mutex_);
      tasks.swap(tasks_);
    }
    for (auto& task : tasks) {
      task();
    }
    return {};
  }
  void Quit() override {}
  void Post(std::move_only_function<void()> task) override {
    const std::scoped_lock lock(mutex_);
    tasks_.push_back(std::move(task));
  }

  WindowDelegate& delegate() { return *delegate_; }
  int commits() const { return commits_; }  // Read after `Fixture::Finish`.

 private:
  WindowDelegate* delegate_ = nullptr;
  int commits_ = 0;
  std::mutex mutex_;
  std::deque<std::move_only_function<void()>> tasks_;
};

// Written by the render thread, read by the test after `Fixture::Finish`.
struct DrawLog {
  std::vector<PixelSize> sizes;
  std::vector<std::thread::id> threads;
  bool fail = false;
  int live_targets = 0;
};

class FakeTarget final : public RenderTarget {
 public:
  explicit FakeTarget(DrawLog* log) : log_(log) { ++log_->live_targets; }
  FakeTarget(const FakeTarget&) = delete;
  FakeTarget& operator=(const FakeTarget&) = delete;
  ~FakeTarget() override { --log_->live_targets; }

  std::expected<void, Error> Draw(const Frame& frame,
                                  std::move_only_function<void()> before_present) override {
    log_->threads.push_back(std::this_thread::get_id());
    if (log_->fail) {
      return std::unexpected(Error{"draw failed"});
    }
    log_->sizes.push_back(frame.pixel_size);
    before_present();
    return {};
  }

 private:
  DrawLog* log_;
};

class FakeRenderer final : public Renderer {
 public:
  explicit FakeRenderer(DrawLog* log) : log_(log) {}

  std::expected<std::unique_ptr<RenderTarget>, Error> CreateTarget(
    const NativeSurface& /*surface*/) override {
    return std::make_unique<FakeTarget>(log_);
  }
  std::expected<Image, Error> DrawToImage(const Frame& /*frame*/) override { return Image{}; }

 private:
  DrawLog* log_;
};

struct Fixture {
  explicit Fixture(bool renderer_works = true)
      : render_thread([this, renderer_works]() -> std::expected<std::unique_ptr<Renderer>, Error> {
          if (!renderer_works) {
            return std::unexpected(Error{"no GPU"});
          }
          return std::make_unique<FakeRenderer>(&log);
        }) {
    auto created = Window::Create(platform, render_thread, {},
                                  {.paint = [this](Size, Frame&) { ++paints; },
                                   .on_close_requested = [this] { ++closes; },
                                   .on_error = [this](const Error& e) { error = e.message; }});
    REQUIRE(created.has_value());
    window = std::move(*created);
  }

  // Waits for the render thread to run everything submitted so far.
  void Finish() {
    render_thread.RemoveTarget(render_thread.AddTarget({}, [](const Error&) {}));
  }

  FakePlatform platform;
  DrawLog log;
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
  Fixture f(false);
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

TEST_CASE("destroying a window destroys its target first") {
  Fixture f;
  f.Finish();
  CHECK(f.log.live_targets == 1);
  f.window.reset();
  CHECK(f.log.live_targets == 0);
}

}  // namespace
}  // namespace mimikit
