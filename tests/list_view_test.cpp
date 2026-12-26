#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using Ints = std::vector<int>;
using Selection = Signal<std::optional<int>>;

Ints Range(int count) {
  Ints list(static_cast<size_t>(count));
  std::iota(list.begin(), list.end(), 0);
  return list;
}

// A row that knows its item and says when it is destroyed.
class RowProbe : public Probe {
 public:
  RowProbe(std::map<int, RowProbe*>* rows, int item, float height)
      : Probe(Size{.width = 10, .height = height}), rows_(rows), item_(item) {
    rows_->emplace(item_, this);
  }
  RowProbe(std::map<int, RowProbe*>* rows, int item, Element child)
      : Probe(std::move(child)), rows_(rows), item_(item) {
    rows_->emplace(item_, this);
  }
  ~RowProbe() override { rows_->erase(item_); }

 private:
  std::map<int, RowProbe*>* rows_;
  int item_;
};

// A window of 200 by 100 with a list of numbers, whose rows are 30 high unless `height` says.
struct Numbers {
  explicit Numbers(Ints items, bool selectable = true) : items(std::move(items)) {
    ListOptions<int, int> options{.on_activate = [this](int item) { activated.push_back(item); },
                                  .on_near_end =
                                    [this] {
                                      ++near_ends;
                                      if (on_near_end) {
                                        on_near_end();
                                      }
                                    }};
    if (selectable) {
      options.selected = selected;
    }
    std::unique_ptr<Widget> made =
      ListView(
        this->items, [](int item) { return item; },
        [this](const Signal<int>& item) { return Build(item.Peek()); }, std::move(options))
        .Take();
    list = made.get();
    window.emplace(Element(std::move(made)));
    window->root.OnFocusChange(true);
  }

  Element Build(int item) {
    ++builds;
    if (content) {
      return Element(std::make_unique<RowProbe>(&rows, item, content(item)));
    }
    return Element(std::make_unique<RowProbe>(&rows, item, height(item)));
  }

  // Where the row of `item` is shown in the window; it must exist.
  float Y(int item) const {
    REQUIRE(rows.contains(item));
    return rows.at(item)->bounds().y - list->scroll_offset().y;
  }
  // The items whose rows are at least partly in view.
  Ints Shown() const {
    Ints shown;
    for (const auto& [item, row] : rows) {
      if (Y(item) < list->bounds().height && Y(item) + row->bounds().height > 0) {
        shown.push_back(item);
      }
    }
    std::ranges::sort(shown, {}, [this](int item) { return Y(item); });
    return shown;
  }

  Frame Paint() { return window->Paint(); }
  void Scroll(float delta) {
    window->root.OnScroll({.position = {.x = 10, .y = 10}, .delta = {.y = delta}});
  }

  Signal<Ints> items;
  Selection selected{std::nullopt};
  std::function<float(int)> height = [](int) { return 30.0F; };
  std::function<Element(int)> content;
  Ints activated;
  std::function<void()> on_near_end;
  int near_ends = 0;
  std::map<int, RowProbe*> rows;
  int builds = 0;
  Widget* list = nullptr;
  std::optional<TestWindow> window;
};

TEST_CASE("a ListView only makes the rows in view") {
  Numbers numbers(Range(100000));
  numbers.Paint();
  CHECK(numbers.Shown() == Ints{0, 1, 2, 3});
  CHECK(numbers.rows.size() == 5);
  CHECK(numbers.rows.at(0)->bounds().width == 200);
  numbers.Scroll(45);
  numbers.Paint();
  CHECK(numbers.Shown() == Ints{1, 2, 3, 4});
  CHECK(numbers.Y(1) == -15);
  for (int i = 0; i < 100; ++i) {
    numbers.Scroll(45);
    numbers.Paint();
  }
  CHECK(numbers.rows.size() <= 7);
  CHECK(numbers.builds < 160);
  numbers.selected.set(99999);
  numbers.Paint();
  CHECK(numbers.Shown() == Ints{99996, 99997, 99998, 99999});
  CHECK(numbers.Y(99999) == 70);
  CHECK(numbers.rows.size() == 5);
}

TEST_CASE("scrolling a ListView within its rows does no layout, and stops at both ends") {
  Numbers numbers(Range(10));
  numbers.Paint();
  numbers.Scroll(-10);
  CHECK(numbers.window->host.invalidations == 0);
  numbers.Scroll(10);
  numbers.Paint();
  const int arranges = numbers.rows.at(1)->arranges();
  numbers.Scroll(5);
  CHECK(numbers.window->host.invalidations == 2);
  numbers.Paint();
  CHECK(numbers.rows.at(1)->arranges() == arranges);
  CHECK(numbers.Y(1) == 15);
  numbers.Scroll(10000);
  numbers.Paint();
  CHECK(numbers.Y(9) == 70);
  numbers.Scroll(10);
  CHECK(numbers.Paint().items.size() == Numbers(Range(10)).Paint().items.size());
  numbers.Scroll(-10000);
  numbers.Paint();
  CHECK(numbers.Y(0) == 0);
}

TEST_CASE("a short ListView does not scroll, and an empty one is fine") {
  Numbers numbers(Range(2));
  numbers.Paint();
  numbers.Scroll(10);
  numbers.Paint();
  CHECK(numbers.Y(0) == 0);
  numbers.items.set({});
  numbers.Paint();
  CHECK(numbers.rows.empty());
  numbers.Scroll(10);
  Down(*numbers.window, Key::kTab);
  Down(*numbers.window, Key::kDown);
  CHECK(numbers.selected.Peek() == std::nullopt);
  numbers.items.set({7});
  numbers.Paint();
  CHECK(numbers.Y(7) == 0);
}

TEST_CASE("the rows in view stay in place when items change around them") {
  Numbers numbers(Range(100));
  numbers.height = [](int item) { return 20.0F + static_cast<float>(item % 7); };
  numbers.selected.set(50);
  numbers.Paint();
  numbers.Scroll(3);
  numbers.Paint();
  const Ints shown = numbers.Shown();
  const float y = numbers.Y(shown[1]);
  RowProbe* row = numbers.rows.at(shown[1]);
  const auto check = [&] {
    numbers.Paint();
    CHECK(numbers.Y(shown[1]) == doctest::Approx(y));
    CHECK(numbers.rows.at(shown[1]) == row);
  };
  Ints next = Range(100);
  next.insert(next.begin(), {200, 201, 202});
  numbers.items.set(next);
  check();
  next.erase(next.begin() + 10, next.begin() + 20);
  numbers.items.set(next);
  check();
  next.push_back(300);
  numbers.items.set(next);
  check();
  // The first row in view goes: the next one takes its place.
  const float first = numbers.Y(shown[0]);
  std::erase(next, shown[0]);
  numbers.items.set(next);
  numbers.Paint();
  CHECK(numbers.Y(shown[1]) == doctest::Approx(first));
}

TEST_CASE("a ListView tells once when its end comes near") {
  Numbers numbers(Range(20));
  numbers.Paint();
  CHECK(numbers.window->host.RunTasks() == 0);
  numbers.Scroll(390);  // 110 are left below, and the list is 100 high.
  numbers.Paint();
  CHECK(numbers.window->host.RunTasks() == 0);
  numbers.Scroll(20);
  numbers.Paint();
  CHECK(numbers.near_ends == 0);  // Not while it paints.
  CHECK(numbers.window->host.RunTasks() == 1);
  CHECK(numbers.near_ends == 1);
  numbers.Scroll(40);
  numbers.Paint();
  CHECK(numbers.window->host.RunTasks() == 0);
  // Changes above the last item are no reason to load more, but new items after it are.
  Ints items = Range(20);
  items.erase(items.begin());
  numbers.items.set(items);
  numbers.Paint();
  CHECK(numbers.window->host.RunTasks() == 0);
  items.push_back(20);
  numbers.items.set(items);
  numbers.Paint();
  CHECK(numbers.window->host.RunTasks() == 1);
  numbers.items.set(Range(40));
  numbers.Paint();
  CHECK(numbers.window->host.RunTasks() == 0);
  // Away and back.
  numbers.Scroll(10000);
  numbers.Paint();
  numbers.Scroll(-300);
  numbers.Paint();
  numbers.Scroll(300);
  numbers.Paint();
  CHECK(numbers.window->host.RunTasks() == 2);
}

TEST_CASE("a ListView asks for items until they fill it, and no longer if none come") {
  Numbers numbers({});
  numbers.on_near_end = [&numbers] {
    numbers.items.set(Range(static_cast<int>(numbers.items.Peek().size()) + 2));
  };
  int rounds = 0;
  do {
    REQUIRE(++rounds < 20);
    numbers.Paint();
  } while (numbers.window->host.RunTasks() > 0);
  CHECK(numbers.items.Peek().size() == 8);  // 240 high: 140 are left below.

  Numbers empty({});
  empty.Paint();
  CHECK(empty.window->host.RunTasks() == 1);
  empty.items.set({});
  empty.Paint();
  CHECK(empty.window->host.RunTasks() == 0);
}

