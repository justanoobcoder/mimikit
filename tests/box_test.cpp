#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "scene/frame.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

std::vector<RoundedRect> Rects(const Frame& frame) {
  std::vector<RoundedRect> rects;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item)) {
      rects.push_back(*rect);
    }
  }
  return rects;
}

TEST_CASE("a box puts its padding around the child, which fills it") {
  Probed child(10, 20);
  Probed below(5, 5);
  const Probe* inner = child.probe;
  const Probe* after = below.probe;
  TestWindow window(Column(
    {}, Box({.padding = {.left = 1, .top = 2, .right = 3, .bottom = 4}}, std::move(child.element)),
    std::move(below.element)));
  window.Paint();
  CHECK(inner->bounds() == Rect{1, 2, 196, 20});
  CHECK(after->bounds().y == 26);
}

TEST_CASE("a box may have another radius at each corner") {
  const Corners corners{.top_left = 9, .bottom_left = 4};
  TestWindow window(
    Column({}, Box({.fill = ThemeColor::kCard, .radius = 6}, Text("a")),
           Box({.fill = ThemeColor::kCard, .radius = 6, .corners = corners}, Text("b"))));
  const auto rects = Rects(window.Paint());
  REQUIRE(rects.size() == 2);
  CHECK_FALSE(rects[0].corners);
  CHECK(rects[1].corners == corners);
}

TEST_CASE("a fixed side of a box is neither stretched nor shrunk") {
  Probed child(10, 20);
  Probed rest(300, 20);
  const Probe* inner = child.probe;
  const Probe* after = rest.probe;
  SUBCASE("in a row that is too narrow and stretches") {
    TestWindow window(
      Row({}, Box({.width = 90, .height = 30}, std::move(child.element)), std::move(rest.element)));
    window.Paint();
    CHECK(inner->bounds() == Rect{0, 0, 90, 30});
    CHECK(after->bounds().x == 90);
  }
  SUBCASE("in a column that stretches") {
    TestWindow window(Column({}, Box({.width = 90, .height = 30}, std::move(child.element)),
                             std::move(rest.element)));
    window.Paint();
    CHECK(inner->bounds() == Rect{0, 0, 90, 30});
    CHECK(after->bounds().y == 30);
  }
}

TEST_CASE("the sides of a box follow what gives them") {
  const Signal<float> width{90};
  const Signal<bool> open{false};
  Probed child(10, 20);
  Probed rest(5, 5);
  const Probe* inner = child.probe;
  const Probe* after = rest.probe;
  TestWindow window(Column({},
                           Box({.width = width,
                                .height = [open] -> std::optional<float> {
                                  return open.get() ? std::optional(50.0F) : std::nullopt;
                                }},
                               std::move(child.element)),
                           std::move(rest.element)));
  window.Paint();
  CHECK(inner->bounds() == Rect{0, 0, 90, 20});
  width.set(60);
  CHECK(window.host.invalidations == 1);
  window.Paint();
  CHECK(inner->bounds() == Rect{0, 0, 60, 20});
  open.set(true);
  window.Paint();
  CHECK(inner->bounds() == Rect{0, 0, 60, 50});
  CHECK(after->bounds().y == 50);
}

TEST_CASE("a box stays within its smallest and largest sides") {
  const auto place = [](BoxOptions options, Align align) {
    Probed child(50, 20);
    const Probe* inner = child.probe;
    TestWindow window(Column({.align = align}, Box(std::move(options), std::move(child.element))));
    window.Paint();
    return inner->bounds();
  };
  CHECK(place({.min_width = 80, .min_height = 30}, Align::kStart) == Rect{0, 0, 80, 30});
  CHECK(place({.min_width = 20, .min_height = 10}, Align::kStart) == Rect{0, 0, 50, 20});
  CHECK(place({.max_width = 30, .max_height = 10}, Align::kStart) == Rect{0, 0, 30, 10});
  CHECK(place({.max_width = 80, .max_height = 90}, Align::kStart) == Rect{0, 0, 50, 20});
  // Stretched up to its largest side.
  CHECK(place({.max_width = 80}, Align::kStretch) == Rect{0, 0, 80, 20});
  CHECK(place({.max_width = 80}, Align::kCenter) == Rect{75, 0, 50, 20});
  // The smallest side counts more, and a fixed one stays within both.
  CHECK(place({.min_width = 80, .max_width = 60}, Align::kStart) == Rect{0, 0, 80, 20});
  CHECK(place({.width = 300, .max_width = 60}, Align::kStart) == Rect{0, 0, 60, 20});
  CHECK(place({.width = 10, .min_width = 60}, Align::kStart) == Rect{0, 0, 60, 20});
}

