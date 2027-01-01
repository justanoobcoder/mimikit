#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_layout.hpp"
#include "ui/display_text.hpp"
#include "ui/style.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// The text starts here in a field that is the first child of a Column at the top left.
constexpr float kLeft = style::kFieldPaddingX;

float FieldHeight() { return LineHeight() + (2 * style::kFieldPaddingY); }

// A field at the top of a window 200 wide, above a widget that takes the focus.
struct FieldWindow {
  explicit FieldWindow(TextFieldOptions options, bool broken = false)
      : window(Column({}, TextField(std::move(options)),
                      Element(std::make_unique<Control>(&log, "other"))),
               broken) {
    window.root.OnFocusChange(true);
    window.Paint();
  }

  // The field, once it has the focus.
  const TextInputClient& client() const {
    REQUIRE(window.host.text_input != nullptr);
    return *window.host.text_input;
  }
  TextSelection selection() const { return client().selection(); }

  void Click(float x, int clicks = 1, KeyModifiers modifiers = {}) {
    window.root.OnPointer({.action = PointerAction::kPress,
                           .position = {.x = x, .y = FieldHeight() / 2},
                           .button = PointerButton::kPrimary,
                           .modifiers = modifiers,
                           .clicks = clicks});
    Release(window, x, FieldHeight() / 2);
  }
  // Focuses by a click far right of the text.
  void Focus() { Click(190); }
  void Key(mimikit::Key key, KeyModifiers modifiers = {}) { Down(window, key, modifiers); }
  void Ctrl(mimikit::Key key) { Down(window, key, {.control = true}); }
  void Type(const std::string& text) {
    window.root.OnKey({.key = mimikit::Key::kUnknown, .text = text});
  }
  void Compose(const std::string& preedit, std::optional<TextRange> cursor) {
    window.root.OnTextInput({.preedit = preedit, .preedit_cursor = cursor});
  }

  Log log;
  TestWindow window;
};

size_t Glyphs(const Frame& frame) {
  size_t count = 0;
  for (const GlyphRun& run : Runs(frame)) {
    count += run.glyphs.size();
  }
  return count;
}

TEST_CASE("The shown text has the preedit at the cursor") {
  const DisplayText shown("abcd", 2, "xy", false);
  CHECK(shown.text() == "abxycd");
  CHECK(shown.FromPreedit(1) == 3);
}

TEST_CASE("A password is shown as a dot for each letter") {
  // Each of the two letters that are not ASCII is more than one byte, one of them two code points.
  const DisplayText composed("ae\u0302b", 4, "ư", true);
  CHECK(composed.text() == "\u2022\u2022\u2022\u2022");
  CHECK(composed.FromPreedit(2) == 9);
  const DisplayText shown("ae\u0302b", 4, "", true);
  CHECK(shown.FromDocument(1) == 3);
  CHECK(shown.FromDocument(4) == 6);
  CHECK(shown.FromDocument(5) == 9);
  CHECK(shown.ToDocument(3) == 1);
  CHECK(shown.ToDocument(6) == 4);
  CHECK(shown.ToDocument(9) == 5);
}

TEST_CASE("A point of a widget in a scrolled Scroll turns into one of the window and back") {
  Probed inner(10, 10);
  Probe* probe = inner.probe;
  TestWindow window(Scroll(Column({}, Probed(10, 200).element, std::move(inner.element))));
  window.Paint();
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 50}});
  CHECK(probe->ToWindow({.x = 3, .y = 200}) == Point{.x = 3, .y = 150});
  CHECK(probe->FromWindow(probe->ToWindow({.x = 3, .y = 200})) == Point{.x = 3, .y = 200});
}

TEST_CASE("Edits set the value, and a set value changes the text") {
  const Signal<std::string> value{std::string("ab")};
  FieldWindow field({.value = value});
  field.Focus();
  CHECK(field.client().text() == "ab");
  CHECK(field.selection() == TextSelection{.cursor = 2, .anchor = 2});
  field.window.host.changes.clear();
  field.Type("c");
  CHECK(value.Peek() == "abc");
  CHECK(field.window.host.changes == std::vector{TextChangeCause::kOther});
  field.window.host.changes.clear();
  value.set("xin chào");
  CHECK(field.client().text() == "xin chào");
  CHECK(field.window.host.changes == std::vector{TextChangeCause::kOther});
  field.window.root.OnTextInput({.commit = "!"});
  CHECK(value.Peek() == "xin chào!");
  CHECK(field.window.host.changes.back() == TextChangeCause::kInputMethod);
}

TEST_CASE("A value that only differs by what is cleaned stays until the user edits") {
  const Signal<std::string> value{std::string("a\nb")};
  FieldWindow field({.value = value});
  field.Focus();
  CHECK(field.client().text() == "a b");
  field.Key(Key::kLeft);
  CHECK(value.Peek() == "a\nb");
  value.set("c\td");
  CHECK(value.Peek() == "c\td");
  CHECK(field.client().text() == "c d");
  field.Key(Key::kBackspace);
  CHECK(value.Peek() == "cd");
}

TEST_CASE("The app may rewrite the value while an input method edits") {
  const Signal<std::string> value{std::string()};
  const Effect upper([value] {
    std::string text = value.get();
    for (char& c : text) {
      if (c >= 'a' && c <= 'z') {
        c = static_cast<char>(c - 'a' + 'A');
      }
    }
    value.set(text);
  });
  FieldWindow field({.value = value});
  field.Focus();
  field.window.host.changes.clear();
  field.window.root.OnTextInput({.commit = "ab"});
  CHECK(value.Peek() == "AB");
  CHECK(field.client().text() == "AB");
  CHECK(field.window.host.changes ==
        std::vector{TextChangeCause::kInputMethod, TextChangeCause::kOther});
}

TEST_CASE("An effect may remove the field during an edit") {
  const Signal<std::string> value{std::string()};
  TestWindow window(Column({}, If([value] { return value.get().empty(); },
                                  [value] { return TextField({.value = value}); })));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  REQUIRE(window.host.text_input != nullptr);
  window.root.OnTextInput({.commit = "x", .preedit = "y"});
  // Leaving the tree takes the focus, which ends the composition.
  CHECK(value.Peek() == "xy");
  CHECK(window.host.text_input == nullptr);
  window.Paint();
}

TEST_CASE("Keys type, move and delete") {
  const Signal<std::string> value{std::string()};
  FieldWindow field({.value = value});
  field.Focus();
  field.Type("ab");
  field.window.root.OnKey({.key = Key::kSpace, .text = " "});
  field.window.root.OnKey({.key = Key::kUnknown, .text = "c", .repeated = true});
  field.window.root.OnKey({.key = Key::kUnknown, .pressed = false});
  CHECK(value.Peek() == "ab c");
  field.Key(Key::kHome);
  CHECK(field.selection().cursor == 0);
  field.Key(Key::kRight);
  field.Key(Key::kRight, {.shift = true});
  CHECK(field.selection() == TextSelection{.cursor = 2, .anchor = 1});
  field.Key(Key::kEnd);
  field.Key(Key::kLeft, {.control = true});
  CHECK(field.selection() == TextSelection{.cursor = 3, .anchor = 3});
  field.Key(Key::kLeft, {.shift = true, .control = true});
  CHECK(field.selection() == TextSelection{.cursor = 0, .anchor = 3});
  field.Key(Key::kRight, {.control = true});
  CHECK(field.selection().cursor == 2);
  field.Key(Key::kDelete);
  CHECK(value.Peek() == "abc");
  field.Key(Key::kBackspace, {.control = true});
  CHECK(value.Peek() == "c");
  field.Key(Key::kDelete, {.control = true});
  CHECK(value.Peek().empty());
  // The three deletions are one step.
  field.Ctrl(Key::kZ);
  CHECK(value.Peek() == "ab c");
  field.Key(Key::kZ, {.shift = true, .control = true});
  CHECK(value.Peek().empty());
  field.Ctrl(Key::kZ);
  field.Ctrl(Key::kY);
  CHECK(value.Peek().empty());
  field.Ctrl(Key::kZ);
  field.Ctrl(Key::kA);
  CHECK(field.selection() == TextSelection{.cursor = 4, .anchor = 0});
}

TEST_CASE("Keys that the field does not use go to what is around it") {
  Log log;
  auto around = std::make_unique<Control>(&log, "around");
  around->Append(TextField({}).Take());
  TestWindow window(Element(std::move(around)));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 20, 10);
  Release(window, 20, 10);
  REQUIRE(window.host.text_input != nullptr);
  const std::vector<KeyEvent> unused{
    {.key = Key::kUp},
    {.key = Key::kDown},
    {.key = Key::kEscape},
    {.key = Key::kPageUp},
    {.key = Key::kEnter},  // Without on_submit.
    {.key = Key::kUnknown},
    {.key = Key::kHome, .modifiers = {.control = true}},
    {.key = Key::kA, .modifiers = {.shift = true, .control = true}},
    {.key = Key::kLeft, .modifiers = {.alt = true}},
    {.key = Key::kA, .modifiers = {.super = true}},
    {.key = Key::kLeft, .pressed = false},
  };
  for (const KeyEvent& event : unused) {
    log.clear();
    window.root.OnKey(event);
    CHECK(log == Log{"around key"});
  }
  log.clear();
  Down(window, Key::kLeft);
  Down(window, Key::kBackspace);
  Down(window, Key::kC, {.control = true});
  CHECK(log.empty());
}

