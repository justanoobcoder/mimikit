#include "ui/styled_text.hpp"

#include <algorithm>
#include <utility>

#include "text/text_editor.hpp"
#include "text/unicode.hpp"

namespace mimikit {

StyledText JoinParts(std::span<const TextPart> parts, const TextStyle& base, bool clean) {
  StyledText joined;
  std::vector<size_t> ends;
  ends.reserve(parts.size());
  for (const TextPart& part : parts) {
    joined.text += clean ? TextEditor(part.text, LineMode::kSeveral).text() : part.text;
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
    if (part.color || part.background || part.underline || part.strikethrough) {
      joined.decorations.push_back({.begin = begin,
                                    .end = end,
                                    .size = style.size,
                                    .color = part.color,
                                    .background = part.background,
                                    .underline = part.underline,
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
