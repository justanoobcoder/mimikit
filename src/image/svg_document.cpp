#include "image/svg_document.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <system_error>
#include <utility>

#include "image/fail.hpp"
#include "image/svg_values.hpp"

namespace mimikit {
namespace {

using Status = std::expected<void, Error>;

// Returns whether XML allows this character.
bool IsXmlCharacter(uint32_t code) {
  return code == '\t' || code == '\n' || code == '\r' || (code >= 0x20 && code < 0xD800) ||
         (code >= 0xE000 && code < 0xFFFE) || (code >= 0x10000 && code <= 0x10FFFF);
}

void AppendUtf8(uint32_t code, std::string& out) {
  if (code < 0x80) {
    out += static_cast<char>(code);
    return;
  }
  const int more = 1 + int{code >= 0x800} + int{code >= 0x10000};
  // As many ones at the top of the first byte as there are bytes.
  out += static_cast<char>((0xFF00 >> (more + 1)) | (code >> (6 * more)));
  for (int shift = 6 * (more - 1); shift >= 0; shift -= 6) {
    out += static_cast<char>(0x80 | ((code >> shift) & 0x3F));
  }
}

// Takes the reference that `text` starts with, after its '&', and appends what it stands for.
// False, with nothing taken, for one that is not known.
bool DecodeReference(std::string_view& text, std::string& out) {
  constexpr std::pair<std::string_view, char> kEntities[] = {
    {"amp;", '&'}, {"lt;", '<'}, {"gt;", '>'}, {"quot;", '"'}, {"apos;", '\''}};
  for (const auto& [name, character] : kEntities) {
    if (text.starts_with(name)) {
      text.remove_prefix(name.size());
      out += character;
      return true;
    }
  }
  if (!text.starts_with('#')) {
    return false;
  }
  const bool hex = text.starts_with("#x");
  const std::string_view digits = text.substr(hex ? 2 : 1);
  uint32_t code = 0;
  const auto [end, error] =
    std::from_chars(digits.data(), digits.data() + digits.size(), code, hex ? 16 : 10);
  const auto length = static_cast<size_t>(end - digits.data());
  if (error == std::errc::invalid_argument || length == digits.size() || digits[length] != ';') {
    return false;
  }
  if (error == std::errc{} && IsXmlCharacter(code)) {
    AppendUtf8(code, out);
  }
  text = digits.substr(length + 1);
  return true;
}

void AppendDecoded(std::string_view text, std::string& out) {
  while (true) {
    const size_t at = text.find('&');
    out += text.substr(0, at);
    if (at == std::string_view::npos) {
      return;
    }
    text.remove_prefix(at + 1);
    if (!DecodeReference(text, out)) {
      out += '&';
    }
  }
}

// Returns whether a <style> with this `media` is for a screen.
bool IsForScreen(std::string_view media) {
  if (TrimSvgSpace(media).empty()) {
    return true;
  }
  while (!media.empty()) {
    const size_t end = std::min(media.find(','), media.size());
    const std::string_view name = TrimSvgSpace(media.substr(0, end));
    if (EqualsSvgIgnoringCase(name, "all") || EqualsSvgIgnoringCase(name, "screen")) {
      return true;
    }
    media.remove_prefix(std::min(end + 1, media.size()));
  }
  return false;
}

// An attribute as it is written, without its prefix.
struct RawAttribute {
  std::string_view name{};
  std::string_view value{};
  bool xlink = false;
};

// The attributes that are read, besides the properties of kSvgPropertyNames: a new one has to be
// named here.
constexpr std::array<std::string_view, 42> kAttributeNames{"class",
                                                           "clipPathUnits",
                                                           "cx",
                                                           "cy",
                                                           "d",
                                                           "fr",
                                                           "fx",
                                                           "fy",
                                                           "gradientTransform",
                                                           "gradientUnits",
                                                           "height",
                                                           "href",
                                                           "id",
                                                           "markerHeight",
                                                           "markerUnits",
                                                           "markerWidth",
                                                           "maskContentUnits",
                                                           "maskUnits",
                                                           "media",
                                                           "offset",
                                                           "orient",
                                                           "pathLength",
                                                           "points",
                                                           "preserveAspectRatio",
                                                           "r",
                                                           "rx",
                                                           "ry",
                                                           "refX",
                                                           "refY",
                                                           "requiredExtensions",
                                                           "spreadMethod",
                                                           "style",
                                                           "systemLanguage",
                                                           "transform",
                                                           "viewBox",
                                                           "width",
                                                           "x",
                                                           "x1",
                                                           "x2",
                                                           "y",
                                                           "y1",
                                                           "y2"};

// What the XML of an SVG holds.
struct Contents {
  std::vector<SvgElement> elements;
  std::vector<SvgCssSubject> subjects;  // Of each element, without id and classes.
  std::deque<std::string> strings;
  SvgStyleSheet sheet;
};

// Reads the XML in one pass, without recursion.
class XmlReader {
 public:
  explicit XmlReader(std::string_view svg) : text_(svg) {}

