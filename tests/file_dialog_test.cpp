// ShowFileDialog, OpenUrl and OpenFile of the Wayland platform, against a private dbus-daemon and a
// fake portal.

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <systemd/sd-bus.h>

#include "fake_compositor.hpp"
#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "platform/linux/file_uri.hpp"
#include "platform/platform.hpp"
#include "platform/unique_fd.hpp"
#include "platform/wayland/wayland_platform.hpp"
#include "private_bus.hpp"
#include "run_platform.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;

struct Answer {
  uint32_t response = 0;
  std::vector<std::string> uris{};  // Left out if empty.
  std::string filter{};             // Its name; with the pattern "*". Left out if empty.
  bool before_reply = false;        // Sent before the reply to the call, as some portals do.
  // Writes the arguments of the Response in place of those that the others describe.
  std::function<void(sd_bus_message*)> body{};
};

// The file chooser and the opener of links of a desktop portal, on the private bus and its own
// thread.
class FakePortal {
 public:
  // Answers each call with `answer`, if there is one, or refuses it.
  explicit FakePortal(std::optional<Answer> answer, bool refuses = false, uint32_t version = 4)
      : answer_(std::move(answer)), refuses_(refuses), version_(version) {}

  // Has `forge` called with the bus name of the app before each call is answered.
  void Forge(std::function<void(const std::string& app)> forge) {
    const std::scoped_lock lock(mutex_);
    forge_ = std::move(forge);
  }

  // Each as "method parent title", with the link or the content of the file for a title, followed
  // by " option=value" for each option.
  std::vector<std::string> calls() {
    const std::scoped_lock lock(mutex_);
    return calls_;
  }

 private:
  // Reads one entry of the options, as " option=value".
  static std::string ReadOption(sd_bus_message* call) {
    const char* key = nullptr;
    const char* text = nullptr;
    REQUIRE(sd_bus_message_read(call, "s", &key) > 0);
    const std::string_view option = key;
    std::string value;
    if (option == "current_name" || option == "activation_token") {
      REQUIRE(sd_bus_message_read(call, "v", "s", &text) > 0);
      value = text;
    } else if (option == "multiple" || option == "directory") {
      int on = 0;
      REQUIRE(sd_bus_message_read(call, "v", "b", &on) > 0);
      value = std::to_string(on);
    } else if (option == "current_folder") {
      const void* bytes = nullptr;
      size_t size = 0;
      REQUIRE(sd_bus_message_enter_container(call, SD_BUS_TYPE_VARIANT, "ay") > 0);
      REQUIRE(sd_bus_message_read_array(call, 'y', &bytes, &size) > 0);
      REQUIRE(sd_bus_message_exit_container(call) >= 0);
      value.assign(static_cast<const char*>(bytes), size);
      REQUIRE(value.ends_with('\0'));
      value.pop_back();
    } else if (option == "filters") {
      REQUIRE(sd_bus_message_enter_container(call, SD_BUS_TYPE_VARIANT, "a(sa(us))") > 0);
      REQUIRE(sd_bus_message_enter_container(call, SD_BUS_TYPE_ARRAY, "(sa(us))") > 0);
      while (sd_bus_message_enter_container(call, SD_BUS_TYPE_STRUCT, "sa(us)") > 0) {
        REQUIRE(sd_bus_message_read(call, "s", &text) > 0);
        value += std::string(text) + "(";
        REQUIRE(sd_bus_message_enter_container(call, SD_BUS_TYPE_ARRAY, "(us)") >= 0);
        uint32_t type = 0;
        while (sd_bus_message_read(call, "(us)", &type, &text) > 0) {
          CHECK(type == 0);
          value += std::string(text) + ";";
        }
        REQUIRE(sd_bus_message_exit_container(call) >= 0);
        REQUIRE(sd_bus_message_exit_container(call) >= 0);
        value += ')';
      }
      REQUIRE(sd_bus_message_exit_container(call) >= 0);
      REQUIRE(sd_bus_message_exit_container(call) >= 0);
    } else if (option == "current_filter") {
      const char* pattern = nullptr;
      uint32_t type = 0;
      REQUIRE(sd_bus_message_read(call, "v", "(sa(us))", &text, 1, &type, &pattern) > 0);
      value = std::string(text) + "(" + pattern + ")";
    } else {
      FAIL("unknown option: " << key);
    }
    return " " + std::string(option) + "=" + value;
  }

