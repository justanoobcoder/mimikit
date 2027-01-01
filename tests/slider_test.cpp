// Slider.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// The window is 200 wide, and the knob is 16 with room of 4 around it: the middle of the knob goes
// from 12 to 188.
constexpr float kStart = 12;
constexpr float kTravel = 176;
constexpr float kMiddle = 12;  // Across.

float At(float way) { return kStart + (way * kTravel); }

struct SliderWindow {
  explicit SliderWindow(SliderOptions options)
      : value(options.value), window(Column({}, Slider(std::move(options)))) {
    window.Paint();
    window.root.OnFocusChange(true);
  }

  // Presses `key` and returns the value.
  double After(Key key) {
    Down(window, key);
    return value.Peek();
  }

  Signal<double> value;
  TestWindow window;
};

std::vector<RoundedRect> Rects(const Frame& frame) {
  std::vector<RoundedRect> rects;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item)) {
      rects.push_back(*rect);
    }
  }
  return rects;
}

// The track, its filled part, the knob and, with the focus ring, the ring.
Rect Knob(const Frame& frame) { return Rects(frame)[2].rect; }

TEST_CASE("a press moves the knob there, and a drag moves it, also outside") {
  const Signal<double> value(0);
  SliderWindow slider({.value = value, .max = 100});
  Press(slider.window, At(0.5F), kMiddle);
  CHECK(value.Peek() == doctest::Approx(50));
  Send(slider.window, PointerAction::kMove, At(0.25F), 90);
  CHECK(value.Peek() == doctest::Approx(25));
  Send(slider.window, PointerAction::kMove, 500, -20);
  CHECK(value.Peek() == 100);
  Send(slider.window, PointerAction::kMove, -500, 50);
  CHECK(value.Peek() == 0);
  Release(slider.window, At(0.75F), 90);
  CHECK(value.Peek() == doctest::Approx(75));
  Send(slider.window, PointerAction::kMove, At(0.1F), kMiddle);
  CHECK(value.Peek() == doctest::Approx(75));
}

// A slider on a track of the app, which is 20 high. The window is 200 wide, and around the track
// there is a room of 4.
struct OwnTrack {
  explicit OwnTrack(double max = 192) : OwnTrack(SliderOptions{.max = max}) {}
  explicit OwnTrack(SliderOptions options) : value(options.value) {
    options.hovered = hovered;
    options.disabled = disabled;
    probe = track.probe;
    window.emplace(Column({}, Slider(std::move(options), std::move(track.element))));
    window->root.OnFocusChange(true);
    window->Paint();
  }

  std::optional<double> Hovered() {
    window->Paint();
    window->host.RunTasks();
    return hovered.Peek();
  }
  // The rectangle that is drawn last.
  RoundedRect Last() { return Rects(window->Paint()).back(); }

  Signal<double> value;
  Signal<std::optional<double>> hovered{std::nullopt};
  Signal<bool> disabled{false};
  Probed track{0, 20};
  Probe* probe = nullptr;
  std::optional<TestWindow> window;
};

TEST_CASE("the track of the app is as wide as the range, with a line over its height") {
  OwnTrack slider;
  CHECK(slider.probe->bounds() == Rect{4, 4, 192, 20});
  CHECK(slider.Last().rect == Rect{2, 4, 4, 20});
  slider.value.set(96);
  CHECK(slider.Last().rect == Rect{98, 4, 4, 20});
  CHECK(slider.Last().fill == Color{1, 1, 1, 1});
  CHECK(slider.Last().border_color == Color{0, 0, 0, 1});
  slider.value.set(500);
  CHECK(slider.Last().rect == Rect{194, 4, 4, 20});
  // One for each pixel, up to the edges.
  Press(*slider.window, 4, 10);
  CHECK(slider.value.Peek() == 0);
  Send(*slider.window, PointerAction::kMove, 5, 10);
  CHECK(slider.value.Peek() == doctest::Approx(1));
  Send(*slider.window, PointerAction::kMove, 195, 90);
  CHECK(slider.value.Peek() == doctest::Approx(191));
  Release(*slider.window, 196, 10);
  CHECK(slider.value.Peek() == 192);
  // The keys and the ring as for any slider.
  Down(*slider.window, Key::kTab);
  Down(*slider.window, Key::kHome);
  Down(*slider.window, Key::kRight);
  CHECK(slider.value.Peek() == doctest::Approx(1.92));
  CHECK(slider.Last().border_color == kLightTheme.ring);
  CHECK(slider.Last().rect == Rect{0, 0, 200, 28});
}

