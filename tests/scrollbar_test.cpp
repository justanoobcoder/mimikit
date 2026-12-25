// The scrollbar of a Scroll and a ListView.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// In a window of 200 by 100. Across, the strip starts at 188, or at 176 beside the indicator; the
// indicator is 4 wide at 194, or 8 wide at 190. Down, its track goes from 2 to 98.
constexpr float kBar = 195;

// Returns the indicator, which is the last translucent rectangle.
Rect Indicator(const Frame& frame) {
  Rect found{};
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item);
        rect != nullptr && rect->fill == kLightTheme.scrollbar) {
      found = rect->rect;
    }
  }
  return found;
}

void Move(TestWindow& window, float x, float y) { Send(window, PointerAction::kMove, x, y); }

// Returns how far a Scroll shows `content` moved up.
float OffsetOf(TestWindow& window, const Widget& content) {
  window.Paint();
  return content.bounds().y - content.PlaceInWindow(content.bounds()).y;
}

TEST_CASE("the indicator is dragged by the point where it was grabbed, also outside") {
  Probed content(10, 400);
  Probe* const probe = content.probe;
  TestWindow window(Scroll(std::move(content.element)));
  window.Paint();
  Press(window, kBar, 10);
  CHECK(OffsetOf(window, *probe) == 0);
  Move(window, kBar, 10);
  CHECK(OffsetOf(window, *probe) == 0);
  Move(window, 50, 46);
  CHECK(OffsetOf(window, *probe) == doctest::Approx(150));
  CHECK(Indicator(window.Paint()).y == doctest::Approx(38));
  Move(window, -50, 500);
  CHECK(OffsetOf(window, *probe) == 300);
  Move(window, 300, -500);
  CHECK(OffsetOf(window, *probe) == 0);
  // The same point is under the pointer again.
  Move(window, kBar, 46);
  CHECK(OffsetOf(window, *probe) == doctest::Approx(150));
  Release(window, 50, 82);
  CHECK(OffsetOf(window, *probe) == 300);
  Move(window, kBar, 10);
  CHECK(OffsetOf(window, *probe) == 300);
}

TEST_CASE("the indicator can be grabbed from further away than the track") {
  Probed content(10, 400);
  Probe* const probe = content.probe;
  TestWindow window(Scroll(std::move(content.element)));
  window.Paint();
  Press(window, 177, 80);
  Release(window, 177, 80);
  CHECK(OffsetOf(window, *probe) == 0);
  Press(window, 175, 10);
  Move(window, 175, 46);
  Release(window, 175, 46);
  CHECK(OffsetOf(window, *probe) == 0);
  Press(window, 177, 10);
  Move(window, 177, 46);
  CHECK(OffsetOf(window, *probe) == doctest::Approx(150));
}

TEST_CASE("an indicator at the bottom of a low view leaves half of it to the content") {
  Probed content(400, 30);
  Probe* const probe = content.probe;
  TestWindow window(Scroll(std::move(content.element), {.horizontal = true}));
  const auto offset = [&] {
    window.Paint(200, 30);
    return probe->bounds().x - probe->PlaceInWindow(probe->bounds()).x;
  };
  CHECK(offset() == 0);
  Press(window, 10, 14);
  Move(window, 40, 14);
  Release(window, 40, 14);
  CHECK(offset() == 0);
  Press(window, 10, 16);
  Move(window, 40, 16);
  CHECK(offset() > 0);
}

TEST_CASE("a press on the track scrolls a page towards the pointer") {
  Probed content(10, 400);
  Probe* const probe = content.probe;
  TestWindow window(Scroll(std::move(content.element)));
  window.Paint();
  Press(window, kBar, 80);
  CHECK(OffsetOf(window, *probe) == 60);
  Move(window, kBar, 10);
  Release(window, kBar, 10);
  CHECK(OffsetOf(window, *probe) == 60);
  Press(window, kBar, 5);
  Release(window, kBar, 5);
  CHECK(OffsetOf(window, *probe) == 0);
}

