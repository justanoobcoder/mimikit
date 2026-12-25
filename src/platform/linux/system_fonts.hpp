#ifndef MIMIKIT_PLATFORM_LINUX_SYSTEM_FONTS_HPP_
#define MIMIKIT_PLATFORM_LINUX_SYSTEM_FONTS_HPP_

#include <expected>
#include <memory>

#include "mimikit/error.hpp"
#include "text/font_provider.hpp"

namespace mimikit {

// Returns a FontconfigProvider with the configuration of the system. For the library for tests,
// which would have to link with fontconfig if it included the header of that class.
std::expected<std::unique_ptr<FontProvider>, Error> CreateSystemFonts();

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_SYSTEM_FONTS_HPP_
