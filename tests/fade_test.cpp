#include <algorithm>
#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "scene/frame.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using std::chrono_literals::operator""ms;

// The opacity of the only group in the frame, or nothing without one.
std::optional<float> Opacity(const Frame& frame) {
  std::optional<float> opacity;
  for (const FrameItem& item : frame.items) {
    if (const auto* start = std::get_if<GroupStart>(&item)) {
      CHECK_FALSE(opacity);
      opacity = start->opacity;
    }
  }
  return opacity;
}

// A button that fades over another one, which is as large.
struct Fixture {
  explicit Fixture(bool show = true)
      : shown(show),
        window(Stack({},
                     Button({.label = "below", .on_click = [this] { log.emplace_back("below"); }}),
                     Fade(shown, Button({.label = "above",
                                         .on_click = [this] { log.emplace_back("above"); },
                                         .pressed = pressed})))) {
    window.root.OnFocusChange(true);
    window.host.now += 1000ms;
    window.Paint();
  }

  void Click() {
    Send(window, PointerAction::kMove, 20, 10);
    ClickAt(window, 20, 10);
  }
  // Paints until no other frame is asked for. Returns how many frames that took.
  int Finish() {
    int frames = 0;
    while (frames < 100) {
      const int before = window.host.invalidations;
      window.host.now += 10ms;
      window.Paint();
      ++frames;
      if (window.host.invalidations == before) {
        break;
      }
    }
    return frames;
  }

  Log log;
  Signal<bool> shown;
  Signal<bool> pressed{false};
  TestWindow window;
};

TEST_CASE("a part fades out and in, and draws no frames once that is over") {
  Fixture f;
  CHECK_FALSE(Opacity(f.window.Paint()));
  CHECK(Runs(f.window.Paint()).size() == 2);
  f.shown.set(false);
  // It is as it was at first, and then less and less.
  CHECK(Runs(f.window.Paint()).size() == 2);
  float last = 1;
  for (int i = 0; i < 3; ++i) {
    f.window.host.now += 50ms;
    const Frame frame = f.window.Paint();
    const float opacity = Opacity(frame).value_or(-1);
    CHECK(opacity > 0);
    CHECK(opacity < last);
    CHECK(Runs(frame).size() == 2);
    last = opacity;
  }
  const int frames = f.Finish();
  CHECK(frames > 1);
  CHECK(frames < 6);
  CHECK(Runs(f.window.Paint()).size() == 1);
  CHECK_FALSE(Opacity(f.window.Paint()));
  CHECK(f.Finish() == 1);

  f.shown.set(true);
  f.window.Paint();
  f.window.host.now += 50ms;
  last = Opacity(f.window.Paint()).value_or(-1);
  CHECK(last > 0);
  CHECK(last < 1);
  // It turns around where it is.
  f.shown.set(false);
  CHECK(Opacity(f.window.Paint()) == last);
  f.shown.set(true);
  f.Finish();
  CHECK_FALSE(Opacity(f.window.Paint()));
  CHECK(Runs(f.window.Paint()).size() == 2);
}

TEST_CASE("a part that starts hidden or shown does not fade then") {
  Fixture f(false);
  CHECK(Runs(f.window.Paint()).size() == 1);
  CHECK(f.Finish() == 1);
  Fixture shown;
  CHECK_FALSE(Opacity(shown.window.Paint()));
}

TEST_CASE("a part appears and vanishes at once with less motion") {
  Fixture f;
  f.window.root.set_reduced_motion(true);
  f.shown.set(false);
  CHECK(Runs(f.window.Paint()).size() == 1);
  CHECK(f.Finish() == 1);
  f.shown.set(true);
  const Frame frame = f.window.Paint();
  CHECK(Runs(frame).size() == 2);
  CHECK_FALSE(Opacity(frame));
  CHECK(f.Finish() == 1);
}

