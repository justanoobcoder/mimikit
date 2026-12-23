// If and For.

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/widget.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// A key that has the same hash as every other one with the same last digit.
struct Clashing {
  int value = 0;
  bool operator==(const Clashing&) const = default;
};

}  // namespace
}  // namespace mimikit

template <>
struct std::hash<mimikit::Clashing> {
  std::size_t operator()(const mimikit::Clashing& key) const {
    return static_cast<std::size_t>(key.value % 10);
  }
};

namespace mimikit {
namespace {

using Ints = std::vector<int>;
// Rows of 10 logical pixels, each as wide as its number, and what was built of them.
struct Numbers {
  Element Build(const Signal<int>& item) {
    Probed box(static_cast<float>(item.Peek()), 10);
    built.push_back(item.Peek());
    probes[item.Peek()] = box.probe;
    return std::move(box.element);
  }

  Element List(const Signal<Ints>& items) {
    return For(
      items, [](int item) { return item; },
      [this](const Signal<int>& item) { return Build(item); });
  }

  // Returns the numbers of the rows from top to bottom, as they were last arranged.
  Ints Shown(const Signal<Ints>& items) const {
    Ints shown = items.Peek();
    std::ranges::sort(shown, {}, [this](int item) { return probes.at(item)->bounds().y; });
    return shown;
  }

  Ints built;
  std::map<int, Probe*> probes;
};

TEST_CASE("an If builds its content when shown and destroys it when hidden") {
  const Signal<bool> shown(false);
  const auto held = std::make_shared<int>(0);
  int builds = 0;
  Probe* content = nullptr;
  Probed above(10, 10);
  Probed below(10, 10);
  TestWindow window(Column({.gap = 5}, std::move(above.element),
                           If(shown,
                              [&] {
                                ++builds;
                                Probed box(Text([held] { return std::to_string(*held); }));
                                content = box.probe;
                                return std::move(box.element);
                              }),
                           std::move(below.element)));
  window.Paint();
  CHECK(builds == 0);
  CHECK(below.probe->bounds().y == 15);
  shown.set(true);
  CHECK(window.host.invalidations == 1);
  window.Paint();
  CHECK(builds == 1);
  const float height = TextSize("0").height;
  CHECK(content->bounds() == Rect{.x = 0, .y = 15, .width = 200, .height = height});
  CHECK(content->parent()->bounds() == content->bounds());
  CHECK(below.probe->bounds().y == 20 + height);
  const auto owners = held.use_count();
  shown.set(false);
  CHECK(held.use_count() == owners - 1);
  window.Paint();
  CHECK(below.probe->bounds().y == 15);
  shown.set(true);
  window.Paint();
  CHECK(builds == 2);
}

TEST_CASE("an If whose condition stays the same does nothing") {
  const Signal<int> count(1);
  int builds = 0;
  TestWindow window(Column({}, If([count] { return count.get() > 0; },
                                  [&builds] {
                                    ++builds;
                                    return std::move(Probed(10, 10).element);
                                  })));
  window.Paint();
  count.set(2);
  CHECK(builds == 1);
  CHECK(window.host.invalidations == 0);
}

TEST_CASE("an If with a constant condition") {
  int builds = 0;
  const auto build = [&builds] {
    ++builds;
    return std::move(Probed(10, 10).element);
  };
  TestWindow window(Column({}, If(true, build), If(false, build)));
  CHECK(window.Paint().items.size() == 1);
  CHECK(builds == 1);
}

TEST_CASE("what builders and keys read is not followed") {
  const Signal<bool> shown(true);
  const Signal<Ints> items({1});
  const Signal<int> other(0);
  int conditions = 0;
  int builds = 0;
  int keys = 0;
  TestWindow window(Column({},
                           If(
                             [&] {
                               ++conditions;
                               return shown.get();
                             },
                             [&] {
                               ++builds;
                               other.get();
                               return std::move(Probed(1, 1).element);
                             }),
                           For(
                             items,
                             [&](int item) {
                               ++keys;
                               other.get();
                               return item;
                             },
                             [&](const Signal<int>& item) {
                               ++builds;
                               other.get();
                               item.get();
                               return std::move(Probed(1, 1).element);
                             })));
  other.set(1);
  CHECK(conditions == 1);
  CHECK(builds == 2);
  CHECK(keys == 1);
}

TEST_CASE("the rows of a For stay with their keys") {
  const Signal<Ints> items({1, 2, 3});
  Numbers numbers;
  TestWindow window(Column({.align = Align::kStart}, numbers.List(items)));
  window.Paint();
  CHECK(numbers.built == Ints{1, 2, 3});
  Probe* two = numbers.probes[2];
  const auto check = [&](const Ints& next, const Ints& built) {
    numbers.built.clear();
    items.set(next);
    window.Paint();
    CHECK(numbers.built == built);
    CHECK(numbers.Shown(items) == next);
  };
  check({4, 1, 2, 3}, {4});
  check({4, 2, 3, 5}, {5});
  check({5, 3, 2, 4}, {});
  CHECK(numbers.probes[2] == two);
  check({}, {});
  CHECK(window.Paint().items.empty());
  check({2}, {2});
}

struct File {
  int id = 0;
  std::string name{};