TEST_CASE("a page takes the width there is up to a largest one, in the middle") {
  for (const float width : {500.0F, 200.0F}) {
    Probed page(10, 20);
    const Probe* probe = page.probe;
    TestWindow window(Column({.align = Align::kCenter},
                             Percent(Box({.max_width = 300}, std::move(page.element)), 100)));
    window.Paint(width);
    CHECK(probe->bounds() == (width > 300 ? Rect{100, 0, 300, 20} : Rect{0, 0, 200, 20}));
  }
}

TEST_CASE("a growing box stops at its largest side, and the others get the rest") {
  Probed a(10, 20);
  Probed b(10, 20);
  const Probe* first = a.probe;
  const Probe* second = b.probe;
  SUBCASE("beside another one") {
    TestWindow window(
      Row({}, Grow(Box({.max_width = 40}, std::move(a.element))), Grow(std::move(b.element))));
    window.Paint();
    CHECK(first->bounds() == Rect{0, 0, 40, 100});
    CHECK(second->bounds() == Rect{40, 0, 160, 100});
  }
  SUBCASE("alone, where justify says") {
    TestWindow window(
      Row({.justify = Justify::kCenter}, Grow(Box({.max_width = 40}, std::move(a.element)))));
    window.Paint();
    CHECK(first->bounds() == Rect{80, 0, 40, 100});
  }
  SUBCASE("a smallest side frees another one from its largest") {
    // By their factors both would get 100. The first needs 180, which leaves 20 to the second.
    TestWindow window(Row({}, Grow(Box({.min_width = 180}, std::move(a.element))),
                          Grow(Box({.max_width = 60}, std::move(b.element)))));
    window.Paint();
    CHECK(first->bounds() == Rect{0, 0, 180, 100});
    CHECK(second->bounds() == Rect{180, 0, 20, 100});
  }
  SUBCASE("in a column, also at a smallest side") {
    TestWindow window(Column({}, Grow(Box({.max_height = 30}, std::move(a.element))),
                             Grow(Box({.min_height = 80}, std::move(b.element)))));
    window.Paint();
    CHECK(first->bounds() == Rect{0, 0, 200, 20});
    CHECK(second->bounds() == Rect{0, 20, 200, 80});
  }
}

TEST_CASE("a box in a narrow row shrinks to its smallest width") {
  Probed rest(100, 20);
  const Probe* after = rest.probe;
  TestWindow window(
    Row({}, Box({.min_width = 60}, Text("a b c d e f g h i j k l m n o p q r s t u v w")),
        std::move(rest.element)));
  window.Paint(130);
  CHECK(after->bounds().x == 60);
}

TEST_CASE("a scroll in a box is as high as its content, up to the largest height") {
  for (const float height : {20.0F, 500.0F}) {
    Probed below(5, 5);
    const Probe* after = below.probe;
    TestWindow window(Column({}, Box({.max_height = 60}, Scroll(Probed(10, height).element)),
                             std::move(below.element)));
    window.Paint();
    CHECK(after->bounds().y == std::min(height, 60.0F));
  }
}

TEST_CASE("a box makes controls narrower or wider than they are by themselves") {
  for (const float width : {180.0F, 260.0F}) {
    TestWindow window(
      Row({}, Box({.width = width}, Select({.items = std::vector<std::string>{}}))));
    const std::vector<RoundedRect> rects = Rects(window.Paint(400, 100));
    REQUIRE(!rects.empty());
    CHECK(rects[0].rect.width == width);
  }
}

