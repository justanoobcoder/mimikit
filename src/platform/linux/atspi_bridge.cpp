#include "platform/linux/atspi_bridge.hpp"

#include <poll.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <systemd/sd-bus.h>

#include "core/accessibility.hpp"
#include "core/text_input.hpp"
#include "mimikit/geometry.hpp"
#include "platform/linux/accessibility_status.hpp"
#include "platform/linux/atspi_text.hpp"
#include "platform/linux/atspi_tree.hpp"
#include "platform/linux/session_bus.hpp"
#include "text/unicode.hpp"

namespace mimikit {
namespace {

constexpr const char* kPrefix = "/org/a11y/atspi/accessible";
constexpr const char* kRootPath = "/org/a11y/atspi/accessible/root";
constexpr const char* kNullPath = "/org/a11y/atspi/null";
constexpr const char* kCachePath = "/org/a11y/atspi/cache";
constexpr const char* kApplication = "org.a11y.atspi.Application";
constexpr uint32_t kApplicationRole = 75;
// ATSPI_MAX_CHILDREN, the most that GetChildren may return.
constexpr size_t kMaxChildren = 65536;

// The least time between two readings of the windows: short enough for the focus not to feel late.
constexpr std::chrono::milliseconds kReadInterval{50};

// AtspiCoordType. Wayland does not tell where a window is on the screen, so for the screen the
// answer is the same as for the window.
constexpr uint32_t kOfParent = 2;

std::string PathOf(uint64_t window, AccessibleId id) {
  return std::string(kPrefix) + "/" + std::to_string(window) + "_" + std::to_string(id.widget) +
         "_" + std::to_string(id.part);
}

// Rounds a length, which an app may have made absurd.
int32_t ToInt(float value) {
  constexpr float kLimit = 1e9F;
  return std::abs(value) <= kLimit ? static_cast<int32_t>(std::lround(value)) : 0;
}

int Fail(sd_bus_error* error, const char* reason) {
  return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, reason);
}

int ReplyBool(sd_bus_message* call, bool value) {
  return sd_bus_reply_method_return(call, "b", static_cast<int>(value));
}

}  // namespace

// Each `data` is the bridge. sd-bus has checked the types of the arguments, and Find that the
// object exists and has the interface.
struct AtspiBridge::Handlers {
  static AtspiBridge& Bridge(void* data) { return *static_cast<AtspiBridge*>(data); }

  // Finds the object of a call or a property.
  static Target Of(void* data, const char* path) {
    return Bridge(data).Resolve(path).value_or(Target{});
  }
  static Target Of(void* data, sd_bus_message* call) {
    return Of(data, sd_bus_message_get_path(call));
  }

  static int Find(sd_bus* /*bus*/, const char* path, const char* interface, void* data,
                  void** found, sd_bus_error* /*error*/) {
    const std::optional<Target> target = Bridge(data).Resolve(path);
    if (!target) {
      return 0;
    }
    *found = data;
    const std::string_view wanted = interface;
    if (target->window == nullptr) {
      return static_cast<int>(wanted == kAtspiAccessible || wanted == kApplication);
    }
    const auto has = target->window->tree->interfaces(target->node);
    return static_cast<int>(std::ranges::contains(has, wanted));
  }

  // Appends a reference to a node of `window`, or to the application if that is null.
  static int AppendReference(AtspiBridge& bridge, sd_bus_message* message, const Window* window,
                             size_t node) {
    const char* name = nullptr;
    if (const int result = sd_bus_get_unique_name(bridge.bus_->get(), &name); result < 0) {
      return result;
    }
    const std::string path =
      window == nullptr ? kRootPath : PathOf(window->number, window->tree->nodes()[node].id);
    return sd_bus_message_append(message, "(so)", name, path.c_str());
  }

  // Replies with a reference, or with one to nothing without a node.
  static int ReplyReference(AtspiBridge& bridge, sd_bus_message* call, const Window* window,
                            std::optional<size_t> node) {
    if (!node) {
      return sd_bus_reply_method_return(call, "(so)", "", kNullPath);
    }
    return Reply(
      call, [&](sd_bus_message* reply) { return AppendReference(bridge, reply, window, *node); });
  }

  // Replies with what `append` appends.
  template <typename Append>
  static int Reply(sd_bus_message* call, const Append& append) {
    sd_bus_message* made = nullptr;
    int result = sd_bus_message_new_method_return(call, &made);
    if (result < 0) {
      return result;
    }
    const std::unique_ptr<sd_bus_message, UnrefMessage> reply(made);
    result = append(made);
    return result < 0 ? result : sd_bus_message_send(made);
  }

  // Replies with an array of what `append` appends.
  template <typename Append>
  static int ReplyArray(sd_bus_message* call, const char* type, const Append& append) {
    return Reply(call, [&](sd_bus_message* reply) {
      int result = sd_bus_message_open_container(reply, SD_BUS_TYPE_ARRAY, type);
      if (result >= 0) {
        result = append(reply);
      }
      return result < 0 ? result : sd_bus_message_close_container(reply);
    });
  }

  // org.a11y.atspi.Accessible

  static int GetVersion(sd_bus* /*bus*/, const char* /*path*/, const char* /*interface*/,
                        const char* /*property*/, sd_bus_message* reply, void* /*data*/,
                        sd_bus_error* /*error*/) {
    return sd_bus_message_append(reply, "u", 1);
  }

  static int GetText(sd_bus* /*bus*/, const char* path, const char* /*interface*/,
                     const char* property, sd_bus_message* reply, void* data,
                     sd_bus_error* /*error*/) {
    const Target target = Of(data, path);
    const std::string_view wanted = property;
    std::string text;
    if (wanted == "Locale") {
      const char* locale = std::setlocale(LC_MESSAGES, nullptr);
      text = locale != nullptr ? locale : "";
    } else if (target.window == nullptr) {
      text = wanted == "Name" ? Bridge(data).name() : "";
    } else if (wanted == "Name") {
      text = target.window->tree->nodes()[target.node].name;
    } else if (wanted == "Description") {
      text = target.window->tree->nodes()[target.node].description;
    }
    return sd_bus_message_append(reply, "s", text.c_str());
  }

  static int GetParent(sd_bus* /*bus*/, const char* path, const char* /*interface*/,
                       const char* /*property*/, sd_bus_message* reply, void* data,
                       sd_bus_error* /*error*/) {
    AtspiBridge& bridge = Bridge(data);
    const Target target = Of(data, path);
    if (target.window == nullptr) {
      const bool known = !bridge.desktop_path_.empty();
      return sd_bus_message_append(reply, "(so)", bridge.desktop_name_.c_str(),
                                   known ? bridge.desktop_path_.c_str() : kNullPath);
    }
    if (target.node == 0) {
      return AppendReference(bridge, reply, nullptr, 0);
    }
    return AppendReference(bridge, reply, target.window,
                           target.window->tree->nodes()[target.node].parent);
  }

  // The application has the windows that were read, which come before the others: nobody has heard
  // of the rest yet.
  static size_t CountChildren(const AtspiBridge& bridge, const Target& target) {
    return target.window == nullptr
             ? static_cast<size_t>(std::ranges::count_if(
                 bridge.windows_, [](const Window& window) { return window.tree.has_value(); }))
             : target.window->tree->children(target.node).size();
  }

  static int GetChildCount(sd_bus* /*bus*/, const char* path, const char* /*interface*/,
                           const char* /*property*/, sd_bus_message* reply, void* data,
                           sd_bus_error* /*error*/) {
    return sd_bus_message_append(reply, "i",
                                 static_cast<int32_t>(CountChildren(Bridge(data), Of(data, path))));
  }

  static int AppendChild(AtspiBridge& bridge, sd_bus_message* message, const Target& target,
                         size_t index) {
    return target.window == nullptr
             ? AppendReference(bridge, message, &bridge.windows_[index], 0)
             : AppendReference(bridge, message, target.window,
                               target.window->tree->children(target.node)[index]);
  }

  // Reads the index of a child of `target`. Empty if there is no such child.
  static std::optional<size_t> ReadIndex(sd_bus_message* call, size_t count) {
    int32_t index = 0;
    if (sd_bus_message_read(call, "i", &index) <= 0 || index < 0 ||
        std::cmp_greater_equal(index, count)) {
      return std::nullopt;
    }
    return static_cast<size_t>(index);
  }

