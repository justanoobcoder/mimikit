#include "image/svg_css.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

#include "image/svg_style.hpp"
#include "image/svg_values.hpp"

namespace mimikit {
namespace {

// A selector with more compounds, or a compound with more classes, ids and the like, is left out.
// This bounds the work of matching one.
constexpr size_t kMaxSelectorCompounds = 16;
constexpr size_t kMaxCompoundNames = 16;
// What a test of an attribute costs to find it, compared with that of a class.
constexpr uint64_t kAttributeCost = 8;

// The specificity: ids, then classes, then types, in 20 bits each. None of them can get that large
// in a sheet that fits into memory and is worth reading.
constexpr uint64_t kIdSpecificity = uint64_t{1} << 40;
constexpr uint64_t kClassSpecificity = uint64_t{1} << 20;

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
    if (EqualsSvgIgnoringCase(name, "marker") && !value.empty() &&
        IsValidSvgValue(SvgProperty::kMarkerStart, value)) {
      found(SvgProperty::kMarkerStart, important, value);
      found(SvgProperty::kMarkerMid, important, value);
      found(SvgProperty::kMarkerEnd, important, value);
      continue;
    }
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

const SvgAttribute* FindSvgAttribute(std::span<const SvgAttribute> attributes,
                                     std::string_view name) {
  const auto found = std::ranges::lower_bound(attributes, name, {}, &SvgAttribute::name);
  return found != attributes.end() && found->name == name ? &*found : nullptr;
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
      const size_t first_test = tests_.size();
      uint64_t specificity = 0;
      if (ParseSelector(TrimSvgSpace(TakeCssPart(prelude, ",")), specificity)) {
        if (selectors_.size() == kMaxSvgSelectors) {
          overflowed_ = true;
          return;
        }
        AddCost(first);
        declaration_cost_ += declarations.end - declarations.begin;
        selectors_.push_back({.compounds = {first, compounds_.size()},
                              .declarations = declarations,
                              .specificity = specificity});
      } else {
        compounds_.resize(first);
        classes_.resize(first_class);
        tests_.resize(first_test);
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

void SvgStyleSheet::AddCost(size_t first) {
  uint64_t cost = 0;
  bool later = false;
  for (size_t i = first; i < compounds_.size(); ++i) {
    const Compound& compound = compounds_[i];
    cost += 1 + compound.classes.end - compound.classes.begin;
    for (size_t test = compound.tests.begin; test < compound.tests.end; ++test) {
      cost += kAttributeCost + tests_[test].value.size();
    }
    later |= compound.combinator == Combinator::kLater;
  }
  // Several go through the search for ancestors and siblings, which costs more than a comparison.
  if (compounds_.size() - first > 1) {
    cost *= 3;
  }
  compare_cost_ += cost;
  sibling_cost_ += later ? cost : 0;
}

bool SvgStyleSheet::ParseSelector(std::string_view text, uint64_t& specificity) {
  Combinator combinator = Combinator::kDescendant;
  for (size_t count = 0; count < kMaxSelectorCompounds; ++count) {
    Compound compound{.name = kSvgElementNames.size(), .combinator = combinator};
    if (!ParseCompound(text, compound, specificity)) {
      return false;
    }
    compounds_.push_back(compound);
    if (text.empty()) {
      return true;
    }
    const size_t before = text.size();
    SkipSvgSpace(text);
    constexpr std::string_view kCombinators = ">+~";
    const size_t found = kCombinators.find(text.front());
    if (found != std::string_view::npos) {
      constexpr std::array kKinds{Combinator::kChild, Combinator::kNext, Combinator::kLater};
      combinator = kKinds[found];
      text.remove_prefix(1);
      SkipSvgSpace(text);
    } else if (text.size() < before) {
      combinator = Combinator::kDescendant;
    } else {
      return false;  // Something that is not supported.
    }
  }
  return false;
}

bool SvgStyleSheet::ParseCompound(std::string_view& text, Compound& compound,
                                  uint64_t& specificity) {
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
  const size_t first_test = tests_.size();
  for (size_t count = 0; !text.empty() && std::string_view(".#[:").contains(text.front());
       ++count) {
    if (count == kMaxCompoundNames || !ParseSimple(text, compound, specificity)) {
      return false;
    }
  }
  const auto begin = classes_.begin() + static_cast<std::ptrdiff_t>(first_class);
  std::sort(begin, classes_.end());
  classes_.erase(std::unique(begin, classes_.end()), classes_.end());
  compound.classes = {first_class, classes_.size()};
  compound.tests = {first_test, tests_.size()};
  return text.size() < length;
}

bool SvgStyleSheet::ParseSimple(std::string_view& text, Compound& compound, uint64_t& specificity) {
  const char kind = text.front();
  text.remove_prefix(1);
  specificity += kind == '#' ? kIdSpecificity : kClassSpecificity;
  if (kind == '[') {
    return ParseAttributeTest(text);
  }
  const std::string_view name = TakeName(text);
  if (name.empty()) {
    return false;
  }
  if (kind == ':') {
    const bool root = EqualsSvgIgnoringCase(name, "root");
    const bool first = EqualsSvgIgnoringCase(name, "first-child");
    const bool last = EqualsSvgIgnoringCase(name, "last-child");
    compound.root |= root;
    compound.first |= first;
    compound.last |= last;
    return root || first || last;
  }
  const uint32_t atom = Intern(name);
  if (kind == '.') {
    classes_.push_back(atom);
    return true;
  }
  const bool other = compound.id != 0 && compound.id != atom;
  compound.id = atom;
  return !other;  // No element has two ids.
}

bool SvgStyleSheet::ParseAttributeTest(std::string_view& text) {
  using Kind = AttributeTest::Kind;
  const size_t end = FindCssEnd(text, 0, "]");
  if (end == text.size()) {
    return false;
  }
  std::string_view inside = TrimSvgSpace(text.substr(0, end));
  text.remove_prefix(end + 1);
  AttributeTest test{.name = TakeName(inside)};
  SkipSvgSpace(inside);
  if (!inside.empty()) {
    constexpr std::string_view kSigns = "^$|";
    constexpr std::array kKinds{Kind::kPrefix, Kind::kSuffix, Kind::kDash};
    test.kind = Kind::kEqual;
    if (const size_t sign = kSigns.find(inside.front()); sign != std::string_view::npos) {
      test.kind = kKinds[sign];
      inside.remove_prefix(1);
    }
    if (!inside.starts_with('=')) {
      return false;
    }
    inside.remove_prefix(1);
    SkipSvgSpace(inside);
    const char quote = inside.empty() ? '\0' : inside.front();
    if (quote == '"' || quote == '\'') {
      const size_t close = inside.find(quote, 1);
      if (close == std::string_view::npos) {
        return false;
      }
      test.value = inside.substr(1, close - 1);
      inside.remove_prefix(close + 1);
    } else {
      test.value = TakeName(inside);
      if (test.value.empty()) {
        return false;
      }
    }
    // Escapes, and a flag after the value, are not supported.
    if (!inside.empty() || test.value.contains('\\')) {
      return false;
    }
  }
  tests_.push_back(test);
  return !test.name.empty();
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
    // Most fail at the last compound, and most have only that one, so it is looked at first.
    if (!MatchesCompound(compounds_[selector.compounds.end - 1], subjects[element]) ||
        (selector.compounds.end - selector.compounds.begin > 1 &&
         !Matches(selector, subjects, element))) {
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
  // The compounds without a space between them are matched as one, from the right. The first such
  // group must be at the element, each next one at the nearest ancestor where it fits, which leaves
  // the most for those further left. So nothing is ever tried again.
  size_t end = selector.compounds.end;
  bool anchored = true;
  while (end > selector.compounds.begin) {
    size_t begin = end - 1;
    while (compounds_[begin].combinator != Combinator::kDescendant) {
      --begin;
    }
    size_t first = MatchGroup({begin, end}, subjects, element);
    while (first == SIZE_MAX) {
      if (anchored || element == SIZE_MAX) {
        return false;
      }
      element = subjects[element].parent;
      first = MatchGroup({begin, end}, subjects, element);
    }
    element = subjects[first].parent;
    end = begin;
    anchored = false;
  }
  return true;
}

size_t SvgStyleSheet::MatchGroup(const Range& group, std::span<const SvgCssSubject> subjects,
                                 size_t element) const {
  // Those joined by '+' are matched as one. After a '~', the nearest sibling where they fit leaves
  // the most for those further left, and all siblings have the same parent for a '>'.
  size_t end = group.end;
  bool later = false;
  while (true) {
    size_t begin = end - 1;
    while (compounds_[begin].combinator == Combinator::kNext) {
      --begin;
    }
    size_t first = MatchRun({begin, end}, subjects, element);
    while (first == SIZE_MAX && later && element != SIZE_MAX) {
      element = subjects[element].previous;
      first = MatchRun({begin, end}, subjects, element);
    }
    if (first == SIZE_MAX || begin == group.begin) {
      return first;
    }
    later = compounds_[begin].combinator == Combinator::kLater;
    element = later ? subjects[first].previous : subjects[first].parent;
    end = begin;
  }
}

size_t SvgStyleSheet::MatchRun(const Range& run, std::span<const SvgCssSubject> subjects,
                               size_t element) const {
  for (size_t i = run.end; element != SIZE_MAX; --i) {
    const SvgCssSubject& subject = subjects[element];
    if (!MatchesCompound(compounds_[i - 1], subject)) {
      return SIZE_MAX;
    }
    if (i - 1 == run.begin) {
      return element;
    }
    element = subject.adjacent ? subject.previous : SIZE_MAX;
  }
  return SIZE_MAX;
}

bool SvgStyleSheet::Fits(AttributeTest::Kind kind, std::string_view value,
                         std::string_view wanted) {
  switch (kind) {
    case AttributeTest::Kind::kThere:
      return true;
    case AttributeTest::Kind::kEqual:
      return value == wanted;
    // An empty text is at the start and end of nothing.
    case AttributeTest::Kind::kPrefix:
      return !wanted.empty() && value.starts_with(wanted);
    case AttributeTest::Kind::kSuffix:
      return !wanted.empty() && value.ends_with(wanted);
    case AttributeTest::Kind::kDash:
      return value.starts_with(wanted) &&
             (value.size() == wanted.size() || value[wanted.size()] == '-');
  }
  return false;
}

bool SvgStyleSheet::MatchesCompound(const Compound& compound, const SvgCssSubject& subject) const {
  if ((compound.name != kSvgElementNames.size() && compound.name != subject.name) ||
      (compound.id != 0 && compound.id != subject.id) ||
      (compound.root && subject.parent != SIZE_MAX) || (compound.first && !subject.first) ||
      (compound.last && !subject.last) ||
      compound.classes.end - compound.classes.begin > subject.classes.size()) {
    return false;
  }
  for (size_t i = compound.classes.begin; i < compound.classes.end; ++i) {
    if (!std::ranges::binary_search(subject.classes, classes_[i])) {
      return false;
    }
  }
  for (size_t i = compound.tests.begin; i < compound.tests.end; ++i) {
    const AttributeTest& test = tests_[i];
    const SvgAttribute* attribute = FindSvgAttribute(subject.attributes, test.name);
    if (attribute == nullptr || !Fits(test.kind, attribute->value, test.value)) {
      return false;
    }
  }
  return true;
}

}  // namespace mimikit