TEST_CASE("the indicator is wider while the pointer is on the strip or drags it") {
  TestWindow window(Scroll(Probed(10, 400).element));
  CHECK(Indicator(window.Paint()).width == 4);
  Move(window, 100, 50);
  CHECK(Indicator(window.Paint()).width == 4);
  window.host.invalidations = 0;
  Move(window, 189, 50);
  CHECK(window.host.invalidations == 1);
  CHECK(Indicator(window.Paint()).width == 8);
  Send(window, PointerAction::kLeave, 189, 50);
  CHECK(Indicator(window.Paint()).width == 4);
  Press(window, kBar, 10);
  Move(window, 20, 20);
  CHECK(Indicator(window.Paint()).width == 8);
  Release(window, 20, 20);
  CHECK(Indicator(window.Paint()).width == 4);
}

TEST_CASE("without content to scroll the strip leaves the pointer to the content") {
  int clicks = 0;
  TestWindow window(
    Scroll(Column({}, Button({.label = "a", .on_click = [&clicks] { ++clicks; }}))));
  window.Paint();
  Press(window, kBar, 10);
  Release(window, kBar, 10);
  CHECK(clicks == 1);
}

TEST_CASE("a press on a scrollbar leaves the focus where it is, and opens no menu") {
  const Signal<std::string> text{std::string("abc")};
  TestWindow window(
    Column({}, TextField({.value = text}), Grow(ContextMenu(Scroll(Probed(10, 400).element), [] {
             return std::vector<MenuItem>{{.label = "Open"}};
           }))));
  window.Paint();
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  TextInputClient* const field = window.host.text_input;
  REQUIRE(field != nullptr);
  Press(window, kBar, 60);
  Release(window, kBar, 60);
  CHECK(window.host.text_input == field);
  Send(window, PointerAction::kPress, kBar, 60, PointerButton::kSecondary);
  CHECK(window.host.text_input == field);
  CHECK(window.host.popups.empty());
  // Beside the strip, a press takes the focus away.
  Press(window, 100, 60);
  CHECK(window.host.text_input == nullptr);
}

TEST_CASE("a scroll that is removed during a drag stops") {
  const Signal<bool> shown(true);
  TestWindow window(Column({}, If(shown, [] { return Grow(Scroll(Probed(10, 400).element)); })));
  window.Paint();
  Press(window, kBar, 10);
  shown.set(false);
  Move(window, kBar, 50);
  Release(window, kBar, 50);
  window.Paint();
  CHECK(IsEmpty(Indicator(window.Paint())));
}

// A row that paints which item it is, in the red of its color.
class Row : public Widget {
 public:
  Row(int item, float height) : Widget(Role::kGroup), item_(item), height_(height) {}

  void Paint(Painter& painter) override {
    painter.DrawRect({.rect = bounds(), .fill = {.red = static_cast<float>(item_), .alpha = 0.5F}});
  }

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {.width = 10, .height = height_};
  }

 private:
  int item_;
  float height_;
};

float Even(int /*item*/) { return 20; }
// Every tenth row is much higher than the others.
float Uneven(int item) { return item % 10 == 0 ? 150.0F : 20.0F; }

// A list of `count` items in a window of 200 by 100.
struct Listed {
  explicit Listed(int count, float (*height)(int) = Even, bool selectable = true) {
    std::vector<int> items(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
      items[static_cast<size_t>(i)] = i;
    }
    ListOptions<int, int> options{.on_activate = [this](int item) { activated.push_back(item); }};
    if (selectable) {
      options.selected = selected;
    }
    window.emplace(ListView(
      std::move(items), [](int item) { return item; },
      [this, height](const Signal<int>& item) {
        ++built;
        return Element(std::make_unique<Row>(item.Peek(), height(item.Peek())));
      },
      std::move(options)));
    window->Paint();
  }

  // The item at the top of the view, and how far its top is above it.
  std::pair<int, float> Top() {
    for (const FrameItem& item : window->Paint().items) {
      const auto* rect = std::get_if<RoundedRect>(&item);
      if (rect != nullptr && rect->fill.alpha == 0.5F && rect->rect.y <= 0 &&
          rect->rect.y + rect->rect.height > 0) {
        return {static_cast<int>(rect->fill.red), -rect->rect.y};
      }
    }
    return {-1, 0};
  }

  // The item at the bottom of the view, and how far it ends below it.
  std::pair<int, float> Bottom() {
    for (const FrameItem& item : window->Paint().items) {
      const auto* rect = std::get_if<RoundedRect>(&item);
      if (rect != nullptr && rect->fill.alpha == 0.5F && rect->rect.y < 100 &&
          rect->rect.y + rect->rect.height >= 100) {
        return {static_cast<int>(rect->fill.red), rect->rect.y + rect->rect.height - 100};
      }
    }
    return {-1, 0};
  }

