#include "text/unicode.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>

#include <graphemebreak.h>
#include <hb-ot.h>  // Not hb.h, which clang-tidy finds to include itself when it comes first.
#include <wordbreak.h>

namespace mimikit {
namespace {

struct Range {
  char32_t first = 0;
  char32_t last = 0;
};

// What HarfBuzz hides: Default_Ignorable_Code_Point without the Hangul fillers and the shorthand
// format controls, which fonts may want to draw. HarfBuzz does not offer the list.
constexpr auto kDefaultIgnorable = std::to_array<Range>({{0xAD, 0xAD},
                                                         {0x34F, 0x34F},
                                                         {0x61C, 0x61C},
                                                         {0x17B4, 0x17B5},
                                                         {0x180B, 0x180F},
                                                         {0x200B, 0x200F},
                                                         {0x202A, 0x202E},
                                                         {0x2060, 0x206F},
                                                         {0xFE00, 0xFE0F},
                                                         {0xFEFF, 0xFEFF},
                                                         {0xFFF0, 0xFFF8},
                                                         {0x1D173, 0x1D17A},
                                                         {0xE0000, 0xE0FFF}});

// Emoji_Presentation=Yes in emoji-data.txt of Unicode 18.0; none of the libraries tells.
constexpr auto kEmojiPresentation = std::to_array<Range>(
  {{0x231A, 0x231B},   {0x23E9, 0x23EC},   {0x23F0, 0x23F0},   {0x23F3, 0x23F3},
   {0x25FD, 0x25FE},   {0x2614, 0x2615},   {0x2648, 0x2653},   {0x267F, 0x267F},
   {0x2693, 0x2693},   {0x26A1, 0x26A1},   {0x26AA, 0x26AB},   {0x26BD, 0x26BE},
   {0x26C4, 0x26C5},   {0x26CE, 0x26CE},   {0x26D4, 0x26D4},   {0x26EA, 0x26EA},
   {0x26F2, 0x26F3},   {0x26F5, 0x26F5},   {0x26FA, 0x26FA},   {0x26FD, 0x26FD},
   {0x2705, 0x2705},   {0x270A, 0x270B},   {0x2728, 0x2728},   {0x274C, 0x274C},
   {0x274E, 0x274E},   {0x2753, 0x2755},   {0x2757, 0x2757},   {0x2795, 0x2797},
   {0x27B0, 0x27B0},   {0x27BF, 0x27BF},   {0x2B1B, 0x2B1C},   {0x2B50, 0x2B50},
   {0x2B55, 0x2B55},   {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E},
   {0x1F191, 0x1F19A}, {0x1F1E6, 0x1F1FF}, {0x1F201, 0x1F201}, {0x1F21A, 0x1F21A},
   {0x1F22F, 0x1F22F}, {0x1F232, 0x1F236}, {0x1F238, 0x1F23A}, {0x1F250, 0x1F251},
   {0x1F300, 0x1F320}, {0x1F32D, 0x1F335}, {0x1F337, 0x1F37C}, {0x1F37E, 0x1F393},
   {0x1F3A0, 0x1F3CA}, {0x1F3CF, 0x1F3D3}, {0x1F3E0, 0x1F3F0}, {0x1F3F4, 0x1F3F4},
   {0x1F3F8, 0x1F43E}, {0x1F440, 0x1F440}, {0x1F442, 0x1F4FC}, {0x1F4FF, 0x1F53D},
   {0x1F54B, 0x1F54E}, {0x1F550, 0x1F567}, {0x1F57A, 0x1F57A}, {0x1F595, 0x1F596},
   {0x1F5A4, 0x1F5A4}, {0x1F5FB, 0x1F64F}, {0x1F680, 0x1F6C5}, {0x1F6CC, 0x1F6CC},
   {0x1F6D0, 0x1F6D2}, {0x1F6D5, 0x1F6D9}, {0x1F6DC, 0x1F6DF}, {0x1F6EB, 0x1F6EC},
   {0x1F6F4, 0x1F6FC}, {0x1F7E0, 0x1F7EB}, {0x1F7F0, 0x1F7F0}, {0x1F90C, 0x1F93A},
   {0x1F93C, 0x1F945}, {0x1F947, 0x1F9FF}, {0x1FA70, 0x1FA7C}, {0x1FA80, 0x1FAC6},
   {0x1FAC8, 0x1FAC8}, {0x1FACC, 0x1FADD}, {0x1FADF, 0x1FAEB}, {0x1FAEF, 0x1FAFA}});

constexpr char32_t kReplacement = 0xFFFD;

struct Decoded {
  char32_t code_point = kReplacement;
  size_t length = 1;
};

// Decodes the sequence at the start of `text`, which is not empty. An invalid one is as long as
// the bytes that could still have started a valid one, as Unicode recommends.
Decoded DecodeOne(std::string_view text) {
  const auto lead = static_cast<uint8_t>(text[0]);
  if (lead < 0x80) {
    return {.code_point = lead, .length = 1};
  }
  if (lead < 0xC2 || lead > 0xF4) {
    return {};
  }
  size_t length = 2;
  if (lead >= 0xE0) {
    length = lead < 0xF0 ? 3 : 4;
  }
  char32_t code_point = lead & (0x7F >> length);
  // The second byte's range keeps out overlong forms, surrogates and values past U+10FFFF.
  uint8_t low = 0x80;
  uint8_t high = 0xBF;
  switch (lead) {
    case 0xE0:
      low = 0xA0;
      break;
    case 0xED:
      high = 0x9F;
      break;
    case 0xF0:
      low = 0x90;
      break;
    case 0xF4:
      high = 0x8F;
      break;
    default:
      break;
  }
  for (size_t i = 1; i < length; ++i) {
    if (i >= text.size()) {
      return {.length = i};
    }
    const auto byte = static_cast<uint8_t>(text[i]);
    if (byte < low || byte > high) {
      return {.length = i};
    }
    code_point = (code_point << 6) | (byte & 0x3F);
    low = 0x80;
    high = 0xBF;
  }
  return {.code_point = code_point, .length = length};
}

// Returns whether one of the ranges, in ascending order, has `c`.
bool InRanges(std::span<const Range> ranges, char32_t c) {
  const auto after = std::ranges::upper_bound(ranges, c, {}, &Range::first);
  return after != ranges.begin() && c <= std::prev(after)->last;
}

bool IsLetterOrDigit(char32_t c) {
  switch (hb_unicode_general_category(hb_unicode_funcs_get_default(), c)) {
    case HB_UNICODE_GENERAL_CATEGORY_LOWERCASE_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_MODIFIER_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_TITLECASE_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_UPPERCASE_LETTER:
    case HB_UNICODE_GENERAL_CATEGORY_DECIMAL_NUMBER:
    case HB_UNICODE_GENERAL_CATEGORY_LETTER_NUMBER:
    case HB_UNICODE_GENERAL_CATEGORY_OTHER_NUMBER:
      return true;
    default:
      return false;
  }
}

// Returns the small letter of `c`, for the capitals that decomposition leaves. HarfBuzz has no case
// mapping, and that of the C library follows the locale.
char32_t FoldLetter(char32_t c) {
  // D with stroke does not decompose, but is looked for as a d.
  if (c == 0x110 || c == 0x111) {
    return 'd';
  }
  // Basic Latin, Latin-1, Greek and Cyrillic.
  if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7) ||
      (c >= 0x391 && c <= 0x3AB && c != 0x3A2) || (c >= 0x410 && c <= 0x42F)) {
    return c + 0x20;
  }
  if (c >= 0x400 && c <= 0x40F) {
    return c + 0x50;
  }
  // H with stroke, L with stroke, Eng, the OE ligature and T with stroke.
  if (c == 0x126 || c == 0x141 || c == 0x14A || c == 0x152 || c == 0x166) {
    return c + 1;
  }
  return c == 0x3C2 ? 0x3C3 : c;  // The sigma at the end of a word.
}