  static int GetChildAtIndex(sd_bus_message* call, void* data, sd_bus_error* error) {
    AtspiBridge& bridge = Bridge(data);
    const Target target = Of(data, call);
    const std::optional<size_t> index = ReadIndex(call, CountChildren(bridge, target));
    if (!index) {
      return Fail(error, "there is no such child");
    }
    return Reply(call,
                 [&](sd_bus_message* reply) { return AppendChild(bridge, reply, target, *index); });
  }

  static int GetChildren(sd_bus_message* call, void* data, sd_bus_error* error) {
    AtspiBridge& bridge = Bridge(data);
    const Target target = Of(data, call);
    const size_t count = CountChildren(bridge, target);
    if (count > kMaxChildren) {
      return Fail(error, "there are too many children");
    }
    return ReplyArray(call, "(so)", [&](sd_bus_message* reply) {
      int result = 0;
      for (size_t i = 0; i < count && result >= 0; ++i) {
        result = AppendChild(bridge, reply, target, i);
      }
      return result;
    });
  }

  static int GetIndexInParent(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    const Target target = Of(data, call);
    int64_t index = -1;
    if (target.window != nullptr) {
      index = target.node == 0
                ? target.window - Bridge(data).windows_.data()
                : static_cast<int64_t>(target.window->tree->index_in_parent(target.node));
    }
    return sd_bus_reply_method_return(call, "i", static_cast<int32_t>(index));
  }

  static int GetRelationSet(sd_bus_message* call, void* /*data*/, sd_bus_error* /*error*/) {
    return sd_bus_reply_method_return(call, "a(ua(so))", 0);
  }

  static AtspiRole RoleOf(const Target& target) {
    return target.window == nullptr ? AtspiRole{kApplicationRole, "application"}
                                    : target.window->tree->role(target.node);
  }

  static int GetRole(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    return sd_bus_reply_method_return(call, "u", RoleOf(Of(data, call)).number);
  }

  static int GetRoleName(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    return sd_bus_reply_method_return(call, "s", RoleOf(Of(data, call)).name);
  }

  static int GetState(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    const Target target = Of(data, call);
    const uint64_t states = target.window == nullptr ? 0 : target.window->tree->states(target.node);
    return sd_bus_reply_method_return(call, "au", 2, static_cast<uint32_t>(states),
                                      static_cast<uint32_t>(states >> 32U));
  }

  static int GetAttributes(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    const Target target = Of(data, call);
    return ReplyArray(call, "{ss}", [&](sd_bus_message* reply) {
      int result = sd_bus_message_append(reply, "{ss}", "toolkit", "mimikit");
      if (target.window == nullptr) {
        return result;
      }
      // The names that ARIA gives them, which screen readers know.
      const AccessibleNode& node = target.window->tree->nodes()[target.node];
      if (result >= 0 && node.index >= 0) {
        result =
          sd_bus_message_append(reply, "{ss}", "posinset", std::to_string(node.index + 1).c_str());
      }
      if (result >= 0 && node.count >= 0) {
        result =
          sd_bus_message_append(reply, "{ss}", "setsize", std::to_string(node.count).c_str());
      }
      return result;
    });
  }

  static int GetApplication(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    return ReplyReference(Bridge(data), call, nullptr, 0);
  }

  static int GetInterfaces(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    const Target target = Of(data, call);
    const std::vector<const char*> names = target.window == nullptr
                                             ? std::vector{kAtspiAccessible, kApplication}
                                             : target.window->tree->interfaces(target.node);
    return ReplyArray(call, "s", [&](sd_bus_message* reply) {
      int result = 0;
      for (const char* name : names) {
        result = result < 0 ? result : sd_bus_message_append(reply, "s", name);
      }
      return result;
    });
  }

  // org.a11y.atspi.Application

  static int GetToolkit(sd_bus* /*bus*/, const char* /*path*/, const char* /*interface*/,
                        const char* property, sd_bus_message* reply, void* /*data*/,
                        sd_bus_error* /*error*/) {
    const std::string_view wanted = property;
    const char* text = MIMIKIT_VERSION;
    if (wanted == "ToolkitName") {
      text = "mimikit";
    } else if (wanted == "AtspiVersion") {
      text = "2.1";  // As the interface demands.
    }
    return sd_bus_message_append(reply, "s", text);
  }

  static int GetId(sd_bus* /*bus*/, const char* /*path*/, const char* /*interface*/,
                   const char* /*property*/, sd_bus_message* reply, void* data,
                   sd_bus_error* /*error*/) {
    return sd_bus_message_append(reply, "i", Bridge(data).app_id_);
  }

  static int SetId(sd_bus* /*bus*/, const char* /*path*/, const char* /*interface*/,
                   const char* /*property*/, sd_bus_message* value, void* data,
                   sd_bus_error* /*error*/) {
    return sd_bus_message_read(value, "i", &Bridge(data).app_id_);
  }

  // Clients then stay on this bus.
  static int GetApplicationBusAddress(sd_bus_message* call, void* /*data*/,
                                      sd_bus_error* /*error*/) {
    return sd_bus_reply_method_return(call, "s", "");
  }

  // org.a11y.atspi.Component

  static Rect BoundsOf(const Target& target) {
    return target.window->tree->nodes()[target.node].bounds;
  }

  // Reads an AtspiCoordType, and returns where its origin is in the window. Empty for one that does
  // not exist.
  static std::optional<Point> ReadOrigin(sd_bus_message* call, const Target& target) {
    uint32_t type = 0;
    if (sd_bus_message_read(call, "u", &type) <= 0 || type > kOfParent) {
      return std::nullopt;
    }
    if (type < kOfParent || target.node == 0) {
      return Point{};
    }
    const std::vector<AccessibleNode>& nodes = target.window->tree->nodes();
    const Rect& parent = nodes[nodes[target.node].parent].bounds;
    return Point{parent.x, parent.y};
  }

  // Reads a point, in the coordinates that its type says, and returns where it is in the window.
  static std::optional<Point> ReadPoint(sd_bus_message* call, const Target& target) {
    int32_t x = 0;
    int32_t y = 0;
    if (sd_bus_message_read(call, "ii", &x, &y) <= 0) {
      return std::nullopt;
    }
    const std::optional<Point> origin = ReadOrigin(call, target);
    if (!origin) {
      return std::nullopt;
    }
    return Point{static_cast<float>(x) + origin->x, static_cast<float>(y) + origin->y};
  }

  static int ContainsPoint(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<Point> point = ReadPoint(call, target);
    return point ? ReplyBool(call, Contains(BoundsOf(target), *point))
                 : Fail(error, "there is no such coordinate type");
  }

  static int GetAccessibleAtPoint(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<Point> point = ReadPoint(call, target);
    return point ? ReplyReference(Bridge(data), call, target.window,
                                  target.window->tree->NodeAt(target.node, *point))
                 : Fail(error, "there is no such coordinate type");
  }

  static int GetExtents(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<Point> origin = ReadOrigin(call, target);
    const Rect bounds = BoundsOf(target);
    return origin ? sd_bus_reply_method_return(call, "(iiii)", ToInt(bounds.x - origin->x),
                                               ToInt(bounds.y - origin->y), ToInt(bounds.width),
                                               ToInt(bounds.height))
                  : Fail(error, "there is no such coordinate type");
  }

  static int GetPosition(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<Point> origin = ReadOrigin(call, target);
    const Rect bounds = BoundsOf(target);
    return origin ? sd_bus_reply_method_return(call, "ii", ToInt(bounds.x - origin->x),
                                               ToInt(bounds.y - origin->y))
                  : Fail(error, "there is no such coordinate type");
  }

  static int GetSize(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    const Rect bounds = BoundsOf(Of(data, call));
    return sd_bus_reply_method_return(call, "ii", ToInt(bounds.width), ToInt(bounds.height));
  }

  static int GetLayer(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    // Of AtspiComponentLayer.
    constexpr uint32_t kWidget = 3;
    constexpr uint32_t kPopup = 5;
    constexpr uint32_t kWindow = 7;
    const Target target = Of(data, call);
    const uint32_t top = target.window->popup ? kPopup : kWindow;
    return sd_bus_reply_method_return(call, "u", target.node == 0 ? top : kWidget);
  }

  static int GetMdiZOrder(sd_bus_message* call, void* /*data*/, sd_bus_error* /*error*/) {
    return sd_bus_reply_method_return(call, "n", -1);
  }

  static int GetAlpha(sd_bus_message* call, void* /*data*/, sd_bus_error* /*error*/) {
    return sd_bus_reply_method_return(call, "d", 1.0);
  }

