#include "platform/linux/portal_file_chooser.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <systemd/sd-bus.h>

#include "mimikit/app.hpp"
#include "mimikit/error.hpp"

namespace mimikit {
namespace {

constexpr const char* kInterface = "org.freedesktop.portal.FileChooser";

// Closes the innermost `count` containers of a message that is being written.
bool CloseContainers(sd_bus_message* message, int count) {
  for (int i = 0; i < count; ++i) {
    if (sd_bus_message_close_container(message) < 0) {
      return false;
    }
  }
  return true;
}

// Appends to the options of a call, which are an a{sv}. Fails for a path with a zero byte, which
// the portal would cut there.
bool AppendDirectory(sd_bus_message* message, const std::string& directory) {
  return !directory.contains('\0') &&
         sd_bus_message_open_container(message, SD_BUS_TYPE_DICT_ENTRY, "sv") >= 0 &&
         sd_bus_message_append(message, "s", "current_folder") >= 0 &&
         sd_bus_message_open_container(message, SD_BUS_TYPE_VARIANT, "ay") >= 0 &&
         // Bytes, as a path need not be UTF-8, with the terminating zero.
         sd_bus_message_append_array(message, 'y', directory.c_str(), directory.size() + 1) >= 0 &&
         CloseContainers(message, 2);
}

constexpr uint32_t kGlob = 0;  // The type of a pattern, rather than a MIME type.

// Appends a filter as a (sa(us)). Fails for text that is not UTF-8.
bool AppendFilter(sd_bus_message* message, const FileFilter& filter) {
  if (sd_bus_message_open_container(message, SD_BUS_TYPE_STRUCT, "sa(us)") < 0 ||
      sd_bus_message_append(message, "s", filter.name.c_str()) < 0 ||
      sd_bus_message_open_container(message, SD_BUS_TYPE_ARRAY, "(us)") < 0) {
    return false;
  }
  for (const std::string& pattern : filter.patterns) {
    if (sd_bus_message_append(message, "(us)", kGlob, pattern.c_str()) < 0) {
      return false;
    }
  }
  return CloseContainers(message, 2);
}

// As AppendDirectory.
bool AppendFilters(sd_bus_message* message, const std::vector<FileFilter>& filters) {
  return sd_bus_message_open_container(message, SD_BUS_TYPE_DICT_ENTRY, "sv") >= 0 &&
         sd_bus_message_append(message, "s", "filters") >= 0 &&
         sd_bus_message_open_container(message, SD_BUS_TYPE_VARIANT, "a(sa(us))") >= 0 &&
         sd_bus_message_open_container(message, SD_BUS_TYPE_ARRAY, "(sa(us))") >= 0 &&
         std::ranges::all_of(
           filters, [&](const FileFilter& filter) { return AppendFilter(message, filter); }) &&
         CloseContainers(message, 3);
}

// As AppendDirectory. `filter` must be one of those of AppendFilters.
bool AppendCurrentFilter(sd_bus_message* message, const FileFilter& filter) {
  return sd_bus_message_open_container(message, SD_BUS_TYPE_DICT_ENTRY, "sv") >= 0 &&
         sd_bus_message_append(message, "s", "current_filter") >= 0 &&
         sd_bus_message_open_container(message, SD_BUS_TYPE_VARIANT, "(sa(us))") >= 0 &&
         AppendFilter(message, filter) && CloseContainers(message, 2);
}

// Leaves the innermost `count` containers of a message that is being read.
bool ExitContainers(sd_bus_message* message, int count) {
  for (int i = 0; i < count; ++i) {
    if (sd_bus_message_exit_container(message) < 0) {
      return false;
    }
  }
  return true;
}

// What a Response tells of the choice.
struct Choice {
  std::vector<std::string> uris{};
  std::optional<FileFilter> filter{};
};

// Reads the value of "uris". Returns whether the message can be read on.
bool ReadUris(sd_bus_message* message, std::vector<std::string>& uris) {
  if (sd_bus_message_enter_container(message, SD_BUS_TYPE_VARIANT, "as") <= 0 ||
      sd_bus_message_enter_container(message, SD_BUS_TYPE_ARRAY, "s") <= 0) {
    return false;
  }
  const char* uri = nullptr;
  while (sd_bus_message_read(message, "s", &uri) > 0) {
    uris.emplace_back(uri);
  }
  return ExitContainers(message, 2);
}

// As ReadUris, for "current_filter".
bool ReadFilter(sd_bus_message* message, std::optional<FileFilter>& filter) {
  const char* text = nullptr;
  if (sd_bus_message_enter_container(message, SD_BUS_TYPE_VARIANT, "(sa(us))") <= 0 ||
      sd_bus_message_enter_container(message, SD_BUS_TYPE_STRUCT, "sa(us)") <= 0 ||
      sd_bus_message_read(message, "s", &text) <= 0 ||
      sd_bus_message_enter_container(message, SD_BUS_TYPE_ARRAY, "(us)") < 0) {
    return false;
  }
  FileFilter read{.name = text};
  uint32_t type = 0;
  while (sd_bus_message_read(message, "(us)", &type, &text) > 0) {
    read.patterns.emplace_back(text);
  }
  filter = std::move(read);
  return ExitContainers(message, 3);
}

// Reads the results of a Response, which are an a{sv}, as far as that is possible.
Choice ReadChoice(sd_bus_message* message) {
  Choice choice;
  if (sd_bus_message_enter_container(message, SD_BUS_TYPE_ARRAY, "{sv}") <= 0) {
    return choice;
  }
  while (sd_bus_message_enter_container(message, SD_BUS_TYPE_DICT_ENTRY, "sv") > 0) {
    const char* name = nullptr;
    if (sd_bus_message_read(message, "s", &name) <= 0) {
      break;
    }
    const std::string_view key = name;
    bool read = false;
    if (key == "uris") {
      read = ReadUris(message, choice.uris);
    } else if (key == "current_filter") {
      read = ReadFilter(message, choice.filter);
    } else {
      read = sd_bus_message_skip(message, "v") >= 0;
    }
    if (!read || !ExitContainers(message, 1)) {
      break;
    }
  }
  return choice;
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

PortalFileChooser::PortalFileChooser(const FileDialogOptions& options, const std::string& parent,
                                     FileDialogDone done)
    : done_(std::move(done)), filters_(options.filters) {
  if (Connect() && !Call(options, parent)) {
    Fail("the request cannot be made");
  }
}

bool PortalFileChooser::Call(const FileDialogOptions& options, const std::string& parent) {
  request_ = NewCall(kInterface, options.save ? "SaveFile" : "OpenFile");
  sd_bus_message* const made = request_.get();
  // These fail for text that is not UTF-8.
  if (made == nullptr ||
      sd_bus_message_append(made, "ss", parent.c_str(), options.title.c_str()) < 0 ||
      sd_bus_message_open_container(made, SD_BUS_TYPE_ARRAY, "{sv}") < 0 ||
      (!options.name.empty() &&
       sd_bus_message_append(made, "{sv}", "current_name", "s", options.name.c_str()) < 0) ||
      (options.multiple && sd_bus_message_append(made, "{sv}", "multiple", "b", 1) < 0) ||
      (options.choose_directory && sd_bus_message_append(made, "{sv}", "directory", "b", 1) < 0) ||
      (!options.directory.empty() && !AppendDirectory(made, options.directory)) ||
      (!options.filters.empty() && !AppendFilters(made, options.filters)) ||
      (options.filter && !AppendCurrentFilter(made, options.filters[*options.filter])) ||
      sd_bus_message_close_container(made) < 0) {
    return false;
  }
  if (!options.choose_directory) {
    return Send(made);
  }
  // An older portal ignores the option and would let the user choose a file.
  sd_bus_slot* asked = nullptr;
  if (sd_bus_call_method_async(bus(), &asked, kPortalName, kPortalPath,
                               "org.freedesktop.DBus.Properties", "Get", &HandleVersion, this, "ss",
                               kInterface, "version") < 0) {
    return false;
  }
  version_.reset(asked);
  return true;
}

int PortalFileChooser::HandleVersion(sd_bus_message* message, void* data, sd_bus_error* /*error*/) {
  constexpr uint32_t kFirstWithDirectories = 3;
  auto* chooser = static_cast<PortalFileChooser*>(data);
  uint32_t version = 0;
  if (chooser->FailIfError(message)) {
    return 0;
  }
  if (sd_bus_message_read(message, "v", "u", &version) <= 0 || version < kFirstWithDirectories) {
    chooser->Fail("the desktop portal is too old to choose a directory");
  } else if (!chooser->Send(chooser->request_.get())) {
    chooser->Fail("the request cannot be made");
  }
  return 0;
}

void PortalFileChooser::OnResponse(sd_bus_message* message, bool cancelled) {
  if (cancelled) {
    Finish();
    return;
  }
  const Choice choice = ReadChoice(message);
  if (choice.filter) {
    const auto same = std::ranges::find_if(filters_, [&](const FileFilter& filter) {
      return filter.name == choice.filter->name && filter.patterns == choice.filter->patterns;
    });
    if (same != filters_.end()) {
      filter_ = static_cast<size_t>(same - filters_.begin());
    }
  }
  paths_.reserve(choice.uris.size());
  for (const std::string& uri : choice.uris) {
    paths_.push_back(PathOfUri(uri));
  }
  // All or none, so that no file is left out without a word.
  if (paths_.empty() || std::ranges::contains(paths_, std::string())) {
    Fail("the desktop portal gave no local file");
  } else {
    Finish();
  }
}

void PortalFileChooser::Tell() {
  if (failure()) {
    done_(std::unexpected(Error{"cannot show the file dialog: " + *failure()}), filter_);
  } else {
    done_(std::move(paths_), filter_);
  }
}

}  // namespace mimikit