// Appends the canonical decomposition of `c` to `folded`. `latin` says whether the last base letter
// was a Latin one, whose marks are left out.
void AppendFolded(char32_t c, std::u32string& folded, bool& latin) {
  hb_unicode_funcs_t* unicode = hb_unicode_funcs_get_default();
  hb_codepoint_t first = 0;
  hb_codepoint_t second = 0;
  if (hb_unicode_decompose(unicode, c, &first, &second)) {
    AppendFolded(first, folded, latin);
    if (second != 0) {
      AppendFolded(second, folded, latin);
    }
    return;
  }
  if (hb_unicode_general_category(unicode, c) == HB_UNICODE_GENERAL_CATEGORY_NON_SPACING_MARK) {
    if (latin) {
      return;
    }
  } else {
    latin = hb_unicode_script(unicode, c) == HB_SCRIPT_LATIN;
  }
  folded.push_back(FoldLetter(c));
}

}  // namespace

std::u32string FoldForSearch(std::string_view text) {
  std::u32string folded;
  bool latin = false;
  for (const char32_t c : DecodeUtf8(text).code_points) {
    AppendFolded(c, folded, latin);
  }
  return folded;
}

bool StartsWithFolded(std::string_view text, std::u32string_view folded) {
  std::u32string start;
  bool latin = false;
  for (size_t offset = 0; start.size() < folded.size() && folded.starts_with(start);) {
    if (offset >= text.size()) {
      return false;
    }
    const Decoded next = DecodeOne(text.substr(offset));
    offset += next.length;
    AppendFolded(next.code_point, start, latin);
  }
  return start.starts_with(folded);
}

