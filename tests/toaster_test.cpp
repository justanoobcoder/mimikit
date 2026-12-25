// Toaster.

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <variant>

#include <doctest/doctest.h>

#include "core/accessibility.hpp"
#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using std::chrono::milliseconds;

// Returns where the toast is, whose panel follows its shadow.
std::optional<Rect> Toast(const Frame& frame) {
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->blur > 0) {
      return rect->rect;
    }
  }
  return std::nullopt;
}

// A Toaster around a button.
struct Fixture {
  Fixture() {
    window.root.OnFocusChange(true);
    Paint();
  }

  std::optional<Rect> Paint() { return Toast(window.Paint(400, 300)); }
  // Paints after `time`, twice, as the toast goes in a task.
  std::optional<Rect> After(milliseconds time) {
    window.host.now += time;
    Paint();
    window.host.RunTasks();
    return Paint();
  }

  ToastHandle toasts;
  int clicks = 0;
  int undone = 0;
  TestWindow window{Toaster(
    toasts,
    Column({.align = Align::kStart}, Button({.label = "a", .on_click = [this] { ++clicks; }})))};
};

TEST_CASE("a toast is over the lower edge of what it is in, for as long as it says") {
  Fixture f;
  CHECK(!f.Paint());
  f.toasts.Show({.text = "Sent", .duration = milliseconds(1000)});
  const std::optional<Rect> place = f.Paint();
  REQUIRE(place);
  CHECK(place->y + place->height == 300 - style::kToastMargin);
  CHECK(place->x + (place->width / 2) == doctest::Approx(200));
  CHECK(f.window.host.wakeups.back() == f.window.host.now + milliseconds(1000));
  CHECK(f.After(milliseconds(900)));
  CHECK(!f.After(milliseconds(100)));
}

TEST_CASE("the next toast replaces the one that is there, and has all of its time") {
  Fixture f;
  f.toasts.Show({.text = "one", .duration = milliseconds(1000)});
  f.Paint();
  CHECK(f.After(milliseconds(900)));
  f.toasts.Show({.text = "two", .duration = milliseconds(1000)});
  CHECK(f.After(milliseconds(100)));
  CHECK(f.After(milliseconds(900)));
  CHECK(!f.After(milliseconds(100)));
}

TEST_CASE("a toast stays while the pointer or the focus is on it") {
  Fixture f;
  f.toasts.Show({.text = "Deleted", .action = "Undo", .duration = milliseconds(1000)});
  const std::optional<Rect> place = f.Paint();
  REQUIRE(place);
  const Point inside{.x = place->x + 2, .y = place->y + 2};
  SUBCASE("the pointer") {
    f.window.root.OnPointer({.position = inside});
    CHECK(f.After(milliseconds(5000)));
    f.window.root.OnPointer({.position = {.x = 200, .y = 100}});
  }
  SUBCASE("the focus") {
    Down(f.window, Key::kTab);
    Down(f.window, Key::kTab);
    CHECK(f.After(milliseconds(5000)));
    Down(f.window, Key::kTab);
  }
  CHECK(f.After(milliseconds(0)));
  CHECK(f.After(milliseconds(900)));
  CHECK(!f.After(milliseconds(100)));
}

TEST_CASE("the button of a toast closes it, runs its function and leaves the focus") {
  Fixture f;
  Down(f.window, Key::kTab);
  bool again = false;
  SUBCASE("which shows nothing") {}
  SUBCASE("which shows the next toast") { again = true; }
  f.toasts.Show({.text = "Deleted", .action = "Undo", .on_action = [&f, again] {
                   ++f.undone;
                   if (again) {
                     f.toasts.Show({.text = "Restored"});
                   }
                 }});
  const std::optional<Rect> place = f.Paint();
  REQUIRE(place);
  const float x = place->x + place->width - style::kToastPadding - 5;
  const float y = place->y + (place->height / 2);
  Press(f.window, x, y);
  Release(f.window, x, y);
  CHECK(f.undone == 1);
  CHECK(f.Paint().has_value() == again);
  Down(f.window, Key::kEnter);
  CHECK(f.clicks == 1);
}

TEST_CASE("Act does what the button of the toast does, while it is shown") {
  Fixture f;
  CHECK(!f.toasts.Act());
  f.toasts.Show({.text = "Sent"});
  CHECK(f.Paint());
  CHECK(!f.toasts.Act());
  CHECK(f.Paint());
  const ToastOptions deleted{.text = "Deleted",
                             .action = "Undo",
                             .on_action = [&f] { ++f.undone; },
                             .duration = milliseconds(1000)};
  f.toasts.Show(deleted);
  CHECK(f.Paint());
  CHECK(f.toasts.Act());
  CHECK(f.undone == 1);
  CHECK(!f.Paint());
  CHECK(!f.toasts.Act());
  f.toasts.Show(deleted);
  CHECK(f.Paint());
  CHECK(!f.After(milliseconds(1000)));
  CHECK(!f.toasts.Act());
  CHECK(f.undone == 1);
}

TEST_CASE("a toast waits for its Toaster, and goes with it, also if it holds its own handle") {
  const auto held = std::make_shared<int>(0);
  const ToastHandle toasts;
  toasts.Show({.text = "Hello", .action = "Again", .on_action = [toasts, held] {
                 toasts.Show({.text = "Hello"});
               }});
  {
    TestWindow window(Toaster(toasts, Text("a")));
    CHECK(Toast(window.Paint(400, 300)));
    CHECK(held.use_count() == 2);
  }
  CHECK(held.use_count() == 1);
}

TEST_CASE("assistive technology reads a toast as one notification, with its button") {
  Fixture f;
  f.toasts.Show({.text = "Deleted", .action = "Undo", .on_action = [&f] { ++f.undone; }});
  f.Paint();
  AccessibleId undo;
  int notifications = 0;
  int texts = 0;
  for (const AccessibleNode& node : f.window.root.GetAccessibleTree().nodes) {
    if (node.role == Role::kNotification) {
      ++notifications;
      CHECK(node.name == "Deleted");
    }
    texts += node.role == Role::kText ? 1 : 0;
    if (node.name == "Undo") {
      undo = node.id;
    }
  }
  CHECK(notifications == 1);
  CHECK(texts == 0);
  CHECK(f.window.root.Perform(undo, {.kind = AccessibleAction::Kind::kClick}));
  CHECK(f.undone == 1);
}

TEST_CASE("a toast that comes with a new Toaster is shown there") {
  const ToastHandle toasts;
  const Signal<bool> first{true};
  const auto page = [toasts] { return Toaster(toasts, Text("a")); };
  TestWindow window(
    Column({}, Grow(If(first, page)), Grow(If([first] { return !first.get(); }, page))));
  for (const bool now : {false, true}) {
    CHECK(!Toast(window.Paint(400, 300)));
    {
      const Batch batch;
      toasts.Show({.text = "Deleted"});
      first.set(now);
    }
    CHECK(Toast(window.Paint(400, 300)));
    toasts.shown().set(nullptr);
  }
}

TEST_CASE("a toast can stay for as long as there is time") {
  Fixture f;
  f.toasts.Show({.text = "Hello", .duration = milliseconds::max()});
  f.Paint();
  CHECK(f.After(std::chrono::hours(24)));
}

}  // namespace
}  // namespace mimikit
