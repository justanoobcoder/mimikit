#ifndef MIMIKIT_PLATFORM_LINUX_FILE_URI_HPP_
#define MIMIKIT_PLATFORM_LINUX_FILE_URI_HPP_

#include <string>
#include <string_view>
#include <vector>

namespace mimikit {

// Returns the path of a file: URI, or empty if it is none.
std::string PathOfUri(std::string_view uri);

// Returns the paths of the local files in a text/uri-list, without its other lines.
std::vector<std::string> PathsOfUriList(std::string_view list);

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_FILE_URI_HPP_