TEST_CASE("what vanishes gives up the pointer, the keys and its place in the accessible tree") {
  Fixture f;
  f.Click();
  CHECK(f.log == Log{"above"});
  Down(f.window, Key::kTab);
  Down(f.window, Key::kTab);
  Down(f.window, Key::kSpace);
  f.window.host.RunTasks();
  CHECK(f.pressed.Peek());
  const auto names = [&f] {
    std::vector<std::string> all;
    for (const AccessibleNode& node : f.window.root.GetAccessibleTree().nodes) {
      if (node.role == Role::kButton) {
        all.push_back(node.name);
      }
    }
    return all;
  };
  CHECK(names() == Log{"below", "above"});
  f.shown.set(false);
  f.window.host.RunTasks();
  CHECK_FALSE(f.pressed.Peek());
  // At once, not only after it has faded.
  f.window.Paint();
  CHECK(names() == Log{"below"});
  f.window.root.OnKey({.key = Key::kSpace, .pressed = false});
  CHECK(f.log == Log{"above"});
  f.Click();
  CHECK(f.log == Log{"above", "below"});
  f.Finish();
  f.Click();
  CHECK(f.log == Log{"above", "below", "below"});
  // Tab stays on what is there.
  Down(f.window, Key::kTab);
  Down(f.window, Key::kTab);
  Down(f.window, Key::kEnter);
  CHECK(f.log.back() == "below");
  // It can be used as soon as it comes back.
  f.shown.set(true);
  f.window.Paint();
  f.Click();
  CHECK(f.log.back() == "above");
}

TEST_CASE("a hidden part keeps its place and its state") {
  const Signal<bool> shown{true};
  const Signal<std::string> value{"abc"};
  const FocusHandle focus;
  const Signal<std::string> note{"note"};
  Probed after(50, 10);
  TestWindow window(Column(
    {}, Fade(shown, Column({}, TextArea({.value = value, .focus = focus, .rows = 1}), Text(note))),
    std::move(after.element)));
  window.root.OnFocusChange(true);
  window.Paint();
  const float place = after.probe->bounds().y;
  CHECK(place > 0);
  focus.Focus();
  window.Paint();
  Down(window, Key::kEnd);
  Down(window, Key::kLeft);
  shown.set(false);
  window.host.now += 1000ms;
  window.Paint();
  CHECK(after.probe->bounds().y == place);
  CHECK_FALSE(focus.focused());
  // Also if it changes meanwhile.
  note.set("two\nlines");
  window.Paint();
  CHECK(after.probe->bounds().y > place);
  shown.set(true);
  focus.Focus();
  window.Paint();
  CHECK(focus.focused());
  Down(window, Key::kBackspace);
  CHECK(value.Peek() == "ac");
}

TEST_CASE("a part grows as its child does") {
  Probed child(50, 10);
  TestWindow window(Column({}, Fade(false, Grow(std::move(child.element)))));
  window.Paint();
  CHECK(child.probe->bounds().height == 100);
}

TEST_CASE("anything can be painted while it vanishes") {
  const Signal<bool> shown{true};
  const Signal<std::string> text{""};
  const ToastHandle toasts;
  const Signal<std::vector<int>> rows{{1, 2, 3}};
  const auto build = [&] {
    return Toaster(
      toasts, Column({}, TextField({.value = text, .placeholder = "field", .hint = "hint"}),
                     TextArea({.value = text, .placeholder = "area"}),
                     Image(ImageSource::Bytes("<svg/>"), {.size = Size{.width = 10, .height = 10}}),
                     Slider({.value = Signal<double>(0.5)}), LoadingLine({}), ProgressBar({}),
                     Select({.items = Log{"a"}, .placeholder = "choose"}),
                     Grow(ListView(
                       rows, [](int row) { return row; },
                       [](const Signal<int>&) { return Text("row"); }))));
  };
  toasts.Show({.text = "toast"});
  TestWindow window(Fade(shown, build()));
  window.root.OnFocusChange(true);
  window.Paint(300, 300);
  Send(window, PointerAction::kMove, 20, 10);
  shown.set(false);
  for (int i = 0; i < 30; ++i) {
    window.host.now += 10ms;
    window.Paint(300, 300);
    window.host.RunJobs();
    window.host.RunTasks();
  }
  CHECK(window.Paint(300, 300).items.empty());
  // All of it new, so that it is painted for the first time without a Root of its own.
  TestWindow other(Fade(shown, build()));
  shown.set(true);
  shown.set(false);
  other.Paint(300, 300);
  other.host.now += 50ms;
  other.Paint(300, 300);
  CHECK(other.host.errors.empty());
}

}  // namespace
}  // namespace mimikit