  static void AppendResults(sd_bus_message* signal, const Answer& answer) {
    sd_bus_message_append(signal, "u", answer.response);
    sd_bus_message_open_container(signal, SD_BUS_TYPE_ARRAY, "{sv}");
    if (!answer.filter.empty()) {
      sd_bus_message_append(signal, "{sv}", "current_filter", "(sa(us))", answer.filter.c_str(), 1,
                            0U, "*");
    }
    if (!answer.uris.empty()) {
      sd_bus_message_append(signal, "{sv}", "writable", "b", 1);
      sd_bus_message_open_container(signal, SD_BUS_TYPE_DICT_ENTRY, "sv");
      sd_bus_message_append(signal, "s", "uris");
      sd_bus_message_open_container(signal, SD_BUS_TYPE_VARIANT, "as");
      sd_bus_message_open_container(signal, SD_BUS_TYPE_ARRAY, "s");
      for (const std::string& uri : answer.uris) {
        sd_bus_message_append(signal, "s", uri.c_str());
      }
      for (int i = 0; i < 3; ++i) {
        sd_bus_message_close_container(signal);
      }
    }
    sd_bus_message_close_container(signal);
  }

  static int Handle(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    static constexpr const char* kRequest = "/org/freedesktop/portal/desktop/request/1/a";
    auto* portal = static_cast<FakePortal*>(data);
    if (sd_bus_message_is_method_call(call, "org.freedesktop.DBus.Properties", "Get") > 0) {
      return sd_bus_reply_method_return(call, "v", "u", portal->version_);
    }
    const char* parent = nullptr;
    const char* title = nullptr;
    std::string file;
    if (sd_bus_message_is_method_call(call, "org.freedesktop.portal.OpenURI", "OpenFile") > 0) {
      int fd = -1;
      REQUIRE(sd_bus_message_read(call, "sh", &parent, &fd) > 0);
      file.resize(100);
      file.resize(static_cast<size_t>(std::max<ssize_t>(read(fd, file.data(), file.size()), 0)));
      title = file.c_str();
    } else {
      REQUIRE(sd_bus_message_read(call, "ss", &parent, &title) > 0);
    }
    REQUIRE(sd_bus_message_enter_container(call, SD_BUS_TYPE_ARRAY, "{sv}") >= 0);
    std::string options;
    while (sd_bus_message_enter_container(call, SD_BUS_TYPE_DICT_ENTRY, "sv") > 0) {
      options += ReadOption(call);
      REQUIRE(sd_bus_message_exit_container(call) >= 0);
    }
    {
      const std::scoped_lock lock(portal->mutex_);
      portal->calls_.push_back(std::string(sd_bus_message_get_member(call)) + " " + parent + " " +
                               title + options);
      if (portal->forge_) {
        portal->forge_(sd_bus_message_get_sender(call));
      }
    }
    if (portal->refuses_) {
      return sd_bus_reply_method_errorf(call, "org.freedesktop.DBus.Error.UnknownMethod", "no");
    }
    if (!portal->answer_) {
      sd_bus_reply_method_return(call, "o", kRequest);
      return 1;
    }
    if (!portal->answer_->before_reply) {
      sd_bus_reply_method_return(call, "o", kRequest);
    }
    sd_bus_message* signal = nullptr;
    REQUIRE(sd_bus_message_new_signal(sd_bus_message_get_bus(call), &signal, kRequest,
                                      "org.freedesktop.portal.Request", "Response") >= 0);
    sd_bus_message_set_destination(signal, sd_bus_message_get_sender(call));
    const Answer& answer = *portal->answer_;
    if (answer.body) {
      answer.body(signal);
    } else {
      AppendResults(signal, answer);
    }
    sd_bus_send(sd_bus_message_get_bus(call), signal, nullptr);
    sd_bus_message_unref(signal);
    if (answer.before_reply) {
      sd_bus_reply_method_return(call, "o", kRequest);
    }
    return 1;
  }

  const std::optional<Answer> answer_;
  const bool refuses_;
  const uint32_t version_;
  std::mutex mutex_;
  std::vector<std::string> calls_;                 // Guarded by `mutex_`.
  std::function<void(const std::string&)> forge_;  // Guarded by `mutex_`.
  PortalThread thread_{&Handle, this};             // Last, as it uses the others.
};

class Delegate final : public WindowDelegate {
 public:
  void OnConfigure(const WindowMetrics& /*metrics*/) override {}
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
                             [this](FilesResult result, std::optional<size_t> chosen) {
                               results.push_back(std::move(result));
                               filter = chosen;
                             });
    CHECK(results.empty());
  }

  void RunFor(milliseconds time) const { mimikit::RunFor(*platform, time); }
  void RunUntil(const std::function<bool()>& done) const { mimikit::RunUntil(*platform, done); }

  FilesResult Result() {
    RunUntil([this] { return !results.empty(); });
    RunFor(milliseconds(20));
    REQUIRE(results.size() == 1);
    // REQUIRE goes on without exceptions.
    return results.empty() ? std::unexpected(Error{"no answer"}) : results.front();
  }

  testing::FakeCompositor compositor;
  std::unique_ptr<Platform> platform;
  Delegate delegate;
  std::vector<FilesResult> results;
  std::optional<size_t> filter;  // Of the last result.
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

