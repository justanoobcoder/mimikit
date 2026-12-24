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
#include "image/svg_styles.hpp"

namespace mimikit {
namespace {

constexpr std::string_view kSpace = " \t\r\n";

// How many bytes of CSS may be gone through to remove the comments, all of them for each comment.
constexpr size_t kMaxCssCommentWork = size_t{256} << 20;

// How many comparisons it may take to apply the style rules and inherited markers to the elements,
// and how many references that may add to them.
constexpr size_t kMaxStyleWork = size_t{1} << 24;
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
  std::string_view tag{};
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
  int visiting = 0;                  // Its depth while it is being measured, else 0.
  bool measured = false;             // Whether what follows holds on every way to it.
  int height = 0;
  int count = 0;
  int layers =
    0;  // How many surfaces lunasvg may hold at once to draw it, as kMaxSvgLayers counts.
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

// Whether lunasvg takes an element with this tag for such a reference; it ignores the others.
bool Takes(SvgReferenceKind kind, std::string_view tag) {
  switch (kind) {
    case SvgReferenceKind::kOther:
      return true;
    case SvgReferenceKind::kClip:
      return tag == "clipPath";
    case SvgReferenceKind::kMask:
      return tag == "mask";
    case SvgReferenceKind::kMarker:
    case SvgReferenceKind::kMarkerMid:
      return tag == "marker";
  }
  return true;
}

// Whether lunasvg draws an element with this tag only where something refers to it, and not again
// while it draws it: a reference back to it is not followed, however long the way around.
bool IsDrawnOnce(std::string_view tag) {
  return tag == "marker" || tag == "mask" || tag == "clipPath";
}

bool IsShape(std::string_view tag) {
  return tag == "path" || tag == "line" || tag == "polyline" || tag == "polygon" || tag == "rect" ||
         tag == "circle" || tag == "ellipse";
}

// At least how many vertices the path or points in `data` have: one for each run of digits and each
// command.
int Vertices(std::string_view data) {
  int64_t count = 1;
  bool digits = false;
  for (const char c : data) {
    const bool digit = c >= '0' && c <= '9';
    count += (digit && !digits) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ? 1 : 0;
    digits = digit;
  }
  return Saturate(count);
}

// Adds the ids that the value of an attribute points to.
void AddReferences(std::string_view name, std::string_view value,
                   std::vector<SvgReference>& references) {
  if (name == "href" || name == "xlink:href") {
    const size_t start = value.find_first_not_of(kSpace);
    if (start != std::string_view::npos && value[start] == '#') {
      const size_t end = value.find_last_not_of(kSpace);
      references.push_back({.id = std::string(value.substr(start + 1, end - start))});
    }
    return;
  }
  SvgReferenceKind kind = SvgReferenceKind::kOther;
  if (name == "clip-path") {
    kind = SvgReferenceKind::kClip;
  } else if (name == "mask") {
    kind = SvgReferenceKind::kMask;
  } else if (name == "marker-mid") {
    kind = SvgReferenceKind::kMarkerMid;
  } else if (name == "marker-start" || name == "marker-end") {
    kind = SvgReferenceKind::kMarker;
  }
  AddSvgUrls(value, kind, references);
}

// The elements of a document, read the way lunasvg reads them.
class Document {
 public:
  // Returns why the document cannot be given to lunasvg, or nullptr.
  const char* Read(std::string_view svg) {
    for (size_t at = 0; at < svg.size();) {
      const size_t open = std::min(svg.find('<', at), svg.size());
      if (!CheckText(Decode(svg.substr(at, open - at)))) {
        return "SVG has an unterminated CSS comment, or too many";
      }
      if (open == svg.size()) {
        break;
      }
      // Before the memory for more of them is taken; Measure counts what they expand to.
      if (nodes_.size() > kMaxSvgElements) {
        return "SVG has too many elements";
      }
      at = ReadMarkup(svg, open);
      if (at == std::string_view::npos) {
        return "SVG is not well formed";
      }
    }
    if (!open_.empty() || nodes_.empty()) {
      return "SVG is not complete";
    }
    if (!ApplyStyles() || !InheritMarkers()) {
      return "SVG has style rules or inherited markers that take too long to apply";
    }
    if (!Measure(0, 1)) {
      return "SVG refers to itself, or is too deep or large once expanded";
    }
    if (nodes_[0].layers > kMaxSvgLayers) {
      return "SVG nests too many transparent, masked or clipped elements";
    }
    return nullptr;
  }

