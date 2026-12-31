// WatchSettings of the Wayland platform, against a private dbus-daemon and a fake portal.

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <systemd/sd-bus.h>
#include <wayland-client.h>

#include "fake_compositor.hpp"
#include "platform/platform.hpp"
#include "platform/wayland/wayland_platform.hpp"
#include "private_bus.hpp"
#include "run_platform.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;
using Clock = std::chrono::steady_clock;

constexpr const char* kPath = "/org/freedesktop/portal/desktop";
constexpr const char* kSettings = "org.freedesktop.portal.Settings";

struct PortalOptions {
  uint32_t scheme = 1;
  uint32_t reduced_motion = 0;
  bool read_one = true;  // False for a portal that only has Read.
  bool answers = true;
};

// The settings of a desktop portal, on the private bus and its own thread.
class FakePortal {
 public:
  explicit FakePortal(const PortalOptions& options) : options_(options) {}

  // Sends SettingChanged for a key of org.freedesktop.appearance.
  void Change(const char* key, uint32_t value) {
    const std::scoped_lock lock(mutex_);
    changes_.emplace_back(key, value);
  }

  int calls() const { return calls_; }  // About the color scheme.
  std::string app() {                   // Its bus name, once it has called.
    const std::scoped_lock lock(mutex_);
    return app_;
  }

 private:
  static int Handle(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    auto* portal = static_cast<FakePortal*>(data);
    const std::string_view member = sd_bus_message_get_member(call);
    const char* key = nullptr;
    if (sd_bus_message_read(call, "ss", nullptr, &key) <= 0) {
      return 0;
    }
    const bool scheme = std::string_view(key) == "color-scheme";
    const uint32_t value = scheme ? portal->options_.scheme : portal->options_.reduced_motion;
    portal->calls_ += scheme ? 1 : 0;
    {
      const std::scoped_lock lock(portal->mutex_);
      portal->app_ = sd_bus_message_get_sender(call);
    }
    if (!portal->options_.answers) {
      return 1;
    }
    if (member == "ReadOne" && portal->options_.read_one) {
      return sd_bus_reply_method_return(call, "v", "u", value);
    }
    if (member == "Read") {
      return sd_bus_reply_method_return(call, "v", "v", "u", value);
    }
    return sd_bus_reply_method_errorf(call, "org.freedesktop.DBus.Error.UnknownMethod", "no");
  }

  void SendChanges(sd_bus* bus) {
    const std::scoped_lock lock(mutex_);
    for (const auto& [key, value] : changes_) {
      sd_bus_emit_signal(bus, kPath, kSettings, "SettingChanged", "ssv",
                         "org.freedesktop.appearance", key.c_str(), "u", value);
    }
    changes_.clear();
  }

  const PortalOptions options_;
  std::atomic<int> calls_ = 0;
  std::mutex mutex_;
  std::vector<std::pair<std::string, uint32_t>> changes_;  // Guarded by `mutex_`.
  std::string app_;                                        // Guarded by `mutex_`.
  // Last, as it uses the others.
  PortalThread thread_{&Handle, this, [this](sd_bus* bus) { SendChanges(bus); }};
};

class Delegate final : public WindowDelegate {
 public:
  void OnConfigure(const WindowMetrics& metrics) override {
    configures.push_back(metrics);
    configured_at = Clock::now();
    told_before_configure = told->size();
  }
  void OnFrameDone() override {}
  void OnCloseRequested() override {}
  void OnFullscreen(bool /*fullscreen*/) override {}
  void OnMaximized(bool /*maximized*/) override {}
  void OnPointer(const PointerEvent& /*event*/) override {}
  void OnScroll(const ScrollEvent& /*event*/) override {}
  bool OnFilesOver(std::optional<Point> /*position*/) override { return false; }
  void OnFilesDropped(Point /*position*/, const std::vector<std::string>& /*paths*/) override {}
  void OnKey(const KeyEvent& /*event*/) override {}
  void OnFocusChange(bool /*focused*/) override {}
  void OnTextInput(const TextInputEdit& /*edit*/) override {}
  void OnTextInputLost() override {}
  void OnPaste(const std::string& /*text*/) override {}

  const std::vector<bool>* told = nullptr;
  std::vector<WindowMetrics> configures;
  Clock::time_point configured_at;
  size_t told_before_configure = 0;
};

// A platform on a fake compositor with one window, not yet configured.
struct App {
  App() {
    auto created = CreateWaylandPlatform();
    REQUIRE(created);
    platform = std::move(*created);
    delegate.told = &told;
    auto made = platform->CreateWindow({.size = {100, 50}}, &delegate);
    REQUIRE(made);
    window = std::move(*made);
    wl_display_flush(static_cast<wl_display*>(window->native_surface().display));
    REQUIRE(compositor.WaitFor([](const testing::FakeState& state) { return state.commits == 1; }));
  }