TEST_CASE("text in a box of a fixed width wraps inside its padding") {
  Probed below(5, 5);
  const Probe* after = below.probe;
  const std::string words = "one two three four five six";
  TestWindow window(Column({}, Box({.padding = Insets::All(10), .width = 100}, Text(words)),
                           std::move(below.element)));
  window.Paint();
  CHECK(after->bounds().y == TextSize(words, 80).height + 20);
}

TEST_CASE("a box draws its colors, and another one only paints") {
  const Signal<bool> chosen{false};
  Probed child(10, 20);
  const Probe* inner = child.probe;
  TestWindow window(Box({.fill = [chosen] -> ThemedColor {
                           return chosen.get() ? ThemeColor::kAccent : ThemeColor::kCard;
                         },
                         .border = kRed,
                         .radius = 7},
                        std::move(child.element)));
  const RoundedRect before = Rects(window.Paint())[0];
  CHECK(before.rect == Rect{0, 0, 200, 100});
  CHECK(before.radius == 7);
  CHECK(before.fill == kLightTheme.card);
  CHECK(before.border_width == 1);
  CHECK(before.border_color == kRed);

  const int measures = inner->measures();
  chosen.set(true);
  CHECK(window.host.invalidations == 1);
  CHECK(Rects(window.Paint())[0].fill == kLightTheme.accent);
  CHECK(inner->measures() == measures);
}

TEST_CASE("the border of a box may be wider, and takes no room") {
  Probed child(10, 20);
  const Probe* inner = child.probe;
  TestWindow window(
    Box({.border = kRed, .border_width = 3, .padding = Insets::All(5)}, std::move(child.element)));
  CHECK(Rects(window.Paint()).at(0).border_width == 3);
  CHECK(inner->bounds() == Rect{5, 5, 190, 90});
}

TEST_CASE("a box with an end color hands both on, and follows them and the theme") {
  const Signal<bool> chosen{false};
  TestWindow window(Box({.fill = ThemeColor::kCard,
                         .fill_end = [chosen] -> ThemedColor {
                           return chosen.get() ? ThemeColor::kAccent : ThemeColor::kSidebar;
                         }},
                        Text("a")));
  CHECK(Rects(window.Paint())[0].fill == kLightTheme.card);
  CHECK(Rects(window.Paint())[0].fill_end == kLightTheme.sidebar);
  chosen.set(true);
  CHECK(window.host.invalidations == 1);
  CHECK(Rects(window.Paint())[0].fill_end == kLightTheme.accent);
  window.root.set_theme(kDarkTheme);
  CHECK(Rects(window.Paint())[0].fill_end == kDarkTheme.accent);
}

TEST_CASE("the end color of a box is at the bottom, or at the right if asked") {
  TestWindow down(Box({.fill = kRed, .fill_end = Color{}}, Text("a")));
  CHECK(!Rects(down.Paint()).at(0).fill_across);
  TestWindow right(Box(
    {.fill = kRed, .fill_end = Color{}, .fill_direction = GradientDirection::kRight}, Text("a")));
  CHECK(Rects(right.Paint()).at(0).fill_across);
}

TEST_CASE("an end color without a fill does nothing") {
  TestWindow alone(Box({.fill_end = kRed}, Text("a")));
  CHECK(Rects(alone.Paint()).empty());
  TestWindow bordered(Box({.border = kRed, .fill_end = kRed}, Text("a")));
  CHECK(!Rects(bordered.Paint()).at(0).fill_end);
}

