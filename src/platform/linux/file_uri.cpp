#include "platform/linux/file_uri.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace mimikit {

std::string PathOfUri(std::string_view uri) {
  constexpr std::string_view kScheme = "file://";
  // No path has a zero byte, and what opens the file would only see what is before it.
  if (!uri.starts_with(kScheme) || uri.contains('\0')) {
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
    if (digits.size() != 2 || error != std::errc() || end != digits.data() + 2 || byte == 0) {
      return {};
    }
    path += static_cast<char>(byte);
    i += 2;
  }
  return path;
}

std::vector<std::string> PathsOfUriList(std::string_view list) {
  std::vector<std::string> paths;
  while (!list.empty()) {
    const std::string_view line = list.substr(0, list.find_first_of("\r\n"));
    list.remove_prefix(std::min(line.size() + 1, list.size()));
    // Neither a comment nor an empty line has a path.
    if (std::string path = PathOfUri(line); !path.empty()) {
      paths.push_back(std::move(path));
    }
  }
  return paths;
}

}  // namespace mimikit