TEST_CASE("a disabled slider covers the track of the app") {
  OwnTrack slider;
  slider.disabled.set(true);
  const std::vector<RoundedRect> rects = Rects(slider.window->Paint());
  // After what the track draws.
  REQUIRE(rects.size() >= 2);
  const RoundedRect& cover = rects[rects.size() - 2];
  CHECK(cover.rect == slider.probe->bounds());
  CHECK(cover.fill.alpha < 1);
  CHECK(rects.back().fill == kLightTheme.disabled_text);
  Press(*slider.window, 100, 10);
  CHECK(slider.value.Peek() == 0);
}

TEST_CASE("a slider tells the value under the pointer") {
  OwnTrack slider(SliderOptions{.max = 192, .step = 10});
  CHECK_FALSE(slider.Hovered());
  Send(*slider.window, PointerAction::kMove, 57, 10);
  CHECK(slider.Hovered() == 50);
  CHECK(slider.value.Peek() == 0);
  Send(*slider.window, PointerAction::kMove, 196, 10);
  CHECK(slider.Hovered() == 192);
  Send(*slider.window, PointerAction::kMove, 57, 80);
  CHECK_FALSE(slider.Hovered());
  SUBCASE("a drag goes on outside") {
    Press(*slider.window, 57, 10);
    CHECK(slider.Hovered() == 50);
    Send(*slider.window, PointerAction::kMove, 108, 80);
    CHECK(slider.Hovered() == 100);
    CHECK(slider.value.Peek() == 100);
    Release(*slider.window, 108, 80);
    CHECK_FALSE(slider.Hovered());
  }
  SUBCASE("a drag ends over it") {
    Press(*slider.window, 57, 10);
    Release(*slider.window, 77, 10);
    CHECK(slider.Hovered() == 70);
  }
  SUBCASE("it is disabled") {
    Send(*slider.window, PointerAction::kMove, 57, 10);
    CHECK(slider.Hovered() == 50);
    slider.disabled.set(true);
    CHECK_FALSE(slider.Hovered());
    slider.disabled.set(false);
    CHECK(slider.Hovered() == 50);
  }
  SUBCASE("a drag is given up") {
    Press(*slider.window, 57, 10);
    CHECK(slider.Hovered() == 50);
    std::vector<double> told;
    const Effect follow([&] { told.push_back(slider.hovered.get().value_or(-1)); });
    slider.window->root.OnFocusChange(false);
    slider.Hovered();
    CHECK(told == std::vector<double>{50});
  }
  SUBCASE("the pointer leaves the window") {
    Press(*slider.window, 57, 10);
    Send(*slider.window, PointerAction::kLeave, 0, 0);
    CHECK_FALSE(slider.Hovered());
  }
  SUBCASE("the window closes") {
    Send(*slider.window, PointerAction::kMove, 57, 10);
    CHECK(slider.Hovered() == 50);
    slider.window.reset();
    CHECK_FALSE(slider.hovered.Peek());
  }
}

TEST_CASE("the value under the pointer is also that of a slider with a knob") {
  const Signal<std::optional<double>> hovered{std::nullopt};
  SliderWindow slider({.max = 100, .hovered = hovered});
  Send(slider.window, PointerAction::kMove, At(0.25F), kMiddle);
  slider.window.host.RunTasks();
  CHECK(hovered.Peek().value_or(-1) == doctest::Approx(25));
}