  static int GrabFocus(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    return ReplyBool(
      call, Bridge(data).Perform(Of(data, call), {.kind = AccessibleAction::Kind::kFocus}));
  }

  static int ScrollTo(sd_bus_message* call, void* data, sd_bus_error* error) {
    constexpr uint32_t kLastType = 6;  // ATSPI_SCROLL_ANYWHERE. The others are only wishes.
    uint32_t type = 0;
    if (sd_bus_message_read(call, "u", &type) <= 0 || type > kLastType) {
      return Fail(error, "there is no such scroll type");
    }
    return ReplyBool(
      call, Bridge(data).Perform(Of(data, call), {.kind = AccessibleAction::Kind::kScrollTo}));
  }

  // For what mimikit cannot do.
  static int Refuse(sd_bus_message* call, void* /*data*/, sd_bus_error* /*error*/) {
    return ReplyBool(call, false);
  }

  // org.a11y.atspi.Action

  static std::vector<AtspiAction> ActionsOf(const Target& target) {
    return target.window->tree->actions(target.node);
  }

  static int CountActions(sd_bus* /*bus*/, const char* path, const char* /*interface*/,
                          const char* /*property*/, sd_bus_message* reply, void* data,
                          sd_bus_error* /*error*/) {
    return sd_bus_message_append(reply, "i",
                                 static_cast<int32_t>(ActionsOf(Of(data, path)).size()));
  }

  // Reads the index of an action. Empty if there is no such one.
  static std::optional<AtspiAction> ReadAction(sd_bus_message* call, void* data) {
    const std::vector<AtspiAction> actions = ActionsOf(Of(data, call));
    const std::optional<size_t> index = ReadIndex(call, actions.size());
    return index ? std::optional(actions[*index]) : std::nullopt;
  }

  static int GetActionName(sd_bus_message* call, void* data, sd_bus_error* error) {
    const std::optional<AtspiAction> action = ReadAction(call, data);
    return action ? sd_bus_reply_method_return(call, "s", action->name)
                  : Fail(error, "there is no such action");
  }

  static int GetActionDetail(sd_bus_message* call, void* data, sd_bus_error* error) {
    return ReadAction(call, data) ? sd_bus_reply_method_return(call, "s", "")
                                  : Fail(error, "there is no such action");
  }

  static int GetActions(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    return ReplyArray(call, "(sss)", [&](sd_bus_message* reply) {
      int result = 0;
      for (const AtspiAction& action : ActionsOf(Of(data, call))) {
        result = result < 0 ? result : sd_bus_message_append(reply, "(sss)", action.name, "", "");
      }
      return result;
    });
  }

  static int DoAction(sd_bus_message* call, void* data, sd_bus_error* error) {
    const std::optional<AtspiAction> action = ReadAction(call, data);
    return action ? ReplyBool(call, Bridge(data).Perform(Of(data, call), {.kind = action->kind}))
                  : Fail(error, "there is no such action");
  }

  // org.a11y.atspi.Value

  static int GetValue(sd_bus* /*bus*/, const char* path, const char* /*interface*/,
                      const char* property, sd_bus_message* reply, void* data,
                      sd_bus_error* /*error*/) {
    const Target target = Of(data, path);
    const AccessibleValue value =
      target.window->tree->nodes()[target.node].value.value_or(AccessibleValue{});
    const std::string_view wanted = property;
    double number = value.now;
    if (wanted == "MinimumValue") {
      number = value.min;
    } else if (wanted == "MaximumValue") {
      number = value.max;
    } else if (wanted == "MinimumIncrement") {
      number = value.step;
    }
    return sd_bus_message_append(reply, "d", number);
  }

  static int SetValue(sd_bus* /*bus*/, const char* path, const char* /*interface*/,
                      const char* /*property*/, sd_bus_message* value, void* data,
                      sd_bus_error* error) {
    double number = 0;
    if (sd_bus_message_read(value, "d", &number) <= 0 || !std::isfinite(number)) {
      return Fail(error, "this is no value");
    }
    if (!Bridge(data).Perform(Of(data, path),
                              {.kind = AccessibleAction::Kind::kSetValue, .value = number})) {
      return sd_bus_error_set(error, SD_BUS_ERROR_FAILED, "the value cannot be set now");
    }
    return 0;
  }

  // org.a11y.atspi.Selection

  static int CountSelected(sd_bus* /*bus*/, const char* path, const char* /*interface*/,
                           const char* /*property*/, sd_bus_message* reply, void* data,
                           sd_bus_error* /*error*/) {
    const Target target = Of(data, path);
    const size_t count = target.window->tree->SelectedChildren(target.node).size();
    return sd_bus_message_append(reply, "i", static_cast<int32_t>(count));
  }

  static int GetSelectedChild(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    const Target target = Of(data, call);
    const std::vector<size_t> selected = target.window->tree->SelectedChildren(target.node);
    const std::optional<size_t> index = ReadIndex(call, selected.size());
    // The interface demands a reference to nothing rather than an error.
    return ReplyReference(Bridge(data), call, target.window,
                          index ? std::optional(selected[*index]) : std::nullopt);
  }

  // Reads the index of a child and returns the child.
  static std::optional<Target> ReadChild(sd_bus_message* call, void* data) {
    const Target target = Of(data, call);
    const std::span<const size_t> children = target.window->tree->children(target.node);
    const std::optional<size_t> index = ReadIndex(call, children.size());
    if (!index) {
      return std::nullopt;
    }
    return Target{.window = target.window, .node = children[*index]};
  }

  static int SelectChild(sd_bus_message* call, void* data, sd_bus_error* error) {
    const std::optional<Target> child = ReadChild(call, data);
    return child ? ReplyBool(
                     call, Bridge(data).Perform(*child, {.kind = AccessibleAction::Kind::kSelect}))
                 : Fail(error, "there is no such child");
  }

  static int IsChildSelected(sd_bus_message* call, void* data, sd_bus_error* error) {
    const std::optional<Target> child = ReadChild(call, data);
    return child ? ReplyBool(call, child->window->tree->selected(child->node))
                 : Fail(error, "there is no such child");
  }

  static int DeselectSelectedChild(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::vector<size_t> selected = target.window->tree->SelectedChildren(target.node);
    const std::optional<size_t> index = ReadIndex(call, selected.size());
    return index ? ReplyBool(
                     call, Bridge(data).Perform({.window = target.window, .node = selected[*index]},
                                                {.kind = AccessibleAction::Kind::kDeselect}))
                 : Fail(error, "there is no such child");
  }

  static int DeselectChild(sd_bus_message* call, void* data, sd_bus_error* error) {
    const std::optional<Target> child = ReadChild(call, data);
    return child ? ReplyBool(call, Bridge(data).Perform(
                                     *child, {.kind = AccessibleAction::Kind::kDeselect}))
                 : Fail(error, "there is no such child");
  }

  static int SelectAll(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    return ReplyBool(
      call, Bridge(data).Perform(Of(data, call), {.kind = AccessibleAction::Kind::kSelectAll}));
  }

  static int ClearSelection(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    return ReplyBool(call, Bridge(data).Perform(Of(data, call),
                                                {.kind = AccessibleAction::Kind::kClearSelection}));
  }

  // org.a11y.atspi.Text and EditableText. All of it is about the text as it is now, which may be
  // newer than the tree, so that no offset is wrong when it comes to the source.

  static AccessibleId IdOf(const Target& target) {
    return target.window->tree->nodes()[target.node].id;
  }

  // Returns the text of a node, empty if it is gone by now.
  static AccessibleText TextOf(const Target& target) {
    AccessibleText content =
      target.window->source->GetAccessibleText(IdOf(target)).value_or(AccessibleText{});
    for (size_t* offset : {&content.selection.cursor, &content.selection.anchor}) {
      *offset = FloorCodePoint(content.text, std::min(*offset, content.text.size()));
    }
    return content;
  }

  static int32_t CharacterAt(std::string_view text, size_t offset) {
    return static_cast<int32_t>(CountCharacters(text.substr(0, offset)));
  }

  // Reads the character of a call and returns its offset. Empty if there is no such character.
  static std::optional<size_t> ReadOffset(sd_bus_message* call, std::string_view text) {
    int32_t character = 0;
    return sd_bus_message_read(call, "i", &character) > 0 ? OffsetOfCharacter(text, character)
                                                          : std::nullopt;
  }