TEST_CASE("a box has lines at the sides that are asked for, each with its look") {
  const Signal<Borders> borders{Borders{.left = BorderLine{.color = kRed, .width = 3}}};
  Probed child(10, 20);
  const Probe* inner = child.probe;
  TestWindow window(Box({.borders = borders, .padding = {.left = 8}}, std::move(child.element)));
  CHECK(Filled(window.Paint(), kRed) == std::vector<Rect>{{0, 0, 3, 100}});
  CHECK(inner->bounds().x == 8);
  const int measures = inner->measures();
  // They meet in the corners without lying over each other.
  borders.set({.left = BorderLine{.color = kRed, .width = 2},
               .top = BorderLine{.color = kRed, .width = 4},
               .right = BorderLine{.color = kRed},
               .bottom = BorderLine{.color = kRed, .width = 5}});
  CHECK(window.host.invalidations == 1);
  CHECK(Filled(window.Paint(), kRed) ==
        std::vector<Rect>{{0, 0, 200, 4}, {0, 95, 200, 5}, {0, 4, 2, 91}, {199, 4, 1, 91}});
  CHECK(inner->measures() == measures);
  borders.set({.top = BorderLine{}, .bottom = BorderLine{.color = kRed, .width = 0}});
  const Frame frame = window.Paint();
  CHECK(Filled(frame, kRed).empty());
  CHECK(Filled(frame, kLightTheme.border) == std::vector<Rect>{{0, 0, 200, 1}});
}

TEST_CASE("the lines of a box are on whole pixels, and stay inside a low one") {
  TestWindow window(
    Column({}, Box({.borders = Borders{.top = BorderLine{.color = kRed, .width = 6},
                                       .bottom = BorderLine{.color = kRed, .width = 6}},
                    .height = 8},
                   Text(""))));
  CHECK(Filled(window.Paint(), kRed) == std::vector<Rect>{{0, 0, 200, 6}, {0, 6, 200, 2}});
  TestWindow thin(Column(
    {}, Box({.borders = Borders{.bottom = BorderLine{.color = kRed}}, .height = 21}, Text(""))));
  const std::vector<Rect> lines = Filled(thin.Paint(200, 100, 1.5F), kRed);
  REQUIRE(lines.size() == 1);
  // 31.5 pixels are 32, and the line is the last 2 of them.
  CHECK(lines[0].y * 1.5F == doctest::Approx(30));
  CHECK(lines[0].height * 1.5F == doctest::Approx(2));
}

TEST_CASE("a box places a child that is smaller than it") {
  const auto place = [](Align horizontal, Align vertical) {
    Probed child(10, 20);
    const Probe* inner = child.probe;
    TestWindow window(
      Box({.padding = {.left = 20, .top = 10}, .horizontal = horizontal, .vertical = vertical},
          std::move(child.element)));
    window.Paint();
    return inner->bounds();
  };
  CHECK(place(Align::kStretch, Align::kStretch) == Rect{20, 10, 180, 90});
  CHECK(place(Align::kStart, Align::kStretch) == Rect{20, 10, 10, 90});
  CHECK(place(Align::kStretch, Align::kCenter) == Rect{20, 45, 180, 20});
  CHECK(place(Align::kEnd, Align::kEnd) == Rect{190, 80, 10, 20});
}

// The clips that a frame sets, in order.
std::vector<SetClip> Clips(const Frame& frame) {
  std::vector<SetClip> clips;
  for (const FrameItem& item : frame.items) {
    if (const auto* clip = std::get_if<SetClip>(&item)) {
      clips.push_back(*clip);
    }
  }
  return clips;
}

TEST_CASE("a box cuts its child off at its edges and corners only if it is told to") {
  const auto clips = [](BoxOptions options) {
    TestWindow window(Box(std::move(options), Probed(300, 300).element));
    return Clips(window.Paint());
  };
  CHECK(clips({.radius = 8}).empty());
  const Rect all{0, 0, 200, 100};
  std::vector<SetClip> set = clips({.radius = 8, .clip = true});
  REQUIRE(set.size() == 2);
  CHECK(set[0].rect == all);
  CHECK(set[0].round == SetClip::Round{.rect = all, .corners = Corners::All(8)});
  CHECK_FALSE(set[1].rect);
  CHECK_FALSE(set[1].round);
  // Inside of the border.
  set = clips({.border = kRed, .border_width = 2, .corners = Corners{.top_left = 5}, .clip = true});
  const Rect inner{2, 2, 196, 96};
  CHECK(set.at(0).rect == inner);
  CHECK(set.at(0).round == SetClip::Round{.rect = inner, .corners = {.top_left = 3}});
  CHECK_FALSE(clips({.clip = true}).at(0).round);
}

