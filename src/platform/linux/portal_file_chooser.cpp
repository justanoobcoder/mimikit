#include "platform/linux/portal_file_chooser.hpp"

#include <poll.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <systemd/sd-bus.h>

#include "mimikit/error.hpp"

namespace mimikit {
namespace {

struct UnrefMessage {
  void operator()(sd_bus_message* message) const { sd_bus_message_unref(message); }
};

// Reads the first of the "uris" among the results of a Response, which are an a{sv}. Empty if there
// is none.
std::string ReadUri(sd_bus_message* message) {
  if (sd_bus_message_enter_container(message, SD_BUS_TYPE_ARRAY, "{sv}") <= 0) {
    return {};
  }
  while (sd_bus_message_enter_container(message, SD_BUS_TYPE_DICT_ENTRY, "sv") > 0) {
    const char* key = nullptr;
    if (sd_bus_message_read(message, "s", &key) <= 0) {
      return {};
    }
    if (std::string_view(key) == "uris") {
      const char* uri = nullptr;
      const bool read = sd_bus_message_enter_container(message, SD_BUS_TYPE_VARIANT, "as") > 0 &&
                        sd_bus_message_enter_container(message, SD_BUS_TYPE_ARRAY, "s") > 0 &&
                        sd_bus_message_read(message, "s", &uri) > 0;
      return read ? uri : "";
    }
    if (sd_bus_message_skip(message, "v") < 0 || sd_bus_message_exit_container(message) < 0) {
      return {};
    }
  }
  return {};
}

}  // namespace

std::string PathOfUri(std::string_view uri) {
  constexpr std::string_view kScheme = "file://";
  if (!uri.starts_with(kScheme)) {
    return {};
  }
  uri.remove_prefix(kScheme.size());
  // What comes before the path is a host, which is this one.
  uri.remove_prefix(std::min(uri.find('/'), uri.size()));
  std::string path;
  for (std::size_t i = 0; i < uri.size(); ++i) {
    if (uri[i] != '%') {
      path += uri[i];
      continue;
    }
    const std::string_view digits = uri.substr(i + 1, 2);
    uint8_t byte = 0;
    const auto [end, error] =
      std::from_chars(digits.data(), digits.data() + digits.size(), byte, 16);
    // No path has a zero byte.
    if (digits.size() != 2 || error != std::errc() || end != digits.data() + 2 || byte == 0) {
      return {};
    }
    path += static_cast<char>(byte);
    i += 2;
  }
  return path;
}

PortalFileChooser::PortalFileChooser(const FileDialogOptions& options, const std::string& parent)
    : bus_(SessionBus::Open()) {
  // Subscribed first, so that no answer is lost.
  static constexpr const char* kResponse =
    "type='signal',sender='org.freedesktop.portal.Desktop',"
    "interface='org.freedesktop.portal.Request',member='Response'";
  static constexpr const char* kOwner =
    "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
    "member='NameOwnerChanged',arg0='org.freedesktop.portal.Desktop'";
  if (!bus_) {
    Fail("there is no session bus");
  } else if (!Match(kResponse, &HandleResponse, response_) ||
             !Match(kOwner, &HandleOwner, owner_) || !Call(options, parent)) {
    Fail("the request cannot be made");
  }
}

bool PortalFileChooser::Match(const char* rule, sd_bus_message_handler_t handler, BusSlot& slot) {
  sd_bus_slot* added = nullptr;
  // Without a handler for the answer, sd-bus closes the connection if the bus refuses the match.
  if (sd_bus_add_match_async(bus_->get(), &added, rule, handler, nullptr, this) < 0) {
    return false;
  }
  slot.reset(added);
  return true;
}

bool PortalFileChooser::Call(const FileDialogOptions& options, const std::string& parent) {
  sd_bus_message* made = nullptr;
  if (sd_bus_message_new_method_call(bus_->get(), &made, kPortalName, kPortalPath,
                                     "org.freedesktop.portal.FileChooser",
                                     options.save ? "SaveFile" : "OpenFile") < 0) {
    return false;
  }
  const std::unique_ptr<sd_bus_message, UnrefMessage> message(made);
  // These fail for text that is not UTF-8.
  if (sd_bus_message_append(made, "ss", parent.c_str(), options.title.c_str()) < 0 ||
      sd_bus_message_open_container(made, SD_BUS_TYPE_ARRAY, "{sv}") < 0 ||
      (!options.name.empty() &&
       sd_bus_message_append(made, "{sv}", "current_name", "s", options.name.c_str()) < 0) ||
      sd_bus_message_close_container(made) < 0) {
    return false;
  }
  sd_bus_slot* called = nullptr;
  if (sd_bus_call_async(bus_->get(), &called, made, &HandleReply, this, 0) < 0) {
    return false;
  }
  call_.reset(called);
  return true;
}

void PortalFileChooser::Finish(FileResult result) {
  if (!result_) {
    result_ = std::move(result);
  }
}

int PortalFileChooser::HandleOwner(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  const char* now = nullptr;
  if (sd_bus_message_skip(message, "ss") >= 0 && sd_bus_message_read(message, "s", &now) > 0 &&
      std::string_view(now).empty()) {
    static_cast<PortalFileChooser*>(data)->Fail("the desktop portal has stopped");
  }
  return 0;
}

int PortalFileChooser::HandleReply(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  // Otherwise it is the name of the request, whose Response follows.
  if (const sd_bus_error* error = sd_bus_message_get_error(message)) {
    static_cast<PortalFileChooser*>(data)->Fail(error->message != nullptr ? error->message
                                                                          : error->name);
  }
  return 0;
}

int PortalFileChooser::HandleResponse(sd_bus_message* message, void* data,
                                      sd_bus_error* /*error*/) {
  constexpr uint32_t kChosen = 0;
  constexpr uint32_t kCancelled = 1;
  auto* chooser = static_cast<PortalFileChooser*>(data);
  uint32_t response = 0;
  if (sd_bus_message_read(message, "u", &response) <= 0 || response > kCancelled) {
    chooser->Fail("the desktop portal gave up");
    return 0;
  }
  if (response != kChosen) {
    chooser->Finish(std::nullopt);
    return 0;
  }
  std::string path = PathOfUri(ReadUri(message));
  if (path.empty()) {
    chooser->Fail("the desktop portal gave no local file");
  } else {
    chooser->Finish(std::move(path));
  }
  return 0;
}

pollfd PortalFileChooser::poll_fd() const {
  return bus_ ? bus_->poll_fd() : pollfd{.fd = -1, .events = 0, .revents = 0};
}

std::optional<SessionBus::Clock::time_point> PortalFileChooser::deadline() const {
  // A result that is there from the start is not waited for.
  return result_ ? SessionBus::Clock::time_point{} : bus_->deadline();
}

void PortalFileChooser::Process() {
  if (result_) {
    return;
  }
  bus_->Process();
  if (bus_->get() == nullptr) {
    Fail("the session bus is gone");
  }
}

}  // namespace mimikit
