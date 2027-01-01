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
  constexpr const char* kNames[] = {
    "group",    "text",   "button",    "field",  "list",  "row",    "dialog",   "notification",
    "checkbox", "switch", "select",    "radios", "radio", "slider", "progress", "image",
    "menu",     "item",   "separator", "scroll", "link",  "window"};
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

TEST_CASE("a checkbox is named by the texts in its label") {
  TestWindow window(Checkbox({}, Column({}, Text("Milk"), Text("Two bottles"))));
  CHECK(Outline(window) == Log{"checkbox Milk Two bottles"});
}

TEST_CASE("a mixed checkbox is told as neither checked nor not") {
  const Signal<bool> mixed(true);
  TestWindow window(Checkbox({.checked = Signal<bool>(true), .mixed = mixed, .label = "a"}));
  CHECK(Get(window, Role::kCheckbox).states.mixed);
  CHECK(!Get(window, Role::kCheckbox).states.checked);
  mixed.set(false);
  CHECK(!Get(window, Role::kCheckbox).states.mixed);
  CHECK(Get(window, Role::kCheckbox).states.checked);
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

TEST_CASE("a text field tells its placeholder, and no text in the tree, least of all a password") {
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
  }
}

TEST_CASE("nothing tells of the text of a password, nor when it changes") {
  const Signal<std::string> secret("hunter2");
  TestWindow window(TextField({.value = secret, .password = true}));
  window.Paint();
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  const AccessibleNode node = Get(window, Role::kTextField);
  CHECK(!node.has_text);
  CHECK(!window.root.GetAccessibleText(node.id));
  CHECK(window.root.GetAccessibleTextBounds(node.id, {.begin = 0, .end = 7}) == Rect{});
  CHECK(window.root.GetAccessibleLine(node.id, 0) == TextRange{});
  CHECK(!window.root.GetAccessibleOffsetAt(node.id, {.x = 20, .y = 15}));
  Down(window, Key::kEnd);
  window.root.OnTextInput({.commit = "!"});
  CHECK(secret.get() == "hunter2!");
  CHECK(Get(window, Role::kTextField) == node);
}

// The bounds of the letters from `begin` to `end` of the text of `node`.
Rect Letters(TestWindow& window, const AccessibleNode& node, size_t begin, size_t end) {
  return window.root.GetAccessibleTextBounds(node.id, {.begin = begin, .end = end});
}

Point Center(const Rect& rect) {
  return {.x = rect.x + (rect.width / 2), .y = rect.y + (rect.height / 2)};
}

TEST_CASE("each link of a text is a node that can be focused, opened and has a menu") {
  std::vector<std::string> opened;
  const Signal<std::vector<TextPart>> parts(
    std::vector<TextPart>{{.text = "đọc "},
                          {.text = "một", .link = "first"},
                          {.text = " or "},
                          {.text = "two", .link = "second"}});
  TestWindow window(Column(
    {}, RichText(parts, {.on_link = [&](const std::string& link) { opened.push_back(link); }}),
    Button({.label = "after"})));
  window.root.OnFocusChange(true);
  CHECK(Outline(window) == Log{"text đọc một or two", "  link một", "  link two", "button after"});
  const auto nodes = [&] {
    window.Paint(400, 300);
    return window.root.GetAccessibleTree().nodes;
  };
  const std::vector<AccessibleNode> before = nodes();
  const AccessibleNode& first = before[2];
  const AccessibleNode& second = before[3];
  CHECK(first.link == AccessibleLink{.range = {.begin = 7, .end = 12}, .target = "first"});
  CHECK(first.bounds == Letters(window, before[1], 7, 12));
  CHECK(first.states.visible);
  CHECK(first.has_menu);
  CHECK(first.id != second.id);

  using Kind = AccessibleAction::Kind;
  CHECK(window.root.Perform(second.id, {.kind = Kind::kClick}));
  CHECK(opened == std::vector<std::string>{"second"});
  CHECK(!window.root.Perform(second.id, {.kind = Kind::kSetSelection}));
  CHECK(!window.root.Perform({.widget = second.id.widget, .part = 9}, {.kind = Kind::kClick}));

  // Only the link has the focus, not the text around it.
  const auto focused = [&] {
    std::vector<std::string> names;
    for (const AccessibleNode& node : nodes()) {
      if (node.states.focused) {
        names.push_back(node.name);
      }
    }
    return names;
  };
  CHECK(window.root.Perform(second.id, {.kind = Kind::kFocus}));
  CHECK(focused() == std::vector<std::string>{"two"});
  Down(window, Key::kEnter);
  CHECK(opened == std::vector<std::string>{"second", "second"});
  CHECK(window.root.Perform(first.id, {.kind = Kind::kFocus}));
  CHECK(focused() == std::vector<std::string>{"một"});
  Down(window, Key::kTab);
  CHECK(focused() == std::vector<std::string>{"two"});
  Down(window, Key::kTab);
  CHECK(focused() == std::vector<std::string>{"after"});

  CHECK(window.root.Perform(first.id, {.kind = Kind::kShowMenu}));
  CHECK(window.host.popups.size() == 1);
  window.root.OnPopupClosed();
  parts.set({{.text = "none"}});
  CHECK(Outline(window) == Log{"text none", "button after"});
  CHECK(!window.root.Perform(first.id, {.kind = Kind::kClick}));
}

