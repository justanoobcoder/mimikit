#include "platform/linux/portal_request.hpp"

#include <poll.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <systemd/sd-bus.h>

#include "platform/linux/session_bus.hpp"

namespace mimikit {

bool PortalRequest::Connect() {
  // Subscribed before the call, so that no answer is lost.
  static constexpr const char* kResponse =
    "type='signal',sender='org.freedesktop.portal.Desktop',"
    "interface='org.freedesktop.portal.Request',member='Response'";
  static constexpr const char* kOwner =
    "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
    "member='NameOwnerChanged',arg0='org.freedesktop.portal.Desktop'";
  bus_ = SessionBus::Open();
  if (!bus_) {
    Fail("there is no session bus");
    return false;
  }
  response_ = bus_->Match(kResponse, &HandleResponse, this);
  owner_ = bus_->Match(kOwner, &HandleOwner, this);
  if (!response_ || !owner_) {
    Fail("the request cannot be made");
    return false;
  }
  return true;
}

PortalRequest::Message PortalRequest::NewCall(const char* interface, const char* method) const {
  sd_bus_message* made = nullptr;
  return Message(
    sd_bus_message_new_method_call(bus(), &made, kPortalName, kPortalPath, interface, method) < 0
      ? nullptr
      : made);
}

bool PortalRequest::Send(sd_bus_message* call) {
  sd_bus_slot* called = nullptr;
  if (sd_bus_call_async(bus(), &called, call, &HandleReply, this, 0) < 0) {
    return false;
  }
  call_.reset(called);
  return true;
}

void PortalRequest::Fail(std::string reason) {
  if (!finished_) {
    finished_ = true;
    failure_ = std::move(reason);
  }
}

bool PortalRequest::FailIfError(sd_bus_message* reply) {
  const sd_bus_error* error = sd_bus_message_get_error(reply);
  if (error != nullptr) {
    Fail(error->message != nullptr ? error->message : error->name);
  }
  return error != nullptr;
}

int PortalRequest::HandleOwner(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  const char* before = nullptr;
  // Another portal in its place does not know the request. Before the portal starts, there is none.
  if (sd_bus_message_skip(message, "s") >= 0 && sd_bus_message_read(message, "s", &before) > 0 &&
      !std::string_view(before).empty()) {
    static_cast<PortalRequest*>(data)->Fail("the desktop portal has stopped");
  }
  return 0;
}

int PortalRequest::HandleReply(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  // Otherwise it is the name of the request, whose Response follows.
  static_cast<PortalRequest*>(data)->FailIfError(message);
  return 0;
}

int PortalRequest::HandleResponse(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  constexpr uint32_t kCancelled = 1;
  auto* request = static_cast<PortalRequest*>(data);
  uint32_t response = 0;
  if (sd_bus_message_read(message, "u", &response) <= 0 || response > kCancelled) {
    request->Fail("the desktop portal gave up");
  } else if (!request->finished_) {
    request->OnResponse(message, response == kCancelled);
  }
  return 0;
}

pollfd PortalRequest::poll_fd() const { return bus_ ? bus_->poll_fd() : kNothingToPoll; }

std::optional<SessionBus::Clock::time_point> PortalRequest::deadline() const {
  // An end that is there from the start is not waited for.
  return finished_ ? SessionBus::Clock::time_point{} : bus_->deadline();
}

void PortalRequest::Process() {
  if (finished_) {
    return;
  }
  bus_->Process();
  if (bus_->get() == nullptr) {
    Fail("the session bus is gone");
  }
}

}  // namespace mimikit
