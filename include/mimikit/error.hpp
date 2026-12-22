#ifndef MIMIKIT_ERROR_HPP_
#define MIMIKIT_ERROR_HPP_

#include <string>

namespace mimikit {

// Why an operation failed, in words meant for a log or a developer.
struct Error {
  std::string message;
};

}  // namespace mimikit

#endif  // MIMIKIT_ERROR_HPP_