 private:
  bool CheckText(std::string text) {
    if (open_.empty() || nodes_[open_.back()].tag != "style") {
      return true;
    }
    const std::optional<std::string> css = RemoveComments(std::move(text));
    css_ += css.value_or("");
    return css.has_value();
  }

  // Removes the comments from `css` as lunasvg does, which loops forever on some that are not
  // closed, and starts from the front for each one. Returns nothing if it does not get through
  // soon enough.
  std::optional<std::string> RemoveComments(std::string css) {
    for (size_t start = css.find("/*"); start != std::string::npos; start = css.find("/*")) {
      const size_t end = css.find("*/", start + 2);
      if (end == std::string::npos || css.size() > comment_work_) {
        return std::nullopt;
      }
      comment_work_ -= css.size();
      css.erase(start, end + 2 - start);
    }
    return css;
  }

  // Reads what starts at the '<' at `open`, and returns where it ends, or npos.
  size_t ReadMarkup(std::string_view svg, size_t open) {
    const std::string_view rest = svg.substr(open);
    const auto after = [svg](std::string_view end, size_t from) {
      const size_t found = svg.find(end, from);
      return found == std::string_view::npos ? found : found + end.size();
    };
    for (const auto& [start, end] :
         {std::pair<std::string_view, std::string_view>{"<!--", "-->"}, {"<![CDATA[", "]]>"}}) {
      if (rest.starts_with(start)) {
        const size_t next = after(end, open + start.size());
        if (next == std::string_view::npos) {
          return next;
        }
        // lunasvg takes comments inside <style> as CSS too.
        const std::string_view body =
          svg.substr(open + start.size(), next - end.size() - open - start.size());
        return CheckText(start == "<!--" ? Decode(body) : std::string(body))
                 ? next
                 : std::string_view::npos;
      }
    }
    if (rest.starts_with("<?")) {
      return after("?>", open + 2);
    }
    if (rest.starts_with("<!")) {
      // A DOCTYPE, which may hold declarations in brackets.
      int brackets = 0;
      for (size_t at = open + 2; at < svg.size(); ++at) {
        brackets += svg[at] == '[' ? 1 : 0;
        brackets -= svg[at] == ']' ? 1 : 0;
        if (svg[at] == '>' && brackets <= 0) {
          return at + 1;
        }
      }
      return std::string_view::npos;
    }
    if (rest.starts_with("</")) {
      if (open_.empty()) {
        return std::string_view::npos;
      }
      open_.pop_back();
      return after(">", open + 2);
    }
    return ReadElement(svg, open);
  }

  size_t ReadElement(std::string_view svg, size_t open) {
    constexpr std::string_view kNameEnd = " \t\r\n/>=";
    size_t at = std::min(svg.find_first_of(kNameEnd, open + 1), svg.size());
    const std::string_view tag = svg.substr(open + 1, at - open - 1);
    Node node{.tag = tag};
    while (true) {
      at = svg.find_first_not_of(kSpace, at);
      if (at == std::string_view::npos) {
        return at;
      }
      if (svg[at] == '>' || svg.substr(at).starts_with("/>")) {
        break;
      }
      const size_t name_end = std::min(svg.find_first_of(kNameEnd, at), svg.size());
      const std::string_view name = svg.substr(at, name_end - at);
      const size_t equals = svg.find_first_not_of(kSpace, name_end);
      if (name.empty() || equals == std::string_view::npos || svg[equals] != '=') {
        return std::string_view::npos;
      }
      const size_t quote = svg.find_first_not_of(kSpace, equals + 1);
      if (quote == std::string_view::npos || (svg[quote] != '"' && svg[quote] != '\'')) {
        return std::string_view::npos;
      }
      const size_t end = svg.find(svg[quote], quote + 1);
      if (end == std::string_view::npos) {
        return end;
      }
      if (!ReadAttribute(name, Decode(svg.substr(quote + 1, end - quote - 1)), node)) {
        return std::string_view::npos;
      }
      at = end + 1;
    }
    if (!open_.empty()) {
      node.parent = open_.back();
      nodes_[open_.back()].children.push_back(nodes_.size());
    }
    const bool empty = svg[at] == '/';
    if (!empty) {
      open_.push_back(nodes_.size());
    }
    nodes_.push_back(std::move(node));
    return at + (empty ? 2 : 1);
  }