  bool operator==(const File&) const = default;
};

// Has no ==, so that the signals of its rows are set whenever the list is read.
struct Plain {
  int id = 0;
};

TEST_CASE("an item that keeps its key sets the signal of its row") {
  const Signal<std::vector<File>> files({{.id = 1, .name = "a"}, {.id = 2, .name = "b"}});
  std::vector<Signal<File>> rows;
  Log seen;
  TestWindow window(Column({}, For(
                                 files, [](const File& file) { return file.id; },
                                 [&](const Signal<File>& file) {
                                   rows.push_back(file);
                                   return Text([&seen, file] {
                                     seen.push_back(file.get().name);
                                     return file.get().name;
                                   });
                                 })));
  seen.clear();
  files.set({{.id = 1, .name = "a"}, {.id = 2, .name = "c"}});
  CHECK(rows.size() == 2);
  CHECK(seen == Log{"c"});
  CHECK(rows[1].Peek().name == "c");
  // A signal that the app keeps outlives its row, with the last item.
  files.set({});
  CHECK(rows[1].Peek().name == "c");
  rows[1].set({.id = 2, .name = "d"});
  CHECK(seen == Log{"c"});
}

TEST_CASE("an item without == is set whenever the list is") {
  const Signal<std::vector<Plain>> items({{.id = 1}});
  int runs = 0;
  std::vector<Effect> effects;
  const std::unique_ptr<Widget> list = For(
                                         items, [](const Plain& item) { return item.id; },
                                         [&](const Signal<Plain>& item) {
                                           effects.emplace_back([&runs, item] {
                                             item.get();
                                             ++runs;
                                           });
                                           return std::move(Probed().element);
                                         })
                                         .Take();
  items.set({{.id = 1}});
  CHECK(runs == 2);
}

TEST_CASE("a For takes a computed, a function, a Prop or a vector") {
  const Signal<int> count(2);
  const auto numbers = [count] {
    Ints list;
    for (int i = 1; i <= count.get(); ++i) {
      list.push_back(i);
    }
    return list;
  };
  const auto key = [](int item) { return item; };
  const auto row = [](const Signal<int>&) { return std::move(Probed(1, 1).element); };
  const std::unique_ptr<Widget> computed = For(Computed<Ints>(numbers), key, row).Take();
  const std::unique_ptr<Widget> function = For(numbers, key, row).Take();
  const std::unique_ptr<Widget> prop = For(Prop<Ints>(numbers), key, row).Take();
  const std::unique_ptr<Widget> constant = For(Ints{1, 2}, key, row).Take();
  count.set(3);
  CHECK(computed->children().size() == 3);
  CHECK(function->children().size() == 3);
  CHECK(prop->children().size() == 3);
  CHECK(constant->children().size() == 2);
}

TEST_CASE("of items with the same key only the first has a row") {
  const Signal<std::vector<File>> files({{.id = 1, .name = "a"}, {.id = 1, .name = "b"}});
  std::vector<Signal<File>> rows;
  const std::unique_ptr<Widget> list = For(
                                         files, [](const File& file) { return file.id; },
                                         [&rows](const Signal<File>& file) {
                                           rows.push_back(file);
                                           return std::move(Probed().element);
                                         })
                                         .Take();
  CHECK(list->children().size() == 1);
  CHECK(rows.at(0).Peek().name == "a");
  files.set({{.id = 2, .name = "c"},
             {.id = 1, .name = "d"},
             {.id = 1, .name = "e"},
             {.id = 2, .name = "f"}});
  CHECK(list->children().size() == 2);
  CHECK(rows.size() == 2);
  CHECK(rows[0].Peek().name == "d");
  CHECK(rows[1].Peek().name == "c");
}

TEST_CASE("keys with the same hash are told apart") {
  const Signal<Ints> items({1, 11, 2, 21, 11});
  detail::KeyedItems rows(Prop<Ints>(items), [](int item) { return Clashing(item); });
  CHECK(rows.Find({1}) == detail::kNewRow);
  auto change = rows.Read();
  CHECK(change.items == Ints{1, 11, 2, 21});
  CHECK(change.from == std::vector<std::size_t>(4, detail::kNewRow));
  CHECK(rows.Find({1}) == 0);
  CHECK(rows.Find({11}) == 1);
  CHECK(rows.Find({21}) == 3);
  CHECK(rows.Find({31}) == detail::kNewRow);
  items.set({21, 31, 1});
  change = rows.Read();
  CHECK(change.from == std::vector<std::size_t>{3, detail::kNewRow, 0});
  CHECK(rows.Find({11}) == detail::kNewRow);
}

TEST_CASE("an If in a For in a Column, with a row that grows") {
  const Signal<Ints> items({1, 2});
  const Signal<bool> details(false);
  std::map<int, Probe*> heads;
  std::map<int, Probe*> tails;
  Probed below(10, 10);
  TestWindow window(Column({.gap = 2},
                           For(
                             items, [](int item) { return item; },
                             [&](const Signal<int>& item) {
                               const int id = item.Peek();
                               return If(true, [&, id] {
                                 return If(true, [&, id] {
                                   Probed head(10, 10);
                                   heads[id] = head.probe;
                                   return std::move(head.element);
                                 });
                               });
                             }),
                           If(details,
                              [&] {
                                Probed tail(10, 10);
                                tails[0] = tail.probe;
                                return Grow(std::move(tail.element));
                              }),
                           std::move(below.element)));
  window.Paint();
  CHECK(heads[2]->bounds().y == 12);
  CHECK(below.probe->bounds().y == 24);
  details.set(true);
  window.Paint();
  CHECK(tails[0]->bounds().y == 24);
  CHECK(tails[0]->bounds().height == 100 - 24 - 12);
  CHECK(below.probe->bounds().y == 90);
}

TEST_CASE("outside a Column or a Row, If and For are a Column without a gap") {
  const Signal<Ints> items({10, 20});
  Numbers numbers;
  TestWindow window(numbers.List(items));
  window.Paint();
  CHECK(numbers.probes[20]->bounds() == Rect{.x = 0, .y = 10, .width = 200, .height = 10});
  items.set({20, 10});
  window.Paint();
  CHECK(numbers.probes[20]->bounds().y == 0);
}

TEST_CASE("the gaps between the rows are not part of a For") {
  Log log;
  const Signal<Ints> items({1, 2});
  auto column = Column({.gap = 10}, For(
                                      items, [](int item) { return item; },
                                      [&log](const Signal<int>& item) {
                                        return Element(std::make_unique<Control>(
                                          &log, std::to_string(item.Peek())));
                                      }))
                  .Take();
  Widget* outer = column.get();
  Widget* list = column->children()[0].get();
  TestWindow window(Element(std::move(column)));
  window.Paint();
  CHECK(list->bounds() == Rect{.x = 0, .y = 0, .width = 200, .height = 50});
  CHECK(list->HitTest({.x = 5, .y = 25}) == nullptr);
  CHECK(outer->HitTest({.x = 5, .y = 25}) == outer);
}

// Rows of Control widgets, 20 high.
struct Spies {
  Spies()
      : window(Column({}, For(
                            items, [](int item) { return item; },
                            [this](const Signal<int>& item) {
                              const int id = item.Peek();
                              return Element(
                                std::make_unique<Control>(&log, std::to_string(id), [this, id] {
                                  if (remove_on_key) {
                                    Ints next = items.Peek();
                                    std::erase(next, id);
                                    items.set(next);
                                  }
                                }));
                            }))) {
    window.root.OnFocusChange(true);
    window.Paint();
  }