TEST_CASE("Undo goes past what an effect of the app makes of the text") {
  const Signal<std::string> value{std::string()};
  const Effect limit([value] {
    if (value.get().size() > 3) {
      value.set(value.Peek().substr(0, 3));
    }
  });
  FieldWindow field({.value = value});
  field.Focus();
  for (const char* key : {"a", "b", "c", "d"}) {
    field.Type(key);
  }
  CHECK(value.Peek() == "abc");
  field.Ctrl(Key::kZ);
  CHECK(value.Peek().empty());
  field.Ctrl(Key::kY);
  CHECK(value.Peek() == "abc");
  // What the app sets later is a step of its own.
  field.window.Paint();
  value.set("x");
  field.Ctrl(Key::kZ);
  CHECK(value.Peek() == "abc");
}

// The field may not be painted in between, as one that is scrolled out of view.
TEST_CASE("what the app sets after the focus has left is an undo step of its own") {
  const Signal<std::string> value{std::string()};
  FieldWindow field({.value = value});
  field.Focus();
  field.Type("a");
  field.Key(Key::kTab);
  value.set("x");
  field.Focus();
  field.Ctrl(Key::kZ);
  CHECK(value.Peek() == "a");
}

TEST_CASE("Undo goes past what an effect makes of a composition that leaving the field ends") {
  const Signal<std::string> value{std::string()};
  const Effect limit([value] {
    if (value.get().size() > 3) {
      value.set(value.Peek().substr(0, 3));
    }
  });
  FieldWindow field({.value = value});
  field.Focus();
  field.Compose("abcd", TextRange{.begin = 4, .end = 4});
  field.Key(Key::kTab);
  CHECK(value.Peek() == "abc");
  // Not back to "abcd", which the app never let stand.
  field.Focus();
  field.Ctrl(Key::kZ);
  CHECK(value.Peek().empty());
}

// The effect of what was made earlier runs first, and takes the focus before the field has seen the
// correction.
TEST_CASE("Undo goes past a correction by an effect that also focuses an earlier field") {
  const Signal<std::string> value{std::string()};
  const FocusHandle focus;
  const Effect limit([value, focus] {
    if (value.get().size() > 3) {
      value.set(value.Peek().substr(0, 3));
      focus.Focus();
    }
  });
  Element earlier = TextField({.value = Signal<std::string>(""), .focus = focus});
  Element field = TextField({.value = value});
  TestWindow window(Column({}, std::move(earlier), std::move(field)));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  Down(window, Key::kTab);
  for (const char* key : {"a", "b", "c", "d"}) {
    window.root.OnKey({.key = Key::kUnknown, .text = key});
  }
  CHECK(value.Peek() == "abc");
  Down(window, Key::kTab);
  Down(window, Key::kZ, {.control = true});
  CHECK(value.Peek().empty());
}

TEST_CASE("Undo goes past a correction by an effect that also opens a dialog") {
  const Signal<std::string> value{std::string()};
  const Signal<bool> open{false};
  const Effect limit([value, open] {
    if (value.get().size() > 3) {
      value.set(value.Peek().substr(0, 3));
      open.set(true);
    }
  });
  Element dialog = Dialog({.open = open}, [] { return Text("too long"); });
  Element field = TextField({.value = value});
  TestWindow window(Column({}, std::move(dialog), std::move(field)));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  for (const char* key : {"a", "b", "c", "d"}) {
    window.root.OnKey({.key = Key::kUnknown, .text = key});
  }
  CHECK(value.Peek() == "abc");
  open.set(false);
  window.Paint();
  Down(window, Key::kZ, {.control = true});
  CHECK(value.Peek().empty());
}

TEST_CASE("Undo does not bring back a password that the app has cleared") {
  const Signal<std::string> value{std::string()};
  FieldWindow field({.value = value, .password = true, .on_submit = [value] { value.set(""); }});
  field.Focus();
  field.Type("secret");
  field.Key(Key::kEnter);
  CHECK(value.Peek().empty());
  field.Ctrl(Key::kZ);
  CHECK(value.Peek().empty());
}

TEST_CASE("Enter submits what is being composed too") {
  const Signal<std::string> value{std::string()};
  std::string submitted;
  FieldWindow field({.value = value, .on_submit = [&submitted, value] {
                       submitted = value.Peek();
                       value.set("");
                     }});
  field.Focus();
  field.Compose("abc", TextRange{.begin = 3, .end = 3});
  field.Key(Key::kEnter);
  CHECK(submitted == "abc");
  CHECK(value.Peek().empty());
  CHECK(field.client().text().empty());
}

TEST_CASE("Enter submits once for each press") {
  int submits = 0;
  FieldWindow field({.on_submit = [&submits] { ++submits; }});
  field.Focus();
  field.Key(Key::kEnter, {.shift = true});
  field.window.root.OnKey({.key = Key::kEnter, .repeated = true});
  field.window.root.OnKey({.key = Key::kEnter, .pressed = false});
  field.Key(Key::kEnter, {.control = true});
  CHECK(submits == 1);
}

TEST_CASE("Copy, cut and paste") {
  const Signal<std::string> value{std::string("abc")};
  FieldWindow field({.value = value});
  field.Focus();
  field.window.host.clipboard = "old";
  field.Ctrl(Key::kC);
  field.Ctrl(Key::kX);
  CHECK(field.window.host.clipboard == "old");
  CHECK(value.Peek() == "abc");
  field.Key(Key::kLeft, {.shift = true});
  field.Ctrl(Key::kC);
  CHECK(field.window.host.clipboard == "c");
  field.Key(Key::kHome, {.shift = true});
  field.Ctrl(Key::kX);
  CHECK(field.window.host.clipboard == "abc");
  CHECK(value.Peek().empty());
  field.Ctrl(Key::kV);
  CHECK(field.window.host.paste_requests == 1);
  field.window.root.OnPaste("một\nhai");
  CHECK(value.Peek() == "một hai");
}

TEST_CASE("A password can be neither copied nor walked by words") {
  const Signal<std::string> value{std::string("ab cd")};
  FieldWindow field({.value = value, .password = true});
  field.Focus();
  CHECK(field.client().password());
  CHECK(field.client().text() == "ab cd");
  CHECK(Glyphs(field.window.Paint()) == 5);
  field.Key(Key::kLeft, {.control = true});
  CHECK(field.selection().cursor == 0);
  field.Key(Key::kRight, {.control = true});
  CHECK(field.selection().cursor == 5);
  field.Click(kLeft + 1, 2);
  CHECK(field.selection() == TextSelection{.cursor = 5, .anchor = 0});
  field.window.host.clipboard = "old";
  field.Ctrl(Key::kC);
  field.Ctrl(Key::kX);
  CHECK(field.window.host.clipboard == "old");
  CHECK(value.Peek() == "ab cd");
  field.Key(Key::kEnd);
  field.Key(Key::kBackspace, {.control = true});
  CHECK(value.Peek().empty());
  field.Compose("xy", TextRange{.begin = 2, .end = 2});
  CHECK(Glyphs(field.window.Paint()) == 2);
}

TEST_CASE("The pointer places the caret and selects") {
  FieldWindow field({.value = Signal<std::string>("one two")});
  field.Click(kLeft + Width("one t") + 1);
  CHECK(field.selection() == TextSelection{.cursor = 5, .anchor = 5});
  CHECK(field.window.host.cursors.back() == CursorShape::kText);
  field.Click(kLeft + Width("o") + 1, 1, {.shift = true});
  CHECK(field.selection() == TextSelection{.cursor = 1, .anchor = 5});
  field.Click(kLeft + Width("one t"), 2);
  CHECK(field.selection() == TextSelection{.cursor = 7, .anchor = 4});
  field.Click(kLeft + Width("one t"), 3);
  CHECK(field.selection() == TextSelection{.cursor = 7, .anchor = 0});

  Press(field.window, kLeft + Width("on"), 10);
  Send(field.window, PointerAction::kMove, kLeft + Width("one tw"), 90);
  CHECK(field.selection() == TextSelection{.cursor = 6, .anchor = 2});
  Release(field.window, kLeft + Width("one tw"), 90);
  Send(field.window, PointerAction::kMove, kLeft, 10);
  CHECK(field.selection() == TextSelection{.cursor = 6, .anchor = 2});

  Send(field.window, PointerAction::kPress, kLeft, 10, PointerButton::kOther);
  CHECK(field.selection() == TextSelection{.cursor = 6, .anchor = 2});
}