  // Reads two characters. -1 as the second is the end of the text, and so is what is past it, as
  // the text may have become shorter meanwhile. Empty if they are negative or in the wrong order.
  static std::optional<TextRange> ReadRange(sd_bus_message* call, std::string_view text) {
    int32_t begin = 0;
    int32_t end = 0;
    if (sd_bus_message_read(call, "ii", &begin, &end) <= 0 || begin < 0 || end < -1 ||
        (end >= 0 && end < begin)) {
      return std::nullopt;
    }
    return TextRange{.begin = OffsetOfCharacter(text, begin).value_or(text.size()),
                     .end = OffsetOfCharacter(text, end).value_or(text.size())};
  }

  static std::string CutOut(std::string_view text, TextRange range) {
    std::string piece(text.substr(range.begin, range.end - range.begin));
    MakeValid(piece);
    return piece;
  }

  static int NoSuchText(sd_bus_error* error) { return Fail(error, "there is no such text"); }

  static int CountText(sd_bus* /*bus*/, const char* path, const char* /*interface*/,
                       const char* /*property*/, sd_bus_message* reply, void* data,
                       sd_bus_error* /*error*/) {
    const AccessibleText content = TextOf(Of(data, path));
    return sd_bus_message_append(reply, "i", CharacterAt(content.text, content.text.size()));
  }

  static int GetCaret(sd_bus* /*bus*/, const char* path, const char* /*interface*/,
                      const char* /*property*/, sd_bus_message* reply, void* data,
                      sd_bus_error* /*error*/) {
    const AccessibleText content = TextOf(Of(data, path));
    return sd_bus_message_append(reply, "i", CharacterAt(content.text, content.selection.cursor));
  }

  static int GetSubstring(sd_bus_message* call, void* data, sd_bus_error* error) {
    const std::string text = TextOf(Of(data, call)).text;
    const std::optional<TextRange> range = ReadRange(call, text);
    return range ? sd_bus_reply_method_return(call, "s", CutOut(text, *range).c_str())
                 : NoSuchText(error);
  }

  static int GetCharacter(sd_bus_message* call, void* data, sd_bus_error* error) {
    const std::string text = TextOf(Of(data, call)).text;
    const std::optional<size_t> offset = ReadOffset(call, text);
    if (!offset) {
      return NoSuchText(error);
    }
    const DecodedText decoded = DecodeUtf8(std::string_view(text).substr(*offset, 4));
    const char32_t code_point = decoded.code_points.empty() ? 0 : decoded.code_points[0];
    return sd_bus_reply_method_return(call, "i", static_cast<int32_t>(code_point));
  }

  // org.a11y.atspi.Hypertext, of a text, and Hyperlink, of a link in one.

  static std::vector<size_t> LinksOf(const Target& target) {
    return target.window->tree->Links(target.node);
  }

  static int CountLinks(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    return sd_bus_reply_method_return(call, "i",
                                      static_cast<int32_t>(LinksOf(Of(data, call)).size()));
  }

  static int GetLink(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::vector<size_t> links = LinksOf(target);
    const std::optional<size_t> index = ReadIndex(call, links.size());
    return index ? ReplyReference(Bridge(data), call, target.window, links[*index])
                 : Fail(error, "there is no such link");
  }

  // Replies with the index of the link that a character is in, or -1.
  static int GetLinkIndex(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<size_t> offset = ReadOffset(call, TextOf(target).text);
    if (!offset) {
      return NoSuchText(error);
    }
    const std::vector<size_t> links = LinksOf(target);
    const auto found = std::ranges::find_if(links, [&](size_t link) {
      const TextRange range = target.window->tree->nodes()[link].link->range;
      return range.begin <= *offset && *offset < range.end;
    });
    return sd_bus_reply_method_return(
      call, "i", found == links.end() ? -1 : static_cast<int32_t>(found - links.begin()));
  }

  static AccessibleLink LinkOf(const Target& target) {
    return target.window->tree->nodes()[target.node].link.value_or(AccessibleLink{});
  }

  static int CountAnchors(sd_bus* /*bus*/, const char* /*path*/, const char* /*interface*/,
                          const char* /*property*/, sd_bus_message* reply, void* /*data*/,
                          sd_bus_error* /*error*/) {
    return sd_bus_message_append(reply, "n", 1);
  }

  static int GetLinkEnd(sd_bus* /*bus*/, const char* path, const char* /*interface*/,
                        const char* property, sd_bus_message* reply, void* data,
                        sd_bus_error* /*error*/) {
    const Target target = Of(data, path);
    const TextRange range = LinkOf(target).range;
    const std::string text =
      TextOf({.window = target.window, .node = target.window->tree->nodes()[target.node].parent})
        .text;
    const size_t offset = std::string_view(property) == "StartIndex" ? range.begin : range.end;
    return sd_bus_message_append(reply, "i", CharacterAt(text, std::min(offset, text.size())));
  }

  // The only anchor of a link is itself.
  static int GetAnchor(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    return ReadIndex(call, 1) ? ReplyReference(Bridge(data), call, target.window, target.node)
                              : Fail(error, "there is no such anchor");
  }

  static int GetUri(sd_bus_message* call, void* data, sd_bus_error* error) {
    return ReadIndex(call, 1)
             ? sd_bus_reply_method_return(call, "s", LinkOf(Of(data, call)).target.c_str())
             : Fail(error, "there is no such anchor");
  }

  static int IsValid(sd_bus_message* call, void* /*data*/, sd_bus_error* /*error*/) {
    return ReplyBool(call, true);
  }

  static TextRange PieceOf(const Target& target, std::string_view text, size_t offset,
                           AtspiGranularity granularity) {
    if (granularity != AtspiGranularity::kLine) {
      return PieceAt(text, offset, granularity);
    }
    const TextRange line = target.window->source->GetAccessibleLine(IdOf(target), offset);
    const bool good = line.begin <= offset && offset <= line.end && line.end <= text.size();
    return good ? line : TextRange{.begin = offset, .end = offset};
  }

  static int ReplyPiece(sd_bus_message* call, std::string_view text, TextRange piece) {
    return sd_bus_reply_method_return(call, "sii", CutOut(text, piece).c_str(),
                                      CharacterAt(text, piece.begin), CharacterAt(text, piece.end));
  }

  static int GetStringAtOffset(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::string text = TextOf(target).text;
    const std::optional<size_t> offset = ReadOffset(call, text);
    uint32_t granularity = 0;
    if (!offset || sd_bus_message_read(call, "u", &granularity) <= 0 ||
        granularity > static_cast<uint32_t>(AtspiGranularity::kParagraph)) {
      return NoSuchText(error);
    }
    return ReplyPiece(call, text,
                      PieceOf(target, text, *offset, static_cast<AtspiGranularity>(granularity)));
  }

  // The deprecated GetTextBeforeOffset, GetTextAtOffset and GetTextAfterOffset, which Orca does not
  // use. They take an AtspiTextBoundaryType, which tells whether a piece begins at a start or at an
  // end. Here it always begins at a start.
  static int GetTextNearOffset(sd_bus_message* call, void* data, sd_bus_error* error) {
    constexpr std::array kGranularities{
      AtspiGranularity::kCharacter, AtspiGranularity::kWord,     AtspiGranularity::kWord,
      AtspiGranularity::kSentence,  AtspiGranularity::kSentence, AtspiGranularity::kLine,
      AtspiGranularity::kLine,
    };
    const Target target = Of(data, call);
    const std::string text = TextOf(target).text;
    const std::optional<size_t> offset = ReadOffset(call, text);
    uint32_t type = 0;
    if (!offset || sd_bus_message_read(call, "u", &type) <= 0 || type >= kGranularities.size()) {
      return NoSuchText(error);
    }
    TextRange piece = PieceOf(target, text, *offset, kGranularities[type]);
    const std::string_view method = sd_bus_message_get_member(call);
    if (method == "GetTextAfterOffset") {
      // At the end, there is no other one. PieceOf would give the last again.
      piece = piece.end == text.size() ? TextRange{.begin = piece.end, .end = piece.end}
                                       : PieceOf(target, text, piece.end, kGranularities[type]);
    } else if (method == "GetTextBeforeOffset") {
      piece = piece.begin == 0 ? TextRange{}
                               : PieceOf(target, text, FloorCodePoint(text, piece.begin - 1),
                                         kGranularities[type]);
    }
    return ReplyPiece(call, text, piece);
  }