// Such as when a text that says it is loading comes below the list and goes after a failure.
TEST_CASE("a ListView that gets lower and higher again near its end does not tell again") {
  Numbers numbers(Range(20));
  numbers.Paint();
  numbers.Scroll(410);  // 90 are left below.
  numbers.Paint();
  CHECK(numbers.window->host.RunTasks() == 1);
  numbers.window->Paint(200, 80);
  numbers.window->Paint(200, 100);
  CHECK(numbers.window->host.RunTasks() == 0);
}

TEST_CASE("a ListView that gets higher tells that its end came near") {
  Numbers numbers(Range(20));
  numbers.Paint();
  numbers.Scroll(390);  // 110 are left below.
  numbers.Paint();
  CHECK(numbers.window->host.RunTasks() == 0);
  numbers.window->Paint(200, 110);
  CHECK(numbers.window->host.RunTasks() == 1);
}

TEST_CASE("a ListView may be destroyed when it tells that its end is near") {
  const Signal<bool> shown(true);
  int calls = 0;
  TestWindow window(If([shown] { return shown.get(); },
                       [shown, &calls] {
                         return ListView(Ints{1}, std::identity(),
                                         [](const Signal<int>&) { return Text("row"); },
                                         {.on_near_end = [shown, &calls] {
                                           shown.set(false);
                                           ++calls;
                                         }});
                       }));
  window.Paint();
  CHECK(window.host.RunTasks() == 1);
  CHECK(calls == 1);
  window.Paint();
  CHECK(window.host.RunTasks() == 0);
}

TEST_CASE("a ListView that is gone does not tell that its end is near") {
  const Signal<bool> shown(true);
  int calls = 0;
  TestWindow window(If([shown] { return shown.get(); },
                       [&calls] {
                         return ListView(Ints{1}, std::identity(),
                                         [](const Signal<int>&) { return Text("row"); },
                                         {.on_near_end = [&calls] { ++calls; }});
                       }));
  window.Paint();
  shown.set(false);
  CHECK(window.host.RunTasks() == 1);
  CHECK(calls == 0);
}

TEST_CASE("a ListView at the top shows items that come first") {
  Numbers numbers(Range(100));
  numbers.Paint();
  numbers.items.set({500, 0, 1, 2, 3, 4, 5});
  numbers.Paint();
  CHECK(numbers.Shown() == Ints{500, 0, 1, 2});
}

TEST_CASE("a row whose item changes gets it, and what builders read is not followed") {
  struct File {
    int id = 0;
    std::string name{};
    bool operator==(const File&) const = default;
  };
  const Signal<std::vector<File>> files({{.id = 1, .name = "a"}, {.id = 2, .name = "b"}});
  const Signal<int> other(0);
  int builds = 0;
  Log seen;
  TestWindow window(ListView(
    files,
    [&](const File& file) {
      other.get();
      return file.id;
    },
    [&](const Signal<File>& file) {
      ++builds;
      other.get();
      return Text([&seen, file] {
        seen.push_back(file.get().name);
        return file.get().name;
      });
    }));
  window.Paint();
  seen.clear();
  files.set({{.id = 1, .name = "a"}, {.id = 2, .name = "c"}, {.id = 2, .name = "twice"}});
  window.Paint();
  CHECK(seen == Log{"c"});
  other.set(1);
  CHECK(builds == 2);
  CHECK(window.host.invalidations == 1);
}

TEST_CASE("the keys select rows of a ListView and scroll to them") {
  Numbers numbers(Range(50));
  numbers.Paint();
  Down(*numbers.window, Key::kTab);
  const auto press = [&](Key key, int selected) {
    Down(*numbers.window, key);
    numbers.Paint();
    CHECK(numbers.selected.Peek() == selected);
    CHECK(numbers.Y(selected) >= 0);
    CHECK(numbers.Y(selected) <= 70);
  };
  press(Key::kDown, 0);
  press(Key::kDown, 1);
  press(Key::kPageDown, 3);
  press(Key::kDown, 4);
  press(Key::kUp, 3);
  press(Key::kEnd, 49);
  press(Key::kDown, 49);
  press(Key::kPageUp, 47);
  press(Key::kHome, 0);
  press(Key::kUp, 0);
  // Also back to a row that was scrolled away.
  numbers.Scroll(600);
  numbers.Paint();
  press(Key::kUp, 0);
  Down(*numbers.window, Key::kEnter);
  numbers.window->root.OnKey({.key = Key::kEnter, .repeated = true});
  CHECK(numbers.activated == Ints{0});
}

TEST_CASE("clicks select and activate rows of a ListView") {
  Numbers numbers(Range(50));
  numbers.Paint();
  Press(*numbers.window, 5, 95);
  Release(*numbers.window, 5, 95);
  CHECK(numbers.selected.Peek() == 3);
  numbers.Paint();
  CHECK(numbers.Y(3) == 90);  // Not moved, for a second click to hit it too.
  CHECK(numbers.activated.empty());
  numbers.window->root.OnPointer({.action = PointerAction::kPress,
                                  .position = {.x = 5, .y = 95},
                                  .button = PointerButton::kPrimary,
                                  .clicks = 2});
  CHECK(numbers.activated == Ints{3});
}

TEST_CASE("the app selects") {
  Numbers numbers(Range(50));
  numbers.selected.set(20);
  numbers.Paint();
  CHECK(numbers.Y(20) == 70);
  // Of an item that comes later.
  numbers.selected.set(1000);
  numbers.Paint();
  CHECK(numbers.Y(20) == 70);
  Ints next = Range(50);
  next.push_back(1000);
  numbers.items.set(next);
  numbers.Paint();
  CHECK(numbers.Y(1000) == 70);
}

TEST_CASE("without a selection the keys scroll a ListView") {
  Numbers numbers(Range(50), false);
  numbers.Paint();
  Down(*numbers.window, Key::kTab);
  Down(*numbers.window, Key::kDown);
  numbers.Paint();
  CHECK(numbers.Y(1) == 30 - style::kScrollLine);
  Down(*numbers.window, Key::kEnd);
  numbers.Paint();
  CHECK(numbers.Y(49) == 70);
  Down(*numbers.window, Key::kHome);
  numbers.Paint();
  CHECK(numbers.Y(0) == 0);
}

TEST_CASE("a row with the focus stays while it is out of view") {
  Numbers numbers(Range(100));
  Log log;
  std::map<int, Control*> controls;
  numbers.content = [&](int item) {
    auto control = std::make_unique<Control>(&log, std::to_string(item));
    control->handles_keys = false;
    controls[item] = control.get();
    return Element(std::move(control));
  };
  numbers.Paint();
  // The control takes the click, so that no row is selected.
  Press(*numbers.window, 5, 25);
  Release(*numbers.window, 5, 25);
  CHECK(numbers.selected.Peek() == std::nullopt);
  numbers.Scroll(1000);
  numbers.Paint();
  CHECK(numbers.rows.contains(1));
  CHECK_FALSE(numbers.rows.contains(0));
  const Ints shown = numbers.Shown();
  CHECK(shown.front() == 50);
  CHECK(numbers.rows.size() == shown.size() + 3);
  // Tab goes on from there and scrolls to what it finds.
  Down(*numbers.window, Key::kTab);
  numbers.Paint();
  CHECK(numbers.rows.size() == numbers.Shown().size() + 2);
  // Once the focus is somewhere else, the row goes.
  CHECK_FALSE(numbers.rows.contains(1));
}

TEST_CASE("what is typed into a row out of view brings it back") {
  Numbers numbers(Range(100));
  const Signal<std::string> text("");
  numbers.content = [&](int) { return TextField({.value = text}); };
  numbers.Paint();
  Press(*numbers.window, 5, 5);
  Release(*numbers.window, 5, 5);
  numbers.Scroll(1500);
  numbers.Paint();
  CHECK(numbers.Shown().front() > 20);
  numbers.window->root.OnKey({.text = "a"});
  CHECK(text.Peek() == "a");
  numbers.Paint();
  CHECK(numbers.Shown().front() == 0);
  CHECK(numbers.Y(0) == 0);
}

TEST_CASE("Tab walks through the controls of all rows") {
  Numbers numbers(Range(30));
  Log log;
  numbers.content = [&](int item) {
    return Element(std::make_unique<Control>(&log, std::to_string(item)));
  };
  numbers.Paint();
  Down(*numbers.window, Key::kTab);  // The list itself.
  for (int i = 0; i < 30; ++i) {
    Down(*numbers.window, Key::kTab);
    numbers.Paint();
    CHECK(log.back() == std::to_string(i) + " ring");
    CHECK(numbers.rows.contains(i));
    CHECK(numbers.Y(i) >= 0);
    CHECK(numbers.Y(i) <= 80);
  }
}

TEST_CASE("the indicator of a ListView is exact at both ends") {
  Numbers numbers(Range(1000));
  numbers.height = [](int item) { return 20.0F + static_cast<float>(item % 13); };
  const auto indicator = [&] {
    const Frame frame = numbers.Paint();
    for (const FrameItem& item : frame.items) {
      const auto* rect = std::get_if<RoundedRect>(&item);
      if (rect != nullptr && rect->rect.width == style::kScrollbarWidth) {
        return rect->rect;
      }
    }
    return Rect{};
  };
  CHECK(indicator().y == style::kScrollbarMargin);
  numbers.selected.set(999);
  const Rect end = indicator();
  CHECK(end.y + end.height == 100 - style::kScrollbarMargin);
  numbers.selected.set(500);
  CHECK(indicator().y > 30);
  CHECK(indicator().y < 45);
}

