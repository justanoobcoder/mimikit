// WatchColorScheme of the Wayland platform, against a private dbus-daemon and a fake portal.

#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <systemd/sd-bus.h>
#include <wayland-client.h>

#include "fake_compositor.hpp"
#include "platform/platform.hpp"
#include "platform/wayland/wayland_platform.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;
using Clock = std::chrono::steady_clock;

// A dbus-daemon of its own in a temporary directory, which $DBUS_SESSION_BUS_ADDRESS names. The
// kernel kills it if the test dies.
class PrivateBus {
 public:
  PrivateBus() {
    std::string pattern = (std::filesystem::temp_directory_path() / "mimikit-bus-XXXXXX").string();
    REQUIRE(mkdtemp(pattern.data()) != nullptr);
    directory_ = pattern;
    const std::string address = "unix:path=" + (directory_ / "bus").string();
    const std::string config = "--config-file=" + (directory_ / "bus.conf").string();
    std::ofstream(directory_ / "bus.conf")
      << "<busconfig><type>session</type><listen>" << address << "</listen>"
      << R"(<auth>EXTERNAL</auth><policy context="default"><allow send_destination="*"/>)"
      << R"(<allow eavesdrop="true"/><allow own="*"/></policy></busconfig>)";

    std::array<int, 2> ready{};
    REQUIRE(pipe(ready.data()) == 0);
    pid_ = fork();
    REQUIRE(pid_ >= 0);
    if (pid_ == 0) {
      prctl(PR_SET_PDEATHSIG, SIGKILL);
      dup2(ready[1], STDOUT_FILENO);
      close(ready[0]);
      close(ready[1]);
      execlp("dbus-daemon", "dbus-daemon", config.c_str(), "--nofork", "--print-address", nullptr);
      _exit(127);
    }
    close(ready[1]);
    // It prints the address once it listens.
    char first = 0;
    const bool listens = read(ready[0], &first, 1) == 1;
    close(ready[0]);
    REQUIRE(listens);
    REQUIRE(setenv("DBUS_SESSION_BUS_ADDRESS", address.c_str(), 1) == 0);
  }

  PrivateBus(const PrivateBus&) = delete;
  PrivateBus& operator=(const PrivateBus&) = delete;

  ~PrivateBus() {
    Kill();
    std::error_code ignored;
    std::filesystem::remove_all(directory_, ignored);
    setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/bus", 1);
  }

  void Kill() {
    if (pid_ > 0) {
      kill(pid_, SIGKILL);
      waitpid(pid_, nullptr, 0);
      pid_ = -1;
    }
  }

 private:
  std::filesystem::path directory_;
  pid_t pid_ = -1;
};

constexpr const char* kPath = "/org/freedesktop/portal/desktop";
constexpr const char* kSettings = "org.freedesktop.portal.Settings";

struct PortalOptions {
  uint32_t scheme = 1;
  bool read_one = true;  // False for a portal that only has Read.
  bool answers = true;
};

// The settings of a desktop portal, on the private bus and its own thread.
class FakePortal {
 public:
  explicit FakePortal(const PortalOptions& options) : options_(options) {
    REQUIRE(sd_bus_open_user(&bus_) >= 0);
    REQUIRE(sd_bus_add_object(bus_, nullptr, kPath, &Handle, this) >= 0);
    REQUIRE(sd_bus_request_name(bus_, "org.freedesktop.portal.Desktop", 0) >= 0);
    thread_ = std::jthread([this](const std::stop_token& stop) { Serve(stop); });
  }

  FakePortal(const FakePortal&) = delete;
  FakePortal& operator=(const FakePortal&) = delete;

  ~FakePortal() {
    thread_.request_stop();
    thread_.join();
    sd_bus_close_unref(bus_);
  }

  // Sends SettingChanged for a key of org.freedesktop.appearance.
  void Change(const char* key, uint32_t value) {
    const std::scoped_lock lock(mutex_);
    changes_.emplace_back(key, value);
  }

  int calls() const { return calls_; }

 private:
  static int Handle(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    auto* portal = static_cast<FakePortal*>(data);
    const std::string_view member = sd_bus_message_get_member(call);
    ++portal->calls_;
    if (!portal->options_.answers) {
      return 1;
    }
    if (member == "ReadOne" && portal->options_.read_one) {
      return sd_bus_reply_method_return(call, "v", "u", portal->options_.scheme);
    }
    if (member == "Read") {
      return sd_bus_reply_method_return(call, "v", "v", "u", portal->options_.scheme);
    }
    return sd_bus_reply_method_errorf(call, "org.freedesktop.DBus.Error.UnknownMethod", "no");
  }

  void Serve(const std::stop_token& stop) {
    while (!stop.stop_requested()) {
      {
        const std::scoped_lock lock(mutex_);
        for (const auto& [key, value] : changes_) {
          sd_bus_emit_signal(bus_, kPath, kSettings, "SettingChanged", "ssv",
                             "org.freedesktop.appearance", key.c_str(), "u", value);
        }
        changes_.clear();
      }
      // Fails once the daemon is gone.
      const int processed = sd_bus_process(bus_, nullptr);
      if (processed < 0) {
        return;
      }
      if (processed == 0) {
        sd_bus_wait(bus_, 5000);
      }
    }
  }

  const PortalOptions options_;
  sd_bus* bus_ = nullptr;
  std::atomic<int> calls_ = 0;
  std::mutex mutex_;
  std::vector<std::pair<std::string, uint32_t>> changes_;  // Guarded by `mutex_`.
  std::jthread thread_;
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
  void OnPointer(const PointerEvent& /*event*/) override {}
  void OnScroll(const ScrollEvent& /*event*/) override {}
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
    platform->WatchColorScheme([this](bool dark) { told.push_back(dark); });
    CHECK(told.empty());
  }

  // Runs the event loop for `time`.
  void RunFor(milliseconds time) {
    const std::jthread timer([this, time] {
      std::this_thread::sleep_for(time);
      platform->Post([this] { platform->Quit(); });
    });
    REQUIRE(platform->Run());
  }

  // Runs the event loop until `done`, or fails the test after a few seconds.
  void RunUntil(const std::function<bool()>& done) {
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (!done()) {
      REQUIRE(Clock::now() < deadline);
      RunFor(milliseconds(5));
    }
  }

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

TEST_CASE("without WatchColorScheme no configure is held") {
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
