#ifndef MIMIKIT_PLATFORM_LINUX_ACCESSIBILITY_STATUS_HPP_
#define MIMIKIT_PLATFORM_LINUX_ACCESSIBILITY_STATUS_HPP_

#include <poll.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <systemd/sd-bus.h>

#include "platform/linux/session_bus.hpp"

namespace mimikit {

// Whether assistive technology runs, and on which bus, from org.a11y.Bus on the session bus. Does
// not start that service, but notices when somebody else does. The owner drives it as it does a
// SessionBus. Belongs to one thread.
class AccessibilityStatus {
 public:
  // Null without a session bus.
  static std::unique_ptr<AccessibilityStatus> Open();

  AccessibilityStatus(const AccessibilityStatus&) = delete;
  AccessibilityStatus& operator=(const AccessibilityStatus&) = delete;
  ~AccessibilityStatus() = default;

  // Of the accessibility bus. Empty while nobody needs it, and once the session bus is lost.
  const std::string& address() const { return address_; }

  // As for a SessionBus.
  pollfd poll_fd() const { return bus_->poll_fd(); }
  std::optional<SessionBus::Clock::time_point> deadline() const { return bus_->deadline(); }
  void Process();

 private:
  explicit AccessibilityStatus(std::unique_ptr<SessionBus> bus) : bus_(std::move(bus)) {}

  static int HandleChange(sd_bus_message* message, void* data, sd_bus_error* error);
  static int HandleStatus(sd_bus_message* message, void* data, sd_bus_error* error);
  static int HandleAddress(sd_bus_message* message, void* data, sd_bus_error* error);

  // Calls a method of the service with at most one argument, a string. Null if that failed.
  BusSlot Call(const char* interface, const char* method, const char* argument,
               sd_bus_message_handler_t handler);
  void AskStatus();
  // The service came, went or was replaced.
  void OnServiceChange(bool running);
  void Forget();

  std::unique_ptr<SessionBus> bus_;  // Never null.
  std::unique_ptr<NameWatch> service_;
  BusSlot change_;
  BusSlot asked_status_;  // Null while no answer is awaited, as is the next.
  BusSlot asked_address_;
  std::string address_;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_ACCESSIBILITY_STATUS_HPP_