TEST_CASE("whatever happens to a ListView, its rows fill the view in order") {
  // NOLINTNEXTLINE(bugprone-random-generator-seed): a failure must be repeatable.
  std::mt19937 random(7);
  const auto pick = [&](int count) {
    return static_cast<int>(random() % static_cast<unsigned>(count));
  };
  for (int run = 0; run < 40; ++run) {
    std::map<int, float> heights;
    int next_item = 0;
    const auto make = [&] {
      heights[next_item] = static_cast<float>(5 + pick(run % 4 == 0 ? 200 : 40)) + 0.3F;
      return next_item++;
    };
    Ints items;
    for (int i = pick(60); i > 0; --i) {
      items.push_back(make());
    }
    Numbers numbers(items);
    numbers.height = [&](int item) { return heights.at(item); };
    for (int step = 0; step < 60; ++step) {
      for (int change = pick(3); change >= 0; --change) {
        const int at = items.empty() ? 0 : pick(static_cast<int>(items.size()));
        switch (pick(7)) {
          case 0:
            items.insert(items.begin() + at, make());
            numbers.items.set(items);
            break;
          case 1:
            items.erase(items.begin() + at,
                        items.begin() + std::min<std::ptrdiff_t>(at + pick(8), std::ssize(items)));
            numbers.items.set(items);
            break;
          case 2:
            std::ranges::shuffle(items, random);
            numbers.items.set(items);
            break;
          case 3:
            if (!items.empty()) {
              numbers.selected.set(items[static_cast<size_t>(at)]);
            }
            break;
          case 4:
            Press(*numbers.window, 5, static_cast<float>(pick(100)));
            Release(*numbers.window, 5, 5);
            break;
          default:
            numbers.Scroll(static_cast<float>(pick(600) - 300) / 1.7F);
        }
      }
      numbers.Paint();
      CAPTURE(run);
      CAPTURE(step);
      const float total = std::accumulate(items.begin(), items.end(), 0.0F,
                                          [&](float sum, int i) { return sum + heights.at(i); });
      const Ints shown = numbers.Shown();
      REQUIRE(numbers.rows.size() <= 25);  // At least 5.3 high, in a view of 100.
      if (items.empty()) {
        REQUIRE(shown.empty());
        continue;
      }
      // Neighbours in the list, one right below the other.
      const auto first = std::ranges::find(items, shown.front());
      REQUIRE(std::ranges::equal(shown, std::span(first, first + std::ssize(shown))));
      for (size_t i = 1; i < shown.size(); ++i) {
        const float above = numbers.Y(shown[i - 1]) + heights.at(shown[i - 1]);
        REQUIRE(std::abs(numbers.Y(shown[i]) - above) < 0.01F);
      }
      const float end = numbers.Y(shown.back()) + heights.at(shown.back());
      REQUIRE(numbers.Y(shown.front()) <= 0.01F);
      REQUIRE(end >= std::min(total, 100.0F) - 0.01F);
      // No empty space next to the ends, and the ends are where they are.
      if (first == items.begin() && total <= 100) {
        REQUIRE(std::abs(numbers.Y(shown.front())) < 0.01F);
      }
    }
  }
}

TEST_CASE("a ListView far down keeps its precision") {
  Numbers numbers(Range(5000));
  numbers.height = [](int) { return 30.4F; };
  numbers.Paint();
  for (int i = 0; i < 1000; ++i) {
    numbers.Scroll(90.1F);
    numbers.Paint();
  }
  CHECK(std::abs(numbers.list->scroll_offset().y) < 21000);
  CHECK(numbers.Shown().front() == static_cast<int>(90100 / 30.4));
}

TEST_CASE("the focus ring does not cover what it is around") {
  const Signal<Ints> items(Range(3));
  const auto row = [](const Signal<int>&) { return Text("row"); };
  bool list = false;
  SUBCASE("of a ListView") { list = true; }
  SUBCASE("of a Scroll") {}
  TestWindow window(list ? ListView(items, std::identity(), row)
                         : Scroll(For(items, std::identity(), row)));
  window.root.OnFocusChange(true);
  window.Paint(100, 40);
  Down(window, Key::kTab);
  const Frame frame = window.Paint(100, 40);
  const auto* ring = std::get_if<RoundedRect>(&frame.items.back());
  REQUIRE(ring != nullptr);
  CHECK(ring->border_width == style::kRingWidth);
  CHECK(ring->fill.alpha == 0);
}

TEST_CASE("an item that is added and selected at once is shown") {
  Numbers numbers(Range(100));
  numbers.selected.set(0);
  numbers.Paint();
  {
    const Batch batch;
    numbers.items.set(Range(101));
    numbers.selected.set(100);
  }
  numbers.Paint();
  CHECK(numbers.rows.contains(100));
}

TEST_CASE("a ListView can take the focus while it waits for its layout") {
  Numbers numbers(Range(100), false);
  numbers.Paint();
  numbers.Scroll(45);
  Press(*numbers.window, 10, 10);
  Release(*numbers.window, 10, 10);
  CHECK(numbers.list->HasFocusWithin());
}

TEST_CASE("End works right after a scroll that waits for its layout") {
  Numbers numbers(Range(100), false);
  numbers.Paint();
  Press(*numbers.window, 10, 10);
  Release(*numbers.window, 10, 10);
  numbers.Scroll(45);
  Down(*numbers.window, Key::kEnd);
  numbers.Paint();
  CHECK(numbers.rows.contains(99));
}

TEST_CASE("typing selects a row of a ListView and scrolls to it") {
  const Signal<Ints> items(Range(100));
  const Selection selected{std::nullopt};
  bool with_text = true;
  SUBCASE("with a text") {}
  SUBCASE("without one") { with_text = false; }
  ListOptions<int, int> options{.selected = selected};
  if (with_text) {
    options.text = [](int item) { return "Row " + std::to_string(item); };
  }
  TestWindow window(ListView(
    items, std::identity(),
    [](const Signal<int>& item) { return Text(std::to_string(item.Peek())); }, options));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  for (const char* letter : {"r", "o", "w", " ", "8", "7"}) {
    window.root.OnKey({.text = letter});
  }
  if (!with_text) {
    CHECK(selected.Peek() == std::nullopt);
    return;
  }
  CHECK(selected.Peek() == 87);
  // The mark is painted within the window.
  const Frame frame = window.Paint();
  const auto marked = std::ranges::find_if(frame.items, [](const FrameItem& item) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    return rect != nullptr && rect->fill == kLightTheme.accent;
  });
  REQUIRE(marked != frame.items.end());
  const Rect& row = std::get<RoundedRect>(*marked).rect;
  CHECK(row.y >= 0);
  CHECK(row.y + row.height <= 100);
  // The arrows go on from there.
  Down(window, Key::kDown);
  CHECK(selected.Peek() == 88);
}

TEST_CASE("a sidebar marks its selected row with a round fill and a bar") {
  const auto marks_in = [](RowStyle style) {
    const Selection selected{1};
    TestWindow window(ListView(Ints{0, 1, 2}, std::identity(),
                               [](const Signal<int>&) {
                                 return Element(
                                   std::make_unique<Probe>(Size{.width = 10, .height = 40}));
                               },
                               {.selected = selected, .row_style = style}));
    std::vector<RoundedRect> marks;
    for (const FrameItem& item : window.Paint(200, 200).items) {
      const auto* rect = std::get_if<RoundedRect>(&item);
      if (rect != nullptr && rect->fill.alpha > 0) {
        marks.push_back(*rect);
      }
    }
    return marks;
  };
  const std::vector<RoundedRect> marks = marks_in(RowStyle::kSidebar);
  REQUIRE(marks.size() == 2);
  CHECK(marks[0].rect == Rect{0, 42, 200, 36});
  CHECK(marks[0].radius == style::kRoundedRowRadius);
  CHECK(marks[0].fill == kLightTheme.selected_row);
  CHECK(marks[1].rect == Rect{8, 52, 3, 16});
  CHECK(marks[1].fill == kLightTheme.accent);

  const std::vector<RoundedRect> without_bar = marks_in(RowStyle::kRounded);
  REQUIRE(without_bar.size() == 1);
  CHECK(without_bar[0].rect == marks[0].rect);
  CHECK(without_bar[0].radius == marks[0].radius);
  CHECK(without_bar[0].fill == kLightTheme.accent);

  const std::vector<RoundedRect> pale = marks_in(RowStyle::kPale);
  REQUIRE(pale.size() == 1);
  CHECK(pale[0].rect == marks[0].rect);
  CHECK(pale[0].radius == marks[0].radius);
  CHECK(pale[0].fill == kLightTheme.selected_row);
}

