#include "image/svg_guard.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include "image/fail.hpp"

namespace mimikit {
namespace {

constexpr std::string_view kSpace = " \t\r\n";

// How many bytes of CSS may be gone through to remove the comments, all of them for each comment.
constexpr size_t kMaxCssCommentWork = size_t{256} << 20;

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
  std::vector<size_t> children{};
  std::vector<std::string> references{};  // The ids it points to.
  bool style = false;
  bool visiting = false;
  int height = 0;  // 0 until measured.
  int count = 0;
};

// Adds the ids that the value of an attribute points to.
void AddReferences(std::string_view name, std::string_view value,
                   std::vector<std::string>& references) {
  if (name == "href" || name == "xlink:href") {
    const size_t start = value.find_first_not_of(kSpace);
    if (start != std::string_view::npos && value[start] == '#') {
      const size_t end = value.find_last_not_of(kSpace);
      references.emplace_back(value.substr(start + 1, end - start));
    }
    return;
  }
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
    start = value.find_first_not_of(" \t\r\n'\"", start + 1);
    if (start == std::string_view::npos || value[start] != '#') {
      continue;
    }
    const size_t end = value.find_first_of("'\")", start);
    // lunasvg takes none without an end. Going on after it keeps the ids no longer than the value.
    if (end == std::string_view::npos) {
      return;
    }
    from = end;
    const std::string_view id = value.substr(start + 1, end - start - 1);
    references.emplace_back(id.substr(0, id.find_last_not_of(kSpace) + 1));
  }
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
    if (!Measure(0, 1)) {
      return "SVG refers to itself, or is too deep or large once expanded";
    }
    return nullptr;
  }

 private:
  bool CheckText(std::string text) {
    return open_.empty() || !nodes_[open_.back()].style || CheckComments(std::move(text));
  }

  // Removes the comments from `css` as lunasvg does, which loops forever on some that are not
  // closed, and starts from the front for each one. Returns whether it gets through soon enough.
  bool CheckComments(std::string css) {
    for (size_t start = css.find("/*"); start != std::string::npos; start = css.find("/*")) {
      const size_t end = css.find("*/", start + 2);
      if (end == std::string::npos || css.size() > comment_work_) {
        return false;
      }
      comment_work_ -= css.size();
      css.erase(start, end + 2 - start);
    }
    return true;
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
    Node node{.style = tag == "style"};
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
      const std::string value = Decode(svg.substr(quote + 1, end - quote - 1));
      if (name == "style" && !CheckComments(value)) {
        return std::string_view::npos;
      }
      if (name == "id") {
        ids_.emplace(value, nodes_.size());
      }
      AddReferences(name, value, node.references);
      at = end + 1;
    }
    if (!open_.empty()) {
      nodes_[open_.back()].children.push_back(nodes_.size());
    }
    const bool empty = svg[at] == '/';
    if (!empty) {
      open_.push_back(nodes_.size());
    }
    nodes_.push_back(std::move(node));
    return at + (empty ? 2 : 1);
  }

  // Finds the height and size of the expansion of a node at `depth`, and returns whether both are
  // within the limits. A node met again on its own way is a cycle.
  bool Measure(size_t index, int depth) {
    Node& node = nodes_[index];
    if (node.height != 0) {
      return depth + node.height - 1 <= kMaxSvgDepth;
    }
    if (node.visiting || depth > kMaxSvgDepth) {
      return false;
    }
    node.visiting = true;
    int height = 1;
    int count = 1;
    const auto add = [&](size_t next) {
      if (!Measure(next, depth + 1)) {
        return false;
      }
      height = std::max(height, nodes_[next].height + 1);
      count += nodes_[next].count;
      return count <= kMaxSvgElements;
    };
    for (const size_t child : node.children) {
      if (!add(child)) {
        return false;
      }
    }
    for (const std::string& reference : node.references) {
      // lunasvg takes one element of an id; counting all of them is never too little.
      const auto [first, last] = ids_.equal_range(reference);
      for (auto it = first; it != last; ++it) {
        if (!add(it->second)) {
          return false;
        }
      }
    }
    node.height = height;
    node.count = count;
    return true;
  }

  std::vector<Node> nodes_;
  std::vector<size_t> open_;  // The elements around what is read, outermost first.
  std::unordered_multimap<std::string, size_t> ids_;
  size_t comment_work_ = kMaxCssCommentWork;  // What is left of it.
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