  std::expected<Contents, Error> Read() {
    Skip("\xEF\xBB\xBF");
    while (!text_.empty()) {
      const size_t tag = std::min(text_.find('<'), text_.size());
      if (Status status = ReadText(text_.substr(0, tag)); !status) {
        return std::unexpected(std::move(status).error());
      }
      text_.remove_prefix(tag);
      if (text_.empty()) {
        break;
      }
      if (Status status = ReadMarkup(); !status) {
        return std::unexpected(std::move(status).error());
      }
    }
    if (!open_.empty()) {
      return Fail("SVG: an element is not closed");
    }
    if (contents_.elements.empty()) {
      return Fail("SVG: there is no element");
    }
    if (contents_.sheet.overflowed()) {
      return Fail("SVG: there are too many selectors");
    }
    contents_.sheet.Finish();
    return std::move(contents_);
  }

 private:
  // An element that is not closed yet.
  struct Open {
    std::string_view name{};             // As written, for the end tag.
    size_t element = SvgElement::kNone;  // kNone for one that is skipped, and for <style>.
    size_t last_child = SvgElement::kNone;
    bool skipped = false;  // Whether an element was skipped after `last_child`.
    bool style = false;
  };

  bool Skip(std::string_view wanted) {
    if (!text_.starts_with(wanted)) {
      return false;
    }
    text_.remove_prefix(wanted.size());
    return true;
  }

  // Takes all up to and with `end`.
  std::optional<std::string_view> TakeThrough(std::string_view end) {
    const size_t at = text_.find(end);
    if (at == std::string_view::npos) {
      return std::nullopt;
    }
    const std::string_view taken = text_.substr(0, at);
    text_.remove_prefix(at + end.size());
    return taken;
  }

  std::string_view TakeName() {
    const size_t end = std::min(text_.find_first_of(" \t\r\n\f/>=<\"'"), text_.size());
    const std::string_view name = text_.substr(0, end);
    text_.remove_prefix(end);
    return name;
  }

  Status ReadText(std::string_view text) {
    if (open_.empty()) {
      if (!TrimSvgSpace(text).empty()) {
        return Fail("SVG: text outside the root element");
      }
    } else if (open_.back().style) {
      AppendDecoded(text, style_);
    }
    return {};
  }

  // Reads what starts with the '<' at the front.
  Status ReadMarkup() {
    if (Skip("<?")) {
      return TakeThrough("?>") ? Status{} : Fail("SVG: an instruction is not closed");
    }
    if (Skip("<!--")) {
      return TakeThrough("-->") ? Status{} : Fail("SVG: a comment is not closed");
    }
    if (Skip("<![CDATA[")) {
      const std::optional<std::string_view> data = TakeThrough("]]>");
      if (!data || open_.empty()) {
        return Fail("SVG: a CDATA section is not closed or outside the root element");
      }
      if (open_.back().style) {
        style_ += *data;
      }
      return {};
    }
    if (contents_.elements.empty() && Skip("<!DOCTYPE")) {
      return SkipDoctype();
    }
    if (Skip("</")) {
      return ReadEndTag();
    }
    text_.remove_prefix(1);
    return ReadStartTag();
  }

  // Its declarations are in brackets, and can hold '>' in quotes and comments.
  Status SkipDoctype() {
    int depth = 0;
    while (!text_.empty()) {
      if (Skip("<!--")) {
        if (!TakeThrough("-->")) {
          break;
        }
        continue;
      }
      const char c = text_.front();
      text_.remove_prefix(1);
      if (c == '"' || c == '\'') {
        if (!TakeThrough(std::string_view(&c, 1))) {
          break;
        }
      } else if (c == '[') {
        ++depth;
      } else if (c == ']' && depth > 0) {
        --depth;
      } else if (c == '>' && depth == 0) {
        return {};
      }
    }
    return Fail("SVG: the DOCTYPE is not closed");
  }

  Status ReadEndTag() {
    const std::string_view name = TakeName();
    SkipSvgSpace(text_);
    if (open_.empty() || open_.back().name != name || !Skip(">")) {
      return Fail("SVG: an end tag does not match");
    }
    if (open_.back().style) {
      AddStyle();
    }
    open_.pop_back();
    return {};
  }

