#include "platform/linux/session_bus.hpp"

#include <poll.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>

#include <systemd/sd-bus.h>

namespace mimikit {

std::unique_ptr<SessionBus> SessionBus::Open() {
  sd_bus* opened = nullptr;
  if (sd_bus_open_user(&opened) < 0) {
    return nullptr;
  }
  return std::unique_ptr<SessionBus>(new SessionBus(opened));
}

std::unique_ptr<SessionBus> SessionBus::OpenAt(const char* address) {
  sd_bus* made = nullptr;
  if (sd_bus_new(&made) < 0) {
    return nullptr;
  }
  std::unique_ptr<SessionBus> bus(new SessionBus(made));
  if (sd_bus_set_address(made, address) < 0 || sd_bus_set_bus_client(made, 1) < 0 ||
      sd_bus_set_trusted(made, 1) < 0 || sd_bus_start(made) < 0) {
    return nullptr;
  }
  return bus;
}

pollfd SessionBus::poll_fd() const {
  if (bus_) {
    const int fd = sd_bus_get_fd(bus_.get());
    const int events = sd_bus_get_events(bus_.get());
    if (fd >= 0 && events >= 0) {
      return {.fd = fd, .events = static_cast<int16_t>(events), .revents = 0};
    }
  }
  return kNothingToPoll;
}

std::optional<SessionBus::Clock::time_point> SessionBus::deadline() const {
  if (more_) {
    return Clock::time_point{};
  }
  uint64_t microseconds = 0;
  if (!bus_ || sd_bus_get_timeout(bus_.get(), &microseconds) < 0 || microseconds == UINT64_MAX) {
    return std::nullopt;
  }
  return Clock::time_point{std::chrono::microseconds(microseconds)};
}

BusSlot SessionBus::Match(const char* rule, sd_bus_message_handler_t handler, void* data) {
  sd_bus_slot* slot = nullptr;
  // Without a handler for the answer, sd-bus closes the connection if the bus refuses the match.
  if (sd_bus_add_match_async(bus_.get(), &slot, rule, handler, nullptr, data) < 0) {
    return nullptr;
  }
  return BusSlot(slot);
}

void SessionBus::Process() {
  if (!bus_) {
    return;
  }
  const int processed = sd_bus_process(bus_.get(), nullptr);
  more_ = processed > 0;
  if (processed < 0) {
    bus_.reset();
  }
}

std::optional<SessionBus::Clock::time_point> Earlier(
  std::optional<SessionBus::Clock::time_point> a, std::optional<SessionBus::Clock::time_point> b) {
  if (!a || (b && *b < *a)) {
    return b;
  }
  return a;
}

}  // namespace mimikit