  void Watch() {
    watched_at = Clock::now();
    platform->WatchSettings([this](const SystemSettings& settings) {
      told.push_back(settings.dark);
      reduced_motion = settings.reduced_motion;
    });
    CHECK(told.empty());
  }

  void RunFor(milliseconds time) const { mimikit::RunFor(*platform, time); }
  void RunUntil(const std::function<bool()>& done) const { mimikit::RunUntil(*platform, done); }

  // Configures the window and returns how long after `Watch` its delegate heard of it.
  milliseconds Configure() {
    compositor.Configure(0, 0);
    RunUntil([this] { return !delegate.configures.empty(); });
    return std::chrono::duration_cast<milliseconds>(delegate.configured_at - watched_at);
  }

  testing::FakeCompositor compositor;
  std::unique_ptr<Platform> platform;
  Delegate delegate;
  std::vector<bool> told;
  bool reduced_motion = false;
  Clock::time_point watched_at;
  std::unique_ptr<PlatformWindow> window;
};

milliseconds ThreadCpuTime() {
  timespec time{};
  REQUIRE(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0);
  return std::chrono::duration_cast<milliseconds>(std::chrono::seconds(time.tv_sec) +
                                                  std::chrono::nanoseconds(time.tv_nsec));
}

TEST_CASE("the color scheme of the portal is told before the first configure") {
  const PrivateBus bus;
  bool dark = false;
  SUBCASE("dark") { dark = true; }
  SUBCASE("light") {}
  const FakePortal portal({.scheme = dark ? 1U : 2U});
  App app;
  app.Watch();
  CHECK(app.Configure() < milliseconds(90));
  CHECK(app.told == std::vector{dark});
  CHECK(app.delegate.told_before_configure == 1);
}

TEST_CASE("a portal with only Read is understood") {
  const PrivateBus bus;
  const FakePortal portal({.read_one = false});
  App app;
  app.Watch();
  app.RunUntil([&] { return !app.told.empty(); });
  CHECK(app.told == std::vector{true});
  CHECK(portal.calls() == 2);
}

TEST_CASE("an app that takes long to start still waits for the portal") {
  const PrivateBus bus;
  const FakePortal portal({});
  App app;
  app.Watch();
  std::this_thread::sleep_for(milliseconds(150));
  app.RunFor(milliseconds(300));
  CHECK(app.told == std::vector{true});
}

TEST_CASE("changes of the color scheme are told, and of nothing else") {
  const PrivateBus bus;
  FakePortal portal({.scheme = 0});
  App app;
  app.Watch();
  app.RunUntil([&] { return !app.told.empty(); });
  CHECK(app.told == std::vector{false});

  portal.Change("color-scheme", 1);
  app.RunUntil([&] { return app.told.size() == 2; });
  CHECK(app.told == std::vector{false, true});

  portal.Change("contrast", 0);
  portal.Change("color-scheme", 1);  // No change.
  app.RunFor(milliseconds(100));
  CHECK(app.told == std::vector{false, true});

  portal.Change("color-scheme", 2);
  app.RunUntil([&] { return app.told.size() == 3; });
  CHECK(app.told == std::vector{false, true, false});
}

TEST_CASE("another process cannot change the color scheme") {
  const PrivateBus bus;
  const Intruder intruder(bus.address());
  FakePortal portal({.scheme = 2});
  App app;
  app.Watch();
  app.RunUntil([&] { return !app.told.empty() && !portal.app().empty(); });
  intruder.Send(portal.app(), kPath, kSettings, "SettingChanged", "ssv",
                "org.freedesktop.appearance", "color-scheme", "u", 1U);
  app.RunFor(milliseconds(50));
  CHECK(app.told == std::vector{false});
  portal.Change("color-scheme", 1);
  app.RunUntil([&] { return app.told.size() == 2; });
  CHECK(app.told == std::vector{false, true});
}

TEST_CASE("the choice for less motion is told, and its changes") {
  const PrivateBus bus;
  FakePortal portal({.reduced_motion = 1});
  App app;
  app.Watch();
  app.RunUntil([&] { return app.reduced_motion; });
  portal.Change("reduced-motion", 0);
  app.RunUntil([&] { return !app.reduced_motion; });
  CHECK(app.told.back());
}

TEST_CASE("a portal that never answers holds the first configure for 100 ms only") {
  const PrivateBus bus;
  FakePortal portal({.answers = false});
  App app;
  app.Watch();
  // Tasks are not held up.
  app.compositor.Configure(0, 0);
  app.RunFor(milliseconds(20));
  CHECK(app.delegate.configures.empty());
  app.compositor.Configure(300, 150);
  app.RunUntil([&] { return !app.delegate.configures.empty(); });
  const auto waited = app.delegate.configured_at - app.watched_at;
  CHECK(waited >= milliseconds(100));
  CHECK(waited < milliseconds(500));
  // Once, with the newest size.
  REQUIRE(app.delegate.configures.size() == 1);
  CHECK(app.delegate.configures[0].size == Size{300, 150});
  CHECK(app.told == std::vector{false});

  // A later answer still counts.
  portal.Change("color-scheme", 1);
  app.RunUntil([&] { return app.told.size() == 2; });
  CHECK(app.told == std::vector{false, true});
}