  Log Take() { return std::exchange(log, {}); }

  const Signal<Ints> items{Ints{1, 2, 3}};
  bool remove_on_key = false;
  Log log;
  TestWindow window;
};

TEST_CASE("a row that moves keeps the focus, the hover and the press") {
  Spies spies;
  TestWindow& window = spies.window;
  Send(window, PointerAction::kPress, 5, 5, PointerButton::kPrimary);
  CHECK(spies.Take() == Log{"1 over", "1 focus", "1 press"});
  spies.items.set({2, 3, 1});
  CHECK(spies.Take().empty());
  Down(window, Key::kEnter);
  CHECK(spies.Take() == Log{"1 key"});
  // The press is still on the row, which is found under the pointer where it now is.
  window.Paint();
  CHECK(spies.Take() == Log{"1 out"});
  Send(window, PointerAction::kRelease, 5, 45, PointerButton::kPrimary);
  CHECK(spies.Take() == Log{"1 over", "1 release"});
  spies.items.set({2, 1});
  window.Paint();
  CHECK(spies.Take() == Log{"1 out"});
  // Tab goes through the rows in their new order.
  Down(window, Key::kTab);
  CHECK(spies.Take() == Log{"1 blur", "2 ring"});
}

TEST_CASE("a removed row loses the focus, the hover and the press") {
  Spies spies;
  TestWindow& window = spies.window;
  Send(window, PointerAction::kPress, 5, 5, PointerButton::kPrimary);
  spies.Take();
  spies.items.set({2, 3});
  CHECK(spies.Take() == Log{"1 leave", "1 blur", "1 out"});
  Down(window, Key::kEnter);
  CHECK(spies.Take().empty());
  window.Paint();
  CHECK(spies.Take() == Log{"2 over"});
}

TEST_CASE("a row can remove itself while it handles input") {
  Spies spies;
  spies.remove_on_key = true;
  Down(spies.window, Key::kTab);
  Down(spies.window, Key::kEnter);
  CHECK(spies.Take() == Log{"1 ring", "1 key", "1 blur"});
  CHECK(spies.items.Peek() == Ints{2, 3});
}

TEST_CASE("a button can remove its own row") {
  const Signal<Ints> items({1, 2});
  TestWindow window(Column({}, For(
                                 items, [](int item) { return item; },
                                 [items](const Signal<int>& item) {
                                   const int id = item.Peek();
                                   return Button({.label = "x", .on_click = [items, id] {
                                                    Ints next = items.Peek();
                                                    std::erase(next, id);
                                                    items.set(next);
                                                  }});
                                 })));
  window.root.OnFocusChange(true);
  window.Paint();
  Send(window, PointerAction::kPress, 5, 5, PointerButton::kPrimary);
  Send(window, PointerAction::kRelease, 5, 5, PointerButton::kPrimary);
  CHECK(items.Peek() == Ints{2});
  window.Paint();
  Down(window, Key::kTab);
  Down(window, Key::kEnter);
  CHECK(items.Peek().empty());
  CHECK(window.Paint().items.empty());
}

TEST_CASE("an effect of a removed row does not run in the update that removes it") {
  const Signal<Ints> items({});
  const Signal<std::string> suffix("a");
  int runs = 0;
  const std::unique_ptr<Widget> list = For(
                                         items, [](int item) { return item; },
                                         [&](const Signal<int>& item) {
                                           return Text([&runs, suffix, item] {
                                             ++runs;
                                             return suffix.get() + std::to_string(item.get());
                                           });
                                         })
                                         .Take();
  items.set({1});  // Built after the effect of the For.
  CHECK(runs == 1);
  {
    const Batch batch;
    suffix.set("b");
    items.set({});
  }
  CHECK(runs == 1);
  // The same with an If inside a row that goes.
  const Signal<bool> shown(true);
  const std::unique_ptr<Widget> nested = For(
                                           items, [](int item) { return item; },
                                           [&](const Signal<int>&) {
                                             return If(shown, [&] {
                                               return Text([&runs, suffix] {
                                                 ++runs;
                                                 return suffix.get();
                                               });
                                             });
                                           })
                                           .Take();
  items.set({2});
  runs = 0;
  {
    const Batch batch;
    suffix.set("c");
    items.set({});
  }
  CHECK(runs == 0);
}

TEST_CASE("an equal list, or the same keys in the same order, asks for no layout") {
  const Signal<std::vector<File>> files({{.id = 1, .name = "a"}});
  const Signal<Ints> items({1, 2});
  Numbers numbers;
  TestWindow window(Column({}, numbers.List(items),
                           For(
                             files, [](const File& file) { return file.id; },
                             [](const Signal<File>&) { return std::move(Probed(1, 1).element); })));
  window.Paint();
  items.set({1, 2});
  items.Update([](Ints&) {});
  files.set({{.id = 1, .name = "b"}});
  CHECK(window.host.invalidations == 0);
}

// A key that counts how often it is compared.
constinit int comparisons = 0;

struct CountedKey {
  int id = 0;

