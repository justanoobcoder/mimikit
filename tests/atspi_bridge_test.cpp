// The accessibility of the Wayland platform, against two private dbus-daemons, one of them as the
// accessibility bus, with a fake org.a11y.Bus and a fake registry that also asks as a screen reader
// does.

#include <array>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <systemd/sd-bus.h>
#include <wayland-client.h>

#include "core/accessibility.hpp"
#include "fake_accessibility.hpp"
#include "fake_compositor.hpp"
#include "platform/platform.hpp"
#include "platform/wayland/wayland_platform.hpp"
#include "private_bus.hpp"
#include "run_platform.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;

constexpr const char* kAccessible = "org.a11y.atspi.Accessible";
constexpr const char* kApplication = "org.a11y.atspi.Application";
constexpr const char* kComponent = "org.a11y.atspi.Component";

struct UnrefMessage {
  void operator()(sd_bus_message* message) const { sd_bus_message_unref(message); }
};
using Message = std::unique_ptr<sd_bus_message, UnrefMessage>;

// The registry, which hears every event and can ask the application.
class FakeRegistry {
 public:
  explicit FakeRegistry(const PrivateBus& bus) : peer_(bus.address(), "org.a11y.atspi.Registry") {
    REQUIRE(sd_bus_add_object(peer_.bus(), nullptr, "/org/a11y/atspi/accessible/root", &HandleEmbed,
                              this) >= 0);
    REQUIRE(sd_bus_add_match(peer_.bus(), nullptr,
                             "type='signal',path_namespace='/org/a11y/atspi/accessible'",
                             &HandleEvent, this) >= 0);
  }

  void Process() const { peer_.Process(); }
  sd_bus* bus() const { return peer_.bus(); }

  std::string app;                  // The bus name of the application, once it was embedded.
  std::vector<std::string> events;  // Each as "OBJECT Member:detail:detail1=value".

 private:
  static int HandleEmbed(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    auto* registry = static_cast<FakeRegistry*>(data);
    const char* name = nullptr;
    const char* path = nullptr;
    if (sd_bus_message_is_method_call(call, "org.a11y.atspi.Socket", "Embed") <= 0) {
      return 0;
    }
    REQUIRE(sd_bus_message_read(call, "(so)", &name, &path) > 0);
    CHECK(std::string_view(path) == "/org/a11y/atspi/accessible/root");
    registry->app = name;
    const char* own = nullptr;
    REQUIRE(sd_bus_get_unique_name(registry->bus(), &own) >= 0);
    return sd_bus_reply_method_return(call, "(so)", own, path);
  }

  static int HandleEvent(sd_bus_message* event, void* data, sd_bus_error* /*error*/) {
    const std::string_view path = sd_bus_message_get_path(event);
    const char* detail = nullptr;
    int32_t detail1 = 0;
    int32_t detail2 = 0;
    CHECK(std::string_view(sd_bus_message_get_signature(event, 1)) == "siiva{sv}");
    REQUIRE(sd_bus_message_read(event, "sii", &detail, &detail1, &detail2) > 0);
    std::string text = std::string(path.substr(path.rfind('/') + 1)) + " " +
                       sd_bus_message_get_member(event) + ":" + detail + ":" +
                       std::to_string(detail1);
    char type = 0;
    const char* contents = nullptr;
    REQUIRE(sd_bus_message_peek_type(event, &type, &contents) > 0);
    const char* name = nullptr;
    const char* value = nullptr;
    if (std::string_view(contents) == "s") {
      REQUIRE(sd_bus_message_read(event, "v", "s", &value) > 0);
      text += std::string("=") + value;
    } else if (std::string_view(contents) == "(so)") {
      REQUIRE(sd_bus_message_read(event, "v", "(so)", &name, &value) > 0);
      text += "=" + std::string(value).substr(std::string_view(value).rfind('/') + 1);
    }
    static_cast<FakeRegistry*>(data)->events.push_back(std::move(text));
    return 0;
  }

  const Peer peer_;
};