TEST_CASE("the paths of a list of URIs") {
  CHECK(PathsOfUriList("# two\r\nfile:///a%20b\r\nhttps://a/b\r\nfile:///c") ==
        std::vector<std::string>{"/a b", "/c"});
  CHECK(PathsOfUriList("file:///a\nfile:///b\n") == std::vector<std::string>{"/a", "/b"});
  CHECK(PathsOfUriList("").empty());
  CHECK(PathsOfUriList(std::string_view("file:///a.txt\0.png\nfile:///b", 28)) ==
        std::vector<std::string>{"/b"});
}

TEST_CASE("a chosen file is told, and the dialog belongs to the window") {
  const PrivateBus bus;
  FakePortal portal(Answer{.uris = {"file:///tmp/%E1%BA%A3nh%201.json"}});
  App app;
  std::string call;
  size_t exports = 1;
  SUBCASE("to open") {
    app.Show(app.window.get());
    call = "OpenFile wayland:window0 Open";
  }
  SUBCASE("to save") {
    app.Show(app.window.get(), {.save = true, .title = "Save", .name = "a.json"});
    call = "SaveFile wayland:window0 Save current_name=a.json";
  }
  SUBCASE("in a directory, by type") {
    app.Show(app.window.get(), {.title = "Open",
                                .directory = "/tmp/\xFFnh 1",
                                .filters = {{.name = "Ảnh", .patterns = {"*.png", "*.jpg"}},
                                            {.name = "All", .patterns = {"*"}}}});
    call =
      "OpenFile wayland:window0 Open current_folder=/tmp/\xFFnh 1 "
      "filters=Ảnh(*.png;*.jpg;)All(*;)";
  }
  SUBCASE("without a window") {
    app.Show(nullptr);
    call = "OpenFile  Open";
    exports = 0;
  }
  const FilesResult result = app.Result();
  REQUIRE(result);
  CHECK(*result == std::vector<std::string>{"/tmp/ảnh 1.json"});
  CHECK(portal.calls() == std::vector{call});
  CHECK(app.compositor.state().exports.size() == exports);
}

TEST_CASE("the filter is set at the start, and the one the user picked is told") {
  const PrivateBus bus;
  Answer answer{.uris = {"file:///a"}, .filter = "C"};
  std::optional<size_t> expected = 2;
  SUBCASE("one of them") {}
  SUBCASE("another one") {
    answer.filter = "D";
    expected.reset();
  }
  SUBCASE("none told") {
    answer.filter.clear();
    expected.reset();
  }
  SUBCASE("cancelled") {
    answer.response = 1;
    expected.reset();
  }
  FakePortal portal(answer);
  App app;
  app.Show(nullptr, {.title = "Open",
                     .filters = {{.name = "A", .patterns = {"*"}},
                                 {.name = "B", .patterns = {"*"}},
                                 {.name = "C", .patterns = {"*"}}},
                     .filter = 1});
  CHECK(app.Result());
  CHECK(app.filter == expected);
  CHECK(portal.calls() ==
        std::vector<std::string>{"OpenFile  Open filters=A(*;)B(*;)C(*;) current_filter=B(*)"});
}

TEST_CASE("several files come in the order of the portal") {
  const PrivateBus bus;
  FakePortal portal(Answer{.uris = {"file:///b", "file:///a%201"}});
  App app;
  app.Show(nullptr, {.multiple = true, .title = "Open"});
  const FilesResult result = app.Result();
  REQUIRE(result);
  CHECK(*result == std::vector<std::string>{"/b", "/a 1"});
  CHECK(portal.calls() == std::vector<std::string>{"OpenFile  Open multiple=1"});
}

TEST_CASE("a directory is only asked of a portal that knows them") {
  const PrivateBus bus;
  uint32_t version = 3;
  SUBCASE("new") {}
  SUBCASE("old") { version = 2; }
  FakePortal portal(Answer{.uris = {"file:///a"}}, false, version);
  App app;
  app.Show(app.window.get(), {.choose_directory = true, .title = "Open", .directory = "/b"});
  const FilesResult result = app.Result();
  if (version == 3) {
    REQUIRE(result);
    CHECK(*result == std::vector<std::string>{"/a"});
    CHECK(portal.calls() ==
          std::vector<std::string>{"OpenFile wayland:window0 Open directory=1 current_folder=/b"});
  } else {
    CHECK_FALSE(result);
    CHECK(portal.calls().empty());
  }
}

