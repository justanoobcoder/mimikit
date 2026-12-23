#include "platform/linux/atspi_tree.hpp"

#include <cstdint>
#include <optional>
#include <string>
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
  tree.nodes[2].states.password = true;
  CHECK(AtspiTree(tree, false).role(2).number == 40);
  // Collapsed, and with a popup.
  tree.nodes[2] = Node(5, 1, Role::kSelect);
  tree.nodes[2].states = {.expandable = true};
  CHECK(AtspiTree(tree, false).states(2) ==
        (kBit(30) | kBit(8) | kBit(24) | kBit(9) | kBit(5) | kBit(42)));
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
}

}  // namespace
}  // namespace mimikit
