#include "platform/linux/atspi_tree.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "core/accessibility.hpp"
#include "mimikit/geometry.hpp"
#include "text/unicode.hpp"

namespace mimikit {
namespace {

// The values of AtspiStateType that are used, with their names.
struct State {
  uint32_t bit = 0;
  const char* name = "";
};
constexpr State kActive{1, "active"};
constexpr State kChecked{4, "checked"};
constexpr State kCollapsed{5, "collapsed"};
constexpr State kEditable{7, "editable"};
constexpr State kEnabled{8, "enabled"};
constexpr State kExpandable{9, "expandable"};
constexpr State kExpanded{10, "expanded"};
constexpr State kFocusable{11, "focusable"};
constexpr State kFocused{12, "focused"};
constexpr State kModal{16, "modal"};
constexpr State kMultiLine{17, "multi-line"};
constexpr State kSelectable{22, "selectable"};
constexpr State kSelected{23, "selected"};
constexpr State kSensitive{24, "sensitive"};
constexpr State kShowing{25, "showing"};
constexpr State kSingleLine{26, "single-line"};
constexpr State kVisible{30, "visible"};
constexpr State kIndeterminate{32, "indeterminate"};
constexpr State kCheckable{41, "checkable"};
constexpr State kHasPopup{42, "has-popup"};
constexpr State kReadOnly{43, "read-only"};

constexpr uint64_t Bit(const State& state) { return uint64_t{1} << state.bit; }

// Replaces what D-Bus refuses in a string: bytes that are not UTF-8, and noncharacters.
void MakeValid(std::string& text) {
  if (std::ranges::all_of(text, [](char c) { return static_cast<unsigned char>(c) < 0x80; })) {
    return;
  }
  const DecodedText decoded = DecodeUtf8(text);
  std::string valid;
  valid.reserve(text.size());
  for (size_t i = 0; i < decoded.code_points.size(); ++i) {
    const char32_t c = decoded.code_points[i];
    if (c == 0xFFFD || (c >= 0xFDD0 && c <= 0xFDEF) || (c & 0xFFFEU) == 0xFFFE) {
      valid += "\uFFFD";
    } else {
      valid.append(text, decoded.offsets[i], decoded.offsets[i + 1] - decoded.offsets[i]);
    }
  }
  text = std::move(valid);
}

}  // namespace

AtspiTree::AtspiTree(AccessibleTree tree, bool popup) : tree_(std::move(tree)), popup_(popup) {
  std::vector<AccessibleNode>& nodes = tree_.nodes;
  if (nodes.empty()) {
    nodes.push_back({.role = Role::kWindow});
  }
  nodes[0].parent = AccessibleNode::kNoParent;
  places_.reserve(nodes.size());
  first_child_.resize(nodes.size() + 1);
  for (size_t i = 0; i < nodes.size(); ++i) {
    MakeValid(nodes[i].name);
    MakeValid(nodes[i].description);
    places_.try_emplace(nodes[i].id, i);
    if (i > 0) {
      if (nodes[i].parent >= i) {
        nodes[i].parent = 0;
      }
      ++first_child_[nodes[i].parent + 1];
    }
  }
  for (size_t i = 0; i < nodes.size(); ++i) {
    first_child_[i + 1] += first_child_[i];
  }
  children_.resize(nodes.size() - 1);
  index_in_parent_.resize(nodes.size());
  std::vector<size_t> count(nodes.size());
  for (size_t i = 1; i < nodes.size(); ++i) {
    const size_t parent = nodes[i].parent;
    index_in_parent_[i] = count[parent]++;
    children_[first_child_[parent] + index_in_parent_[i]] = i;
  }
}

std::optional<size_t> AtspiTree::Find(AccessibleId id) const {
  const auto found = places_.find(id);
  return found == places_.end() ? std::nullopt : std::optional(found->second);
}

std::span<const size_t> AtspiTree::children(size_t node) const {
  return std::span(children_).subspan(first_child_[node],
                                      first_child_[node + 1] - first_child_[node]);
}

AtspiRole AtspiTree::role(size_t node) const {
  const AccessibleStates& states = nodes()[node].states;
  switch (nodes()[node].role) {
    case Role::kGroup:
    case Role::kRadioGroup:
      return {99, "grouping"};
    case Role::kText:
      return {29, "label"};
    case Role::kButton:
      return {43, "button"};
    case Role::kTextField:
      if (states.password) {
        return {40, "password text"};
      }
      return states.multiline ? AtspiRole{61, "text"} : AtspiRole{79, "entry"};
    case Role::kList:
      return {31, "list"};
    case Role::kListItem:
      return {32, "list item"};
    case Role::kDialog:
      return {16, "dialog"};
    case Role::kCheckbox:
      return {7, "check box"};
    case Role::kSwitch:
      return {130, "switch"};
    case Role::kSelect:
      return {11, "combo box"};
    case Role::kRadioButton:
      return {44, "radio button"};
    case Role::kSlider:
      return {51, "slider"};
    case Role::kProgressBar:
      return {42, "progress bar"};
    case Role::kImage:
      return {27, "image"};
    case Role::kMenu:
      return {33, "menu"};
    case Role::kMenuItem:
      return {35, "menu item"};
    case Role::kSeparator:
      return {50, "separator"};
    case Role::kScrollView:
      return {49, "scroll pane"};
    case Role::kWindow:
      return popup_ ? AtspiRole{69, "window"} : AtspiRole{23, "frame"};
  }
  return {67, "unknown"};
}

uint64_t AtspiTree::states(size_t node) const {
  const AccessibleNode& what = nodes()[node];
  const AccessibleStates& has = what.states;
  uint64_t bits = Bit(kVisible);
  const auto set = [&bits](const State& state, bool on) { bits |= on ? Bit(state) : 0; };
  set(kActive, node == 0 && active());
  set(kEnabled, !has.disabled);
  set(kSensitive, !has.disabled);
  set(kShowing, node == 0 || has.visible);
  set(kFocusable, has.focusable);
  set(kFocused, has.focused && active());
  set(kCheckable, has.checkable);
  set(kChecked, has.checked);
  set(kSelectable, has.selectable);
  set(kSelected, has.selected);
  set(kExpandable, has.expandable);
  set(kExpanded, has.expanded);
  set(kCollapsed, has.expandable && !has.expanded);
  set(kHasPopup, has.expandable);
  set(kModal, has.modal);
  set(kEditable, has.editable);
  if (what.role == Role::kTextField) {
    set(kMultiLine, has.multiline);
    set(kSingleLine, !has.multiline);
    set(kReadOnly, !has.editable);
  }
  set(kIndeterminate, what.role == Role::kProgressBar && !what.value);
  return bits;
}

std::vector<const char*> AtspiTree::interfaces(size_t node) const {
  const AccessibleNode& what = nodes()[node];
  std::vector<const char*> names{kAtspiAccessible, kAtspiComponent};
  if (what.clickable) {
    names.push_back(kAtspiAction);
  }
  // By the role, as clients keep the interfaces of a node.
  if (what.role == Role::kList || what.role == Role::kRadioGroup) {
    names.push_back(kAtspiSelection);
  }
  if (what.role == Role::kSlider || what.role == Role::kProgressBar) {
    names.push_back(kAtspiValue);
  }
  return names;
}

bool AtspiTree::selected(size_t node) const {
  const AccessibleNode& what = nodes()[node];
  return what.states.selected || (what.role == Role::kRadioButton && what.states.checked);
}

std::vector<size_t> AtspiTree::SelectedChildren(size_t node) const {
  std::vector<size_t> chosen;
  for (const size_t child : children(node)) {
    if (selected(child)) {
      chosen.push_back(child);
    }
  }
  return chosen;
}

std::optional<size_t> AtspiTree::NodeAt(size_t node, Point point) const {
  const auto hit = [&](size_t i) {
    return (i == 0 || nodes()[i].states.visible) && Contains(nodes()[i].bounds, point);
  };
  if (!hit(node)) {
    return std::nullopt;
  }
  while (true) {
    const std::span<const size_t> inside = children(node);
    // The last sibling is drawn above the others.
    const auto top = std::find_if(inside.rbegin(), inside.rend(), hit);
    if (top == inside.rend()) {
      return node;
    }
    node = *top;
  }
}

}  // namespace mimikit
