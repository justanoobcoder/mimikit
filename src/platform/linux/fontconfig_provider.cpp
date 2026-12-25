#include "platform/linux/fontconfig_provider.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

#include "platform/linux/system_fonts.hpp"

namespace mimikit {
namespace {

const FcChar8* ToFc(const char* text) { return reinterpret_cast<const FcChar8*>(text); }

// Returns the string of a property, or an empty one if the pattern lacks it.
std::string GetString(const FcPattern* pattern, const char* property) {
  FcChar8* value = nullptr;
  if (FcPatternGetString(pattern, property, 0, &value) != FcResultMatch) {
    return {};
  }
  return reinterpret_cast<const char*>(value);
}

// Parses the "wght=550,opsz=14" of FC_FONT_VARIATIONS. Malformed entries are skipped.
std::vector<FontVariation> ParseVariations(std::string_view text) {
  std::vector<FontVariation> variations;
  for (const auto part : std::views::split(text, ',')) {
    const std::string_view entry(part.begin(), part.end());
    if (entry.size() < 6 || entry[4] != '=') {
      continue;
    }
    FontVariation variation;
    for (const char c : entry.substr(0, 4)) {
      variation.tag = (variation.tag << 8) | static_cast<uint8_t>(c);
    }
    if (std::from_chars(entry.data() + 5, entry.data() + entry.size(), variation.value).ec ==
        std::errc{}) {
      variations.push_back(variation);
    }
  }
  return variations;
}

// Adds the families of `list`, which has commas between them, in their order.
void AddFamilies(FcPattern* pattern, std::string_view list) {
  for (const auto part : std::views::split(list, ',')) {
    std::string_view name(part);
    const size_t begin = name.find_first_not_of(' ');
    if (begin == std::string_view::npos) {
      continue;
    }
    name = name.substr(begin, name.find_last_not_of(' ') + 1 - begin);
    FcPatternAddString(pattern, FC_FAMILY, ToFc(std::string(name).c_str()));
  }
}

// HarfBuzz only reads SFNT files: TrueType and OpenType, not WOFF, PCF, BDF or Type 1.
bool IsSfnt(const FcPattern* font) { return GetString(font, FC_FONT_WRAPPER) == "SFNT"; }

bool HasAll(const FcCharSet* charset, std::u32string_view code_points) {
  return std::ranges::all_of(code_points,
                             [charset](char32_t c) { return FcCharSetHasChar(charset, c); });
}

bool Covers(const FcPattern* font, std::u32string_view code_points) {
  FcCharSet* charset = nullptr;
  if (FcPatternGetCharSet(font, FC_CHARSET, 0, &charset) != FcResultMatch) {
    return false;
  }
  return HasAll(charset, code_points);
}

bool HasColor(const FcPattern* font) {
  FcBool color = FcFalse;
  return FcPatternGetBool(font, FC_COLOR, 0, &color) == FcResultMatch && color != FcFalse;
}

}  // namespace

// A whole file mapped read-only.
class FontconfigProvider::Mapping {
 public:
  static std::expected<std::shared_ptr<const Mapping>, Error> Open(const std::string& path) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
      return std::unexpected(Error{"cannot open " + path + ": " + std::strerror(errno)});
    }
    struct stat status{};
    void* data = MAP_FAILED;
    if (fstat(fd, &status) == 0 && status.st_size > 0) {
      data = mmap(nullptr, status.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    }
    close(fd);
    if (data == MAP_FAILED) {
      return std::unexpected(Error{"cannot map " + path});
    }
    // Not make_shared: the constructor is private.
    return std::shared_ptr<const Mapping>(new Mapping(data, status.st_size));
  }
  Mapping(const Mapping&) = delete;
  Mapping& operator=(const Mapping&) = delete;
  ~Mapping() { munmap(data_, size_); }

  std::span<const std::byte> data() const { return {static_cast<const std::byte*>(data_), size_}; }

 private:
  Mapping(void* data, size_t size) : data_(data), size_(size) {}

  void* data_;
  size_t size_;
};

std::expected<std::unique_ptr<FontconfigProvider>, Error> FontconfigProvider::Create(
  const std::string& config_xml) {
  FcConfig* config = nullptr;
  if (config_xml.empty()) {
    config = FcInitLoadConfigAndFonts();
  } else {
    config = FcConfigCreate();
    if (config && (!FcConfigParseAndLoadFromMemory(config, ToFc(config_xml.c_str()), FcTrue) ||
                   !FcConfigBuildFonts(config))) {
      FcConfigDestroy(config);
      config = nullptr;
    }
  }
  if (!config) {
    return std::unexpected(Error{"cannot load the fontconfig configuration"});
  }
  return std::unique_ptr<FontconfigProvider>(new FontconfigProvider(config));
}

std::expected<std::shared_ptr<const FontFace>, Error> FontconfigProvider::Match(
  const FontQuery& query) {
  if (const auto found = matches_.find(query); found != matches_.end()) {
    return found->second;
  }
  const Pattern pattern = MakePattern(query.family, query);
  FcResult result = FcResultNoMatch;
  const Pattern font(FcFontMatch(config_.get(), pattern.get(), &result));
  std::expected<std::shared_ptr<const FontFace>, Error> face =
    std::unexpected(Error{"no usable font is installed"});
  if (font && IsSfnt(font.get())) {
    face = Load(font.get());
  } else if (auto first = FindFallback(query, {}, false)) {
    // The closest font is of a kind that cannot be read, so the closest one that can.
    face = std::move(first);
  }
  return matches_.emplace(query, std::move(face)).first->second;
}

