#include "image/svg_styles.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <optional>
#include <utility>

namespace mimikit {
namespace {

// How deep lunasvg may be made to go from one selector into another, as in :not(:not(a)).
constexpr int kMaxSelectorNesting = 16;

// How many bytes of declarations lunasvg may be made to copy, once for each selector of their rule.
constexpr size_t kMaxStyleCopies = size_t{1} << 22;

bool IsNameStart(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
}

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool IsName(char c) { return IsNameStart(c) || IsDigit(c); }

// The next two take as the functions of svgparserutils.h do too.

bool SkipAndSpaces(std::string_view& text, std::string_view wanted) {
  if (!Skip(text, wanted)) {
    return false;
  }
  SkipSpaces(text);
  return true;
}

void SkipSpacesOrDelimiter(std::string_view& text, std::string_view delimiter) {
  if (!text.empty() && !kSpace.contains(text.front()) && !delimiter.contains(text.front())) {
    return;
  }
  if (SkipSpaces(text) && Skip(text, delimiter)) {
    SkipSpaces(text);
  }
}

// Takes an identifier of CSS. Empty if there is none.
std::string_view TakeName(std::string_view& text) {
  size_t length = 0;
  if (!text.empty() && IsNameStart(text.front())) {
    while (length < text.size() && IsName(text[length])) {
      ++length;
    }
  }
  const std::string_view name = text.substr(0, length);
  text.remove_prefix(length);
  return name;
}

// Adds what matters of one declaration.
void AddProperty(std::string_view name, std::string_view value, SvgStyle& style) {
  AddSvgValueBytes(name, value, style);
  if (name == "fill" || name == "stroke") {
    AddSvgUrls(value, SvgReferenceKind::kPaint, style.references);
  } else if (name == "clip-path") {
    AddSvgUrls(value, SvgReferenceKind::kClip, style.references);
  } else if (name == "mask") {
    AddSvgUrls(value, SvgReferenceKind::kMask, style.references);
  } else if (name == "marker-start" || name == "marker-end") {
    AddSvgUrls(value, SvgReferenceKind::kMarker, style.references);
  } else if (name == "marker-mid") {
    AddSvgUrls(value, SvgReferenceKind::kMarkerMid, style.references);
  } else if (name == "opacity") {
    style.translucent = style.translucent || IsSvgTranslucent(value);
  }
}

// lunasvg's parseDeclarations: takes a block from the '{'. False where it gives up.
bool ParseDeclarations(std::string_view& text, SvgStyle& style) {
  if (!Skip(text, "{")) {
    return false;
  }
  SkipSpaces(text);
  do {
    const std::string_view name = TakeName(text);
    SkipSpaces(text);
    if (name.empty() || !Skip(text, ":")) {
      return false;
    }
    SkipSpaces(text);
    // Neither quotes nor parentheses keep these from ending a value.
    const size_t end = std::min(text.find_first_of("!;}"), text.size());
    const std::string_view value = text.substr(0, end);
    text.remove_prefix(end);
    if (Skip(text, "!")) {
      SkipSpaces(text);
      if (!Skip(text, "important")) {
        return false;
      }
    }
    AddProperty(name, value, style);
    // Nothing has to stand between two declarations.
    SkipSpacesOrDelimiter(text, ";");
  } while (!text.empty() && text.front() != '}');
  return Skip(text, "}");
}

// lunasvg's parseSelector and what it calls. The functions take a part of a selector from the start
// of `text`, and return false where lunasvg gives up.
class SelectorParser {
 public:
  // Takes selectors with commas between them, and appends their last compounds to `selectors`.
  bool ParseList(std::string_view& text, std::vector<SvgSelector>& selectors, int depth) {
    do {
      if (!ParseSelector(text, selectors.emplace_back(), depth)) {
        return false;
      }
    } while (SkipAndSpaces(text, ","));
    return true;
  }

  // Whether one of them cannot be given to lunasvg.
  bool unsafe() const { return unsafe_; }

 private:
  bool ParseSelector(std::string_view& text, SvgSelector& last, int depth) {
    bool descendant = false;  // Whether only spaces led here.
    do {
      SvgSelector compound;
      bool failed = false;
      if (!ParseCompound(text, compound, failed, depth)) {
        return !failed && descendant;
      }
      last = std::move(compound);
    } while (ParseCombinator(text, descendant));
    return true;
  }

  static bool ParseCombinator(std::string_view& text, bool& descendant) {
    const bool spaces = !text.empty() && kSpace.contains(text.front());
    SkipSpaces(text);
    const bool other =
      SkipAndSpaces(text, ">") || SkipAndSpaces(text, "+") || SkipAndSpaces(text, "~");
    descendant = spaces && !other;
    return spaces || other;
  }

