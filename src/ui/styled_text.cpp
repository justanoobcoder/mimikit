#include "ui/styled_text.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

#include "text/text_editor.hpp"
#include "text/unicode.hpp"

namespace mimikit {

StyledText JoinParts(std::span<const TextPart> parts, const TextStyle& base, bool clean,
                     bool links) {
  StyledText joined;
  std::vector<size_t> ends;
  ends.reserve(parts.size());
  bool after_return = false;
  for (const TextPart& part : parts) {
    std::string_view text = part.text;
    // A line break of two characters may be in two parts, which are cleaned one by one.
    if (after_return && text.starts_with('\n')) {
      text.remove_prefix(1);
    }
    if (clean) {
      joined.text += TextEditor(text, LineMode::kSeveral).text();
      after_return = part.text.empty() ? after_return : part.text.ends_with('\r');
    } else {
      joined.text += text;
    }
    ends.push_back(joined.text.size());
  }
  const std::vector<size_t> boundaries = GraphemeBoundaries(joined.text);
  size_t begin = 0;
  for (size_t i = 0; i < parts.size(); ++i) {
    const TextPart& part = parts[i];
    const size_t end = *std::ranges::lower_bound(boundaries, ends[i]);
    if (begin == end) {
      continue;
    }
    const TextStyle style{.font = {.family = part.family.value_or(base.font.family),
                                   .weight = part.weight.value_or(base.font.weight),
                                   .italic = part.italic.value_or(base.font.italic)},
                          .size = part.size.value_or(base.size)};
    if (joined.styles.empty() || joined.styles.back().style != style) {
      joined.styles.push_back({.begin = begin, .style = style});
    }
    const bool is_link = links && !part.link.empty();
    if (is_link) {
      if (!joined.links.empty() && joined.links.back().end == begin &&
          joined.links.back().target == part.link) {
        joined.links.back().end = end;
      } else {
        joined.links.push_back({.begin = begin, .end = end, .target = part.link});
      }
    }
    const std::optional<ThemedColor> color =
      is_link && !part.color ? ThemedColor(ThemeColor::kLink) : part.color;
    const bool underline = part.underline.value_or(is_link);
    if (color || part.background || underline || part.strikethrough) {
      joined.decorations.push_back({.begin = begin,
                                    .end = end,
                                    .size = style.size,
                                    .color = color,
                                    .background = part.background,
                                    .underline = underline,
                                    .strikethrough = part.strikethrough});
    }
    begin = end;
  }
  if (joined.styles.empty()) {
    joined.styles.push_back({.style = base});
  }
  return joined;
}

}  // namespace mimikit