  // Reads a tag after its '<'.
  Status ReadStartTag() {
    const std::string_view name = TakeName();
    if (name.empty()) {
      return Fail("SVG: a tag has no name");
    }
    if (open_.empty() && !contents_.elements.empty()) {
      return Fail("SVG: there is a second root element");
    }
    if (open_.size() >= kMaxSvgFileDepth) {
      return Fail("SVG: the elements are too deep");
    }
    if (++count_ > kMaxSvgFileElements) {
      return Fail("SVG: there are too many elements");
    }

    std::string_view local = name;
    bool known_prefix = true;
    if (const size_t colon = name.find(':'); colon != std::string_view::npos) {
      known_prefix = name.substr(0, colon) == "svg";
      local = name.substr(colon + 1);
    }
    // Nothing within a skipped element, or within <style>, is read.
    const bool in_kept = open_.empty() || open_.back().element != SvgElement::kNone;
    const bool style = in_kept && known_prefix && local == "style" && !open_.empty();
    const size_t kind =
      in_kept && known_prefix ? FindSvgElementName(local) : kSvgElementNames.size();
    const bool kept = kind != kSvgElementNames.size();
    if (open_.empty() && (!kept || kSvgElementNames[kind].kind != SvgKind::kSvg)) {
      return Fail("SVG: the root element is not <svg>");
    }

    attributes_.clear();
    if (Status status = ReadAttributes(kept || style); !status) {
      return status;
    }
    const bool empty = Skip("/>");
    if (!empty && !Skip(">")) {
      return Fail("SVG: a tag is not closed");
    }

    if (style) {
      const auto media = std::ranges::find(attributes_, "media", &RawAttribute::name);
      style_applies_ = media == attributes_.end() || IsForScreen(media->value);
    }
    Open open{.name = name, .style = style};
    if (kept) {
      open.element = AddElement(kind);
      if (open.element == SvgElement::kNone) {
        return Fail("SVG: an attribute is there twice");
      }
    } else if (in_kept) {
      SkipChild(open_.back());
    }
    if (!empty) {
      open_.push_back(open);
    }
    return {};
  }

  // Reads up to the end of a tag. Those of a skipped element are only checked for their form.
  Status ReadAttributes(bool keep) {
    while (true) {
      const size_t before = text_.size();
      SkipSvgSpace(text_);
      if (text_.empty() || text_.front() == '/' || text_.front() == '>') {
        return {};
      }
      const bool separated = text_.size() < before;
      const std::string_view name = TakeName();
      SkipSvgSpace(text_);
      if (!separated || name.empty() || !Skip("=")) {
        return Fail("SVG: an attribute is not well formed");
      }
      SkipSvgSpace(text_);
      if (text_.empty() || (text_.front() != '"' && text_.front() != '\'')) {
        return Fail("SVG: an attribute has no quotes");
      }
      const char quote = text_.front();
      text_.remove_prefix(1);
      const std::optional<std::string_view> value = TakeThrough(std::string_view(&quote, 1));
      if (!value) {
        return Fail("SVG: an attribute is not closed");
      }
      if (keep) {
        AddAttribute(name, *value);
      }
    }
  }

  void AddAttribute(std::string_view name, std::string_view value) {
    bool xlink = false;
    if (const size_t colon = name.find(':'); colon != std::string_view::npos) {
      xlink = name.substr(0, colon) == "xlink";
      if (!xlink) {
        return;
      }
      name.remove_prefix(colon + 1);
    }
    if (!std::ranges::contains(kAttributeNames, name) &&
        !std::ranges::contains(kSvgPropertyNames, name)) {
      return;
    }
    if (value.contains('&')) {
      std::string& decoded = contents_.strings.emplace_back();
      AppendDecoded(value, decoded);
      value = decoded;
    }
    if (name == "style" && value.contains("/*")) {
      std::string& stripped = contents_.strings.emplace_back(value);
      StripSvgCssComments(stripped);
      value = stripped;
    }
    attributes_.push_back({.name = name, .value = value, .xlink = xlink});
  }

  // Notes a child that is not read, for selectors that ask for siblings.
  void SkipChild(Open& parent) {
    if (parent.last_child != SvgElement::kNone) {
      contents_.subjects[parent.last_child].last = false;
    }
    parent.skipped = true;
  }