TEST_CASE("the links in a row are nodes, though its texts are its name") {
  TestWindow window(Clickable(
    {.on_click = [] {}}, RichText(std::vector<TextPart>{{.text = "a "}, {.text = "b", .link = "x"}},
                                  {.on_link = [](const std::string&) {}})));
  const Log outline = Outline(window);
  CHECK(outline.front() == "button a b");
  CHECK(outline.back().ends_with("link b"));
}

TEST_CASE("the text of a field is told without what is being composed") {
  const Signal<std::string> value("xin bạn");
  bool area = false;
  SUBCASE("in a field") {}
  SUBCASE("in an area") { area = true; }
  TestWindow window(area ? TextArea({.value = value}) : TextField({.value = value}));
  window.Paint();
  window.root.OnFocusChange(true);
  Press(window, 150, 15);
  Release(window, 150, 15);
  for (int i = 0; i < 3; ++i) {
    Down(window, Key::kLeft);
  }
  const AccessibleNode before = Get(window, Role::kTextField);
  const Rect ban = Letters(window, before, 4, 9);
  window.root.OnTextInput({.preedit = "chào ", .preedit_cursor = TextRange{.begin = 6, .end = 6}});
  const AccessibleNode node = Get(window, Role::kTextField);
  CHECK(node.has_text);
  CHECK(node.text_revision == before.text_revision);
  const std::optional<AccessibleText> text = window.root.GetAccessibleText(node.id);
  REQUIRE(text);
  CHECK(text->text == "xin bạn");
  CHECK(text->selection == TextSelection{.cursor = 4, .anchor = 4});
  // Its letters are after the preedit.
  const Rect moved = Letters(window, node, 4, 9);
  CHECK(moved.x == doctest::Approx(ban.x + Width("chào a") - Width("a")).epsilon(0.02));
  CHECK(moved.width == doctest::Approx(ban.width).epsilon(0.02));
  CHECK(Letters(window, node, 0, 4).width == doctest::Approx(Width("xin a") - Width("a")));
  CHECK(window.root.GetAccessibleOffsetAt(node.id, Center(Letters(window, node, 5, 8))) == 5);
  CHECK(window.root.GetAccessibleOffsetAt(node.id, Center(Letters(window, node, 1, 2))) == 1);
  CHECK(!window.root.GetAccessibleOffsetAt(node.id, {.x = ban.x + 2, .y = Center(ban).y}));
  CHECK(!window.root.GetAccessibleOffsetAt(node.id, {.x = moved.x + 90, .y = Center(ban).y}));
  CHECK(window.root.GetAccessibleLine(node.id, 6) == TextRange{.begin = 0, .end = 9});
  // Cut to code points and to the text.
  CHECK(Letters(window, node, 5, 7) == Rect{});
  CHECK(Letters(window, node, 4, 99) == moved);
}

TEST_CASE("the revision of a text changes with the text and the selection, each with a frame") {
  const Signal<std::string> value("ab ab");
  Element content = Separator();
  SUBCASE("in a field") { content = TextField({.value = value}); }
  SUBCASE("in an area") { content = TextArea({.value = value}); }
  SUBCASE("in a selectable text") {
    content = Text([value] { return value.get(); }, {.selectable = true});
  }
  TestWindow window(std::move(content));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 1, 1);
  Release(window, 1, 1);
  std::vector<uint64_t> seen;
  const auto look = [&] {
    window.Paint();
    window.host.invalidations = 0;
    const AccessibleTree tree = window.root.GetAccessibleTree();
    REQUIRE(tree.nodes.size() == 2);
    CHECK(tree.nodes[1].has_text);
    seen.push_back(tree.nodes[1].text_revision);
  };
  look();
  Down(window, Key::kRight, {.shift = true});
  CHECK(window.host.invalidations > 0);
  look();
  Down(window, Key::kA, {.control = true});
  CHECK(window.host.invalidations > 0);
  look();
  value.set("ab");
  CHECK(window.host.invalidations > 0);
  look();
  value.set("ab ab");
  look();
  std::ranges::sort(seen);
  CHECK(std::ranges::adjacent_find(seen) == seen.end());
  // Nothing happened since.
  const uint64_t last = seen.back();
  look();
  CHECK(seen.back() == last);
}