  // lunasvg's parseSimpleSelector.
  bool ParseCompound(std::string_view& text, SvgSelector& compound, bool& failed, int depth) {
    bool consumed = Skip(text, "*");
    if (!consumed) {
      if (const std::string_view name = TakeName(text); !name.empty()) {
        compound.tag = SvgTagOf(name);
        consumed = true;
      }
    }
    do {
      if (Skip(text, "#")) {
        compound.id = TakeName(text);
        failed = compound.id.empty();
      } else if (Skip(text, ".")) {
        compound.classes.push_back(TakeName(text));
        failed = compound.classes.back().empty();
      } else if (Skip(text, "[")) {
        failed = !ParseAttribute(text);
      } else if (Skip(text, ":")) {
        failed = !ParsePseudoClass(text, depth);
      } else {
        break;
      }
      consumed = true;
    } while (!failed);
    return consumed && !failed;
  }

  static bool ParseAttribute(std::string_view& text) {
    SkipSpaces(text);
    if (TakeName(text).empty()) {
      return false;
    }
    if (Skip(text, "=") || Skip(text, "*=") || Skip(text, "~=") || Skip(text, "^=") ||
        Skip(text, "$=") || Skip(text, "|=")) {
      SkipSpaces(text);
      if (TakeName(text).empty()) {
        if (!text.starts_with('"') && !text.starts_with('\'')) {
          return false;
        }
        const size_t end = text.find(text.front(), 1);
        if (end == std::string_view::npos) {
          return false;
        }
        text.remove_prefix(end + 1);
      }
    }
    SkipSpaces(text);
    return Skip(text, "]");
  }

  bool ParsePseudoClass(std::string_view& text, int depth) {
    const std::string_view name = TakeName(text);
    // lunasvg looks for the sibling before in a loop that does not move.
    unsafe_ = unsafe_ || name == "first-of-type" || name == "last-of-type";
    if (name != "not") {
      return !name.empty();
    }
    SkipSpaces(text);
    if (!Skip(text, "(")) {
      return false;
    }
    SkipSpaces(text);
    if (depth >= kMaxSelectorNesting) {
      unsafe_ = true;
      return false;
    }
    std::vector<SvgSelector> inner;
    if (!ParseList(text, inner, depth + 1)) {
      return false;
    }
    SkipSpaces(text);
    return Skip(text, ")");
  }