class Delegate final : public WindowDelegate {
 public:
  void OnConfigure(const WindowMetrics& /*metrics*/) override { configured = true; }
  void OnFrameDone() override {}
  void OnCloseRequested() override {}
  void OnPointer(const PointerEvent& /*event*/) override {}
  void OnScroll(const ScrollEvent& /*event*/) override {}
  void OnKey(const KeyEvent& /*event*/) override {}
  void OnFocusChange(bool /*focused*/) override {}
  void OnTextInput(const TextInputEdit& /*edit*/) override {}
  void OnTextInputLost() override {}
  void OnPaste(const std::string& /*text*/) override {}

  bool configured = false;
};

class Source final : public AccessibleSource {
 public:
  AccessibleTree GetAccessibleTree() const override {
    ++reads;
    return tree;
  }
  std::optional<AccessibleText> GetAccessibleText(AccessibleId /*id*/) const override {
    return std::nullopt;
  }
  TextRange GetAccessibleLine(AccessibleId /*id*/, size_t /*offset*/) const override { return {}; }
  std::optional<size_t> GetAccessibleOffsetAt(AccessibleId /*id*/, Point /*point*/) const override {
    return std::nullopt;
  }
  Rect GetAccessibleTextBounds(AccessibleId /*id*/, TextRange /*range*/) const override {
    return {};
  }
  bool Perform(AccessibleId id, const AccessibleAction& action) override {
    performed.emplace_back(id, action);
    if (on_perform) {
      on_perform();
    }
    return !tree.nodes.empty();
  }

  AccessibleTree tree;
  std::function<void()> on_perform;
  std::vector<std::pair<AccessibleId, AccessibleAction>> performed;
  mutable int reads = 0;
};

// A window without a name, as the platform has that, with a button, a slider, and a list of two
// rows, of which the second is selected.
AccessibleTree SampleTree() {
  const AccessibleStates shown{.visible = true};
  AccessibleTree tree;
  tree.nodes = {
    {.role = Role::kWindow, .bounds = {0, 0, 300, 200}},
    {.id = {.widget = 7},
     .parent = 0,
     .role = Role::kButton,
     .name = "Send",
     .description = "Sends it",
     .states = {.focusable = true, .focused = true, .visible = true},
     .bounds = {10, 20, 80.4F, 30},
     .clickable = true},
    {.id = {.widget = 8},
     .parent = 0,
     .role = Role::kSlider,
     .states = shown,
     .value = AccessibleValue{.now = 3, .min = 1, .max = 9, .step = 0.5},
     .bounds = {10, 60, 80, 20}},
    {.id = {.widget = 9},
     .parent = 0,
     .role = Role::kList,
     .states = shown,
     .bounds = {0, 100, 300, 100}},
    {.id = {.widget = 9, .part = 1},
     .parent = 3,
     .role = Role::kListItem,
     .name = "One",
     .states = shown,
     .bounds = {0, 100, 300, 20},
     .index = 4,
     .count = 50},
    {.id = {.widget = 9, .part = 2},
     .parent = 3,
     .role = Role::kListItem,
     .name = "Two",
     .states = {.selected = true, .visible = true},
     .bounds = {0, 120, 300, 20}},
  };
  return tree;
}

std::string PathTo(const std::string& object) { return "/org/a11y/atspi/accessible/" + object; }

// The platform on a fake compositor with one window, and both buses.
struct App {
  App() {
    auto created = CreateWaylandPlatform();
    REQUIRE(created);
    platform = std::move(*created);
    auto made = platform->CreateWindow(
      {.app_id = "dev.example.mail", .title = "Mail", .size = {300, 200}}, &delegate);
    REQUIRE(made);
    window = std::move(*made);
    source.tree = SampleTree();
  }

  void Start(bool enabled) { service.emplace(session, accessibility.address(), enabled); }