TEST_CASE("a drag asks for a frame only when the knob moves") {
  const Signal<double> value(0.0);
  TestWindow window(Slider({.value = value, .max = 2, .step = 1}));
  window.Paint();
  Press(window, 100, 10);
  CHECK(value.get() == 1);
  window.Paint();
  window.host.invalidations = 0;
  Send(window, PointerAction::kMove, 101, 10);
  Send(window, PointerAction::kMove, 102, 10);
  CHECK(window.host.invalidations == 0);
  Send(window, PointerAction::kMove, 195, 10);
  CHECK(value.get() == 2);
  CHECK(window.host.invalidations == 1);
}

TEST_CASE("only the primary button moves the knob, and leaving the window ends the drag") {
  const Signal<double> value(0.5);
  SliderWindow slider({.value = value});
  Send(slider.window, PointerAction::kPress, At(1), kMiddle, PointerButton::kSecondary);
  Send(slider.window, PointerAction::kMove, At(1), kMiddle);
  CHECK(value.Peek() == 0.5);
  Press(slider.window, At(0), kMiddle);
  Send(slider.window, PointerAction::kLeave, At(0), kMiddle);
  Send(slider.window, PointerAction::kMove, At(1), kMiddle);
  CHECK(value.Peek() == 0);
}

TEST_CASE("steps count from the start of the range, and its end can be reached") {
  const Signal<double> value(1);
  SliderWindow slider({.value = value, .min = 1, .max = 11, .step = 3});
  Down(slider.window, Key::kTab);
  CHECK(slider.After(Key::kRight) == 4);
  CHECK(slider.After(Key::kUp) == 7);
  CHECK(slider.After(Key::kRight) == 10);
  CHECK(slider.After(Key::kRight) == 11);
  CHECK(slider.After(Key::kRight) == 11);
  CHECK(slider.After(Key::kLeft) == 10);
  CHECK(slider.After(Key::kDown) == 7);
  CHECK(slider.After(Key::kHome) == 1);
  CHECK(slider.After(Key::kLeft) == 1);
  CHECK(slider.After(Key::kEnd) == 11);
  // Off the grid, to the next step in that direction.
  value.set(5);
  CHECK(slider.After(Key::kRight) == 7);
  value.set(5);
  CHECK(slider.After(Key::kLeft) == 4);
  // The nearest to the pointer: 1, 4, 7, 10 or 11.
  Press(slider.window, At(0.34F), kMiddle);
  CHECK(value.Peek() == 4);
  Send(slider.window, PointerAction::kMove, At(0.96F), kMiddle);
  CHECK(value.Peek() == 11);
  Send(slider.window, PointerAction::kMove, At(0.91F), kMiddle);
  CHECK(value.Peek() == 10);
}

TEST_CASE("steps add up no rounding errors, and pages are ten of them") {
  const Signal<double> value(0);
  SliderWindow slider({.value = value, .max = 1, .step = 0.1});
  Down(slider.window, Key::kTab);
  for (int i = 0; i < 3; ++i) {
    Down(slider.window, Key::kRight);
  }
  CHECK(value.Peek() == 3 * 0.1);
  for (int i = 0; i < 7; ++i) {
    Down(slider.window, Key::kRight);
  }
  CHECK(value.Peek() == 1);
  CHECK(slider.After(Key::kPageDown) == 0);
  CHECK(slider.After(Key::kPageUp) == 1);
}

TEST_CASE("without a step the keys move by a hundredth of the range") {
  const Signal<double> value(0);
  SliderWindow slider({.value = value, .min = -100, .max = 100});
  Down(slider.window, Key::kTab);
  CHECK(slider.After(Key::kRight) == 2);
  CHECK(slider.After(Key::kPageUp) == 22);
  CHECK(slider.After(Key::kPageDown) == 2);
  for (int i = 0; i < 49; ++i) {
    Down(slider.window, Key::kRight);
  }
  CHECK(value.Peek() == 100);
}

