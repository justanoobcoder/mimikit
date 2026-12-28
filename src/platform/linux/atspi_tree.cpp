#include "platform/linux/atspi_tree.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/accessibility.hpp"
#include "mimikit/geometry.hpp"
#include "platform/linux/atspi_text.hpp"
#include "text/unicode.hpp"

namespace mimikit {
namespace {

// The values of AtspiStateType that are used, with the names that events give them.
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
constexpr State kMultiSelectable{18, "multiselectable"};
constexpr State kSelectable{22, "selectable"};
constexpr State kSelected{23, "selected"};
constexpr State kSensitive{24, "sensitive"};
constexpr State kShowing{25, "showing"};
constexpr State kSingleLine{26, "single-line"};
constexpr State kVisible{30, "visible"};
constexpr State kIndeterminate{32, "indeterminate"};
constexpr State kInvalidEntry{36, "invalid-entry"};
constexpr State kCheckable{41, "checkable"};
constexpr State kHasPopup{42, "has-popup"};
constexpr State kReadOnly{43, "read-only"};

constexpr std::array kAllStates{
  kActive,        kChecked,   kCollapsed, kEditable, kEnabled,      kExpandable,
  kExpanded,      kFocusable, kFocused,   kModal,    kMultiLine,    kMultiSelectable,
  kSelectable,    kSelected,  kSensitive, kShowing,  kSingleLine,   kVisible,
  kIndeterminate, kCheckable, kHasPopup,  kReadOnly, kInvalidEntry,
};

// ATSPI_LIVE_POLITE: a screen reader ends what it says before.
constexpr int32_t kPolite = 1;

constexpr uint64_t Bit(const State& state) { return uint64_t{1} << state.bit; }

AtspiEvent ObjectEvent(AccessibleId source, const char* member, const char* detail) {
  return {.source = source, .interface = kAtspiObjectEvent, .member = member, .detail = detail};
}

AtspiEvent StateEvent(AccessibleId source, const State& state, bool on) {
  AtspiEvent event = ObjectEvent(source, "StateChanged", state.name);
  event.detail1 = on ? 1 : 0;
  return event;
}

AtspiEvent WindowEvent(const AtspiTree& tree, const char* member) {
  return {.interface = kAtspiWindowEvent, .member = member, .value = tree.nodes()[0].name};
}

// Tells which children `parent`, which was at `old_parent`, lost and got. One that moved among its
// siblings is lost and got too.
void CompareChildren(const AtspiTree& before, size_t old_parent, const AtspiTree& after,
                     size_t parent, std::vector<AtspiEvent>& events) {
  const std::span<const size_t> old_children = before.children(old_parent);
  const std::span<const size_t> children = after.children(parent);
  const auto same = [&](size_t old_child, size_t child) {
    return before.nodes()[old_child].id == after.nodes()[child].id;
  };
  if (std::ranges::equal(old_children, children, same)) {
    return;
  }
  // Goes through both lists at once. What stays is in both, in the same order; the rest went or
  // came. The children that moved are passed over when their old place comes up.
  std::vector<bool> stays(old_children.size());
  std::vector<bool> stayed(children.size());
  std::vector<bool> moved(old_children.size());
  size_t next = 0;
  for (size_t i = 0; i < children.size(); ++i) {
    const std::optional<size_t> old = before.Find(after.nodes()[children[i]].id);
    if (!old || *old == 0 || before.nodes()[*old].parent != old_parent) {
      continue;
    }
    // Skips what went away or moved.
    const auto gone = [&](size_t place) {
      const std::optional<size_t> now = after.Find(before.nodes()[old_children[place]].id);
      return moved[place] || !now || after.nodes()[*now].parent != parent;
    };
    while (next < old_children.size() && gone(next)) {
      ++next;
    }
    const size_t place = before.index_in_parent(*old);
    if (place == next) {
      stays[place] = true;
      stayed[i] = true;
      ++next;
    } else {
      moved[place] = true;
    }
  }

  const AccessibleId source = after.nodes()[parent].id;
  const auto add = [&](const char* detail, size_t index, AccessibleId child) {
    AtspiEvent event = ObjectEvent(source, "ChildrenChanged", detail);
    event.detail1 = static_cast<int32_t>(index);
    event.value = child;
    events.push_back(std::move(event));
  };
  // From the last to the first, and then from the first to the last, so that each index is right
  // when it is told.
  for (size_t i = old_children.size(); i-- > 0;) {
    if (!stays[i]) {
      add("remove", i, before.nodes()[old_children[i]].id);
    }
  }
  for (size_t i = 0; i < children.size(); ++i) {
    if (!stayed[i]) {
      add("add", i, after.nodes()[children[i]].id);
    }
  }
}

// Tells what else is new of a node that was there before, except that it got the focus.
void CompareNodes(const AtspiTree& before, size_t old_place, const AtspiTree& after, size_t place,
                  std::vector<AtspiEvent>& events) {
  const AccessibleNode& old = before.nodes()[old_place];
  const AccessibleNode& node = after.nodes()[place];
  const auto property = [&](const char* name) -> AtspiEvent& {
    return events.emplace_back(ObjectEvent(node.id, "PropertyChange", name));
  };
  if (place != 0 && old_place != 0 &&
      before.nodes()[old.parent].id != after.nodes()[node.parent].id) {
    property("accessible-parent").value = after.nodes()[node.parent].id;
  }
  if (const uint32_t role = after.role(place).number; before.role(old_place).number != role) {
    property("accessible-role").value = role;
  }
  if (old.name != node.name) {
    property("accessible-name").value = node.name;
  }
  if (old.description != node.description) {
    property("accessible-description").value = node.description;
  }
  const uint64_t was = before.states(old_place);
  const uint64_t is = after.states(place);
  for (const State& state : kAllStates) {
    const bool on = (is & Bit(state)) != 0;
    const bool last = on && (state.bit == kFocused.bit || state.bit == kActive.bit);
    if (((was ^ is) & Bit(state)) != 0 && !last) {
      events.push_back(StateEvent(node.id, state, on));
    }
  }
  if (node.value && old.value != node.value) {
    property("accessible-value").value = node.value->now;
  }
}

// Returns the child of `node` that the keys are on: the chosen one, or where several can be chosen,
// the current one, which may be scrolled away.
std::optional<size_t> CurrentItem(const AtspiTree& tree, size_t node) {
  const std::span<const size_t> children = tree.children(node);
  const bool several = tree.nodes()[node].states.multiselectable;
  const auto found = std::ranges::find_if(children, [&](size_t child) {
    return several ? tree.nodes()[child].states.current : tree.selected(child);
  });
  return found != children.end() ? std::optional(*found) : std::nullopt;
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
    if (nodes[i].link) {
      MakeValid(nodes[i].link->target);
    }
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
    case Role::kNotification:
      return {101, "notification"};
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
      return states.checkable ? AtspiRole{8, "check menu item"} : AtspiRole{35, "menu item"};
    case Role::kSeparator:
      return {50, "separator"};
    case Role::kScrollView:
      return {49, "scroll pane"};
    case Role::kLink:
      return {88, "link"};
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
  set(kMultiSelectable, has.multiselectable);
  set(kSelected, has.selected);
  set(kExpandable, has.expandable);
  set(kExpanded, has.expanded);
  set(kCollapsed, has.expandable && !has.expanded);
  set(kHasPopup, has.expandable);
  set(kModal, has.modal);
  set(kEditable, has.editable);
  set(kInvalidEntry, has.invalid);
  if (what.role == Role::kTextField) {
    set(kMultiLine, has.multiline);
    set(kSingleLine, !has.multiline);
    set(kReadOnly, !has.editable);
  }
  set(kIndeterminate, has.mixed || (what.role == Role::kProgressBar && !what.value));
  return bits;
}

std::vector<const char*> AtspiTree::interfaces(size_t node) const {
  const AccessibleNode& what = nodes()[node];
  std::vector<const char*> names{kAtspiAccessible, kAtspiComponent};
  if (!actions(node).empty()) {
    names.push_back(kAtspiAction);
  }
  if (has_text(node)) {
    names.push_back(kAtspiText);
    if (what.states.editable && !what.states.disabled) {
      names.push_back(kAtspiEditableText);
    }
  }
  // By the role, as clients keep the interfaces of a node: links may come later.
  if (what.role == Role::kText && has_text(node)) {
    names.push_back(kAtspiHypertext);
  }
  if (what.role == Role::kLink) {
    names.push_back(kAtspiHyperlink);
  }
  if (what.role == Role::kList || what.role == Role::kRadioGroup) {
    names.push_back(kAtspiSelection);
  }
  if (what.role == Role::kSlider || what.role == Role::kProgressBar) {
    names.push_back(kAtspiValue);
  }
  return names;
}

std::vector<AtspiAction> AtspiTree::actions(size_t node) const {
  using Kind = AccessibleAction::Kind;
  const AccessibleNode& what = nodes()[node];
  std::vector<AtspiAction> all;
  if (what.clickable) {
    all.push_back({.name = "click", .kind = Kind::kClick});
  }
  if (what.movable) {
    all.push_back({.name = "move up", .kind = Kind::kMoveUp});
    all.push_back({.name = "move down", .kind = Kind::kMoveDown});
  }
  if (what.has_menu) {
    all.push_back({.name = "show menu", .kind = Kind::kShowMenu});
  }
  return all;
}

bool AtspiTree::has_text(size_t node) const {
  return nodes()[node].has_text && !nodes()[node].states.password;
}

std::optional<size_t> AtspiTree::focused() const {
  const auto found =
    std::ranges::find_if(nodes(), [](const AccessibleNode& node) { return node.states.focused; });
  return active() && found != nodes().end()
           ? std::optional(static_cast<size_t>(found - nodes().begin()))
           : std::nullopt;
}

bool AtspiTree::selected(size_t node) const {
  const AccessibleNode& what = nodes()[node];
  return what.states.selected || (what.role == Role::kRadioButton && what.states.checked);
}

std::vector<size_t> AtspiTree::Links(size_t node) const {
  std::vector<size_t> links;
  for (const size_t child : children(node)) {
    if (nodes()[child].link) {
      links.push_back(child);
    }
  }
  return links;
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

std::vector<AtspiEvent> CompareTrees(const AtspiTree* before, const AtspiTree& after) {
  std::vector<AtspiEvent> events;
  const bool was_active = before != nullptr && before->active();
  if (was_active && !after.active()) {
    events.push_back(WindowEvent(after, "Deactivate"));
  }
  std::optional<size_t> focused;
  bool got_focus = false;
  // The parents of children that were selected or no longer are.
  std::vector<bool> selection_changed(after.nodes().size());
  for (size_t i = 0; i < after.nodes().size(); ++i) {
    const AccessibleNode& node = after.nodes()[i];
    const std::optional<size_t> old = before != nullptr ? before->Find(node.id) : std::nullopt;
    if (node.states.focused && after.active()) {
      focused = i;
      got_focus = !(old && was_active && before->nodes()[*old].states.focused);
    }
    if (!old) {
      if (before != nullptr && node.role == Role::kNotification) {
        AtspiEvent event = ObjectEvent(node.id, "Announcement", "");
        event.detail1 = kPolite;
        event.value = node.name;
        events.push_back(std::move(event));
      }
      continue;
    }
    CompareChildren(*before, *old, after, i, events);
    CompareNodes(*before, *old, after, i, events);
    if (i > 0 && before->selected(*old) != after.selected(i)) {
      selection_changed[node.parent] = true;
    }
  }
  for (size_t i = 0; i < selection_changed.size(); ++i) {
    if (selection_changed[i]) {
      events.push_back(ObjectEvent(after.nodes()[i].id, "SelectionChanged", ""));
    }
  }
  if (after.active() && !was_active) {
    events.push_back(WindowEvent(after, "Activate"));
    events.push_back(StateEvent(after.nodes()[0].id, kActive, true));
  }
  // Last, as a screen reader reads the node at once.
  if (got_focus) {
    events.push_back(StateEvent(after.nodes()[*focused].id, kFocused, true));
  }
  // The focus stays on a list, a menu or a group while the keys go through what is in it. Orca
  // follows this event, and reads the item as if it had the focus.
  if (const auto item = focused ? CurrentItem(after, *focused) : std::nullopt) {
    const AccessibleId id = after.nodes()[*item].id;
    const auto was =
      got_focus ? std::nullopt : CurrentItem(*before, *before->Find(after.nodes()[*focused].id));
    if (!was || before->nodes()[*was].id != id) {
      AtspiEvent event = ObjectEvent(after.nodes()[*focused].id, "ActiveDescendantChanged", "");
      event.detail1 = static_cast<int32_t>(after.index_in_parent(*item));
      event.value = id;
      events.push_back(std::move(event));
    }
  }
  return events;
}

std::vector<AtspiEvent> CompareTexts(AccessibleId node, const AccessibleText& before,
                                     const AccessibleText& after) {
  std::vector<AtspiEvent> events;
  const std::string_view old_text = before.text;
  const std::string_view text = after.text;
  if (old_text != text) {
    const auto [old_differs, differs] = std::ranges::mismatch(old_text, text);
    // Both are the same up to there, so it is inside a code point of both or of none, unless one of
    // them ends there.
    const auto same = static_cast<size_t>(differs - text.begin());
    const size_t begin = std::min(FloorCodePoint(old_text, same), FloorCodePoint(text, same));
    size_t old_end = old_text.size();
    size_t end = text.size();
    while (old_end > begin && end > begin && old_text[old_end - 1] == text[end - 1]) {
      --old_end;
      --end;
    }
    while (!IsCodePointBoundary(text, end) || !IsCodePointBoundary(old_text, old_end)) {
      ++old_end;
      ++end;
    }
    const auto add = [&](const char* detail, std::string_view piece) {
      if (piece.empty()) {
        return;
      }
      AtspiEvent event = ObjectEvent(node, "TextChanged", detail);
      event.detail1 = static_cast<int32_t>(CountCharacters(text.substr(0, begin)));
      event.detail2 = static_cast<int32_t>(CountCharacters(piece));
      std::string valid(piece);
      MakeValid(valid);
      event.value = std::move(valid);
      events.push_back(std::move(event));
    };
    add("delete", old_text.substr(begin, old_end - begin));
    add("insert", text.substr(begin, end - begin));
  }

  const auto characters = [](const AccessibleText& content, size_t offset) {
    return CountCharacters(std::string_view(content.text).substr(0, offset));
  };
  const size_t old_cursor = characters(before, before.selection.cursor);
  const size_t cursor = characters(after, after.selection.cursor);
  if (cursor != old_cursor) {
    AtspiEvent event = ObjectEvent(node, "TextCaretMoved", "");
    event.detail1 = static_cast<int32_t>(cursor);
    events.push_back(std::move(event));
  }
  const size_t old_anchor = characters(before, before.selection.anchor);
  const size_t anchor = characters(after, after.selection.anchor);
  const bool selects = old_cursor != old_anchor || cursor != anchor;
  if (selects && std::minmax(cursor, anchor) != std::minmax(old_cursor, old_anchor)) {
    events.push_back(ObjectEvent(node, "TextSelectionChanged", ""));
  }
  return events;
}

}  // namespace mimikit