TEST_CASE("without xdg-foreign the dialog belongs to no window") {
  const PrivateBus bus;
  FakePortal portal(Answer{.uris = {"file:///a"}});
  App app({.exporter = false});
  app.Show(app.window.get());
  CHECK(app.Result());
  CHECK(portal.calls() == std::vector<std::string>{"OpenFile  Open"});
}

TEST_CASE("a cancelled dialog is no error") {
  const PrivateBus bus;
  const FakePortal portal(Answer{.response = 1});
  App app;
  app.Show(app.window.get());
  const FilesResult result = app.Result();
  REQUIRE(result);
  CHECK(result->empty());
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
  SUBCASE("no portal to ask for a directory") {
    bus.emplace();
    options.choose_directory = true;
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
    portal.emplace(Answer{.uris = {"sftp://host/a"}});
  }
  SUBCASE("one of several files elsewhere") {
    bus.emplace();
    portal.emplace(Answer{.uris = {"file:///a", "sftp://host/a"}});
  }
  SUBCASE("a response that is no number") {
    bus.emplace();
    portal.emplace(
      Answer{.body = [](sd_bus_message* signal) { sd_bus_message_append(signal, "s", "0"); }});
  }
  SUBCASE("results that are no dictionary") {
    bus.emplace();
    portal.emplace(Answer{.body = [](sd_bus_message* signal) {
      sd_bus_message_append(signal, "us", 0U, "file:///a");
    }});
  }
  SUBCASE("files that are no list") {
    bus.emplace();
    portal.emplace(Answer{.body = [](sd_bus_message* signal) {
      sd_bus_message_append(signal, "ua{sv}", 0U, 1, "uris", "s", "file:///a");
    }});
  }
  SUBCASE("files that are no strings") {
    bus.emplace();
    portal.emplace(Answer{.body = [](sd_bus_message* signal) {
      sd_bus_message_append(signal, "ua{sv}", 0U, 1, "uris", "au", 1, 7U);
    }});
  }
  SUBCASE("a title that is not UTF-8") {
    bus.emplace();
    portal.emplace(Answer{.uris = {"file:///a"}});
    options.title = "\xFF";
  }
  SUBCASE("a filter that is not UTF-8") {
    bus.emplace();
    portal.emplace(Answer{.uris = {"file:///a"}});
    options.filters = {{.name = "a", .patterns = {"\xFF"}}};
  }
  SUBCASE("a directory with a zero byte") {
    bus.emplace();
    portal.emplace(Answer{.uris = {"file:///a"}});
    options.directory = std::string("/a\0b", 4);
  }
  App app;
  app.Show(app.window.get(), options);
  CHECK_FALSE(app.Result());
}

TEST_CASE("another process cannot answer a dialog, or end it") {
  const PrivateBus bus;
  const Intruder intruder(bus.address());
  FakePortal portal(Answer{.uris = {"file:///a"}});
  SUBCASE("with a Response") {
    portal.Forge([&](const std::string& app) {
      intruder.Send(app, "/org/freedesktop/portal/desktop/request/1/a",
                    "org.freedesktop.portal.Request", "Response", "ua{sv}", 1U, 0);
    });
  }
  SUBCASE("with a new owner of the portal's name") {
    portal.Forge([&](const std::string& app) {
      intruder.Send(app, "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged", "sss",
                    "org.freedesktop.portal.Desktop", ":1.0", "");
    });
  }
  App app;
  app.Show(app.window.get());
  const FilesResult result = app.Result();
  REQUIRE(result);
  CHECK(*result == std::vector<std::string>{"/a"});
}

TEST_CASE("an answer that comes before the reply to the call counts") {
  const PrivateBus bus;
  FakePortal portal(Answer{.uris = {"file:///a"}, .before_reply = true});
  App app;
  app.Show(app.window.get());
  const FilesResult result = app.Result();
  REQUIRE(result);
  CHECK(*result == std::vector<std::string>{"/a"});
}

TEST_CASE("a portal or a bus that goes away ends the dialog") {
  PrivateBus bus;
  std::optional<FakePortal> portal(std::in_place, std::nullopt);
  App app;
  app.Show(app.window.get());
  app.RunUntil([&] { return !portal->calls().empty(); });
  app.RunFor(milliseconds(20));
  CHECK(app.results.empty());
  std::optional<FakePortal> other;
  SUBCASE("portal") { portal.reset(); }
  SUBCASE("another portal takes its place") { other.emplace(std::nullopt); }
  SUBCASE("bus") { bus.Kill(); }
  CHECK_FALSE(app.Result());
}