bool IsControl(char32_t c) { return c < 0x20 || (c >= 0x7F && c <= 0x9F); }

bool IsNewline(char32_t c) {
  return (c >= '\n' && c <= '\r') || c == 0x85 || c == 0x2028 || c == 0x2029;
}

bool IsCodePointBoundary(std::string_view text, size_t offset) {
  return offset == 0 || offset >= text.size() ||
         (static_cast<unsigned char>(text[offset]) & 0xC0) != 0x80;
}

size_t FloorCodePoint(std::string_view text, size_t offset) {
  offset = std::min(offset, text.size());
  while (!IsCodePointBoundary(text, offset)) {
    --offset;
  }
  return offset;
}

bool IsDefaultIgnorable(char32_t c) { return InRanges(kDefaultIgnorable, c); }

DecodedText DecodeUtf8(std::string_view text) {
  DecodedText decoded;
  decoded.code_points.reserve(text.size());
  decoded.offsets.reserve(text.size() + 1);
  size_t offset = 0;
  while (offset < text.size()) {
    const Decoded next = DecodeOne(text.substr(offset));
    decoded.code_points.push_back(next.code_point);
    decoded.offsets.push_back(offset);
    offset += next.length;
  }
  decoded.offsets.push_back(offset);
  return decoded;
}

std::vector<size_t> GraphemeBoundaries(std::string_view text) {
  const DecodedText decoded = DecodeUtf8(text);
  const std::u32string& code_points = decoded.code_points;
  std::vector<size_t> boundaries = {0};
  if (code_points.empty()) {
    return boundaries;
  }
  std::vector<char> breaks(code_points.size());
  init_graphemebreak();
  set_graphemebreaks_utf32(reinterpret_cast<const utf32_t*>(code_points.data()), code_points.size(),
                           "", breaks.data());
  for (size_t i = 1; i <= code_points.size(); ++i) {
    if (i == code_points.size() || breaks[i - 1] == GRAPHEMEBREAK_BREAK) {
      boundaries.push_back(decoded.offsets[i]);
    }
  }
  return boundaries;
}

std::vector<WordSegment> WordSegments(std::string_view text) {
  const DecodedText decoded = DecodeUtf8(text);
  const std::u32string& code_points = decoded.code_points;
  std::vector<WordSegment> segments;
  if (code_points.empty()) {
    return segments;
  }
  std::vector<char> breaks(code_points.size());
  init_wordbreak();
  set_wordbreaks_utf32(reinterpret_cast<const utf32_t*>(code_points.data()), code_points.size(), "",
                       breaks.data());
  WordSegment segment;
  for (size_t i = 0; i < code_points.size(); ++i) {
    segment.is_word = segment.is_word || IsLetterOrDigit(code_points[i]);
    if (i + 1 == code_points.size() || breaks[i] == WORDBREAK_BREAK) {
      segment.end = decoded.offsets[i + 1];
      segments.push_back(segment);
      segment = {.begin = segment.end};
    }
  }
  return segments;
}

bool IsEmojiPresentation(std::u32string_view cluster) {
  for (const char32_t c : cluster) {
    if (c == 0xFE0E) {
      return false;
    }
    if (c == 0xFE0F || (c >= 0x1F3FB && c <= 0x1F3FF)) {
      return true;
    }
  }
  return !cluster.empty() && InRanges(kEmojiPresentation, cluster.front());
}

bool IsBreakingSpace(char32_t c) {
  // Not U+00A0, U+2007 and U+202F, which forbid a break.
  return c == ' ' || c == '\t' || c == 0x1680 || (c >= 0x2000 && c <= 0x200B && c != 0x2007) ||
         c == 0x205F || c == 0x3000;
}

}  // namespace mimikit
