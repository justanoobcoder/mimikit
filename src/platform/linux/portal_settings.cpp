#include "platform/linux/portal_settings.hpp"

#include <poll.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include <systemd/sd-bus.h>

namespace mimikit {
namespace {

constexpr const char* kPortal = "org.freedesktop.portal.Desktop";
constexpr const char* kPath = "/org/freedesktop/portal/desktop";
constexpr const char* kSettings = "org.freedesktop.portal.Settings";

// The value of the color-scheme setting, which is a uint32 in one variant, or in two from `Read`.
// 1 prefers dark; 0 (no preference), 2 (light) and unknown values mean light.
std::optional<bool> ReadDark(sd_bus_message* message) {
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
  sd_bus* opened = nullptr;
  if (sd_bus_open_user(&opened) < 0) {
    return nullptr;
  }
  std::unique_ptr<PortalSettings> portal(new PortalSettings(Bus(opened)));
  // Subscribed first, so that no change between the answer and the subscription is lost.
  if (!portal->Subscribe() || !portal->Ask("ReadOne", portal->read_one_)) {
    return nullptr;
  }
  return portal;
}

bool PortalSettings::Subscribe() {
  static constexpr const char* kMatch =
    "type='signal',sender='org.freedesktop.portal.Desktop',"
    "path='/org/freedesktop/portal/desktop',interface='org.freedesktop.portal.Settings',"
    "member='SettingChanged',arg0='org.freedesktop.appearance',arg1='color-scheme'";
  sd_bus_slot* slot = nullptr;
  // Without a handler for the answer, sd-bus closes the connection if the bus refuses the match.
  if (sd_bus_add_match_async(bus_.get(), &slot, kMatch, &HandleChange, nullptr, this) < 0) {
    return false;
  }
  change_.reset(slot);
  return true;
}

bool PortalSettings::Ask(const char* method, Slot& slot) {
  sd_bus_slot* asked = nullptr;
  if (sd_bus_call_method_async(bus_.get(), &asked, kPortal, kPath, kSettings, method, &HandleReply,
                               this, "ss", "org.freedesktop.appearance", "color-scheme") < 0) {
    return false;
  }
  slot.reset(asked);
  return true;
}

int PortalSettings::HandleChange(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  auto* portal = static_cast<PortalSettings*>(data);
  // The match has checked the namespace and the key.
  if (sd_bus_message_skip(message, "ss") < 0) {
    return 0;
  }
  if (const std::optional<bool> dark = ReadDark(message)) {
    portal->dark_ = dark;
  }
  return 0;
}

int PortalSettings::HandleReply(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  auto* portal = static_cast<PortalSettings*>(data);
  if (sd_bus_message_is_method_error(message, nullptr) > 0) {
    // Portals before version 2 of the interface have only Read.
    const bool old =
      sd_bus_message_is_method_error(message, "org.freedesktop.DBus.Error.UnknownMethod") > 0;
    if (!old || portal->read_ || !portal->Ask("Read", portal->read_)) {
      portal->GiveUp();
    }
  } else if (const std::optional<bool> dark = ReadDark(message)) {
    portal->dark_ = dark;
  } else {
    portal->GiveUp();
  }
  return 0;
}

pollfd PortalSettings::poll_fd() const {
  if (bus_) {
    const int fd = sd_bus_get_fd(bus_.get());
    const int events = sd_bus_get_events(bus_.get());
    if (fd >= 0 && events >= 0) {
      return {.fd = fd, .events = static_cast<int16_t>(events), .revents = 0};
    }
  }
  return {.fd = -1, .events = 0, .revents = 0};
}

std::optional<PortalSettings::Clock::time_point> PortalSettings::deadline() const {
  if (more_) {
    return Clock::time_point{};
  }
  uint64_t microseconds = 0;
  if (!bus_ || sd_bus_get_timeout(bus_.get(), &microseconds) < 0 || microseconds == UINT64_MAX) {
    return std::nullopt;
  }
  return Clock::time_point{std::chrono::microseconds(microseconds)};
}

void PortalSettings::Process() {
  if (!bus_) {
    return;
  }
  const int processed = sd_bus_process(bus_.get(), nullptr);
  more_ = processed > 0;
  if (processed < 0) {
    Close();
  }
}

void PortalSettings::Close() {
  GiveUp();
  change_.reset();
  read_one_.reset();
  read_.reset();
  bus_.reset();
}

}  // namespace mimikit
