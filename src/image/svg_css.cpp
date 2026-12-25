#include "image/svg_css.hpp"

#include <algorithm>
#include <optional>
#include <utility>

#include "image/svg_style.hpp"
#include "image/svg_values.hpp"

namespace mimikit {
namespace {

// A selector with more compounds, or a compound with more classes and ids, is left out. This bounds
// the work of matching one.
constexpr size_t kMaxSelectorCompounds = 16;
constexpr size_t kMaxCompoundNames = 16;

// Returns the position of the first of `stops` in `text`, from `from`, that is not within a string
// or brackets; the size of `text` if there is none.
size_t FindCssEnd(std::string_view text, size_t from, std::string_view stops) {
  size_t depth = 0;
  for (size_t i = from; i < text.size(); ++i) {
    const char c = text[i];
    if (depth == 0 && stops.contains(c)) {
      return i;
    }
    if (c == '"' || c == '\'') {
      for (++i; i < text.size() && text[i] != c; ++i) {
        i += text[i] == '\\' ? 1 : 0;
      }
    } else if (c == '\\') {
      ++i;
    } else if (c == '(' || c == '[' || c == '{') {
      ++depth;
    } else if ((c == ')' || c == ']' || c == '}') && depth > 0) {
      --depth;
    }
  }
  return text.size();
}

// Takes what is before the first of `stops`, and that character.
std::string_view TakeCssPart(std::string_view& text, std::string_view stops) {
  const size_t end = FindCssEnd(text, 0, stops);
  const std::string_view part = text.substr(0, end);
  text.remove_prefix(std::min(end + 1, text.size()));
  return part;
}

bool IsNameChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
         c == '-' || static_cast<unsigned char>(c) >= 0x80;
}

// Takes an identifier. Empty if there is none.
std::string_view TakeName(std::string_view& text) {
  size_t length = 0;
  if (!text.empty() && (text.front() < '0' || text.front() > '9')) {
    while (length < text.size() && IsNameChar(text[length])) {
      ++length;
    }
  }
  const std::string_view name = text.substr(0, length);
  text.remove_prefix(length);
  return name;
}

// Takes "!important" from the end of a value. Returns whether it was there.
bool TakeImportant(std::string_view& value) {
  constexpr std::string_view kImportant = "important";
  if (value.size() < kImportant.size() ||
      !EqualsSvgIgnoringCase(value.substr(value.size() - kImportant.size()), kImportant)) {
    return false;
  }
  const std::string_view before = TrimSvgSpace(value.substr(0, value.size() - kImportant.size()));
  if (!before.ends_with('!')) {
    return false;
  }
  value = TrimSvgSpace(before.substr(0, before.size() - 1));
  return true;
}

// Calls `found` for each declaration of `block` that is of a property and has a valid value.
template <typename Found>
void ForEachDeclaration(std::string_view block, Found found) {
  while (!block.empty()) {
    const std::string_view declaration = TakeCssPart(block, ";");
    const size_t colon = declaration.find(':');
    if (colon == std::string_view::npos) {
      continue;
    }
    const std::string_view name = TrimSvgSpace(declaration.substr(0, colon));
    const auto* property = std::ranges::find_if(kSvgPropertyNames, [name](std::string_view known) {
      return EqualsSvgIgnoringCase(name, known);
    });
    std::string_view value = TrimSvgSpace(declaration.substr(colon + 1));
    const bool important = TakeImportant(value);
    if (property == kSvgPropertyNames.end() || value.empty()) {
      continue;
    }
    const auto known = static_cast<SvgProperty>(property - kSvgPropertyNames.begin());
    if (IsValidSvgValue(known, value)) {
      found(known, important, value);
    }
  }
}

}  // namespace

size_t FindSvgElementName(std::string_view name) {
  const auto* found = std::ranges::find(kSvgElementNames, name, &SvgElementName::name);
  return static_cast<size_t>(found - kSvgElementNames.begin());
}

void SvgDeclarations::Overlay(const SvgDeclarations& over) {
  for (size_t i = 0; i < values_.size(); ++i) {
    if (!over.values_[i].empty()) {
      values_[i] = over.values_[i];
    }
  }
}

