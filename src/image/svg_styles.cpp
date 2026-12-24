#include "image/svg_styles.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <optional>
#include <utility>

namespace mimikit {
namespace {

constexpr std::string_view kSpace = " \t\r\n";

bool IsNameStart(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
}

bool IsName(char c) { return IsNameStart(c) || (c >= '0' && c <= '9'); }

// Takes an identifier, as lunasvg reads one, from the start of `text`. Empty if there is none.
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

// Returns the position of the first of `wanted` at or after `at` that is not within quotes,
// brackets or parentheses, or npos.
size_t FindOutside(std::string_view text, std::string_view wanted, size_t at) {
  int depth = 0;
  for (; at < text.size(); ++at) {
    const char c = text[at];
    if (c == '"' || c == '\'') {
      at = text.find(c, at + 1);
      if (at == std::string_view::npos) {
        break;
      }
    } else if (depth <= 0 && wanted.contains(c)) {
      return at;
    } else {
      depth += c == '[' || c == '(' ? 1 : 0;
      depth -= c == ']' || c == ')' ? 1 : 0;
    }
  }
  return std::string_view::npos;
}

// Returns what the last compound of `selector` asks for, or one that matches everything if it
// cannot be read.
SvgSelector ParseSelector(std::string_view selector) {
  const size_t last = selector.find_last_not_of(kSpace);
  selector = selector.substr(0, last == std::string_view::npos ? 0 : last + 1);
  constexpr std::string_view kCombinators = " \t\r\n>+~";
  for (size_t at = FindOutside(selector, kCombinators, 0); at != std::string_view::npos;
       at = FindOutside(selector, kCombinators, 0)) {
    selector.remove_prefix(at + 1);
  }

  SvgSelector compound;
  if (selector.starts_with('*')) {
    selector.remove_prefix(1);
  } else {
    compound.tag = TakeName(selector);
  }
  while (!selector.empty()) {
    const char sigil = selector.front();
    selector.remove_prefix(1);
    if (sigil == '#' || sigil == '.') {
      const std::string_view name = TakeName(selector);
      if (name.empty()) {
        return {};
      }
      if (sigil == '#') {
        compound.id = name;
      } else {
        compound.classes.push_back(name);
      }
    } else if (sigil == '[') {
      // Attributes and pseudo classes only narrow down what matches, so they are left out.
      const size_t end = FindOutside(selector, "]", 0);
      if (end == std::string_view::npos) {
        return {};
      }
      selector.remove_prefix(end + 1);
    } else if (sigil == ':' && !TakeName(selector).empty()) {
      if (selector.starts_with('(')) {
        const size_t end = FindOutside(selector, ")", 1);
        if (end == std::string_view::npos) {
          return {};
        }
        selector.remove_prefix(end + 1);
      }
    } else {
      return {};
    }
  }
  return compound;
}

// Returns where the at-rule that starts at `at` ends, as lunasvg skips it.
size_t SkipAtRule(std::string_view css, size_t at) {
  int depth = 0;
  for (++at; at < css.size(); ++at) {
    if (css[at] == ';' && depth == 0) {
      return at + 1;
    }
    if (css[at] == '{') {
      ++depth;
    } else if (css[at] == '}' && depth > 0 && --depth == 0) {
      return at + 1;
    }
  }
  return at;
}

}  // namespace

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
  const size_t start = std::min(value.find_first_not_of(kSpace), value.size());
  value.remove_prefix(start);
  value.remove_prefix(value.starts_with('+') ? 1 : 0);
  float opacity = 0;
  const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), opacity);
  // What is not a number counts as translucent, which is never too little.
  if (error != std::errc()) {
    return !value.empty();
  }
  const bool percent = end != value.data() + value.size() && *end == '%';
  return opacity < (percent ? 100.0F : 1.0F);
}

void AddSvgDeclarations(std::string_view css, std::string_view value_ends, SvgStyle& style) {
  // The properties that make lunasvg draw what they point to, or draw into a surface of their own.
  // `fill` and `stroke` only take gradients and patterns, and patterns are not drawn.
  constexpr std::pair<std::string_view, std::optional<SvgReferenceKind>> kProperties[] = {
    {"clip-path", SvgReferenceKind::kClip},      {"mask", SvgReferenceKind::kMask},
    {"marker-start", SvgReferenceKind::kMarker}, {"marker-mid", SvgReferenceKind::kMarkerMid},
    {"marker-end", SvgReferenceKind::kMarker},   {"opacity", std::nullopt}};
  for (const auto& [name, kind] : kProperties) {
    for (size_t at = css.find(name); at != std::string_view::npos; at = css.find(name, at)) {
      const bool part = at > 0 && IsName(css[at - 1]);
      at += name.size();
      const size_t colon = css.find_first_not_of(kSpace, at);
      if (part || colon == std::string_view::npos || css[colon] != ':') {
        continue;
      }
      const size_t end = std::min(css.find_first_of(value_ends, colon), css.size());
      const std::string_view value = css.substr(colon + 1, end - colon - 1);
      if (kind) {
        AddSvgUrls(value, *kind, style.references);
      } else {
        style.translucent = style.translucent || IsSvgTranslucent(value);
      }
      at = end;  // What is in a value declares nothing.
    }
  }
}

std::vector<SvgStyleRule> ParseSvgStyleSheet(std::string_view css) {
  std::vector<SvgStyleRule> rules;
  for (size_t at = css.find_first_not_of(kSpace); at != std::string_view::npos;
       at = css.find_first_not_of(kSpace, at)) {
    if (css[at] == '@') {
      at = SkipAtRule(css, at);
      continue;
    }
    const size_t open = FindOutside(css, "{", at);
    if (open == std::string_view::npos) {
      break;
    }
    // Quotes do not keep a brace from ending the block.
    const size_t close = css.find('}', open);
    if (close == std::string_view::npos) {
      break;
    }
    SvgStyleRule rule;
    AddSvgDeclarations(css.substr(open + 1, close - open - 1), ";!", rule.style);
    if (!rule.style.references.empty() || rule.style.translucent) {
      const std::string_view selectors = css.substr(at, open - at);
      for (size_t start = 0; start <= selectors.size();) {
        const size_t comma = std::min(FindOutside(selectors, ",", start), selectors.size());
        rule.selectors.push_back(ParseSelector(selectors.substr(start, comma - start)));
        start = comma + 1;
      }
      rules.push_back(std::move(rule));
    }
    at = close + 1;
  }
  return rules;
}

}  // namespace mimikit