TEST_CASE("The text scrolls as little as needed to show the caret") {
  const std::string text(60, 'm');
  const float room = 200 - (2 * style::kFieldPaddingX);
  FieldWindow field({.value = Signal<std::string>(text)});
  field.window.root.OnKey({.key = Key::kTab});
  field.Key(Key::kEnd);
  const float end = kLeft + room - style::kCaretWidth;
  CHECK(field.client().GetCaretRect().x == doctest::Approx(end));
  // Moving within what is shown does not scroll.
  field.Key(Key::kLeft);
  CHECK(field.client().GetCaretRect().x == doctest::Approx(end - Width("m")));
  field.Key(Key::kHome);
  CHECK(field.client().GetCaretRect().x == doctest::Approx(kLeft));
  field.Key(Key::kEnd);
  // No room is left at the right.
  for (int i = 0; i < 40; ++i) {
    field.Key(Key::kBackspace);
  }
  CHECK(field.client().GetCaretRect().x == doctest::Approx(end));
  CHECK(Runs(field.window.Paint())[0].origin.x < 0);
}

TEST_CASE("A drag past an edge selects further and scrolls") {
  const std::string text(60, 'm');
  FieldWindow field({.value = Signal<std::string>(text)});
  field.window.root.OnKey({.key = Key::kTab});
  field.Key(Key::kHome);
  Press(field.window, kLeft, 10);
  Send(field.window, PointerAction::kMove, 250, 10);
  const size_t first = field.selection().cursor;
  Send(field.window, PointerAction::kMove, 250, 10);
  CHECK(field.selection().cursor > first);
  CHECK(field.selection().anchor == 0);
  CHECK(Runs(field.window.Paint())[0].origin.x < 0);
}

TEST_CASE("A drag after a double click selects by words") {
  const Signal<std::string> value("one two three");
  bool password = false;
  SUBCASE("a text") {}
  SUBCASE("a password, which is selected as a whole") { password = true; }
  FieldWindow field({.value = value, .password = password});
  const float y = FieldHeight() / 2;
  const float left = style::kFieldPaddingX;
  const auto press = [&](int clicks) {
    field.window.root.OnPointer({.action = PointerAction::kPress,
                                 .position = {.x = left + Width("one t"), .y = y},
                                 .button = PointerButton::kPrimary,
                                 .clicks = clicks});
  };
  press(2);
  Send(field.window, PointerAction::kMove, left + Width("one two th"), y);
  if (password) {
    CHECK(field.selection() == TextSelection{.cursor = 13, .anchor = 0});
    return;
  }
  CHECK(field.selection() == TextSelection{.cursor = 13, .anchor = 4});
  Send(field.window, PointerAction::kMove, left + Width("o"), y);
  CHECK(field.selection() == TextSelection{.cursor = 0, .anchor = 7});
  Send(field.window, PointerAction::kMove, left + Width("one tw"), y);
  CHECK(field.selection() == TextSelection{.cursor = 7, .anchor = 4});
  Release(field.window, left + Width("one tw"), y);
  Send(field.window, PointerAction::kMove, left, y);
  CHECK(field.selection() == TextSelection{.cursor = 7, .anchor = 4});
  press(3);
  Send(field.window, PointerAction::kMove, left, y);
  CHECK(field.selection() == TextSelection{.cursor = 13, .anchor = 0});
  // A simple press goes by letters again.
  press(1);
  Send(field.window, PointerAction::kMove, left + Width("one"), y);
  CHECK(field.selection() == TextSelection{.cursor = 3, .anchor = 5});
}

TEST_CASE("What the user selects is the primary selection, but not what Tab selects") {
  const Signal<std::string> value("one two");
  FieldWindow field({.value = value});
  std::string& primary = field.window.host.primary;
  field.Key(Key::kTab);
  field.Key(Key::kTab);
  field.Key(Key::kTab);
  REQUIRE(field.selection() == TextSelection{.cursor = 7, .anchor = 0});
  CHECK(primary.empty());
  field.Click(style::kFieldPaddingX + 2);
  CHECK(primary.empty());
  field.Click(style::kFieldPaddingX + 2, 2);
  CHECK(primary == "one");
  field.Key(Key::kEnd);
  field.Key(Key::kLeft, {.shift = true});
  CHECK(primary == "o");
  // Nothing selected leaves it as it is.
  field.Key(Key::kRight, {.shift = true});
  field.Key(Key::kLeft);
  CHECK(primary == "o");
  field.Ctrl(Key::kA);
  CHECK(primary == "one two");
  CHECK(field.window.host.clipboard.empty());
  // A drag offers what it selected once it ends.
  primary.clear();
  const float y = FieldHeight() / 2;
  Press(field.window, style::kFieldPaddingX, y);
  Send(field.window, PointerAction::kMove, style::kFieldPaddingX + Width("one"), y);
  CHECK(primary.empty());
  Release(field.window, style::kFieldPaddingX + Width("one"), y);
  CHECK(primary == "one");
}

TEST_CASE("The middle button pastes the primary selection at the pointer") {
  const Signal<std::string> value("one two");
  bool disabled = false;
  SUBCASE("an enabled field") {}
  SUBCASE("a disabled one") { disabled = true; }
  FieldWindow field({.value = value, .disabled = disabled});
  Send(field.window, PointerAction::kPress, style::kFieldPaddingX + Width("one"), FieldHeight() / 2,
       PointerButton::kMiddle);
  CHECK(field.window.host.paste_requests == 0);
  REQUIRE(field.window.host.primary_requests == (disabled ? 0 : 1));
  if (!disabled) {
    field.window.root.OnPaste("!\n");
    CHECK(value.Peek() == "one!  two");
    CHECK(field.selection().cursor == 5);
  }
}

TEST_CASE("A password is never the primary selection") {
  const Signal<std::string> value("secret");
  FieldWindow field({.value = value, .password = true});
  field.Click(20, 2);
  field.Ctrl(Key::kA);
  field.Key(Key::kLeft, {.shift = true});
  CHECK(field.window.host.primary.empty());
}

TEST_CASE("Tab selects all, a click does not, and the window coming back changes nothing") {
  FieldWindow field({.value = Signal<std::string>("abc")});
  field.Click(kLeft);
  CHECK(field.selection() == TextSelection{.cursor = 0, .anchor = 0});
  field.Key(Key::kTab);
  field.Key(Key::kTab, {.shift = true});
  CHECK(field.selection() == TextSelection{.cursor = 3, .anchor = 0});
  field.Key(Key::kLeft);
  field.window.root.OnFocusChange(false);
  CHECK(Carets(field.window.Paint()).empty());
  field.window.root.OnFocusChange(true);
  CHECK(field.selection() == TextSelection{.cursor = 0, .anchor = 0});
  CHECK(Carets(field.window.Paint()).size() == 1);

  field.Key(Key::kRight, {.shift = true});
  CHECK(Filled(field.window.Paint(), kLightTheme.selection).size() == 1);
  field.Key(Key::kTab);
  const Frame frame = field.window.Paint();
  CHECK(Filled(frame, kLightTheme.selection).empty());
  CHECK(Carets(frame).empty());
}

TEST_CASE("A disabled field follows its value and takes no input") {
  const Signal<std::string> value{std::string("ab")};
  const Signal<bool> disabled(false);
  FieldWindow field({.value = value, .disabled = disabled});
  field.Focus();
  field.Compose("c", TextRange{.begin = 1, .end = 1});
  disabled.set(true);
  // What was composed stays.
  CHECK(value.Peek() == "abc");
  CHECK(field.window.host.text_input == nullptr);
  field.window.Paint();
  CHECK(field.window.host.cursors.back() == CursorShape::kDefault);
  field.Focus();
  CHECK(field.window.host.text_input == nullptr);
  value.set("xy");
  const Frame frame = field.window.Paint();
  CHECK(Glyphs(frame) == 2);
  CHECK(Runs(frame)[0].color == kLightTheme.disabled_text);
  CHECK(Filled(frame, kLightTheme.button_disabled).size() == 1);
}

TEST_CASE("The preedit is underlined at the cursor, with the caret it asks for") {
  const Signal<std::string> value{std::string("ab")};
  FieldWindow field({.value = value});
  field.Focus();
  field.Key(Key::kLeft);
  field.Compose("xyz", TextRange{.begin = 1, .end = 1});
  CHECK(value.Peek() == "ab");
  CHECK(field.client().text() == "ab");
  CHECK(field.client().GetCaretRect().x == doctest::Approx(kLeft + Width("ax")));
  Frame frame = field.window.Paint();
  CHECK(Glyphs(frame) == 5);
  REQUIRE(Underlines(frame).size() == 1);
  CHECK(Underlines(frame)[0].x == doctest::Approx(kLeft + Width("a")).epsilon(0.05));
  CHECK(Carets(frame).size() == 1);

  field.Compose("xyz", TextRange{.begin = 0, .end = 2});
  CHECK(field.client().GetCaretRect().x == doctest::Approx(kLeft + Width("a")));
  frame = field.window.Paint();
  CHECK(Filled(frame, kLightTheme.selection).size() == 1);
  CHECK(Carets(frame).empty());

  field.Compose("xyz", std::nullopt);
  CHECK(field.client().GetCaretRect().x == doctest::Approx(kLeft + Width("axyz")));
  CHECK(Carets(field.window.Paint()).empty());
}

