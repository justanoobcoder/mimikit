#include "platform/linux/portal_link.hpp"

#include <expected>
#include <string>
#include <utility>

#include <systemd/sd-bus.h>

#include "mimikit/error.hpp"

namespace mimikit {

PortalLink::PortalLink(const std::string& url, const std::string& parent, OpenUrlDone done)
    : done_(std::move(done)) {
  if (Connect() && !Call(url, parent)) {
    Fail("the request cannot be made");
  }
}

bool PortalLink::Call(const std::string& url, const std::string& parent) {
  const Message call = NewCall("org.freedesktop.portal.OpenURI", "OpenURI");
  // The first one fails for text that is not UTF-8. A zero byte would cut the link.
  return call != nullptr && !url.contains('\0') &&
         sd_bus_message_append(call.get(), "ssa{sv}", parent.c_str(), url.c_str(), 0) >= 0 &&
         Send(call.get());
}

void PortalLink::OnResponse(sd_bus_message* /*message*/, bool /*cancelled*/) { Finish(); }

void PortalLink::Tell() {
  if (failure()) {
    done_(std::unexpected(Error{"cannot open the link: " + *failure()}));
  } else {
    done_({});
  }
}

}  // namespace mimikit