void StripSvgCssComments(std::string& css) {
  size_t out = 0;
  char quote = 0;
  // What is written never passes what is read.
  for (size_t i = 0; i < css.size(); ++i) {
    const char c = css[i];
    if (quote == 0 && c == '/' && i + 1 < css.size() && css[i + 1] == '*') {
      const size_t end = css.find("*/", i + 2);
      i = end == std::string::npos ? css.size() : end + 1;
      css[out++] = ' ';
      continue;
    }
    css[out++] = c;
    if (c == '\\' && i + 1 < css.size()) {
      css[out++] = css[++i];
    } else if (quote == 0 && (c == '"' || c == '\'')) {
      quote = c;
    } else if (c == quote) {
      quote = 0;
    }
  }
  css.resize(out);
}

void ReadSvgDeclarations(std::string_view block, SvgCascade& cascade) {
  ForEachDeclaration(block,
                     [&cascade](SvgProperty property, bool important, std::string_view value) {
                       (important ? cascade.important : cascade.normal)[property] = value;
                     });
}

void SvgStyleSheet::Add(std::string_view css) {
  while (true) {
    SkipSvgSpace(css);
    if (css.empty()) {
      return;
    }
    // Left from the days when a sheet was hidden from browsers that did not know <style>.
    if (css.starts_with("<!--") || css.starts_with("-->")) {
      css.remove_prefix(css.front() == '<' ? 4 : 3);
      continue;
    }
    if (css.front() == '@') {
      // Ends with a ';' or with a block.
      const size_t end = FindCssEnd(css, 0, ";{");
      const bool block = end < css.size() && css[end] == '{';
      css.remove_prefix(std::min(end + 1, css.size()));
      if (block) {
        TakeCssPart(css, "}");
      }
      continue;
    }
    std::string_view prelude = TakeCssPart(css, "{");
    const std::string_view block = TakeCssPart(css, "}");
    const Range declarations = AddDeclarations(block);
    if (declarations.begin == declarations.end) {
      continue;
    }
    while (!prelude.empty()) {
      const size_t first = compounds_.size();
      const size_t first_class = classes_.size();
      uint64_t specificity = 0;
      if (ParseSelector(TrimSvgSpace(TakeCssPart(prelude, ",")), specificity)) {
        if (selectors_.size() == kMaxSvgSelectors) {
          overflowed_ = true;
          return;
        }
        compare_cost_ += compounds_.size() - first + classes_.size() - first_class;
        declaration_cost_ += declarations.end - declarations.begin;
        selectors_.push_back({.compounds = {first, compounds_.size()},
                              .declarations = declarations,
                              .specificity = specificity});
      } else {
        compounds_.resize(first);
        classes_.resize(first_class);
      }
    }
  }
}

SvgStyleSheet::Range SvgStyleSheet::AddDeclarations(std::string_view block) {
  // Only the last of each counts, so that a long block does not cost each of its selectors.
  SvgCascade cascade;
  ReadSvgDeclarations(block, cascade);
  const size_t first = declarations_.size();
  for (size_t i = 0; i < kSvgProperties; ++i) {
    const auto property = static_cast<SvgProperty>(i);
    if (const std::string_view value = cascade.normal[property]; !value.empty()) {
      declarations_.push_back({.property = property, .important = false, .value = value});
    }
    if (const std::string_view value = cascade.important[property]; !value.empty()) {
      declarations_.push_back({.property = property, .important = true, .value = value});
    }
  }
  return {first, declarations_.size()};
}

bool SvgStyleSheet::ParseSelector(std::string_view text, uint64_t& specificity) {
  bool child = false;
  for (size_t count = 0; count < kMaxSelectorCompounds; ++count) {
    Compound compound{.name = kSvgElementNames.size(), .child = child};
    if (!ParseCompound(text, compound, specificity)) {
      return false;
    }
    compounds_.push_back(compound);
    if (text.empty()) {
      return true;
    }
    const size_t before = text.size();
    SkipSvgSpace(text);
    child = text.starts_with('>');
    if (child) {
      text.remove_prefix(1);
      SkipSvgSpace(text);
    } else if (text.size() == before) {
      return false;  // Something that is not supported.
    }
  }
  return false;
}

