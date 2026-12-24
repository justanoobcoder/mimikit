#ifndef MIMIKIT_PLATFORM_LINUX_PORTAL_REQUEST_HPP_
#define MIMIKIT_PLATFORM_LINUX_PORTAL_REQUEST_HPP_

#include <poll.h>

#include <memory>
#include <optional>
#include <string>

#include <systemd/sd-bus.h>

#include "platform/linux/session_bus.hpp"

namespace mimikit {

// A call of the desktop portal that is answered once the user has decided, such as a file dialog.
// The owner drives it as it does a SessionBus until it is finished, and then calls Tell. It has a
// connection of its own, so destroying it also closes the dialog, and every answer that arrives is
// its own. Belongs to one thread.
class PortalRequest {
 public:
  PortalRequest(const PortalRequest&) = delete;
  PortalRequest& operator=(const PortalRequest&) = delete;
  virtual ~PortalRequest() = default;

  bool finished() const { return finished_; }
  // Tells the one who asked what came of it. Only once, when it is finished.
  virtual void Tell() = 0;

  // As for a SessionBus.
  pollfd poll_fd() const;
  std::optional<SessionBus::Clock::time_point> deadline() const;
  void Process();

 protected:
  using Message = std::unique_ptr<sd_bus_message, UnrefMessage>;

  PortalRequest() = default;

  // Connects to the bus. The first call of a constructor, which goes on only if this returns true:
  // else the request has failed.
  bool Connect();
  sd_bus* bus() const { return bus_->get(); }
  // Returns a call of the portal without its arguments, or null.
  Message NewCall(const char* interface, const char* method) const;
  // Sends the call whose answer OnResponse gets. Returns whether that was possible.
  bool Send(sd_bus_message* call);

  // Only the first end counts.
  void Finish() { finished_ = true; }
  void Fail(std::string reason);
  // Whether `reply` is an error, with which the request has then failed.
  bool FailIfError(sd_bus_message* reply);
  // Why there is no answer, or empty if there is one.
  const std::optional<std::string>& failure() const { return failure_; }

 private:
  static int HandleOwner(sd_bus_message* message, void* data, sd_bus_error* error);
  static int HandleReply(sd_bus_message* message, void* data, sd_bus_error* error);
  static int HandleResponse(sd_bus_message* message, void* data, sd_bus_error* error);

  // The user has decided. Reads the results, an a{sv}, from `message`, unless `cancelled`, and
  // finishes the request.
  virtual void OnResponse(sd_bus_message* message, bool cancelled) = 0;

  std::unique_ptr<SessionBus> bus_;  // Null if there is none.
  BusSlot owner_;
  BusSlot response_;
  BusSlot call_;
  bool finished_ = false;
  std::optional<std::string> failure_;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_PORTAL_REQUEST_HPP_