TEST_CASE("a window destroyed while its configure is held is forgotten") {
  const PrivateBus bus;
  const FakePortal portal({.answers = false});
  App app;
  app.Watch();
  app.compositor.Configure(0, 0);
  app.RunFor(milliseconds(20));
  app.window.reset();
  app.RunUntil([&] { return !app.told.empty(); });
  CHECK(app.delegate.configures.empty());
}

TEST_CASE("without a portal or a bus the answer is light, at once") {
  std::optional<PrivateBus> bus;
  SUBCASE("a bus without a portal") { bus.emplace(); }
  SUBCASE("no bus") {}
  App app;
  app.Watch();
  CHECK(app.Configure() < milliseconds(90));
  app.RunUntil([&] { return !app.told.empty(); });
  CHECK(app.told == std::vector{false});
}

TEST_CASE("a portal that starts late or again is asked anew") {
  const PrivateBus bus;
  std::optional<FakePortal> portal;
  App app;
  app.Watch();
  app.RunUntil([&] { return !app.told.empty(); });
  CHECK(app.told == std::vector{false});

  portal.emplace(PortalOptions{.scheme = 1});
  app.RunUntil([&] { return app.told.size() == 2; });
  CHECK(app.told == std::vector{false, true});
  portal->Change("color-scheme", 2);
  app.RunUntil([&] { return app.told.size() == 3; });

  // One with only Read, which is found out anew.
  portal.reset();
  app.RunFor(milliseconds(20));
  CHECK(app.told.size() == 3);
  portal.emplace(PortalOptions{.scheme = 1, .read_one = false});
  app.RunUntil([&] { return app.told.size() == 4; });
  CHECK(app.told == std::vector{false, true, false, true});
}

// Not a test: the portal that the daemon of the next test starts. It exits at the first call.
TEST_CASE("crashing portal" * doctest::skip()) {
  sd_bus* bus = nullptr;
  // The bus that started it, which the daemon names. The tests overwrite $DBUS_SESSION_BUS_ADDRESS.
  const char* address = std::getenv("DBUS_STARTER_ADDRESS");
  REQUIRE(address != nullptr);
  REQUIRE(sd_bus_new(&bus) >= 0);
  REQUIRE(sd_bus_set_address(bus, address) >= 0);
  REQUIRE(sd_bus_set_bus_client(bus, 1) >= 0);
  REQUIRE(sd_bus_start(bus) >= 0);
  const auto exit = [](sd_bus_message* /*call*/, void* /*data*/, sd_bus_error* /*error*/) -> int {
    // For PrivateBus::crashes. The file is closed by the semicolon.
    std::ofstream(std::getenv("MIMIKIT_CRASHES"), std::ios::app) << "crash\n";
    _exit(1);
  };
  REQUIRE(sd_bus_add_object(bus, nullptr, kPath, exit, nullptr) >= 0);
  REQUIRE(sd_bus_request_name(bus, "org.freedesktop.portal.Desktop", 0) >= 0);
  // Ends with the bus, should nobody call.
  for (int processed = 0; processed >= 0; processed = sd_bus_process(bus, nullptr)) {
    if (processed == 0) {
      sd_bus_wait(bus, UINT64_MAX);
    }
  }
}

TEST_CASE("a portal that crashes when asked is not started again") {
  const PrivateBus bus("org.freedesktop.portal.Desktop", "'--test-case=crashing portal' --no-skip");
  App app;
  app.Watch();
  app.RunUntil([&] { return bus.crashes() > 0 && !app.told.empty(); });
  app.RunFor(milliseconds(300));
  CHECK(bus.crashes() == 1);
  CHECK(app.told == std::vector{false});
}

TEST_CASE("without WatchSettings no configure is held") {
  const PrivateBus bus;
  const FakePortal portal({.answers = false});
  App app;
  app.watched_at = Clock::now();
  CHECK(app.Configure() < milliseconds(90));
  CHECK(portal.calls() == 0);
}

TEST_CASE("a lost bus keeps the last color scheme and costs nothing") {
  PrivateBus bus;
  const FakePortal portal({});
  App app;
  app.Watch();
  app.RunUntil([&] { return !app.told.empty(); });

  bus.Kill();
  app.RunFor(milliseconds(50));
  const auto before = ThreadCpuTime();
  app.RunFor(milliseconds(300));
  CHECK(ThreadCpuTime() - before < milliseconds(100));
  CHECK(app.told == std::vector{true});
}

}  // namespace
}  // namespace mimikit
