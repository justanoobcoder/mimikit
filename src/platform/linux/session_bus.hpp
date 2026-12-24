#ifndef MIMIKIT_PLATFORM_LINUX_SESSION_BUS_HPP_
#define MIMIKIT_PLATFORM_LINUX_SESSION_BUS_HPP_

#include <poll.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <systemd/sd-bus.h>

namespace mimikit {

// Where the desktop portal is on the session bus.
inline constexpr const char* kPortalName = "org.freedesktop.portal.Desktop";
inline constexpr const char* kPortalPath = "/org/freedesktop/portal/desktop";

// What a poll skips.
inline constexpr pollfd kNothingToPoll{.fd = -1, .events = 0, .revents = 0};

struct UnrefBusSlot {
  void operator()(sd_bus_slot* slot) const { sd_bus_slot_unref(slot); }
};
// A handler on a bus, which is not called once this is gone. It keeps the closed bus in memory.
using BusSlot = std::unique_ptr<sd_bus_slot, UnrefBusSlot>;

struct UnrefMessage {
  void operator()(sd_bus_message* message) const { sd_bus_message_unref(message); }
};

// Follows who owns a name of a bus. Made by SessionBus::Watch. Anybody can send a signal straight
// to a connection, past the sender of its match rule, so each signal of a service is checked with
// IsFromOwner.
class NameWatch {
 public:
  // Told whether the name had an owner before the change and whether it has one now.
  using Handler = std::function<void(bool had_owner, bool has_owner)>;

  NameWatch(const NameWatch&) = delete;
  NameWatch& operator=(const NameWatch&) = delete;
  ~NameWatch() = default;

  // Whether the owner of the name sent `message`. The owner is asked for when the watch is made, so
  // it is known for what the service sends in answer to any later call.
  bool IsFromOwner(sd_bus_message* message) const;

 private:
  friend class SessionBus;

  explicit NameWatch(Handler handler) : handler_(std::move(handler)) {}

  static int HandleChange(sd_bus_message* message, void* data, sd_bus_error* error);
  static int HandleOwner(sd_bus_message* message, void* data, sd_bus_error* error);

  const Handler handler_;
  BusSlot change_;
  BusSlot asked_;
  std::string owner_;  // Its unique name. Empty while there is none, or before it is known.
};

// A connection to the session bus or another one, for an event loop of the owner. Nothing here
// waits: the owner polls `poll_fd` until `deadline`, then calls `Process`. Belongs to one thread.
class SessionBus {
 public:
  using Clock = std::chrono::steady_clock;  // CLOCK_MONOTONIC, as sd-bus uses.

  // Null without a session bus.
  static std::unique_ptr<SessionBus> Open();
  // As `Open`, for the bus at `address`, of which everybody may call what the owner offers. Null if
  // that is no address or nobody listens there.
  static std::unique_ptr<SessionBus> OpenAt(const char* address);

  // Null once the connection is lost.
  sd_bus* get() const { return bus_.get(); }

  // What to poll for. The descriptor is -1, which `poll` skips, once the connection is lost.
  pollfd poll_fd() const;
  // When `Process` is due even without events; empty for never.
  std::optional<Clock::time_point> deadline() const;
  // Has `handler` called with `data` for the signals that `rule` describes. Null if that failed.
  BusSlot Match(const char* rule, sd_bus_message_handler_t handler, void* data);
  // Has `handler` called when the owner of `name` changes, until the result is gone. Null if that
  // failed.
  std::unique_ptr<NameWatch> Watch(const char* name, NameWatch::Handler handler);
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

// The earlier of two deadlines, where empty means never.
std::optional<SessionBus::Clock::time_point> Earlier(
  std::optional<SessionBus::Clock::time_point> a, std::optional<SessionBus::Clock::time_point> b);

// Has `source`, which is driven as a SessionBus is, handle what the poll of its `fd` found.
template <typename Source>
void ProcessIfDue(Source& source, const pollfd& fd) {
  const auto due = source.deadline();
  if (fd.revents != 0 || (due && *due <= SessionBus::Clock::now())) {
    source.Process();
  }
}

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_SESSION_BUS_HPP_
