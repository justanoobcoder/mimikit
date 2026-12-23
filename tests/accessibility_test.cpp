// What a window tells assistive technology, and what that can do to it.

#include "core/accessibility.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/image.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

std::string NameOf(Role role) {
  constexpr const char* kNames[] = {"group",  "text",   "button",    "field",    "list",
                                    "row",    "dialog", "checkbox",  "switch",   "select",
                                    "radios", "radio",  "slider",    "progress", "image",
                                    "menu",   "item",   "separator", "scroll",   "window"};
  return kNames[static_cast<int>(role)];
}

// One line for each node but the window: indented by its depth, with its role and name.
Log Outline(const AccessibleTree& tree) {
  REQUIRE(!tree.nodes.empty());
  CHECK(tree.nodes[0].role == Role::kWindow);
  CHECK(tree.nodes[0].id == AccessibleId{});
  CHECK(tree.nodes[0].parent == AccessibleNode::kNoParent);
  Log lines;
  std::vector<size_t> depths{0};
  for (size_t i = 1; i < tree.nodes.size(); ++i) {
    const AccessibleNode& node = tree.nodes[i];
    REQUIRE(node.parent < i);
    depths.push_back(depths[node.parent] + 1);
    std::string line(2 * (depths[i] - 1), ' ');
    line += NameOf(node.role);
    if (!node.name.empty()) {
      line += " " + node.name;
    }
    lines.push_back(std::move(line));
  }
  return lines;
}

Log Outline(TestWindow& window) {
  window.Paint(400, 300);
  return Outline(window.root.GetAccessibleTree());
}

// The first node with this role, and with this name if one is given.
AccessibleNode Get(TestWindow& window, Role role,
                   const std::optional<std::string>& name = std::nullopt) {
  const AccessibleTree tree = window.root.GetAccessibleTree();
  const auto found = std::ranges::find_if(tree.nodes, [&](const AccessibleNode& node) {
    return node.role == role && (!name || node.name == *name);
  });
  REQUIRE(found != tree.nodes.end());
  return *found;
}

// A window that shows the popup which `window` was last asked for.
struct PopupWindow : TestWindow {
  explicit PopupWindow(TestWindow& window)
      : TestWindow(std::move(window.host.popups.back().content)) {
    root.set_popup();
  }
};