  void Turn() {
    RunFor(*platform, milliseconds(1));
    if (service) {
      service->Process();
    }
    registry->Process();
  }
  void Until(const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done()) {
      if (std::chrono::steady_clock::now() >= deadline) {
        FAIL_CHECK("nothing came");
        return;
      }
      Turn();
    }
  }
  void Settle() {
    // Longer than changes wait to be read.
    const auto end = std::chrono::steady_clock::now() + milliseconds(80);
    while (std::chrono::steady_clock::now() < end) {
      Turn();
    }
  }

  // Starts the service, and shows the window.
  void Show() {
    Start(true);
    window->SetAccessibleSource(&source);
    Until([this] { return !registry->app.empty() && source.reads > 0; });
    Settle();
  }
  void Change() {
    registry->events.clear();
    window->AccessibleChanged();
    Settle();
  }

  // Calls a method of an object, and waits for the reply, which may be an error.
  template <typename... Args>
  Message Call(const std::string& path, const char* kind, const char* method,
               const char* types = "", Args... args) {
    sd_bus_message* reply = nullptr;
    const auto keep = [](sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
      *static_cast<sd_bus_message**>(data) = sd_bus_message_ref(message);
      return 0;
    };
    REQUIRE(sd_bus_call_method_async(registry->bus(), nullptr, registry->app.c_str(), path.c_str(),
                                     kind, method, keep, static_cast<void*>(&reply), types,
                                     args...) >= 0);
    Until([&] { return reply != nullptr; });
    return Message(reply);
  }

  template <typename T>
  T Get(const std::string& object, const char* interface, const char* property, const char* type) {
    const Message reply =
      Call(PathTo(object), kPropertiesInterface, "Get", "ss", interface, property);
    T value{};
    CHECK(sd_bus_message_read(reply.get(), "v", type, &value) > 0);
    return value;
  }
  std::string GetString(const std::string& object, const char* interface, const char* property) {
    const Message reply =
      Call(PathTo(object), kPropertiesInterface, "Get", "ss", interface, property);
    const char* value = "";
    CHECK(sd_bus_message_read(reply.get(), "v", "s", &value) > 0);
    return value;
  }

  // The name of the error that the call fails with.
  template <typename... Args>
  std::string ErrorOf(const std::string& path, const char* interface, const char* method,
                      const char* types = "", Args... args) {
    const Message reply = Call(path, interface, method, types, args...);
    const sd_bus_error* error = sd_bus_message_get_error(reply.get());
    return error != nullptr ? error->name : "none";
  }

  // The last names the session bus.
  PrivateBus accessibility;
  PrivateBus session;
  std::optional<FakeRegistry> registry{accessibility};
  std::optional<FakeService> service;
  testing::FakeCompositor compositor;
  std::unique_ptr<Platform> platform;
  Delegate delegate;
  Source source;
  std::unique_ptr<PlatformWindow> window;
};

using Events = std::vector<std::string>;

std::string ReadReference(const Message& reply) {
  const char* name = nullptr;
  const char* path = "";
  CHECK(sd_bus_message_read(reply.get(), "(so)", &name, &path) > 0);
  return std::string(path).substr(std::string_view(path).rfind('/') + 1);
}

bool ReadBool(const Message& reply) {
  int value = 0;
  CHECK(sd_bus_message_read(reply.get(), "b", &value) > 0);
  return value != 0;
}

milliseconds ThreadCpuTime() {
  timespec time{};
  REQUIRE(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0);
  return std::chrono::duration_cast<milliseconds>(std::chrono::seconds(time.tv_sec) +
                                                  std::chrono::nanoseconds(time.tv_nsec));
}

TEST_CASE("no tree is read while accessibility is off") {
  App app;
  SUBCASE("without the service") {}
  SUBCASE("with the service") { app.Start(false); }
  app.window->SetAccessibleSource(&app.source);
  app.window->AccessibleChanged();
  app.Settle();
  CHECK(app.source.reads == 0);
  CHECK(app.registry->app.empty());
  CHECK((!app.service || app.service->asked == 1));
}

TEST_CASE("accessibility is noticed when it is turned on, off and on again") {
  App app;
  app.window->SetAccessibleSource(&app.source);
  app.Settle();
  // The service starts later than the app.
  app.Start(false);
  app.Settle();
  CHECK(app.source.reads == 0);
  app.service->Enable(true);
  app.Until([&] { return app.source.reads == 1; });

  app.service->Enable(false);
  app.Settle();
  app.window->AccessibleChanged();
  app.Settle();
  CHECK(app.source.reads == 1);

  app.registry->app.clear();
  app.service->Enable(true);
  app.Until([&] { return !app.registry->app.empty() && app.source.reads == 2; });
}