TEST_CASE("A composition ends as text") {
  const Signal<std::string> value{std::string("ab")};
  FieldWindow field({.value = value});
  field.Focus();
  SUBCASE("when the input method goes away") { field.window.root.OnTextInputLost(); }
  SUBCASE("when the window loses the focus") { field.window.root.OnFocusChange(false); }
  SUBCASE("when the focus moves") {
    field.Compose("cd", std::nullopt);
    field.Key(Key::kTab);
    CHECK(value.Peek() == "abcd");
    return;
  }
  SUBCASE("at a click") {
    field.Compose("cd", std::nullopt);
    field.window.host.changes.clear();
    field.Click(kLeft + Width("abc"));
    CHECK(value.Peek() == "abcd");
    CHECK(field.selection() == TextSelection{.cursor = 3, .anchor = 3});
    CHECK(field.window.host.changes == std::vector{TextChangeCause::kOther});
    return;
  }
  // Nothing was composed in the first two.
  field.window.root.OnFocusChange(true);
  field.Compose("cd", std::nullopt);
  field.window.root.OnTextInputLost();
  CHECK(value.Peek() == "abcd");
  field.Compose("e", std::nullopt);
  field.window.root.OnFocusChange(false);
  CHECK(value.Peek() == "abcde");
}

TEST_CASE("Undo by key takes back a word that an input method corrected") {
  const Signal<std::string> value{std::string()};
  FieldWindow field({.value = value});
  field.Focus();
  field.window.root.OnTextInput({.commit = "c"});
  field.window.root.OnTextInput({.commit = "h"});
  field.window.root.OnTextInput({.commit = "a"});
  field.window.root.OnTextInput({.delete_before = 1, .commit = "à"});
  CHECK(value.Peek() == "chà");
  field.Ctrl(Key::kZ);
  CHECK(value.Peek().empty());
  field.Ctrl(Key::kY);
  CHECK(value.Peek() == "chà");
}

TEST_CASE("The caret is where the text is right after an edit, also in a scrolled Scroll") {
  TestWindow window(
    Scroll(Column({}, Probed(10, 100).element, TextField({}), Probed(10, 300).element)));
  window.root.OnFocusChange(true);
  window.Paint();
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 60}});
  Press(window, 50, 40 + (FieldHeight() / 2));
  REQUIRE(window.host.text_input != nullptr);
  window.root.OnTextInput({.commit = "abc"});
  const Rect caret = window.host.text_input->GetCaretRect();
  CHECK(caret.x == doctest::Approx(kLeft + Width("abc")));
  CHECK(caret.y == doctest::Approx(40 + style::kFieldPaddingY));
  CHECK(caret.width == style::kCaretWidth);
  CHECK(caret.height == doctest::Approx(LineHeight()));
}

TEST_CASE("Typing scrolls a field that is out of view back") {
  const Signal<std::string> value{std::string()};
  TestWindow window(Scroll(Column({}, TextField({.value = value}), Probed(10, 400).element)));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 50, FieldHeight() / 2);
  const auto scroll_away = [&window] {
    window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 200}});
    window.Paint();
    CHECK(window.host.text_input->GetCaretRect().y < 0);
  };
  scroll_away();
  // What the app sets does not scroll.
  value.set("a");
  window.Paint();
  CHECK(window.host.text_input->GetCaretRect().y < 0);
  window.root.OnTextInput({.commit = "b"});
  window.Paint();
  CHECK(window.host.text_input->GetCaretRect().y == doctest::Approx(style::kFieldPaddingY));
  // The field was painted, so this is no answer to the edit, and can be undone on its own.
  value.set("");
  Down(window, Key::kZ, {.control = true});
  CHECK(value.Peek() == "ab");
}

TEST_CASE("The line stays where it is, whatever the field holds") {
  const Signal<std::string> value{std::string()};
  FieldWindow field({.value = value, .placeholder = "Name"});
  Frame frame = field.window.Paint();
  CHECK(Runs(frame).at(0).color == kLightTheme.placeholder);
  const float baseline = Runs(frame)[0].origin.y;
  const float border = Filled(frame, kLightTheme.field).at(0).height;
  // Rounded to whole pixels.
  CHECK(border == doctest::Approx(FieldHeight()).epsilon(0.02));
  value.set("Name");
  frame = field.window.Paint();
  CHECK(Runs(frame).at(0).color == kLightTheme.text);
  CHECK(Runs(frame)[0].origin.y == baseline);
  value.set("a 😀 漢");
  frame = field.window.Paint();
  for (const GlyphRun& run : Runs(frame)) {
    CHECK(run.origin.y == doctest::Approx(baseline));
  }
  CHECK(Filled(frame, kLightTheme.field).at(0).height == border);
}

TEST_CASE("The caret never disappears") {
  FieldWindow field({.value = Signal<std::string>("abc")});
  field.Focus();
  for (const float scale : {0.75F, 1.0F, 1.25F, 1.5F}) {
    for (int i = 0; i < 4; ++i) {
      const std::vector<Rect> carets = Carets(field.window.Paint(200, 100, scale));
      REQUIRE(carets.size() == 1);
      CHECK(carets[0].width * scale >= doctest::Approx(1));
      field.Key(Key::kLeft);
    }
    field.Key(Key::kEnd);
  }
}

TEST_CASE("Events that change nothing ask for no frame") {
  FieldWindow field({.value = Signal<std::string>("ab")});
  field.Focus();
  field.window.Paint();
  field.window.host.invalidations = 0;
  field.window.host.changes.clear();
  field.Key(Key::kRight);
  field.Key(Key::kEnd);
  field.Key(Key::kDelete);
  field.Ctrl(Key::kZ);
  field.Ctrl(Key::kC);
  field.window.root.OnTextInput({});
  field.window.root.OnTextInputLost();
  field.window.root.OnPaste("");
  field.window.root.OnFocusChange(true);
  Send(field.window, PointerAction::kMove, 30, 10);
  field.Click(190);
  CHECK(field.window.host.invalidations == 0);
  CHECK(field.window.host.changes.empty());
}

TEST_CASE("A field without a window or a font does not crash") {
  Element element = TextField({.value = Signal<std::string>("ab")});
  const std::unique_ptr<Widget> widget = std::move(element).Take();
  CHECK(widget->text_input()->GetCaretRect().width == 0);

  FieldWindow field({.value = Signal<std::string>("ab")}, true);
  CHECK(field.window.host.errors == std::vector<std::string>{"no fonts"});
  field.window.root.OnKey({.key = Key::kTab});
  field.Key(Key::kEnd);
  field.Type("c");
  CHECK(field.client().text() == "abc");
  CHECK(field.client().GetCaretRect().x == doctest::Approx(kLeft));
  CHECK(Glyphs(field.window.Paint()) == 0);
}

// A field and the menu it opens.
struct MenuField : FieldWindow {
  using FieldWindow::FieldWindow;

  void RightClick(float x) {
    window.root.OnPointer({.action = PointerAction::kPress,
                           .position = {.x = x, .y = FieldHeight() / 2},
                           .button = PointerButton::kSecondary});
  }
  // Shows the popup that was asked for last, which takes the focus of the window.
  TestWindow& Shown() {
    REQUIRE_FALSE(window.host.popups.empty());
    popup.emplace(std::move(window.host.popups.back().content));
    popup->root.set_popup();
    popup->root.OnFocusChange(true);
    window.root.OnFocusChange(false);
    return *popup;
  }
  // Which of the items can be chosen.
  std::vector<bool> Enabled() {
    const Size size = window.host.popups.back().size;
    std::vector<bool> enabled;
    for (const GlyphRun& run : Runs(popup->Paint(size.width, size.height))) {
      enabled.push_back(run.color == kLightTheme.text);
    }
    return enabled;
  }
  // Chooses the item that these keys lead to in the open menu, and gives the window its focus back.
  void Choose(const std::vector<mimikit::Key>& keys) {
    for (const mimikit::Key key : keys) {
      Down(*popup, key);
    }
    Down(*popup, mimikit::Key::kEnter);
    window.root.OnFocusChange(true);
  }

  std::optional<TestWindow> popup;
};

TEST_CASE("The menu of a field has what can be done now") {
  MenuField field({.value = Signal<std::string>{std::string("abc")}});
  field.RightClick(190);
  field.Shown();
  // Undo, Redo, Cut, Copy, Paste, Select all.
  CHECK(field.Enabled() == std::vector{false, false, false, false, true, true});
  field.Choose({Key::kEnd});
  CHECK(field.selection() == TextSelection{.cursor = 3, .anchor = 0});
  field.Type("x");
  field.Key(Key::kMenu);
  field.Shown();
  CHECK(field.Enabled() == std::vector{true, false, false, false, true, true});
  field.Choose({Key::kHome});
  CHECK(field.client().text() == "abc");
  field.Key(Key::kF10, {.shift = true});
  field.Shown();
  CHECK(field.Enabled() == std::vector{false, true, true, true, true, false});
  field.Choose({Key::kHome});
  CHECK(field.client().text() == "x");
}