TEST_CASE("a value out of range is shown at an end and not written back") {
  const Signal<double> value(500);
  SliderWindow slider({.value = value, .max = 100});
  CHECK(Knob(slider.window.Paint()).x == doctest::Approx(At(1) - 8));
  CHECK(value.Peek() == 500);
  value.set(std::numeric_limits<double>::quiet_NaN());
  CHECK(Knob(slider.window.Paint()).x == doctest::Approx(At(0) - 8));
  Down(slider.window, Key::kTab);
  CHECK(slider.After(Key::kRight) == 1);
  value.set(-std::numeric_limits<double>::infinity());
  CHECK(Knob(slider.window.Paint()).x == doctest::Approx(At(0) - 8));
}

TEST_CASE("a slider without a usable range writes nothing") {
  constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
  constexpr double kInfinity = std::numeric_limits<double>::infinity();
  constexpr double kHuge = std::numeric_limits<double>::max();
  const std::pair<double, double> ranges[] = {
    {1, 1}, {2, 1}, {kNan, 1}, {0, kNan}, {0, kInfinity}, {-kInfinity, 0}, {-kHuge, kHuge}};
  for (const auto& [min, max] : ranges) {
    const Signal<double> value(0.5);
    SliderWindow slider({.value = value, .min = min, .max = max, .step = kNan});
    Down(slider.window, Key::kTab);
    for (const Key key : {Key::kLeft, Key::kRight, Key::kPageUp, Key::kHome, Key::kEnd}) {
      CHECK(slider.After(key) == 0.5);
    }
    Press(slider.window, At(1), kMiddle);
    Release(slider.window, At(1), kMiddle);
    CHECK(value.Peek() == 0.5);
    CHECK(Knob(slider.window.Paint()).x == doctest::Approx(At(0) - 8));
  }
}

TEST_CASE("the wheel over a slider scrolls what is around it") {
  const Signal<double> value(0.5);
  TestWindow window(Scroll(Column({}, Slider({.value = value}), Probed(10, 500).element)));
  window.Paint();
  window.root.OnScroll({.position = {.x = 100, .y = kMiddle}, .delta = {.y = 10}});
  CHECK(value.Peek() == 0.5);
  CHECK(Knob(window.Paint()).y < 0);
}

TEST_CASE("a slider that is disabled during a drag stops, and takes no input") {
  const Signal<double> value(0);
  const Signal<bool> disabled(false);
  SliderWindow slider({.value = value, .disabled = disabled});
  Down(slider.window, Key::kTab);
  Press(slider.window, At(0.5F), kMiddle);
  disabled.set(true);
  Send(slider.window, PointerAction::kMove, At(1), kMiddle);
  CHECK(value.Peek() == doctest::Approx(0.5));
  CHECK(Rects(slider.window.Paint())[2].fill == kLightTheme.disabled_text);
  Release(slider.window, At(1), kMiddle);
  Press(slider.window, At(1), kMiddle);
  Down(slider.window, Key::kEnd);
  CHECK(value.Peek() == doctest::Approx(0.5));
}

TEST_CASE("a slider that is removed during a drag stops") {
  const Signal<double> value(0);
  const Signal<bool> shown(true);
  TestWindow window(Column({}, If(shown, [value] { return Slider({.value = value}); })));
  window.Paint();
  // The app may remove it for the value it is dragged to.
  const Effect hide([value, shown] {
    if (value.get() > 0.4) {
      shown.set(false);
    }
  });
  Press(window, At(0.5F), kMiddle);
  CHECK_FALSE(shown.Peek());
  Send(window, PointerAction::kMove, At(1), kMiddle);
  Release(window, At(1), kMiddle);
  CHECK(value.Peek() == doctest::Approx(0.5));
}

TEST_CASE("the knob of a slider is on whole pixels, with its track in the middle") {
  const Signal<double> value(0.3);
  SliderWindow slider({.value = value});
  Down(slider.window, Key::kTab);
  const std::vector<RoundedRect> rects = Rects(slider.window.Paint(200, 100, 1.25F));
  REQUIRE(rects.size() == 4);
  const Rect track = rects[0].rect;
  const Rect knob = rects[2].rect;
  CHECK(knob.width * 1.25F == doctest::Approx(20));
  CHECK(knob.height * 1.25F == doctest::Approx(20));
  CHECK(knob.x * 1.25F == doctest::Approx(std::round(knob.x * 1.25F)));
  CHECK(track.y - knob.y == doctest::Approx(knob.y + knob.height - track.y - track.height));
  CHECK(rects[1].rect.x + rects[1].rect.width ==
        doctest::Approx(knob.x + (knob.width / 2)).epsilon(0.01));
}