TEST_CASE("a lost bus is let go, and costs nothing") {
  App app;
  app.Show();
  SUBCASE("the accessibility bus") { app.accessibility.Kill(); }
  SUBCASE("the session bus") { app.session.Kill(); }
  SUBCASE("the service") { app.service.reset(); }
  RunFor(*app.platform, milliseconds(50));
  const int reads = app.source.reads;
  app.window->AccessibleChanged();
  const auto before = ThreadCpuTime();
  RunFor(*app.platform, milliseconds(300));
  CHECK(ThreadCpuTime() - before < milliseconds(100));
  CHECK(app.source.reads == reads);
}

TEST_CASE("the application has the window, which has its nodes") {
  App app;
  app.Show();
  CHECK(app.GetString("root", kAccessible, "Name") == "dev.example.mail");
  CHECK(app.GetString("root", kApplication, "ToolkitName") == "mimikit");
  CHECK(app.Get<int32_t>("root", kAccessible, "ChildCount", "i") == 1);
  CHECK(ReadReference(app.Call(PathTo("root"), kAccessible, "GetChildAtIndex", "i", 0)) == "1_0_0");
  CHECK(app.GetString("1_0_0", kAccessible, "Name") == "Mail");
  CHECK(app.Get<int32_t>("1_0_0", kAccessible, "ChildCount", "i") == 3);
  CHECK(ReadReference(app.Call(PathTo("1_0_0"), kAccessible, "GetChildAtIndex", "i", 2)) ==
        "1_9_0");
  CHECK(app.GetString("1_7_0", kAccessible, "Name") == "Send");
  CHECK(app.GetString("1_7_0", kAccessible, "Description") == "Sends it");

  uint32_t role = 0;
  const Message role_reply = app.Call(PathTo("1_9_2"), kAccessible, "GetRole");
  CHECK(sd_bus_message_read(role_reply.get(), "u", &role) > 0);
  CHECK(role == 32);
  int32_t index = 0;
  const Message index_reply = app.Call(PathTo("1_9_2"), kAccessible, "GetIndexInParent");
  CHECK(sd_bus_message_read(index_reply.get(), "i", &index) > 0);
  CHECK(index == 1);

  const Message parent =
    app.Call(PathTo("1_9_2"), kPropertiesInterface, "Get", "ss", kAccessible, "Parent");
  const char* name = nullptr;
  const char* path = "";
  CHECK(sd_bus_message_read(parent.get(), "v", "(so)", &name, &path) > 0);
  CHECK(path == PathTo("1_9_0"));
  CHECK(name == app.registry->app);

  const Message attributes = app.Call(PathTo("1_9_1"), kAccessible, "GetAttributes");
  std::array<const char*, 6> words{};
  CHECK(sd_bus_message_read(attributes.get(), "a{ss}", 3, words.data(), &words[1], &words[2],
                            &words[3], &words[4], &words[5]) > 0);
  CHECK(std::string(words[2]) + words[3] + words[4] + words[5] == "posinset5setsize50");

  // Everything at once, as a client that keeps it does.
  for (const char* offered : {kAccessible, kComponent, "org.a11y.atspi.Action"}) {
    CHECK(app.ErrorOf(PathTo("1_7_0"), kPropertiesInterface, "GetAll", "s", offered) == "none");
  }
  // Written by the registry.
  CHECK(app.ErrorOf(PathTo("root"), kPropertiesInterface, "Set", "ssv", kApplication, "Id", "i",
                    12) == "none");
  CHECK(app.Get<int32_t>("root", kApplication, "Id", "i") == 12);
}