TEST_CASE(
  "what is in a selected row gets the colors that show on the accent, but not on a pale one") {
  const auto colors_in = [](RowStyle style) {
    TestWindow window(ListView(Ints{0, 1, 2}, std::identity(),
                               [](const Signal<int>&) {
                                 return Row({}, Text("a"),
                                            Text("b", {.color = ThemeColor::kSecondaryText}),
                                            Text("c", {.color = kRed}));
                               },
                               {.selected = Selection{1}, .row_style = style}));
    std::vector<Color> colors;
    for (const GlyphRun& run : Runs(window.Paint(200, 200))) {
      colors.push_back(run.color);
    }
    return colors;
  };
  const Color text = kLightTheme.text;
  const Color secondary = kLightTheme.secondary_text;
  const Color on = kLightTheme.on_accent;
  CHECK(colors_in(RowStyle::kPlain) ==
        std::vector{text, secondary, kRed, on, on, kRed, text, secondary, kRed});
  for (const RowStyle style : {RowStyle::kSidebar, RowStyle::kPale}) {
    CHECK(colors_in(style) ==
          std::vector{text, secondary, kRed, text, secondary, kRed, text, secondary, kRed});
  }
}

TEST_CASE("a list in a selected row marks its own selected row so that it can be read") {
  TestWindow window(ListView(Ints{0}, std::identity(),
                             [](const Signal<int>&) {
                               return Box({.height = 60},
                                          ListView(Ints{0, 1}, std::identity(),
                                                   [](const Signal<int>&) { return Text("a"); },
                                                   {.selected = Selection{0}}));
                             },
                             {.selected = Selection{0}}));
  const Frame frame = window.Paint();
  const Theme inner = OnAccent(kLightTheme);
  CHECK(Filled(frame, kLightTheme.accent).size() == 1);
  CHECK(Filled(frame, inner.selected_row).size() == 1);
  CHECK(Runs(frame).at(0).color == inner.text);
}

TEST_CASE("the indicator has an edge while a row is filled with the accent color") {
  Numbers numbers(Range(100));
  CHECK(Filled(numbers.Paint(), kLightTheme.background).empty());
  numbers.selected.set(1);
  const std::vector<Rect> edges = Filled(numbers.Paint(), kLightTheme.background);
  REQUIRE(edges.size() == 1);
  CHECK(edges[0].width == style::kScrollbarWidth + 2);
}

// The rows that are highlighted under the pointer.
std::vector<RoundedRect> Hovered(const Frame& frame) {
  std::vector<RoundedRect> found;
  for (const FrameItem& item : frame.items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->fill == kLightTheme.hovered_row) {
      found.push_back(*rect);
    }
  }
  return found;
}

void MoveTo(TestWindow& window, float x, float y) {
  window.root.OnPointer({.action = PointerAction::kMove, .position = {.x = x, .y = y}});
}

TEST_CASE("a ListView highlights the row under the pointer") {
  Numbers numbers(Range(100));
  numbers.Paint();
  const auto hovered = [&] { return Hovered(numbers.Paint()); };
  MoveTo(*numbers.window, 10, 40);
  REQUIRE(hovered().size() == 1);
  CHECK(hovered()[0].rect == Rect{0, 30, 200, 30});

  // Only another row asks for a frame.
  const int before = numbers.window->host.invalidations;
  MoveTo(*numbers.window, 12, 45);
  CHECK(numbers.window->host.invalidations == before);
  MoveTo(*numbers.window, 12, 65);
  CHECK(numbers.window->host.invalidations == before + 1);

  // The rows move under a resting pointer.
  numbers.Scroll(30);
  REQUIRE(hovered().size() == 1);
  CHECK(hovered()[0].rect == Rect{0, 60, 200, 30});
  numbers.items.set({7});
  CHECK(hovered().empty());
  numbers.items.set(Range(100));
  CHECK(hovered().size() == 1);

  // A selected row keeps its color.
  Press(*numbers.window, 12, 65);
  Release(*numbers.window, 12, 65);
  CHECK(hovered().empty());

  MoveTo(*numbers.window, 12, 5);
  CHECK(hovered().size() == 1);
  MoveTo(*numbers.window, 198, 5);  // The scrollbar.
  CHECK(hovered().empty());
  MoveTo(*numbers.window, 12, 5);
  numbers.window->root.OnPointer({.action = PointerAction::kLeave});
  CHECK(hovered().empty());
}

TEST_CASE("a row stays highlighted while the pointer is over a button in it") {
  Numbers numbers(Range(100));
  numbers.content = [](int) { return Button({.label = "Button"}); };
  numbers.window->root.Invalidate();
  numbers.Paint();
  MoveTo(*numbers.window, 10, 10);
  CHECK(Hovered(numbers.Paint()).size() == 1);
  numbers.window->root.OnPointer({.action = PointerAction::kLeave});
  CHECK(Hovered(numbers.Paint()).empty());
}

TEST_CASE("the highlight goes with the row whose button is under the pointer") {
  Numbers numbers(Range(100));
  numbers.content = [](int) { return Button({.label = "Button"}); };
  numbers.items.set({});
  numbers.Paint();
  numbers.items.set(Range(100));
  numbers.Paint();
  MoveTo(*numbers.window, 10, 10);
  const std::vector<RoundedRect> first = Hovered(numbers.Paint());
  REQUIRE(first.size() == 1);
  // The row and its button are destroyed, and another one is there.
  numbers.Scroll(1000);
  const std::vector<RoundedRect> hovered = Hovered(numbers.Paint());
  CHECK_FALSE(numbers.rows.contains(0));
  REQUIRE(hovered.size() == 1);
  CHECK(hovered[0].rect.y <= 10);
  CHECK(hovered[0].rect.y + hovered[0].rect.height > 10);
  numbers.items.set({});
  CHECK(Hovered(numbers.Paint()).empty());
}

TEST_CASE("a drag of the scrollbar highlights no row") {
  Numbers numbers(Range(100));
  numbers.Paint();
  Press(*numbers.window, 196, 8);
  MoveTo(*numbers.window, 10, 50);
  CHECK(Hovered(numbers.Paint()).empty());
  Release(*numbers.window, 10, 50);
  CHECK(Hovered(numbers.Paint()).size() == 1);
}

TEST_CASE("a dialog over a ListView takes the highlight away until it closes") {
  const Signal<bool> open{false};
  TestWindow window(
    Column({},
           Grow(ListView(Ints{0, 1}, std::identity(),
                         [](const Signal<int>&) {
                           return Element(std::make_unique<Probe>(Size{.width = 10, .height = 30}));
                         },
                         {.selected = Selection{std::nullopt}})),
           Dialog({.open = open}, [] { return Text("message"); })));
  window.Paint();
  MoveTo(window, 10, 10);
  CHECK(Hovered(window.Paint()).size() == 1);
  open.set(true);
  CHECK(Hovered(window.Paint()).empty());
  open.set(false);
  CHECK(Hovered(window.Paint()).size() == 1);
}

TEST_CASE("the list of a popup has no highlight beside its selected row") {
  TestWindow window(
    Select({.items = std::vector<std::string>{"a", "b", "c"}, .selected = Signal<int>{0}}));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 10, 10);
  Release(window, 10, 10);
  REQUIRE(window.host.popups.size() == 1);
  TestWindow popup(std::move(window.host.popups.back().content));
  popup.root.set_popup();
  popup.root.OnFocusChange(true);
  popup.Paint();
  MoveTo(popup, 20, 15);
  popup.Paint();
  Down(popup, Key::kDown);
  const Frame frame = popup.Paint();
  CHECK(Filled(frame, kLightTheme.accent).size() == 1);
  CHECK(Hovered(frame).empty());
}

// Two rows, 40 high, that can be swiped to both sides, of which the first is selected.
Element SwipedRows() {
  return ListView(Ints{0, 1}, std::identity(),
                  [](const Signal<int>&) {
                    return ContextMenu(
                      Swipeable({.leading = {{.label = "b", .color = kRed}},
                                 .trailing = {{.label = "a", .color = ThemeColor::kAccent}}},
                                Element(std::make_unique<Probe>(Size{.width = 10, .height = 40}))),
                      [] { return std::vector<MenuItem>{}; });
                  },
                  {.selected = Selection{0}});
}

TEST_CASE("the fill of a selected row goes along with a swipe, and back") {
  TestWindow window(SwipedRows());
  CHECK(Filled(window.Paint(), kLightTheme.accent) == std::vector{Rect{0, 0, 200, 40}});
  Press(window, 150, 10);
  MoveTo(window, 100, 10);
  std::vector<Rect> filled = Filled(window.Paint(), kLightTheme.accent);
  // The row, and the action in the usual colors.
  REQUIRE(filled.size() == 2);
  CHECK(filled[0] == Rect{-50, 0, 200, 40});
  CHECK(filled[1].x == 150 + style::kSwipeActionGap);

  // Too short to stay open.
  MoveTo(window, 130, 10);
  Release(window, 130, 10);
  window.host.now += std::chrono::milliseconds(50);
  filled = Filled(window.Paint(), kLightTheme.accent);
  REQUIRE_FALSE(filled.empty());
  CHECK(filled[0].x < 0);
  CHECK(filled[0].x > -20);
  window.host.now += std::chrono::seconds(1);
  CHECK(Filled(window.Paint(), kLightTheme.accent) == std::vector{Rect{0, 0, 200, 40}});

  Press(window, 50, 10);
  MoveTo(window, 90, 10);
  CHECK(Filled(window.Paint(), kLightTheme.accent) == std::vector{Rect{40, 0, 200, 40}});
}

