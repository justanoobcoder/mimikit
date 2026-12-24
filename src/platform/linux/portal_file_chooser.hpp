#ifndef MIMIKIT_PLATFORM_LINUX_PORTAL_FILE_CHOOSER_HPP_
#define MIMIKIT_PLATFORM_LINUX_PORTAL_FILE_CHOOSER_HPP_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <systemd/sd-bus.h>

#include "mimikit/app.hpp"
#include "platform/linux/portal_request.hpp"
#include "platform/linux/session_bus.hpp"
#include "platform/platform.hpp"

namespace mimikit {

// Returns the path of a file: URI, or empty if it is none.
std::string PathOfUri(std::string_view uri);

// One file dialog of the desktop portal.
class PortalFileChooser final : public PortalRequest {
 public:
  // Asks for the dialog. `parent` names the window it belongs to as the portal wants it, or is
  // empty.
  PortalFileChooser(const FileDialogOptions& options, const std::string& parent,
                    FileDialogDone done);

  void Tell() override;

 private:
  static int HandleVersion(sd_bus_message* message, void* data, sd_bus_error* error);

  // Makes the request, and sends it unless the version of the portal has to be known first.
  bool Call(const FileDialogOptions& options, const std::string& parent);
  void OnResponse(sd_bus_message* message, bool cancelled) override;

  FileDialogDone done_;
  Message request_;
  BusSlot version_;
  const std::vector<FileFilter> filters_;
  // The place of the filter that was set when the user chose, if the portal told.
  std::optional<size_t> filter_;
  std::vector<std::string> paths_;  // Empty if the user cancelled.
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_PORTAL_FILE_CHOOSER_HPP_