TEST_CASE("bounds are of the window, or of the parent") {
  App app;
  app.Show();
  std::array<int32_t, 4> box{};
  const auto extents = [&](const char* object, uint32_t type) {
    const Message reply = app.Call(PathTo(object), kComponent, "GetExtents", "u", type);
    CHECK(sd_bus_message_read(reply.get(), "(iiii)", box.data(), &box[1], &box[2], &box[3]) > 0);
    return box;
  };
  CHECK(extents("1_7_0", 0) == std::array<int32_t, 4>{10, 20, 80, 30});
  CHECK(extents("1_7_0", 1) == std::array<int32_t, 4>{10, 20, 80, 30});
  CHECK(extents("1_9_2", 2) == std::array<int32_t, 4>{0, 20, 300, 20});
  CHECK(ReadReference(app.Call(PathTo("1_0_0"), kComponent, "GetAccessibleAtPoint", "iiu", 5, 125,
                               1)) == "1_9_2");
  CHECK(ReadReference(app.Call(PathTo("1_7_0"), kComponent, "GetAccessibleAtPoint", "iiu", 5, 125,
                               1)) == "null");
  CHECK(ReadBool(app.Call(PathTo("1_7_0"), kComponent, "Contains", "iiu", 12, 22, 0)));

  app.source.tree.nodes[1].bounds = {std::numeric_limits<float>::quiet_NaN(), 1e30F, -1e30F, 5};
  app.Change();
  CHECK(extents("1_7_0", 1) == std::array<int32_t, 4>{0, 0, 0, 5});
}

TEST_CASE("what assistive technology asks for is performed") {
  App app;
  app.Show();
  using Kind = AccessibleAction::Kind;
  CHECK(ReadBool(app.Call(PathTo("1_7_0"), "org.a11y.atspi.Action", "DoAction", "i", 0)));
  CHECK(ReadBool(app.Call(PathTo("1_7_0"), kComponent, "GrabFocus")));
  CHECK(ReadBool(app.Call(PathTo("1_7_0"), kComponent, "ScrollTo", "u", 6)));
  CHECK(app.Get<double>("1_8_0", "org.a11y.atspi.Value", "MaximumValue", "d") == 9);
  CHECK(app.ErrorOf(PathTo("1_8_0"), kPropertiesInterface, "Set", "ssv", "org.a11y.atspi.Value",
                    "CurrentValue", "d", 4.5) == "none");
  CHECK(app.Get<int32_t>("1_9_0", "org.a11y.atspi.Selection", "NSelectedChildren", "i") == 1);
  CHECK(ReadReference(app.Call(PathTo("1_9_0"), "org.a11y.atspi.Selection", "GetSelectedChild", "i",
                               0)) == "1_9_2");
  CHECK(ReadBool(app.Call(PathTo("1_9_0"), "org.a11y.atspi.Selection", "SelectChild", "i", 0)));

  REQUIRE(app.source.performed.size() == 5);
  CHECK(app.source.performed[0].second.kind == Kind::kClick);
  CHECK(app.source.performed[0].first == AccessibleId{.widget = 7});
  CHECK(app.source.performed[1].second.kind == Kind::kFocus);
  CHECK(app.source.performed[2].second.kind == Kind::kScrollTo);
  CHECK(app.source.performed[3].second.kind == Kind::kSetValue);
  CHECK(app.source.performed[3].second.value == 4.5);
  CHECK(app.source.performed[4].second.kind == Kind::kSelect);
  CHECK(app.source.performed[4].first == AccessibleId{.widget = 9, .part = 1});
}

TEST_CASE("an action may take the window away") {
  App app;
  app.Show();
  app.registry->events.clear();
  app.source.on_perform = [&] { app.window->DetachDelegate(); };
  CHECK(ReadBool(app.Call(PathTo("1_7_0"), "org.a11y.atspi.Action", "DoAction", "i", 0)));
  app.Settle();
  CHECK(app.registry->events ==
        Events{"1_0_0 Destroy::0=Mail", "root ChildrenChanged:remove:0=1_0_0"});
  CHECK(app.Get<int32_t>("root", kAccessible, "ChildCount", "i") == 0);
  const int reads = app.source.reads;
  app.window->AccessibleChanged();
  app.Settle();
  CHECK(app.source.reads == reads);
}