TEST_CASE("the highlight under the pointer goes along with a swipe") {
  TestWindow window(SwipedRows());
  window.Paint();
  MoveTo(window, 100, 50);
  REQUIRE(Hovered(window.Paint()).size() == 1);
  window.root.OnScroll({.position = {.x = 100, .y = 50}, .delta = {.x = 40}, .fingers = true});
  const std::vector<RoundedRect> hovered = Hovered(window.Paint());
  REQUIRE(hovered.size() == 1);
  CHECK(hovered[0].rect == Rect{-40, 40, 200, 40});
}

TEST_CASE("rows that cannot be selected are not highlighted") {
  Numbers numbers(Range(100), false);
  numbers.Paint();
  MoveTo(*numbers.window, 10, 10);
  CHECK(Hovered(numbers.Paint()).empty());

  TestWindow window(ListView(Ints{0, 1}, std::identity(),
                             [](const Signal<int>&) {
                               return Element(
                                 std::make_unique<Probe>(Size{.width = 10, .height = 30}));
                             },
                             {.selected = Selection{std::nullopt},
                              .selectable = [](int item) { return item != 0; },
                              .row_style = RowStyle::kRounded}));
  window.Paint();
  MoveTo(window, 10, 10);
  CHECK(Hovered(window.Paint()).empty());
  MoveTo(window, 10, 40);
  const std::vector<RoundedRect> hovered = Hovered(window.Paint());
  REQUIRE(hovered.size() == 1);
  CHECK(hovered[0].radius == style::kRoundedRowRadius);
}

TEST_CASE("typing into a text field in a row does not select rows") {
  const Signal<std::string> text("");
  const Selection selected{std::nullopt};
  TestWindow window(ListView(Ints{0, 1}, std::identity(),
                             [text](const Signal<int>&) { return TextField({.value = text}); },
                             {.selected = selected, .text = [](int) { return std::string("a"); }}));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 5, 5);
  Release(window, 5, 5);
  window.root.OnKey({.text = "a"});
  CHECK(text.Peek() == "a");
  CHECK(selected.Peek() == std::nullopt);
}

// Rows with a menu of their own, but for every third item, in a list with a menu.
struct MenuNumbers {
  MenuNumbers() : numbers(Range(100)) {
    numbers.content = [this](int item) {
      Element row(std::make_unique<Probe>(Size{.width = 10, .height = 30}));
      if (item % 3 == 2) {
        return row;
      }
      return ContextMenu(std::move(row), [this, item] {
        asked.push_back(item);
        return std::vector<MenuItem>{{.label = "open"}};
      });
    };
    numbers.Paint();
  }

  // Returns the anchor of the menu that opened, which is closed again.
  Rect Anchor() {
    TestHost& host = numbers.window->host;
    REQUIRE_FALSE(host.popups.empty());
    const Rect anchor = host.popups.back().anchor;
    numbers.window->root.OnPopupClosed();
    host.popups.clear();
    return anchor;
  }
  void RightClick(float y) {
    Send(*numbers.window, PointerAction::kPress, 10, y, PointerButton::kSecondary);
  }

  Numbers numbers;
  std::vector<int> asked;
};

TEST_CASE("a press on a row selects it, without scrolling, and opens its menu") {
  MenuNumbers f;
  f.RightClick(95);  // Partly in view.
  CHECK(f.numbers.selected.Peek() == 3);
  CHECK(f.asked == Ints{3});
  CHECK(f.Anchor() == Rect{.x = 10, .y = 95, .width = 1, .height = 1});
  f.numbers.Paint();
  CHECK(f.numbers.Y(0) == 0);
}

TEST_CASE("the Menu key opens the menu of the selected row, which is scrolled to") {
  MenuNumbers f;
  Down(*f.numbers.window, Key::kTab);
  Down(*f.numbers.window, Key::kMenu);
  CHECK(f.asked.empty());  // No row is selected.
  f.numbers.selected.set(51);
  f.numbers.Paint();
  f.numbers.Scroll(-10000);
  f.numbers.Paint();
  Down(*f.numbers.window, Key::kMenu);
  CHECK(f.asked == Ints{51});
  // At the bottom, as it came from below.
  CHECK(f.Anchor() == Rect{.y = 70, .width = 200, .height = 30});
  f.numbers.Paint();
  CHECK(f.numbers.Y(51) == 70);
}

TEST_CASE("a row without a menu leaves the request to the menu around the list") {
  int asked = 0;
  std::vector<int> items = Range(10);
  const Selection selected{std::nullopt};
  TestWindow window(ContextMenu(
    ListView(
      items, [](int item) { return item; },
      [](const Signal<int>&) { return Probed(10, 30).element; }, {.selected = selected}),
    [&asked] {
      ++asked;
      return std::vector<MenuItem>{{.label = "new"}};
    }));
  window.root.OnFocusChange(true);
  window.Paint();
  Send(window, PointerAction::kPress, 10, 40, PointerButton::kSecondary);
  CHECK(selected.Peek() == 1);
  CHECK(asked == 1);
  window.root.OnPopupClosed();
  Down(window, Key::kMenu);
  CHECK(asked == 2);
  // At the selected row: the list may be as large as the screen, with no room beside it.
  CHECK(window.host.popups.back().anchor == Rect{.y = 30, .width = 200, .height = 30});
}

TEST_CASE("a menu around a list without a selected row opens at the corner of the list") {
  std::vector<int> items = Range(10);
  TestWindow window(ContextMenu(ListView(
                                  items, [](int item) { return item; },
                                  [](const Signal<int>&) { return Probed(10, 30).element; },
                                  {.selected = Selection{std::nullopt}}),
                                [] { return std::vector<MenuItem>{{.label = "new"}}; }));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  Down(window, Key::kMenu);
  REQUIRE(window.host.popups.size() == 1);
  CHECK(window.host.popups[0].anchor == Rect{.width = 1, .height = 1});
}

TEST_CASE("the menu of a row closes when its row is scrolled away") {
  MenuNumbers f;
  f.RightClick(10);
  f.numbers.Scroll(200);
  f.numbers.Paint();
  CHECK(f.numbers.window->host.popups_closed == 1);
}

// A window of 200 by 100 with rows of 30, of which the multiples of 3 are headings.
struct Headed {
  explicit Headed(int count)
      : window(ContextMenu(ListView(
                             Range(count), [](int item) { return item; },
                             [](const Signal<int>& item) {
                               return Box({.height = 30}, Text(std::to_string(item.Peek())));
                             },
                             {.selected = selected,
                              .on_activate = [this](int item) { activated.push_back(item); },
                              .text = [](int item) { return std::to_string(item); },
                              .selectable = [](int item) { return item % 3 != 0; }}),
                           [this] {
                             asked.push_back(selected.Peek().value_or(-1));
                             return std::vector<MenuItem>{};
                           })) {
    window.root.OnFocusChange(true);
    Down(window, Key::kTab);
    window.Paint();
  }

  // Selects with the arrow, page and end keys.
  std::optional<int> After(Key key) {
    Down(window, key);
    window.Paint();
    return selected.Peek();
  }

  Selection selected{std::nullopt};
  Ints activated;
  Ints asked;
  TestWindow window;
};

TEST_CASE("rows that cannot be selected are passed over by the pointer, the keys and typing") {
  Headed list(9);
  Send(list.window, PointerAction::kPress, 5, 5, PointerButton::kPrimary);
  Release(list.window, 5, 5);
  CHECK(list.selected.Peek() == std::nullopt);
  CHECK(list.After(Key::kDown) == 1);
  CHECK(list.After(Key::kDown) == 2);
  CHECK(list.After(Key::kDown) == 4);
  CHECK(list.After(Key::kUp) == 2);
  CHECK(list.After(Key::kEnd) == 8);
  CHECK(list.After(Key::kHome) == 1);
  list.window.root.OnKey({.text = "3"});
  CHECK(list.selected.Peek() == 1);

  // The app may select one all the same, but it is not activated.
  list.selected.set(3);
  list.window.Paint();
  Down(list.window, Key::kEnter);
  CHECK(list.activated.empty());
  CHECK(list.After(Key::kDown) == 4);
  Down(list.window, Key::kEnter);
  CHECK(list.activated == Ints{4});
}

TEST_CASE("a request for a menu on a heading leaves the selection") {
  Headed list(9);
  list.selected.set(2);
  list.window.Paint();
  Send(list.window, PointerAction::kPress, 5, 5, PointerButton::kSecondary);
  CHECK(list.asked == Ints{2});
  Send(list.window, PointerAction::kPress, 5, 35, PointerButton::kSecondary);
  CHECK(list.asked == Ints{2, 1});
}