TEST_CASE("The menu of a field cuts and copies") {
  const Signal<std::string> value{std::string("abc")};
  MenuField field({.value = value});
  field.Focus();
  field.Ctrl(Key::kA);
  field.Key(Key::kMenu);
  field.Shown();
  SUBCASE("Cut") {
    field.Choose({Key::kDown});
    CHECK(value.Peek().empty());
    CHECK(field.window.host.clipboard == "abc");
  }
  SUBCASE("Copy") {
    field.Choose({Key::kDown, Key::kDown});
    CHECK(value.Peek() == "abc");
    CHECK(field.window.host.clipboard == "abc");
  }
}

TEST_CASE("A password field can neither cut nor copy from its menu") {
  MenuField field({.value = Signal<std::string>{std::string("abc")}, .password = true});
  field.Focus();
  field.Ctrl(Key::kA);
  field.Key(Key::kMenu);
  field.Shown();
  // Undo, Redo, Paste, Select all.
  CHECK(field.Enabled() == std::vector{false, false, true, false});
}

TEST_CASE("A secondary press moves the caret unless it is on the selection, which stays painted") {
  MenuField field({.value = Signal<std::string>{std::string("abcdef")}});
  field.Click(kLeft);
  field.Key(Key::kRight, {.shift = true});
  field.Key(Key::kRight, {.shift = true});
  field.RightClick(kLeft + Width("a"));
  field.Shown();
  CHECK(Filled(field.window.Paint(), kLightTheme.selection).size() == 1);
  CHECK(Carets(field.window.Paint()).empty());
  Down(*field.popup, Key::kEscape);
  field.window.root.OnFocusChange(true);
  CHECK(field.selection() == TextSelection{.cursor = 2, .anchor = 0});
  field.window.root.OnFocusChange(false);
  CHECK(Filled(field.window.Paint(), kLightTheme.selection).empty());
  field.window.root.OnFocusChange(true);
  field.RightClick(kLeft + Width("abcd"));
  field.Shown();
  Down(*field.popup, Key::kEscape);
  CHECK(field.selection() == TextSelection{.cursor = 4, .anchor = 4});
}

TEST_CASE("Opening the menu ends a composition, and the next one starts afresh") {
  const Signal<std::string> value{std::string()};
  MenuField field({.value = value});
  field.Focus();
  field.Compose("cha", TextRange{.begin = 3, .end = 3});
  field.window.host.changes.clear();
  SUBCASE("by the pointer") { field.RightClick(190); }
  SUBCASE("by the key") { field.Key(Key::kMenu); }
  // Told at once, with the cause that resets the input method.
  CHECK(field.window.host.changes == std::vector{TextChangeCause::kOther});
  CHECK(value.Peek() == "cha");
  field.Shown();
  Down(*field.popup, Key::kEscape);
  field.window.root.OnFocusChange(true);
  field.Type(" ");
  field.Compose("ban", TextRange{.begin = 3, .end = 3});
  field.window.root.OnTextInput({.commit = "bạn"});
  CHECK(value.Peek() == "cha bạn");
}

TEST_CASE("Input methods have no field while its menu is open") {
  const Signal<std::string> value{std::string("ab")};
  MenuField field({.value = value});
  field.Focus();
  REQUIRE(field.window.host.text_input != nullptr);
  field.Key(Key::kMenu);
  // Some compositors leave the keyboard and the input method with the window.
  CHECK(field.window.host.text_input == nullptr);
  field.window.host.changes.clear();
  value.set("abc");
  CHECK(field.window.host.changes.empty());
  field.Shown();
  SUBCASE("until a choice") {
    for (const Key key : {Key::kDown, Key::kEnter}) {
      Down(*field.popup, key);
    }
  }
  SUBCASE("until it is closed by a key") { Down(*field.popup, Key::kEscape); }
  SUBCASE("until the window system closes it") { field.window.root.OnPopupClosed(); }
  REQUIRE(field.window.host.text_input != nullptr);
  CHECK(field.window.host.text_input->text() == "abc");
}

TEST_CASE("Paste from the menu asks for the clipboard, and the answer goes into the field") {
  const Signal<std::string> value{std::string("ab")};
  MenuField field({.value = value});
  field.Focus();
  field.Key(Key::kMenu);
  field.Shown();
  for (const Key key : {Key::kDown, Key::kEnter}) {
    Down(*field.popup, key);
  }
  CHECK(field.window.host.paste_requests == 1);
  field.window.host.changes.clear();
  // Before the focus is back.
  field.window.root.OnPaste("cd");
  CHECK(value.Peek() == "abcd");
  CHECK(field.window.host.changes == std::vector{TextChangeCause::kOther});
  field.window.root.OnFocusChange(true);
  field.Type("e");
  CHECK(value.Peek() == "abcde");
}

TEST_CASE("A disabled field has no menu, and one that is disabled closes it") {
  const Signal<bool> disabled{false};
  const Signal<std::string> value{std::string("abc")};
  int outer = 0;
  TestWindow window(
    ContextMenu(Column({}, TextField({.value = value, .disabled = disabled})), [&outer] {
      ++outer;
      return std::vector<MenuItem>{{.label = "outer"}};
    }));
  window.root.OnFocusChange(true);
  window.Paint();
  const auto right_click = [&window] {
    Send(window, PointerAction::kPress, 190, 10, PointerButton::kSecondary);
  };
  right_click();
  CHECK(outer == 0);
  REQUIRE(window.host.popups.size() == 1);
  TestWindow popup(std::move(window.host.popups.back().content));
  popup.root.set_popup();
  disabled.set(true);
  CHECK(window.host.popups_closed == 1);
  // Select all.
  Down(popup, Key::kEnd);
  Down(popup, Key::kEnter);
  right_click();
  CHECK(outer == 1);
}

TEST_CASE("The labels of the menu of a field can be changed") {
  MenuField field(TextFieldOptions{});
  const Size english = [&] {
    field.RightClick(5);
    return field.window.host.popups.back().size;
  }();
  field.window.root.OnPopupClosed();
  field.window.root.set_text_menu({.undo = std::string(60, 'm')});
  field.RightClick(5);
  CHECK(english.width < style::kMenuMaxWidth);
  CHECK(field.window.host.popups.back().size.width == style::kMenuMaxWidth);
}

TEST_CASE("A field without a frame is its line of text, with no padding") {
  FieldWindow field({.value = Signal<std::string>("abc"), .frame = FieldFrame::kNone});
  field.window.root.OnKey({.key = Key::kTab});
  const Frame frame = field.window.Paint();
  // Only the selection and the caret: no background, border or ring.
  CHECK(Filled(frame, kLightTheme.field).empty());
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item)) {
      CHECK(rect->border_width == 0);
    }
  }
  CHECK(Runs(frame).at(0).origin.x == 0);
  CHECK(Carets(frame).size() == 1);
  field.Key(Key::kHome);
  CHECK(field.client().GetCaretRect() ==
        Rect{.x = 0, .y = 0, .width = style::kCaretWidth, .height = LineHeight()});
  // The widget below starts where the line ends.
  field.window.root.OnPointer({.action = PointerAction::kPress,
                               .position = {.x = 1, .y = LineHeight() - 1},
                               .button = PointerButton::kPrimary,
                               .clicks = 1});
  CHECK(field.window.host.text_input != nullptr);
  Release(field.window, 1, LineHeight() - 1);
  field.log.clear();
  Press(field.window, 1, LineHeight() + 1);
  CHECK(field.window.host.text_input == nullptr);
}

TEST_CASE("The icon and the hint of a field without a frame reach its edges") {
  FieldWindow field(
    {.icon = ImageSource::Bytes("<svg/>"), .hint = "/", .frame = FieldFrame::kNone});
  const Frame frame = field.window.Paint();
  float right = 0;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item); rect && rect->border_width > 0) {
      right = rect->rect.x + rect->rect.width;
    }
  }
  CHECK(right == 200);
  field.Click(1);
  CHECK(field.client().GetCaretRect().x == doctest::Approx(style::kIconSize + style::kIconGap));
}

TEST_CASE("an icon moves the text, the caret and what a click hits to the right") {
  constexpr float kMoved = kLeft + style::kIconSize + style::kIconGap;
  const Signal<std::string> value{std::string("nguyễn")};
  FieldWindow f({.value = value, .icon = ImageSource::Bytes("<svg/>")});
  f.Click(kMoved);
  CHECK(f.selection().cursor == 0);
  // Where the input method puts its popup.
  CHECK(f.client().GetCaretRect().x == doctest::Approx(kMoved));
  f.Click(kMoved + Width("ngu") + 1);
  CHECK(f.selection().cursor == 3);
  CHECK(f.client().GetCaretRect().x == doctest::Approx(kMoved + Width("ngu")));
  CHECK(Runs(f.window.Paint()).at(0).origin.x == doctest::Approx(kMoved));
  // On the icon, which is part of the field.
  f.Click(kLeft + 2);
  CHECK(f.selection().cursor == 0);
  Send(f.window, PointerAction::kMove, kLeft + 2, FieldHeight() / 2);
  CHECK(f.window.host.cursors.back() == CursorShape::kText);
}

