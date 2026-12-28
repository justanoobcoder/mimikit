#include "platform/linux/atspi_tree.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "core/accessibility.hpp"

namespace mimikit {
namespace {

AccessibleNode Node(uint64_t id, size_t parent, Role role, std::string name = "") {
  return {.id = {.widget = id},
          .parent = parent,
          .role = role,
          .name = std::move(name),
          .states = {.visible = true},
          .bounds = {0, 0, 100, 100}};
}

// A window with a list at 1 whose rows have the ids `rows`.
AccessibleTree ListOf(const std::vector<uint64_t>& rows) {
  AccessibleTree tree{
    .nodes = {Node(0, AccessibleNode::kNoParent, Role::kWindow, "Mail"), Node(1, 0, Role::kList)}};
  for (const uint64_t row : rows) {
    tree.nodes.push_back(Node(row, 1, Role::kListItem, "row " + std::to_string(row)));
  }
  return tree;
}

// Each event as "WIDGET Member:detail:detail1=value".
std::vector<std::string> Compare(const AccessibleTree& from, const AccessibleTree& to) {
  const AtspiTree old(from, false);
  std::vector<std::string> events;
  for (const AtspiEvent& event : CompareTrees(&old, AtspiTree(to, false))) {
    std::string text = std::to_string(event.source.widget) + " " + event.member + ":" +
                       event.detail + ":" + std::to_string(event.detail1);
    if (const auto* name = std::get_if<std::string>(&event.value)) {
      text += "=" + *name;
    } else if (const auto* id = std::get_if<AccessibleId>(&event.value)) {
      text += "=" + std::to_string(id->widget);
    } else if (const auto* number = std::get_if<double>(&event.value)) {
      text += "=" + std::to_string(static_cast<int>(*number));
    }
    events.push_back(std::move(text));
  }
  return events;
}

using Events = std::vector<std::string>;

TEST_CASE("the same tree tells nothing") { CHECK(Compare(ListOf({5, 6}), ListOf({5, 6})).empty()); }

TEST_CASE("children that come and go are told on their parent, with indexes that are right then") {
  CHECK(Compare(ListOf({5, 6, 7}), ListOf({6})) ==
        Events{"1 ChildrenChanged:remove:2=7", "1 ChildrenChanged:remove:0=5"});
  CHECK(Compare(ListOf({6}), ListOf({5, 6, 7})) ==
        Events{"1 ChildrenChanged:add:0=5", "1 ChildrenChanged:add:2=7"});
}

TEST_CASE("a client that follows the events has the new children, whatever changed") {
  const std::vector<uint64_t> before{2, 3, 4, 5, 6};
  const std::vector<std::vector<uint64_t>> cases{
    {3, 4, 5, 6, 2}, {6, 2, 3, 4, 5}, {6, 5, 4, 3, 2}, {3, 2, 5, 4, 6}, {},
    {9, 4, 8, 2, 7}, {2, 9, 3, 4, 6}, {5, 6, 9, 3},    {4, 3, 9},
  };
  for (const std::vector<uint64_t>& after : cases) {
    std::vector<uint64_t> children = before;
    const AtspiTree old(ListOf(before), false);
    for (const AtspiEvent& event : CompareTrees(&old, AtspiTree(ListOf(after), false))) {
      REQUIRE(std::string_view(event.member) == "ChildrenChanged");
      const uint64_t child = std::get<AccessibleId>(event.value).widget;
      if (std::string_view(event.detail) == "remove") {
        REQUIRE(children.at(static_cast<size_t>(event.detail1)) == child);
        children.erase(children.begin() + event.detail1);
      } else {
        REQUIRE(static_cast<size_t>(event.detail1) <= children.size());
        children.insert(children.begin() + event.detail1, child);
      }
    }
    CHECK(children == after);
  }
}

TEST_CASE("only the top of what came or went is told") {
  AccessibleTree with = ListOf({5});
  with.nodes.push_back(Node(8, 2, Role::kText));
  CHECK(Compare(ListOf({}), with) == Events{"1 ChildrenChanged:add:0=5"});
  CHECK(Compare(with, ListOf({})) == Events{"1 ChildrenChanged:remove:0=5"});
}

TEST_CASE("a notification is told when it appears, but not in a new window") {
  const AccessibleTree before = ListOf({});
  AccessibleTree after = before;
  after.nodes.push_back(Node(8, 0, Role::kNotification, "Sent"));
  CHECK(Compare(before, after) == Events{"0 ChildrenChanged:add:1=8", "8 Announcement::1=Sent"});
  CHECK(Compare(after, after).empty());
  CHECK(CompareTrees(nullptr, AtspiTree(after, false)).empty());
}

TEST_CASE("a node that moves to another parent leaves one and joins the other") {
  AccessibleTree before = ListOf({5});
  before.nodes.push_back(Node(8, 0, Role::kButton));
  AccessibleTree after = ListOf({5});
  after.nodes.push_back(Node(8, 1, Role::kButton));
  CHECK(Compare(before, after) == Events{"0 ChildrenChanged:remove:1=8",
                                         "1 ChildrenChanged:add:1=8",
                                         "8 PropertyChange:accessible-parent:0=1"});
}

TEST_CASE("changes of a node are told") {
  const AccessibleTree before = ListOf({5});
  AccessibleTree after = before;
  SUBCASE("text") {
    after.nodes[2].name = "new";
    after.nodes[2].description = "more";
    CHECK(Compare(before, after) == Events{"5 PropertyChange:accessible-name:0=new",
                                           "5 PropertyChange:accessible-description:0=more"});
  }
  SUBCASE("selection, on the list too") {
    after.nodes[2].states.selected = true;
    CHECK(Compare(before, after) == Events{"5 StateChanged:selected:1", "1 SelectionChanged::0"});
  }
  SUBCASE("a radio button, which is selected when it is checked") {
    after.nodes[2].role = Role::kRadioButton;
    AccessibleTree checked = after;
    checked.nodes[2].states.checked = true;
    CHECK(Compare(after, checked) == Events{"5 StateChanged:checked:1", "1 SelectionChanged::0"});
    CHECK(AtspiTree(checked, false).SelectedChildren(1).size() == 1);
  }
  SUBCASE("what is no longer usable") {
    after.nodes[2].states.disabled = true;
    CHECK(Compare(before, after) ==
          Events{"5 StateChanged:enabled:0", "5 StateChanged:sensitive:0"});
  }
  SUBCASE("a value") {
    after.nodes[2].value = AccessibleValue{.now = 3, .max = 10};
    CHECK(Compare(before, after) == Events{"5 PropertyChange:accessible-value:0=3"});
  }
  SUBCASE("not what no event is for") {
    after.nodes[2].bounds.y = 20;
    after.nodes[2].text_revision = 2;
    CHECK(Compare(before, after).empty());
  }
}

TEST_CASE("the focus is told of the active window only, and last") {
  AccessibleTree before = ListOf({5, 6});
  before.nodes[2].states.focused = true;
  AccessibleTree after = ListOf({5, 6, 7});
  after.nodes[4].states.focused = true;
  CHECK(Compare(before, after) == Events{"1 ChildrenChanged:add:2=7"});

  after.active = true;
  CHECK(Compare(before, after) == Events{"1 ChildrenChanged:add:2=7", "0 Activate::0=Mail",
                                         "0 StateChanged:active:1", "7 StateChanged:focused:1"});
  CHECK(Compare(after, before) ==
        Events{"0 Deactivate::0=Mail", "0 StateChanged:active:0", "1 ChildrenChanged:remove:2=7"});

  before.active = true;
  CHECK(Compare(before, after) == Events{"1 ChildrenChanged:add:2=7", "5 StateChanged:focused:0",
                                         "7 StateChanged:focused:1"});
}

TEST_CASE("the item that the keys are on is told while its list has the focus") {
  AccessibleTree before = ListOf({5, 6});
  before.active = true;
  before.nodes[2].states.selected = true;
  AccessibleTree after = before;
  SUBCASE("the list gets the focus") {
    after.nodes[1].states.focused = true;
    CHECK(Compare(before, after) ==
          Events{"1 StateChanged:focused:1", "1 ActiveDescendantChanged::0=5"});
  }
  SUBCASE("another item") {
    before.nodes[1].states.focused = true;
    after.nodes[1].states.focused = true;
    after.nodes[2].states.selected = false;
    after.nodes[3].states.selected = true;
    CHECK(Compare(before, after) == Events{"5 StateChanged:selected:0", "6 StateChanged:selected:1",
                                           "1 SelectionChanged::0",
                                           "1 ActiveDescendantChanged::1=6"});
    // Only its place is new.
    AccessibleTree moved = after;
    moved.nodes.erase(moved.nodes.begin() + 2);
    CHECK(Compare(after, moved) == Events{"1 ChildrenChanged:remove:0=5"});
  }
  SUBCASE("a radio button") {
    for (AccessibleTree* tree : {&before, &after}) {
      tree->nodes[1].role = Role::kRadioGroup;
      tree->nodes[1].states.focused = true;
      tree->nodes[2].role = Role::kRadioButton;
      tree->nodes[2].states.selected = false;
    }
    after.nodes[2].states.checked = true;
    CHECK(Compare(before, after) == Events{"5 StateChanged:checked:1", "1 SelectionChanged::0",
                                           "1 ActiveDescendantChanged::0=5"});
  }
  SUBCASE("the current one, also if another is chosen") {
    before.nodes[1].states.focused = true;
    after.nodes[1].states.focused = true;
    before.nodes[1].states.multiselectable = true;
    after.nodes[1].states.multiselectable = true;
    after.nodes[3].states.current = true;
    CHECK(Compare(before, after) == Events{"1 ActiveDescendantChanged::1=6"});
    // None once it is scrolled away: the keys are not on another that is chosen.
    CHECK(Compare(after, before).empty());
  }
  SUBCASE("not without the focus") {
    after.nodes[3].states.selected = true;
    after.nodes[2].states.selected = false;
    CHECK(Compare(before, after).size() == 3);
  }
}

TEST_CASE("a new window tells whether it is active") {
  AccessibleTree tree = ListOf({5});
  CHECK(CompareTrees(nullptr, AtspiTree(tree, false)).empty());
  tree.active = true;
  tree.nodes[2].states.focused = true;
  CHECK(CompareTrees(nullptr, AtspiTree(tree, false)).size() == 3);
}

// Each event as "Member:detail:detail1:detail2=value".
std::vector<std::string> CompareText(const AccessibleText& from, const AccessibleText& to) {
  std::vector<std::string> events;
  for (const AtspiEvent& event : CompareTexts({.widget = 5}, from, to)) {
    CHECK(event.source.widget == 5);
    std::string text = std::string(event.member) + ":" + event.detail + ":" +
                       std::to_string(event.detail1) + ":" + std::to_string(event.detail2);
    if (const auto* value = std::get_if<std::string>(&event.value)) {
      text += "=" + *value;
    }
    events.push_back(std::move(text));
  }
  return events;
}

AccessibleText At(std::string text, size_t cursor) {
  return {.text = std::move(text), .selection = {.cursor = cursor, .anchor = cursor}};
}

TEST_CASE("changes of a text are told in characters") {
  CHECK(CompareText(At("Việt", 6), At("Việt", 6)).empty());
  SUBCASE("typing at the end") {
    CHECK(CompareText(At("Việ", 5), At("Việt", 6)) ==
          Events{"TextChanged:insert:3:1=t", "TextCaretMoved::4:0"});
  }
  SUBCASE("typing the same letter again") {
    CHECK(CompareText(At("aa", 1), At("aaa", 2)) ==
          Events{"TextChanged:insert:2:1=a", "TextCaretMoved::2:0"});
  }
  SUBCASE("an input method that changes the letter before the cursor") {
    // Their first two bytes are the same.
    CHECK(CompareText(At("Viêt", 5), At("Việt", 6)) ==
          Events{"TextChanged:delete:2:1=ê", "TextChanged:insert:2:1=ệ"});
    CHECK(CompareText(At("xẫy", 4), At("xậy", 4)) ==
          Events{"TextChanged:delete:1:1=ẫ", "TextChanged:insert:1:1=ậ"});
  }
  SUBCASE("letters that end in the same bytes") {
    CHECK(CompareText(At("ế", 3), At("ở", 3)) ==
          Events{"TextChanged:delete:0:1=ế", "TextChanged:insert:0:1=ở"});
    CHECK(CompareText(At("đ", 2), At("\u0151", 2)) ==
          Events{"TextChanged:delete:0:1=đ", "TextChanged:insert:0:1=\u0151"});
  }
  SUBCASE("a combining mark") {
    CHECK(CompareText(At("a", 1), At("a\u0323", 3)) ==
          Events{"TextChanged:insert:1:1=\u0323", "TextCaretMoved::2:0"});
  }
  SUBCASE("Backspace after an emoji") {
    CHECK(CompareText(At("a😀b", 5), At("ab", 1)) ==
          Events{"TextChanged:delete:1:1=😀", "TextCaretMoved::1:0"});
  }
  SUBCASE("typing over a selection") {
    CHECK(CompareText({.text = "Tiếng Việt", .selection = {.cursor = 14, .anchor = 8}},
                      At("Tiếng x", 9)) == Events{"TextChanged:delete:6:4=Việt",
                                                  "TextChanged:insert:6:1=x", "TextCaretMoved::7:0",
                                                  "TextSelectionChanged::0:0"});
  }
  SUBCASE("selecting") {
    const AccessibleText selected{.text = "đẹp", .selection = {.cursor = 5, .anchor = 0}};
    CHECK(CompareText(At("đẹp", 0), selected) ==
          Events{"TextCaretMoved::2:0", "TextSelectionChanged::0:0"});
    // The same letters, from the other side.
    CHECK(CompareText(selected, {.text = "đẹp", .selection = {.cursor = 0, .anchor = 5}}) ==
          Events{"TextCaretMoved::0:0"});
  }
  SUBCASE("to and from nothing") {
    CHECK(CompareText(At("đ", 2), At("", 0)) ==
          Events{"TextChanged:delete:0:1=đ", "TextCaretMoved::0:0"});
    CHECK(CompareText(At("", 0), At("đ", 0)) == Events{"TextChanged:insert:0:1=đ"});
  }
}

TEST_CASE("states and roles follow the node") {
  constexpr auto kBit = [](uint32_t bit) { return uint64_t{1} << bit; };
  AccessibleTree tree = ListOf({5});
  tree.nodes[2] = Node(5, 1, Role::kTextField);
  tree.nodes[2].states = {.focusable = true, .focused = true, .editable = true};
  // Visible, enabled, sensitive, focusable, editable and single-line.
  const uint64_t field = kBit(30) | kBit(8) | kBit(24) | kBit(11) | kBit(7) | kBit(26);
  CHECK(AtspiTree(tree, false).states(2) == field);
  CHECK(AtspiTree(tree, false).role(2).number == 79);
  tree.active = true;
  CHECK(AtspiTree(tree, false).states(2) == (field | kBit(12)));
  tree.nodes[2].states.invalid = true;
  CHECK(AtspiTree(tree, false).states(2) == (field | kBit(12) | kBit(36)));
  tree.nodes[2].states.password = true;
  CHECK(AtspiTree(tree, false).role(2).number == 40);
  // Collapsed, and with a popup.
  tree.nodes[2] = Node(5, 1, Role::kSelect);
  tree.nodes[2].states = {.expandable = true};
  CHECK(AtspiTree(tree, false).states(2) ==
        (kBit(30) | kBit(8) | kBit(24) | kBit(9) | kBit(5) | kBit(42)));
  // Multiselectable, which has no role in being current.
  tree.nodes[2] = Node(5, 1, Role::kList);
  tree.nodes[2].states = {.multiselectable = true, .current = true};
  CHECK(AtspiTree(tree, false).states(2) == (kBit(30) | kBit(8) | kBit(24) | kBit(18)));
  tree.nodes[2] = Node(5, 1, Role::kMenuItem);
  CHECK(AtspiTree(tree, false).role(2).number == 35);
  tree.nodes[2].states = {.checkable = true, .checked = true};
  CHECK(AtspiTree(tree, false).role(2).number == 8);
  CHECK(AtspiTree(tree, false).states(2) == (kBit(30) | kBit(8) | kBit(24) | kBit(41) | kBit(4)));
  CHECK(AtspiTree(tree, false).role(0).number == 23);
  CHECK(AtspiTree(tree, true).role(0).number == 69);
}

TEST_CASE("the topmost visible node at a point is found") {
  AccessibleTree tree = ListOf({5, 6});
  tree.nodes[2].bounds = {0, 0, 100, 20};
  tree.nodes[3].bounds = {0, 10, 100, 20};
  const auto at = [&](size_t node, Point point) {
    return AtspiTree(tree, false).NodeAt(node, point);
  };
  CHECK(at(0, {5, 5}) == 2);
  CHECK(at(0, {5, 15}) == 3);
  CHECK(at(1, {5, 50}) == 1);
  CHECK(at(2, {5, 50}) == std::nullopt);
  tree.nodes[3].states.visible = false;
  CHECK(at(0, {5, 15}) == 2);
}

TEST_CASE("a tree that breaks the rules does no harm") {
  CHECK(AtspiTree({}, false).nodes().size() == 1);
  AccessibleTree broken = ListOf({5, 5, 0});
  broken.nodes[1].parent = 3;
  broken.nodes[2].parent = AccessibleNode::kNoParent;
  broken.nodes[3].name =
    "a\xFF\xEF\xBF\xBE"
    "đ";
  const AtspiTree tree(broken, false);
  CHECK(tree.children(0).size() == 2);
  CHECK(tree.nodes()[3].name == "a\uFFFD\uFFFDđ");
  static_cast<void>(CompareTrees(&tree, AtspiTree(ListOf({0, 5, 5}), false)));
  static_cast<void>(CompareTrees(&tree, tree));
}

}  // namespace
}  // namespace mimikit
