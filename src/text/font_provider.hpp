#ifndef MIMIKIT_TEXT_FONT_PROVIDER_HPP_
#define MIMIKIT_TEXT_FONT_PROVIDER_HPP_

#include <compare>
#include <expected>
#include <memory>
#include <string>
#include <string_view>

#include "core/font_face.hpp"
#include "mimikit/error.hpp"

namespace mimikit {

// Which font an app asks for.
struct FontQuery {
  // Empty for the default sans-serif. Of several, with commas between them, the first installed
  // one.
  std::string family{};
  int weight = 400;  // 100 (thin) to 900 (black), as in OpenType and CSS.
  bool italic = false;

  auto operator<=>(const FontQuery&) const = default;
};

// The platform's font database. UI thread only.
//
// The same font always comes back as the same FontFace object, so its id can be a cache key.
class FontProvider {
 public:
  FontProvider() = default;
  FontProvider(const FontProvider&) = delete;
  FontProvider& operator=(const FontProvider&) = delete;
  virtual ~FontProvider() = default;

  // Returns the installed font closest to `query`. Fails only if there is no usable font at all or
  // its file cannot be read.
  virtual std::expected<std::shared_ptr<const FontFace>, Error> Match(const FontQuery& query) = 0;

  // Returns a font that has all of `code_points`, as close to `query` as possible, or null if none
  // has them. With `emoji`, a color font is preferred, otherwise one without color.
  virtual std::shared_ptr<const FontFace> Fallback(const FontQuery& query,
                                                   std::u32string_view code_points, bool emoji) = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_FONT_PROVIDER_HPP_
