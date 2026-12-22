#ifndef MIMIKIT_PLATFORM_LINUX_PORTAL_SETTINGS_HPP_
#define MIMIKIT_PLATFORM_LINUX_PORTAL_SETTINGS_HPP_

#include <poll.h>

#include <chrono>
#include <memory>
#include <optional>

#include <systemd/sd-bus.h>

namespace mimikit {

// The system's color scheme, from the desktop portal over the session bus. Nothing here waits: the
// owner polls `poll_fd` until `deadline`, then calls `Process`. Belongs to one thread.
class PortalSettings {
 public:
  using Clock = std::chrono::steady_clock;  // CLOCK_MONOTONIC, as sd-bus uses.

  // Connects, subscribes to changes and asks for the current value. Null without a session bus.
  static std::unique_ptr<PortalSettings> Open();

  PortalSettings(const PortalSettings&) = delete;
  PortalSettings& operator=(const PortalSettings&) = delete;
  ~PortalSettings() = default;

  // Whether the user prefers dark colors: empty until the portal has answered. Light if it cannot.
  // Keeps the last value once the bus is lost.
  std::optional<bool> dark() const { return dark_; }

  // What to poll for. The descriptor is -1, which `poll` skips, once the bus is lost.
  pollfd poll_fd() const;
  // When `Process` is due even without events; empty for never.
  std::optional<Clock::time_point> deadline() const;
  // Handles at most one message, so that a busy bus cannot hold up the caller.
  void Process();

 private:
  struct CloseBus {
    // Without flushing, which would block.
    void operator()(sd_bus* bus) const { sd_bus_close_unref(bus); }
  };
  struct UnrefSlot {
    void operator()(sd_bus_slot* slot) const { sd_bus_slot_unref(slot); }
  };
  using Bus = std::unique_ptr<sd_bus, CloseBus>;
  using Slot = std::unique_ptr<sd_bus_slot, UnrefSlot>;

  explicit PortalSettings(Bus bus) : bus_(std::move(bus)) {}

  static int HandleChange(sd_bus_message* message, void* data, sd_bus_error* error);
  static int HandleReply(sd_bus_message* message, void* data, sd_bus_error* error);

  bool Subscribe();
  // Calls `method` of the portal's settings, which is ReadOne, or Read on old portals.
  bool Ask(const char* method, Slot& slot);
  // The portal cannot tell, unless it already has.
  void GiveUp() { dark_ = dark_.value_or(false); }
  void Close();

  // The slots go first.
  Bus bus_;
  Slot change_;
  Slot read_one_;
  Slot read_;
  std::optional<bool> dark_;
  bool more_ = false;  // `Process` may have more to do at once.
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_PORTAL_SETTINGS_HPP_
