// ShowFileDialog of the Wayland platform, against a private dbus-daemon and a fake portal.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <systemd/sd-bus.h>
#include <wayland-client.h>

#include "fake_compositor.hpp"
#include "platform/linux/portal_file_chooser.hpp"
#include "platform/platform.hpp"
#include "platform/wayland/wayland_platform.hpp"
#include "private_bus.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;
using Clock = std::chrono::steady_clock;

struct Answer {
  uint32_t response = 0;
  std::string uri{};  // Left out if empty.
};

// The file chooser of a desktop portal, on the private bus and its own thread.
class FakePortal {
 public:
  // Answers each call with `answer`, if there is one, or refuses it.
  explicit FakePortal(std::optional<Answer> answer, bool refuses = false)
      : answer_(std::move(answer)), refuses_(refuses) {
    REQUIRE(sd_bus_open_user(&bus_) >= 0);
    REQUIRE(sd_bus_add_object(bus_, nullptr, "/org/freedesktop/portal/desktop", &Handle, this) >=
            0);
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

  // Each as "method parent title name".
  std::vector<std::string> calls() {
    const std::scoped_lock lock(mutex_);
    return calls_;
  }

 private:
  static int Handle(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    static constexpr const char* kRequest = "/org/freedesktop/portal/desktop/request/1/a";
    auto* portal = static_cast<FakePortal*>(data);
    const char* parent = nullptr;
    const char* title = nullptr;
    const char* key = nullptr;
    const char* name = "";
    REQUIRE(sd_bus_message_read(call, "ss", &parent, &title) > 0);
    REQUIRE(sd_bus_message_enter_container(call, SD_BUS_TYPE_ARRAY, "{sv}") >= 0);
    if (sd_bus_message_at_end(call, 0) == 0) {
      REQUIRE(sd_bus_message_read(call, "{sv}", &key, "s", &name) > 0);
      CHECK(std::string_view(key) == "current_name");
    }
    {
      const std::scoped_lock lock(portal->mutex_);
      portal->calls_.push_back(std::string(sd_bus_message_get_member(call)) + " " + parent + " " +
                               title + " " + name);
    }
    if (portal->refuses_) {
      return sd_bus_reply_method_errorf(call, "org.freedesktop.DBus.Error.UnknownMethod", "no");
    }
    sd_bus_reply_method_return(call, "o", kRequest);
    if (!portal->answer_) {
      return 1;
    }
    sd_bus_message* signal = nullptr;
    REQUIRE(sd_bus_message_new_signal(portal->bus_, &signal, kRequest,
                                      "org.freedesktop.portal.Request", "Response") >= 0);
    sd_bus_message_set_destination(signal, sd_bus_message_get_sender(call));
    const Answer& answer = *portal->answer_;
    if (answer.uri.empty()) {
      sd_bus_message_append(signal, "ua{sv}", answer.response, 0);
    } else {
      sd_bus_message_append(signal, "ua{sv}", answer.response, 2, "writable", "b", 1, "uris", "as",
                            1, answer.uri.c_str());
    }
    sd_bus_send(portal->bus_, signal, nullptr);
    sd_bus_message_unref(signal);
    return 1;
  }

  void Serve(const std::stop_token& stop) {
    while (!stop.stop_requested()) {
      const int processed = sd_bus_process(bus_, nullptr);
      if (processed < 0) {
        return;
      }
      if (processed == 0) {
        sd_bus_wait(bus_, 5000);
      }
    }
  }

  const std::optional<Answer> answer_;
  const bool refuses_;
  sd_bus* bus_ = nullptr;
  std::mutex mutex_;
  std::vector<std::string> calls_;  // Guarded by `mutex_`.
  std::jthread thread_;
};

class Delegate final : public WindowDelegate {
 public:
  void OnConfigure(const WindowMetrics& /*metrics*/) override {}
  void OnFrameDone() override {}
  void OnCloseRequested() override {}
  void OnPointer(const PointerEvent& /*event*/) override {}
  void OnScroll(const ScrollEvent& /*event*/) override {}
  void OnKey(const KeyEvent& /*event*/) override {}
  void OnFocusChange(bool /*focused*/) override {}
  void OnTextInput(const TextInputEdit& /*edit*/) override {}
  void OnTextInputLost() override {}
  void OnPaste(const std::string& /*text*/) override {}
};

// A platform on a fake compositor with one window.
struct App {
  explicit App(const testing::FakeOptions& options = {}) : compositor(options) {
    auto created = CreateWaylandPlatform();
    REQUIRE(created);
    platform = std::move(*created);
    auto made = platform->CreateWindow({.size = {100, 50}}, &delegate);
    REQUIRE(made);
    window = std::move(*made);
  }

  void Show(PlatformWindow* parent, const FileDialogOptions& options = {.title = "Open"}) {
    platform->ShowFileDialog(parent, options,
                             [this](FileResult result) { results.push_back(std::move(result)); });
    CHECK(results.empty());
  }

  // Runs the event loop for `time`.
  void RunFor(milliseconds time) const {
    platform->PostAt(Clock::now() + time, [this] { platform->Quit(); });
    REQUIRE(platform->Run());
  }

  // Runs the event loop until `done`, or fails the test after a few seconds.
  void RunUntil(const std::function<bool()>& done) const {
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (!done()) {
      REQUIRE(Clock::now() < deadline);
      RunFor(milliseconds(5));
    }
  }