  // Of the indicator.
  float Middle() {
    const Rect indicator = Indicator(window->Paint());
    return indicator.y + (indicator.height / 2);
  }

  Signal<std::optional<int>> selected{std::nullopt};
  std::vector<int> activated;
  int built = 0;
  std::optional<TestWindow> window;
};

TEST_CASE("a drag of the indicator of a list does not jump, and reaches both ends exactly") {
  for (const auto height : {Even, Uneven}) {
    Listed list(1000, height);
    list.window->root.OnScroll({.position = {.x = 50, .y = 50}, .delta = {.y = 5000}});
    const auto before = list.Top();
    const float grab = list.Middle();
    Press(*list.window, kBar, grab);
    Move(*list.window, 100, grab);
    CHECK(list.Top() == before);
    // A pixel moves it by some rows, down.
    Move(*list.window, kBar, grab + 1);
    CHECK(list.Top().first > before.first);
    CHECK(list.Top().first < before.first + 60);
    Move(*list.window, kBar, grab);
    CHECK(list.Top() == before);
    Move(*list.window, kBar, 500);
    CHECK(list.Bottom() == std::pair{999, 0.0F});
    CHECK(Indicator(list.window->Paint()).y == doctest::Approx(98 - 24));
    Move(*list.window, kBar, -500);
    CHECK(list.Top() == std::pair{0, 0.0F});
    CHECK(Indicator(list.window->Paint()).y == doctest::Approx(2));
    Release(*list.window, kBar, -500);
    CHECK(Indicator(list.window->Paint()).y == doctest::Approx(2));
  }
}

TEST_CASE("a drag through a list of 100000 rows builds only those that are shown") {
  Listed list(100000);
  Press(*list.window, kBar, 10);
  list.built = 0;
  Move(*list.window, kBar, 46);
  CHECK(list.Top().first > 49000);
  CHECK(list.Top().first < 51000);
  CHECK(list.built < 10);
  Move(*list.window, kBar, 200);
  CHECK(list.Bottom() == std::pair{99999, 0.0F});
  CHECK(list.built < 20);
}

TEST_CASE("the scrollbar of a list selects and activates nothing") {
  Listed list(100);
  Press(*list.window, kBar, 80);
  Release(*list.window, kBar, 80);
  CHECK(list.Top().first == 3);
  Send(*list.window, PointerAction::kPress, kBar, 80, PointerButton::kSecondary);
  list.window->root.OnPointer({.action = PointerAction::kPress,
                               .position = {.x = kBar, .y = 80},
                               .button = PointerButton::kPrimary,
                               .clicks = 2});
  Release(*list.window, kBar, 80);
  CHECK_FALSE(list.selected.Peek().has_value());
  CHECK(list.activated.empty());
}

TEST_CASE("a list without a selection is dragged too, and one that fits has no strip") {
  Listed list(100, Even, false);
  Press(*list.window, kBar, 10);
  Move(*list.window, kBar, 200);
  CHECK(list.Bottom() == std::pair{99, 0.0F});
  Send(*list.window, PointerAction::kLeave, kBar, 200);
  Move(*list.window, kBar, 10);
  CHECK(list.Bottom() == std::pair{99, 0.0F});

  Listed few(3);
  Press(*few.window, kBar, 10);
  Release(*few.window, kBar, 10);
  CHECK(few.selected.Peek() == 0);
}

TEST_CASE("the end of a drag in the popup of a Select chooses nothing") {
  const Signal<int> chosen{-1};
  std::vector<std::string> items(100, "a");
  TestWindow window(Column({}, Select({.items = std::move(items), .selected = chosen})));
  window.Paint();
  Press(window, 10, 10);
  Release(window, 10, 10);
  REQUIRE(window.host.popups.size() == 1);
  const Size size = window.host.popups[0].size;
  TestWindow popup(std::move(window.host.popups[0].content));
  popup.Paint(size.width, size.height);
  const float bar = size.width - style::kPopupPadding - 5;
  for (const float end : {bar, 50.0F}) {
    const float grab = Indicator(popup.Paint(size.width, size.height)).y + 2;
    Press(popup, bar, grab);
    Move(popup, end, grab + 50);
    popup.Paint(size.width, size.height);
    Release(popup, end, grab + 50);
    CHECK(Indicator(popup.Paint(size.width, size.height)).y > grab);
    CHECK(chosen.Peek() == -1);
    CHECK(window.host.popups_closed == 0);
  }
}

