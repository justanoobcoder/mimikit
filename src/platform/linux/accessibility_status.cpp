#include "platform/linux/accessibility_status.hpp"

#include <memory>
#include <string_view>
#include <utility>

#include <systemd/sd-bus.h>

#include "platform/linux/session_bus.hpp"

namespace mimikit {
namespace {

constexpr const char* kName = "org.a11y.Bus";
constexpr const char* kPath = "/org/a11y/bus";
constexpr const char* kStatus = "org.a11y.Status";

// Whether one of the two properties that ask for accessibility is on, among those of
// org.a11y.Status, which are an a{sv}. A screen reader also sets the first; newer versions of the
// service have only that one.
bool ReadEnabled(sd_bus_message* message) {
  if (sd_bus_message_enter_container(message, SD_BUS_TYPE_ARRAY, "{sv}") <= 0) {
    return false;
  }
  while (sd_bus_message_enter_container(message, SD_BUS_TYPE_DICT_ENTRY, "sv") > 0) {
    const char* key = nullptr;
    if (sd_bus_message_read(message, "s", &key) <= 0) {
      return false;
    }
    const std::string_view name = key;
    if (name == "IsEnabled" || name == "ScreenReaderEnabled") {
      int enabled = 0;
      if (sd_bus_message_read(message, "v", "b", &enabled) <= 0) {
        return false;
      }
      if (enabled != 0) {
        return true;
      }
    } else if (sd_bus_message_skip(message, "v") < 0) {
      return false;
    }
    if (sd_bus_message_exit_container(message) < 0) {
      return false;
    }
  }
  return false;
}

}  // namespace

std::unique_ptr<AccessibilityStatus> AccessibilityStatus::Open() {
  // Subscribed first, so that no change between the answer and the subscription is lost.
  static constexpr const char* kOwnerRule =
    "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
    "member='NameOwnerChanged',arg0='org.a11y.Bus'";
  static constexpr const char* kChangeRule =
    "type='signal',sender='org.a11y.Bus',path='/org/a11y/bus',"
    "interface='org.freedesktop.DBus.Properties',member='PropertiesChanged',"
    "arg0='org.a11y.Status'";
  auto bus = SessionBus::Open();
  if (!bus) {
    return nullptr;
  }
  std::unique_ptr<AccessibilityStatus> status(new AccessibilityStatus(std::move(bus)));
  status->owner_ = status->bus_->Match(kOwnerRule, &HandleOwner, status.get());
  status->change_ = status->bus_->Match(kChangeRule, &HandleChange, status.get());
  if (!status->owner_ || !status->change_) {
    return nullptr;
  }
  status->AskStatus();
  return status;
}

BusSlot AccessibilityStatus::Call(const char* interface, const char* method, const char* argument,
                                  sd_bus_message_handler_t handler) {
  sd_bus_message* made = nullptr;
  if (sd_bus_message_new_method_call(bus_->get(), &made, kName, kPath, interface, method) < 0) {
    return nullptr;
  }
  const std::unique_ptr<sd_bus_message, UnrefMessage> call(made);
  sd_bus_slot* asked = nullptr;
  if (sd_bus_message_set_auto_start(made, 0) < 0 ||
      (argument != nullptr && sd_bus_message_append(made, "s", argument) < 0) ||
      sd_bus_call_async(bus_->get(), &asked, made, handler, this, 0) < 0) {
    return nullptr;
  }
  return BusSlot(asked);
}

void AccessibilityStatus::AskStatus() {
  // In the place of a question that is still open, whose answer may be old.
  asked_status_ = Call("org.freedesktop.DBus.Properties", "GetAll", kStatus, &HandleStatus);
}

void AccessibilityStatus::Forget() {
  asked_address_.reset();
  address_.clear();
}

int AccessibilityStatus::HandleOwner(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  auto* status = static_cast<AccessibilityStatus*>(data);
  const char* owner = nullptr;
  if (sd_bus_message_skip(message, "ss") < 0 || sd_bus_message_read(message, "s", &owner) <= 0) {
    return 0;
  }
  // Another service has another accessibility bus.
  status->Forget();
  status->asked_status_.reset();
  if (!std::string_view(owner).empty()) {
    status->AskStatus();
  }
  return 0;
}

int AccessibilityStatus::HandleChange(sd_bus_message* /*message*/, void* data,
                                      sd_bus_error* /*error*/) {
  // What changed may be one of two properties, so both are asked for.
  static_cast<AccessibilityStatus*>(data)->AskStatus();
  return 0;
}

int AccessibilityStatus::HandleStatus(sd_bus_message* message, void* data,
                                      sd_bus_error* /*error*/) {
  auto* status = static_cast<AccessibilityStatus*>(data);
  status->asked_status_.reset();
  // An error says that the service does not run.
  if (sd_bus_message_is_method_error(message, nullptr) > 0 || !ReadEnabled(message)) {
    status->Forget();
  } else if (status->address_.empty() && !status->asked_address_) {
    status->asked_address_ = status->Call(kName, "GetAddress", nullptr, &HandleAddress);
  }
  return 0;
}

int AccessibilityStatus::HandleAddress(sd_bus_message* message, void* data,
                                       sd_bus_error* /*error*/) {
  auto* status = static_cast<AccessibilityStatus*>(data);
  status->asked_address_.reset();
  const char* address = nullptr;
  if (sd_bus_message_is_method_error(message, nullptr) <= 0 &&
      sd_bus_message_read(message, "s", &address) > 0) {
    status->address_ = address;
  }
  return 0;
}

void AccessibilityStatus::Process() {
  bus_->Process();
  if (bus_->get() == nullptr) {
    Forget();
    asked_status_.reset();
    owner_.reset();
    change_.reset();
  }
}

}  // namespace mimikit
