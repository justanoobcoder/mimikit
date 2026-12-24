#ifndef MIMIKIT_PLATFORM_LINUX_PORTAL_SETTINGS_HPP_
#define MIMIKIT_PLATFORM_LINUX_PORTAL_SETTINGS_HPP_

#include <poll.h>

#include <memory>
#include <optional>
#include <utility>

#include <systemd/sd-bus.h>

#include "platform/linux/session_bus.hpp"

namespace mimikit {

// The system's color scheme and choice of motion, from the desktop portal over the session bus. The
// owner drives it as it does a SessionBus. Belongs to one thread.
class PortalSettings {
 public:
  // Connects, subscribes to changes and asks for the current values, and again whenever a portal
  // starts. Null without a session bus.
  static std::unique_ptr<PortalSettings> Open();

  PortalSettings(const PortalSettings&) = delete;
  PortalSettings& operator=(const PortalSettings&) = delete;
  ~PortalSettings() = default;

  // Whether the user prefers dark colors: empty until the portal has answered. Light if it cannot.
  // Keeps the last value once the bus is lost.
  std::optional<bool> dark() const { return dark_.on; }
  // Whether the user prefers less motion. Not until the portal has answered, and older ones cannot.
  bool reduced_motion() const { return reduced_motion_.on.value_or(false); }

  // As for a SessionBus.
  pollfd poll_fd() const { return bus_->poll_fd(); }
  std::optional<SessionBus::Clock::time_point> deadline() const { return bus_->deadline(); }
  void Process();

 private:
  explicit PortalSettings(std::unique_ptr<SessionBus> bus) : bus_(std::move(bus)) {}

  // One of them, which the calls of D-Bus get.
  struct Setting {
    // The portal cannot tell, unless it already has.
    void GiveUp() { on = on.value_or(false); }

    PortalSettings* portal = nullptr;
    const char* key = nullptr;
    std::optional<bool> on{};
    bool asking = false;  // A question has no answer yet.
    BusSlot change{};
    BusSlot read_one{};
    BusSlot read{};
  };

  static int HandleChange(sd_bus_message* message, void* data, sd_bus_error* error);
  static int HandleReply(sd_bus_message* message, void* data, sd_bus_error* error);

  bool Subscribe(Setting& setting);
  // Asks for the current values, in the place of questions that are still open. `may_start` lets
  // the bus start a portal for them.
  bool AskAll(bool may_start);
  // Calls `method` of the portal's settings, which is ReadOne, or Read on old portals.
  bool Ask(Setting& setting, const char* method, bool may_start, BusSlot& slot);

  std::unique_ptr<SessionBus> bus_;  // Never null.
  std::unique_ptr<NameWatch> portal_;
  Setting dark_{.portal = this, .key = "color-scheme"};
  Setting reduced_motion_{.portal = this, .key = "reduced-motion"};
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_PORTAL_SETTINGS_HPP_
