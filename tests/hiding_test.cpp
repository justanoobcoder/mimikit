// Show and FirstThatFits, which keep what they do not show.

#include <string>
#include <utility>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

TEST_CASE("a hidden Show leaves no gap, and shows the same child again") {
  const Signal<bool> shown{true};
  Probed first(50, 10);
  Probed second(50, 10);
  const Probe* const kept = first.probe;
  TestWindow window(
    Column({.gap = 5}, Show(shown, std::move(first.element)), std::move(second.element)));
  window.Paint();
  CHECK(second.probe->bounds().y == 15);
  shown.set(false);
  window.Paint();
  CHECK(second.probe->bounds().y == 0);
  CHECK(kept->parent() == nullptr);
  shown.set(true);
  window.Paint();
  CHECK(second.probe->bounds().y == 15);
  CHECK(kept->bounds() == Rect{0, 0, 200, 10});
}

TEST_CASE("a child of Show grows as one of the Column") {
  Probed child(50, 10);
  TestWindow window(Column({}, Show(true, Grow(std::move(child.element)))));
  window.Paint();
  CHECK(child.probe->bounds().height == 100);
}

TEST_CASE("a Show that starts hidden follows its signals meanwhile") {
  const Signal<bool> shown{false};
  const Signal<std::string> text{"a"};
  TestWindow window(Column({}, Show(shown, Text(text))));
  CHECK(Runs(window.Paint()).empty());
  text.set("abc");
  shown.set(true);
  const auto runs = Runs(window.Paint());
  REQUIRE(runs.size() == 1);
  CHECK(runs[0].glyphs.size() == 3);
}

TEST_CASE("a hidden field gets no keys, and has its text and caret when it is back") {
  const Signal<bool> shown{true};
  const Signal<std::string> value{"abc"};
  const FocusHandle focus;
  TestWindow window(Column({}, Show(shown, TextArea({.value = value, .focus = focus}))));
  window.root.OnFocusChange(true);
  window.Paint();
  focus.Focus();
  window.Paint();
  Down(window, Key::kEnd);
  Down(window, Key::kLeft);
  shown.set(false);
  window.Paint();
  CHECK(!focus.focused());
  Down(window, Key::kBackspace);
  CHECK(value.Peek() == "abc");
  shown.set(true);
  focus.Focus();
  window.Paint();
  Down(window, Key::kBackspace);
  CHECK(value.Peek() == "ac");
}

TEST_CASE("a dialog closes with the Show it is in, and opens again with it") {
  const Signal<bool> shown{true};
  int clicks = 0;
  TestWindow window(
    Column({}, Button({.label = "a", .on_click = [&clicks] { ++clicks; }}),
           Show(shown, Dialog({.open = Signal<bool>(true)}, [] { return Text("dialog"); }))));
  const auto click = [&window] {
    window.Paint();
    Press(window, 5, 5);
    Release(window, 5, 5);
  };
  click();
  CHECK(clicks == 0);
  shown.set(false);
  click();
  CHECK(clicks == 1);
  shown.set(true);
  click();
  CHECK(clicks == 1);
}

TEST_CASE("FirstThatFits shows the widest child that has room") {
  Probed wide(150, 10);
  Probed middle(100, 20);
  Probed narrow(50, 30);
  TestWindow window(Column({}, FirstThatFits(std::move(wide.element), std::move(middle.element),
                                             std::move(narrow.element))));
  const auto shown = [&] {
    return std::string(wide.probe->parent() != nullptr ? "wide " : "") +
           (middle.probe->parent() != nullptr ? "middle " : "") +
           (narrow.probe->parent() != nullptr ? "narrow " : "");
  };
  window.Paint(200);
  CHECK(shown() == "wide ");
  CHECK(wide.probe->bounds() == Rect{0, 0, 200, 10});
  window.Paint(150);
  CHECK(shown() == "wide ");
  window.Paint(149);
  CHECK(shown() == "middle ");
  CHECK(middle.probe->bounds() == Rect{0, 0, 149, 20});
  // Narrower than all of them.
  window.Paint(20);
  CHECK(shown() == "narrow ");
  window.Paint(200);
  CHECK(shown() == "wide ");
}

TEST_CASE("FirstThatFits notices when a child that it does not show changes") {
  const Signal<std::string> label{"a long label that has no room"};
  Probed narrow(10, 10);
  TestWindow window(Column({}, FirstThatFits(Text(label), std::move(narrow.element))));
  window.Paint(100);
  CHECK(narrow.probe->parent() != nullptr);
  const int before = window.host.invalidations;
  label.set("a");
  CHECK(window.host.invalidations > before);
  window.Paint(100);
  CHECK(narrow.probe->parent() == nullptr);
  label.set("a long label that has no room");
  window.Paint(100);
  CHECK(narrow.probe->parent() != nullptr);
}

TEST_CASE("FirstThatFits in a Row gives way to its siblings") {
  Probed wide(150, 10);
  Probed narrow(50, 10);
  Probed fixed(80, 10);
  TestWindow window(Row({}, Grow(FirstThatFits(std::move(wide.element), std::move(narrow.element))),
                        std::move(fixed.element)));
  window.Paint(200);
  CHECK(narrow.probe->bounds().width == 120);
  window.Paint(240);
  CHECK(narrow.probe->parent() == nullptr);
  CHECK(wide.probe->bounds().width == 160);
}

TEST_CASE("FirstThatFits without children is empty") {
  TestWindow window(FirstThatFits());
  window.Paint();
  CHECK(window.host.errors.empty());
}

}  // namespace
}  // namespace mimikit