const ImageSource kIcon = ImageSource::Bytes(
  R"(<svg xmlns="http://www.w3.org/2000/svg" width="8" height="8"><path d="M0 0h8v8H0z"/></svg>)");

Element Label(const Signal<int>& item) {
  return Text([item] { return "row " + std::to_string(item.get()); });
}

std::vector<int> Numbers(int count) {
  std::vector<int> numbers(static_cast<size_t>(count));
  std::ranges::iota(numbers, 0);
  return numbers;
}

TEST_CASE("only what has something to tell is in the tree, in reading order") {
  const Signal<bool> shown(true);
  TestWindow window(Column({}, Text("title"),
                           Row({}, Button({.label = "a", .icon = kIcon}), Box({}, Text("b"))),
                           If(shown, [] { return Column({}, Text("c"), Text("")); }), Separator(),
                           Icon(kIcon), Image(kIcon, {.alt = "a square"}), Scroll(Text("d"))));
  CHECK(Outline(window) == Log{"text title", "button a", "text b", "text c", "separator",
                               "image a square", "scroll", "  text d"});
  shown.set(false);
  CHECK(Outline(window).size() == 7);
}

TEST_CASE("what a control holds names it, but another control in it does not") {
  TestWindow window(
    Column({}, Clickable({}, Row({}, Text("Folders"), Image(kIcon, {.alt = "folded"}), Text("3"))),
           Checkbox({.label = "Agreed"}), Switch({.label = "Wi-Fi"}),
           DragHandle(Image(kIcon, {.alt = "Move"})), ShortcutField({.placeholder = "None"})));
  CHECK(Outline(window) == Log{"button Folders folded 3", "checkbox Agreed", "switch Wi-Fi",
                               "button Move", "button None"});
}

TEST_CASE("the states of controls") {
  const Signal<bool> on(false);
  const Signal<bool> disabled(false);
  TestWindow window(Column({}, Checkbox({.checked = on, .label = "a", .disabled = disabled}),
                           Button({.label = "b", .selected = on}), Button({.label = "c"})));
  window.Paint();
  AccessibleNode box = Get(window, Role::kCheckbox);
  CHECK(box.states == AccessibleStates{.focusable = true, .checkable = true, .visible = true});
  CHECK(box.clickable);
  on.set(true);
  disabled.set(true);
  box = Get(window, Role::kCheckbox);
  CHECK(box.states ==
        AccessibleStates{.disabled = true, .checkable = true, .checked = true, .visible = true});
  CHECK(Get(window, Role::kButton, "b").states.selected);
  CHECK(!Get(window, Role::kButton, "c").states.selectable);
}

TEST_CASE("the focus is told, with a frame also where nothing shows it") {
  TestWindow window(
    Column({}, Slider({}), Button({.label = "a"}), Text("b", {.selectable = true})));
  window.Paint();
  window.root.OnFocusChange(true);
  window.host.invalidations = 0;
  Press(window, 5, 5);
  Release(window, 5, 5);
  CHECK(Get(window, Role::kSlider).states.focused);
  window.Paint();
  window.host.invalidations = 0;
  Send(window, PointerAction::kMove, 5, 95);
  window.Paint();
  window.host.invalidations = 0;
  Press(window, 5, 95);
  CHECK(!Get(window, Role::kSlider).states.focused);
  CHECK(window.host.invalidations == 1);
  CHECK(window.root.GetAccessibleTree().active);
  window.root.OnFocusChange(false);
  CHECK(!window.root.GetAccessibleTree().active);
}

TEST_CASE("the numbers of a slider and of a progress bar") {
  const Signal<double> value(30.0);
  const Signal<std::optional<double>> done(std::nullopt);
  TestWindow window(Column({}, Slider({.value = value, .min = 10, .max = 20, .step = 2}),
                           ProgressBar({.value = done}), Slider({.min = 1, .max = 1})));
  window.Paint();
  const AccessibleNode slider = Get(window, Role::kSlider);
  CHECK(slider.value == AccessibleValue{.now = 20, .min = 10, .max = 20, .step = 2});
  CHECK(!slider.clickable);
  CHECK(!Get(window, Role::kProgressBar).value);
  done.set(0.25);
  CHECK(Get(window, Role::kProgressBar).value == AccessibleValue{.now = 0.25, .max = 1});
  CHECK(!window.root.GetAccessibleTree().nodes.back().value);
}

TEST_CASE("a change too small to move the knob asks for a frame all the same") {
  const Signal<double> value(1e9);
  TestWindow window(Slider({.value = value, .max = 2e9}));
  window.Paint();
  window.host.invalidations = 0;
  value.set(1e9 + 1);
  CHECK(window.host.invalidations == 1);
}

TEST_CASE("a text field tells its placeholder, and no text, above all not that of a password") {
  const Signal<std::string> secret("hunter2");
  TestWindow window(Column({}, TextField({.placeholder = "Name"}),
                           TextField({.value = secret, .password = true}),
                           TextArea({.value = secret, .placeholder = "Notes"})));
  window.Paint();
  const AccessibleTree tree = window.root.GetAccessibleTree();
  REQUIRE(tree.nodes.size() == 4);
  CHECK(tree.nodes[1].name == "Name");
  CHECK(tree.nodes[1].states ==
        AccessibleStates{.focusable = true, .editable = true, .visible = true});
  CHECK(tree.nodes[2].states.password);
  CHECK(tree.nodes[3].name == "Notes");
  CHECK(tree.nodes[3].states.multiline);
  for (const AccessibleNode& node : tree.nodes) {
    CHECK(node.name.find("hunter2") == std::string::npos);
    CHECK(node.description.find("hunter2") == std::string::npos);
    CHECK(!node.has_text);
    CHECK(!window.root.GetAccessibleText(node.id));
  }
}

TEST_CASE("the items of a Segmented are radio buttons") {
  const Signal<int> chosen(1);
  const Signal<bool> disabled(false);
  TestWindow window(
    Segmented({.items = {"Small", "Large"}, .selected = chosen, .disabled = disabled}));
  // Also before the first layout.
  CHECK(window.root.GetAccessibleTree().nodes.size() == 4);
  CHECK(Outline(window) == Log{"radios", "  radio Small", "  radio Large"});
  CHECK(!Get(window, Role::kRadioButton, "Small").states.checked);
  const AccessibleNode large = Get(window, Role::kRadioButton, "Large");
  CHECK(large.states == AccessibleStates{.checkable = true, .checked = true, .visible = true});
  CHECK(large.bounds.x > Get(window, Role::kRadioButton, "Small").bounds.x);
  disabled.set(true);
  CHECK(Get(window, Role::kRadioButton, "Large").states.disabled);
}

TEST_CASE("the rows of a list are told with their places among all") {
  const Signal<std::optional<int>> selected(1);
  const Signal<std::vector<int>> items(Numbers(100));
  TestWindow window(ListView(
    items, [](int item) { return item; },
    [](const Signal<int>& item) { return Row({}, Label(item), Button({.label = "Remove"})); },
    {.selected = selected, .selectable = [](int item) { return item != 0; }}));
  const Log lines = Outline(window);
  REQUIRE(lines.size() > 5);
  CHECK(lines.size() < 100);
  CHECK(Log(lines.begin(), lines.begin() + 4) ==
        Log{"list", "  row row 0", "    button Remove", "  row row 1"});
  const AccessibleNode heading = Get(window, Role::kListItem, "row 0");
  CHECK(!heading.states.selectable);
  const AccessibleNode row = Get(window, Role::kListItem, "row 1");
  CHECK(row.states == AccessibleStates{.selectable = true, .selected = true, .visible = true});
  CHECK(row.index == 1);
  CHECK(row.count == 100);
  // It keeps its id when another one goes.
  std::vector<int> fewer = Numbers(100);
  fewer.erase(fewer.begin());
  items.set(fewer);
  window.Paint(400, 300);
  const AccessibleNode moved = Get(window, Role::kListItem, "row 1");
  CHECK(moved.id == row.id);
  CHECK(moved.index == 0);
  CHECK(moved.count == 99);
}

TEST_CASE("the rows of a Reorderable are those of a list") {
  TestWindow window(Reorderable(
    std::vector<int>{1, 2}, [](int item) { return item; },
    [](const Signal<int>& item) { return Label(item); }, {}));
  CHECK(Outline(window) == Log{"list", "  row row 1", "  row row 2"});
  CHECK(Get(window, Role::kListItem, "row 2").index == 1);
  CHECK(Get(window, Role::kListItem, "row 2").count == 2);
}

TEST_CASE("bounds are where a node is in the window, seen or not") {
  const auto tall = [](std::string text) { return Box({.height = 60}, Text(std::move(text))); };
  TestWindow window(Scroll(Column({}, tall("a"), tall("b"), tall("c"))));
  window.Paint(200, 100);
  CHECK(Get(window, Role::kText, "a").states.visible);
  CHECK(!Get(window, Role::kText, "c").states.visible);
  const Rect before = Get(window, Role::kText, "c").bounds;
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 80}});
  window.Paint(200, 100);
  CHECK(!Get(window, Role::kText, "a").states.visible);
  const AccessibleNode last = Get(window, Role::kText, "c");
  CHECK(last.states.visible);
  CHECK(last.bounds.y == before.y - 80);
}

