#ifndef MIMIKIT_PLATFORM_LINUX_SESSION_BUS_HPP_
#define MIMIKIT_PLATFORM_LINUX_SESSION_BUS_HPP_

#include <poll.h>

#include <chrono>
#include <memory>
#include <optional>

#include <systemd/sd-bus.h>

namespace mimikit {

// Where the desktop portal is on the session bus.
inline constexpr const char* kPortalName = "org.freedesktop.portal.Desktop";
inline constexpr const char* kPortalPath = "/org/freedesktop/portal/desktop";

struct UnrefBusSlot {
  void operator()(sd_bus_slot* slot) const { sd_bus_slot_unref(slot); }
};
// Must be destroyed before the bus it is of.
using BusSlot = std::unique_ptr<sd_bus_slot, UnrefBusSlot>;

// A connection to the session bus, for an event loop of the owner. Nothing here waits: the owner
// polls `poll_fd` until `deadline`, then calls `Process`. Belongs to one thread.
class SessionBus {
 public:
  using Clock = std::chrono::steady_clock;  // CLOCK_MONOTONIC, as sd-bus uses.

  // Null without a session bus.
  static std::unique_ptr<SessionBus> Open();

  // Null once the connection is lost.
  sd_bus* get() const { return bus_.get(); }

  // What to poll for. The descriptor is -1, which `poll` skips, once the connection is lost.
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

  explicit SessionBus(sd_bus* bus) : bus_(bus) {}

  std::unique_ptr<sd_bus, CloseBus> bus_;
  bool more_ = false;  // `Process` may have more to do at once.
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_SESSION_BUS_HPP_