std::shared_ptr<const FontFace> FontconfigProvider::Fallback(const FontQuery& query,
                                                             std::u32string_view code_points,
                                                             bool emoji) {
  auto key = std::tuple(query, std::u32string(code_points), emoji);
  if (const auto found = fallbacks_.find(key); found != fallbacks_.end()) {
    return found->second;
  }
  // Any text can ask for new clusters, so this cache alone is bounded. Starting over is enough:
  // only text with thousands of them fills it, and a lookup is cheap once the fonts are sorted.
  if (fallbacks_.size() == kMaxFallbacks) {
    fallbacks_.clear();
  }
  auto face = FindFallback(query, code_points, emoji);
  return fallbacks_.emplace(std::move(key), std::move(face)).first->second;
}

FontconfigProvider::Sorted& FontconfigProvider::Sort(const FontQuery& query, bool emoji) {
  Sorted& sorted = sorted_[{query, emoji}];
  if (!sorted.set) {
    sorted.pattern = MakePattern(emoji ? "emoji" : query.family, query);
    FcResult result = FcResultNoMatch;
    // Without trimming: a trimmed set drops fonts whose characters earlier ones already have, and
    // those may be the only ones with all of a cluster.
    FcCharSet* covered = nullptr;
    sorted.set.reset(FcFontSort(config_.get(), sorted.pattern.get(), FcFalse, &covered, &result));
    sorted.covered.reset(covered);
    if (sorted.set) {
      sorted.faces.resize(sorted.set->nfont);
    }
  }
  return sorted;
}

std::shared_ptr<const FontFace> FontconfigProvider::FindFallback(const FontQuery& query,
                                                                 std::u32string_view code_points,
                                                                 bool emoji) {
  Sorted& sorted = Sort(query, emoji);
  if (!sorted.set || !HasAll(sorted.covered.get(), code_points)) {
    return nullptr;
  }
  const std::span fonts(sorted.set->fonts, sorted.set->nfont);
  // First the fonts with the presentation asked for, then any.
  for (const bool any : {false, true}) {
    for (size_t i = 0; i < fonts.size(); ++i) {
      if ((!any && HasColor(fonts[i]) != emoji) || !IsSfnt(fonts[i]) ||
          !Covers(fonts[i], code_points)) {
        continue;
      }
      std::optional<std::shared_ptr<const FontFace>>& face = sorted.faces[i];
      if (!face) {
        const Pattern font(FcFontRenderPrepare(config_.get(), sorted.pattern.get(), fonts[i]));
        auto loaded = font ? Load(font.get()) : std::unexpected(Error{});
        face = loaded ? *std::move(loaded) : nullptr;
      }
      // A file that cannot be read should not hide the next font that can.
      if (*face) {
        return *face;
      }
    }
  }
  return nullptr;
}

FontconfigProvider::Pattern FontconfigProvider::MakePattern(const std::string& families,
                                                            const FontQuery& query) const {
  Pattern pattern(FcPatternCreate());
  AddFamilies(pattern.get(), families);
  // What a family nobody has falls back to; system configurations also add it.
  FcPatternAddString(pattern.get(), FC_FAMILY, ToFc("sans-serif"));
  // Otherwise a named instance close to the weight wins over the variable font that has it exactly.
  FcPatternAddBool(pattern.get(), FC_VARIABLE, FcDontCare);
  FcPatternAddDouble(pattern.get(), FC_WEIGHT, FcWeightFromOpenTypeDouble(query.weight));
  FcPatternAddInteger(pattern.get(), FC_SLANT, query.italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
  FcConfigSubstitute(config_.get(), pattern.get(), FcMatchPattern);
  // Not FcDefaultSubstitute, which loads and reads the global configuration.
  FcConfigSetDefaultSubstitute(config_.get(), pattern.get());
  return pattern;
}

std::expected<std::shared_ptr<const FontFace>, Error> FontconfigProvider::Load(
  const FcPattern* font) {
  const std::string path = GetString(font, FC_FILE);
  int index = 0;
  static_cast<void>(FcPatternGetInteger(font, FC_INDEX, 0, &index));
  const std::string variations = GetString(font, FC_FONT_VARIATIONS);

  auto key = std::tuple(path, index, variations);
  if (const auto found = faces_.find(key); found != faces_.end()) {
    return found->second;
  }
  std::shared_ptr<const Mapping>& shared = mappings_[path];
  if (!shared) {
    auto opened = Mapping::Open(path);
    if (!opened) {
      return std::unexpected(opened.error());
    }
    shared = *std::move(opened);
  }
  std::shared_ptr<const Mapping> mapping = shared;
  const std::span<const std::byte> data = mapping->data();
  // As FreeType numbers them: the face in the low 16 bits, the named instance above.
  auto face = FontFace::Create(data, [mapping = std::move(mapping)] {},
                               {.collection_index = index & 0xFFFF,
                                .named_instance = (index >> 16) & 0x7FFF,
                                .variations = ParseVariations(variations),
                                .name = path});
  return faces_.emplace(std::move(key), std::move(face)).first->second;
}

std::expected<std::unique_ptr<FontProvider>, Error> CreateSystemFonts() {
  return FontconfigProvider::Create();
}

}  // namespace mimikit
