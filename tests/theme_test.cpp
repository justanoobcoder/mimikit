#include "ui/theme.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// The relative luminance and the contrast ratio of WCAG 2.
float Luminance(Color color) {
  const auto linear = [](float value) {
    return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
  };
  return (0.2126F * linear(color.red)) + (0.7152F * linear(color.green)) +
         (0.0722F * linear(color.blue));
}

float Contrast(Color a, Color b) {
  const float first = Luminance(a);
  const float second = Luminance(b);
  return (std::max(first, second) + 0.05F) / (std::min(first, second) + 0.05F);
}

TEST_CASE("text is readable on everything it is drawn on, in both themes") {
  for (const Theme& theme : {kLightTheme, kDarkTheme}) {
    CAPTURE(theme.background.red);
    for (const Color under :
         {theme.background, theme.button, theme.button_hovered, theme.button_pressed, theme.field,
          theme.selection, theme.selected_row, theme.hovered_row, theme.surface}) {
      CAPTURE(under.red);
      CAPTURE(under.blue);
      CHECK(Contrast(theme.text, under) >= 4.5F);
    }
    for (const Color under : {theme.background, theme.sidebar, theme.card}) {
      CAPTURE(under.red);
      CHECK(Contrast(theme.text, under) >= 4.5F);
      CHECK(Contrast(theme.secondary_text, under) >= 4.5F);
      CHECK(Contrast(theme.accent, under) >= 3);
    }
    // Marks need less than text.
    for (const Color fill : {theme.accent, theme.accent_hovered, theme.accent_pressed}) {
      CHECK(Contrast(theme.on_accent, fill) >= 3);
    }
    CHECK(Contrast(theme.accent, theme.background) >= 3);
    CHECK(Contrast(theme.ring, theme.background) >= 3);
    // Fainter on purpose.
    CHECK(Contrast(theme.placeholder, theme.field) >= 3);
  }
  CHECK(Contrast(kDarkTheme.placeholder, kDarkTheme.field) >= 4.5F);
}

TEST_CASE("the knob of a switch is white unless the accent is too pale for it") {
  const auto knob = [](Color accent) { return WithAccent(kDarkTheme, accent).knob; };
  CHECK(knob({.red = 0.55F, .green = 0.49F, .blue = 1}) == Color{1, 1, 1});
  CHECK(knob({.red = 0.38F, .green = 0.8F, .blue = 1}) == Color{});
}

TEST_CASE("text is readable on what an accent of the app colors") {
  for (const Color accent :
       {Color{.red = 0.38F, .green = 0.8F, .blue = 1}, kRed, Color{}, Color{1, 1, 1},
        Color{1, 1, 0}, Color{0, 0, 0.5F}, Color{0.46F, 0.46F, 0.46F}}) {
    CAPTURE(accent.red);
    CAPTURE(accent.blue);
    for (const Theme& base : {kLightTheme, kDarkTheme}) {
      const Theme theme = WithAccent(base, accent);
      CHECK(theme.accent == accent);
      for (const Color fill : {theme.accent, theme.accent_hovered, theme.accent_pressed}) {
        CHECK(Contrast(theme.on_accent, fill) >= 4.5F);
      }
      CHECK(Contrast(theme.knob, theme.accent) >= 3);
      CHECK(Contrast(theme.text, theme.selection) >= 4.5F);
      CHECK(Contrast(theme.text, theme.selected_row) >= 4.5F);
      CHECK(theme.background == base.background);
    }
  }
  CHECK(WithAccent(kLightTheme, {.red = 1, .alpha = 0.2F}).accent == kRed);
}

TEST_CASE("the colors on a background of the app keep their distance to it and are readable") {
  const std::pair<Theme, Color> cases[] = {
    {kDarkTheme, {.red = 0.05F, .green = 0.05F, .blue = 0.07F}},
    {kDarkTheme, {.alpha = 0.5F}},
    {kLightTheme, {.red = 1, .green = 1, .blue = 1}},
    {kLightTheme, {.red = 0.97F, .green = 0.95F, .blue = 0.9F}},
  };
  for (const auto& [base, background] : cases) {
    CAPTURE(background.red);
    const Theme theme = WithBackground(base, background);
    CHECK(theme.background == Color{background.red, background.green, background.blue});
    CHECK(theme.text == base.text);
    CHECK(theme.accent == base.accent);
    for (const Color under :
         {theme.background, theme.button, theme.button_hovered, theme.button_pressed, theme.field,
          theme.selection, theme.selected_row, theme.hovered_row, theme.surface, theme.sidebar,
          theme.card}) {
      CAPTURE(under.red);
      CHECK(Contrast(theme.text, under) >= 4.5F);
    }
    CHECK(theme.button != theme.background);
    CHECK(theme.border != theme.background);
  }
  CHECK(WithBackground(kDarkTheme, {.red = 0.02F, .green = 0.12F, .blue = 0.13F}).button.red ==
        doctest::Approx(0.13F));
}