TEST_CASE("a long text stays inside the field after an icon") {
  const Signal<std::string> value{std::string(100, 'm')};
  FieldWindow f({.value = value, .icon = ImageSource::Bytes("<svg/>")});
  f.Focus();
  f.Key(Key::kEnd);
  f.window.Paint();
  const Rect caret = f.client().GetCaretRect();
  CHECK(caret.x + caret.width <= 200 - style::kFieldPaddingX + 0.01F);
  f.Key(Key::kHome);
  f.window.Paint();
  CHECK(f.client().GetCaretRect().x == doctest::Approx(kLeft + style::kIconSize + style::kIconGap));
}

TEST_CASE("a hint is shown at the right while the field is empty and has no focus") {
  const Signal<std::string> value{std::string()};
  FieldWindow f({.value = value, .placeholder = "Search", .hint = "/"});
  const auto runs = [&f] { return Runs(f.window.Paint()); };
  REQUIRE(runs().size() == 2);
  CHECK(runs()[0].size == style::kFieldHintSize);
  CHECK(runs()[0].origin.x > 150);
  CHECK(runs()[0].origin.x < 200 - style::kFieldPaddingX);
  f.Focus();
  CHECK(runs().size() == 1);
  f.Key(Key::kTab);
  CHECK(runs().size() == 2);
  value.set("a");
  CHECK(runs().size() == 1);
}

TEST_CASE("the app gives a field the focus, with its text selected") {
  const FocusHandle focus;
  const Signal<std::string> value{std::string("old")};
  const Signal<bool> disabled{false};
  FieldWindow f({.value = value, .disabled = disabled, .focus = focus});
  CHECK(f.window.host.text_input == nullptr);
  focus.Focus();
  CHECK(f.selection() == TextSelection{.cursor = 3, .anchor = 0});
  f.Type("new");
  CHECK(value.Peek() == "new");
  // Again, after a click elsewhere.
  Press(f.window, 5, FieldHeight() + 5);
  CHECK(f.window.host.text_input == nullptr);
  focus.Focus();
  CHECK(f.window.host.text_input != nullptr);

  disabled.set(true);
  focus.Focus();
  CHECK(f.window.host.text_input == nullptr);
}

TEST_CASE("a field that the app focuses ends the composition in the one before") {
  const FocusHandle focus;
  const Signal<std::string> first{std::string()};
  TestWindow window(
    Column({}, TextField({.value = first}), TextField({.placeholder = "b", .focus = focus})));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 20, 5);
  const TextInputClient* const before = window.host.text_input;
  window.root.OnTextInput({.preedit = "việ", .preedit_cursor = TextRange{.begin = 5, .end = 5}});
  focus.Focus();
  CHECK(first.Peek() == "việ");
  CHECK(window.host.text_input != before);
}

TEST_CASE("the app cannot give the focus to a field behind a dialog") {
  const FocusHandle focus;
  const Signal<bool> open{false};
  TestWindow window(Column({}, TextField({.placeholder = "a", .focus = focus}),
                           Dialog({.open = open}, [] { return Button({.label = "ok"}); })));
  window.root.OnFocusChange(true);
  window.Paint();
  open.set(true);
  window.Paint();
  focus.Focus();
  CHECK(window.host.text_input == nullptr);
  open.set(false);
  focus.Focus();
  CHECK(window.host.text_input != nullptr);
}

TEST_CASE("the handler that closes a dialog can give the focus to a field behind it") {
  for (const bool field_first : {true, false}) {
    CAPTURE(field_first);
    const FocusHandle focus;
    const Signal<bool> open{false};
    const auto field = [&] { return TextField({.placeholder = "a", .focus = focus}); };
    const auto dialog = [&] {
      return Dialog({.open = open}, [open, focus] {
        return Button({.label = "ok", .on_click = [open, focus] {
                         open.set(false);
                         focus.Focus();
                       }});
      });
    };
    // Effects run in the order they were made.
    std::optional<Element> first(field_first ? field() : dialog());
    std::optional<Element> second(field_first ? dialog() : field());
    TestWindow window(
      Column({}, Button({.label = "before"}), *std::move(first), *std::move(second)));
    window.root.OnFocusChange(true);
    window.Paint();
    Down(window, Key::kTab);
    open.set(true);
    window.Paint();
    Down(window, Key::kEnter);
    CHECK_FALSE(open.Peek());
    CHECK(window.host.text_input != nullptr);

    // A request while the dialog stays open is forgotten.
    Down(window, Key::kTab, {.shift = true});
    open.set(true);
    window.Paint();
    focus.Focus();
    window.Paint();
    open.set(false);
    CHECK(window.host.text_input == nullptr);
  }
}

TEST_CASE("the handler that closes two dialogs can give the focus to a field behind both") {
  const FocusHandle focus;
  const Signal<bool> lower{false};
  const Signal<bool> upper{false};
  const auto dialog = [](const Signal<bool>& open) {
    return Dialog({.open = open}, [] { return Button({.label = "ok"}); });
  };
  // Effects run in the order they were made, so the upper dialog closes first.
  Element field = TextField({.placeholder = "a", .focus = focus});
  Element above = dialog(upper);
  Element below = dialog(lower);
  TestWindow window(Column({}, std::move(field), std::move(above), std::move(below)));
  window.root.OnFocusChange(true);
  window.Paint();
  lower.set(true);
  window.Paint();
  upper.set(true);
  window.Paint();
  {
    const Batch batch;
    lower.set(false);
    upper.set(false);
    focus.Focus();
  }
  CHECK(window.host.text_input != nullptr);
}

TEST_CASE("two clicks on either half of the last letter of a word select the word") {
  FieldWindow field({.value = Signal<std::string>("Hello a world"), .frame = FieldFrame::kNone});
  const auto pick = [&field](float x) {
    field.window.host.primary.clear();
    field.window.root.OnPointer({.action = PointerAction::kPress,
                                 .position = {.x = x, .y = LineHeight() / 2},
                                 .button = PointerButton::kPrimary,
                                 .clicks = 2});
    Release(field.window, x, LineHeight() / 2);
    return field.window.host.primary;
  };
  CHECK(pick(Width("Hell") + 1) == "Hello");
  CHECK(pick(Width("Hello") - 1) == "Hello");
  CHECK(pick(Width("Hello a") - Width("a") + 1) == "a");
  CHECK(pick(Width("Hello a") - 1) == "a");
}

TEST_CASE("a field of digits takes only those, and turns no input method on") {
  const Signal<std::string> value("7");
  FieldWindow field({.value = value, .digits_only = true});
  field.Focus();
  // Else one that types "as" as "a", a deletion and an a with an accent would take the 7.
  CHECK(field.window.host.text_input == nullptr);
  field.Type("a");
  field.Type("5");
  CHECK(value.Peek() == "75");
  field.window.root.OnPaste("1");  // Not asked for.
  field.Key(Key::kV, {.control = true});
  field.window.root.OnPaste("x 6");
  CHECK(value.Peek() == "756");
}

TEST_CASE("the Menu key opens the menu of a field at the caret, also without an input method") {
  bool digits_only = false;
  SUBCASE("of text") {}
  SUBCASE("of digits") { digits_only = true; }
  FieldWindow field({.value = Signal<std::string>("123"), .digits_only = digits_only});
  field.Focus();
  field.Key(Key::kMenu);
  REQUIRE(field.window.host.popups.size() == 1);
  CHECK(field.window.host.popups[0].anchor.x ==
        doctest::Approx(kLeft + Width("123")).epsilon(0.05));
}

TEST_CASE("an invalid field has a frame in the color of errors, with or without the focus") {
  const Signal<bool> invalid(false);
  FieldWindow field({.invalid = invalid});
  const auto framed = [&field] {
    return std::ranges::any_of(field.window.Paint().items, [](const FrameItem& item) {
      const auto* rect = std::get_if<RoundedRect>(&item);
      return rect != nullptr && rect->border_width > 0 && rect->border_color == kLightTheme.error;
    });
  };
  CHECK_FALSE(framed());
  invalid.set(true);
  CHECK(framed());
  field.Focus();
  CHECK(framed());
  invalid.set(false);
  CHECK_FALSE(framed());
}

