#include "text/glyph_rasterizer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_OUTLINE_H

namespace mimikit {
namespace {

struct LibraryDeleter {
  void operator()(FT_Library library) const { FT_Done_FreeType(library); }
};
struct FaceDeleter {
  void operator()(FT_Face face) const { FT_Done_Face(face); }
};
using UniqueFace = std::unique_ptr<FT_FaceRec_, FaceDeleter>;

// A face as opened for one `FontFace`. FreeType reads the data when it needs it, so `font` is
// declared first and outlives `face`.
struct OpenFace {
  std::shared_ptr<const FontFace> font{};
  UniqueFace face{};  // Null if the font cannot be read.
  Error error{};
};

std::unexpected<Error> Failure(const FontFace& font, std::string_view what, FT_Error code) {
  return std::unexpected(Error{"font '" + font.options().name + "': " + std::string(what) +
                               " (FreeType error " + std::to_string(code) + ")"});
}

std::unexpected<Error> TooLarge(const FontFace& font) {
  return std::unexpected(Error{"font '" + font.options().name + "': the glyph is too large"});
}

// Sets the axes of a variable font on top of the named instance. Other fonts ignore them.
std::expected<void, Error> ApplyVariations(FT_Library library, FT_Face face, const FontFace& font) {
  if (font.options().variations.empty() || !FT_HAS_MULTIPLE_MASTERS(face)) {
    return {};
  }
  FT_MM_Var* axes = nullptr;
  if (const FT_Error code = FT_Get_MM_Var(face, &axes); code != 0) {
    return Failure(font, "cannot read the variation axes", code);
  }
  std::vector<FT_Fixed> values(axes->num_axis);
  FT_Error code = FT_Get_Var_Design_Coordinates(face, axes->num_axis, values.data());
  if (code == 0) {
    for (const FontVariation& variation : font.options().variations) {
      for (FT_UInt i = 0; i < axes->num_axis; ++i) {
        if (axes->axis[i].tag == variation.tag) {
          values[i] = std::lround(variation.value * 65536);
        }
      }
    }
    code = FT_Set_Var_Design_Coordinates(face, axes->num_axis, values.data());
  }
  FT_Done_MM_Var(library, axes);
  if (code != 0) {
    return Failure(font, "cannot set the variations", code);
  }
  return {};
}

std::expected<UniqueFace, Error> Open(FT_Library library, const FontFace& font) {
  const FontFaceOptions& options = font.options();
  // The high half of FreeType's face index selects the named instance.
  const FT_Long index = options.collection_index + (FT_Long{options.named_instance} << 16);
  FT_Face raw = nullptr;
  if (const FT_Error code =
        FT_New_Memory_Face(library, reinterpret_cast<const FT_Byte*>(font.data().data()),
                           static_cast<FT_Long>(font.data().size()), index, &raw);
      code != 0) {
    return Failure(font, "cannot open", code);
  }
  UniqueFace face(raw);
  if (auto applied = ApplyVariations(library, raw, font); !applied) {
    return std::unexpected(applied.error());
  }
  return face;
}

// Copies a bitmap that FreeType made, turning its BGRA into RGBA.
std::expected<GlyphBitmap, Error> Copy(const FT_Bitmap& source, const FontFace& font) {
  GlyphBitmap result{.size = {source.width, source.rows},
                     .color = source.pixel_mode == FT_PIXEL_MODE_BGRA};
  if (source.width == 0 || source.rows == 0) {
    result.size = {};
    return result;
  }
  if (!result.color && source.pixel_mode != FT_PIXEL_MODE_GRAY) {
    return std::unexpected(
      Error{"font '" + font.options().name + "': unsupported glyph bitmap format"});
  }
  const std::size_t row = std::size_t{source.width} * (result.color ? 4 : 1);
  result.pixels.resize(row * source.rows);
  for (std::size_t y = 0; y < source.rows; ++y) {
    const uint8_t* from = source.buffer + (static_cast<std::ptrdiff_t>(y) * source.pitch);
    std::copy_n(from, row, result.pixels.data() + (y * row));
  }
  if (result.color) {
    for (std::size_t i = 0; i < result.pixels.size(); i += 4) {
      std::swap(result.pixels[i], result.pixels[i + 2]);
    }
  }
  return result;
}

// Resizes by averaging the source area that each target pixel covers. Colors are premultiplied,
// so their channels can be averaged one by one.
std::vector<uint8_t> Resample(const GlyphBitmap& source, PixelSize size) {
  const std::size_t channels = source.color ? 4 : 1;
  std::vector<uint8_t> result(std::size_t{size.width} * size.height * channels);
  const double step_x = static_cast<double>(source.size.width) / size.width;
  const double step_y = static_cast<double>(source.size.height) / size.height;
  std::size_t out = 0;
  for (uint32_t y = 0; y < size.height; ++y) {
    const double top = y * step_y;
    const double bottom = std::min<double>((y + 1) * step_y, source.size.height);
    for (uint32_t x = 0; x < size.width; ++x) {
      const double left = x * step_x;
      const double right = std::min<double>((x + 1) * step_x, source.size.width);
      std::array<double, 4> sum{};
      double area = 0;
      for (auto row = static_cast<std::size_t>(top); static_cast<double>(row) < bottom; ++row) {
        const double height = std::min<double>(bottom, row + 1) - std::max<double>(top, row);
        for (auto column = static_cast<std::size_t>(left); static_cast<double>(column) < right;
             ++column) {
          const double weight =
            height * (std::min<double>(right, column + 1) - std::max<double>(left, column));
          const std::size_t at = ((row * source.size.width) + column) * channels;
          for (std::size_t c = 0; c < channels; ++c) {
            sum[c] += weight * source.pixels[at + c];
          }
          area += weight;
        }
      }
      for (std::size_t c = 0; c < channels; ++c) {
        result[out++] = static_cast<uint8_t>(std::lround(sum[c] / area));
      }
    }
  }
  return result;
}

std::expected<GlyphBitmap, Error> RasterizeOutline(FT_Face face, const FontFace& font,
                                                   uint32_t glyph, float size, int quarter) {
  // At 72 dpi a point is a pixel.
  if (const FT_Error code = FT_Set_Char_Size(face, 0, std::lround(size * 64), 72, 72); code != 0) {
    return Failure(font, "cannot set the size", code);
  }
  // A quarter of a pixel in FreeType's 26.6 units.
  FT_Vector shift{quarter * 16, 0};
  FT_Set_Transform(face, nullptr, &shift);
  if (const FT_Error code =
        FT_Load_Glyph(face, glyph, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP | FT_LOAD_COLOR);
      code != 0) {
    return Failure(font, "cannot load a glyph", code);
  }
  FT_GlyphSlot slot = face->glyph;
  if (slot->format == FT_GLYPH_FORMAT_OUTLINE) {
    // Checked before rendering, which allocates the bitmap.
    FT_BBox box{};
    FT_Outline_Get_CBox(&slot->outline, &box);
    constexpr FT_Pos kLimit = FT_Pos{kMaxGlyphSide} * 64;
    if (box.xMax - box.xMin > kLimit || box.yMax - box.yMin > kLimit) {
      return TooLarge(font);
    }
  }
  if (const FT_Error code = FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL); code != 0) {
    return Failure(font, "cannot render a glyph", code);
  }
  // Rounding to whole pixels can add one to the size checked above.
  if (slot->bitmap.width > kMaxGlyphSide || slot->bitmap.rows > kMaxGlyphSide) {
    return TooLarge(font);
  }
  auto result = Copy(slot->bitmap, font);
  if (result) {
    result->left = slot->bitmap_left;
    result->top = -slot->bitmap_top;
  }
  return result;
}

// The smallest strike of at least `size` pixels, so that it is scaled down, or else the largest.
int BestStrike(FT_Face face, float size) {
  const FT_Pos wanted = std::lround(size * 64);
  int best = 0;
  for (int i = 1; i < face->num_fixed_sizes; ++i) {
    const FT_Pos current = face->available_sizes[best].y_ppem;
    const FT_Pos other = face->available_sizes[i].y_ppem;
    if (current < wanted ? other > current : other >= wanted && other < current) {
      best = i;
    }
  }
  return best;
}

std::expected<GlyphBitmap, Error> RasterizeStrike(FT_Face face, const FontFace& font,
                                                  uint32_t glyph, float size) {
  if (face->num_fixed_sizes <= 0) {
    return std::unexpected(Error{"font '" + font.options().name + "' has no glyphs to draw"});
  }
  const int strike = BestStrike(face, size);
  if (const FT_Error code = FT_Select_Size(face, strike); code != 0) {
    return Failure(font, "cannot select a strike", code);
  }
  if (const FT_Error code = FT_Load_Glyph(face, glyph, FT_LOAD_COLOR); code != 0) {
    return Failure(font, "cannot load a glyph", code);
  }
  FT_GlyphSlot slot = face->glyph;
  auto source = Copy(slot->bitmap, font);
  if (!source || source->size.width == 0) {
    return source;
  }
  const double scale = size * 64.0 / static_cast<double>(face->available_sizes[strike].y_ppem);
  const double width = std::max(std::round(source->size.width * scale), 1.0);
  const double height = std::max(std::round(source->size.height * scale), 1.0);
  if (width > kMaxGlyphSide || height > kMaxGlyphSide) {
    return TooLarge(font);
  }
  const PixelSize target{static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
  GlyphBitmap result{.size = target,
                     .left = static_cast<int>(std::lround(slot->bitmap_left * scale)),
                     .top = static_cast<int>(std::lround(-slot->bitmap_top * scale)),
                     .color = source->color};
  result.pixels = target == source->size ? std::move(source->pixels) : Resample(*source, target);
  return result;
}

}  // namespace

struct GlyphRasterizer::Impl {
  // The faces are destroyed before their library.
  std::unique_ptr<FT_LibraryRec_, LibraryDeleter> library;
  std::unordered_map<uint64_t, OpenFace> faces;  // By `FontFace::id`.

