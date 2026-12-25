#include "platform/linux/portal_link.hpp"

#include <expected>
#include <string>
#include <utility>

#include <systemd/sd-bus.h>

#include "mimikit/error.hpp"
#include "platform/unique_fd.hpp"

namespace mimikit {
namespace {

constexpr const char* kInterface = "org.freedesktop.portal.OpenURI";

}  // namespace

PortalLink::PortalLink(const std::string& url, const std::string& parent, const std::string& token,
                       OpenUrlDone done)
    : what_("link"), done_(std::move(done)) {
  if (!Connect()) {
    return;
  }
  Message call = NewCall(kInterface, "OpenURI");
  // The last one fails for text that is not UTF-8. A zero byte would cut the link.
  if (call != nullptr &&
      (url.contains('\0') ||
       sd_bus_message_append(call.get(), "ss", parent.c_str(), url.c_str()) < 0)) {
    call.reset();
  }
  Ask(std::move(call), token);
}

PortalLink::PortalLink(const UniqueFd& file, const std::string& parent, const std::string& token,
                       OpenUrlDone done)
    : what_("file"), done_(std::move(done)) {
  if (!Connect()) {
    return;
  }
  Message call = NewCall(kInterface, "OpenFile");
  // The message has a duplicate of the descriptor.
  if (call != nullptr && sd_bus_message_append(call.get(), "sh", parent.c_str(), file.get()) < 0) {
    call.reset();
  }
  Ask(std::move(call), token);
}

void PortalLink::Ask(Message call, const std::string& token) {
  // Older portals ignore the option.
  const bool asked =
    call != nullptr &&
    (token.empty() ? sd_bus_message_append(call.get(), "a{sv}", 0)
                   : sd_bus_message_append(call.get(), "a{sv}", 1, "activation_token", "s",
                                           token.c_str())) >= 0 &&
    Send(call.get());
  if (!asked) {
    Fail("the request cannot be made");
  }
}

void PortalLink::OnResponse(sd_bus_message* /*message*/, bool /*cancelled*/) { Finish(); }

void PortalLink::Tell() {
  if (failure()) {
    done_(std::unexpected(Error{std::string("cannot open the ") + what_ + ": " + *failure()}));
  } else {
    done_({});
  }
}

}  // namespace mimikit