std::vector<Color> Fills(const Frame& frame) {
  std::vector<Color> fills;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item)) {
      fills.push_back(rect->fill);
    }
  }
  return fills;
}

std::vector<Color> TextColors(const Frame& frame) {
  std::vector<Color> colors;
  for (const GlyphRun& run : Runs(frame)) {
    colors.push_back(run.color);
  }
  return colors;
}

TEST_CASE("another theme repaints the widgets with its colors and lays nothing out") {
  Probed box(10, 10);
  Probe* const probe = box.probe;
  const Signal<std::string> empty{std::string()};
  TestWindow window(Column({}, Button({.label = "off", .disabled = true}), Button({.label = "on"}),
                           Text("plain"), Text("own", {.color = kRed}),
                           TextField({.value = empty, .placeholder = "hint"}),
                           std::move(box.element)));
  window.Paint(200, 300);
  const int measures = probe->measures();
  const int arranges = probe->arranges();
  const int matches = window.fonts.matches;

  window.root.set_theme(kLightTheme);
  CHECK(window.host.invalidations == 0);
  window.root.set_theme(kDarkTheme);
  CHECK(window.host.invalidations == 1);
  const Frame frame = window.Paint(200, 300);

  const Theme& dark = kDarkTheme;
  CHECK(frame.background == dark.background);
  CHECK(TextColors(frame) ==
        std::vector{dark.disabled_text, dark.text, dark.text, kRed, dark.placeholder});
  CHECK(Fills(frame) ==
        std::vector{dark.button_disabled, dark.button, dark.field, RoundedRect{}.fill});
  CHECK(probe->measures() == measures);
  CHECK(probe->arranges() == arranges);
  CHECK(window.fonts.matches == matches);
}

TEST_CASE("a primary button has the accent color in each state, and a ring that shows on it") {
  const Signal<bool> disabled{false};
  TestWindow window(Button({.label = "save", .disabled = disabled, .kind = ButtonKind::kPrimary}));
  const auto button = [&window] {
    return std::get<RoundedRect>(window.Paint(100, 40).items.at(0));
  };
  const Theme& theme = kLightTheme;
  CHECK(button().fill == theme.accent);
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{theme.on_accent});
  Send(window, PointerAction::kMove, 5, 5);
  CHECK(button().fill == theme.accent_hovered);
  Press(window, 5, 5);
  CHECK(button().fill == theme.accent_pressed);
  Release(window, 5, 5);
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  CHECK(button().border_width == style::kRingWidth);
  CHECK(button().border_color == theme.on_accent);
  disabled.set(true);
  CHECK(button().fill == theme.button_disabled);
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{theme.disabled_text});
}

TEST_CASE("a flat button has a background only for the pointer, a press or being selected") {
  const Signal<bool> disabled{false};
  const Signal<bool> selected{false};
  TestWindow window(Button(
    {.label = "all", .disabled = disabled, .selected = selected, .kind = ButtonKind::kFlat}));
  const auto fill = [&window] {
    return std::get<RoundedRect>(window.Paint(100, 40).items.at(0)).fill;
  };
  const Theme& theme = kLightTheme;
  CHECK(fill().alpha == 0);
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{theme.text});
  Send(window, PointerAction::kMove, 5, 5);
  CHECK(fill() == theme.button_hovered);
  Press(window, 5, 5);
  CHECK(fill() == theme.button_pressed);
  Release(window, 5, 5);
  CHECK_FALSE(selected.Peek());
  selected.set(true);
  CHECK(fill() == theme.selected_row);
  Press(window, 5, 5);
  CHECK(fill() == theme.button_pressed);
  Release(window, 5, 5);
  disabled.set(true);
  CHECK(fill().alpha == 0);
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{theme.disabled_text});
}

TEST_CASE("a normal button shows that it is selected, a primary one does not") {
  const auto fill = [](ButtonKind kind) {
    TestWindow window(Button({.label = "all", .selected = true, .kind = kind}));
    return std::get<RoundedRect>(window.Paint(100, 40).items.at(0)).fill;
  };
  CHECK(fill(ButtonKind::kNormal) == kLightTheme.selected_row);
  CHECK(fill(ButtonKind::kPrimary) == kLightTheme.accent);
}

TEST_CASE("a text in a color of the theme follows the theme, and a function can choose another") {
  const Signal<bool> off{false};
  TestWindow window(Column({}, Text("note", {.color = ThemeColor::kSecondaryText}),
                           Text("setting", {.color = [off] {
                                  return off.get() ? ThemeColor::kDisabledText : ThemeColor::kText;
                                }})));
  CHECK(TextColors(window.Paint(200, 300)) ==
        std::vector{kLightTheme.secondary_text, kLightTheme.text});

  window.root.set_theme(kDarkTheme);
  CHECK(TextColors(window.Paint(200, 300)) ==
        std::vector{kDarkTheme.secondary_text, kDarkTheme.text});

  off.set(true);
  CHECK(TextColors(window.Paint(200, 300)) ==
        std::vector{kDarkTheme.secondary_text, kDarkTheme.disabled_text});
}

}  // namespace
}  // namespace mimikit