  // Nothing is told of colors and fonts: the whole text is one run without attributes.
  static int GetTextAttributes(sd_bus_message* call, void* data, sd_bus_error* error) {
    const std::string text = TextOf(Of(data, call)).text;
    return ReadOffset(call, text)
             ? sd_bus_reply_method_return(call, "a{ss}ii", 0, 0, CharacterAt(text, text.size()))
             : NoSuchText(error);
  }

  static int GetDefaultTextAttributes(sd_bus_message* call, void* /*data*/,
                                      sd_bus_error* /*error*/) {
    return sd_bus_reply_method_return(call, "a{ss}", 0);
  }

  static int GetTextAttribute(sd_bus_message* call, void* /*data*/, sd_bus_error* /*error*/) {
    return sd_bus_reply_method_return(call, "s", "");
  }

  // Replies with the place of `range`, relative to what the call says next.
  static int ReplyTextBounds(sd_bus_message* call, const Target& target, TextRange range,
                             sd_bus_error* error) {
    const std::optional<Point> origin = ReadOrigin(call, target);
    if (!origin) {
      return Fail(error, "there is no such coordinate type");
    }
    const Rect bounds = target.window->source->GetAccessibleTextBounds(IdOf(target), range);
    if (bounds == Rect{}) {
      return sd_bus_reply_method_return(call, "iiii", 0, 0, 0, 0);
    }
    return sd_bus_reply_method_return(call, "iiii", ToInt(bounds.x - origin->x),
                                      ToInt(bounds.y - origin->y), ToInt(bounds.width),
                                      ToInt(bounds.height));
  }

  static int GetCharacterExtents(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::string text = TextOf(target).text;
    const std::optional<size_t> offset = ReadOffset(call, text);
    return offset ? ReplyTextBounds(call, target,
                                    PieceAt(text, *offset, AtspiGranularity::kCharacter), error)
                  : NoSuchText(error);
  }

  static int GetRangeExtents(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<TextRange> range = ReadRange(call, TextOf(target).text);
    return range ? ReplyTextBounds(call, target, *range, error) : NoSuchText(error);
  }

  static int GetOffsetAtPoint(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<Point> point = ReadPoint(call, target);
    if (!point) {
      return Fail(error, "there is no such coordinate type");
    }
    const std::optional<size_t> offset =
      target.window->source->GetAccessibleOffsetAt(IdOf(target), *point);
    return sd_bus_reply_method_return(call, "i",
                                      offset ? CharacterAt(TextOf(target).text, *offset) : -1);
  }

  // Nobody is known to ask for them.
  static int GetBoundedRanges(sd_bus_message* call, void* /*data*/, sd_bus_error* /*error*/) {
    return sd_bus_reply_method_return(call, "a(iisv)", 0);
  }

  static TextRange SelectedIn(const AccessibleText& content) {
    const auto [begin, end] = std::minmax(content.selection.cursor, content.selection.anchor);
    return {.begin = begin, .end = end};
  }

  // Reads the number of a selection, of which there is one or none, and returns that.
  static std::optional<TextRange> ReadSelection(sd_bus_message* call,
                                                const AccessibleText& content) {
    const TextRange selected = SelectedIn(content);
    return ReadIndex(call, selected.begin != selected.end ? 1 : 0) ? std::optional(selected)
                                                                   : std::nullopt;
  }

  static int CountSelections(sd_bus_message* call, void* data, sd_bus_error* /*error*/) {
    const TextRange selected = SelectedIn(TextOf(Of(data, call)));
    return sd_bus_reply_method_return(call, "i", selected.begin != selected.end ? 1 : 0);
  }

  static int GetSelection(sd_bus_message* call, void* data, sd_bus_error* error) {
    const AccessibleText content = TextOf(Of(data, call));
    const std::optional<TextRange> selected = ReadSelection(call, content);
    return selected
             ? sd_bus_reply_method_return(call, "ii", CharacterAt(content.text, selected->begin),
                                          CharacterAt(content.text, selected->end))
             : Fail(error, "there is no such selection");
  }

  static int Select(sd_bus_message* call, void* data, const Target& target, size_t anchor,
                    size_t cursor) {
    return ReplyBool(
      call, Bridge(data).Perform(target, {.kind = AccessibleAction::Kind::kSetSelection,
                                          .selection = {.cursor = cursor, .anchor = anchor}}));
  }

  static int SetCaret(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<size_t> offset = ReadOffset(call, TextOf(target).text);
    return offset ? Select(call, data, target, *offset, *offset) : NoSuchText(error);
  }

  static int AddSelection(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const AccessibleText content = TextOf(target);
    const std::optional<TextRange> range = ReadRange(call, content.text);
    if (!range) {
      return NoSuchText(error);
    }
    const TextRange selected = SelectedIn(content);
    return selected.begin == selected.end ? Select(call, data, target, range->begin, range->end)
                                          : ReplyBool(call, false);
  }

  static int RemoveSelection(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const AccessibleText content = TextOf(target);
    const size_t cursor = content.selection.cursor;
    return ReadSelection(call, content) ? Select(call, data, target, cursor, cursor)
                                        : Fail(error, "there is no such selection");
  }

  static int SetSelection(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const AccessibleText content = TextOf(target);
    if (!ReadSelection(call, content)) {
      return Fail(error, "there is no such selection");
    }
    const std::optional<TextRange> range = ReadRange(call, content.text);
    return range ? Select(call, data, target, range->begin, range->end) : NoSuchText(error);
  }

  // Shows the node, but does not scroll in it.
  static int ScrollSubstringTo(sd_bus_message* call, void* data, sd_bus_error* error) {
    return ReadRange(call, TextOf(Of(data, call)).text) ? ScrollTo(call, data, error)
                                                        : NoSuchText(error);
  }

  static int Replace(sd_bus_message* call, void* data, const Target& target, TextRange range,
                     std::string text) {
    return ReplyBool(call,
                     Bridge(data).Perform(target, {.kind = AccessibleAction::Kind::kReplaceText,
                                                   .range = range,
                                                   .text = std::move(text)}));
  }

  static int SetText(sd_bus_message* call, void* data, sd_bus_error* error) {
    const char* text = nullptr;
    if (sd_bus_message_read(call, "s", &text) <= 0) {
      return NoSuchText(error);
    }
    return ReplyBool(
      call, Bridge(data).Perform(Of(data, call),
                                 {.kind = AccessibleAction::Kind::kSetText, .text = text}));
  }

  static int InsertText(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<size_t> offset = ReadOffset(call, TextOf(target).text);
    const char* added = nullptr;
    int32_t length = 0;  // In bytes, unlike all else. Negative for the whole text.
    if (!offset || sd_bus_message_read(call, "si", &added, &length) <= 0) {
      return NoSuchText(error);
    }
    std::string_view text = added;
    if (length >= 0) {
      text = text.substr(0, FloorCodePoint(text, static_cast<size_t>(length)));
    }
    return Replace(call, data, target, {.begin = *offset, .end = *offset}, std::string(text));
  }

  static int DeleteText(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<TextRange> range = ReadRange(call, TextOf(target).text);
    return range ? Replace(call, data, target, *range, "") : NoSuchText(error);
  }

  // The window system may still refuse an app that the user is not using.
  static int CopyText(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<TextRange> range = ReadRange(call, TextOf(target).text);
    if (!range) {
      return NoSuchText(error);
    }
    // It has no answer that tells whether anything was copied.
    Bridge(data).Perform(target, {.kind = AccessibleAction::Kind::kCopyText, .range = *range});
    return sd_bus_reply_method_return(call, "");
  }

  static int CutText(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<TextRange> range = ReadRange(call, TextOf(target).text);
    return range ? ReplyBool(call,
                             Bridge(data).Perform(
                               target, {.kind = AccessibleAction::Kind::kCutText, .range = *range}))
                 : NoSuchText(error);
  }

  static int PasteText(sd_bus_message* call, void* data, sd_bus_error* error) {
    const Target target = Of(data, call);
    const std::optional<size_t> offset = ReadOffset(call, TextOf(target).text);
    return offset ? ReplyBool(call, Bridge(data).Perform(
                                      target, {.kind = AccessibleAction::Kind::kPasteText,
                                               .range = {.begin = *offset, .end = *offset}}))
                  : NoSuchText(error);
  }

  // Clients ask every application for its cache, and do without one after this error only: another
  // one makes libatspi print a warning.
  static int RefuseCache(sd_bus_message* call, void* /*data*/, sd_bus_error* error) {
    return sd_bus_message_is_method_call(call, nullptr, nullptr) > 0
             ? sd_bus_error_set(error, SD_BUS_ERROR_UNKNOWN_METHOD, "there is no cache")
             : 0;
  }