TEST_CASE("the keys show the headings above the first row again") {
  // One heading or two.
  for (const int headings : {1, 2}) {
    CAPTURE(headings);
    const Selection selected{std::nullopt};
    std::map<int, RowProbe*> rows;
    TestWindow window(ListView(
      Range(30), std::identity(),
      [&rows](const Signal<int>& item) {
        return Element(std::make_unique<RowProbe>(&rows, item.Peek(), 30));
      },
      {.selected = selected, .selectable = [headings](int item) { return item >= headings; }}));
    window.root.OnFocusChange(true);
    Down(window, Key::kTab);
    window.Paint();
    const auto top = [&](int item) {
      REQUIRE(rows.contains(item));
      return rows.at(item)->PlaceInWindow(rows.at(item)->bounds()).y;
    };
    const auto press = [&](Key key) {
      Down(window, key);
      window.Paint();
    };
    press(Key::kEnd);
    press(Key::kHome);
    CHECK(selected.Peek() == headings);
    CHECK(top(0) == 0);
    // Step by step, and then again from the first row.
    selected.set(headings + 1);
    window.Paint();
    window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 100}});
    window.Paint();
    press(Key::kUp);
    CHECK(top(0) == 0);
    window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 10}});
    window.Paint();
    press(Key::kUp);
    CHECK(top(0) == 0);
    // Without room for both, the selected row comes first.
    window.Paint(200, 25);
    press(Key::kEnd);
    window.Paint(200, 25);
    Down(window, Key::kHome);
    window.Paint(200, 25);
    CHECK(top(headings) == 0);
  }
}

TEST_CASE("the wheel glides through rows that are made on the way, until a row is selected") {
  Numbers numbers(Range(1000));
  numbers.Paint();
  const auto turn = [&] {
    numbers.window->root.OnScroll(
      {.position = {.x = 10, .y = 10}, .delta = {.y = 480}, .wheel = true});
  };
  const auto frames = [&](int count) {
    for (int i = 0; i < count; ++i) {
      numbers.window->host.now += std::chrono::milliseconds(10);
      numbers.Paint();
    }
  };
  turn();
  frames(3);
  CHECK(numbers.Shown().front() > 0);
  CHECK(numbers.Shown().front() < 16);
  frames(15);
  CHECK(numbers.Y(16) == doctest::Approx(0).epsilon(0.02));
  turn();
  frames(3);
  numbers.selected.set(500);
  frames(15);
  CHECK(numbers.Y(500) == 70);
}

constexpr KeyModifiers kShift{.shift = true};
constexpr KeyModifiers kCtrl{.control = true};
constexpr KeyModifiers kCtrlShift{.shift = true, .control = true};

// A window of 200 by 300 with a list of numbers, of which several can be selected, in rows of 30.
// The multiples of 100 above 0 are headings.
struct Many {
  explicit Many(Ints list) : items(std::move(list)) { Open(); }

  void Open() {
    std::unique_ptr<Widget> made =
      ListView(
        items, [](int item) { return item; },
        [this](const Signal<int>& item) {
          return Element(std::make_unique<RowProbe>(&rows, item.Peek(), 30));
        },
        {.selection = selection,
         .on_activate = [this](int item) { activated.push_back(item); },
         .text = [](int item) { return std::to_string(item); },
         .selectable = [](int item) { return item == 0 || item % 100 != 0; },
         .handle = handle})
        .Take();
    widget = made.get();
    window.emplace(Element(std::move(made)));
    window->root.OnFocusChange(true);
    Paint();
  }

  Frame Paint() { return window->Paint(200, 300); }
  float Y(int item) const {
    REQUIRE(rows.contains(item));
    return rows.at(item)->bounds().y - widget->scroll_offset().y;
  }
  // Presses the primary button, or `button`, on the row of `item`, which must be in view.
  void Click(int item, KeyModifiers held = {}, int clicks = 1,
             PointerButton button = PointerButton::kPrimary) {
    const Point at{.x = 5, .y = Y(item) + 15};
    window->root.OnPointer({.action = PointerAction::kPress,
                            .position = at,
                            .button = button,
                            .modifiers = held,
                            .clicks = clicks});
    window->root.OnPointer(
      {.action = PointerAction::kRelease, .position = at, .button = button, .modifiers = held});
    Paint();
  }
  Ints Selected() const { return selection.Peek(); }
  void Set(Ints next) {
    items.set(std::move(next));
    Paint();
  }

  Signal<Ints> items;
  Signal<Ints> selection{Ints{}};
  ListHandle<int> handle;
  Ints activated;
  std::map<int, RowProbe*> rows;
  Widget* widget = nullptr;
  std::optional<TestWindow> window;
};

TEST_CASE("clicks with Ctrl and Shift select several rows of a ListView") {
  Many many(Range(10));
  many.Click(2);
  CHECK(many.Selected() == Ints{2});
  many.Click(5, kShift);
  CHECK(many.Selected() == Ints{2, 3, 4, 5});
  // From the same row again, the other way.
  many.Click(0, kShift);
  CHECK(many.Selected() == Ints{0, 1, 2});
  many.Click(7, kCtrl);
  CHECK(many.Selected() == Ints{0, 1, 2, 7});
  many.Click(1, kCtrl);
  CHECK(many.Selected() == Ints{0, 2, 7});
  // The range starts at the row of the last click with Ctrl.
  many.Click(3, kCtrlShift);
  CHECK(many.Selected() == Ints{0, 1, 2, 3, 7});
  many.Click(4);
  CHECK(many.Selected() == Ints{4});
  many.Click(4, kCtrl);
  CHECK(many.Selected().empty());
  CHECK(many.activated.empty());
}

TEST_CASE("a range starts at the clicked row if there is no other") {
  Many many(Range(10));
  many.Click(5, kShift);
  CHECK(many.Selected() == Ints{5});
  many.Click(7, kShift);
  CHECK(many.Selected() == Ints{7});
}

TEST_CASE("only a double click without Ctrl and Shift activates a row among several") {
  Many many(Range(10));
  many.Click(2);
  many.Click(4, kCtrl);
  many.Click(4, {}, 2);
  CHECK(many.activated == Ints{4});
  CHECK(many.Selected() == Ints{4});
  many.Click(5, kCtrl, 2);
  many.Click(6, kShift, 2);
  CHECK(many.activated == Ints{4});
}

TEST_CASE("a range of rows leaves out the headings") {
  Many many({98, 99, 100, 101, 102});
  many.Click(100);
  CHECK(many.Selected().empty());
  many.Click(99);
  many.Click(101, kShift);
  CHECK(many.Selected() == Ints{99, 101});
}

TEST_CASE("a ListView paints every selected row") {
  Many many(Range(100));
  many.selection.set({1, 3, 50});
  const Frame frame = many.Paint();
  const std::vector<Rect> filled = Filled(frame, kLightTheme.accent);
  REQUIRE(filled.size() == 2);
  CHECK(filled[0].y == 30);
  CHECK(filled[1].y == 90);
}

TEST_CASE("the app selects several rows, and the list scrolls to the first one") {
  Many many(Range(100));
  many.selection.set({60, 50});
  many.Paint();
  CHECK(many.Y(50) == 270);
  // The row where the keys are is still selected: nothing moves.
  many.selection.set({50, 90});
  many.Paint();
  CHECK(many.Y(50) == 270);
  many.selection.set({});
  many.Paint();
  CHECK(many.Y(50) == 270);
  many.selection.set({90, 80});
  many.Paint();
  CHECK(many.Y(80) == 270);
}

TEST_CASE("the app adds items and selects one of them at once") {
  Many many(Range(20));
  many.Click(1);
  {
    const Batch batch;
    Ints next = Range(20);
    next.push_back(1000);
    many.items.set(next);
    many.selection.set({1000});
  }
  many.Paint();
  CHECK(many.Y(1000) == 270);
}

TEST_CASE("selecting with the pointer does not scroll to the first selected row") {
  Many many(Range(100));
  many.Click(2);
  many.window->root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 600}});
  many.Paint();
  const float y = many.Y(22);
  // The row where the keys are is no longer selected, but others are.
  many.Click(22, kCtrl);
  many.Click(22, kCtrl);
  CHECK(many.Selected() == Ints{2});
  CHECK(many.Y(22) == y);
}

TEST_CASE("a range starts from its item wherever that goes") {
  Many many(Range(10));
  many.Click(3);
  many.Set({7, 0, 1, 2, 9, 4, 5, 3, 6, 8});
  CHECK(many.Selected() == Ints{3});
  many.Click(5, kShift);
  CHECK(many.Selected() == Ints{5, 3});
  // Its item is gone: the next one that stays takes its place, without being selected.
  many.Click(2);
  many.Set({7, 0, 1, 4, 5, 6, 8});
  CHECK(many.Selected() == Ints{2});
  many.Click(5, kShift);
  CHECK(many.Selected() == Ints{4, 5});
}

TEST_CASE("a range starts from its item also when that of the current row goes") {
  Many many(Range(10));
  many.Click(2);
  many.Click(5, kShift);
  many.Set({0, 1, 2, 3, 4, 6, 7, 8, 9});
  many.Click(8, kShift);
  CHECK(many.Selected() == Ints{2, 3, 4, 6, 7, 8});
}

TEST_CASE("items that come and go leave the current row and the view if others are selected") {
  Many many(Range(10));
  Down(*many.window, Key::kTab);
  many.Click(1);
  many.Click(2, kCtrl);
  Down(*many.window, Key::kDown, kCtrl);
  SUBCASE("added") { many.Set(Range(50)); }
  SUBCASE("in another order") { many.Set({9, 8, 7, 6, 5, 4, 2, 1, 0, 3}); }
  Down(*many.window, Key::kEnter);
  CHECK(many.activated == Ints{3});
  CHECK(many.Selected() == Ints{1, 2});
  CHECK(Filled(many.Paint(), kLightTheme.accent).size() == 2);
}

