#include "platform/unique_fd.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <expected>
#include <string>
#include <system_error>

#include "mimikit/error.hpp"

namespace mimikit {

UniqueFd::~UniqueFd() {
  if (fd_ >= 0) {
    close(fd_);
  }
}

std::expected<UniqueFd, Error> OpenForReading(const std::string& path) {
  if (path.contains('\0')) {
    return std::unexpected(Error{"no path has a zero byte"});
  }
  // Without O_NONBLOCK, a pipe waits for its writer.
  UniqueFd file(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
  struct stat status{};
  if (file.get() < 0 || fstat(file.get(), &status) != 0) {
    return std::unexpected(Error{std::system_category().message(errno)});
  }
  if (!S_ISREG(status.st_mode)) {
    return std::unexpected(Error{"it is not a regular file"});
  }
  return file;
}

}  // namespace mimikit