bool SvgStyleSheet::ParseCompound(std::string_view& text, Compound& compound,
                                  uint64_t& specificity) {
  // Ids, then classes, then types, in 20 bits each. None of them can get that large in a sheet that
  // fits into memory and is worth reading.
  constexpr uint64_t kId = uint64_t{1} << 40;
  constexpr uint64_t kClass = uint64_t{1} << 20;
  const size_t length = text.size();
  if (text.starts_with('*')) {
    text.remove_prefix(1);
  } else if (const std::string_view name = TakeName(text); !name.empty()) {
    compound.name = FindSvgElementName(name);
    if (compound.name == kSvgElementNames.size()) {
      return false;  // Matches nothing that is drawn.
    }
    specificity += 1;
  }
  const size_t first_class = classes_.size();
  for (size_t count = 0; text.starts_with('.') || text.starts_with('#'); ++count) {
    if (count == kMaxCompoundNames) {
      return false;
    }
    const bool is_id = text.front() == '#';
    text.remove_prefix(1);
    const std::string_view name = TakeName(text);
    if (name.empty()) {
      return false;
    }
    const uint32_t atom = Intern(name);
    if (!is_id) {
      classes_.push_back(atom);
      specificity += kClass;
    } else if (compound.id != 0 && compound.id != atom) {
      return false;  // No element has two ids.
    } else {
      compound.id = atom;
      specificity += kId;
    }
  }
  const auto begin = classes_.begin() + static_cast<std::ptrdiff_t>(first_class);
  std::sort(begin, classes_.end());
  classes_.erase(std::unique(begin, classes_.end()), classes_.end());
  compound.classes = {first_class, classes_.size()};
  return text.size() < length;
}

uint32_t SvgStyleSheet::Intern(std::string_view name) {
  return names_.try_emplace(name, static_cast<uint32_t>(names_.size() + 1)).first->second;
}

void SvgStyleSheet::Finish() { std::ranges::stable_sort(selectors_, {}, &Selector::specificity); }

uint32_t SvgStyleSheet::Id(std::string_view id) const {
  const auto found = names_.find(id);
  return found == names_.end() ? 0 : found->second;
}

std::vector<uint32_t> SvgStyleSheet::Classes(std::string_view class_list) const {
  std::vector<uint32_t> classes;
  while (!names_.empty()) {
    SkipSvgSpace(class_list);
    if (class_list.empty()) {
      break;
    }
    const size_t end = std::min(class_list.find_first_of(kSvgSpace), class_list.size());
    if (const uint32_t atom = Id(class_list.substr(0, end)); atom != 0) {
      classes.push_back(atom);
    }
    class_list.remove_prefix(end);
  }
  std::ranges::sort(classes);
  const auto duplicates = std::ranges::unique(classes);
  classes.erase(duplicates.begin(), duplicates.end());
  return classes;
}

void SvgStyleSheet::Apply(std::span<const SvgCssSubject> subjects, size_t element,
                          SvgCascade& cascade) const {
  for (const Selector& selector : selectors_) {
    if (!Matches(selector, subjects, element)) {
      continue;
    }
    for (size_t i = selector.declarations.begin; i < selector.declarations.end; ++i) {
      const Declaration& declaration = declarations_[i];
      (declaration.important ? cascade.important : cascade.normal)[declaration.property] =
        declaration.value;
    }
  }
}

bool SvgStyleSheet::Matches(const Selector& selector, std::span<const SvgCssSubject> subjects,
                            size_t element) const {
  // The compounds joined by '>' are matched as one, from the right. The first such group must be at
  // the element, each next one at the nearest ancestor where it fits, which leaves the most for
  // those further left. So nothing is ever tried again.
  size_t end = selector.compounds.end;
  bool anchored = true;
  while (end > selector.compounds.begin) {
    size_t begin = end - 1;
    while (compounds_[begin].child) {
      --begin;
    }
    while (true) {
      size_t at = element;
      size_t i = end;
      while (i > begin && at != SIZE_MAX && MatchesCompound(compounds_[i - 1], subjects[at])) {
        at = subjects[at].parent;
        --i;
      }
      if (i == begin) {
        element = at;
        break;
      }
      if (anchored || element == SIZE_MAX) {
        return false;
      }
      element = subjects[element].parent;
    }
    end = begin;
    anchored = false;
  }
  return true;
}

bool SvgStyleSheet::MatchesCompound(const Compound& compound, const SvgCssSubject& subject) const {
  if ((compound.name != kSvgElementNames.size() && compound.name != subject.name) ||
      (compound.id != 0 && compound.id != subject.id) ||
      compound.classes.end - compound.classes.begin > subject.classes.size()) {
    return false;
  }
  for (size_t i = compound.classes.begin; i < compound.classes.end; ++i) {
    if (!std::ranges::binary_search(subject.classes, classes_[i])) {
      return false;
    }
  }
  return true;
}

}  // namespace mimikit