TEST_CASE("a dialog outlives its window, and another one can be asked for in its answer") {
  const PrivateBus bus;
  FakePortal portal(Answer{.uris = {"file:///a"}});
  App app;
  int answers = 0;
  app.platform->ShowFileDialog(
    app.window.get(), {}, [&](const FilesResult& first, std::optional<size_t> /*filter*/) {
      CHECK(first);
      ++answers;
      app.platform->ShowFileDialog(
        nullptr, {.save = true}, [&](const FilesResult& second, std::optional<size_t> /*filter*/) {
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
  app.platform->ShowFileDialog(
    app.window.get(), {}, [held](const FilesResult& /*result*/, std::optional<size_t> /*filter*/) {
      FAIL_CHECK("answered");
    });
  app.RunUntil([&] { return !portal.calls().empty(); });
  app.window.reset();
  app.platform.reset();
  CHECK(held.use_count() == 1);
}

TEST_CASE("a link is opened for the window, and the user may choose no app for it") {
  const PrivateBus bus;
  Answer answer;
  SUBCASE("opened") {}
  SUBCASE("cancelled") { answer.response = 1; }
  FakePortal portal(answer);
  testing::FakeOptions options;
  std::string token = " activation_token=token0";
  SUBCASE("the app that opens it cannot come to the front") {
    options.activation = false;
    token.clear();
  }
  const App app(options);
  int opened = 0;
  app.platform->OpenUrl(app.window.get(), "https://example.org/?a=\u1ea3",
                        [&opened](const std::expected<void, Error>& result) {
                          CHECK(result);
                          ++opened;
                        });
  CHECK(opened == 0);
  app.RunUntil([&opened] { return opened > 0; });
  CHECK(portal.calls() ==
        std::vector<std::string>{"OpenURI wayland:window0 https://example.org/?a=\u1ea3" + token});
}

TEST_CASE("a file is opened for the window, with a token for the app that shows it") {
  const PrivateBus bus;
  FakePortal portal(Answer{});
  const App app;
  std::array<int, 2> ends = {-1, -1};
  REQUIRE(pipe2(ends.data(), O_CLOEXEC) == 0);
  REQUIRE(write(ends[1], "text", 4) == 4);
  close(ends[1]);
  bool opened = false;
  app.platform->OpenFile(app.window.get(), UniqueFd(ends[0]),
                         [&opened](const std::expected<void, Error>& result) {
                           CHECK(result);
                           opened = true;
                         });
  app.RunUntil([&opened] { return opened; });
  CHECK(portal.calls() ==
        std::vector<std::string>{"OpenFile wayland:window0 text activation_token=token0"});
}

TEST_CASE("a file that cannot be opened is an error") {
  const PrivateBus bus;
  const App app;
  std::string error;
  app.platform->OpenFile(nullptr, UniqueFd(open("/dev/null", O_RDONLY | O_CLOEXEC)),
                         [&error](const std::expected<void, Error>& result) {
                           REQUIRE_FALSE(result);
                           error = result.error().message;
                         });
  app.RunUntil([&error] { return !error.empty(); });
  CHECK(error.starts_with("cannot open the file: "));
}

TEST_CASE("a link that cannot be opened is an error") {
  std::optional<PrivateBus> bus;
  std::optional<FakePortal> portal;
  std::string url = "https://example.org";
  SUBCASE("no bus") {}
  SUBCASE("no portal") { bus.emplace(); }
  SUBCASE("a portal that refuses it") {
    bus.emplace();
    portal.emplace(std::nullopt, true);
  }
  SUBCASE("a portal that gives up") {
    bus.emplace();
    portal.emplace(Answer{.response = 2});
  }
  SUBCASE("a zero byte") {
    bus.emplace();
    portal.emplace(Answer{});
    url += std::string("\0a", 2);
  }
  SUBCASE("not UTF-8") {
    bus.emplace();
    portal.emplace(Answer{});
    url += '\xFF';
  }
  const App app;
  std::string error;
  app.platform->OpenUrl(nullptr, url, [&error](const std::expected<void, Error>& result) {
    REQUIRE_FALSE(result);
    error = result.error().message;
  });
  app.RunUntil([&error] { return !error.empty(); });
  CHECK(error.starts_with("cannot open the link: "));
}

}  // namespace
}  // namespace mimikit