TEST_CASE("round corners go on cutting in the clips inside of them") {
  TestWindow window(Box({.radius = 8, .clip = true},
                        Column({}, Scroll(Probed(10, 300).element),
                               Box({.radius = 4, .clip = true, .height = 20}, Text("")))));
  const std::vector<SetClip> set = Clips(window.Paint());
  REQUIRE(set.size() >= 4);
  const SetClip::Round outer{.rect = {0, 0, 200, 100}, .corners = Corners::All(8)};
  CHECK(set[0].round == outer);
  CHECK(set[1].round == outer);  // Of the Scroll.
  CHECK(set[2].round == outer);  // After it.
  CHECK_FALSE(set.back().round);
}

TEST_CASE("what a box cuts off is not clicked") {
  // Returns whether a press at `x` reaches a child that is from 30 to 60, in a box 40 wide.
  const auto pressed = [](bool clip, float x) {
    int clicks = 0;
    const auto fixed = [] { return Box({.width = 30, .height = 30}, Text("")); };
    TestWindow window(
      Row({.align = Align::kStart},
          Box({.clip = clip, .width = 40, .height = 30},
              Row({}, fixed(), Clickable({.on_click = [&clicks] { ++clicks; }}, fixed())))));
    window.Paint();
    Press(window, x, 15);
    Release(window, x, 15);
    return clicks == 1;
  };
  CHECK(pressed(true, 35));
  CHECK_FALSE(pressed(true, 55));
  CHECK(pressed(false, 55));
}

TEST_CASE("what is cut at a round corner is not clicked") {
  int clicks = 0;
  TestWindow window(Box({.corners = Corners{.top_left = 20, .bottom_right = 1000}, .clip = true},
                        Clickable({.on_click = [&clicks] { ++clicks; }}, Text(""))));
  window.Paint();
  const auto press = [&](float x, float y) {
    clicks = 0;
    Press(window, x, y);
    Release(window, x, y);
    return clicks == 1;
  };
  CHECK_FALSE(press(2, 2));
  CHECK(press(7, 7));
  CHECK(press(198, 2));
  CHECK(press(2, 98));
  // Half of the height is the largest radius.
  CHECK_FALSE(press(190, 95));
  CHECK(press(155, 95));
}

TEST_CASE("the border of a box that clips is as wide as what the clip leaves free") {
  TestWindow window(Box({.border = kRed, .clip = true}, Text("")));
  const Frame frame = window.Paint(200, 100, 1.5F);
  const auto rect = std::get<RoundedRect>(frame.items.at(0));
  CHECK(rect.border_width * 1.5F == doctest::Approx(2));
  CHECK(Clips(frame).at(0).rect->x == doctest::Approx(rect.border_width));
}

TEST_CASE("a child is only seen in the part of a stretched box that clips it") {
  Probed child(100, 20);
  const Probe* inner = child.probe;
  TestWindow window(Column({}, Box({.clip = true, .max_width = 50}, std::move(child.element))));
  window.Paint();
  CHECK(inner->ClipInWindow({0, 0, 200, 20}) == Rect{0, 0, 50, 20});
}

TEST_CASE("the child of a box that is wider than its place has the height it needs there") {
  const std::string words = "one two three four five six seven eight nine ten eleven twelve";
  for (const bool fixed : {true, false}) {
    CAPTURE(fixed);
    BoxOptions options;
    (fixed ? options.width : options.min_width) = 300;
    Probed below(5, 5);
    const Probe* after = below.probe;
    TestWindow window(Column({}, Box(std::move(options), Text(words)), std::move(below.element)));
    window.Paint();
    CHECK(after->bounds().y == TextSize(words, 200).height);
  }
}