TEST_CASE("the current row does not go to a heading when its item is gone") {
  Many many({98, 99, 100, 101});
  Down(*many.window, Key::kTab);
  many.Click(99);
  many.Set({98, 100, 101});
  Down(*many.window, Key::kEnter);
  CHECK(many.activated == Ints{101});
}

TEST_CASE("a selected item that a filter hides stays selected until the user selects anew") {
  Many many(Range(10));
  many.Click(2);
  many.Click(3, kCtrl);
  const Ints filtered{0, 1, 2, 4, 5};
  many.Set(filtered);
  CHECK(many.Selected() == Ints{2, 3});
  many.Set(Range(10));
  CHECK(Filled(many.Paint(), kLightTheme.accent).size() == 2);
  // Ctrl keeps what is hidden, after the others.
  many.Set(filtered);
  many.Click(5, kCtrl);
  CHECK(many.Selected() == Ints{2, 5, 3});
  many.Click(1, kCtrlShift);
  CHECK(many.Selected() == Ints{1, 2, 4, 5, 3});
  // A click or a range with Shift does not.
  many.Click(4, kShift);
  CHECK(many.Selected() == Ints{4, 5});
  many.Click(0, kCtrl);
  many.selection.set({3, 1});
  many.Click(2);
  CHECK(many.Selected() == Ints{2});
}

TEST_CASE("a press for a menu keeps a selection that its row is part of") {
  Many many(Range(10));
  many.Click(2);
  many.Click(5, kShift);
  many.Click(3, {}, 1, PointerButton::kSecondary);
  CHECK(many.Selected() == Ints{2, 3, 4, 5});
  many.Click(7, {}, 1, PointerButton::kSecondary);
  CHECK(many.Selected() == Ints{7});
  // It is where a range starts now.
  many.Click(8, kShift);
  CHECK(many.Selected() == Ints{7, 8});
}

TEST_CASE("Ctrl and Shift do nothing to a ListView with one selected row") {
  Numbers numbers(Range(10));
  numbers.Paint();
  for (const KeyModifiers held : {kCtrl, kShift}) {
    numbers.window->root.OnPointer({.action = PointerAction::kPress,
                                    .position = {.x = 5, .y = 35},
                                    .button = PointerButton::kPrimary,
                                    .modifiers = held,
                                    .clicks = 2});
    CHECK(numbers.selected.Peek() == 1);
  }
  CHECK(numbers.activated == Ints{1, 1});
}

TEST_CASE("the keys select several rows of a ListView") {
  Many many(Range(100));
  Down(*many.window, Key::kTab);
  const auto press = [&](Key key, KeyModifiers held = {}) {
    Down(*many.window, key, held);
    many.Paint();
    return many.Selected();
  };
  CHECK(press(Key::kDown) == Ints{0});
  CHECK(press(Key::kDown) == Ints{1});
  CHECK(press(Key::kDown, kShift) == Ints{1, 2});
  CHECK(press(Key::kDown, kShift) == Ints{1, 2, 3});
  CHECK(press(Key::kUp, kShift) == Ints{1, 2});
  CHECK(press(Key::kHome, kShift) == Ints{0, 1});
  // Ctrl only moves, and Space with it adds or removes.
  CHECK(press(Key::kDown, kCtrl) == Ints{0, 1});
  CHECK(press(Key::kDown, kCtrl) == Ints{0, 1});
  CHECK(press(Key::kDown, kCtrl) == Ints{0, 1});
  CHECK(press(Key::kSpace, kCtrl) == Ints{0, 1, 3});
  CHECK(press(Key::kSpace, kCtrl) == Ints{0, 1});
  CHECK(press(Key::kSpace, kCtrl) == Ints{0, 1, 3});
  CHECK(press(Key::kDown, kCtrl) == Ints{0, 1, 3});
  CHECK(press(Key::kDown, kCtrl) == Ints{0, 1, 3});
  CHECK(press(Key::kDown, kShift) == Ints{3, 4, 5, 6});
  CHECK(press(Key::kHome) == Ints{0});
  CHECK(press(Key::kPageDown, kShift).size() == 10);
  CHECK(press(Key::kPageUp) == Ints{0});
  CHECK(press(Key::kDown, kCtrl) == Ints{0});
  CHECK(press(Key::kSpace, kCtrl) == Ints{0, 1});
  CHECK(press(Key::kDown, kCtrl) == Ints{0, 1});
  CHECK(press(Key::kDown, kCtrl) == Ints{0, 1});
  CHECK(press(Key::kDown, kCtrlShift) == Ints{0, 1, 2, 3, 4});
  CHECK(press(Key::kEnd, kShift).size() == 99);
  CHECK(many.Y(99) == 270);
  CHECK(press(Key::kA, kCtrl) == Range(100));
  CHECK(press(Key::kDown) == Ints{99});
}

TEST_CASE("Shift with a key selects from where the keys were if only Ctrl has moved them") {
  Many many(Range(10));
  Down(*many.window, Key::kTab);
  Down(*many.window, Key::kDown, kCtrl);
  Down(*many.window, Key::kDown, kCtrl);
  CHECK(many.Selected().empty());
  Down(*many.window, Key::kDown, kShift);
  Down(*many.window, Key::kDown, kShift);
  CHECK(many.Selected() == Ints{1, 2, 3});
}

TEST_CASE("Enter and typing are for one row among several") {
  Many many(Range(100));
  Down(*many.window, Key::kTab);
  Down(*many.window, Key::kDown);
  Down(*many.window, Key::kDown, kShift);
  Down(*many.window, Key::kEnter);
  CHECK(many.activated == Ints{1});
  CHECK(many.Selected() == Ints{0, 1});
  many.window->root.OnKey({.text = "4"});
  many.window->root.OnKey({.text = "2"});
  many.Paint();
  CHECK(many.Selected() == Ints{42});
  Down(*many.window, Key::kDown, kShift);
  CHECK(many.Selected() == Ints{42, 43});
}

TEST_CASE("the keys leave the headings out of ranges and of all rows") {
  Many many({98, 99, 100, 101, 102});
  Down(*many.window, Key::kTab);
  Down(*many.window, Key::kDown);
  Down(*many.window, Key::kEnd, kShift);
  CHECK(many.Selected() == Ints{98, 99, 101, 102});
  Down(*many.window, Key::kHome);
  Down(*many.window, Key::kA, kCtrl);
  CHECK(many.Selected() == Ints{98, 99, 101, 102});
}

TEST_CASE("Select all keeps the selected items that a filter hides") {
  Many many(Range(5));
  many.Click(2);
  many.Set({0, 1, 3});
  Down(*many.window, Key::kA, kCtrl);
  CHECK(many.Selected() == Ints{0, 1, 3, 2});
  Down(*many.window, Key::kDown);
  CHECK(many.Selected().size() == 1);
}

TEST_CASE("keys with Alt or Super, and with Ctrl in a single selection, are left alone") {
  Many many(Range(10));
  Down(*many.window, Key::kTab);
  Down(*many.window, Key::kDown);
  Down(*many.window, Key::kDown, {.alt = true});
  Down(*many.window, Key::kA, {.super = true});
  Down(*many.window, Key::kEnter, kCtrl);
  CHECK(many.Selected() == Ints{0});
  CHECK(many.activated.empty());

  Numbers numbers(Range(10));
  numbers.Paint();
  Down(*numbers.window, Key::kTab);
  numbers.selected.set(2);
  numbers.Paint();
  for (const Key key : {Key::kDown, Key::kSpace, Key::kA, Key::kEnter}) {
    Down(*numbers.window, key, kCtrl);
  }
  CHECK(numbers.selected.Peek() == 2);
  CHECK(numbers.activated.empty());
}

TEST_CASE("Ctrl+Space needs a row that can be selected, and shows it") {
  Many many(Range(200));
  Down(*many.window, Key::kTab);
  Down(*many.window, Key::kDown, kCtrl);
  many.Paint();
  many.window->root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 900}});
  many.Paint();
  Down(*many.window, Key::kSpace, kCtrl);
  many.Paint();
  CHECK(many.Selected() == Ints{0});
  CHECK(many.Y(0) == 0);
  Down(*many.window, Key::kA, kCtrlShift);
  CHECK(many.Selected() == Ints{0});
  // Only the app can select a heading.
  many.selection.set({100});
  Down(*many.window, Key::kSpace, kCtrl);
  CHECK(many.Selected() == Ints{100});
}

TEST_CASE("a change of the selection or of the current row asks for a frame") {
  Many many(Range(10));
  Down(*many.window, Key::kTab);
  many.Click(2);
  const auto asks = [&many](Key key) {
    many.Paint();
    const int before = many.window->host.invalidations;
    Down(*many.window, key, kCtrl);
    return many.window->host.invalidations > before;
  };
  CHECK(asks(Key::kDown));
  CHECK(asks(Key::kSpace));
  CHECK(asks(Key::kA));
}

// Where the focus ring is drawn.
std::vector<Rect> Rings(const Frame& frame) {
  std::vector<Rect> rings;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item);
        rect != nullptr && rect->border_color == kLightTheme.ring) {
      rings.push_back(rect->rect);
    }
  }
  return rings;
}