  static const sd_bus_vtable kAccessibleTable[];
  static const sd_bus_vtable kApplicationTable[];
  static const sd_bus_vtable kComponentTable[];
  static const sd_bus_vtable kActionTable[];
  static const sd_bus_vtable kValueTable[];
  static const sd_bus_vtable kSelectionTable[];
  static const sd_bus_vtable kTextTable[];
  static const sd_bus_vtable kHypertextTable[];
  static const sd_bus_vtable kHyperlinkTable[];
  static const sd_bus_vtable kEditableTextTable[];
};

const sd_bus_vtable AtspiBridge::Handlers::kAccessibleTable[] = {
  SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("version", "u", &GetVersion, 0, 0),
  SD_BUS_PROPERTY("Name", "s", &GetText, 0, 0),
  SD_BUS_PROPERTY("Description", "s", &GetText, 0, 0),
  SD_BUS_PROPERTY("Parent", "(so)", &GetParent, 0, 0),
  SD_BUS_PROPERTY("ChildCount", "i", &GetChildCount, 0, 0),
  SD_BUS_PROPERTY("Locale", "s", &GetText, 0, 0),
  SD_BUS_PROPERTY("AccessibleId", "s", &GetText, 0, 0),
  SD_BUS_PROPERTY("HelpText", "s", &GetText, 0, 0),
  SD_BUS_METHOD("GetChildAtIndex", "i", "(so)", &GetChildAtIndex, 0),
  SD_BUS_METHOD("GetChildren", "", "a(so)", &GetChildren, 0),
  SD_BUS_METHOD("GetIndexInParent", "", "i", &GetIndexInParent, 0),
  SD_BUS_METHOD("GetRelationSet", "", "a(ua(so))", &GetRelationSet, 0),
  SD_BUS_METHOD("GetRole", "", "u", &GetRole, 0),
  SD_BUS_METHOD("GetRoleName", "", "s", &GetRoleName, 0),
  SD_BUS_METHOD("GetLocalizedRoleName", "", "s", &GetRoleName, 0),
  SD_BUS_METHOD("GetState", "", "au", &GetState, 0),
  SD_BUS_METHOD("GetAttributes", "", "a{ss}", &GetAttributes, 0),
  SD_BUS_METHOD("GetApplication", "", "(so)", &GetApplication, 0),
  SD_BUS_METHOD("GetInterfaces", "", "as", &GetInterfaces, 0),
  SD_BUS_VTABLE_END,
};

const sd_bus_vtable AtspiBridge::Handlers::kApplicationTable[] = {
  SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("ToolkitName", "s", &GetToolkit, 0, 0),
  SD_BUS_PROPERTY("Version", "s", &GetToolkit, 0, 0),
  SD_BUS_PROPERTY("ToolkitVersion", "s", &GetToolkit, 0, 0),
  SD_BUS_PROPERTY("AtspiVersion", "s", &GetToolkit, 0, 0),
  SD_BUS_PROPERTY("InterfaceVersion", "u", &GetVersion, 0, 0),
  SD_BUS_WRITABLE_PROPERTY("Id", "i", &GetId, &SetId, 0, 0),
  SD_BUS_METHOD("GetApplicationBusAddress", "", "s", &GetApplicationBusAddress, 0),
  SD_BUS_VTABLE_END,
};

const sd_bus_vtable AtspiBridge::Handlers::kComponentTable[] = {
  SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("version", "u", &GetVersion, 0, 0),
  SD_BUS_METHOD("Contains", "iiu", "b", &ContainsPoint, 0),
  SD_BUS_METHOD("GetAccessibleAtPoint", "iiu", "(so)", &GetAccessibleAtPoint, 0),
  SD_BUS_METHOD("GetExtents", "u", "(iiii)", &GetExtents, 0),
  SD_BUS_METHOD("GetPosition", "u", "ii", &GetPosition, 0),
  SD_BUS_METHOD("GetSize", "", "ii", &GetSize, 0),
  SD_BUS_METHOD("GetLayer", "", "u", &GetLayer, 0),
  SD_BUS_METHOD("GetMDIZOrder", "", "n", &GetMdiZOrder, 0),
  SD_BUS_METHOD("GrabFocus", "", "b", &GrabFocus, 0),
  SD_BUS_METHOD("GetAlpha", "", "d", &GetAlpha, 0),
  SD_BUS_METHOD("SetExtents", "iiiiu", "b", &Refuse, 0),
  SD_BUS_METHOD("SetPosition", "iiu", "b", &Refuse, 0),
  SD_BUS_METHOD("SetSize", "ii", "b", &Refuse, 0),
  SD_BUS_METHOD("ScrollTo", "u", "b", &ScrollTo, 0),
  SD_BUS_METHOD("ScrollToPoint", "uii", "b", &Refuse, 0),
  SD_BUS_VTABLE_END,
};

const sd_bus_vtable AtspiBridge::Handlers::kActionTable[] = {
  SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("version", "u", &GetVersion, 0, 0),
  SD_BUS_PROPERTY("NActions", "i", &CountActions, 0, 0),
  SD_BUS_METHOD("GetDescription", "i", "s", &GetActionDetail, 0),
  SD_BUS_METHOD("GetName", "i", "s", &GetActionName, 0),
  SD_BUS_METHOD("GetLocalizedName", "i", "s", &GetActionName, 0),
  SD_BUS_METHOD("GetKeyBinding", "i", "s", &GetActionDetail, 0),
  SD_BUS_METHOD("GetActions", "", "a(sss)", &GetActions, 0),
  SD_BUS_METHOD("DoAction", "i", "b", &DoAction, 0),
  SD_BUS_VTABLE_END,
};

const sd_bus_vtable AtspiBridge::Handlers::kValueTable[] = {
  SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("version", "u", &GetVersion, 0, 0),
  SD_BUS_PROPERTY("MinimumValue", "d", &GetValue, 0, 0),
  SD_BUS_PROPERTY("MaximumValue", "d", &GetValue, 0, 0),
  SD_BUS_PROPERTY("MinimumIncrement", "d", &GetValue, 0, 0),
  SD_BUS_WRITABLE_PROPERTY("CurrentValue", "d", &GetValue, &SetValue, 0, 0),
  SD_BUS_PROPERTY("Text", "s", &GetText, 0, 0),
  SD_BUS_VTABLE_END,
};

const sd_bus_vtable AtspiBridge::Handlers::kSelectionTable[] = {
  SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("version", "u", &GetVersion, 0, 0),
  SD_BUS_PROPERTY("NSelectedChildren", "i", &CountSelected, 0, 0),
  SD_BUS_METHOD("GetSelectedChild", "i", "(so)", &GetSelectedChild, 0),
  SD_BUS_METHOD("SelectChild", "i", "b", &SelectChild, 0),
  SD_BUS_METHOD("DeselectSelectedChild", "i", "b", &DeselectSelectedChild, 0),
  SD_BUS_METHOD("IsChildSelected", "i", "b", &IsChildSelected, 0),
  SD_BUS_METHOD("SelectAll", "", "b", &SelectAll, 0),
  SD_BUS_METHOD("ClearSelection", "", "b", &ClearSelection, 0),
  SD_BUS_METHOD("DeselectChild", "i", "b", &DeselectChild, 0),
  SD_BUS_VTABLE_END,
};

