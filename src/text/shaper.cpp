#include "text/shaper.hpp"

#include <algorithm>
#include <optional>
#include <utility>

#include <fribidi.h>
#include <graphemebreak.h>
#include <hb-ot.h>
#include <hb.h>
#include <linebreak.h>

namespace mimikit {
namespace {

// Returns whether a font needs no glyph for `c`: HarfBuzz hides these.
bool IsIgnorable(char32_t c) {
  const hb_unicode_general_category_t category =
    hb_unicode_general_category(hb_unicode_funcs_get_default(), c);
  return category == HB_UNICODE_GENERAL_CATEGORY_FORMAT ||
         category == HB_UNICODE_GENERAL_CATEGORY_CONTROL || c == 0x034F ||
         (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0100 && c <= 0xE01EF);
}

// Applies canonical composition, as HarfBuzz does for a font that only has the composed letter.
std::u32string Compose(std::u32string_view code_points) {
  std::u32string composed;
  for (const char32_t c : code_points) {
    hb_codepoint_t both = 0;
    if (!composed.empty() &&
        hb_unicode_compose(hb_unicode_funcs_get_default(), composed.back(), c, &both)) {
      composed.back() = both;
    } else {
      composed.push_back(c);
    }
  }
  return composed;
}

// Returns the script of each code point. Punctuation, spaces and marks take the script of the text
// before them, or after them at the start; a closing bracket takes that of its opening one.
std::vector<uint32_t> ResolveScripts(std::u32string_view text,
                                     const std::vector<FriBidiBracketType>& brackets) {
  struct Open {
    FriBidiBracketType bracket;
    hb_script_t script;
  };
  std::vector<Open> open;
  std::vector<uint32_t> scripts(text.size(), HB_SCRIPT_COMMON);
  hb_script_t current = HB_SCRIPT_COMMON;
  size_t unresolved = 0;  // How many at the start still wait for the first script.
  for (size_t i = 0; i < text.size(); ++i) {
    hb_script_t script = hb_unicode_script(hb_unicode_funcs_get_default(), text[i]);
    const bool weak =
      script == HB_SCRIPT_COMMON || script == HB_SCRIPT_INHERITED || script == HB_SCRIPT_UNKNOWN;
    const bool bracket = brackets[i] != FRIBIDI_NO_BRACKET;
    if (weak) {
      script = current;
      if (bracket && !FRIBIDI_IS_BRACKET_OPEN(brackets[i])) {
        const auto match =
          std::ranges::find(open.rbegin(), open.rend(), FRIBIDI_BRACKET_ID(brackets[i]),
                            [](const Open& o) { return FRIBIDI_BRACKET_ID(o.bracket); });
        if (match != open.rend()) {
          script = match->script;
          open.erase(std::prev(match.base()), open.end());
        }
      }
    }
    if (current == HB_SCRIPT_COMMON && script != HB_SCRIPT_COMMON) {
      std::fill_n(scripts.begin(), unresolved, script);
      for (Open& waiting : open) {
        waiting.script = script;
      }
    }
    current = script;
    if (current == HB_SCRIPT_COMMON) {
      ++unresolved;
    }
    if (bracket && FRIBIDI_IS_BRACKET_OPEN(brackets[i])) {
      open.push_back({.bracket = brackets[i], .script = current});
    }
    scripts[i] = current;
  }
  return scripts;
}

// The bidi analysis of a paragraph.
struct Bidi {
  std::vector<FriBidiBracketType> brackets;
  std::vector<uint8_t> levels;
  uint8_t base_level = 0;
};

Bidi AnalyzeBidi(std::u32string_view text) {
  Bidi bidi{.brackets = std::vector<FriBidiBracketType>(text.size()),
            .levels = std::vector<uint8_t>(text.size())};
  if (text.empty()) {
    return bidi;
  }
  const auto* chars = reinterpret_cast<const FriBidiChar*>(text.data());
  const auto length = static_cast<FriBidiStrIndex>(text.size());
  std::vector<FriBidiCharType> types(text.size());
  std::vector<FriBidiLevel> levels(text.size());
  fribidi_get_bidi_types(chars, length, types.data());
  fribidi_get_bracket_types(chars, length, types.data(), bidi.brackets.data());
  FriBidiParType base = FRIBIDI_PAR_ON;  // From the first letter with a direction.
  // Zero only when out of memory; everything is then left to right.
  if (fribidi_get_par_embedding_levels_ex(types.data(), bidi.brackets.data(), length, &base,
                                          levels.data()) != 0) {
    std::ranges::copy(levels, bidi.levels.begin());
    bidi.base_level = FRIBIDI_IS_RTL(base) ? 1 : 0;
  }
  return bidi;
}

// A part of an item that is on one line and has one level there.
struct Piece {
  const TextItem* item = nullptr;
  size_t begin = 0;
  size_t end = 0;
  uint8_t level = 0;
};

// Cuts a line into pieces, in visual order (rules L1 and L2 of the bidi algorithm).
std::vector<Piece> VisualPieces(const ItemizedText& text, size_t begin, size_t end) {
  // Spaces at the end of a line go to the end of the paragraph's direction.
  size_t trailing = end;
  while (trailing > begin && IsBreakingSpace(text.text.code_points[trailing - 1])) {
    --trailing;
  }
  const auto level = [&](size_t i) { return i < trailing ? text.levels[i] : text.base_level; };

  std::vector<Piece> pieces;
  for (const TextItem& item : text.items) {
    const size_t last = std::min(item.end, end);
    for (size_t i = std::max(item.begin, begin); i < last; ++i) {
      if (pieces.empty() || pieces.back().item != &item || pieces.back().level != level(i)) {
        pieces.push_back({.item = &item, .begin = i, .end = i, .level = level(i)});
      }
      pieces.back().end = i + 1;
    }
  }
  uint8_t highest = 0;
  for (const Piece& piece : pieces) {
    highest = std::max(highest, piece.level);
  }
  for (int reversed = highest; reversed > 0; --reversed) {
    const auto below = [reversed](const Piece& piece) {
      return std::cmp_less(piece.level, reversed);
    };
    for (auto first = pieces.begin(); first != pieces.end();) {
      first = std::find_if_not(first, pieces.end(), below);
      const auto last = std::find_if(first, pieces.end(), below);
      std::reverse(first, last);
      first = last;
    }
  }
  return pieces;
}

}  // namespace

void Shaper::FontDeleter::operator()(hb_font_t* font) const { hb_font_destroy(font); }

Shaper::Shaper(FontProvider& provider, size_t cache_capacity)
    : provider_(provider), cache_capacity_(std::max<size_t>(cache_capacity, 1)) {
  init_graphemebreak();
  init_linebreak();
}

Shaper::~Shaper() = default;

std::expected<ItemizedText, Error> Shaper::Itemize(DecodedText text, const FontQuery& query) {
  auto primary = provider_.Match(query);
  if (!primary) {
    return std::unexpected(primary.error());
  }
  ItemizedText itemized{.text = std::move(text), .primary = *std::move(primary)};
  const std::u32string_view code_points = itemized.text.code_points;
  const size_t size = code_points.size();

  Bidi bidi = AnalyzeBidi(code_points);
  const std::vector<uint32_t> scripts = ResolveScripts(code_points, bidi.brackets);
  itemized.levels = std::move(bidi.levels);
  itemized.base_level = bidi.base_level;

  std::vector<char> breaks(size);
  if (size > 0) {  // libunibreak reads the first code point without looking at the length.
    set_graphemebreaks_utf32(reinterpret_cast<const utf32_t*>(code_points.data()), size, "",
                             breaks.data());
  }
  itemized.grapheme_end.resize(size);
  for (size_t i = 0; i < size; ++i) {
    itemized.grapheme_end[i] = i + 1 == size || breaks[i] == GRAPHEMEBREAK_BREAK;
  }

  std::shared_ptr<const FontFace> font;
  for (size_t begin = 0; begin < size;) {
    size_t end = begin + 1;
    while (!itemized.grapheme_end[end - 1]) {
      ++end;
    }
    font = PickFont(itemized, query, code_points.substr(begin, end - begin), font);
    std::vector<TextItem>& items = itemized.items;
    if (items.empty() || items.back().font != font || items.back().script != scripts[begin] ||
        itemized.levels[items.back().begin] != itemized.levels[begin]) {
      items.push_back({.begin = begin, .end = end, .font = font, .script = scripts[begin]});
    }
    items.back().end = end;
    begin = end;
  }
  return itemized;
}

std::shared_ptr<const FontFace> Shaper::PickFont(const ItemizedText& text, const FontQuery& query,
                                                 std::u32string_view cluster,
                                                 const std::shared_ptr<const FontFace>& previous) {
  std::u32string needed;
  for (const char32_t c : cluster) {
    if (!IsIgnorable(c)) {
      needed.push_back(c);
    }
  }
  if (needed.empty()) {
    return previous ? previous : text.primary;
  }
  const bool emoji = IsEmojiPresentation(cluster);
  if (!emoji && Covers(text.primary, needed)) {
    return text.primary;
  }
  if (auto found = provider_.Fallback(query, needed, emoji)) {
    return found;
  }
  if (Covers(text.primary, needed)) {
    return text.primary;
  }
  if (const std::u32string composed = Compose(needed); composed != needed) {
    if (auto found = provider_.Fallback(query, composed, emoji)) {
      return found;
    }
  }
  // No font has all of it: a font with the base shows at least that.
  if (needed.size() > 1) {
    if (auto found = provider_.Fallback(query, needed.substr(0, 1), emoji)) {
      return found;
    }
  }
  return text.primary;
}

bool Shaper::Covers(const std::shared_ptr<const FontFace>& face, std::u32string_view code_points) {
  hb_font_t* font = GetFont(face).font.get();
  const auto has_all = [font](std::u32string_view text) {
    return std::ranges::all_of(text, [font](char32_t c) {
      hb_codepoint_t glyph = 0;
      // A tab is shaped as a space.
      return c == '\t' || hb_font_get_nominal_glyph(font, c, &glyph);
    });
  };
  return has_all(code_points) || has_all(Compose(code_points));
}

const Shaper::Font& Shaper::GetFont(const std::shared_ptr<const FontFace>& face) {
  if (const auto found = fonts_.find(face->id()); found != fonts_.end()) {
    return found->second;
  }
  const std::span<const std::byte> data = face->data();
  hb_blob_t* blob =
    hb_blob_create(reinterpret_cast<const char*>(data.data()), static_cast<unsigned>(data.size()),
                   HB_MEMORY_MODE_READONLY, nullptr, nullptr);
  const FontFaceOptions& options = face->options();
  hb_face_t* hb_face = hb_face_create(blob, static_cast<unsigned>(options.collection_index));
  Font font{.face = face,
            .font = std::unique_ptr<hb_font_t, FontDeleter>(hb_font_create(hb_face)),
            .units_per_em = static_cast<float>(hb_face_get_upem(hb_face))};
  // The font keeps the face, and the face the blob.
  hb_face_destroy(hb_face);
  hb_blob_destroy(blob);
  hb_ot_font_set_funcs(font.font.get());
  if (options.named_instance > 0) {
    hb_font_set_var_named_instance(font.font.get(),
                                   static_cast<unsigned>(options.named_instance - 1));
  }
  for (const FontVariation& variation : options.variations) {
    hb_font_set_variation(font.font.get(), variation.tag, variation.value);
  }
  return fonts_.emplace(face->id(), std::move(font)).first->second;
}

FontMetrics Shaper::Metrics(const std::shared_ptr<const FontFace>& face, float size) {
  const Font& font = GetFont(face);
  const float scale = size / font.units_per_em;
  hb_font_extents_t extents{};
  hb_font_get_h_extents(font.font.get(), &extents);
  return {.ascent = static_cast<float>(extents.ascender) * scale,
          .descent = static_cast<float>(-extents.descender) * scale,
          .line_gap = static_cast<float>(extents.line_gap) * scale};
}

std::vector<ShapedRun> Shaper::ShapeLine(const ItemizedText& text, size_t begin, size_t end,
                                         float size) {
  std::vector<ShapedRun> runs;
  for (const Piece& piece : VisualPieces(text, begin, end)) {
    const std::shared_ptr<const FontFace>& face = piece.item->font;
    ShapedRun run{.font = face,
                  .size = size,
                  .right_to_left = piece.level % 2 != 0,
                  .metrics = Metrics(face, size)};
    run.glyphs =
      ShapeCached({.text = text.text.code_points.substr(piece.begin, piece.end - piece.begin),
                   .face = face->id(),
                   .size = size,
                   .script = piece.item->script,
                   .right_to_left = run.right_to_left});
    for (ShapedGlyph& glyph : run.glyphs) {
      glyph.cluster = text.text.offsets[piece.begin + glyph.cluster];
      run.advance += glyph.advance;
    }
    runs.push_back(std::move(run));
  }
  return runs;
}

std::expected<std::vector<ShapedRun>, Error> Shaper::Shape(std::string_view text,
                                                           const FontQuery& query, float size) {
  auto itemized = Itemize(DecodeUtf8(text), query);
  if (!itemized) {
    return std::unexpected(itemized.error());
  }
  return ShapeLine(*itemized, 0, itemized->text.code_points.size(), size);
}

const std::vector<ShapedGlyph>& Shaper::ShapeCached(Key key) {
  if (const auto found = cache_.find(key); found != cache_.end()) {
    ++cache_hits_;
    ages_.splice(ages_.begin(), ages_, found->second.age);
    return found->second.glyphs;
  }
  ++cache_misses_;
  if (cache_.size() == cache_capacity_) {
    cache_.erase(cache_.find(*ages_.back()));
    ages_.pop_back();
  }
  std::vector<ShapedGlyph> glyphs = ShapeUncached(key);
  const auto added = cache_.emplace(std::move(key), Entry{.glyphs = std::move(glyphs)}).first;
  ages_.push_front(&added->first);
  added->second.age = ages_.begin();
  return added->second.glyphs;
}

std::vector<ShapedGlyph> Shaper::ShapeUncached(const Key& key) {
  // Itemize made the face's font already, so this only looks it up.
  const Font& font = fonts_.at(key.face);
  hb_buffer_t* buffer = hb_buffer_create();
  for (size_t i = 0; i < key.text.size(); ++i) {
    // Fonts have no glyph for a tab.
    hb_buffer_add(buffer, key.text[i] == '\t' ? U' ' : key.text[i], static_cast<unsigned>(i));
  }
  hb_buffer_set_content_type(buffer, HB_BUFFER_CONTENT_TYPE_UNICODE);
  hb_buffer_set_direction(buffer, key.right_to_left ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
  hb_buffer_set_script(buffer, static_cast<hb_script_t>(key.script));
  hb_shape(font.font.get(), buffer, nullptr, 0);

  unsigned count = 0;
  const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buffer, &count);
  const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buffer, &count);
  // Shaping is in font units, so nothing is rounded; only here does the size apply.
  const float scale = key.size / font.units_per_em;
  std::vector<ShapedGlyph> glyphs(count);
  for (unsigned i = 0; i < count; ++i) {
    glyphs[i] = {.id = infos[i].codepoint,
                 .cluster = infos[i].cluster,
                 .advance = static_cast<float>(positions[i].x_advance) * scale,
                 .offset = {.x = static_cast<float>(positions[i].x_offset) * scale,
                            .y = static_cast<float>(-positions[i].y_offset) * scale}};
  }
  hb_buffer_destroy(buffer);
  return glyphs;
}

}  // namespace mimikit
