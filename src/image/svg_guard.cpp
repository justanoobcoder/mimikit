#include "image/svg_guard.hpp"

#include <algorithm>
#include <charconv>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "image/fail.hpp"
#include "image/svg_arcs.hpp"
#include "image/svg_styles.hpp"

namespace mimikit {
namespace {

// Takes the name of an element or attribute, as lunasvg's readIdentifier. Empty if there is none.
std::string_view TakeXmlName(std::string_view& text) {
  const auto starts = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':';
  };
  size_t length = 0;
  if (!text.empty() && starts(text.front())) {
    while (length < text.size() &&
           (starts(text[length]) || (text[length] >= '0' && text[length] <= '9') ||
            text[length] == '-' || text[length] == '.')) {
      ++length;
    }
  }
  const std::string_view name = text.substr(0, length);
  text.remove_prefix(length);
  return name;
}

// Takes text up to and with `end`, and returns what is before it, or nothing if `end` is not there.
std::optional<std::string_view> TakeUpTo(std::string_view& text, std::string_view end) {
  const size_t found = text.find(end);
  if (found == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view body = text.substr(0, found);
  text.remove_prefix(found + end.size());
  return body;
}

// Takes the rest of a DOCTYPE, which may hold declarations in brackets. Only a '[' opens them: a
// ']' outside is nothing.
bool SkipDoctype(std::string_view& text) {
  while (!text.empty() && text.front() != '>') {
    if (Skip(text, "[")) {
      for (int depth = 1; !text.empty() && depth > 0; text.remove_prefix(1)) {
        depth += text.front() == '[' ? 1 : 0;
        depth -= text.front() == ']' ? 1 : 0;
      }
    } else {
      text.remove_prefix(1);
    }
  }
  return Skip(text, ">");
}

// How many bytes of CSS may be gone through to remove the comments, all of them for each comment.
constexpr size_t kMaxCssCommentWork = size_t{256} << 20;

// How long the paths may be in all whose arcs are replaced, by many times as much text. That is
// room for some 200,000 arcs.
constexpr size_t kMaxNewPathBytes = size_t{64} << 20;

// How many comparisons it may take to apply the style rules and inherited markers to the elements,
// and how many references that may add to them.
constexpr size_t kMaxStyleWork = size_t{1} << 26;
constexpr size_t kMaxStyleReferences = size_t{1} << 20;

// How much may be looked at to measure the expansion, as an element within a cycle of markers,
// masks or clip paths is measured once on each way to it.
constexpr size_t kMaxExpansionWork = size_t{1} << 24;

void AppendUtf8(std::string& out, uint32_t code) {
  if (code < 0x80) {
    if (code != 0) {
      out += static_cast<char>(code);
    }
    return;
  }
  const int more = 1 + static_cast<int>(code >= 0x800) + static_cast<int>(code >= 0x10000);
  if (code >= 0x200000) {
    return;
  }
  out += static_cast<char>((0xFF80 >> more) | (code >> (6 * more)));
  for (int shift = 6 * (more - 1); shift >= 0; shift -= 6) {
    out += static_cast<char>(0x80 | ((code >> shift) & 0x3F));
  }
}

// Replaces the entity after an '&' at the start of `text`, as lunasvg does, and returns its length
// without the ';', or 0 if lunasvg would give up there.
size_t DecodeEntity(std::string_view text, std::string& out) {
  if (text.starts_with('#')) {
    const bool hex = text.starts_with("#x");
    size_t at = hex ? 2 : 1;
    at += text.substr(at).starts_with('+') ? 1 : 0;
    uint32_t code = 0;
    const auto [end, error] =
      std::from_chars(text.data() + at, text.data() + text.size(), code, hex ? 16 : 10);
    if (error != std::errc()) {
      return 0;
    }
    AppendUtf8(out, code);
    return static_cast<size_t>(end - text.data());
  }
  constexpr std::pair<std::string_view, char> kNamed[] = {
    {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}};
  for (const auto& [name, character] : kNamed) {
    if (text.starts_with(name)) {
      out += character;
      return name.size();
    }
  }
  return 0;
}

// The text as lunasvg reads it: it ends at the first entity that is not known or not closed.
std::string Decode(std::string_view text) {
  std::string out;
  for (size_t at = 0; at < text.size(); ++at) {
    if (text[at] != '&') {
      out += text[at];
      continue;
    }
    const size_t length = DecodeEntity(text.substr(at + 1), out);
    at += length + 1;
    if (length == 0 || at >= text.size() || text[at] != ';') {
      break;
    }
  }
  return out;
}

// An element, with what counts towards its expansion.
struct Node {
  SvgTag tag = SvgTag::kUnknown;
  size_t parent = 0;
  std::vector<size_t> children{};
  std::vector<std::string> ids{};
  std::vector<std::string> classes{};
  SvgStyle declared{};  // By its attributes.
  // All that may apply: those it declares, those of style rules and the markers it inherits.
  std::vector<const SvgReference*> references{};
  bool translucent = false;          // By its attributes or a style rule.
  bool clips = false;                // Whether one of its references is a clip path.
  std::optional<bool> needs_mask{};  // Set the first time that it clips something.
  // What lunasvg takes for its values, again for each element within it for its dashes, again for
  // each level within it for its other inherited strings, and for it with all that is in it or
  // copied into it.
  int64_t own_bytes = 0;
  int64_t dash_bytes = 0;
  int64_t string_bytes = 0;
  int64_t bytes = 0;
  std::string href{};     // That of a gradient, without its '#'.
  int visiting = 0;       // Its depth while it is being measured, else 0.
  bool measured = false;  // Whether what follows holds on every way to it.
  bool grows = false;     // Whether what follows depends on how often it is built.
  int height = 0;
  int count = 0;
  // How many surfaces lunasvg may hold at once to draw it, as kMaxSvgLayers counts.
  int layers = 0;
  // The vertices of its path or points, and what is in its expansion, for the markers.
  int own_vertices = 0;
  int shapes = 0;
  int vertices = 0;
};

// No count of shapes or vertices matters past what is too many anyway.
int Saturate(int64_t count) {
  return static_cast<int>(std::min(count, int64_t{kMaxSvgElements} + 1));
}

bool IsMarker(SvgReferenceKind kind) {
  return kind == SvgReferenceKind::kMarker || kind == SvgReferenceKind::kMarkerMid;
}

bool IsGradient(SvgTag tag) {
  return tag == SvgTag::kLinearGradient || tag == SvgTag::kRadialGradient;
}

// Whether lunasvg takes an element with this tag for such a reference; it ignores the others.
bool Takes(SvgReferenceKind kind, SvgTag tag) {
  switch (kind) {
    case SvgReferenceKind::kUse:
      // Those that it copies.
      return tag == SvgTag::kCircle || tag == SvgTag::kEllipse || tag == SvgTag::kG ||
             tag == SvgTag::kLine || tag == SvgTag::kPath || tag == SvgTag::kPolygon ||
             tag == SvgTag::kPolyline || tag == SvgTag::kRect || tag == SvgTag::kSvg ||
             tag == SvgTag::kSymbol || tag == SvgTag::kUse;
    case SvgReferenceKind::kClip:
      return tag == SvgTag::kClipPath;
    case SvgReferenceKind::kMask:
      return tag == SvgTag::kMask;
    case SvgReferenceKind::kMarker:
    case SvgReferenceKind::kMarkerMid:
      return tag == SvgTag::kMarker;
  }
  return true;
}

// Whether lunasvg draws what is in an element with this tag only where something refers to it, and
// not again while it draws it: a reference back to it is not followed, however long the way around.
bool IsDrawnOnce(SvgTag tag) {
  return tag == SvgTag::kMarker || tag == SvgTag::kMask || tag == SvgTag::kClipPath;
}

bool IsShape(SvgTag tag) {
  return tag == SvgTag::kPath || tag == SvgTag::kLine || tag == SvgTag::kPolyline ||
         tag == SvgTag::kPolygon || tag == SvgTag::kRect || tag == SvgTag::kCircle ||
         tag == SvgTag::kEllipse;
}

// What is to stand in a document instead of `old`, a view into it.
struct NewPath {
  std::string_view old{};
  std::string path{};
};

// The elements of a document, read the way lunasvg's Document::parse reads them, branch by branch.
class Document {
 public:
  // Returns why the document cannot be given to lunasvg, or nullptr.
  const char* Read(std::string_view svg) {
    std::string_view input = svg;
    while (!input.empty()) {
      if (!open_.empty()) {
        const std::string_view text = input.substr(0, input.find('<'));
        if (!TakeText(text, false)) {
          return kCommentProblem;
        }
        input.remove_prefix(text.size());
      } else if (!SkipSpaces(input)) {
        break;
      }
      const size_t open = svg.size() - input.size();
      if (!Skip(input, "<")) {
        return kFormProblem;
      }
      // Before the memory for more of them is taken; Measure counts what they expand to.
      if (nodes_.size() > kMaxSvgElements) {
        return "SVG has too many elements";
      }
      if (const char* problem = ReadMarkup(input, open)) {
        return problem;
      }
    }
    if (!open_.empty() || ignoring_ > 0 || nodes_.empty()) {
      return "SVG is not complete";
    }
    // lunasvg takes an element with such an id wherever nothing is named, so a mask, clip path,
    // marker or gradient would apply to every element.
    const std::optional<size_t> empty = Target({});
    if (empty && (IsDrawnOnce(nodes_[*empty].tag) || IsGradient(nodes_[*empty].tag))) {
      return "SVG has a mask, clip path, marker or gradient with an empty id";
    }
    if (const char* problem = ApplyStyles()) {
      return problem;
    }
    if (!InheritMarkers()) {
      return kStyleWorkProblem;
    }
    if (!Measure(0, 1, 1)) {
      return "SVG refers to itself, or is too deep or large once expanded";
    }
    if (!GradientsFit()) {
      return "SVG has gradients that take too long to paint with";
    }
    if (nodes_[0].layers > kMaxSvgLayers) {
      return "SVG nests too many transparent, masked or clipped elements";
    }
    return nullptr;
  }

  // Where the '<' of each element is that lunasvg is not to draw.
  const std::vector<size_t>& hidden() const { return hidden_; }

  // The paths that plutovg is to get instead of those in the document, in its order.
  const std::vector<NewPath>& new_paths() const { return new_paths_; }

 private:
  static constexpr const char* kFormProblem = "SVG is not well formed";
  static constexpr const char* kCommentProblem = "SVG has an unterminated CSS comment, or too many";
  static constexpr const char* kStyleWorkProblem =
    "SVG has style rules or inherited markers that take too long to apply";

  // The element that lunasvg takes for `id`: the first that has it.
  std::optional<size_t> Target(const std::string& id) const {
    const auto found = ids_.find(id);
    return found == ids_.end() ? std::nullopt : std::optional(found->second);
  }

  // Takes the text that stands in the current element. lunasvg reads CSS from that of a <style>
  // that it does not skip, comments and CDATA sections included.
  bool TakeText(std::string_view text, bool cdata) {
    if (text.empty() || open_.empty() || ignoring_ > 0 ||
        nodes_[open_.back()].tag != SvgTag::kStyle) {
      return true;
    }
    const std::optional<std::string> css = RemoveComments(cdata ? std::string(text) : Decode(text));
    css_ += css.value_or("");
    return css.has_value();
  }

  // Removes the comments from `css` as lunasvg does, which loops forever on some that are not
  // closed, and starts from the front for each one. Returns nothing if it does not get through
  // soon enough.
  std::optional<std::string> RemoveComments(std::string css) {
    for (size_t start = css.find("/*"); start != std::string::npos; start = css.find("/*")) {
      const size_t end = css.find("*/", start + 2);
      if (end == std::string::npos || !Spend(comment_work_, css.size())) {
        return std::nullopt;
      }
      css.erase(start, end + 2 - start);
    }
    return css;
  }

  // Takes what follows the '<' at `open`, and returns what is wrong with it, or nullptr.
  const char* ReadMarkup(std::string_view& input, size_t open) {
    if (Skip(input, "?")) {
      return !TakeXmlName(input).empty() && TakeUpTo(input, "?>") ? nullptr : kFormProblem;
    }
    if (Skip(input, "!")) {
      const bool comment = Skip(input, "--");
      if (comment || Skip(input, "[CDATA[")) {
        const std::optional<std::string_view> body = TakeUpTo(input, comment ? "-->" : "]]>");
        if (!body) {
          return kFormProblem;
        }
        return TakeText(*body, !comment) ? nullptr : kCommentProblem;
      }
      return Skip(input, "DOCTYPE") && SkipDoctype(input) ? nullptr : kFormProblem;
    }
    if (Skip(input, "/")) {
      return ReadEndTag(input) ? nullptr : kFormProblem;
    }
    return ReadElement(input, open);
  }

  bool ReadEndTag(std::string_view& input) {
    if (open_.empty() && ignoring_ == 0) {
      return false;
    }
    const std::string_view name = TakeXmlName(input);
    if (name.empty()) {
      return false;
    }
    // In what is skipped the names are not compared.
    if (ignoring_ > 0) {
      --ignoring_;
    } else if (SvgTagOf(name) == nodes_[open_.back()].tag) {
      open_.pop_back();
    } else {
      return false;
    }
    SkipSpaces(input);
    return Skip(input, ">");
  }

  // Takes a start tag after its '<'.
  const char* ReadElement(std::string_view& input, size_t open) {
    const std::string_view name = TakeXmlName(input);
    if (name.empty()) {
      return kFormProblem;
    }
    Node node{.tag = SvgTagOf(name)};
    if (ignoring_ > 0) {
      ++ignoring_;
    } else if (nodes_.empty() ? node.tag != SvgTag::kSvg : open_.empty()) {
      // lunasvg skips unknown elements before and after the root too, which no file needs.
      return "SVG does not have exactly one root element";
    } else if (node.tag == SvgTag::kUnknown) {
      ignoring_ = 1;
    } else if (node.tag == SvgTag::kImage || node.tag == SvgTag::kText ||
               node.tag == SvgTag::kTspan || node.tag == SvgTag::kPattern) {
      // Renamed, so that lunasvg skips them as unknown.
      ignoring_ = 1;
      hidden_.push_back(open);
    }
    const bool skipped = ignoring_ > 0;
    SkipSpaces(input);
    for (std::string_view attribute = TakeXmlName(input); !attribute.empty();
         attribute = TakeXmlName(input)) {
      SkipSpaces(input);
      if (!Skip(input, "=")) {
        return kFormProblem;
      }
      SkipSpaces(input);
      if (!input.starts_with('"') && !input.starts_with('\'')) {
        return kFormProblem;
      }
      const std::string_view quote = input.substr(0, 1);
      input.remove_prefix(1);
      const std::optional<std::string_view> value = TakeUpTo(input, quote);
      if (!value) {
        return kFormProblem;
      }
      if (skipped) {
        SkipSpaces(input);
        continue;
      }
      std::string_view read = *value;
      if (attribute == "d") {
        const std::optional<std::string_view> path = ReplaceArcs(*value);
        if (!path) {
          return "SVG has too many arcs";
        }
        read = *path;
      }
      if (!ReadAttribute(attribute, read, node)) {
        return kCommentProblem;
      }
      SkipSpaces(input);
    }
    const bool empty = Skip(input, "/");
    if (!Skip(input, ">")) {
      return kFormProblem;
    }
    if (skipped) {
      ignoring_ -= empty ? 1 : 0;
      return nullptr;
    }
    if (!open_.empty()) {
      node.parent = open_.back();
      nodes_[open_.back()].children.push_back(nodes_.size());
    }
    if (!empty) {
      open_.push_back(nodes_.size());
    }
    nodes_.push_back(std::move(node));
    return nullptr;
  }

  // Returns the path that plutovg is to get for `raw`, valid until the next call, or nothing if
  // those without arcs take too much memory.
  std::optional<std::string_view> ReplaceArcs(std::string_view raw) {
    const size_t left = kMaxNewPathBytes - new_path_bytes_;
    std::optional<std::string> path =
      raw.contains('&') ? ReplaceSvgArcs(Decode(raw), left) : ReplaceSvgArcs(raw, left);
    if (!path) {
      return raw;
    }
    if (path->size() > left) {
      return std::nullopt;
    }
    new_path_bytes_ += path->size();
    return new_paths_.emplace_back(raw, *std::move(path)).path;
  }

  // Takes what matters of an attribute of the element that is being read; lunasvg has no use for
  // most. Returns false for a style that cannot be given to it.
  bool ReadAttribute(std::string_view name, std::string_view raw, Node& node) {
    std::vector<SvgReference>& references = node.declared.references;
    if (name == "style") {
      const std::optional<std::string> css = RemoveComments(Decode(raw));
      if (css) {
        AddSvgStyleAttribute(*css, node.declared);
      }
      return css.has_value();
    }
    // As it stands, which is no shorter than what lunasvg makes of it.
    AddSvgValueBytes(name, raw, node.declared);
    if (name == "id") {
      std::string id = Decode(raw);
      ids_.try_emplace(id, nodes_.size());
      node.ids.push_back(std::move(id));
    } else if (name == "class") {
      const std::string value = Decode(raw);
      for (size_t at = value.find_first_not_of(kSpace); at != std::string::npos;
           at = value.find_first_not_of(kSpace, at)) {
        const size_t end = std::min(value.find_first_of(kSpace, at), value.size());
        node.classes.push_back(value.substr(at, end - at));
        at = end;
      }
    } else if (name == "d" || name == "points") {
      const auto numbers = static_cast<int64_t>(CountSvgNumbers(Decode(raw)));
      node.own_vertices = Saturate(int64_t{node.own_vertices} + numbers);
    } else if (name == "href" || name == "xlink:href") {
      // Only those of a <use> and of a gradient make lunasvg look at another element. The last
      // one counts.
      const std::string value = Decode(raw);
      const size_t start = value.find_first_not_of(kSpace);
      if (start != std::string::npos && value[start] == '#') {
        const size_t end = value.find_last_not_of(kSpace);
        std::string id = value.substr(start + 1, end - start);
        if (node.tag == SvgTag::kUse) {
          references.push_back({.id = std::move(id), .kind = SvgReferenceKind::kUse});
        } else if (IsGradient(node.tag)) {
          node.href = std::move(id);
        }
      }
    } else if (name == "opacity") {
      node.declared.translucent = node.declared.translucent || IsSvgTranslucent(Decode(raw));
    } else if (name == "clip-path") {
      AddSvgUrls(Decode(raw), SvgReferenceKind::kClip, references);
    } else if (name == "mask") {
      AddSvgUrls(Decode(raw), SvgReferenceKind::kMask, references);
    } else if (name == "marker-start" || name == "marker-end") {
      AddSvgUrls(Decode(raw), SvgReferenceKind::kMarker, references);
    } else if (name == "marker-mid") {
      AddSvgUrls(Decode(raw), SvgReferenceKind::kMarkerMid, references);
    }
    return true;
  }

  // Takes `cost` from the work that is left, if there is that much.
  static bool Spend(size_t& left, size_t cost) {
    if (cost > left) {
      return false;
    }
    left -= cost;
    return true;
  }

  bool Add(Node& node, const SvgReference& reference) {
    node.references.push_back(&reference);
    return ++style_references_ <= kMaxStyleReferences;
  }

  // Gives each element what it declares, and what each rule of the style sheet that may match it
  // points to. Returns what is wrong, or nullptr.
  const char* ApplyStyles() {
    std::optional<std::vector<SvgStyleRule>> rules = ParseSvgStyleSheet(css_);
    if (!rules) {
      return "SVG has a style sheet that cannot be drawn";
    }
    rules_ = *std::move(rules);
    for (Node& node : nodes_) {
      node.translucent = node.declared.translucent;
      size_t bytes = 0;  // On top of what its attributes take.
      size_t dashes = node.declared.dash_bytes;
      size_t strings = node.declared.string_bytes;
      for (const SvgReference& reference : node.declared.references) {
        node.references.push_back(&reference);
      }
      for (const SvgStyleRule& rule : rules_) {
        bool matches = false;
        for (size_t i = 0; !matches && i < rule.selectors.size(); ++i) {
          const SvgSelector& selector = rule.selectors[i];
          if (!Spend(style_work_,
                     1 + node.ids.size() + (selector.classes.size() * node.classes.size()))) {
            return kStyleWorkProblem;
          }
          matches = Matches(selector, node);
        }
        node.translucent = node.translucent || (matches && rule.style.translucent);
        bytes += matches ? rule.style.bytes : 0;
        dashes += matches ? rule.style.dash_bytes : 0;
        strings += matches ? rule.style.string_bytes : 0;
        for (size_t i = 0; matches && i < rule.style.references.size(); ++i) {
          if (!Add(node, rule.style.references[i])) {
            return kStyleWorkProblem;
          }
        }
      }
      // The element has its own copy of its dashes. No more than too many matter, which keeps the
      // products in Measure small.
      const auto declared = static_cast<int64_t>(node.declared.bytes);
      const auto limited = [](size_t size) {
        return static_cast<int64_t>(std::min(size, kMaxSvgBytes + 1));
      };
      node.own_bytes = declared + limited(bytes + dashes);
      node.dash_bytes = limited(dashes);
      node.string_bytes = limited(strings);
      max_bytes_ += declared;
      // Once, as an element can have many references.
      node.clips = std::ranges::any_of(node.references, [](const SvgReference* to) {
        return to->kind == SvgReferenceKind::kClip;
      });
    }
    return nullptr;
  }

  static bool Matches(const SvgSelector& selector, const Node& node) {
    return (!selector.tag || *selector.tag == node.tag) &&
           (selector.id.empty() || std::ranges::contains(node.ids, selector.id)) &&
           std::ranges::all_of(selector.classes, [&node](std::string_view name) {
             return std::ranges::contains(node.classes, name);
           });
  }

  // Markers are inherited, so each element takes those of the one around it. Returns false if that
  // takes too long.
  bool InheritMarkers() {
    // In the order of the document, so the parent already has its own.
    for (size_t index = 1; index < nodes_.size(); ++index) {
      Node& node = nodes_[index];
      const Node& parent = nodes_[node.parent];
      for (const SvgReference* reference : parent.references) {
        if (!Spend(style_work_, 1 + node.references.size())) {
          return false;
        }
        const bool has = std::ranges::any_of(node.references, [reference](const SvgReference* own) {
          return own->kind == reference->kind && own->id == reference->id;
        });
        if (IsMarker(reference->kind) && !has && !Add(node, *reference)) {
          return false;
        }
      }
    }
    return true;
  }

  // Whether the walks of lunasvg through the gradients are short enough. For each shape that it
  // paints with one, it goes through those that it takes from, one after another until one comes
  // again, and through the stops of one of them.
  bool GradientsFit() {
    const size_t longest = kMaxSvgGradientWork / static_cast<size_t>(nodes_[0].count);
    std::vector<size_t> seen(nodes_.size());  // On which walk, by where it started.
    for (size_t start = 1; start < nodes_.size(); ++start) {
      size_t walk = 0;
      for (size_t at = start; IsGradient(nodes_[at].tag) && seen[at] != start;) {
        seen[at] = start;
        walk += 1 + nodes_[at].children.size() + (nodes_[at].href.size() / 64);
        if (walk > longest) {
          return false;
        }
        at = Target(nodes_[at].href).value_or(0);  // The root is no gradient.
      }
    }
    return true;
  }

  // Finds the height, size and layers of the expansion of a node at `depth`, and returns whether
  // they are within the limits. A node met again on its own way is a cycle, which is an error
  // unless lunasvg stops there.
  //
  // `builds` is how often lunasvg builds this copy of the node, which counts for a <use> in it:
  // each time, it adds another copy of its target, and builds all the copies that it has. So the
  // first of them is built builds + 1 times in the end, and the last one twice. That is for a
  // target that was built before the <use>, as each target is taken to be, which is never too
  // little.
  bool Measure(size_t index, int depth, int builds) {
    Node& node = nodes_[index];
    if (node.measured && (builds == 1 || !node.grows)) {
      return depth + node.height - 1 <= kMaxSvgDepth;
    }
    if (node.visiting != 0 || depth > kMaxSvgDepth ||
        !Spend(expansion_work_, 1 + node.children.size() + node.references.size())) {
      return false;
    }
    node.visiting = depth;
    // The depth of the outermost element that a reference in here stopped at.
    const int outer = std::exchange(stopped_at_, INT_MAX);
    const bool use = node.tag == SvgTag::kUse;
    int height = 1;
    int64_t count = 1;
    int64_t bytes = node.own_bytes;
    int layers = 0;  // Of what is in it.
    bool grows = false;
    node.shapes = IsShape(node.tag) ? 1 : 0;
    // Rectangles, circles and ellipses have no more than 10.
    node.vertices = node.shapes == 0 ? 0 : std::max(node.own_vertices, 10);
    // Adds `times` copies of `next`, `below` elements further down, each built `next_builds` times.
    // Only what is `held`, in the node or as a copy in it, takes memory; what is referred to is
    // only drawn again.
    const auto add = [&](size_t next, int times, int below, int next_builds, bool held) {
      const Node& target = nodes_[next];
      if (target.visiting != 0 && IsDrawnOnce(target.tag)) {
        stopped_at_ = std::min(stopped_at_, target.visiting);
        return true;
      }
      if (!Measure(next, depth + below, next_builds)) {
        return false;
      }
      height = std::max(height, below + nodes_[next].height);
      layers = std::max(layers, nodes_[next].layers);
      const int64_t copied = int64_t{times} * target.count;
      count += copied;
      if (count > kMaxSvgElements) {
        return false;
      }
      if (held) {
        bytes += (int64_t{times} * target.bytes) + (node.dash_bytes * copied);
      }
      return bytes <= max_bytes_;
    };
    const auto hold = [&node](const Node& next) {
      node.shapes = Saturate(int64_t{node.shapes} + next.shapes);
      node.vertices = Saturate(int64_t{node.vertices} + next.vertices);
    };
    for (const size_t child : node.children) {
      if (!add(child, 1, 1, builds, true)) {
        return false;
      }
      grows = grows || nodes_[child].grows;
      hold(nodes_[child]);
    }
    for (const SvgReference* reference : node.references) {
      if (IsMarker(reference->kind)) {
        continue;
      }
      if (!Spend(expansion_work_, 1 + (reference->id.size() / 64))) {
        return false;
      }
      const std::optional<size_t> next = Target(reference->id);
      if (!next || !Takes(reference->kind, nodes_[*next].tag)) {
        continue;
      }
      // Only a <use> copies; what else is referred to is drawn as it stands in the document.
      const bool copies = reference->kind == SvgReferenceKind::kUse;
      grows = grows || copies;
      const int last_builds = copies ? builds + 1 : 1;
      for (int next_builds = copies ? 2 : 1; next_builds <= last_builds; ++next_builds) {
        if (!add(*next, 1, 1, next_builds, copies)) {
          return false;
        }
        if (use) {
          hold(nodes_[*next]);
        }
      }
    }
    // Only shapes have markers. Those of a <use> are drawn by the shapes of its copy, at its end.
    const int below = use ? height : 1;
    for (const SvgReference* reference : node.references) {
      const int times =
        reference->kind == SvgReferenceKind::kMarkerMid ? node.vertices : node.shapes;
      if (!IsMarker(reference->kind) || times == 0 || (!use && !IsShape(node.tag))) {
        continue;
      }
      const std::optional<size_t> next = Target(reference->id);
      if (!Spend(expansion_work_, 1 + (reference->id.size() / 64)) ||
          (next && Takes(reference->kind, nodes_[*next].tag) &&
           !add(*next, times, below, 1, false))) {
        return false;
      }
    }
    // The states of the layout, one for each level, hold the inherited strings.
    bytes += node.string_bytes * height;
    if (bytes > max_bytes_) {
      return false;
    }
    node.bytes = bytes;
    node.layers = layers + (Composites(node) ? 1 : 0);
    node.height = height;
    node.count = static_cast<int>(count);
    node.visiting = 0;
    node.grows = grows;
    // What stopped at an element further out can be more on another way here, without it.
    const bool stopped_further_out = stopped_at_ < depth;
    stopped_at_ = std::min(outer, stopped_further_out ? stopped_at_ : INT_MAX);
    node.measured = !stopped_further_out && (builds == 1 || !grows);
    return true;
  }

  // Whether lunasvg may draw `node` into a surface of its own, to blend that afterwards.
  bool Composites(const Node& node) {
    return node.translucent || std::ranges::any_of(node.references, [this](const SvgReference* to) {
             if (to->kind != SvgReferenceKind::kClip) {
               return to->kind == SvgReferenceKind::kMask;
             }
             const std::optional<size_t> clip = Target(to->id);
             return clip && NeedsMask(nodes_[*clip]);
           });
  }

  // Whether `node` may be a clip path that lunasvg draws as a mask: one of more than one shape, or
  // with clip paths on it or in it. A single rectangle, as most are, only limits where it draws.
  bool NeedsMask(Node& node) {
    if (node.needs_mask) {
      return *node.needs_mask;
    }
    // What a <use> in it copies counts as part of it.
    const auto clipped_copy = [this](const SvgReference* to) {
      const std::optional<size_t> next = Target(to->id);
      return to->kind == SvgReferenceKind::kUse && next && nodes_[*next].clips;
    };
    node.needs_mask =
      node.tag == SvgTag::kClipPath &&
      (node.children.size() > 1 || node.clips ||
       std::ranges::any_of(node.children, [this, &clipped_copy](size_t child) {
         return nodes_[child].clips || std::ranges::any_of(nodes_[child].references, clipped_copy);
       }));
    return *node.needs_mask;
  }

  std::vector<Node> nodes_;
  std::vector<size_t> open_;    // The elements around what is read, outermost first.
  size_t ignoring_ = 0;         // How deep in an element that lunasvg skips.
  std::vector<size_t> hidden_;  // As hidden() returns it.
  std::vector<NewPath> new_paths_;
  size_t new_path_bytes_ = 0;
  std::unordered_map<std::string, size_t> ids_;  // The first element of each.
  std::string css_;                              // The style sheet, without its comments.
  std::vector<SvgStyleRule> rules_;
  size_t comment_work_ = kMaxCssCommentWork;   // What is left of it.
  size_t style_work_ = kMaxStyleWork;          // What is left of it.
  size_t style_references_ = 0;                // How many were added to elements.
  size_t expansion_work_ = kMaxExpansionWork;  // What is left of it.
  // With what the attributes of the document take. A file has at most kMaxImageBytes, new paths add
  // no more than that, and each of them counts for less than 100, so this stays below 2^34. Measure
  // multiplies it, or less, by at most kMaxSvgElements, which is below 2^18, so no product comes
  // near the end of int64_t.
  int64_t max_bytes_ = kMaxSvgBytes;
  int stopped_at_ = INT_MAX;  // As Measure keeps it.
};

}  // namespace

std::expected<std::string, Error> GuardSvg(std::string_view svg) {
  // lunasvg does not know a byte order mark.
  if (svg.starts_with("\xEF\xBB\xBF")) {
    svg.remove_prefix(3);
  }
  Document document;
  if (const char* problem = document.Read(svg)) {
    return Fail(problem);
  }
  std::string safe(svg);
  // An unknown element is skipped with all that is in it. Only the tags that were read as such are
  // renamed, as the same characters may stand in an id.
  for (const size_t open : document.hidden()) {
    safe[open + 1] = '_';
  }
  if (document.new_paths().empty()) {
    return safe;
  }
  std::string result;
  size_t done = 0;
  for (const auto& [old, path] : document.new_paths()) {
    const auto start = static_cast<size_t>(old.data() - svg.data());
    result.append(safe, done, start - done);
    result += path;
    done = start + old.size();
  }
  return result.append(safe, done);
}

}  // namespace mimikit