  // Takes what matters of an attribute of the element that is being read. Returns false for a
  // style that cannot be given to lunasvg.
  bool ReadAttribute(std::string_view name, std::string value, Node& node) {
    if (name == "style") {
      const std::optional<std::string> css = RemoveComments(std::move(value));
      if (css) {
        AddSvgDeclarations(*css, ";", node.declared);
      }
      return css.has_value();
    }
    if (name == "id") {
      ids_.emplace(value, nodes_.size());
      node.ids.push_back(std::move(value));
    } else if (name == "class") {
      for (size_t at = value.find_first_not_of(kSpace); at != std::string::npos;
           at = value.find_first_not_of(kSpace, at)) {
        const size_t end = std::min(value.find_first_of(kSpace, at), value.size());
        node.classes.push_back(value.substr(at, end - at));
        at = end;
      }
    } else {
      if (name == "d" || name == "points") {
        node.own_vertices = Saturate(int64_t{node.own_vertices} + Vertices(value));
      }
      if (name == "opacity") {
        node.declared.translucent = node.declared.translucent || IsSvgTranslucent(value);
      }
      AddReferences(name, value, node.declared.references);
    }
    return true;
  }

  // Takes `cost` from the work that is left for styles and markers, if there is that much.
  bool Spend(size_t cost) {
    if (cost > style_work_) {
      return false;
    }
    style_work_ -= cost;
    return true;
  }

  bool Add(Node& node, const SvgReference& reference) {
    node.references.push_back(&reference);
    return ++style_references_ <= kMaxStyleReferences;
  }

  // Gives each element what it declares, and what each rule of the style sheet that may match it
  // points to. Returns false if that takes too long.
  bool ApplyStyles() {
    rules_ = ParseSvgStyleSheet(css_);
    for (Node& node : nodes_) {
      node.translucent = node.declared.translucent;
      for (const SvgReference& reference : node.declared.references) {
        node.references.push_back(&reference);
      }
      for (const SvgStyleRule& rule : rules_) {
        bool matches = false;
        for (size_t i = 0; !matches && i < rule.selectors.size(); ++i) {
          const SvgSelector& selector = rule.selectors[i];
          if (!Spend(1 + node.ids.size() + (selector.classes.size() * node.classes.size()))) {
            return false;
          }
          matches = Matches(selector, node);
        }
        node.translucent = node.translucent || (matches && rule.style.translucent);
        for (size_t i = 0; matches && i < rule.style.references.size(); ++i) {
          if (!Add(node, rule.style.references[i])) {
            return false;
          }
        }
      }
      // Once, as an element can have many references.
      node.clips = std::ranges::any_of(node.references, [](const SvgReference* to) {
        return to->kind == SvgReferenceKind::kClip;
      });
    }
    return true;
  }