  bool unsafe_ = false;
};

// Takes an at-rule after its '@', as lunasvg skips it.
void SkipAtRule(std::string_view& text) {
  int depth = 0;
  while (!text.empty()) {
    const char c = text.front();
    text.remove_prefix(1);
    if (c == ';' && depth == 0) {
      break;
    }
    if (c == '{') {
      ++depth;
    } else if (c == '}' && depth > 0 && --depth == 0) {
      break;
    }
  }
}

}  // namespace

bool SkipSpaces(std::string_view& text) {
  text.remove_prefix(std::min(text.find_first_not_of(kSpace), text.size()));
  return !text.empty();
}

bool Skip(std::string_view& text, std::string_view wanted) {
  if (!text.starts_with(wanted)) {
    return false;
  }
  text.remove_prefix(wanted.size());
  return true;
}

SvgTag SvgTagOf(std::string_view name) {
  // The table of lunasvg's elementid.
  constexpr std::pair<std::string_view, SvgTag> kTags[] = {
    {"a", SvgTag::kG},
    {"circle", SvgTag::kCircle},
    {"clipPath", SvgTag::kClipPath},
    {"defs", SvgTag::kDefs},
    {"ellipse", SvgTag::kEllipse},
    {"g", SvgTag::kG},
    {"image", SvgTag::kImage},
    {"line", SvgTag::kLine},
    {"linearGradient", SvgTag::kLinearGradient},
    {"marker", SvgTag::kMarker},
    {"mask", SvgTag::kMask},
    {"path", SvgTag::kPath},
    {"pattern", SvgTag::kPattern},
    {"polygon", SvgTag::kPolygon},
    {"polyline", SvgTag::kPolyline},
    {"radialGradient", SvgTag::kRadialGradient},
    {"rect", SvgTag::kRect},
    {"stop", SvgTag::kStop},
    {"style", SvgTag::kStyle},
    {"svg", SvgTag::kSvg},
    {"symbol", SvgTag::kSymbol},
    {"text", SvgTag::kText},
    {"tspan", SvgTag::kTspan},
    {"use", SvgTag::kUse}};
  const auto* found = std::ranges::find(kTags, name, &std::pair<std::string_view, SvgTag>::first);
  return found == std::end(kTags) ? SvgTag::kUnknown : found->second;
}

void AddSvgUrls(std::string_view value, SvgReferenceKind kind,
                std::vector<SvgReference>& references) {
  for (size_t from = 0;;) {
    const size_t at = value.find("url", from);
    if (at == std::string_view::npos) {
      return;
    }
    from = at + 3;
    size_t start = value.find_first_not_of(kSpace, from);
    if (start == std::string_view::npos || value[start] != '(') {
      continue;
    }
    start = value.find_first_not_of(kSpace, start + 1);
    char closing = ')';
    if (start != std::string_view::npos && (value[start] == '"' || value[start] == '\'')) {
      closing = value[start];
      start = value.find_first_not_of(kSpace, start + 1);
    }
    if (start == std::string_view::npos || value[start] != '#') {
      continue;
    }
    // The id is all up to the end, quotes and spaces included.
    const size_t end = value.find(closing, start + 1);
    // lunasvg takes none without an end. Going on after it keeps the ids no longer than the value.
    if (end == std::string_view::npos) {
      return;
    }
    references.push_back(
      {.id = std::string(value.substr(start + 1, end - start - 1)), .kind = kind});
    from = end;
  }
}

bool IsSvgTranslucent(std::string_view value) {
  SkipSpaces(value);
  value = value.substr(0, value.find_last_not_of(kSpace) + 1);
  // lunasvg leaves these alone.
  if (value.empty() || value == "inherit") {
    return false;
  }
  // Only a number that surely is 1 or more, or 100%, counts as opaque. lunasvg computes others in
  // ways of its own: with an exponent, it can get less than 1 where the number is 1.
  Skip(value, "+");
  int whole = 0;
  size_t digits = 0;
  for (; digits < value.size() && IsDigit(value[digits]); ++digits) {
    whole = std::min((whole * 10) + (value[digits] - '0'), 1000);
  }
  value.remove_prefix(digits);
  if (Skip(value, ".")) {
    value.remove_prefix(std::min(value.find_first_not_of("0123456789"), value.size()));
  }
  if (digits == 0 || value.starts_with('e') || value.starts_with('E')) {
    return true;
  }
  return whole < (value.starts_with('%') ? 100 : 1);
}

size_t CountSvgNumbers(std::string_view data) {
  size_t count = 1;
  bool digits = false;
  for (const char c : data) {
    const bool digit = IsDigit(c);
    count += (digit && !digits) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ? 1 : 0;
    digits = digit;
  }
  return count;
}

void AddSvgValueBytes(std::string_view name, std::string_view value, SvgStyle& style) {
  size_t size = value.size();
  if (name == "d" || name == "points") {
    size =
      std::min(size * kSvgBytesPerPathChar, size + (CountSvgNumbers(value) * kSvgBytesPerNumber));
  }
  style.bytes += size + kSvgBytesPerValue;
  if (name == "stroke-dasharray") {
    style.dash_bytes += value.size() * kSvgBytesPerDashChar;
  } else if (name == "fill" || name == "stroke" || name == "font-family" ||
             name == "marker-start" || name == "marker-mid" || name == "marker-end") {
    style.string_bytes += value.size();
  }
}

void AddSvgStyleAttribute(std::string_view css, SvgStyle& style) {
  // lunasvg's parseInlineStyle.
  SkipSpaces(css);
  for (std::string_view name = TakeName(css); !name.empty(); name = TakeName(css)) {
    SkipSpaces(css);
    if (!Skip(css, ":")) {
      return;
    }
    const size_t end = std::min(css.find(';'), css.size());
    AddProperty(name, css.substr(0, end), style);
    css.remove_prefix(end);
    SkipSpacesOrDelimiter(css, ";");
  }
}

std::optional<std::vector<SvgStyleRule>> ParseSvgStyleSheet(std::string_view css) {
  std::vector<SvgStyleRule> rules;
  size_t copies = 0;
  while (!css.empty()) {
    SkipSpaces(css);
    if (Skip(css, "@")) {
      SkipAtRule(css);
      continue;
    }
    SvgStyleRule rule;
    SelectorParser selectors;
    const bool read = selectors.ParseList(css, rule.selectors, 0);
    const size_t before = css.size();
    const bool block = read && ParseDeclarations(css, rule.style);
    if (selectors.unsafe()) {
      return std::nullopt;
    }
    if (!block) {
      break;  // As lunasvg does, so that none of what follows is there.
    }
    copies += rule.selectors.size() * (before - css.size());
    if (copies > kMaxStyleCopies) {
      return std::nullopt;
    }
    rules.push_back(std::move(rule));
  }
  return rules;
}

}  // namespace mimikit