TEST_CASE("a list that is emptied during a drag starts at the top when it is filled again") {
  std::vector<int> many(50);
  std::iota(many.begin(), many.end(), 0);
  const Signal<std::vector<int>> items(many);
  TestWindow window(ListView(
    items, [](int item) { return item; },
    [](const Signal<int>& item) { return Text(std::to_string(item.get())); }));
  window.Paint();
  const Rect top = Indicator(window.Paint());
  Press(window, kBar, 10);
  Move(window, kBar, 60);
  items.set({});
  window.Paint();
  Release(window, kBar, 60);
  items.set(many);
  window.Paint();
  CHECK(Indicator(window.Paint()).y == top.y);
}

TEST_CASE("a hidden scrollbar is not painted, and leaves its strip to the content") {
  const Signal<ScrollbarMode> mode{ScrollbarMode::kHidden};
  Log log;
  const auto control = [&log](float height) {
    return Box({.height = height}, Element(std::make_unique<Control>(&log, "a")));
  };
  std::optional<Element> view;
  SUBCASE("of a Scroll") { view.emplace(Scroll(control(400), {.scrollbar = mode})); }
  SUBCASE("of a ListView") {
    view.emplace(ListView(
      std::vector<int>(1, 0), [](int item) { return item; },
      [&control](const Signal<int>&) { return control(400); }, {.scrollbar = mode}));
  }
  TestWindow window(*std::move(view));
  const auto pressed = [&] {
    log.clear();
    Press(window, kBar, 50);
    Release(window, kBar, 50);
    return std::ranges::contains(log, "a press");
  };
  CHECK(Indicator(window.Paint()) == Rect{});
  CHECK(pressed());

  mode.set(ScrollbarMode::kAlways);
  CHECK(Indicator(window.Paint()).height > 0);
  CHECK_FALSE(pressed());

  // Also in the middle of a drag, which then ends.
  Press(window, kBar, 90);
  mode.set(ScrollbarMode::kHidden);
  CHECK(Indicator(window.Paint()) == Rect{});
  Move(window, kBar, 20);
  Release(window, kBar, 20);
  CHECK(pressed());
}

// Paints `ms` later, and returns how much of the indicator is seen, 0 to 1.
float SeenAfter(TestWindow& window, int ms) {
  window.host.now += std::chrono::milliseconds(ms);
  const Frame frame = window.Paint();
  float seen = 0;
  // The last one: over a row in the accent color, the indicator lies on its edge.
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->rect.x >= 188 && rect->fill.alpha > 0) {
      seen = rect->fill.alpha / kLightTheme.scrollbar.alpha;
    }
  }
  return seen;
}