  static bool Matches(const SvgSelector& selector, const Node& node) {
    return (selector.tag.empty() || selector.tag == node.tag) &&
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
        if (!Spend(1 + node.references.size())) {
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

  // Finds the height, size and layers of the expansion of a node at `depth`, and returns whether
  // they are within the limits. A node met again on its own way is a cycle, which is an error
  // unless lunasvg stops there.
  bool Measure(size_t index, int depth) {
    Node& node = nodes_[index];
    if (node.measured) {
      return depth + node.height - 1 <= kMaxSvgDepth;
    }
    if (node.visiting != 0 || depth > kMaxSvgDepth ||
        !SpendExpansion(1 + node.children.size() + node.references.size())) {
      return false;
    }
    node.visiting = depth;
    // The depth of the outermost element that a reference in here stopped at.
    const int outer = std::exchange(stopped_at_, INT_MAX);
    const bool use = node.tag == "use";
    int height = 1;
    int64_t count = 1;
    int layers = 0;  // Of what is in it.
    node.shapes = IsShape(node.tag) ? 1 : 0;
    // Rectangles, circles and ellipses have no more than 10.
    node.vertices = node.shapes == 0 ? 0 : std::max(node.own_vertices, 10);
    // Adds `times` copies of `next`, `below` elements further down.
    const auto add = [&](size_t next, int times, int below) {
      const Node& target = nodes_[next];
      if (target.visiting != 0 && IsDrawnOnce(target.tag)) {
        stopped_at_ = std::min(stopped_at_, target.visiting);
        return true;
      }
      if (!Measure(next, depth + below)) {
        return false;
      }
      height = std::max(height, below + nodes_[next].height);
      layers = std::max(layers, nodes_[next].layers);
      count += int64_t{times} * nodes_[next].count;
      return count <= kMaxSvgElements;
    };
    const auto hold = [&node](const Node& next) {
      node.shapes = Saturate(int64_t{node.shapes} + next.shapes);
      node.vertices = Saturate(int64_t{node.vertices} + next.vertices);
    };
    // lunasvg takes one element of an id; counting all of them is never too little.
    const auto targets = [this](const std::string& id) {
      const auto [first, last] = ids_.equal_range(id);
      return std::ranges::subrange(first, last);
    };
    for (const size_t child : node.children) {
      if (!add(child, 1, 1)) {
        return false;
      }
      hold(nodes_[child]);
    }
    for (const SvgReference* reference : node.references) {
      if (IsMarker(reference->kind)) {
        continue;
      }
      for (const auto& [id, next] : targets(reference->id)) {
        if (!SpendExpansion(1 + (id.size() / 64))) {
          return false;
        }
        if (!Takes(reference->kind, nodes_[next].tag)) {
          continue;
        }
        if (!add(next, 1, 1)) {
          return false;
        }
        if (use) {
          hold(nodes_[next]);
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
      for (const auto& [id, next] : targets(reference->id)) {
        if (!SpendExpansion(1 + (id.size() / 64)) ||
            (Takes(reference->kind, nodes_[next].tag) && !add(next, times, below))) {
          return false;
        }
      }
    }
    node.layers = layers + (Composites(node) ? 1 : 0);
    node.height = height;
    node.count = static_cast<int>(count);
    node.visiting = 0;
    // What stopped at an element further out can be more on another way here, without it.
    node.measured = stopped_at_ >= depth;
    stopped_at_ = std::min(outer, node.measured ? INT_MAX : stopped_at_);
    return true;
  }

  bool SpendExpansion(size_t cost) {
    if (cost > expansion_work_) {
      return false;
    }
    expansion_work_ -= cost;
    return true;
  }

  // Whether lunasvg may draw `node` into a surface of its own, to blend that afterwards.
  bool Composites(const Node& node) {
    return node.translucent || std::ranges::any_of(node.references, [this](const SvgReference* to) {
             if (to->kind != SvgReferenceKind::kClip) {
               return to->kind == SvgReferenceKind::kMask;
             }
             const auto [first, last] = ids_.equal_range(to->id);
             return std::ranges::any_of(std::ranges::subrange(first, last), [this](const auto& id) {
               return NeedsMask(nodes_[id.second]);
             });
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
      const auto [first, last] = ids_.equal_range(to->id);
      return to->kind == SvgReferenceKind::kOther &&
             std::ranges::any_of(std::ranges::subrange(first, last),
                                 [this](const auto& id) { return nodes_[id.second].clips; });
    };
    node.needs_mask =
      node.tag == "clipPath" &&
      (node.children.size() > 1 || node.clips ||
       std::ranges::any_of(node.children, [this, &clipped_copy](size_t child) {
         return nodes_[child].clips || std::ranges::any_of(nodes_[child].references, clipped_copy);
       }));
    return *node.needs_mask;
  }

  std::vector<Node> nodes_;
  std::vector<size_t> open_;  // The elements around what is read, outermost first.
  std::unordered_multimap<std::string, size_t> ids_;
  std::string css_;  // The style sheet, without its comments.
  std::vector<SvgStyleRule> rules_;
  size_t comment_work_ = kMaxCssCommentWork;   // What is left of it.
  size_t style_work_ = kMaxStyleWork;          // What is left of it.
  size_t style_references_ = 0;                // How many were added to elements.
  size_t expansion_work_ = kMaxExpansionWork;  // What is left of it.
  int stopped_at_ = INT_MAX;                   // As Measure keeps it.
};

}  // namespace

std::expected<std::string, Error> GuardSvg(std::string_view svg) {
  // lunasvg does not know a byte order mark.
  if (svg.starts_with("\xEF\xBB\xBF")) {
    svg.remove_prefix(3);
  }
  if (const char* problem = Document().Read(svg)) {
    return Fail(problem);
  }
  std::string safe(svg);
  // An unknown element is skipped with all that is in it.
  for (const std::string_view element : {"<image", "<text", "<pattern"}) {
    for (size_t at = safe.find(element); at != std::string::npos; at = safe.find(element, at)) {
      safe[at + 1] = '_';
    }
  }
  return safe;
}

}  // namespace mimikit
