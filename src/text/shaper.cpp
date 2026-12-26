#include "text/shaper.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

#include <fribidi.h>
#include <graphemebreak.h>
#include <hb-ot.h>
#include <hb.h>
#include <linebreak.h>

namespace mimikit {
namespace {

// Appends the canonical decomposition of `c`.
void Decompose(char32_t c, std::u32string& out) {
  hb_codepoint_t first = 0;
  hb_codepoint_t second = 0;
  if (!hb_unicode_decompose(hb_unicode_funcs_get_default(), c, &first, &second)) {
    out.push_back(c);
    return;
  }
  Decompose(first, out);
  if (second != 0) {
    Decompose(second, out);
  }
}

int CombiningClass(char32_t c) {
  return hb_unicode_combining_class(hb_unicode_funcs_get_default(), c);
}

// Returns the canonically composed form (NFC): the same text with as few marks apart as there can
// be, whatever their order. HarfBuzz only gets there if the font has a glyph for each mark that it
// would take a letter apart by.
std::u32string Compose(std::u32string_view code_points) {
  std::u32string apart;
  for (const char32_t c : code_points) {
    Decompose(c, apart);
  }
  // Marks of different classes may come in any order; this is the canonical one.
  const auto is_base = [](char32_t c) { return CombiningClass(c) == 0; };
  for (auto marks = apart.begin(); marks != apart.end();) {
    const auto next = std::find_if(marks, apart.end(), is_base);
    std::ranges::stable_sort(marks, next, {}, CombiningClass);
    marks = next == apart.end() ? next : std::next(next);
  }

  std::u32string composed;
  size_t starter = std::u32string::npos;
  for (const char32_t c : apart) {
    const int combining_class = CombiningClass(c);
    hb_codepoint_t both = 0;
    // A mark between the two keeps them apart unless it is of a lower class.
    if (starter != std::u32string::npos &&
        (starter + 1 == composed.size() || CombiningClass(composed.back()) < combining_class) &&
        hb_unicode_compose(hb_unicode_funcs_get_default(), composed[starter], c, &both)) {
      composed[starter] = both;
      continue;
    }
    if (combining_class == 0) {
      starter = composed.size();
    }
    composed.push_back(c);
  }
  return composed;
}

// Whether the font has a glyph for each of `code_points` that needs one.
bool HasGlyphs(hb_font_t* font, std::u32string_view code_points) {
  return std::ranges::all_of(code_points, [font](char32_t c) {
    hb_codepoint_t glyph = 0;
    return IsControl(c) || IsDefaultIgnorable(c) || hb_font_get_nominal_glyph(font, c, &glyph);
  });
}

// How many brackets the bidi algorithm keeps open (BD16); deeper ones are not paired here either,
// which also keeps the search for a match short.
constexpr size_t kMaxOpenBrackets = 63;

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
    if (bracket && FRIBIDI_IS_BRACKET_OPEN(brackets[i]) && open.size() < kMaxOpenBrackets) {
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

FriBidiParType ParagraphType(TextDirection direction) {
  switch (direction) {
    case TextDirection::kLeftToRight:
      return FRIBIDI_PAR_LTR;
    case TextDirection::kRightToLeft:
      return FRIBIDI_PAR_RTL;
    default:
      return FRIBIDI_PAR_ON;  // From the first letter with a direction.
  }
}

Bidi AnalyzeBidi(std::u32string_view text, TextDirection direction) {
  Bidi bidi{.brackets = std::vector<FriBidiBracketType>(text.size()),
            .levels = std::vector<uint8_t>(text.size()),
            .base_level = direction == TextDirection::kRightToLeft ? uint8_t{1} : uint8_t{0}};
  if (text.empty()) {
    return bidi;
  }
  const auto* chars = reinterpret_cast<const FriBidiChar*>(text.data());
  const auto length = static_cast<FriBidiStrIndex>(text.size());
  std::vector<FriBidiCharType> types(text.size());
  std::vector<FriBidiLevel> levels(text.size());
  fribidi_get_bidi_types(chars, length, types.data());
  fribidi_get_bracket_types(chars, length, types.data(), bidi.brackets.data());
  FriBidiParType base = ParagraphType(direction);
  // Zero only when out of memory; all letters are then left to right, in a paragraph of the
  // direction that was asked for.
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

  // Only the items on the line: a paragraph can have many items and many lines.
  std::vector<Piece> pieces;
  auto item = std::ranges::upper_bound(text.items, begin, {}, &TextItem::end);
  for (; item != text.items.end() && item->begin < end; ++item) {
    const size_t last = std::min(item->end, end);
    for (size_t i = std::max(item->begin, begin); i < last; ++i) {
      if (pieces.empty() || pieces.back().item != &*item || pieces.back().level != level(i)) {
        pieces.push_back({.item = &*item, .begin = i, .end = i, .level = level(i)});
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

Shaper::Shaper(FontProvider& provider) : provider_(provider) {
  init_graphemebreak();
  init_linebreak();
}

Shaper::~Shaper() = default;

std::expected<ItemizedText, Error> Shaper::Itemize(DecodedText text,
                                                   std::span<const TextStyleRun> styles,
                                                   TextDirection direction) {
  // The last style that begins at or before the paragraph.
  auto style =
    std::prev(std::ranges::upper_bound(styles, text.offsets.front(), {}, &TextStyleRun::begin));
  auto matched = provider_.Match(style->style.font);
  if (!matched) {
    return std::unexpected(matched.error());
  }
  std::shared_ptr<const FontFace> primary = *std::move(matched);  // Of `style`.
  ItemizedText itemized{.text = std::move(text), .primary = primary, .size = style->style.size};
  const std::u32string_view code_points = itemized.text.code_points;
  const size_t size = code_points.size();

  Bidi bidi = AnalyzeBidi(code_points, direction);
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
    const auto next = std::prev(
      std::upper_bound(style, styles.end(), itemized.text.offsets[begin],
                       [](size_t offset, const TextStyleRun& run) { return offset < run.begin; }));
    if (next->style.font != style->style.font) {
      matched = provider_.Match(next->style.font);
      if (!matched) {
        return std::unexpected(matched.error());
      }
      primary = *std::move(matched);
      font.reset();
    }
    style = next;
    font = PickFont(primary, style->style.font, code_points.substr(begin, end - begin), font);
    std::vector<TextItem>& items = itemized.items;
    if (items.empty() || items.back().font != font || items.back().size != style->style.size ||
        items.back().script != scripts[begin] ||
        itemized.levels[items.back().begin] != itemized.levels[begin]) {
      items.push_back({.begin = begin,
                       .end = end,
                       .font = font,
                       .size = style->style.size,
                       .script = scripts[begin]});
    }
    items.back().end = end;
    begin = end;
  }
  return itemized;
}

std::shared_ptr<const FontFace> Shaper::PickFont(const std::shared_ptr<const FontFace>& primary,
                                                 const FontQuery& query,
                                                 std::u32string_view cluster,
                                                 const std::shared_ptr<const FontFace>& previous) {
  std::u32string needed;
  for (const char32_t c : cluster) {
    if (c == '\t') {
      needed.push_back(' ');  // What it is shaped as.
    } else if (!IsControl(c) && !IsDefaultIgnorable(c)) {
      needed.push_back(c);
    }
  }
  if (needed.empty()) {
    return previous ? previous : primary;
  }
  const bool emoji = IsEmojiPresentation(cluster);
  if (!emoji && Covers(primary, needed)) {
    return primary;
  }
  if (auto found = provider_.Fallback(query, needed, emoji)) {
    return found;
  }
  // No emoji font has it, so the matched font will do.
  if (emoji && Covers(primary, needed)) {
    return primary;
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
  return primary;
}

bool Shaper::Covers(const std::shared_ptr<const FontFace>& face, std::u32string_view code_points) {
  hb_font_t* font = GetFont(face).font.get();
  return HasGlyphs(font, code_points) || HasGlyphs(font, Compose(code_points));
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

ShapedItems Shaper::ShapeItems(const ItemizedText& text) {
  ShapedItems items;
  items.reserve(text.items.size());
  for (const TextItem& item : text.items) {
    items.push_back(ShapePart(text, item, item.begin, item.end, text.levels[item.begin] % 2 != 0));
  }
  return items;
}

std::vector<ShapedRun> Shaper::ShapeLine(const ItemizedText& text, size_t begin, size_t end,
                                         const ShapedItems* whole) {
  std::vector<ShapedRun> runs;
  for (const Piece& piece : VisualPieces(text, begin, end)) {
    const TextItem& item = *piece.item;
    ShapedRun run{.font = item.font,
                  .size = item.size,
                  .right_to_left = piece.level % 2 != 0,
                  .metrics = Metrics(item.font, item.size),
                  .begin = text.text.offsets[piece.begin],
                  .end = text.text.offsets[piece.end]};
    if (whole && piece.begin == item.begin && piece.end == item.end &&
        piece.level % 2 == text.levels[item.begin] % 2) {
      run.glyphs = (*whole)[static_cast<size_t>(piece.item - text.items.data())];
    } else {
      run.glyphs = ShapePart(text, item, piece.begin, piece.end, run.right_to_left);
    }
    double advance = 0;  // A float would drift over a long run.
    for (const ShapedGlyph& glyph : run.glyphs) {
      advance += glyph.advance;
    }
    run.advance = static_cast<float>(advance);
    runs.push_back(std::move(run));
  }
  return runs;
}

std::vector<ShapedGlyph> Shaper::ShapePart(const ItemizedText& text, const TextItem& item,
                                           size_t begin, size_t end, bool right_to_left) {
  const Font& font = GetFont(item.font);
  hb_buffer_t* buffer = hb_buffer_create();
  const std::u32string_view code_points = text.text.code_points;
  for (size_t first = begin; first < end;) {
    size_t next = first + 1;
    while (next < end && !text.grapheme_end[next - 1]) {
      ++next;
    }
    // A font may have a letter but not the marks that it is typed with, in this order. It then
    // gets the composed letter, which stands where the whole grapheme cluster does.
    const std::u32string_view cluster = code_points.substr(first, next - first);
    if (cluster.size() > 1 && !HasGlyphs(font.font.get(), cluster)) {
      const std::u32string composed = Compose(cluster);
      if (HasGlyphs(font.font.get(), composed)) {
        for (const char32_t c : composed) {
          hb_buffer_add(buffer, c, static_cast<unsigned>(first - begin));
        }
        first = next;
        continue;
      }
    }
    for (; first < next; ++first) {
      // Fonts have no glyphs for controls. A tab takes the room of a space, and the others, as a
      // zero width space, none.
      char32_t c = code_points[first];
      if (c == '\t') {
        c = ' ';
      } else if (IsControl(c)) {
        c = 0x200B;
      }
      hb_buffer_add(buffer, c, static_cast<unsigned>(first - begin));
    }
  }
  hb_buffer_set_content_type(buffer, HB_BUFFER_CONTENT_TYPE_UNICODE);
  hb_buffer_set_direction(buffer, right_to_left ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
  hb_buffer_set_script(buffer, static_cast<hb_script_t>(item.script));
  hb_shape(font.font.get(), buffer, nullptr, 0);

  unsigned count = 0;
  const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buffer, &count);
  const hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buffer, &count);
  // Shaping is in font units, so nothing is rounded; only here does the size apply.
  const float scale = item.size / font.units_per_em;
  std::vector<ShapedGlyph> glyphs(count);
  for (unsigned i = 0; i < count; ++i) {
    glyphs[i] = {.id = infos[i].codepoint,
                 .cluster = text.text.offsets[begin + infos[i].cluster],
                 .advance = static_cast<float>(positions[i].x_advance) * scale,
                 .offset = {.x = static_cast<float>(positions[i].x_offset) * scale,
                            .y = static_cast<float>(-positions[i].y_offset) * scale}};
  }
  hb_buffer_destroy(buffer);
  return glyphs;
}

}  // namespace mimikit
