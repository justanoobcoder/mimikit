#ifndef MIMIKIT_PLATFORM_LINUX_PORTAL_LINK_HPP_
#define MIMIKIT_PLATFORM_LINUX_PORTAL_LINK_HPP_

#include <string>

#include <systemd/sd-bus.h>

#include "platform/linux/portal_request.hpp"
#include "platform/platform.hpp"
#include "platform/unique_fd.hpp"

namespace mimikit {

// Has the desktop portal open a link or a file in the app that the user has for it.
class PortalLink final : public PortalRequest {
 public:
  // Asks for it. `parent` names the window it belongs to as the portal wants it, and
  // `token` lets that app come to the front. Each may be empty.
  PortalLink(const std::string& url, const std::string& parent, const std::string& token,
             OpenUrlDone done);
  // `file` was opened to read it, and is only used here.
  PortalLink(const UniqueFd& file, const std::string& parent, const std::string& token,
             OpenUrlDone done);

  void Tell() override;

 private:
  // Sends `call`, which still lacks its options, or fails if it is null.
  void Ask(Message call, const std::string& token);
  void OnResponse(sd_bus_message* message, bool cancelled) override;

  const char* what_;  // For the error.
  OpenUrlDone done_;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_PORTAL_LINK_HPP_