  // Returns the open face of `font`, opening it the first time. A failure is remembered.
  std::expected<FT_Face, Error> Face(const std::shared_ptr<const FontFace>& font) {
    auto [it, added] = faces.try_emplace(font->id());
    OpenFace& entry = it->second;
    if (added) {
      entry.font = font;
      if (auto face = Open(library.get(), *font); face) {
        entry.face = std::move(*face);
      } else {
        entry.error = face.error();
      }
    }
    if (!entry.face) {
      return std::unexpected(entry.error);
    }
    return entry.face.get();
  }
};

std::expected<std::unique_ptr<GlyphRasterizer>, Error> GlyphRasterizer::Create() {
  FT_Library library = nullptr;
  if (const FT_Error code = FT_Init_FreeType(&library); code != 0) {
    return std::unexpected(Error{"FreeType cannot start (error " + std::to_string(code) + ")"});
  }
  auto impl = std::make_unique<Impl>();
  impl->library.reset(library);
  return std::unique_ptr<GlyphRasterizer>(new GlyphRasterizer(std::move(impl)));
}

GlyphRasterizer::GlyphRasterizer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

GlyphRasterizer::~GlyphRasterizer() = default;

std::expected<bool, Error> GlyphRasterizer::IsScalable(
  const std::shared_ptr<const FontFace>& face) {
  auto opened = impl_->Face(face);
  if (!opened) {
    return std::unexpected(opened.error());
  }
  return FT_IS_SCALABLE(*opened);
}

std::expected<GlyphBitmap, Error> GlyphRasterizer::Rasterize(
  const std::shared_ptr<const FontFace>& face, uint32_t glyph, float size, int quarter) {
  auto opened = impl_->Face(face);
  if (!opened) {
    return std::unexpected(opened.error());
  }
  // Also true for NaN.
  if (!(size > 0)) {
    return GlyphBitmap{};
  }
  // Far above what a bitmap may be, and well inside what FreeType's fixed point holds.
  if (size > 4.0F * kMaxGlyphSide) {
    return TooLarge(*face);
  }
  if (FT_IS_SCALABLE(*opened)) {
    return RasterizeOutline(*opened, *face, glyph, size, quarter);
  }
  return RasterizeStrike(*opened, *face, glyph, size);
}

void GlyphRasterizer::ForgetUnused() {
  // A count of one is ours: nothing else can make a new reference from it.
  std::erase_if(impl_->faces, [](const auto& entry) { return entry.second.font.use_count() == 1; });
}

}  // namespace mimikit
