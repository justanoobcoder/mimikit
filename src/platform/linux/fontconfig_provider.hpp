#ifndef MIMIKIT_PLATFORM_LINUX_FONTCONFIG_PROVIDER_HPP_
#define MIMIKIT_PLATFORM_LINUX_FONTCONFIG_PROVIDER_HPP_

#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <fontconfig/fontconfig.h>

#include "core/font_face.hpp"
#include "mimikit/error.hpp"
#include "text/font_provider.hpp"

namespace mimikit {

// Finds fonts with fontconfig and maps their files into memory. Lookups are cached, including the
// ones that found nothing, so fonts installed later are only seen by a new provider.
class FontconfigProvider final : public FontProvider {
 public:
  // Loads the system's configuration, or `config_xml` (the contents of a fonts.conf) instead if it
  // is not empty. Scanning fonts that have no fontconfig cache yet is slow.
  static std::expected<std::unique_ptr<FontconfigProvider>, Error> Create(
    const std::string& config_xml = {});

  std::expected<std::shared_ptr<const FontFace>, Error> Match(const FontQuery& query) override;
  std::shared_ptr<const FontFace> Fallback(const FontQuery& query, std::u32string_view code_points,
                                           bool emoji) override;

 private:
  struct ConfigDeleter {
    void operator()(FcConfig* config) const { FcConfigDestroy(config); }
  };
  struct FontSetDeleter {
    void operator()(FcFontSet* set) const { FcFontSetDestroy(set); }
  };
  struct CharSetDeleter {
    void operator()(FcCharSet* set) const { FcCharSetDestroy(set); }
  };
  struct PatternDeleter {
    void operator()(FcPattern* pattern) const { FcPatternDestroy(pattern); }
  };
  using Pattern = std::unique_ptr<FcPattern, PatternDeleter>;
  using FontSet = std::unique_ptr<FcFontSet, FontSetDeleter>;
  class Mapping;
  // All fonts in the order of preference for a query; sorting is slow, and so is making its
  // pattern.
  struct Sorted {
    Pattern pattern{};
    FontSet set{};
    // What all fonts in the set have together, so that a character none has is found out at once.
    std::unique_ptr<FcCharSet, CharSetDeleter> covered{};
    // The face of each font in the set, once loaded; null if its file cannot be read.
    std::vector<std::optional<std::shared_ptr<const FontFace>>> faces{};
  };
  static constexpr size_t kMaxFallbacks = 4096;

  explicit FontconfigProvider(FcConfig* config) : config_(config) {}

  Pattern MakePattern(const std::string& families, const FontQuery& query) const;
  // Returns the face that a matched and prepared pattern names, mapping its file if needed.
  std::expected<std::shared_ptr<const FontFace>, Error> Load(const FcPattern* font);
  Sorted& Sort(const FontQuery& query, bool emoji);
  std::shared_ptr<const FontFace> FindFallback(const FontQuery& query,
                                               std::u32string_view code_points, bool emoji);

  std::unique_ptr<FcConfig, ConfigDeleter> config_;
  std::map<FontQuery, std::expected<std::shared_ptr<const FontFace>, Error>> matches_;
  std::map<std::tuple<FontQuery, std::u32string, bool>, std::shared_ptr<const FontFace>> fallbacks_;
  std::map<std::tuple<FontQuery, bool>, Sorted> sorted_;  // With or without emoji.
  // By file, fontconfig index and variations.
  std::map<std::tuple<std::string, int, std::string>, std::shared_ptr<const FontFace>> faces_;
  // Faces of one collection share its mapping; each face keeps it alive.
  std::map<std::string, std::shared_ptr<const Mapping>> mappings_;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_FONTCONFIG_PROVIDER_HPP_
