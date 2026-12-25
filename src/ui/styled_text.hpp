#ifndef MIMIKIT_UI_STYLED_TEXT_HPP_
#define MIMIKIT_UI_STYLED_TEXT_HPP_

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "mimikit/color.hpp"
#include "mimikit/widgets.hpp"
#include "text/shaper.hpp"

namespace mimikit {

// How a part of a text looks beside its glyphs. A change of it lays out nothing.
struct TextDecoration {
  size_t begin = 0;  // Bytes, on boundaries of grapheme clusters.
  size_t end = 0;
  float size = 0;                      // Of its letters, which the lines go by.
  std::optional<ThemedColor> color{};  // Without it, that of the whole text.
  std::optional<ThemedColor> background{};
  bool underline = false;
  bool strikethrough = false;

  bool operator==(const TextDecoration&) const = default;
};

// What a Text or a RichText shows.
struct StyledText {
  std::string text{};
  std::vector<TextStyleRun> styles{};         // As PreparedText takes them.
  std::vector<TextDecoration> decorations{};  // In order, only for the parts that have any.
};

// Returns `parts` as one text, where `base` is the style of what a part leaves open. A part that
// begins inside a grapheme cluster, as one with a mark first does, begins after it instead. With
// `clean`, tabs become spaces and control characters go, as in a TextEditor of several lines.
StyledText JoinParts(std::span<const TextPart> parts, const TextStyle& base, bool clean);

}  // namespace mimikit

#endif  // MIMIKIT_UI_STYLED_TEXT_HPP_