TEST_CASE("the focus ring goes around the current row among several") {
  Many many(Range(100));
  Down(*many.window, Key::kTab);
  const Rect list{.width = 200, .height = 300};
  CHECK(Rings(many.Paint()) == std::vector{list});
  Down(*many.window, Key::kDown);
  Down(*many.window, Key::kDown, kCtrl);
  CHECK(Rings(many.Paint()) == std::vector{Rect{.y = 30, .width = 200, .height = 30}});
  many.window->root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 900}});
  CHECK(Rings(many.Paint()) == std::vector{list});
}

TEST_CASE("the focus ring lies inside of a selected row, in the color of its text") {
  Many many(Range(100));
  Down(*many.window, Key::kTab);
  Down(*many.window, Key::kDown);
  std::vector<Rect> rings;
  for (const FrameItem& item : many.Paint().items) {
    const auto* rect = std::get_if<RoundedRect>(&item);
    if (rect != nullptr && rect->border_width == style::kRingWidth) {
      CHECK(rect->border_color == kLightTheme.on_accent);
      rings.push_back(rect->rect);
    }
  }
  CHECK(rings == std::vector{Rect{.x = 2, .y = 2, .width = 196, .height = 26}});
}

TEST_CASE("the keys go on from the current row, which follows its item") {
  Many many(Range(10));
  Down(*many.window, Key::kTab);
  many.Click(3);
  many.Set({7, 0, 1, 2, 9, 4, 5, 3, 6, 8});
  Down(*many.window, Key::kDown);
  CHECK(many.Selected() == Ints{6});
  // Its item is gone: the next one that stays takes its place, or else the last one.
  many.Set({7, 0, 1, 2, 9, 4, 5, 3, 8});
  Down(*many.window, Key::kEnter);
  CHECK(many.activated == Ints{8});
  CHECK(many.Selected() == Ints{6});  // Hidden, not moved to that row.
  many.Set({7, 0, 1});
  Down(*many.window, Key::kEnter);
  CHECK(many.activated == Ints{8, 1});
}

TEST_CASE("the app moves the keys only if their row is not selected") {
  Many many(Range(10));
  Down(*many.window, Key::kTab);
  many.Click(3);
  many.selection.set({1, 3});
  Down(*many.window, Key::kEnter);
  many.selection.set({});
  Down(*many.window, Key::kEnter);
  many.selection.set({6, 5});
  Down(*many.window, Key::kEnter);
  CHECK(many.activated == Ints{3, 3, 5});
  Down(*many.window, Key::kDown, kShift);
  CHECK(many.Selected() == Ints{5, 6});
}

TEST_CASE("the Menu key opens the menu of the current row among several") {
  Ints asked;
  const Signal<Ints> selection{Ints{}};
  TestWindow window(ListView(Range(10), std::identity(),
                             [&asked](const Signal<int>& item) {
                               return ContextMenu(Box({.height = 30}, Text("row")), [&asked, item] {
                                 asked.push_back(item.Peek());
                                 return std::vector<MenuItem>{};
                               });
                             },
                             {.selection = selection}));
  window.root.OnFocusChange(true);
  window.Paint();
  Down(window, Key::kTab);
  Down(window, Key::kDown);
  Down(window, Key::kDown, kCtrl);
  Down(window, Key::kMenu);
  CHECK(asked == Ints{1});
  CHECK(selection.Peek() == Ints{0});
}

TEST_CASE("the Menu key works where the selected row has no height") {
  const Selection selected(0);
  TestWindow window(ContextMenu(ListView(
                                  Range(10), [](int item) { return item; },
                                  [](const Signal<int>& item) {
                                    return Element(std::make_unique<Probe>(
                                      Size{.width = 10, .height = item.Peek() < 3 ? 0.0F : 30}));
                                  },
                                  {.selected = selected}),
                                [] { return std::vector<MenuItem>{{.label = "Copy"}}; }));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 10, 40);
  Release(window, 10, 40);
  selected.set(0);
  window.Paint();
  Down(window, Key::kMenu);
  CHECK(window.host.popups.size() == 1);
}

TEST_CASE("a ListView with rows without height makes only a few and opens at the top") {
  int built = 0;
  TestWindow window(ListView(
    Range(20000), [](int item) { return item; },
    [&built](const Signal<int>& /*item*/) {
      ++built;
      return Element(std::make_unique<Probe>(Size{.width = 10}));
    }));
  window.Paint();
  CHECK(built < 200);
  CHECK(window.root.GetAccessibleTree().nodes.size() < 200);
  const AccessibleTree tree = window.root.GetAccessibleTree();
  const auto first = std::ranges::find(tree.nodes, Role::kListItem, &AccessibleNode::role);
  REQUIRE(first != tree.nodes.end());
  CHECK(first->index == 0);
}

TEST_CASE("a ListHandle brings a list back to where it was") {
  Many many(Range(100));
  CHECK(many.handle.position() == ListPosition<int>{});
  many.window->root.OnScroll({.position = {5, 5}, .delta = {.y = 100}});
  many.Paint();
  const ListPosition<int> left = many.handle.position();
  CHECK(left == ListPosition<int>{.row = 3, .offset = 10});
  // Another list meanwhile, from its start.
  {
    const Batch batch;
    many.items.set({500, 501, 502, 503, 504, 505, 506, 507, 508, 509, 510, 511});
    many.handle.Restore({});
  }
  many.Paint();
  CHECK(many.Y(500) == 0);
  SUBCASE("with other rows above, and one selected") {
    Ints next = Range(100);
    next.insert(next.begin(), {201, 202});
    const Batch batch;
    many.items.set(next);
    many.selection.set({90});
    many.handle.Restore(left);
  }
  SUBCASE("asked for while the list is empty") {
    many.items.set({});
    many.handle.Restore(left);
    many.Paint();
    many.items.set(Range(100));
  }
  SUBCASE("asked for before the list is there") {
    many.items.set(Range(100));
    many.handle.Restore(left);
    many.window.reset();
    many.rows.clear();
    many.Open();
  }
  many.Paint();
  CHECK(many.Y(3) == -10);
  CHECK(many.handle.position() == left);
}

TEST_CASE("a ListHandle shows the start if its row is gone, and the end at most") {
  Many many(Range(100));
  many.handle.Restore({.row = 99});
  many.Paint();
  CHECK(many.Y(99) == 270);
  many.handle.Restore({.row = 1000, .offset = 5});
  many.Paint();
  CHECK(many.Y(0) == 0);
}

TEST_CASE("a ListHandle shows a row as selecting it does") {
  Many many(Range(100));
  many.handle.Show(50);
  many.Paint();
  CHECK(many.Y(50) == 270);
  CHECK(many.Selected().empty());
  many.handle.Show(45);
  many.Paint();
  CHECK(many.Y(50) == 270);
  many.handle.Show(1000);
  many.Paint();
  CHECK(many.Y(50) == 270);
  many.handle.Show(1);
  many.Paint();
  CHECK(many.Y(1) == 0);
}

TEST_CASE("a ListHandle stops a glide") {
  Many many(Range(100));
  many.window->root.OnScroll({.position = {5, 5}, .delta = {.y = 300}, .wheel = true});
  many.Paint();
  many.handle.Restore({.row = 50});
  many.Paint();
  many.window->host.now += std::chrono::seconds(1);
  many.Paint();
  CHECK(many.Y(50) == 0);
}

TEST_CASE("a ListHandle has the place within a high row, and none in an empty list") {
  Signal<Ints> items{Range(5)};
  const ListHandle<int> handle;
  std::map<int, RowProbe*> rows;
  TestWindow window(ListView(
    items, [](int item) { return item; },
    [&rows](const Signal<int>& item) {
      return Element(std::make_unique<RowProbe>(&rows, item.Peek(), 1000));
    },
    {.handle = handle}));
  window.Paint(200, 300);
  // Where the rows that are there do.
  for (const float offset : {300.0F, 600.0F}) {
    window.root.OnScroll({.position = {5, 5}, .delta = {.y = 300}});
    window.Paint(200, 300);
    CHECK(handle.position() == ListPosition<int>{.row = 0, .offset = offset});
  }
  handle.Restore({.row = 2, .offset = std::nanf("")});
  window.Paint(200, 300);
  CHECK(handle.position() == ListPosition<int>{.row = 2});
  items.set({});
  window.Paint(200, 300);
  CHECK(handle.position() == ListPosition<int>{});
}

TEST_CASE("a list sees what an input method was composing in one of its rows") {
  const Signal<std::string> value{std::string()};
  std::string seen;
  TestWindow window(ListView(
    std::vector<std::string>{"a"}, [](const std::string& item) { return item; },
    [value](const Signal<std::string>& /*item*/) { return TextField({.value = value}); },
    {.selected = Signal<std::optional<std::string>>("a"),
     .on_activate = [&seen, value](const std::string& /*key*/) { seen = value.Peek(); }}));
  window.root.OnFocusChange(true);
  window.Paint();
  while (window.host.text_input == nullptr) {
    Down(window, Key::kTab);
  }
  window.root.OnTextInput({.preedit = "vi\u1ec7t"});
  window.root.OnKey({.modifiers = {.shift = true}});  // Shift alone.
  CHECK(value.Peek().empty());
  Down(window, Key::kEnter);
  CHECK(seen == "vi\u1ec7t");
}

}  // namespace
}  // namespace mimikit