TEST_CASE("the marks of a slider are at its steps and its end, below the knob") {
  const Signal<double> value(3);
  SliderWindow slider({.value = value, .max = 7, .step = 3, .marks = true});
  const std::vector<RoundedRect> rects = Rects(slider.window.Paint());
  // The track, its filled part, the marks for 0, 3, 6 and 7, and the knob.
  REQUIRE(rects.size() == 7);
  const std::vector<double> values = {0, 3, 6, 7};
  for (std::size_t i = 0; i < values.size(); ++i) {
    const Rect mark = rects[i + 2].rect;
    CHECK(std::abs(mark.x + (mark.width / 2) - At(static_cast<float>(values[i] / 7))) <= 0.5F);
    CHECK(mark.y + (mark.height / 2) == doctest::Approx(kMiddle));
  }
  CHECK(rects[6].rect.width == 16);
}

TEST_CASE("the marks of a slider stand out from the track in every theme") {
  const Signal<double> value(1);
  const Signal<bool> disabled(false);
  SliderWindow slider({.value = value, .max = 2, .step = 1, .marks = true, .disabled = disabled});
  for (const Theme* theme : {&kLightTheme, &kDarkTheme}) {
    slider.window.root.set_theme(*theme);
    disabled.set(false);
    std::vector<RoundedRect> rects = Rects(slider.window.Paint());
    REQUIRE(rects.size() == 6);
    CHECK(rects[2].fill == ColorOn(theme->ring));
    CHECK(rects[4].fill == theme->secondary_text);
    disabled.set(true);
    rects = Rects(slider.window.Paint());
    REQUIRE(rects.size() == 6);
    CHECK(rects[2].fill == theme->button_disabled);
    CHECK(rects[4].fill == theme->disabled_text);
  }
}

TEST_CASE("the marks of a slider are all of the same whole pixels") {
  const Signal<double> value(0);
  SliderWindow slider({.value = value, .max = 4, .step = 1, .marks = true});
  for (const float scale : {1.25F, 1.5F}) {
    for (int width = 80; width <= 200; ++width) {
      CAPTURE(scale);
      CAPTURE(width);
      const std::vector<RoundedRect> rects =
        Rects(slider.window.Paint(static_cast<float>(width), 100, scale));
      REQUIRE(rects.size() == 8);
      for (std::size_t i = 2; i < 7; ++i) {
        CHECK(rects[i].rect.width * scale == doctest::Approx(rects[2].rect.height * scale));
      }
    }
  }
}

TEST_CASE("the last step of a slider has no mark where it would touch that of the end") {
  const Signal<double> value(0);
  SliderWindow slider({.value = value, .max = 1, .step = 0.33, .marks = true});
  const std::vector<RoundedRect> rects = Rects(slider.window.Paint());
  // 0, 0.33, 0.66 and 1.
  REQUIRE(rects.size() == 7);
  CHECK(rects[5].rect.x + (rects[5].rect.width / 2) == doctest::Approx(At(1)));
}

TEST_CASE("a slider has no marks without steps, with too many or without a range") {
  for (const SliderOptions& options :
       {SliderOptions{.marks = true}, SliderOptions{.step = 1e-9, .marks = true},
        SliderOptions{.min = 1, .step = 1, .marks = true}}) {
    SliderWindow slider(options);
    CHECK(Rects(slider.window.Paint()).size() == 3);
  }
}

TEST_CASE("a slider and a progress bar shrink in a row that is short of room") {
  const Signal<double> value(1);
  TestWindow window(Row({}, Slider({.value = value}), ProgressBar({.value = 0.5})));
  window.Paint(200);
  // Its middle is now in the left half of the window.
  Press(window, 50, 10);
  CHECK(value.get() == doctest::Approx(0.5).epsilon(0.02));
}

}  // namespace
}  // namespace mimikit
