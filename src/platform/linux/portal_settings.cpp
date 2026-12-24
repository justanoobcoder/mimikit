#include "platform/linux/portal_settings.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <systemd/sd-bus.h>

#include "platform/linux/session_bus.hpp"

namespace mimikit {
namespace {

constexpr const char* kSettings = "org.freedesktop.portal.Settings";

// Whether a setting is 1, which is dark for color-scheme and less motion for reduced-motion. 0 (no
// preference), 2 (light) and unknown values mean no. It is a uint32 in one variant, or in two from
// `Read`.
std::optional<bool> ReadOn(sd_bus_message* message) {
  char type = 0;
  const char* contents = nullptr;
  while (sd_bus_message_peek_type(message, &type, &contents) > 0 && type == SD_BUS_TYPE_VARIANT) {
    if (sd_bus_message_enter_container(message, type, contents) < 0) {
      return std::nullopt;
    }
  }
  uint32_t value = 0;
  if (type != SD_BUS_TYPE_UINT32 || sd_bus_message_read_basic(message, type, &value) <= 0) {
    return std::nullopt;
  }
  return value == 1;
}

}  // namespace

std::unique_ptr<PortalSettings> PortalSettings::Open() {
  auto bus = SessionBus::Open();
  if (!bus) {
    return nullptr;
  }
  std::unique_ptr<PortalSettings> portal(new PortalSettings(std::move(bus)));
  // Before the questions, so that the sender of a change is known once one is answered.
  portal->portal_ =
    portal->bus_->Watch(kPortalName, [settings = portal.get()](bool had_owner, bool has_owner) {
      // One that starts late or again may say something else. While there was none, a question
      // that is still open waits for this one.
      if (has_owner &&
          (had_owner || (!settings->dark_.asking && !settings->reduced_motion_.asking))) {
        // It must not start a portal, or one that crashes when asked would be started without end.
        static_cast<void>(settings->AskAll(false));
      }
    });
  // Subscribed first, so that no change between the answer and the subscription is lost.
  if (!portal->portal_ || !portal->Subscribe(portal->dark_) ||
      !portal->Subscribe(portal->reduced_motion_) || !portal->AskAll(true)) {
    return nullptr;
  }
  return portal;
}

bool PortalSettings::AskAll(bool may_start) {
  for (Setting* setting : {&dark_, &reduced_motion_}) {
    // So that Read is tried again.
    setting->read.reset();
    if (!Ask(*setting, "ReadOne", may_start, setting->read_one)) {
      return false;
    }
  }
  return true;
}

bool PortalSettings::Subscribe(Setting& setting) {
  const std::string match =
    std::string(
      "type='signal',sender='org.freedesktop.portal.Desktop',"
      "path='/org/freedesktop/portal/desktop',interface='org.freedesktop.portal.Settings',"
      "member='SettingChanged',arg0='org.freedesktop.appearance',arg1='") +
    setting.key + "'";
  setting.change = bus_->Match(match.c_str(), &HandleChange, &setting);
  return setting.change != nullptr;
}

bool PortalSettings::Ask(Setting& setting, const char* method, bool may_start, BusSlot& slot) {
  sd_bus_message* made = nullptr;
  if (sd_bus_message_new_method_call(bus_->get(), &made, kPortalName, kPortalPath, kSettings,
                                     method) < 0) {
    return false;
  }
  const std::unique_ptr<sd_bus_message, UnrefMessage> call(made);
  sd_bus_slot* asked = nullptr;
  if (sd_bus_message_set_auto_start(made, static_cast<int>(may_start)) < 0 ||
      sd_bus_message_append(made, "ss", "org.freedesktop.appearance", setting.key) < 0 ||
      sd_bus_call_async(bus_->get(), &asked, made, &HandleReply, &setting, 0) < 0) {
    return false;
  }
  slot.reset(asked);
  setting.asking = true;
  return true;
}

int PortalSettings::HandleChange(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  auto& setting = *static_cast<Setting*>(data);
  // The match has checked the namespace and the key. A change that is dropped before the owner is
  // known is in the answer that follows.
  if (!setting.portal->portal_->IsFromOwner(message) || sd_bus_message_skip(message, "ss") < 0) {
    return 0;
  }
  if (const std::optional<bool> on = ReadOn(message)) {
    setting.on = on;
  }
  return 0;
}

int PortalSettings::HandleReply(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  auto& setting = *static_cast<Setting*>(data);
  setting.asking = false;
  if (sd_bus_message_is_method_error(message, nullptr) > 0) {
    // Portals before version 2 of the interface have only Read.
    const bool old =
      sd_bus_message_is_method_error(message, "org.freedesktop.DBus.Error.UnknownMethod") > 0;
    if (!old || setting.read || !setting.portal->Ask(setting, "Read", false, setting.read)) {
      setting.GiveUp();
    }
  } else if (const std::optional<bool> on = ReadOn(message)) {
    setting.on = on;
  } else {
    setting.GiveUp();
  }
  return 0;
}

void PortalSettings::Process() {
  bus_->Process();
  if (bus_->get() == nullptr) {
    portal_.reset();
    for (Setting* setting : {&dark_, &reduced_motion_}) {
      setting->GiveUp();
      setting->change.reset();
      setting->read_one.reset();
      setting->read.reset();
    }
  }
}

}  // namespace mimikit
