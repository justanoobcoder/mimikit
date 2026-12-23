#ifndef MIMIKIT_IMAGE_FAIL_HPP_
#define MIMIKIT_IMAGE_FAIL_HPP_

#include <expected>
#include <string>
#include <utility>

#include "mimikit/error.hpp"

namespace mimikit {

// Returns the error of an image that cannot be decoded.
inline std::unexpected<Error> Fail(std::string message) {
  return std::unexpected(Error{.message = std::move(message)});
}

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_FAIL_HPP_