TEST_CASE("a dialog is below the window, with what is behind it still there") {
  const Signal<bool> open(true);
  TestWindow window(Column({}, Text("behind"), Dialog({.open = open, .title = "Sure?"}, [] {
                             return Button({.label = "Yes"});
                           })));
  CHECK(Outline(window) == Log{"text behind", "dialog Sure?", "  text Sure?", "  button Yes"});
  const AccessibleNode dialog = Get(window, Role::kDialog);
  CHECK(dialog.states.modal);
  CHECK(dialog.parent == 0);
  CHECK(dialog.bounds.width < 400);
  open.set(false);
  CHECK(Outline(window) == Log{"text behind"});
}

TEST_CASE("a tooltip names what has no name, and else describes it") {
  const Signal<std::string> tip("Save the file");
  TestWindow window(Column(
    {}, Tooltip(Button({.icon = kIcon}), "Undo"), Tooltip(Box({}, Button({.label = "Save"})), tip),
    Tooltip(Button({.label = "Same"}), "Same"), Tooltip(Tooltip(Text("a"), "inner"), "outer"),
    Tooltip(Row({}, Text("b"), Text("c")), "Both"), Tooltip(Icon(kIcon), "Star")));
  CHECK(Outline(window) == Log{"button Undo", "button Save", "button Same", "text a", "group Both",
                               "  text b", "  text c", "image Star"});
  CHECK(Get(window, Role::kButton, "Undo").description.empty());
  CHECK(Get(window, Role::kButton, "Save").description == "Save the file");
  CHECK(Get(window, Role::kButton, "Same").description.empty());
  CHECK(Get(window, Role::kText, "a").description == "inner");
  window.host.invalidations = 0;
  tip.set("Save all");
  CHECK(window.host.invalidations == 1);
}