const sd_bus_vtable AtspiBridge::Handlers::kTextTable[] = {
  SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("version", "u", &GetVersion, 0, 0),
  SD_BUS_PROPERTY("CharacterCount", "i", &CountText, 0, 0),
  SD_BUS_PROPERTY("CaretOffset", "i", &GetCaret, 0, 0),
  SD_BUS_METHOD("GetStringAtOffset", "iu", "sii", &GetStringAtOffset, 0),
  SD_BUS_METHOD("GetText", "ii", "s", &GetSubstring, 0),
  SD_BUS_METHOD("SetCaretOffset", "i", "b", &SetCaret, 0),
  SD_BUS_METHOD("GetTextBeforeOffset", "iu", "sii", &GetTextNearOffset, 0),
  SD_BUS_METHOD("GetTextAtOffset", "iu", "sii", &GetTextNearOffset, 0),
  SD_BUS_METHOD("GetTextAfterOffset", "iu", "sii", &GetTextNearOffset, 0),
  SD_BUS_METHOD("GetCharacterAtOffset", "i", "i", &GetCharacter, 0),
  SD_BUS_METHOD("GetAttributeValue", "is", "s", &GetTextAttribute, 0),
  SD_BUS_METHOD("GetAttributes", "i", "a{ss}ii", &GetTextAttributes, 0),
  SD_BUS_METHOD("GetDefaultAttributes", "", "a{ss}", &GetDefaultTextAttributes, 0),
  SD_BUS_METHOD("GetCharacterExtents", "iu", "iiii", &GetCharacterExtents, 0),
  SD_BUS_METHOD("GetOffsetAtPoint", "iiu", "i", &GetOffsetAtPoint, 0),
  SD_BUS_METHOD("GetNSelections", "", "i", &CountSelections, 0),
  SD_BUS_METHOD("GetSelection", "i", "ii", &GetSelection, 0),
  SD_BUS_METHOD("AddSelection", "ii", "b", &AddSelection, 0),
  SD_BUS_METHOD("RemoveSelection", "i", "b", &RemoveSelection, 0),
  SD_BUS_METHOD("SetSelection", "iii", "b", &SetSelection, 0),
  SD_BUS_METHOD("GetRangeExtents", "iiu", "iiii", &GetRangeExtents, 0),
  SD_BUS_METHOD("GetBoundedRanges", "iiiiuuu", "a(iisv)", &GetBoundedRanges, 0),
  SD_BUS_METHOD("GetAttributeRun", "ib", "a{ss}ii", &GetTextAttributes, 0),
  SD_BUS_METHOD("GetDefaultAttributeSet", "", "a{ss}", &GetDefaultTextAttributes, 0),
  SD_BUS_METHOD("ScrollSubstringTo", "iiu", "b", &ScrollSubstringTo, 0),
  SD_BUS_METHOD("ScrollSubstringToPoint", "iiuii", "b", &Refuse, 0),
  SD_BUS_VTABLE_END,
};

const sd_bus_vtable AtspiBridge::Handlers::kHypertextTable[] = {
  SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("version", "u", &GetVersion, 0, 0),
  SD_BUS_METHOD("GetNLinks", "", "i", &CountLinks, 0),
  SD_BUS_METHOD("GetLink", "i", "(so)", &GetLink, 0),
  SD_BUS_METHOD("GetLinkIndex", "i", "i", &GetLinkIndex, 0),
  SD_BUS_VTABLE_END,
};

const sd_bus_vtable AtspiBridge::Handlers::kHyperlinkTable[] = {
  SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("version", "u", &GetVersion, 0, 0),
  SD_BUS_PROPERTY("NAnchors", "n", &CountAnchors, 0, 0),
  SD_BUS_PROPERTY("StartIndex", "i", &GetLinkEnd, 0, 0),
  SD_BUS_PROPERTY("EndIndex", "i", &GetLinkEnd, 0, 0),
  SD_BUS_METHOD("GetObject", "i", "(so)", &GetAnchor, 0),
  SD_BUS_METHOD("GetURI", "i", "s", &GetUri, 0),
  SD_BUS_METHOD("IsValid", "", "b", &IsValid, 0),
  SD_BUS_VTABLE_END,
};

const sd_bus_vtable AtspiBridge::Handlers::kEditableTextTable[] = {
  SD_BUS_VTABLE_START(0),
  SD_BUS_PROPERTY("version", "u", &GetVersion, 0, 0),
  SD_BUS_METHOD("SetTextContents", "s", "b", &SetText, 0),
  SD_BUS_METHOD("InsertText", "isi", "b", &InsertText, 0),
  SD_BUS_METHOD("CopyText", "ii", "", &CopyText, 0),
  SD_BUS_METHOD("CutText", "ii", "b", &CutText, 0),
  SD_BUS_METHOD("DeleteText", "ii", "b", &DeleteText, 0),
  SD_BUS_METHOD("PasteText", "i", "b", &PasteText, 0),
  SD_BUS_VTABLE_END,
};

std::string AtspiBridge::name() const {
  std::string name = app_name_.empty() ? program_invocation_short_name : app_name_;
  MakeValid(name);
  return name;
}

void AtspiBridge::SetSource(const void* window, AccessibleSource* source, bool popup,
                            std::string title) {
  const auto known = std::ranges::find(windows_, window, &Window::key);
  if (known != windows_.end()) {
    if (known->source == source) {
      return;
    }
    Remove(static_cast<size_t>(known - windows_.begin()));
  }
  if (source == nullptr) {
    return;
  }
  windows_.push_back({.number = ++last_window_,
                      .key = window,
                      .source = source,
                      .popup = popup,
                      .title = std::move(title)});
  if (!std::exchange(started_, true)) {
    status_ = AccessibilityStatus::Open();
  }
}

void AtspiBridge::SetTitle(const void* window, std::string title) {
  const auto known = std::ranges::find(windows_, window, &Window::key);
  if (known != windows_.end()) {
    known->title = std::move(title);
    known->changed = true;
  }
}

void AtspiBridge::Changed(const void* window) {
  const auto known = std::ranges::find(windows_, window, &Window::key);
  if (known != windows_.end()) {
    known->changed = true;
  }
}

void AtspiBridge::Connect(const std::string& address) {
  bus_ = SessionBus::OpenAt(address.c_str());
  if (!bus_) {
    return;
  }
  const auto offer = [this](const char* interface, const sd_bus_vtable* table) {
    return sd_bus_add_fallback_vtable(bus_->get(), nullptr, kPrefix, interface, table,
                                      &Handlers::Find, this) >= 0;
  };
  if (!offer(kAtspiAccessible, Handlers::kAccessibleTable) ||
      !offer(kApplication, Handlers::kApplicationTable) ||
      !offer(kAtspiComponent, Handlers::kComponentTable) ||
      !offer(kAtspiAction, Handlers::kActionTable) || !offer(kAtspiValue, Handlers::kValueTable) ||
      !offer(kAtspiSelection, Handlers::kSelectionTable) ||
      !offer(kAtspiText, Handlers::kTextTable) ||
      !offer(kAtspiHypertext, Handlers::kHypertextTable) ||
      !offer(kAtspiHyperlink, Handlers::kHyperlinkTable) ||
      !offer(kAtspiEditableText, Handlers::kEditableTextTable) ||
      sd_bus_add_object(bus_->get(), nullptr, kCachePath, &Handlers::RefuseCache, this) < 0) {
    bus_.reset();
    return;
  }
  registry_ = bus_->Watch("org.a11y.atspi.Registry", [this](bool had_owner, bool has_owner) {
    OnRegistryChange(had_owner, has_owner);
  });
}

void AtspiBridge::Disconnect() {
  asked_embed_.reset();
  registry_.reset();
  registry_lost_ = false;
  bus_.reset();
  embedded_ = false;
  desktop_name_.clear();
  desktop_path_.clear();
  for (Window& window : windows_) {
    window.tree.reset();
    window.text.reset();
    window.changed = true;
  }
}

void AtspiBridge::Embed() {
  embedded_ = true;
  const char* name = nullptr;
  sd_bus_slot* asked = nullptr;
  if (sd_bus_get_unique_name(bus_->get(), &name) >= 0 &&
      sd_bus_call_method_async(bus_->get(), &asked, "org.a11y.atspi.Registry", kRootPath,
                               "org.a11y.atspi.Socket", "Embed", &HandleEmbedded, this, "(so)",
                               name, kRootPath) >= 0) {
    asked_embed_.reset(asked);
  }
}

int AtspiBridge::HandleEmbedded(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  auto* bridge = static_cast<AtspiBridge*>(data);
  const char* name = nullptr;
  const char* path = nullptr;
  if (sd_bus_message_is_method_error(message, nullptr) > 0) {
    // As if it had been lost: the next one is asked.
    bridge->registry_lost_ = true;
  } else if (sd_bus_message_read(message, "(so)", &name, &path) > 0) {
    bridge->desktop_name_ = name;
    bridge->desktop_path_ = path;
  }
  return 0;
}

void AtspiBridge::OnRegistryChange(bool had_owner, bool has_owner) {
  // The first one is only started by the question that is already on its way to it.
  registry_lost_ = registry_lost_ || had_owner;
  if (embedded_ && registry_lost_ && has_owner) {
    registry_lost_ = false;
    Embed();
  }
}