TEST_CASE("the effect that makes a box does not follow its sides") {
  const Signal<std::optional<float>> width{50.0F};
  int made = 0;
  const Effect effect([&] {
    ++made;
    const Element box = Box({.width = width}, Text(""));
  });
  width.set(60);
  CHECK(made == 1);
}

TEST_CASE("a box without colors draws nothing itself") {
  TestWindow window(Box({.padding = Insets::All(4)}, Text("a")));
  CHECK(Rects(window.Paint()).empty());
}

TEST_CASE("separators cross the column, and are equally thick at any place") {
  Probed first(10, 20.5F);
  Probed second(10, 7.3F);
  TestWindow window(
    Column({}, std::move(first.element), Separator(), std::move(second.element), Separator()));
  const std::vector<RoundedRect> rects = Rects(window.Paint(200, 100, 1.25F));
  REQUIRE(rects.size() == 4);
  CHECK(rects[1].rect.width == 200);
  CHECK(rects[1].fill == kLightTheme.border);
  CHECK(rects[1].rect.height == doctest::Approx(0.8));
  CHECK(rects[3].rect.height == doctest::Approx(0.8));
}

TEST_CASE("vertical separators go down the row, and are equally thick at any place") {
  Probed first(20.5F, 10);
  Probed second(7.3F, 30);
  TestWindow window(Column({}, Row({}, std::move(first.element), VerticalSeparator(),
                                   std::move(second.element), VerticalSeparator())));
  const std::vector<RoundedRect> rects = Rects(window.Paint(200, 100, 1.25F));
  REQUIRE(rects.size() == 4);
  CHECK(rects[1].rect.height == doctest::Approx(30).epsilon(0.02));
  CHECK(rects[1].fill == kLightTheme.border);
  CHECK(rects[1].rect.width == doctest::Approx(0.8));
  CHECK(rects[3].rect.width == doctest::Approx(0.8));
}

TEST_CASE("a separator has whole pixels at a scale of 1.5") {
  Probed above(10, 3);
  TestWindow window(Column({}, std::move(above.element), Separator()));
  const RoundedRect line = Rects(window.Paint(200, 100, 1.5F)).at(1);
  CHECK(line.rect.height * 1.5F == doctest::Approx(2));
}

TEST_CASE("a stretched box of a fixed size takes no pointer beside what it draws") {
  int clicks = 0;
  TestWindow window(Stack({}, Button({.label = "below", .on_click = [&clicks] { ++clicks; }}),
                          Box({.fill = kRed, .width = 30, .height = 20}, Column({}))));
  window.Paint();
  Press(window, 150, 80);
  Release(window, 150, 80);
  CHECK(clicks == 1);
  Press(window, 10, 10);
  Release(window, 10, 10);
  CHECK(clicks == 1);
}

TEST_CASE("a box with a shadow draws it below its fill, also while only the shadow is in view") {
  const auto rects = [](BoxOptions options, float top) {
    TestWindow window(
      Box({.padding = {.top = top}, .horizontal = Align::kStart, .vertical = Align::kStart},
          Box(std::move(options), Probed(40, 20).element)));
    std::vector<RoundedRect> found;
    for (const FrameItem& item : window.Paint(100, 100).items) {
      if (const auto* rect = std::get_if<RoundedRect>(&item)) {
        found.push_back(*rect);
      }
    }
    return found;
  };
  const std::vector<RoundedRect> seen = rects({.fill = kRed, .radius = 4, .shadow = 16}, 10);
  REQUIRE(seen.size() == 3);  // With the probe.
  CHECK(seen[0].blur == 16);
  CHECK(seen[0].fill == kLightTheme.shadow);
  CHECK(seen[0].rect == Rect{0, 10, 40, 20});
  CHECK(seen[1].blur == 0);
  CHECK(seen[1].fill == kRed);
  CHECK(!rects({.fill = kRed, .shadow = 16}, 110).empty());
  CHECK(rects({.fill = kRed}, 110).empty());
  CHECK(rects({.shadow = 16}, 10).size() == 1);
}

}  // namespace
}  // namespace mimikit