TEST_CASE("the tooltip of a row belongs to the row, and that of a control in it to the control") {
  TestWindow window(ListView(
    std::vector<int>{0, 1, 2}, [](int item) { return item; },
    [](const Signal<int>& item) {
      switch (item.Peek()) {
        case 0:
          return Tooltip(Row({}, Text("a"), Text("b")), "whole");
        case 1:
          return Tooltip(Button({.label = "c"}), "control");
        default:
          return Row({}, Tooltip(Text("d..."), "part"), Tooltip(Icon(kIcon), "Star"));
      }
    }));
  CHECK(Outline(window) == Log{"list", "  row a b", "  row", "    button c", "  row d...",
                               "    text d...", "    image Star"});
  CHECK(Get(window, Role::kListItem, "a b").description == "whole");
  CHECK(Get(window, Role::kButton, "c").description == "control");
  CHECK(Get(window, Role::kText, "d...").description == "part");
}

TEST_CASE("a Select tells its item, and its popup is a list with a tree of its own") {
  const Signal<int> chosen(-1);
  TestWindow window(Select({.items = std::vector<std::string>{"Small", "Large"},
                            .selected = chosen,
                            .placeholder = "Size"}));
  CHECK(Outline(window) == Log{"select Size"});
  chosen.set(1);
  CHECK(Outline(window) == Log{"select Large"});
  CHECK(Get(window, Role::kSelect).states.expandable);
  CHECK(!Get(window, Role::kSelect).states.expanded);
  Press(window, 5, 5);
  Release(window, 5, 5);
  CHECK(Get(window, Role::kSelect).states.expanded);
  PopupWindow popup(window);
  CHECK(Outline(popup) == Log{"list", "  row Small", "  row Large"});
  CHECK(Get(popup, Role::kListItem, "Large").states.selected);
  CHECK(Get(popup, Role::kListItem, "Large").clickable);
  window.root.OnPopupClosed();
  CHECK(!Get(window, Role::kSelect).states.expanded);
}

TEST_CASE("a menu has its items and separators") {
  TestWindow window(MenuButton({.label = "File", .items = [] {
                                  return std::vector<MenuItem>{
                                    {.label = "Open", .icon = kIcon},
                                    {.label = "Close", .disabled = true, .separator_before = true}};
                                }}));
  CHECK(Outline(window) == Log{"button File"});
  CHECK(Get(window, Role::kButton).states.expandable);
  Press(window, 200, 150);
  Release(window, 200, 150);
  CHECK(Get(window, Role::kButton).states.expanded);
  PopupWindow popup(window);
  CHECK(Outline(popup) == Log{"menu", "  item Open", "  separator", "  item Close"});
  CHECK(Get(popup, Role::kMenuItem, "Open").clickable);
  CHECK(Get(popup, Role::kMenuItem, "Close").states.disabled);
}