TEST_CASE("bad requests get an error") {
  App app;
  app.Show();
  constexpr const char* kUnknownObject = "org.freedesktop.DBus.Error.UnknownObject";
  constexpr const char* kUnknownMethod = "org.freedesktop.DBus.Error.UnknownMethod";
  constexpr const char* kInvalid = "org.freedesktop.DBus.Error.InvalidArgs";
  for (const char* object : {"1_70_0", "2_0_0", "1_7", "1_7_0_0", "1_7_", "x", "1_7_4294967296",
                             "1_7_0x", "99999999999999999999999_1_1", "1_7_1"}) {
    CAPTURE(object);
    CHECK(app.ErrorOf(PathTo(object), kAccessible, "GetRole") == kUnknownObject);
  }
  constexpr int32_t kHuge = std::numeric_limits<int32_t>::max();
  for (const int32_t index : {-1, 3, kHuge, std::numeric_limits<int32_t>::min()}) {
    CAPTURE(index);
    CHECK(app.ErrorOf(PathTo("1_0_0"), kAccessible, "GetChildAtIndex", "i", index) == kInvalid);
    CHECK(app.ErrorOf(PathTo("1_7_0"), "org.a11y.atspi.Action", "DoAction", "i", index) ==
          kInvalid);
    CHECK(app.ErrorOf(PathTo("1_9_0"), "org.a11y.atspi.Selection", "SelectChild", "i", index) ==
          kInvalid);
  }
  CHECK(app.ErrorOf(PathTo("1_0_0"), kAccessible, "GetChildAtIndex", "s", "0") == kInvalid);
  CHECK(app.ErrorOf(PathTo("1_7_0"), kComponent, "GetExtents", "u", 3) == kInvalid);
  CHECK(app.ErrorOf(PathTo("1_7_0"), kComponent, "ScrollTo", "u", 7) == kInvalid);
  CHECK(app.ErrorOf(PathTo("1_8_0"), kPropertiesInterface, "Set", "ssv", "org.a11y.atspi.Value",
                    "CurrentValue", "d", std::numeric_limits<double>::infinity()) == kInvalid);
  CHECK(app.ErrorOf(PathTo("1_8_0"), kPropertiesInterface, "Set", "ssv", "org.a11y.atspi.Value",
                    "CurrentValue", "s", "4") == kInvalid);
  // An interface that the node does not have.
  CHECK(app.ErrorOf(PathTo("1_8_0"), "org.a11y.atspi.Action", "DoAction", "i", 0) != "none");
  CHECK(app.ErrorOf(PathTo("1_7_0"), "org.a11y.atspi.Text", "GetText", "ii", 0, 1) ==
        kUnknownMethod);
  // The only error that libatspi takes for an application without a cache.
  CHECK(app.ErrorOf("/org/a11y/atspi/cache", "org.a11y.atspi.Cache", "GetItems") == kUnknownMethod);
  CHECK(app.source.performed.empty());
}

TEST_CASE("changes are read once for each turn, and told") {
  App app;
  app.Show();
  CHECK(app.registry->events == Events{"root ChildrenChanged:add:0=1_0_0", "1_0_0 Create::0=Mail"});
  const int reads = app.source.reads;
  app.source.tree.active = true;
  app.source.tree.nodes[1].name = "Sending";
  app.window->AccessibleChanged();
  app.window->AccessibleChanged();
  app.Change();
  CHECK(app.source.reads == reads + 1);
  CHECK(app.registry->events == Events{"1_7_0 PropertyChange:accessible-name:0=Sending",
                                       "1_0_0 Activate::0=Mail", "1_0_0 StateChanged:active:1",
                                       "1_7_0 StateChanged:focused:1"});

  app.source.tree.nodes.pop_back();
  app.Change();
  CHECK(app.registry->events == Events{"1_9_0 ChildrenChanged:remove:1=1_9_2"});
  // Nothing new, nothing told.
  app.Change();
  CHECK(app.registry->events.empty());
}

TEST_CASE("what changes all the time is read now and then, and the last change is not lost") {
  App app;
  app.Show();
  app.registry->events.clear();
  const int before = app.source.reads;
  const auto start = std::chrono::steady_clock::now();
  int changes = 0;
  while (std::chrono::steady_clock::now() - start < milliseconds(300)) {
    app.source.tree.nodes[2].value->now = ++changes;
    app.window->AccessibleChanged();
    app.Turn();
    if (changes == 1) {
      CHECK(app.source.reads == before + 1);  // Nothing came just before, so this does not wait.
    }
  }
  CHECK(app.source.reads - before >= 2);
  CHECK(app.source.reads - before <= 7);
  CHECK(changes > 20);
  app.source.tree.nodes[2].value->now = 1000;
  app.window->AccessibleChanged();
  // Wakes up by itself.
  RunFor(*app.platform, milliseconds(80));
  CHECK(app.Get<double>("1_8_0", "org.a11y.atspi.Value", "CurrentValue", "d") == 1000);
}