TEST_CASE("an automatic scrollbar is seen while its view is in use, and then fades away") {
  Log log;
  const auto control = [&log](float height) {
    return Box({.height = height}, Element(std::make_unique<Control>(&log, "a")));
  };
  const auto view = [&](bool list) {
    const Prop<ScrollbarMode> mode = ScrollbarMode::kAuto;
    if (!list) {
      return Scroll(control(400), {.scrollbar = mode});
    }
    return ListView(
      std::vector<int>(1, 0), [](int item) { return item; },
      [&control](const Signal<int>&) { return control(400); }, {.scrollbar = mode});
  };
  for (const bool list : {false, true}) {
    CAPTURE(list);
    // A button above, for the focus and the pointer to go to.
    TestWindow window(Column({}, Button({.label = "b"}), Grow(view(list))));
    CHECK(SeenAfter(window, 0) == 1);
    CHECK(SeenAfter(window, 999) == 1);
    const auto hide = [&window] {
      SeenAfter(window, 1000);
      const float fading = SeenAfter(window, 50);
      const bool faded = fading > 0 && fading < 1;
      return faded && SeenAfter(window, 200) == 0;
    };
    CHECK(hide());

    // Hidden it asks for no frames, and its strip belongs to the content.
    const int asked = window.host.invalidations;
    const size_t wakeups = window.host.wakeups.size();
    CHECK(SeenAfter(window, 5000) == 0);
    CHECK(window.host.invalidations == asked);
    CHECK(window.host.wakeups.size() == wakeups);

    // The pointer, for as long as it stays.
    Move(window, 50, 80);
    CHECK(window.host.invalidations > asked);
    SeenAfter(window, 0);
    CHECK(SeenAfter(window, 200) == 1);
    CHECK(SeenAfter(window, 5000) == 1);
    Move(window, 5, 5);
    CHECK(SeenAfter(window, 0) == 1);
    CHECK(hide());

    // The focus, while the window has it.
    window.root.OnFocusChange(true);
    Down(window, Key::kTab);
    CHECK(SeenAfter(window, 200) == 0);
    Down(window, Key::kTab);
    SeenAfter(window, 0);
    CHECK(SeenAfter(window, 5000) == 1);
    window.root.OnFocusChange(false);
    CHECK(SeenAfter(window, 0) == 1);
    CHECK(hide());

    // Scrolling, with one timer at a time.
    const size_t before = window.host.wakeups.size();
    for (int i = 0; i < 20; ++i) {
      window.root.OnScroll({.position = {.x = 50, .y = 80}, .delta = {.y = 5}});
      SeenAfter(window, 20);
    }
    CHECK(SeenAfter(window, 200) == 1);
    CHECK(window.host.wakeups.size() == before + 1);
    CHECK(hide());
  }
}

TEST_CASE("an automatic scrollbar stays during a drag outside of its view") {
  TestWindow window(Scroll(Probed(10, 400).element, {.scrollbar = ScrollbarMode::kAuto}));
  window.Paint();
  Press(window, kBar, 10);
  Move(window, -50, 50);
  CHECK(SeenAfter(window, 5000) == 1);
  Send(window, PointerAction::kRelease, -50, 50, PointerButton::kPrimary);
  Send(window, PointerAction::kLeave, -50, 50);
  CHECK(SeenAfter(window, 0) == 1);
  SeenAfter(window, 1000);
  CHECK(SeenAfter(window, 200) == 0);
}

// Time that goes on for a window, which is painted only when it asks for a frame or a timer is due.
struct Clock {
  void Run(int ms) {
    for (int i = 0; i < ms; i += 10) {
      const bool due = std::ranges::any_of(window.host.wakeups, [this](auto when) {
        return when > window.host.now - std::chrono::milliseconds(10) && when <= window.host.now;
      });
      if (due || window.host.invalidations != painted) {
        painted = window.host.invalidations;
        seen = SeenAfter(window, 0);
      }
      window.host.now += std::chrono::milliseconds(10);
    }
  }

  TestWindow& window;
  int painted = -1;  // How often it had asked at the last frame. The first one is not asked for.
  float seen = 0;    // How much of the indicator the last frame shows.
};

TEST_CASE("an automatic scrollbar goes after a press that ends outside of its view") {
  TestWindow window(
    Column({}, Box({.height = 20}, Text("a")),
           Grow(Scroll(Box({.height = 400}, Text("b")), {.scrollbar = ScrollbarMode::kAuto}))));
  Clock clock{.window = window};
  clock.Run(3000);
  REQUIRE(clock.seen == 0);
  Move(window, 5, 25);
  Press(window, 5, 25);
  Move(window, 5, 5);
  clock.Run(3000);
  CHECK(clock.seen == 1);
  SUBCASE("by a release") { Release(window, 5, 5); }
  SUBCASE("as the pointer leaves the window") { Send(window, PointerAction::kLeave, 5, 5); }
  SUBCASE("as the window loses the focus") { window.root.OnFocusChange(false); }
  clock.Run(3000);
  CHECK(clock.seen == 0);
}

TEST_CASE("a dialog that belongs to a widget in a view does not keep its scrollbar") {
  const Signal<bool> open{false};
  TestWindow window(
    Scroll(Column({}, Dialog({.open = open}, [] { return Button({.label = "ok"}); }),
                  Box({.height = 400}, Text("a"))),
           {.scrollbar = ScrollbarMode::kAuto}));
  window.root.OnFocusChange(true);
  Clock clock{.window = window};
  clock.Run(100);
  open.set(true);
  clock.Run(3000);
  CHECK(clock.seen == 0);
}