TEST_CASE("the lines of a text are those on the screen, with what ends them") {
  const std::string text = "aaaa bbbb\ncc\n";
  const float width = Width("aaaa bb");
  Element content = Separator();
  SUBCASE("in a Text") { content = Text(text); }
  SUBCASE("in a selectable one") { content = Text(text, {.selectable = true}); }
  SUBCASE("in an area") {
    content = TextArea({.value = Signal<std::string>(text),
                        .scrollbar = ScrollbarMode::kHidden,
                        .frame = FieldFrame::kNone});
  }
  TestWindow window(Column({}, std::move(content)));
  window.Paint(width, 200);
  const AccessibleTree tree = window.root.GetAccessibleTree();
  REQUIRE(tree.nodes.size() == 2);
  const AccessibleNode& node = tree.nodes[1];
  const auto line = [&](size_t offset) { return window.root.GetAccessibleLine(node.id, offset); };
  CHECK(line(0) == TextRange{.begin = 0, .end = 5});
  CHECK(line(4) == TextRange{.begin = 0, .end = 5});
  CHECK(line(5) == TextRange{.begin = 5, .end = 10});
  CHECK(line(9) == TextRange{.begin = 5, .end = 10});
  CHECK(line(12) == TextRange{.begin = 10, .end = 13});
  CHECK(line(13) == TextRange{.begin = 13, .end = 13});
  CHECK(line(99) == TextRange{.begin = 13, .end = 13});
  const Rect first = Letters(window, node, 0, 4);
  const Rect second = Letters(window, node, 5, 9);
  CHECK(first.y + first.height <= second.y + 1);
  CHECK(Letters(window, node, 0, 9) == Unite(Letters(window, node, 0, 5), second));
  CHECK(window.root.GetAccessibleOffsetAt(node.id, Center(Letters(window, node, 6, 7))) == 6);
  CHECK(!window.root.GetAccessibleOffsetAt(node.id, {.x = second.x + 1, .y = 190}));
}

TEST_CASE("what max_lines hides of a text has no place, but can be read") {
  TestWindow window(Text("aaaa bbbb cccc", {.max_lines = 1}));
  window.Paint(Width("aaaa bbbb"), 50);
  const AccessibleNode node = Get(window, Role::kText);
  CHECK(window.root.GetAccessibleText(node.id)->text == "aaaa bbbb cccc");
  CHECK(!IsEmpty(Letters(window, node, 0, 2)));
  CHECK(Letters(window, node, 12, 13) == Rect{});
  CHECK(window.root.GetAccessibleLine(node.id, 12) == TextRange{});
}

TEST_CASE("the text behind a dialog can still be read, and that of no node is none") {
  const Signal<bool> open(true);
  TestWindow window(Column({}, Text("below"),
                           Dialog({.open = open, .title = "t"}, [] { return Text("message"); })));
  window.Paint(400, 300);
  CHECK(window.root.GetAccessibleText(Get(window, Role::kText, "below").id)->text == "below");
  CHECK(window.root.GetAccessibleText(Get(window, Role::kText, "message").id)->text == "message");
  CHECK(!window.root.GetAccessibleText({.widget = 999999}));
  CHECK(!window.root.GetAccessibleText({.widget = Get(window, Role::kText).id.widget, .part = 1}));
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

TEST_CASE(
  "the items of a ChoiceGrid are radio buttons with their names, and hide what is in them") {
  const Signal<int> chosen(1);
  const auto content = [] { return Column({}, Text("inside"), Text("more")); };
  for (const bool show_names : {true, false}) {
    TestWindow window(ChoiceGrid({.items = {{"Light", content}, {"Dark", content}},
                                  .selected = chosen,
                                  .show_names = show_names,
                                  .accessible_name = "Theme"}));
    CHECK(Outline(window) == Log{"radios Theme", "  radio Light", "  radio Dark"});
    CHECK(Get(window, Role::kRadioButton, "Dark").states.checked);
    CHECK(!Get(window, Role::kRadioButton, "Light").states.checked);
    window.Paint();
    CHECK(window.root.Perform(Get(window, Role::kRadioButton, "Light").id,
                              {.kind = AccessibleAction::Kind::kClick}));
    CHECK(chosen.Peek() == 0);
    chosen.set(1);
  }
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
    [](const Signal<int>& item) { return Label(item); }, {.accessible_name = "Pages"}));
  CHECK(Outline(window) == Log{"list Pages", "  row row 1", "  row row 2"});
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