  bool operator==(const CountedKey& other) const {
    ++comparisons;
    return id == other.id;
  }
};

struct CountedHash {
  size_t operator()(const CountedKey& key) const { return std::hash<int>()(key.id); }
};

}  // namespace
}  // namespace mimikit

template <>
struct std::hash<mimikit::CountedKey> : mimikit::CountedHash {};

namespace mimikit {
namespace {

TEST_CASE("a thousand rows are reversed and removed without quadratic work") {
  constexpr int kRows = 1000;
  Ints all;
  for (int i = 0; i < kRows; ++i) {
    all.push_back(i);
  }
  const Signal<Ints> items(all);
  int keys = 0;
  int builds = 0;
  std::vector<Probe*> probes;
  TestWindow window(Column({}, For(
                                 items,
                                 [&keys](int item) {
                                   ++keys;
                                   return CountedKey{item};
                                 },
                                 [&](const Signal<int>&) {
                                   ++builds;
                                   Probed box(1, 1);
                                   probes.push_back(box.probe);
                                   return std::move(box.element);
                                 })));
  window.Paint();
  keys = 0;
  comparisons = 0;
  std::ranges::reverse(all);
  items.set(all);
  window.Paint();
  CHECK(builds == kRows);
  CHECK(keys == kRows);
  CHECK(comparisons < 3 * kRows);
  CHECK(window.host.invalidations == 1);
  CHECK(probes.back()->bounds().y == 0);
  CHECK(std::ranges::all_of(probes, [](const Probe* probe) { return probe->measures() == 1; }));
  keys = 0;
  items.set({});
  CHECK(keys == 0);
  CHECK(window.host.invalidations == 2);
  CHECK(window.Paint().items.empty());
}

}  // namespace
}  // namespace mimikit