TEST_CASE("the app names a widget, before anything else does") {
  const Signal<int> chosen(0);
  TestWindow window(Column(
    {}, Button({.label = "x", .accessible_name = "Close"}),
    Clickable({.accessible_name = "Fold"}, Text("Folders")),
    TextField({.placeholder = "a", .accessible_name = "Name"}),
    TextArea({.placeholder = "b", .rows = 1, .accessible_name = "Notes"}),
    Tooltip(Slider({.accessible_name = "Volume"}), "How loud"),
    ProgressBar({.accessible_name = "Copying"}),
    Select(
      {.items = std::vector<std::string>{"Small"}, .selected = chosen, .accessible_name = "Size"}),
    Segmented({.items = {"Left"}, .accessible_name = "Side"}),
    Icon(kIcon, {.accessible_name = "Star"}), Button({.label = "Mail", .icon = kIcon}),
    ListView(
      std::vector<int>{1}, [](int item) { return item; },
      [](const Signal<int>& item) { return Label(item); }, {.accessible_name = "Files"})));
  CHECK(Outline(window) == Log{"button Close", "button Fold", "field Name", "field Notes",
                               "slider Volume", "progress Copying", "select Size", "radios Side",
                               "  radio Left", "image Star", "button Mail", "list Files",
                               "  row row 1"});
  CHECK(Get(window, Role::kSlider).description == "How loud");
  CHECK(Get(window, Role::kSelect).description == "Small");
}

TEST_CASE("another name asks for a frame, and lays nothing out") {
  const Signal<std::string> name("Play");
  Probed probed(Button({.icon = kIcon, .accessible_name = name}));
  TestWindow window(std::move(probed.element));
  window.Paint();
  const int measures = probed.probe->measures();
  window.host.invalidations = 0;
  name.set("Pause");
  CHECK(window.host.invalidations == 1);
  window.Paint();
  CHECK(Get(window, Role::kButton).name == "Pause");
  CHECK(probed.probe->measures() == measures);
  window.host.invalidations = 0;
  name.set("Pause");
  CHECK(window.host.invalidations == 0);
}

using Kind = AccessibleAction::Kind;

bool Do(TestWindow& window, const AccessibleNode& node, Kind kind, double value = 0) {
  return window.root.Perform(node.id, {.kind = kind, .value = value});
}

TEST_CASE("a click by assistive technology does what one of the user does, in a batch") {
  const Signal<int> clicks(0);
  const Signal<bool> on(false);
  const Signal<bool> disabled(false);
  const auto click = [clicks] {
    clicks.set(clicks.Peek() + 1);
    clicks.set(clicks.Peek() + 1);
  };
  TestWindow window(Column({}, Button({.label = "a", .on_click = click, .disabled = disabled}),
                           Clickable({.on_click = click}, Text("b")),
                           Checkbox({.checked = on, .label = "c"}), Text("d"), Slider({})));
  // Nothing is there before the first frame.
  CHECK(!Do(window, Get(window, Role::kButton), Kind::kClick));
  window.Paint();
  int runs = 0;
  const Effect effect([&runs, clicks] {
    static_cast<void>(clicks.get());
    ++runs;
  });
  CHECK(Do(window, Get(window, Role::kButton, "a"), Kind::kClick));
  CHECK(runs == 2);
  CHECK(Do(window, Get(window, Role::kButton, "b"), Kind::kClick));
  CHECK(clicks.Peek() == 4);
  CHECK(Do(window, Get(window, Role::kCheckbox), Kind::kClick));
  CHECK(on.Peek());
  CHECK(!Do(window, Get(window, Role::kText), Kind::kClick));
  CHECK(!Do(window, Get(window, Role::kSlider), Kind::kClick));
  CHECK(!Do(window, Get(window, Role::kButton, "a"), Kind::kSetValue));
  CHECK(!Do(window, Get(window, Role::kButton, "a"), Kind::kReplaceText));
  CHECK(!Do(window, Get(window, Role::kButton, "a"), Kind::kSetSelection));
  disabled.set(true);
  for (const Kind kind : {Kind::kClick, Kind::kFocus, Kind::kScrollTo}) {
    CHECK(!Do(window, Get(window, Role::kButton, "a"), kind));
  }
  CHECK(clicks.Peek() == 4);
}