TEST_CASE("the app names a dialog, over its title, for as long as it is open") {
  const Signal<bool> open(false);
  const Signal<std::string> name("Settings");
  TestWindow window(
    Dialog({.open = open, .title = "Hello", .accessible_name = name}, [] { return Text("a"); }));
  window.Paint(400, 300);
  for (int i = 0; i < 2; ++i) {
    open.set(true);
    window.Paint(400, 300);
    CHECK(Get(window, Role::kDialog).name == name.get());
    window.host.accessible_changes = 0;
    name.set("Preferences");
    CHECK(window.host.accessible_changes == (i == 0 ? 1 : 0));
    CHECK(Get(window, Role::kDialog).name == "Preferences");
    open.set(false);
  }
  name.set("");
  open.set(true);
  CHECK(Get(window, Role::kDialog).name == "Hello");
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
  window.host.accessible_changes = 0;
  tip.set("Save all");
  CHECK(window.host.accessible_changes == 1);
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
                                    {.label = "Close", .disabled = true, .separator_before = true},
                                    {.label = "Pin", .checked = true}};
                                }}));
  CHECK(Outline(window) == Log{"button File"});
  CHECK(Get(window, Role::kButton).states.expandable);
  Press(window, 200, 150);
  Release(window, 200, 150);
  CHECK(Get(window, Role::kButton).states.expanded);
  PopupWindow popup(window);
  CHECK(Outline(popup) == Log{"menu", "  item Open", "  separator", "  item Close", "  item Pin"});
  CHECK(Get(popup, Role::kMenuItem, "Open").clickable);
  CHECK(Get(popup, Role::kMenuItem, "Close").states.disabled);
  CHECK_FALSE(Get(popup, Role::kMenuItem, "Open").states.checkable);
  CHECK(Get(popup, Role::kMenuItem, "Pin").states.checkable);
  CHECK(Get(popup, Role::kMenuItem, "Pin").states.checked);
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

TEST_CASE("the app names a checkbox, a switch, a menu button and a shortcut, over their labels") {
  const Signal<std::optional<Shortcut>> keys(Shortcut{.control = true, .key = "k"});
  TestWindow window(
    Column({}, Checkbox({.label = "x", .accessible_name = "Read mail"}),
           Switch({.accessible_name = "Wi-Fi"}), Switch({.label = "Dark"}),
           MenuButton({.label = "...", .accessible_name = "More"}),
           ShortcutField({.value = keys, .placeholder = "None", .accessible_name = "Search"}),
           Tooltip(ShortcutField({.value = keys}), "Opens the window")));
  CHECK(Outline(window) == Log{"checkbox Read mail", "switch Wi-Fi", "switch Dark", "button More",
                               "button Search", "button Ctrl + K"});
  CHECK(Get(window, Role::kButton, "Search").description == "Ctrl + K");
  CHECK(Get(window, Role::kButton, "Ctrl + K").description == "Opens the window");
  window.host.invalidations = 0;
  keys.set(std::nullopt);
  CHECK(window.host.invalidations > 0);
  CHECK(Get(window, Role::kButton, "Search").description == "None");
}

