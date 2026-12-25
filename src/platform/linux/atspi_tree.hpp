#ifndef MIMIKIT_PLATFORM_LINUX_ATSPI_TREE_HPP_
#define MIMIKIT_PLATFORM_LINUX_ATSPI_TREE_HPP_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include "core/accessibility.hpp"
#include "mimikit/geometry.hpp"

namespace mimikit {

// An accessible tree in the terms of AT-SPI, and what to tell when it changes. Knows no bus, so
// that tests need none. The names and numbers are those of atspi-constants.h and the XML files of
// at-spi2-core.

inline constexpr const char* kAtspiAccessible = "org.a11y.atspi.Accessible";
inline constexpr const char* kAtspiAction = "org.a11y.atspi.Action";
inline constexpr const char* kAtspiComponent = "org.a11y.atspi.Component";
inline constexpr const char* kAtspiEditableText = "org.a11y.atspi.EditableText";
inline constexpr const char* kAtspiHyperlink = "org.a11y.atspi.Hyperlink";
inline constexpr const char* kAtspiHypertext = "org.a11y.atspi.Hypertext";
inline constexpr const char* kAtspiSelection = "org.a11y.atspi.Selection";
inline constexpr const char* kAtspiText = "org.a11y.atspi.Text";
inline constexpr const char* kAtspiValue = "org.a11y.atspi.Value";
inline constexpr const char* kAtspiObjectEvent = "org.a11y.atspi.Event.Object";
inline constexpr const char* kAtspiWindowEvent = "org.a11y.atspi.Event.Window";

struct AtspiRole {
  uint32_t number = 0;
  const char* name = "";
};

struct AccessibleIdHash {
  size_t operator()(const AccessibleId& id) const {
    // No widget has many parts, so few ids share a hash.
    return std::hash<uint64_t>()(id.widget ^ (uint64_t{id.part} << 40U));
  }
};

// Something that a node can be asked to do through its Action interface.
struct AtspiAction {
  const char* name = nullptr;
  AccessibleAction::Kind kind = AccessibleAction::Kind::kClick;
};

// The content of one window. Nodes are named by their place in `nodes`; 0 is the window.
class AtspiTree {
 public:
  // Copes with a tree that breaks the rules of AccessibleTree, and with text that is not UTF-8,
  // which D-Bus does not carry. `popup` tells whether the window is one.
  AtspiTree(AccessibleTree tree, bool popup);

  // Never empty.
  const std::vector<AccessibleNode>& nodes() const { return tree_.nodes; }
  bool active() const { return tree_.active; }

  std::optional<size_t> Find(AccessibleId id) const;
  std::span<const size_t> children(size_t node) const;
  size_t index_in_parent(size_t node) const { return index_in_parent_[node]; }

  AtspiRole role(size_t node) const;
  // A bit for each AtspiStateType.
  uint64_t states(size_t node) const;
  std::vector<const char*> interfaces(size_t node) const;
  // With a click first, which clients take the first one for.
  std::vector<AtspiAction> actions(size_t node) const;
  // Whether anybody may read its text: never that of a password.
  bool has_text(size_t node) const;
  // The node with the focus, if the window is active.
  std::optional<size_t> focused() const;
  // Whether it is chosen among its siblings, as a row or a radio button.
  bool selected(size_t node) const;
  std::vector<size_t> SelectedChildren(size_t node) const;
  // The children of `node` that are links in its text, in the order of that.
  std::vector<size_t> Links(size_t node) const;
  // Returns the topmost visible node at `point` of the window, among `node` and what is in it.
  std::optional<size_t> NodeAt(size_t node, Point point) const;

 private:
  AccessibleTree tree_;
  bool popup_;
  std::unordered_map<AccessibleId, size_t, AccessibleIdHash> places_;
  // The children of node i are those from first_child_[i] to first_child_[i + 1].
  std::vector<size_t> children_;
  std::vector<size_t> first_child_;
  std::vector<size_t> index_in_parent_;
};

// A signal of AT-SPI.
struct AtspiEvent {
  AccessibleId source{};
  const char* interface = "";
  const char* member = "";
  const char* detail = "";
  int32_t detail1 = 0;
  int32_t detail2 = 0;
  // An AccessibleId stands for a reference to that object of the same window.
  std::variant<int32_t, uint32_t, double, std::string, AccessibleId> value{};
};

// Returns what to tell of a window that changed from `before`, null for a new one, to `after`, in
// this order. Takes about linear time.
std::vector<AtspiEvent> CompareTrees(const AtspiTree* before, const AtspiTree& after);

// Returns what to tell of the text of `node`, in the order that GTK has, which Orca expects: what
// was deleted, what was inserted, the cursor and the selection. A change in several places is told
// as one that spans them.
std::vector<AtspiEvent> CompareTexts(AccessibleId node, const AccessibleText& before,
                                     const AccessibleText& after);

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_ATSPI_TREE_HPP_
