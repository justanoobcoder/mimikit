#ifndef MIMIKIT_PLATFORM_LINUX_PORTAL_LINK_HPP_
#define MIMIKIT_PLATFORM_LINUX_PORTAL_LINK_HPP_

#include <string>

#include <systemd/sd-bus.h>

#include "platform/linux/portal_request.hpp"
#include "platform/platform.hpp"

namespace mimikit {

// Has the desktop portal open a link in the app that the user has for it.
class PortalLink final : public PortalRequest {
 public:
  // Asks for it. `parent` names the window it belongs to as the portal wants it, or is empty.
  PortalLink(const std::string& url, const std::string& parent, OpenUrlDone done);

  void Tell() override;

 private:
  bool Call(const std::string& url, const std::string& parent);
  void OnResponse(sd_bus_message* message, bool cancelled) override;

  OpenUrlDone done_;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_PORTAL_LINK_HPP_
