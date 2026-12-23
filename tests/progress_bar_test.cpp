// ProgressBar.

#include <chrono>
#include <limits>
#include <optional>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// The part that is filled, over the track.
Rect Filled(const Frame& frame) {
  std::vector<Rect> rects;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item)) {
      rects.push_back(rect->rect);
    }
  }
  REQUIRE(rects.size() == 2);
  return rects[1];
}

TEST_CASE("a progress bar fills as far as its value, within 0 and 1") {
  const Signal<std::optional<double>> value(0.25);
  TestWindow window(Column({}, ProgressBar({.value = value})));
  CHECK(Filled(window.Paint()).width == 50);
  CHECK(window.host.invalidations == 0);
  for (const auto& [given, width] : {std::pair{2.0, 200.0F}, std::pair{-1.0, 0.0F},
                                     std::pair{std::numeric_limits<double>::quiet_NaN(), 0.0F},
                                     std::pair{std::numeric_limits<double>::infinity(), 200.0F}}) {
    value.set(given);
    CHECK(Filled(window.Paint()).width == width);
  }
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  CHECK(window.host.text_input == nullptr);
}

TEST_CASE("unknown progress moves a part back and forth, and a known one stops it") {
  const Signal<std::optional<double>> value(std::nullopt);
  TestWindow window(Column({}, ProgressBar({.value = value})));
  window.host.invalidations = 0;
  CHECK(Filled(window.Paint()).x == 0);
  CHECK(window.host.invalidations == 1);
  window.host.now += std::chrono::milliseconds(500);
  CHECK(Filled(window.Paint()).x == doctest::Approx(70));
  window.host.now += std::chrono::milliseconds(500);
  const Rect end = Filled(window.Paint());
  CHECK(end.x == doctest::Approx(140));
  CHECK(end.width == doctest::Approx(60));
  window.host.now += std::chrono::milliseconds(500);
  CHECK(Filled(window.Paint()).x == doctest::Approx(70));
  value.set(0.5);
  window.host.invalidations = 0;
  CHECK(Filled(window.Paint()).width == 100);
  CHECK(window.host.invalidations == 0);
}

TEST_CASE("a progress bar scrolled out of view asks for no frames") {
  TestWindow window(Scroll(Column({}, ProgressBar({}), Probed(10, 500).element)));
  window.host.invalidations = 0;
  window.Paint();
  CHECK(window.host.invalidations == 1);
  window.root.OnScroll({.position = {.x = 50, .y = 50}, .delta = {.y = 100}});
  window.Paint();
  window.host.invalidations = 0;
  window.Paint();
  CHECK(window.host.invalidations == 0);
}

}  // namespace
}  // namespace mimikit