  // Adds an element with the attributes read. Returns kNone if a name is there twice.
  size_t AddElement(size_t name) {
    // An attribute without a prefix comes before the one of xlink, and wins over it.
    std::ranges::sort(attributes_, [](const RawAttribute& a, const RawAttribute& b) {
      return a.name != b.name ? a.name < b.name : a.xlink < b.xlink;
    });
    const auto twice =
      std::ranges::adjacent_find(attributes_, [](const RawAttribute& a, const RawAttribute& b) {
        return a.name == b.name && a.xlink == b.xlink;
      });
    if (twice != attributes_.end()) {
      return SvgElement::kNone;
    }

    const size_t index = contents_.elements.size();
    SvgElement& element = contents_.elements.emplace_back();
    element.kind = kSvgElementNames[name].kind;
    SvgCssSubject& subject = contents_.subjects.emplace_back();
    subject = {.first = true, .last = true, .name = name};
    element.attributes.reserve(attributes_.size());
    for (const RawAttribute& attribute : attributes_) {
      if (element.attributes.empty() || element.attributes.back().name != attribute.name) {
        element.attributes.push_back({.name = attribute.name, .value = attribute.value});
        element.value_bytes += attribute.value.size();
      }
    }
    if (!open_.empty()) {
      Open& parent = open_.back();
      element.parent = parent.element;
      subject.parent = parent.element;
      subject.first = parent.last_child == SvgElement::kNone && !parent.skipped;
      if (parent.last_child != SvgElement::kNone) {
        SvgCssSubject& previous = contents_.subjects[parent.last_child];
        previous.last = false;
        subject.previous = parent.last_child;
        subject.position = previous.position + 1;
        subject.adjacent = !parent.skipped;
      }
      parent.skipped = false;
      contents_.elements[parent.element].has_stop |= element.kind == SvgKind::kStop;
      size_t& link = parent.last_child == SvgElement::kNone
                       ? contents_.elements[parent.element].first_child
                       : contents_.elements[parent.last_child].next_sibling;
      link = index;
      parent.last_child = index;
    }
    return index;
  }

  // Each <style> is a sheet of its own: what one leaves open does not reach into the next.
  void AddStyle() {
    std::string& css = contents_.strings.emplace_back(std::move(style_));
    style_.clear();
    if (style_applies_) {
      StripSvgCssComments(css);
      contents_.sheet.Add(css);
    }
  }

  std::string_view text_;  // What is left to read.
  Contents contents_;
  std::vector<Open> open_;
  std::vector<RawAttribute> attributes_;  // Of the tag being read.
  std::string style_;                     // The text of the <style> being read.
  bool style_applies_ = true;             // Whether its `media` is for a screen.
  size_t count_ = 0;                      // Elements, skipped ones included.
};

}  // namespace

std::string_view SvgElement::Attribute(std::string_view name) const {
  const SvgAttribute* found = FindSvgAttribute(attributes, name);
  return found != nullptr ? found->value : std::string_view{};
}

std::expected<SvgDocument, Error> SvgDocument::Parse(std::string_view svg) {
  std::expected<Contents, Error> contents = XmlReader(svg).Read();
  if (!contents) {
    return std::unexpected(std::move(contents).error());
  }
  SvgDocument document;
  document.elements_ = std::move(contents->elements);
  document.strings_ = std::move(contents->strings);
  document.sheet_ = std::move(contents->sheet);
  // Only now are all the names of the selectors known.
  document.subjects_ = std::move(contents->subjects);
  for (size_t i = 0; i < document.elements_.size(); ++i) {
    const SvgElement& element = document.elements_[i];
    const std::string_view id = element.Attribute("id");
    if (!id.empty()) {
      document.ids_.try_emplace(id, i);
    }
    SvgCssSubject& subject = document.subjects_[i];
    subject.attributes = element.attributes;
    subject.id = document.sheet_.Id(id);
    subject.classes = document.sheet_.Classes(element.Attribute("class"));
  }
  return document;
}

std::optional<size_t> SvgDocument::Find(std::string_view id) const {
  const auto found = ids_.find(id);
  return found == ids_.end() ? std::nullopt : std::optional(found->second);
}

uint64_t SvgDocument::CompareCost(size_t element) const {
  if (sheet_.selector_count() == 0) {
    return 0;
  }
  uint64_t depth = 0;
  uint64_t siblings = 0;
  for (size_t at = element; at != SvgElement::kNone; at = elements_[at].parent) {
    ++depth;
    siblings += subjects_[at].position;
  }
  return (sheet_.compare_cost() * depth) + (sheet_.sibling_cost() * siblings);
}

SvgDeclarations SvgDocument::Declared(size_t element) const {
  const SvgElement& declaring = elements_[element];
  SvgDeclarations declared;
  for (size_t i = 0; i < kSvgProperties; ++i) {
    declared[static_cast<SvgProperty>(i)] = TrimSvgSpace(declaring.Attribute(kSvgPropertyNames[i]));
  }
  SvgCascade sheet;
  sheet_.Apply(subjects_, element, sheet);
  SvgCascade style;
  ReadSvgDeclarations(declaring.Attribute("style"), style);
  declared.Overlay(sheet.normal);
  declared.Overlay(style.normal);
  declared.Overlay(sheet.important);
  declared.Overlay(style.important);
  return declared;
}

}  // namespace mimikit