TEST_CASE("an automatic scrollbar shows for a move of the view, not for a change of the items") {
  const Signal<std::vector<int>> items{std::vector<int>(100)};
  items.Update([](std::vector<int>& list) { std::iota(list.begin(), list.end(), 0); });
  const Signal<std::optional<int>> selected{std::nullopt};
  TestWindow window(ListView(
    items, [](int item) { return item; }, [](const Signal<int>&) { return Probed(10, 30).element; },
    {.selected = selected, .scrollbar = ScrollbarMode::kAuto}));
  Clock clock{.window = window};
  clock.Run(100);
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 900}});
  clock.Run(100);
  CHECK(clock.seen == 1);
  clock.Run(3000);
  REQUIRE(clock.seen == 0);
  items.Update([](std::vector<int>& list) { list.insert(list.begin(), 1000); });
  clock.Run(200);
  CHECK(clock.seen == 0);
  selected.set(31);  // Already in view.
  clock.Run(200);
  CHECK(clock.seen == 0);
  selected.set(80);
  clock.Run(300);
  CHECK(clock.seen == 1);
}

TEST_CASE("an automatic scrollbar without a use costs no frames, and comes with the content") {
  const Signal<bool> more{false};
  TestWindow window(
    Scroll(Column({}, Box({.height = 20}, Text("a")), Box({.height = 20}, Text("b")),
                  If(more, [] { return Box({.height = 400}, Text("c")); })),
           {.scrollbar = ScrollbarMode::kAuto}));
  Clock clock{.window = window};
  Move(window, 5, 5);
  clock.Run(3000);
  const int asked = window.host.invalidations;
  for (int i = 0; i < 10; ++i) {
    Move(window, 5, i % 2 == 0 ? 25 : 5);
    clock.Run(100);
  }
  CHECK(window.host.invalidations <= asked + 1);
  Send(window, PointerAction::kLeave, 5, 5);
  clock.Run(3000);
  CHECK(clock.seen == 0);
  more.set(true);
  clock.Run(100);
  CHECK(clock.seen == 1);
  clock.Run(3000);
  CHECK(clock.seen == 0);
}

TEST_CASE("the indicator has the color that the app chooses, and fades from it") {
  const Color own{.red = 1, .alpha = 0.5F};
  const Signal<ThemedColor> color{own};
  std::optional<Element> view;
  SUBCASE("of a Scroll") {
    view.emplace(Scroll(Probed(10, 400).element,
                        {.scrollbar = ScrollbarMode::kAuto, .scrollbar_color = color}));
  }
  SUBCASE("of a ListView") {
    view.emplace(ListView(
      std::vector<int>(1, 0), [](int item) { return item; },
      [](const Signal<int>&) { return Probed(10, 400).element; },
      {.scrollbar = ScrollbarMode::kAuto, .scrollbar_color = color}));
  }
  TestWindow window(*std::move(view));
  const auto fill = [&window](int ms) {
    window.host.now += std::chrono::milliseconds(ms);
    const Frame frame = window.Paint();
    const auto* rect = std::get_if<RoundedRect>(&frame.items.back());
    REQUIRE(rect != nullptr);
    return rect->fill;
  };
  CHECK(fill(0) == own);
  const int asked = window.host.invalidations;
  color.set(ThemeColor::kAccent);
  CHECK(window.host.invalidations == asked + 1);
  CHECK(fill(0) == kLightTheme.accent);
  color.set(own);
  fill(1000);
  const Color fading = fill(50);
  CHECK(fading.red == 1);
  CHECK(fading.alpha > 0);
  CHECK(fading.alpha < 0.5F);
}

TEST_CASE("what rounding leaves over is nothing to scroll") {
  for (const float over : {0.01F, 1.0F}) {
    CAPTURE(over);
    Probed content(50, 100 + over);
    const Probe& probe = *content.probe;
    TestWindow window(Scroll(std::move(content.element)));
    CHECK((Indicator(window.Paint(100, 100)) != Rect{}) == (over == 1));
    window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 50}});
    window.Paint(100, 100);
    CHECK((probe.PlaceInWindow(probe.bounds()).y != 0) == (over == 1));
  }
}

}  // namespace
}  // namespace mimikit