TEST_CASE("an id that names no node is refused") {
  TestWindow window(Column({}, Button({.label = "a"})));
  window.Paint();
  const AccessibleId button = Get(window, Role::kButton).id;
  CHECK(!window.root.Perform({}, {}));
  CHECK(!window.root.Perform({.widget = button.widget + 1000}, {}));
  CHECK(!window.root.Perform({.widget = button.widget, .part = 1}, {}));
  CHECK(!window.root.Perform({.widget = button.widget, .part = 2}, {}));
}

TEST_CASE("assistive technology moves the focus") {
  TestWindow window(Column({}, Button({.label = "a"}), TextField({}), Text("b")));
  window.Paint();
  CHECK(Do(window, Get(window, Role::kTextField), Kind::kFocus));
  CHECK(Get(window, Role::kTextField).states.focused);
  CHECK(window.host.text_input != nullptr);
  CHECK(!Do(window, Get(window, Role::kText), Kind::kFocus));
}

TEST_CASE("assistive technology scrolls to a node, focused or not") {
  TestWindow window(Scroll(Column({}, Text("a"), Box({.height = 500}, Text("b")), Text("c"))));
  window.Paint();
  REQUIRE(!Get(window, Role::kText, "c").states.visible);
  CHECK(Do(window, Get(window, Role::kText, "c"), Kind::kScrollTo));
  window.Paint();
  CHECK(Get(window, Role::kText, "c").states.visible);
  CHECK(!Get(window, Role::kText, "a").states.visible);
}

TEST_CASE("assistive technology sets a slider to what the user could choose") {
  const Signal<double> value(0.0);
  TestWindow window(Column({}, Slider({.value = value, .max = 10, .step = 4}), Slider({.max = 0})));
  window.Paint();
  const AccessibleNode slider = Get(window, Role::kSlider);
  CHECK(Do(window, slider, Kind::kSetValue, 5));
  CHECK(value.Peek() == 4);
  CHECK(Do(window, slider, Kind::kSetValue, 9.5));
  CHECK(value.Peek() == 10);
  CHECK(Do(window, slider, Kind::kSetValue, -3));
  CHECK(value.Peek() == 0);
  CHECK(!Do(window, slider, Kind::kSetValue, std::nan("")));
  CHECK(!Do(window, window.root.GetAccessibleTree().nodes.back(), Kind::kSetValue, 0));
}

TEST_CASE("assistive technology chooses the items of a Segmented and of a list") {
  const Signal<int> chosen(0);
  const Signal<std::optional<int>> selected(std::nullopt);
  int activated = -1;
  TestWindow window(
    Column({}, Segmented({.items = {"Small", "Large"}, .selected = chosen}),
           Box({.height = 60}, ListView(
                                 Numbers(50), [](int item) { return item; },
                                 [](const Signal<int>& item) { return Label(item); },
                                 {.selected = selected,
                                  .on_activate = [&activated](int key) { activated = key; },
                                  .selectable = [](int item) { return item != 1; }}))));
  window.Paint();
  CHECK(Do(window, Get(window, Role::kRadioButton, "Large"), Kind::kSelect));
  CHECK(chosen.Peek() == 1);
  CHECK(Do(window, Get(window, Role::kRadioButton, "Small"), Kind::kClick));
  CHECK(chosen.Peek() == 0);

  CHECK(Do(window, Get(window, Role::kListItem, "row 0"), Kind::kSelect));
  CHECK(selected.Peek() == 0);
  CHECK(activated == -1);
  CHECK(!Do(window, Get(window, Role::kListItem, "row 1"), Kind::kSelect));
  CHECK(!Do(window, Get(window, Role::kListItem, "row 1"), Kind::kClick));
  // The last row that exists is not in view yet.
  const AccessibleNode last = window.root.GetAccessibleTree().nodes.back();
  REQUIRE(!last.states.visible);
  CHECK(Do(window, last, Kind::kClick));
  CHECK(activated == last.index);
  window.Paint();
  CHECK(Get(window, Role::kListItem, last.name).states.visible);
}

