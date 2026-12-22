#ifndef MIMIKIT_TESTS_TEST_FONTS_HPP_
#define MIMIKIT_TESTS_TEST_FONTS_HPP_

#include <memory>
#include <string>
#include <string_view>

#include "core/font_face.hpp"
#include "platform/linux/fontconfig_provider.hpp"

namespace mimikit {

// The fixed fonts in $MIMIKIT_TEST_FONTS. A test that uses them fails if it is not set.

// Returns a provider that sees only those fonts, with DejaVu Sans as the default. Scanning them
// takes a while, so tests share one.
FontconfigProvider& TestFonts();

// Reads one of the files into a face, without fontconfig.
std::shared_ptr<const FontFace> LoadTestFont(const std::string& file, FontFaceOptions options = {});

// Returns whether `face` comes from the file with this name.
bool IsFile(const std::shared_ptr<const FontFace>& face, std::string_view file);

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_TEST_FONTS_HPP_
