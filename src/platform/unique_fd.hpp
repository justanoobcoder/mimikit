#ifndef MIMIKIT_PLATFORM_UNIQUE_FD_HPP_
#define MIMIKIT_PLATFORM_UNIQUE_FD_HPP_

#include <expected>
#include <string>
#include <utility>

#include "mimikit/error.hpp"

namespace mimikit {

// Sole owner of a file descriptor, or of none.
class UniqueFd {
 public:
  UniqueFd() = default;
  explicit UniqueFd(int fd) : fd_(fd) {}
  UniqueFd(UniqueFd&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
  UniqueFd& operator=(UniqueFd&& other) noexcept {
    std::swap(fd_, other.fd_);  // `other` closes what this held.
    return *this;
  }
  ~UniqueFd();

  int get() const { return fd_; }  // -1 for none.

 private:
  int fd_ = -1;
};

// Opens a regular file to read it. May wait for a slow disk. The error starts with a small letter,
// to follow what was tried.
std::expected<UniqueFd, Error> OpenForReading(const std::string& path);

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_UNIQUE_FD_HPP_