TEST_CASE("what is behind a dialog takes no action") {
  const Signal<bool> open(true);
  int clicks = 0;
  TestWindow window(Column({}, Button({.label = "behind", .on_click = [&clicks] { ++clicks; }}),
                           Dialog({.open = open}, [open] {
                             return Button(
                               {.label = "Close", .on_click = [open] { open.set(false); }});
                           })));
  window.Paint();
  const AccessibleNode behind = Get(window, Role::kButton, "behind");
  for (const Kind kind : {Kind::kClick, Kind::kFocus, Kind::kScrollTo}) {
    CHECK(!Do(window, behind, kind));
  }
  CHECK(Do(window, Get(window, Role::kButton, "Close"), Kind::kClick));
  CHECK(!open.Peek());
  CHECK(Do(window, behind, Kind::kClick));
  CHECK(clicks == 1);
}

TEST_CASE("assistive technology opens a popup, also out of view, and closes it") {
  const Signal<int> chosen(0);
  int clicks = 0;
  TestWindow window(Scroll(
    Column({}, Button({.label = "other", .on_click = [&clicks] { ++clicks; }}),
           Box({.height = 500}, Text("a")),
           Select({.items = std::vector<std::string>{"Small", "Large"}, .selected = chosen}))));
  window.Paint();
  REQUIRE(!Get(window, Role::kSelect).states.visible);
  CHECK(Do(window, Get(window, Role::kSelect), Kind::kClick));
  REQUIRE(window.host.popups.size() == 1);
  window.Paint();
  CHECK(Get(window, Role::kSelect).states.expanded);
  CHECK(Get(window, Role::kSelect).states.visible);
  // It has the input now.
  CHECK(!Do(window, Get(window, Role::kButton), Kind::kClick));
  CHECK(!Do(window, Get(window, Role::kButton), Kind::kFocus));
  CHECK(clicks == 0);
  CHECK(Do(window, Get(window, Role::kSelect), Kind::kClick));
  CHECK(window.host.popups_closed == 1);
  CHECK(!Get(window, Role::kSelect).states.expanded);

  CHECK(Do(window, Get(window, Role::kSelect), Kind::kClick));
  PopupWindow popup(window);
  popup.Paint();
  CHECK(Do(popup, Get(popup, Role::kListItem, "Large"), Kind::kClick));
  CHECK(chosen.Peek() == 1);
  CHECK(!Get(window, Role::kSelect).states.expanded);

  // The window system may refuse one that no input asked for.
  CHECK(Do(window, Get(window, Role::kSelect), Kind::kClick));
  window.root.OnPopupClosed();
  CHECK(!Get(window, Role::kSelect).states.expanded);
  CHECK(Do(window, Get(window, Role::kButton), Kind::kClick));
}

TEST_CASE("assistive technology chooses from a menu") {
  int opened = 0;
  TestWindow window(MenuButton({.label = "File", .items = [&opened] {
                                  return std::vector<MenuItem>{
                                    {.label = "Open", .on_click = [&opened] { ++opened; }},
                                    {.label = "Close", .disabled = true}};
                                }}));
  window.Paint();
  CHECK(Do(window, Get(window, Role::kButton), Kind::kClick));
  PopupWindow popup(window);
  popup.Paint();
  CHECK(!Do(popup, Get(popup, Role::kMenuItem, "Close"), Kind::kClick));
  CHECK(Do(popup, Get(popup, Role::kMenuItem, "Open"), Kind::kClick));
  CHECK(opened == 1);
}

TEST_CASE("a ShortcutField records after a click by assistive technology") {
  const Signal<std::optional<Shortcut>> value(std::nullopt);
  TestWindow window(Column({}, Button({.label = "a"}), ShortcutField({.value = value})));
  window.Paint();
  window.root.OnFocusChange(true);
  CHECK(Do(window, window.root.GetAccessibleTree().nodes.back(), Kind::kClick));
  window.root.OnKey({.modifiers = {.control = true}, .symbol = "k"});
  CHECK(value.Peek() == Shortcut{.control = true, .key = "k"});
}

}  // namespace
}  // namespace mimikit