TEST_CASE("another name is told without a frame") {
  const Signal<std::string> name("Play");
  Probed probed(Button({.icon = kIcon, .accessible_name = name}));
  TestWindow window(std::move(probed.element));
  window.Paint();
  const int measures = probed.probe->measures();
  window.host.accessible_changes = 0;
  window.host.invalidations = 0;
  name.set("Pause");
  CHECK(window.host.accessible_changes == 1);
  CHECK(window.host.invalidations == 0);
  window.Paint();
  CHECK(Get(window, Role::kButton).name == "Pause");
  CHECK(probed.probe->measures() == measures);
  window.host.accessible_changes = 0;
  name.set("Pause");
  CHECK(window.host.accessible_changes == 0);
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

bool SelectText(TestWindow& window, const AccessibleNode& node, TextSelection selection) {
  return window.root.Perform(
    node.id, {.kind = AccessibleAction::Kind::kSetSelection, .selection = selection});
}

bool ReplaceText(TestWindow& window, const AccessibleNode& node, TextRange range,
                 const std::string& text) {
  return window.root.Perform(
    node.id, {.kind = AccessibleAction::Kind::kReplaceText, .range = range, .text = text});
}

TEST_CASE("assistive technology selects in fields and in selectable text") {
  TestWindow window(Column({}, TextField({.value = Signal<std::string>("một hai")}),
                           Text("ba bốn", {.selectable = true}), Text("năm")));
  window.Paint();
  const AccessibleNode field = Get(window, Role::kTextField);
  // Without the focus too. An offset inside a letter goes to its start.
  CHECK(SelectText(window, field, {.cursor = 2, .anchor = 99}));
  CHECK(window.root.GetAccessibleText(field.id)->selection ==
        TextSelection{.cursor = 1, .anchor = 9});
  const AccessibleNode text = Get(window, Role::kText, "ba bốn");
  window.Paint();
  window.host.invalidations = 0;
  CHECK(SelectText(window, text, {.cursor = 2, .anchor = 0}));
  CHECK(window.host.invalidations > 0);
  CHECK(window.root.GetAccessibleText(text.id)->selection ==
        TextSelection{.cursor = 2, .anchor = 0});
  CHECK(!ReplaceText(window, text, {.begin = 0, .end = 2}, "x"));
  const AccessibleNode plain = Get(window, Role::kText, "năm");
  CHECK(!SelectText(window, plain, {.cursor = 1}));
  CHECK(!ReplaceText(window, plain, {}, "x"));
}

TEST_CASE("assistive technology edits as the user does, in one step") {
  const Signal<std::string> value("một hai");
  const Signal<bool> disabled(false);
  TestWindow window(TextField({.value = value, .disabled = disabled}));
  window.Paint();
  window.root.OnFocusChange(true);
  Press(window, 150, 15);
  Release(window, 150, 15);
  const AccessibleNode field = Get(window, Role::kTextField);
  window.host.changes.clear();
  CHECK(ReplaceText(window, field, {.begin = 0, .end = 5}, "a\nb"));
  CHECK(value.get() == "a b hai");
  CHECK(window.host.changes == std::vector{TextChangeCause::kOther});
  Down(window, Key::kZ, {.control = true});
  CHECK(value.get() == "một hai");
  disabled.set(true);
  CHECK(!ReplaceText(window, field, {.begin = 0, .end = 1}, "x"));
  CHECK(!SelectText(window, field, {}));
  CHECK(value.get() == "một hai");
}

TEST_CASE("assistive technology copies, cuts and pastes") {
  const Signal<std::string> value("một hai");
  TestWindow window(Column({}, Button({.label = "a"}), TextField({.value = value}),
                           TextField({.value = Signal<std::string>("secret"), .password = true})));
  window.Paint();
  window.root.OnFocusChange(true);
  const AccessibleTree tree = window.root.GetAccessibleTree();
  const AccessibleNode& field = tree.nodes[2];
  const auto use = [&window](const AccessibleNode& node, Kind kind, TextRange range) {
    return window.root.Perform(node.id, {.kind = kind, .range = range});
  };
  CHECK(use(field, Kind::kCopyText, {.begin = 0, .end = 5}));
  CHECK(window.host.clipboard == "một");
  CHECK(!use(field, Kind::kCutText, {.begin = 3, .end = 3}));
  CHECK(window.host.clipboard == "một");
  CHECK(use(field, Kind::kCutText, {.begin = 5, .end = 99}));
  CHECK(window.host.clipboard == " hai");
  CHECK(value.get() == "một");
  CHECK(use(field, Kind::kPasteText, {}));
  CHECK(window.host.paste_requests == 1);
  window.root.OnPaste("ba ");
  CHECK(value.get() == "ba một");
  CHECK(!use(tree.nodes[3], Kind::kCopyText, {.begin = 0, .end = 6}));
  CHECK(window.host.clipboard == " hai");

  // The window system would refuse it, and the text would be lost.
  window.root.OnFocusChange(false);
  for (const Kind kind : {Kind::kCopyText, Kind::kCutText, Kind::kPasteText}) {
    CHECK(!use(field, kind, {.begin = 0, .end = 2}));
  }
  CHECK(value.get() == "ba một");
  CHECK(window.host.clipboard == " hai");
  CHECK(window.host.paste_requests == 1);
}

TEST_CASE("a paste by assistive technology lands where it says in a field with a composition") {
  const Signal<std::string> value("abcd");
  TestWindow window(TextField({.value = value}));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  Down(window, Key::kHome);
  window.root.OnTextInput({.preedit = "xy", .preedit_cursor = TextRange{.begin = 2, .end = 2}});
  window.Paint();
  const AccessibleTree tree = window.root.GetAccessibleTree();
  CHECK(window.root.Perform(tree.nodes[1].id, {.kind = AccessibleAction::Kind::kPasteText,
                                               .range = {.begin = 2, .end = 2}}));
  window.root.OnPaste("P");
  CHECK(value.Peek() == "xyabPcd");
}

TEST_CASE("the app may correct what assistive technology wrote, as part of the edit") {
  const Signal<std::string> value("a");
  const Effect upper([value] {
    if (value.get() == "b") {
      value.set("B");
    }
  });
  TestWindow window(TextField({.value = value}));
  window.Paint();
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  CHECK(ReplaceText(window, Get(window, Role::kTextField), {.begin = 0, .end = 1}, "b"));
  CHECK(value.get() == "B");
  Down(window, Key::kZ, {.control = true});
  CHECK(value.get() == "a");
}

TEST_CASE("the text of a password is neither selected nor written by assistive technology") {
  const Signal<std::string> secret("hunter2");
  TestWindow window(TextField({.value = secret, .password = true}));
  window.Paint();
  const AccessibleNode field = Get(window, Role::kTextField);
  CHECK(!SelectText(window, field, {.cursor = 1}));
  CHECK(!ReplaceText(window, field, {.begin = 0, .end = 7}, "x"));
  CHECK(secret.get() == "hunter2");
}

TEST_CASE("a text replaced in the middle of a composition ends it, and a late done does no harm") {
  const Signal<std::string> value("xin bạn");
  TestWindow window(TextField({.value = value}));
  window.Paint();
  window.root.OnFocusChange(true);
  Press(window, 150, 15);
  Release(window, 150, 15);
  const AccessibleNode field = Get(window, Role::kTextField);
  REQUIRE(SelectText(window, field, {.cursor = 4, .anchor = 4}));
  window.root.OnTextInput({.preedit = "chà", .preedit_cursor = TextRange{.begin = 4, .end = 4}});
  window.host.changes.clear();
  // "bạn", by its offsets without the preedit.
  REQUIRE(ReplaceText(window, field, {.begin = 4, .end = 9}, "em"));
  CHECK(value.get() == "xin chàem");
  // At once, as the input method has to be reset.
  CHECK(window.host.changes == std::vector{TextChangeCause::kOther});
  REQUIRE(window.host.text_input != nullptr);
  CHECK(window.host.text_input->text() == "xin chàem");
  // What the input method sent before it knew: the next letter of the word.
  SUBCASE("a preedit") {
    window.root.OnTextInput({.preedit = "chào"});
    CHECK(value.get() == "xin chàem");
    window.root.OnTextInput({});
    CHECK(value.get() == "xin chàem");
  }
  SUBCASE("a commit") {
    const size_t cursor = window.host.text_input->selection().cursor;
    window.root.OnTextInput({.commit = "o"});
    CHECK(value.get() == std::string("xin chàem").insert(cursor, "o"));
    Down(window, Key::kZ, {.control = true});
  }
  SUBCASE("nothing") { window.root.OnTextInput({}); }
  CHECK(value.get() == "xin chàem");
  Down(window, Key::kZ, {.control = true});
  CHECK(value.get() == "xin chàbạn");
  Down(window, Key::kZ, {.control = true});
  CHECK(value.get() == "xin bạn");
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

TEST_CASE("assistive technology selects several rows of a list") {
  const Signal<std::vector<int>> selection{std::vector<int>{}};
  int activated = -1;
  TestWindow window(ListView(
    Numbers(10), [](int item) { return item; }, [](const Signal<int>& item) { return Label(item); },
    {.selection = selection,
     .on_activate = [&activated](int key) { activated = key; },
     .selectable = [](int item) { return item != 1; }}));
  window.Paint();
  const auto row = [&window](const std::string& name) {
    return Get(window, Role::kListItem, name);
  };
  const auto list = [&window] { return Get(window, Role::kList); };
  CHECK(list().states.multiselectable);
  CHECK(Do(window, row("row 0"), Kind::kSelect));
  CHECK(Do(window, row("row 2"), Kind::kSelect));
  CHECK(selection.Peek() == std::vector{0, 2});
  CHECK(!Do(window, row("row 1"), Kind::kSelect));
  CHECK(row("row 2").states.current);
  CHECK(!row("row 0").states.current);
  CHECK(row("row 0").states.selected);
  CHECK(Do(window, row("row 0"), Kind::kSelect));
  CHECK(row("row 0").states.current);
  CHECK(Do(window, row("row 2"), Kind::kSelect));
  CHECK(selection.Peek() == std::vector{0, 2});
  CHECK(Do(window, row("row 0"), Kind::kDeselect));
  CHECK(selection.Peek() == std::vector{2});
  // The keys stay where they were.
  CHECK(row("row 2").states.current);
  CHECK(Do(window, row("row 3"), Kind::kClick));
  CHECK(selection.Peek() == std::vector{3});
  CHECK(activated == 3);
  CHECK(Do(window, list(), Kind::kSelectAll));
  CHECK(selection.Peek() == std::vector{0, 2, 3, 4, 5, 6, 7, 8, 9});
  // A menu for a selected row keeps the selection, for another one it selects that one.
  Do(window, row("row 2"), Kind::kShowMenu);
  CHECK(selection.Peek().size() == 9);
  CHECK(row("row 2").states.current);
  CHECK(Do(window, list(), Kind::kClearSelection));
  CHECK(selection.Peek().empty());
  Do(window, row("row 2"), Kind::kShowMenu);
  CHECK(selection.Peek() == std::vector{2});
}

TEST_CASE("a list with one selected row takes no action for several") {
  const Signal<std::optional<int>> selected(0);
  TestWindow window(ListView(
    Numbers(3), [](int item) { return item; }, [](const Signal<int>& item) { return Label(item); },
    {.selected = selected}));
  window.Paint();
  CHECK(!Get(window, Role::kList).states.multiselectable);
  CHECK(!Get(window, Role::kListItem, "row 0").states.current);
  CHECK(!Do(window, Get(window, Role::kList), Kind::kSelectAll));
  CHECK(!Do(window, Get(window, Role::kList), Kind::kClearSelection));
  CHECK(!Do(window, Get(window, Role::kListItem, "row 0"), Kind::kDeselect));
  CHECK(selected.Peek() == 0);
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

TEST_CASE("assistive technology opens context menus") {
  std::string opened;
  const auto menu = [&opened](Element child, const std::string& name) {
    return ContextMenu(std::move(child), [&opened, name] {
      opened = name;
      return std::vector<MenuItem>{{.label = name}};
    });
  };
  const Signal<std::optional<int>> selected(std::nullopt);
  TestWindow window(Column(
    {}, menu(Button({.label = "a"}), "button"), Button({.label = "plain"}),
    TextField({.placeholder = "field"}),
    Grow(ListView(
      std::vector<int>{1, 2}, [](int item) { return item; },
      [&](const Signal<int>& item) { return menu(Label(item), "row"); }, {.selected = selected}))));
  window.Paint(200, 400);
  const AccessibleNode button = Get(window, Role::kButton, "a");
  CHECK(button.has_menu);
  CHECK(!Get(window, Role::kButton, "plain").has_menu);
  CHECK(!Do(window, Get(window, Role::kButton, "plain"), Kind::kShowMenu));
  CHECK(window.host.popups.empty());
  CHECK(Do(window, button, Kind::kShowMenu));
  CHECK(opened == "button");
  CHECK(window.host.popups.back().anchor == button.bounds);
  window.root.OnPopupClosed();

  const AccessibleNode row = Get(window, Role::kListItem, "row 2");
  CHECK(row.has_menu);
  CHECK(Do(window, row, Kind::kShowMenu));
  CHECK(opened == "row");
  CHECK(selected.Peek() == 2);
  CHECK(window.host.popups.back().anchor == row.bounds);
  window.root.OnPopupClosed();

  CHECK(Get(window, Role::kTextField).has_menu);
  CHECK(Do(window, Get(window, Role::kTextField), Kind::kShowMenu));
  CHECK(window.host.popups.size() == 3);
}

TEST_CASE("assistive technology moves the row of a DragHandle") {
  const Signal<std::vector<int>> items(std::vector{1, 2});
  TestWindow window(Reorderable(
    items, [](int item) { return item; },
    [](const Signal<int>& item) { return Row({}, Label(item), DragHandle(Label(item))); },
    {.on_move = [items](size_t from, size_t to) {
      std::vector<int> list = items.Peek();
      MoveItem(list, from, to);
      items.set(std::move(list));
    }}));
  window.Paint();
  const AccessibleNode handle = Get(window, Role::kButton, "row 1");
  CHECK(handle.movable);
  CHECK(!handle.clickable);
  CHECK(Do(window, handle, Kind::kMoveDown));
  CHECK(items.Peek() == std::vector{2, 1});
  window.Paint();
  CHECK(Do(window, handle, Kind::kMoveUp));
  CHECK(items.Peek() == std::vector{1, 2});
  CHECK(!Do(window, Get(window, Role::kListItem, "row 1"), Kind::kMoveDown));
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

TEST_CASE("setting the whole text drops what is being composed, also in an empty field") {
  const Signal<std::string> value("");
  TestWindow window(TextField({.value = value}));
  window.Paint();
  window.root.OnFocusChange(true);
  Press(window, 150, 15);
  Release(window, 150, 15);
  const AccessibleNode field = Get(window, Role::kTextField);
  const auto compose = [&window] {
    window.root.OnTextInput({.preedit = "ch", .preedit_cursor = TextRange{.begin = 2, .end = 2}});
  };
  compose();
  CHECK(window.root.Perform(field.id, {.kind = Kind::kSetText, .text = "new"}));
  CHECK(value.get() == "new");
  compose();
  CHECK(window.root.Perform(field.id, {.kind = Kind::kSetText, .text = ""}));
  CHECK(value.get().empty());
}

TEST_CASE("the line of a Split has the size of the panel as its value") {
  const Signal<float> size{80};
  TestWindow window(Split({.size = size, .min = 40, .min_content = 60, .accessible_name = "Width"},
                          Text("a"), Text("b")));
  window.Paint();
  const AccessibleNode line = Get(window, Role::kSeparator, "Width");
  CHECK(line.value == AccessibleValue{.now = 80, .min = 40, .max = 139});
  CHECK(line.states.focusable);
  CHECK(Do(window, line, Kind::kSetValue, 100));
  CHECK(size.Peek() == 100);
  CHECK(Do(window, line, Kind::kSetValue, 500));
  CHECK(size.Peek() == 139);
}

TEST_CASE("a node is under the pointer unless it is out of view or covered") {
  const Signal<bool> asking(false);
  TestWindow window(
    Column({}, Button({.label = "Send"}),
           Grow(Scroll(Column({}, Box({.height = 20}, Text("near")), Box({.height = 500}, Text("")),
                              Box({.height = 20}, Text("far"))))),
           Dialog({.open = asking, .title = "Sure?"}, [] { return Button({.label = "Yes"}); })));
  window.Paint();
  const auto is_under = [&window](const std::string& name) {
    for (const AccessibleNode& node : window.root.GetAccessibleTree().nodes) {
      if (node.name == name && node.role != Role::kDialog) {
        const Point center{.x = node.bounds.x + (node.bounds.width / 2),
                           .y = node.bounds.y + (node.bounds.height / 2)};
        CHECK_FALSE(window.root.IsUnder(node.id, {.x = center.x, .y = node.bounds.y - 1}));
        return window.root.IsUnder(node.id, center);
      }
    }
    FAIL("no node " << name);
    return false;
  };
  CHECK(is_under("Send"));
  CHECK(is_under("near"));
  CHECK_FALSE(is_under("far"));
  asking.set(true);
  window.Paint();
  CHECK(is_under("Yes"));
  CHECK_FALSE(is_under("Send"));
  CHECK_FALSE(window.root.IsUnder({.widget = 12345678}, {.x = 5, .y = 5}));
}

TEST_CASE("a menu that assistive technology opens sees what an input method was composing") {
  const Signal<std::string> value{std::string()};
  std::string seen;
  TestWindow window(
    Column({}, TextField({.value = value}), ContextMenu(Button({.label = "more"}), [&seen, value] {
             seen = value.Peek();
             return std::vector<MenuItem>{{.label = "Copy"}};
           })));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  window.root.OnTextInput({.preedit = "vi\u1ec7t"});
  CHECK(Do(window, Get(window, Role::kButton, "more"), AccessibleAction::Kind::kShowMenu));
  CHECK(seen == "vi\u1ec7t");
}

}  // namespace
}  // namespace mimikit
