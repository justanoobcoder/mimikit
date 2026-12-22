#ifndef MIMIKIT_TESTS_TEST_FONTS_HPP_
#define MIMIKIT_TESTS_TEST_FONTS_HPP_

#include <memory>
#include <string>

#include "platform/linux/fontconfig_provider.hpp"

namespace mimikit {

// Returns a provider that sees only the fixed fonts in $MIMIKIT_TEST_FONTS, with DejaVu Sans as the
// default, or null if the variable is not set. Scanning them takes a while, so tests share one.
FontconfigProvider* TestFonts();

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_TEST_FONTS_HPP_