  FileResult Result() {
    RunUntil([this] { return !results.empty(); });
    RunFor(milliseconds(20));
    REQUIRE(results.size() == 1);
    return results.front();
  }

  testing::FakeCompositor compositor;
  std::unique_ptr<Platform> platform;
  Delegate delegate;
  std::vector<FileResult> results;
  std::unique_ptr<PlatformWindow> window;
};

TEST_CASE("the path of a file URI") {
  CHECK(PathOfUri("file:///home/a/b.txt") == "/home/a/b.txt");
  CHECK(PathOfUri("file://host/a%20b/%C3%A0%2f") == "/a b/à/");
  CHECK(PathOfUri("file:///100%25") == "/100%");
  for (const char* wrong : {"", "file://", "http://a/b", "/a", "file:///a%", "file:///a%2",
                            "file:///a%zz", "file:///a%00", "file:///a%+1"}) {
    CAPTURE(wrong);
    CHECK(PathOfUri(wrong).empty());
  }
}

TEST_CASE("a chosen file is told, and the dialog belongs to the window") {
  const PrivateBus bus;
  FakePortal portal(Answer{.uri = "file:///tmp/%E1%BA%A3nh%201.json"});
  App app;
  std::string call;
  SUBCASE("to open") {
    app.Show(app.window.get());
    call = "OpenFile wayland:window0 Open ";
  }
  SUBCASE("to save") {
    app.Show(app.window.get(), {.save = true, .title = "Save", .name = "a.json"});
    call = "SaveFile wayland:window0 Save a.json";
  }
  SUBCASE("without a window") {
    app.Show(nullptr);
    call = "OpenFile  Open ";
  }
  const FileResult result = app.Result();
  REQUIRE(result);
  CHECK(*result == "/tmp/ảnh 1.json");
  CHECK(portal.calls() == std::vector{call});
}

TEST_CASE("without xdg-foreign the dialog belongs to no window") {
  const PrivateBus bus;
  FakePortal portal(Answer{.uri = "file:///a"});
  App app({.exporter = false});
  app.Show(app.window.get());
  CHECK(app.Result());
  CHECK(portal.calls() == std::vector<std::string>{"OpenFile  Open "});
}

TEST_CASE("a cancelled dialog is no error") {
  const PrivateBus bus;
  const FakePortal portal(Answer{.response = 1});
  App app;
  app.Show(app.window.get());
  const FileResult result = app.Result();
  REQUIRE(result);
  CHECK_FALSE(*result);
}

TEST_CASE("a dialog that cannot be shown is an error") {
  std::optional<PrivateBus> bus;
  std::optional<FakePortal> portal;
  FileDialogOptions options{.title = "Open"};
  SUBCASE("no bus") {}
  SUBCASE("no portal") { bus.emplace(); }
  SUBCASE("a portal without file dialogs") {
    bus.emplace();
    portal.emplace(std::nullopt, true);
  }
  SUBCASE("a portal that gives up") {
    bus.emplace();
    portal.emplace(Answer{.response = 2});
  }
  SUBCASE("no file in the answer") {
    bus.emplace();
    portal.emplace(Answer{});
  }
  SUBCASE("a file elsewhere") {
    bus.emplace();
    portal.emplace(Answer{.uri = "sftp://host/a"});
  }
  SUBCASE("a title that is not UTF-8") {
    bus.emplace();
    portal.emplace(Answer{.uri = "file:///a"});
    options.title = "\xFF";
  }
  App app;
  app.Show(app.window.get(), options);
  CHECK_FALSE(app.Result());
}

TEST_CASE("a portal or a bus that goes away ends the dialog") {
  PrivateBus bus;
  std::optional<FakePortal> portal(std::in_place, std::nullopt);
  App app;
  app.Show(app.window.get());
  app.RunUntil([&] { return !portal->calls().empty(); });
  app.RunFor(milliseconds(20));
  CHECK(app.results.empty());
  SUBCASE("portal") { portal.reset(); }
  SUBCASE("bus") { bus.Kill(); }
  CHECK_FALSE(app.Result());
}

TEST_CASE("a dialog outlives its window, and another one can be asked for in its answer") {
  const PrivateBus bus;
  FakePortal portal(Answer{.uri = "file:///a"});
  App app;
  int answers = 0;
  app.platform->ShowFileDialog(app.window.get(), {}, [&](const FileResult& first) {
    CHECK(first);
    ++answers;
    app.platform->ShowFileDialog(nullptr, {.save = true}, [&](const FileResult& second) {
      CHECK(second);
      ++answers;
    });
  });
  app.window.reset();
  app.RunUntil([&] { return answers == 2; });
  CHECK(portal.calls().size() == 2);
}

TEST_CASE("an open dialog goes with the platform, without an answer") {
  const PrivateBus bus;
  FakePortal portal(std::nullopt);
  App app;
  const auto held = std::make_shared<int>();
  app.platform->ShowFileDialog(app.window.get(), {},
                               [held](const FileResult& /*result*/) { FAIL_CHECK("answered"); });
  app.RunUntil([&] { return !portal.calls().empty(); });
  app.window.reset();
  app.platform.reset();
  CHECK(held.use_count() == 1);
}

}  // namespace
}  // namespace mimikit