TEST_CASE("a field with its frame on focus has only a background without it") {
  const Signal<bool> invalid(false);
  const Signal<bool> disabled(false);
  FieldWindow field({.placeholder = "Name",
                     .icon = ImageSource::Bytes("<svg/>"),
                     .invalid = invalid,
                     .disabled = disabled,
                     .frame = FieldFrame::kOnFocus});
  const auto back = [&field] {
    const Frame frame = field.window.Paint();
    const auto* rect = std::get_if<RoundedRect>(&frame.items.at(0));
    REQUIRE(rect != nullptr);
    return *rect;
  };
  const Rect place{.x = 0, .y = 0, .width = 200, .height = std::round(FieldHeight())};
  CHECK(back().rect == place);
  CHECK(back().fill == kLightTheme.bare_field);
  CHECK(back().border_width == 0);
  CHECK(Runs(field.window.Paint()).at(0).color == kLightTheme.bare_placeholder);

  // Also over the icon.
  for (const float x : {100.0F, kLeft + 2}) {
    Send(field.window, PointerAction::kMove, x, FieldHeight() / 2);
    CHECK(back().fill == kLightTheme.bare_field_hovered);
  }
  disabled.set(true);
  CHECK(back().fill == kLightTheme.bare_field);
  disabled.set(false);
  Send(field.window, PointerAction::kLeave, 0, 0);
  CHECK(back().fill == kLightTheme.bare_field);

  invalid.set(true);
  CHECK(back().fill == kLightTheme.bare_field);
  CHECK(back().border_width == style::kFieldBorderWidth);
  CHECK(back().border_color == kLightTheme.error);
  invalid.set(false);

  field.Focus();
  CHECK(back().rect == place);
  CHECK(back().fill == kLightTheme.field);
  CHECK(back().border_width == style::kRingWidth);
  CHECK(back().border_color == kLightTheme.ring);
  CHECK(Runs(field.window.Paint()).at(0).color == kLightTheme.placeholder);
  field.Key(Key::kTab);
  CHECK(back().border_width == 0);
}

TEST_CASE("a field with its frame on focus keeps it under its menu, but not without the window") {
  MenuField field({.frame = FieldFrame::kOnFocus});
  const auto bare = [&field] {
    const Frame frame = field.window.Paint();
    return Filled(frame, kLightTheme.field).empty();
  };
  field.RightClick(5);
  field.Shown();
  CHECK_FALSE(bare());
  field.window.root.OnPopupClosed();
  field.window.root.OnFocusChange(true);
  CHECK_FALSE(bare());
  field.window.root.OnFocusChange(false);
  CHECK(bare());
}

TEST_CASE("only a field without its frame is painted again for the pointer") {
  const auto repaints = [](FieldFrame frame, bool focus) {
    FieldWindow field({.frame = frame});
    if (focus) {
      field.Focus();
      Send(field.window, PointerAction::kLeave, 0, 0);
    }
    field.window.Paint();
    field.window.host.invalidations = 0;
    Send(field.window, PointerAction::kMove, 100, FieldHeight() / 2);
    return field.window.host.invalidations > 0;
  };
  CHECK(repaints(FieldFrame::kOnFocus, false));
  CHECK_FALSE(repaints(FieldFrame::kOnFocus, true));
  CHECK_FALSE(repaints(FieldFrame::kAlways, false));
  CHECK_FALSE(repaints(FieldFrame::kNone, false));
}

TEST_CASE("the pointer that leaves a focused field is not over it once the focus goes") {
  FieldWindow field({.frame = FieldFrame::kOnFocus});
  field.Focus();
  Send(field.window, PointerAction::kLeave, 0, 0);
  field.Key(Key::kTab);
  CHECK(Filled(field.window.Paint(), kLightTheme.bare_field).size() == 1);
}

TEST_CASE("the handler that makes a field appear can give it the focus") {
  const FocusHandle focus;
  const Signal<bool> shown(false);
  const auto build = [focus] {
    return Column({}, TextField({.placeholder = "first"}),
                  TextField({.value = Signal<std::string>("new"), .focus = focus}));
  };
  Element content = Text("");
  SUBCASE("in a part of the window") { content = If(shown, build); }
  SUBCASE("in a dialog, instead of its first field") { content = Dialog({.open = shown}, build); }
  SUBCASE("in a list, which only makes it when it is laid out") {
    content = ListView([shown] { return shown.get() ? std::vector{1} : std::vector<int>{}; },
                       std::identity(), [build](const Signal<int>& /*item*/) { return build(); });
  }
  TestWindow window(std::move(content));
  window.root.OnFocusChange(true);
  window.Paint();
  const auto show = [&] {
    const Batch batch;
    focus.Focus();
    shown.set(true);
  };
  show();
  window.Paint();
  REQUIRE(window.host.text_input != nullptr);
  CHECK(window.host.text_input->text() == "new");

  // One that comes back on its own does not take it again.
  shown.set(false);
  window.Paint();
  shown.set(true);
  window.Paint();
  CHECK((window.host.text_input == nullptr || window.host.text_input->text() != "new"));
}

TEST_CASE("a field can have the focus from the start") {
  const FocusHandle focus;
  focus.Focus();
  const FieldWindow f({.value = Signal<std::string>("a"), .focus = focus});
  CHECK(f.selection() == TextSelection{.cursor = 1, .anchor = 0});
}

TEST_CASE("a field that appears after the next press does not take the focus") {
  const FocusHandle focus;
  const Signal<bool> shown(false);
  TestWindow window(If(shown, [focus] { return TextField({.focus = focus}); }));
  window.root.OnFocusChange(true);
  window.Paint();
  focus.Focus();
  SUBCASE("of a key") { Down(window, Key::kA, {.control = true}); }
  SUBCASE("of keys that an input method took") { window.root.OnTextInput({.preedit = "a"}); }
  SUBCASE("of a button") { Press(window, 5, 5); }
  shown.set(true);
  window.Paint();
  CHECK(window.host.text_input == nullptr);
}

TEST_CASE("a new field does not take the focus from what got it before it was shown") {
  const FocusHandle old;
  const FocusHandle added;
  const Signal<bool> shown(false);
  TestWindow window(
    Column({}, TextField({.value = Signal<std::string>("old"), .focus = old}), If(shown, [added] {
             return TextField({.value = Signal<std::string>("new"), .focus = added});
           })));
  window.root.OnFocusChange(true);
  window.Paint();
  {
    const Batch batch;
    added.Focus();
    shown.set(true);
  }
  SUBCASE("by the app") { old.Focus(); }
  SUBCASE("by a press") { Press(window, 20, 5); }
  window.Paint();
  REQUIRE(window.host.text_input != nullptr);
  CHECK(window.host.text_input->text() == "old");
}

TEST_CASE("a view narrower than the field in it follows the caret") {
  TestWindow window(
    Scroll(Column({}, Box({.width = 600}, TextField({.value = Signal<std::string>("")}))),
           {.horizontal = true}));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  window.Paint();
  REQUIRE(window.host.text_input != nullptr);
  for (int i = 0; i < 40; ++i) {
    window.root.OnKey({.key = Key::kUnknown, .text = "m"});
    window.Paint();
    const Rect caret = window.host.text_input->GetCaretRect();
    CHECK(caret.x >= 0);
    CHECK(caret.x + caret.width <= 200);
  }
}

// A field with a list of names below it, as for the receivers of a mail: Down and Up go through the
// list, and Tab and Enter take the marked name in place of the word at the caret.
struct Suggesting {
  static constexpr const char* kName = "Hoàng <h@example.org>, ";

  Suggesting()
      : f({.value = value,
           .on_submit = [this] { log.emplace_back("submit"); },
           .shortcuts =
             {{.keys = {.key = "Down"},
               .on_press = [this] { log.emplace_back("down"); },
               .disabled = no_list,
               .repeats = true},
              {.keys = {.key = "Tab"}, .on_press = [this] { Accept(); }, .disabled = no_list},
              {.keys = {.key = "Enter"}, .on_press = [this] { Accept(); }, .disabled = no_list}},
           .selection = selection,
           .focus = focus}) {
    f.Focus();
  }

  void Accept() {
    log.emplace_back("accept");
    const std::string text = value.Peek();
    const size_t caret = selection.Peek().cursor;
    const size_t space = text.rfind(' ', caret == 0 ? 0 : caret - 1);
    const size_t begin = space == std::string::npos ? 0 : space + 1;
    value.set(text.substr(0, begin) + kName + text.substr(caret));
    const size_t after = begin + std::string(kName).size();
    selection.set({.cursor = after, .anchor = after});
    no_list.set(true);
  }

  Log log;
  Signal<std::string> value{std::string()};
  Signal<TextSelection> selection{TextSelection{}};
  Signal<bool> no_list{false};
  FocusHandle focus;
  FieldWindow f;
};

TEST_CASE("the app knows the caret and the selection, and sets them") {
  const Signal<std::string> value{std::string("một hai")};
  const Signal<TextSelection> selection{TextSelection{.cursor = 2, .anchor = 2}};
  int told = 0;
  FieldWindow f({.value = value, .selection = selection});
  const Effect effect([&] {
    const auto [cursor, anchor] = selection.get();
    // Never one without the other.
    CHECK(std::max(cursor, anchor) <= value.get().size());
    ++told;
  });
  f.Focus();
  CHECK(selection.Peek() == TextSelection{.cursor = 9, .anchor = 9});
  f.Key(Key::kLeft, {.shift = true});
  CHECK(selection.Peek() == TextSelection{.cursor = 8, .anchor = 9});
  f.Type("ă");
  CHECK(value.Peek() == "một haă");
  CHECK(selection.Peek() == TextSelection{.cursor = 10, .anchor = 10});
  CHECK(told == 4);

  selection.set({.cursor = 0, .anchor = 5});
  CHECK(f.selection() == TextSelection{.cursor = 0, .anchor = 5});
  f.Type("x");
  CHECK(value.Peek() == "x haă");
  selection.set({.cursor = 99, .anchor = 4});  // Past the end, and inside of a letter.
  CHECK(selection.Peek() == TextSelection{.cursor = 6, .anchor = 4});
  value.set("");
  CHECK(selection.Peek() == TextSelection{});
  value.set("abc");
  CHECK(selection.Peek() == TextSelection{});
  f.Type("x");
  CHECK(value.Peek() == "xabc");
}