TEST_CASE("a request sees what has just changed") {
  App app;
  app.Show();
  app.source.on_perform = [&] {
    app.source.tree.nodes[1].name = "Sent";
    app.window->AccessibleChanged();
  };
  CHECK(ReadBool(app.Call(PathTo("1_7_0"), "org.a11y.atspi.Action", "DoAction", "i", 0)));
  CHECK(app.GetString("1_7_0", kAccessible, "Name") == "Sent");
}

TEST_CASE("the focus goes from one window to another") {
  App app;
  app.source.tree.active = true;
  app.Show();
  Delegate delegate;
  Source other;
  auto made = app.platform->CreateWindow({.title = "Second", .size = {100, 100}}, &delegate);
  REQUIRE(made);
  const std::unique_ptr<PlatformWindow> second = std::move(*made);
  app.registry->events.clear();
  other.tree = {.nodes = {{.role = Role::kWindow}}, .active = true};
  second->SetAccessibleSource(&other);
  app.source.tree.active = false;
  app.Change();
  CHECK(app.registry->events == Events{"root ChildrenChanged:add:1=2_0_0", "2_0_0 Create::0=Second",
                                       "1_0_0 Deactivate::0=Mail", "1_0_0 StateChanged:active:0",
                                       "1_7_0 StateChanged:focused:0", "2_0_0 Activate::0=Second",
                                       "2_0_0 StateChanged:active:1"});
  // The first closes, so the other one moves up.
  app.registry->events.clear();
  app.window.reset();
  app.Settle();
  CHECK(app.registry->events ==
        Events{"1_0_0 Destroy::0=Mail", "root ChildrenChanged:remove:0=1_0_0"});
  CHECK(ReadReference(app.Call(PathTo("root"), kAccessible, "GetChildAtIndex", "i", 0)) == "2_0_0");
}

TEST_CASE("an open popup is active in place of its window") {
  App app;
  app.source.tree.active = true;
  app.window->SetAccessibleSource(&app.source);
  app.Start(true);
  app.Until([&] { return app.source.reads > 0; });
  app.compositor.Configure(300, 200);
  app.Until([&] { return app.delegate.configured; });
  app.Settle();
  Delegate delegate;
  Source menu;
  // The compositor leaves the focus with the window.
  menu.tree.nodes = {
    {.role = Role::kWindow},
    {.id = {.widget = 30}, .parent = 0, .role = Role::kMenu, .states = {.focused = true}},
    {.id = {.widget = 31, .part = 1},
     .parent = 1,
     .role = Role::kMenuItem,
     .name = "Copy",
     .states = {.selected = true}}};
  auto made =
    app.platform->CreatePopup(*app.window, {.anchor = {0, 0, 10, 10}, .size = {50, 50}}, &delegate);
  REQUIRE(made);
  std::unique_ptr<PlatformWindow> popup = std::move(*made);
  app.registry->events.clear();
  popup->SetAccessibleSource(&menu);
  app.Settle();
  CHECK(app.registry->events ==
        Events{"root ChildrenChanged:add:1=2_0_0", "2_0_0 Create::0=", "1_0_0 Deactivate::0=Mail",
               "1_0_0 StateChanged:active:0", "1_7_0 StateChanged:focused:0",
               "2_0_0 Activate::0=", "2_0_0 StateChanged:active:1", "2_30_0 StateChanged:focused:1",
               "2_30_0 ActiveDescendantChanged::0=2_31_1"});
  app.registry->events.clear();
  popup.reset();
  app.Settle();
  CHECK(app.registry->events ==
        Events{"2_0_0 Deactivate::0=", "2_0_0 Destroy::0=", "root ChildrenChanged:remove:1=2_0_0",
               "1_0_0 Activate::0=Mail", "1_0_0 StateChanged:active:1",
               "1_7_0 StateChanged:focused:1"});
}

}  // namespace
}  // namespace mimikit