std::optional<AtspiBridge::Target> AtspiBridge::Resolve(const char* path) const {
  std::string_view rest = path;
  if (rest == kRootPath) {
    return Target{};
  }
  const std::string prefix = std::string(kPrefix) + "/";
  if (!rest.starts_with(prefix)) {
    return std::nullopt;
  }
  rest.remove_prefix(prefix.size());
  std::array<uint64_t, 3> numbers{};
  for (size_t i = 0; i < numbers.size(); ++i) {
    if (i > 0) {
      if (!rest.starts_with('_')) {
        return std::nullopt;
      }
      rest.remove_prefix(1);
    }
    const auto [end, error] = std::from_chars(rest.data(), rest.data() + rest.size(), numbers[i]);
    if (error != std::errc()) {
      return std::nullopt;
    }
    rest.remove_prefix(static_cast<size_t>(end - rest.data()));
  }
  const auto window = std::ranges::find(windows_, numbers[0], &Window::number);
  if (!rest.empty() || !std::in_range<uint32_t>(numbers[2]) || window == windows_.end() ||
      !window->tree) {
    return std::nullopt;
  }
  const std::optional<size_t> node =
    window->tree->Find({.widget = numbers[1], .part = static_cast<uint32_t>(numbers[2])});
  if (!node) {
    return std::nullopt;
  }
  return Target{.window = &*window, .node = *node};
}

bool AtspiBridge::Perform(const Target& target, const AccessibleAction& action) {
  // A copy, as the tree may go away meanwhile.
  const AccessibleId id = target.window->tree->nodes()[target.node].id;
  // The answers to the next requests should know what this did.
  next_read_ = {};
  return target.window->source->Perform(id, action);
}

void AtspiBridge::Emit(const std::string& path, const AtspiEvent& event, uint64_t window) {
  sd_bus_message* made = nullptr;
  if (sd_bus_message_new_signal(bus_->get(), &made, path.c_str(), event.interface, event.member) <
      0) {
    return;
  }
  const std::unique_ptr<sd_bus_message, UnrefMessage> signal(made);
  const auto append_value = [&]<typename T>(const T& value) {
    if constexpr (std::is_same_v<T, std::string>) {
      return sd_bus_message_append(made, "v", "s", value.c_str());
    } else if constexpr (std::is_same_v<T, AccessibleId>) {
      const char* name = nullptr;
      const int result = sd_bus_get_unique_name(bus_->get(), &name);
      return result < 0
               ? result
               : sd_bus_message_append(made, "v", "(so)", name, PathOf(window, value).c_str());
    } else if constexpr (std::is_same_v<T, double>) {
      return sd_bus_message_append(made, "v", "d", value);
    } else if constexpr (std::is_same_v<T, uint32_t>) {
      return sd_bus_message_append(made, "v", "u", value);
    } else {
      return sd_bus_message_append(made, "v", "i", value);
    }
  };
  // The last part is reserved, and empty. A signal that cannot be sent is lost: nobody could be
  // told.
  if (sd_bus_message_append(made, "sii", event.detail, event.detail1, event.detail2) >= 0 &&
      std::visit(append_value, event.value) >= 0 && sd_bus_message_append(made, "a{sv}", 0) >= 0) {
    static_cast<void>(sd_bus_message_send(made));
  }
}

void AtspiBridge::EmitRootChild(const char* detail, size_t index, uint64_t window) {
  Emit(kRootPath,
       {.interface = kAtspiObjectEvent,
        .member = "ChildrenChanged",
        .detail = detail,
        .detail1 = static_cast<int32_t>(index),
        .value = AccessibleId{}},
       window);
}

void AtspiBridge::Remove(size_t index) {
  const Window window = std::move(windows_[index]);
  windows_.erase(windows_.begin() + static_cast<std::ptrdiff_t>(index));
  if (window.popup) {
    // One of them is active again.
    std::ranges::for_each(windows_, [](Window& other) { other.changed = true; });
  }
  // Nobody heard of it before it was read.
  if (!window.tree) {
    return;
  }
  const std::string path = PathOf(window.number, {});
  const std::string& name = window.tree->nodes()[0].name;
  if (window.tree->active()) {
    Emit(path, {.interface = kAtspiWindowEvent, .member = "Deactivate", .value = name},
         window.number);
  }
  Emit(path, {.interface = kAtspiWindowEvent, .member = "Destroy", .value = name}, window.number);
  EmitRootChild("remove", index, window.number);
}

void AtspiBridge::UpdateText(Window& window, std::vector<AtspiEvent>& events) {
  const std::optional<size_t> focused = window.tree->focused();
  if (!focused || !window.tree->has_text(*focused)) {
    window.text.reset();
    return;
  }
  const AccessibleNode& node = window.tree->nodes()[*focused];
  const bool known = window.text && window.text->node == node.id;
  if (known && window.text->revision == node.text_revision) {
    return;
  }
  KnownText text{.node = node.id,
                 .revision = node.text_revision,
                 .content = window.source->GetAccessibleText(node.id).value_or(AccessibleText{})};
  if (known) {
    events.append_range(CompareTexts(node.id, window.text->content, text.content));
  }
  window.text = std::move(text);
}

void AtspiBridge::Flush() {
  const auto now = SessionBus::Clock::now();
  if (!embedded_ || now < next_read_ || std::ranges::none_of(windows_, &Window::changed)) {
    return;
  }
  next_read_ = now + kReadInterval;
  struct Update {
    size_t window = 0;
    bool active = false;
    std::vector<AtspiEvent> events;
  };
  // The last popup gets the keys of the active window, also from a compositor that does not make it
  // the active one. So whether a window is told as active depends on the others while there is a
  // popup.
  const auto popup = std::ranges::find_last(windows_, true, &Window::popup).begin();
  const bool has_popup = popup != windows_.end();
  std::vector<AccessibleTree> contents(windows_.size());
  bool active = false;
  for (size_t i = 0; i < windows_.size(); ++i) {
    if (windows_[i].changed || has_popup) {
      contents[i] = windows_[i].source->GetAccessibleTree();
      active |= contents[i].active;
    }
  }
  std::vector<Update> updates;
  for (size_t i = 0; i < windows_.size(); ++i) {
    Window& window = windows_[i];
    if (!std::exchange(window.changed, false) && !has_popup) {
      continue;
    }
    AccessibleTree& content = contents[i];
    if (has_popup) {
      content.active = active && &window == &*popup;
    }
    if (!content.nodes.empty() && content.nodes[0].name.empty()) {
      content.nodes[0].name = window.title;
    }
    AtspiTree tree(std::move(content), window.popup);
    if (!window.tree) {
      const std::string& name = tree.nodes()[0].name;
      EmitRootChild("add", i, window.number);
      Emit(PathOf(window.number, {}),
           {.interface = kAtspiWindowEvent, .member = "Create", .value = name}, window.number);
    }
    updates.push_back({.window = i,
                       .active = tree.active(),
                       .events = CompareTrees(window.tree ? &*window.tree : nullptr, tree)});
    window.tree.emplace(std::move(tree));
    UpdateText(window, updates.back().events);
  }
  // The window that lost the focus tells before the one that got it.
  std::ranges::stable_partition(updates, [](const Update& update) { return !update.active; });
  for (const Update& update : updates) {
    const uint64_t number = windows_[update.window].number;
    for (const AtspiEvent& event : update.events) {
      Emit(PathOf(number, event.source), event, number);
    }
  }
}

std::array<pollfd, 2> AtspiBridge::poll_fds() const {
  return {status_ ? status_->poll_fd() : kNothingToPoll, bus_ ? bus_->poll_fd() : kNothingToPoll};
}

std::optional<SessionBus::Clock::time_point> AtspiBridge::deadline() const {
  const auto buses =
    Earlier(status_ ? status_->deadline() : std::nullopt, bus_ ? bus_->deadline() : std::nullopt);
  const bool waiting = embedded_ && std::ranges::any_of(windows_, &Window::changed);
  return waiting ? Earlier(buses, next_read_) : buses;
}

void AtspiBridge::HandlePoll(std::span<const pollfd> fds) {
  if (status_) {
    ProcessIfDue(*status_, fds[0]);
    if (status_->address() != address_) {
      address_ = status_->address();
      Disconnect();
      if (!address_.empty()) {
        Connect(address_);
      }
      return;  // `fds` does not know this bus.
    }
  }
  if (!bus_) {
    return;
  }
  // Requests are about what is there now.
  Flush();
  ProcessIfDue(*bus_, fds[1]);
  if (bus_->get() == nullptr) {
    Disconnect();
  } else if (!embedded_ && sd_bus_is_ready(bus_->get()) > 0) {
    Embed();
  }
}

}  // namespace mimikit