TEST_CASE("a field starts with the selection of the app") {
  const Signal<TextSelection> selection{TextSelection{.cursor = 1, .anchor = 1}};
  FieldWindow f({.value = Signal<std::string>("abc"), .selection = selection});
  f.window.root.OnFocusChange(true);
  CHECK(selection.Peek() == TextSelection{.cursor = 1, .anchor = 1});
}

TEST_CASE("the caret may move with an answer to an edit, which one undo takes back") {
  const Signal<std::string> value{std::string()};
  const Signal<TextSelection> selection{TextSelection{}};
  FieldWindow f({.value = value, .selection = selection});
  // Puts the caret into brackets.
  const Effect effect([&] {
    if (value.get() == "(") {
      value.set("()");
      selection.set({.cursor = 1, .anchor = 1});
    }
  });
  f.Focus();
  f.Type("(");
  CHECK(value.Peek() == "()");
  CHECK(f.selection() == TextSelection{.cursor = 1, .anchor = 1});
  f.Type("a");
  CHECK(value.Peek() == "(a)");
  f.Ctrl(Key::kZ);
  f.Ctrl(Key::kZ);
  CHECK(value.Peek().empty());
}

TEST_CASE("the keys of a field come before its own, unless they are disabled") {
  Suggesting s;
  s.f.Type("ho");
  s.f.Key(Key::kDown);
  s.f.window.root.OnKey({.key = Key::kDown, .repeated = true});
  s.f.Key(Key::kTab);
  s.f.window.root.OnKey({.key = Key::kTab, .repeated = true});  // Does not move the focus.
  CHECK(s.log == Log{"down", "down", "accept"});
  CHECK(s.value.Peek() == Suggesting::kName);
  CHECK(s.f.selection().cursor == s.value.Peek().size());
  CHECK(s.f.log.empty());
  s.log.clear();
  s.f.Key(Key::kEnter);
  CHECK(s.log == Log{"submit"});
  s.f.Key(Key::kTab);
  CHECK(s.f.log == Log{"other ring"});
}

TEST_CASE("the keys of a field are left to an input method that composes") {
  Suggesting s;
  s.f.Compose("hoa", TextRange{.begin = 3, .end = 3});
  s.f.Key(Key::kDown);
  CHECK(s.log.empty());
  s.f.window.root.OnTextInput({.commit = "hoà"});
  s.f.Key(Key::kDown);
  s.f.Key(Key::kEnter);
  CHECK(s.log == Log{"down", "accept"});
  CHECK(s.value.Peek() == Suggesting::kName);
}

// The events of fcitx5 for "hoaf" in the Telex layout with surrounding text and no preedit: each
// letter is committed, and what the tone changes is deleted first.
TEST_CASE("an input method that corrects what it committed goes on after a name was taken") {
  Suggesting s;
  const auto type_hoaf = [&s] {
    for (const char* letter : {"h", "o", "a"}) {
      s.f.window.root.OnTextInput({.commit = letter});
    }
    s.f.window.root.OnTextInput({.delete_before = 1, .commit = "à"});
  };
  type_hoaf();
  CHECK(s.value.Peek() == "hoà");
  CHECK(s.selection.Peek() == TextSelection{.cursor = 4, .anchor = 4});
  s.f.window.host.changes.clear();
  s.f.Key(Key::kTab);
  // The input method hears of the new text and caret before its next event, as from the app.
  CHECK(s.f.window.host.changes == std::vector<TextChangeCause>{TextChangeCause::kOther});
  CHECK(s.f.client().text() == Suggesting::kName);
  CHECK(s.f.selection().cursor == std::string(Suggesting::kName).size());
  type_hoaf();
  CHECK(s.value.Peek() == std::string(Suggesting::kName) + "hoà");
  CHECK(s.selection.Peek().cursor == s.value.Peek().size());
}

TEST_CASE("a selection that the app sets ends a composition where the user sees it") {
  Suggesting s;
  s.f.Type("ab");
  s.f.Compose("việ", TextRange{.begin = 5, .end = 5});
  CHECK(s.selection.Peek() == TextSelection{.cursor = 2, .anchor = 2});
  s.selection.set({.cursor = 1, .anchor = 1});
  CHECK(s.value.Peek() == "abviệ");
  CHECK(s.selection.Peek() == TextSelection{.cursor = 1, .anchor = 1});
  CHECK(Underlines(s.f.window.Paint()).empty());
}

TEST_CASE("the app may change what is pasted") {
  const Signal<std::string> value{std::string()};
  std::string pasted;
  FieldWindow f({.value = value, .on_paste = [&pasted](const std::string& text) {
                   pasted = text;
                   return text == "drop" ? "" : "<" + text + ">";
                 }});
  f.Focus();
  f.Ctrl(Key::kV);
  f.window.root.OnPaste("a\nb");
  CHECK(pasted == "a\nb");
  CHECK(value.Peek() == "<a b>");
  f.Ctrl(Key::kA);
  f.Ctrl(Key::kV);
  f.window.root.OnPaste("drop");
  CHECK(value.Peek() == "<a b>");
}

// The answer to Ctrl+V may come after the next letters.
TEST_CASE("the app sees what was composed when it is asked about what is pasted") {
  const Signal<std::string> value{std::string()};
  std::string seen;
  FieldWindow f({.value = value, .on_paste = [&seen, value](const std::string& text) {
                   seen = value.Peek();
                   value.set(seen + "[" + text + "]");
                   return std::string();
                 }});
  f.Focus();
  f.Ctrl(Key::kV);
  f.Compose("vi\u1ec7t", TextRange{.begin = 6, .end = 6});
  f.window.root.OnPaste("x");
  CHECK(seen == "vi\u1ec7t");
  CHECK(value.Peek() == "vi\u1ec7t[x]");
}

TEST_CASE("a handle tells whether its field has the focus of the window") {
  const FocusHandle focus;
  const Signal<bool> disabled{false};
  FieldWindow f({.disabled = disabled, .focus = focus});
  CHECK_FALSE(focus.focused());
  SUBCASE("another widget takes it") {
    f.Focus();
    CHECK(focus.focused());
    f.Key(Key::kTab);
  }
  SUBCASE("the window loses it") {
    focus.Focus();
    CHECK(focus.focused());
    f.window.root.OnFocusChange(false);
  }
  SUBCASE("it is disabled") {
    f.Focus();
    disabled.set(true);
  }
  CHECK_FALSE(focus.focused());
}

TEST_CASE("the font of a field sets its height and its letters") {
  const Signal<std::string> value{std::string()};
  const auto height = [&value](float size) {
    TestWindow window(Column({}, TextField({.value = value, .placeholder = "abc", .size = size})));
    return Filled(window.Paint(), kLightTheme.field).at(0).height;
  };
  CHECK(height(style::kTextSize) == doctest::Approx(FieldHeight()).epsilon(0.02));
  CHECK(height(28) > FieldHeight() + 10);
  value.set("abc");
  TestWindow field(TextField({.value = value, .size = 20, .weight = 700, .family = "monospace"}));
  TestWindow area(TextArea({.value = value, .size = 20, .weight = 700, .family = "monospace"}));
  TestWindow text(Text("abc", {.size = 20, .weight = 700, .family = "monospace"}));
  const std::vector<GlyphRun> expected = Runs(text.Paint());
  for (TestWindow* window : {&field, &area}) {
    const std::vector<GlyphRun> runs = Runs(window->Paint());
    REQUIRE(runs.size() == 1);
    CHECK(runs[0].font == expected.at(0).font);
    CHECK(runs[0].size == expected[0].size);
  }
}

TEST_CASE("redo brings back the caret of what the app completed") {
  const Signal<std::string> value{std::string("a, bob")};
  const Signal<TextSelection> selection{TextSelection{.cursor = 1, .anchor = 1}};
  FieldWindow f({.value = value, .selection = selection});
  f.Click(kLeft + Width("a"));
  REQUIRE(selection.Peek().cursor == 1);
  {
    const Batch batch;
    value.set("anna, bob");
    selection.set({.cursor = 4, .anchor = 4});
  }
  CHECK(f.selection().cursor == 4);
  f.Ctrl(Key::kZ);
  CHECK(selection.Peek().cursor == 1);
  f.Ctrl(Key::kY);
  CHECK(value.Peek() == "anna, bob");
  CHECK(selection.Peek().cursor == 4);
}

}  // namespace
}  // namespace mimikit
