#ifndef MIMIKIT_PLATFORM_LINUX_PORTAL_FILE_CHOOSER_HPP_
#define MIMIKIT_PLATFORM_LINUX_PORTAL_FILE_CHOOSER_HPP_

#include <poll.h>

#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <systemd/sd-bus.h>

#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "platform/linux/session_bus.hpp"
#include "platform/platform.hpp"

namespace mimikit {

// Returns the path of a file: URI, or empty if it is none.
std::string PathOfUri(std::string_view uri);

// One file dialog of the desktop portal. The owner drives it as it does a SessionBus, until there
// is a result. It has a connection of its own, so destroying it also closes the dialog, and every
// answer that arrives is its own. Belongs to one thread.
class PortalFileChooser {
 public:
  // Asks for the dialog. `parent` names the window it belongs to as the portal wants it, or is
  // empty.
  PortalFileChooser(const FileDialogOptions& options, const std::string& parent);
  PortalFileChooser(const PortalFileChooser&) = delete;
  PortalFileChooser& operator=(const PortalFileChooser&) = delete;
  ~PortalFileChooser() = default;

  // Empty while the dialog is open.
  std::optional<FilesResult>& result() { return result_; }
  // The place of the filter that was set when the user chose, if the portal told.
  std::optional<size_t> filter() const { return filter_; }

  // As for a SessionBus.
  pollfd poll_fd() const;
  std::optional<SessionBus::Clock::time_point> deadline() const;
  void Process();

 private:
  static int HandleOwner(sd_bus_message* message, void* data, sd_bus_error* error);
  static int HandleVersion(sd_bus_message* message, void* data, sd_bus_error* error);
  static int HandleReply(sd_bus_message* message, void* data, sd_bus_error* error);
  static int HandleResponse(sd_bus_message* message, void* data, sd_bus_error* error);

  // Makes the request, and sends it unless the version of the portal has to be known first.
  bool Call(const FileDialogOptions& options, const std::string& parent);
  bool Send();
  // Only the first result counts.
  void Finish(FilesResult result);
  void Fail(const std::string& reason) {
    Finish(std::unexpected(Error{"cannot show the file dialog: " + reason}));
  }

  // Whether `reply` is an error, which is then the result.
  bool FailIfError(sd_bus_message* reply);

  std::unique_ptr<SessionBus> bus_;  // Null if there is none.
  BusSlot owner_;
  BusSlot response_;
  std::unique_ptr<sd_bus_message, UnrefMessage> request_;
  BusSlot version_;
  BusSlot call_;
  const std::vector<FileFilter> filters_;
  std::optional<size_t> filter_;
  std::optional<FilesResult> result_;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_PORTAL_FILE_CHOOSER_HPP_
