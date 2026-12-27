#include "ui/theme.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/widgets.hpp"
#include "ui/style.hpp"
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

// Checks what a field with FieldFrame::kOnFocus shows without the focus on `under`.
void CheckBareField(const Theme& theme, Color under) {
  CAPTURE(under.red);
  CAPTURE(under.blue);
  const auto seen = [under](Color fill) {
    const float part = fill.alpha;
    fill.alpha = 1;
    return Mix(under, fill, part);
  };
  const Color normal = seen(theme.bare_field);
  const Color hovered = seen(theme.bare_field_hovered);
  // Only that it shows at all: near black, the ratio is small for what the eye can tell apart.
  CHECK(Contrast(normal, under) >= 1.08F);
  CHECK(Contrast(hovered, normal) >= 1.05F);
  for (const Color fill : {normal, hovered}) {
    CHECK(Contrast(theme.text, fill) >= 4.5F);
    CHECK(Contrast(theme.bare_placeholder, fill) >= 4.5F);
    CHECK(Contrast(theme.error, fill) >= 3);
  }
}

TEST_CASE("text is readable on everything it is drawn on, in both themes") {
  for (const Theme& theme : {kLightTheme, kDarkTheme}) {
    CAPTURE(theme.background.red);
    for (const Color under :
         {theme.background, theme.button, theme.button_hovered, theme.button_pressed, theme.field,
          theme.selection, theme.selected_row, theme.hovered_field, theme.surface}) {
      CAPTURE(under.red);
      CAPTURE(under.blue);
      CHECK(Contrast(theme.text, under) >= 4.5F);
    }
    for (const Color under :
         {theme.field, theme.selection, theme.selected_row, theme.hovered_field, theme.surface}) {
      CHECK(Contrast(theme.link, under) >= 4.5F);
    }
    for (const Color under : {theme.background, theme.sidebar, theme.card}) {
      CHECK(Contrast(theme.link, under) >= 4.5F);
      CAPTURE(under.red);
      CHECK(Contrast(theme.text, under) >= 4.5F);
      CHECK(Contrast(theme.secondary_text, under) >= 4.5F);
      // The row of a list under the pointer.
      const Color row = Mix(under, theme.text, kHoveredRowPart);
      CHECK(Contrast(theme.text, row) >= 4.5F);
      CHECK(Contrast(theme.secondary_text, row) >= 4.5F);
    }
    CHECK(Contrast(theme.secondary_text, theme.selected_row) >= 4.5F);
    CHECK(Contrast(theme.secondary_text, theme.hovered_field) >= 4.5F);
    for (const Color under : {theme.selection, theme.button_hovered, theme.button_pressed}) {
      CHECK(Contrast(theme.secondary_text, under) >= 4.5F);
    }
    for (const Color fill : {theme.accent, theme.accent_hovered, theme.accent_pressed}) {
      CHECK(Contrast(theme.on_accent, fill) >= 4.5F);
    }
    // Marks need less than text.
    for (const Color under :
         {theme.background, theme.sidebar, theme.card, theme.surface, theme.field}) {
      CAPTURE(under.red);
      CHECK(Contrast(theme.error, under) >= 4.5F);
      CHECK(Contrast(theme.accent, under) >= 3);
      CHECK(Contrast(theme.ring, under) >= 3);
      CHECK(Contrast(theme.field_border, under) >= 3);
      Color bar = theme.scrollbar;
      bar.alpha = 1;
      CHECK(Contrast(Mix(under, bar, theme.scrollbar.alpha), under) >= 3);
    }
    CHECK(Contrast(theme.ring, theme.selected_row) >= 3);
    CHECK(Contrast(theme.ring, theme.track) >= 3);
    // The knob of a switch that is off.
    for (const Color under : {theme.field, theme.button_hovered, theme.button_pressed}) {
      CHECK(Contrast(theme.placeholder, under) >= 3);
    }
    // In a field, and in a Select under the pointer.
    CHECK(Contrast(theme.placeholder, theme.field) >= 4.5F);
    CHECK(Contrast(theme.placeholder, theme.hovered_field) >= 4.5F);
  }
}

TEST_CASE("text is readable in a field without its frame, which shows on every background") {
  for (const Theme& theme : {kLightTheme, kDarkTheme}) {
    CAPTURE(theme.background.red);
    for (const Color under : {theme.background, theme.sidebar, theme.card, theme.surface}) {
      CheckBareField(theme, under);
      CheckBareField(theme, Mix(under, theme.text, kHoveredRowPart));
    }
    CheckBareField(theme, theme.selected_row);
  }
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
      for (const Color under : {theme.background, theme.sidebar, theme.card, theme.selected_row}) {
        CHECK(Contrast(theme.link, under) >= 4.5F);
      }
      for (const Color fill : {theme.accent, theme.accent_hovered, theme.accent_pressed}) {
        CHECK(Contrast(theme.on_accent, fill) >= 4.5F);
      }
      CHECK(Contrast(theme.knob, theme.accent) >= 3);
      CHECK(Contrast(theme.text, theme.selection) >= 4.5F);
      CHECK(Contrast(theme.text, theme.selected_row) >= 4.5F);
      CHECK(Contrast(theme.secondary_text, theme.selection) >= 4.5F);
      CHECK(Contrast(theme.secondary_text, theme.selected_row) >= 4.5F);
      for (const Color under : {theme.background, theme.sidebar, theme.card, theme.surface,
                                theme.selected_row, theme.track}) {
        CHECK(Contrast(theme.ring, under) >= 3);
      }
      CheckBareField(theme, theme.selected_row);
      CHECK(theme.background == base.background);
    }
  }
  CHECK(WithAccent(kLightTheme, {.red = 1, .alpha = 0.2F}).accent == kRed);
}

TEST_CASE("a selected row and a field on it show with an accent and a background of the app") {
  const std::pair<Theme, float> cases[] = {
    {kLightTheme, 0.96F}, {kLightTheme, 0.9F}, {kLightTheme, 0.85F}, {kDarkTheme, 0.12F},
    {kDarkTheme, 0.19F},  {kDarkTheme, 0.22F}, {kDarkTheme, 0.25F},
  };
  for (const auto& [base, grey] : cases) {
    CAPTURE(grey);
    const Theme around =
      WithBase(base, {.background = Color{.red = grey, .green = grey, .blue = grey}});
    // The border of an invalid field under the pointer, on a selected row without an accent.
    Color hovered = around.bare_field_hovered;
    const float part = std::exchange(hovered.alpha, 1.0F);
    CHECK(Contrast(around.error, Mix(around.selected_row, hovered, part)) >= 3);
    for (const Color accent : {base.accent, kRed}) {
      CAPTURE(accent.red);
      const Theme theme = WithAccent(around, accent);
      // By channel, as a red tint on grey hardly changes the luminance.
      const Color row = theme.selected_row;
      const Color back = theme.background;
      CHECK(std::max({std::abs(row.red - back.red), std::abs(row.green - back.green),
                      std::abs(row.blue - back.blue)}) >= 0.05F);
      for (const Color under :
           {theme.background, theme.sidebar, theme.card, theme.surface, theme.selected_row}) {
        CheckBareField(theme, under);
      }
    }
  }
}

TEST_CASE("selected text shows and is readable on every fill, whatever the theme") {
  for (const Theme& base : {kLightTheme, kDarkTheme}) {
    CHECK(SelectionOn(base, std::nullopt) == base.selection);
    for (const Theme& theme :
         {base, WithAccent(base, kRed), WithAccent(base, Color{}), WithAccent(base, {1, 1, 1})}) {
      for (const Color fill : {Color{1, 1, 1}, Color{}, kRed, Color{0.5F, 0.5F, 0.5F},
                               Color{0.1F, 0.4F, 0.8F}, theme.selection}) {
        CAPTURE(theme.background.red);
        CAPTURE(theme.accent.red);
        CAPTURE(fill.red);
        CAPTURE(fill.blue);
        const Color selection = SelectionOn(theme, fill);
        CHECK(Contrast(selection, fill) >= 1.29F);
        for (const Color text : {Color{}, Color{1, 1, 1}, Color{0.5F, 0.5F, 0.5F}, kRed}) {
          CHECK(Contrast(ReadableOn(selection, text), selection) >= 4.5F);
        }
      }
    }
  }
  // As light or dark as the fill, so that most letters keep their colors.
  CHECK(ColorOn(SelectionOn(kDarkTheme, Color{1, 1, 1})) == Color{});
  CHECK(ColorOn(SelectionOn(kLightTheme, Color{})) == Color{1, 1, 1});
  // What is readable already stays, and so does what is not to be seen.
  CHECK(ReadableOn({1, 1, 1}, {0.2F, 0.2F, 0.2F, 0.9F}) == Color{0.2F, 0.2F, 0.2F, 0.9F});
  CHECK(ReadableOn({1, 1, 1}, {1, 1, 1, 0}) == Color{1, 1, 1, 0});
}

TEST_CASE("text and marks show on a selected row, whatever the accent") {
  for (const Theme& base : {kLightTheme, kDarkTheme}) {
    for (const Theme& around :
         {base, WithAccent(base, {.red = 0.38F, .green = 0.8F, .blue = 1}), WithAccent(base, kRed),
          WithAccent(base, Color{}), WithAccent(base, {1, 1, 1}), WithAccent(base, {1, 1, 0})}) {
      CAPTURE(around.accent.red);
      CAPTURE(around.accent.blue);
      const Theme theme = OnAccent(around);
      for (const Color under :
           {around.accent, theme.background, theme.card, theme.sidebar, theme.button,
            theme.button_hovered, theme.button_pressed, theme.field, theme.bare_field,
            theme.bare_field_hovered, theme.hovered_field, theme.selected_row, theme.selection}) {
        CHECK(Contrast(theme.text, under) >= 4.5F);
        CHECK(Contrast(theme.secondary_text, under) >= 4.5F);
        CHECK(Contrast(theme.error, under) >= 4.5F);
        CHECK(Contrast(theme.placeholder, under) >= 4.5F);
        CHECK(Contrast(theme.bare_placeholder, under) >= 4.5F);
        CHECK(Contrast(theme.ring, under) >= 3);
        CHECK(Contrast(theme.field_border, under) >= 3);
      }
      for (const Color fill : {theme.accent, theme.accent_hovered, theme.accent_pressed}) {
        CHECK(Contrast(theme.on_accent, fill) >= 4.5F);
        CHECK(Contrast(fill, around.accent) >= 1.5F);
      }
    }
  }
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
    const Theme theme = WithBase(base, {.background = background});
    CHECK(theme.background == Color{background.red, background.green, background.blue});
    CHECK(theme.text == base.text);
    CHECK(theme.accent == base.accent);
    for (const Color under :
         {theme.background, theme.button, theme.button_hovered, theme.button_pressed, theme.field,
          theme.selection, theme.selected_row, theme.hovered_field, theme.surface, theme.sidebar,
          theme.card}) {
      CAPTURE(under.red);
      CHECK(Contrast(theme.text, under) >= 4.5F);
    }
    for (const Color under :
         {theme.background, theme.sidebar, theme.card, theme.surface, theme.field}) {
      CHECK(Contrast(theme.field_border, under) >= 3);
      CHECK(Contrast(theme.secondary_text, under) >= 4.5F);
      CHECK(Contrast(theme.error, under) >= 4.5F);
    }
    for (const Color under : {theme.background, theme.sidebar, theme.card, theme.surface}) {
      CheckBareField(theme, under);
    }
    CHECK(theme.button != theme.background);
    CHECK(theme.border != theme.background);
  }
  CHECK(WithBase(kDarkTheme, {.background = Color{.red = 0.02F, .green = 0.12F, .blue = 0.13F}})
          .button.red == doctest::Approx(0.13F));
}

TEST_CASE("a sidebar and a text of the app are taken as they are, and what goes with them shows") {
  struct Case {
    Theme base{};
    Color background{};
    Color sidebar{};
    Color text{};
  };
  const Case cases[] = {
    {kDarkTheme, {0.18F, 0.2F, 0.25F}, {0.14F, 0.16F, 0.2F}, {0.93F, 0.94F, 0.96F}},
    {kDarkTheme, {}, {0.03F, 0.03F, 0.03F}, {1, 1, 1}},
    {kLightTheme, {0.98F, 0.98F, 0.98F}, {0.9F, 0.9F, 0.9F}, {0.1F, 0.12F, 0.18F}},
    {kLightTheme, {1, 1, 1}, {0.95F, 0.94F, 0.92F}, {}},
  };
  for (const auto& [base, background, sidebar, text] : cases) {
    CAPTURE(text.red);
    const Theme theme =
      WithBase(base, {.background = background, .sidebar = sidebar, .text = text});
    CHECK(theme.background == background);
    CHECK(theme.sidebar == sidebar);
    CHECK(theme.text == text);
    CHECK(theme.secondary_text != text);
    CHECK(theme.placeholder != text);
    for (const Theme& shown : {theme, WithAccent(theme, kRed)}) {
      for (const Color under : {shown.background, shown.sidebar, shown.card, shown.surface,
                                shown.field, shown.hovered_field, shown.selected_row}) {
        CAPTURE(under.red);
        CHECK(Contrast(shown.text, under) >= 4.5F);
        CHECK(Contrast(shown.secondary_text, under) >= 4.5F);
      }
      for (const Color under :
           {shown.background, shown.sidebar, shown.card, shown.surface, shown.field}) {
        CHECK(Contrast(shown.error, under) >= 4.5F);
        CHECK(Contrast(shown.field_border, under) >= 3);
        CHECK(Contrast(shown.ring, under) >= 3);
      }
      CHECK(Contrast(shown.placeholder, shown.field) >= 4.5F);
      for (const Color under : {shown.background, shown.sidebar, shown.card, shown.surface}) {
        CheckBareField(shown, under);
      }
    }
  }
}

// Whether `color` is a red and no grey.
bool IsRed(Color color) {
  return color.red > color.green + 0.15F && color.red > color.blue + 0.15F;
}

TEST_CASE(
  "an error stays red with a background and a text of the app that are far from the scheme") {
  const Color dark{0.05F, 0.05F, 0.08F};
  const Color pale{0.96F, 0.95F, 0.94F};
  for (const auto& [base, background, text] :
       {std::tuple{kLightTheme, dark, pale}, std::tuple{kDarkTheme, pale, dark}}) {
    CAPTURE(background.red);
    const Theme theme = WithBase(base, {.background = background, .text = text});
    CHECK(IsRed(theme.error));
    CHECK(theme.ring.blue > theme.ring.red + 0.15F);
    for (const Color under : {theme.background, theme.sidebar, theme.card, theme.field}) {
      CHECK(Contrast(theme.error, under) >= 4.5F);
      CHECK(Contrast(theme.ring, under) >= 3);
    }
  }
}

TEST_CASE("a sidebar far from the background does not cost the marks beside it their color") {
  for (const auto& [base, sidebar] : {std::pair{kLightTheme, Color{0.13F, 0.13F, 0.19F}},
                                      std::pair{kDarkTheme, Color{1, 1, 1}}}) {
    CAPTURE(sidebar.red);
    const Theme theme = WithBase(base, {.sidebar = sidebar});
    CHECK(theme.sidebar == sidebar);
    CHECK(IsRed(theme.error));
    for (const Color under : {theme.background, theme.card, theme.surface, theme.field}) {
      CHECK(Contrast(theme.error, under) >= 4.5F);
      CHECK(Contrast(theme.field_border, under) >= 3);
      CHECK(Contrast(theme.ring, under) >= 3);
      CheckBareField(theme, under);
    }
  }
}

TEST_CASE("a text of the app that is hard to read does so alone, and its alpha is ignored") {
  const Color grey{.red = 0.5F, .green = 0.5F, .blue = 0.5F, .alpha = 0.1F};
  const Theme theme = WithBase(kDarkTheme, {.text = grey});
  CHECK(theme.text == Color{.red = 0.5F, .green = 0.5F, .blue = 0.5F});
  CHECK(theme.secondary_text == theme.text);
  CHECK(theme.background == kDarkTheme.background);
  CHECK(WithBase(kDarkTheme, {.sidebar = grey}).sidebar == theme.text);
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
  CHECK(fill() == theme.accent_hovered);  // The pointer is still there.
  Press(window, 5, 5);
  CHECK(fill() == theme.accent_pressed);
  Release(window, 5, 5);
  window.root.OnPointer({.action = PointerAction::kLeave});
  CHECK(fill() == theme.accent);
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{theme.on_accent});
  disabled.set(true);
  CHECK(fill().alpha == 0);
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{theme.disabled_text});
}

TEST_CASE("a normal button that is selected looks like a primary one") {
  const auto fill = [](ButtonKind kind) {
    TestWindow window(Button({.label = "all", .selected = true, .kind = kind}));
    return std::get<RoundedRect>(window.Paint(100, 40).items.at(0)).fill;
  };
  CHECK(fill(ButtonKind::kNormal) == kLightTheme.accent);
  CHECK(fill(ButtonKind::kPrimary) == kLightTheme.accent);
}

TEST_CASE("the shades of a fill can be told apart, and black or white is readable on them") {
  for (const Color fill :
       {kRed, Color{}, Color{1, 1, 1}, Color{1, 1, 0}, Color{0, 0, 1}, Color{0.8F, 0.2F, 0.2F},
        Color{0.22F, 0.22F, 0.22F}, Color{0.46F, 0.46F, 0.46F}, Color{0.67F, 0.67F, 0.67F}}) {
    CAPTURE(fill.red);
    CAPTURE(fill.blue);
    const FillColors colors = ColorsOfFill(fill, kLightTheme.background, std::nullopt);
    CHECK(colors.normal == fill);
    for (const Color shade : {colors.normal, colors.hovered, colors.pressed}) {
      CHECK(Contrast(colors.on, shade) >= 4.5F);
    }
    CHECK(Contrast(colors.hovered, fill) > 1.03F);
    CHECK(Contrast(colors.pressed, colors.hovered) > 1.03F);
  }
  // White text on a color that black would be easier to read on: the shades get darker.
  const Color white{1, 1, 1};
  const FillColors colors = ColorsOfFill(kRed, kLightTheme.background, white);
  CHECK(Contrast(white, colors.pressed) > Contrast(white, kRed));
  // The same holds for what is seen of a translucent fill.
  for (const Color background : {kLightTheme.background, kDarkTheme.background}) {
    for (const Color fill :
         {Color{0, 0, 0}, white, Color{0.38F, 0.56F, 0.56F}, Color{0.8F, 0.2F, 0.2F}}) {
      for (const float alpha : {0.0F, 0.25F, 0.5F}) {
        CAPTURE(background.red);
        CAPTURE(fill.red);
        CAPTURE(alpha);
        const auto seen = [&background](Color shade) {
          const float part = shade.alpha;
          shade.alpha = 1;
          return Mix(background, shade, part);
        };
        const FillColors faded =
          ColorsOfFill({fill.red, fill.green, fill.blue, alpha}, background, std::nullopt);
        CHECK(Contrast(seen(faded.hovered), seen(faded.normal)) > 1.05F);
        CHECK(Contrast(seen(faded.pressed), seen(faded.hovered)) > 1.05F);
        CHECK(Contrast(faded.on, seen(faded.pressed)) >= 4.5F);
      }
    }
  }
  const Color faint{.red = 1, .alpha = 0.1F};
  CHECK(ColorsOfFill(faint, kLightTheme.background, std::nullopt).on == Color{});
  CHECK(ColorsOfFill(faint, kDarkTheme.background, std::nullopt).on == white);
}

TEST_CASE("a button has the fill of the app in each state, and a label that shows on it") {
  const Signal<bool> disabled{false};
  const Signal<Color> fill{Color{.red = 0.5F}};
  TestWindow window(
    Button({.label = "delete", .disabled = disabled, .selected = true, .fill = fill}));
  const auto button = [&window] {
    return std::get<RoundedRect>(window.Paint(100, 40).items.at(0));
  };
  const Color white{1, 1, 1};
  const FillColors colors = ColorsOfFill(fill.Peek(), kLightTheme.background, std::nullopt);
  CHECK(button().fill == colors.normal);
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{white});
  Send(window, PointerAction::kMove, 5, 5);
  CHECK(button().fill == colors.hovered);
  Press(window, 5, 5);
  CHECK(button().fill == colors.pressed);
  Release(window, 5, 5);
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  CHECK(button().border_width == style::kRingWidth);
  CHECK(button().border_color == white);
  Send(window, PointerAction::kLeave, 0, 0);
  fill.set(Color{1, 1, 0});
  CHECK(button().fill == Color{1, 1, 0});
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{Color{}});
  disabled.set(true);
  CHECK(button().fill == kLightTheme.button_disabled);
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{kLightTheme.disabled_text});
}

TEST_CASE("a button has the label color of the app, with and without a fill") {
  const Signal<Color> color{kRed};
  const Signal<bool> disabled{false};
  TestWindow window(Column({}, Button({.label = "a", .disabled = disabled, .color = color}),
                           Button({.label = "b", .fill = Color{}, .color = color}),
                           Button({.label = "c", .kind = ButtonKind::kPrimary, .color = color}),
                           Text("after")));
  const Color text = kLightTheme.text;
  CHECK(TextColors(window.Paint(200, 300)) == std::vector{kRed, kRed, kRed, text});
  CHECK(Fills(window.Paint(200, 300)) ==
        std::vector{kLightTheme.button, Color{}, kLightTheme.accent});
  const Color green{0, 1, 0};
  color.set(green);
  disabled.set(true);
  CHECK(TextColors(window.Paint(200, 300)) ==
        std::vector{kLightTheme.disabled_text, green, green, text});
}

TEST_CASE("a flat button shows its fill only for the pointer, and the accent is as on a primary") {
  TestWindow window(
    Button({.label = "all", .kind = ButtonKind::kFlat, .fill = ThemeColor::kAccent}));
  const auto fill = [&window] {
    return std::get<RoundedRect>(window.Paint(100, 40).items.at(0)).fill;
  };
  CHECK(fill().alpha == 0);
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{kLightTheme.text});
  Send(window, PointerAction::kMove, 5, 5);
  CHECK(fill() == kLightTheme.accent_hovered);
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{kLightTheme.on_accent});
}

TEST_CASE("the ring of a flat button shows on what is behind it, and on its fill") {
  const Signal<bool> disabled{false};
  TestWindow window(Button(
    {.label = "all", .disabled = disabled, .kind = ButtonKind::kFlat, .fill = Color{0.5F, 0, 0}}));
  const auto button = [&window] {
    return std::get<RoundedRect>(window.Paint(100, 40).items.at(0));
  };
  window.Paint(100, 40);
  window.root.OnFocusChange(true);
  Down(window, Key::kTab);
  CHECK(button().border_width == style::kRingWidth);
  CHECK(button().border_color == kLightTheme.ring);
  Send(window, PointerAction::kMove, 5, 5);
  CHECK(button().border_color == Color{1, 1, 1});
  Press(window, 5, 5);
  CHECK(button().fill == ColorsOfFill({0.5F, 0, 0}, kLightTheme.background, std::nullopt).pressed);
  Release(window, 5, 5);
  disabled.set(true);
  CHECK(button().fill.alpha == 0);
}

TEST_CASE("the shades of a button keep away from the label color of the app") {
  TestWindow window(Button({.label = "a", .fill = kRed, .color = Color{1, 1, 1}}));
  window.Paint(100, 40);
  Send(window, PointerAction::kMove, 5, 5);
  const Color hovered = std::get<RoundedRect>(window.Paint(100, 40).items.at(0)).fill;
  CHECK(hovered.red < 1);
  CHECK(hovered.green == 0);
}

TEST_CASE("a fill in a color of the theme follows the theme, and so does the label on it") {
  TestWindow window(Button({.label = "a", .fill = ThemeColor::kCard}));
  CHECK(Fills(window.Paint(100, 40)) == std::vector{kLightTheme.card});
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{Color{}});
  window.root.set_theme(kDarkTheme);
  CHECK(Fills(window.Paint(100, 40)) == std::vector{kDarkTheme.card});
  CHECK(TextColors(window.Paint(100, 40)) == std::vector{Color{1, 1, 1}});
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

TEST_CASE("single colors of the app are taken as they are, with and without an accent") {
  const BaseColors colors{.background = Color{0.06F, 0.06F, 0.08F},
                          .secondary_text = Color{0.5F, 0.5F, 0.55F, 0.3F},
                          .error = Color{0.8F, 0.2F, 0.3F},
                          .card = Color{0.1F, 0.1F, 0.13F},
                          .border = Color{1, 1, 1, 0.07F},
                          .hovered_row = Color{1, 1, 1, 0.045F},
                          .selected_row = Color{0.55F, 0.49F, 1, 0.13F}};
  for (const std::optional<Color> accent : {std::optional<Color>(), std::optional<Color>(kRed)}) {
    const Theme theme = ThemesOf(true, {.base = colors, .accent = accent}).window;
    CHECK(theme.secondary_text == Color{0.5F, 0.5F, 0.55F});
    CHECK(theme.error == colors.error);
    CHECK(theme.card == colors.card);
    CHECK(theme.border == colors.border);
    CHECK(theme.hovered_row == colors.hovered_row);
    CHECK(theme.selected_row == colors.selected_row);
    // The pale text does not cost the selection its color, and marks show on the row.
    CHECK(theme.selection != theme.field);
    const Color row = Mix(theme.background, Color{0.55F, 0.49F, 1}, 0.13F);
    CHECK(Contrast(theme.ring, row) >= 3);
    CHECK(Contrast(theme.link, row) >= 4.5F);
    CheckBareField(WithBase(kDarkTheme, {.background = colors.background}), theme.card);
  }
}

TEST_CASE("a sidebar with a text of its own has colors that show on it") {
  const Color dark{0.09F, 0.1F, 0.15F};
  const Color pale{0.9F, 0.91F, 0.94F};
  const Color row{0.5F, 0.5F, 1, 0.2F};
  for (const bool window_dark : {false, true}) {
    for (const auto& [fill, text] : {std::pair{dark, pale}, std::pair{pale, dark}}) {
      for (const std::optional<Color> accent :
           {std::optional<Color>(), std::optional<Color>(kRed)}) {
        CAPTURE(window_dark);
        CAPTURE(fill.red);
        const Themes themes = ThemesOf(
          window_dark, {.base = {.sidebar = fill, .error = Color{0.7F, 0, 0}, .selected_row = row},
                        .accent = accent,
                        .sidebar_text = text});
        REQUIRE(themes.sidebar.has_value());
        const Theme& theme = *themes.sidebar;
        CHECK(themes.window.sidebar == fill);
        CHECK(theme.sidebar == fill);
        CHECK(theme.text == text);
        CHECK(theme.accent == themes.window.accent);
        CHECK(theme.selected_row == row);
        CHECK(theme.secondary_text != text);
        CHECK(IsRed(theme.error));
        for (const Color under : {fill, theme.card, theme.field, theme.button,
                                  Mix(fill, theme.text, theme.hovered_row.alpha)}) {
          CAPTURE(under.red);
          CHECK(Contrast(theme.text, under) >= 4.5F);
          CHECK(Contrast(theme.secondary_text, under) >= 4.5F);
        }
        CHECK(Contrast(theme.error, fill) >= 4.5F);
        CHECK(Contrast(theme.ring, fill) >= 3);
        CHECK(Contrast(theme.field_border, fill) >= 3);
      }
    }
  }
  CHECK_FALSE(ThemesOf(true, {.base = {.sidebar = pale}}).sidebar.has_value());
}

TEST_CASE("what lies on a sidebar takes its text color, also in the row that is dragged") {
  const Color pale{0.9F, 0.91F, 0.94F};
  const Themes themes =
    ThemesOf(false, {.base = {.sidebar = Color{0.09F, 0.1F, 0.15F}}, .sidebar_text = pale});
  const Color window_text = themes.window.text;
  const auto colors = [](TestWindow& window, const Themes& chosen) {
    window.root.set_themes(chosen);
    return TextColors(window.Paint(200, 200));
  };
  const auto part = [](Element child) {
    return Box({.fill = ThemeColor::kSidebar}, std::move(child));
  };

  TestWindow boxes(
    Column({}, Text("before"),
           part(Column({}, Text("in"), Text("less", {.color = ThemeColor::kSecondaryText}),
                       part(Text("nested")), Text("own", {.color = kRed}))),
           Box({.fill = ThemeColor::kCard}, Text("after"))));
  CHECK(colors(boxes, themes) ==
        std::vector{window_text, pale, themes.sidebar->secondary_text, pale, kRed, window_text});
  CHECK(colors(boxes, {.window = themes.window}) == std::vector{window_text, window_text,
                                                                themes.window.secondary_text,
                                                                window_text, kRed, window_text});

  TestWindow panel(SidePanel({.pinned = Signal<bool>(true)}, Text("in"), Text("beside")));
  CHECK(colors(panel, themes) == std::vector{window_text, pale});

  // A selected row, and what is around it afterwards.
  const Signal<std::vector<int>> items{std::vector{1, 2}};
  const auto key = [](int item) { return item; };
  TestWindow list(part(ListView(items, key, [](const Signal<int>&) { return Text("row"); },
                                {.selected = Signal<std::optional<int>>(1)})));
  CHECK(colors(list, themes) == std::vector{themes.window.on_accent, pale});

  TestWindow dragged(
    part(Reorderable(items, key, [](const Signal<int>&) { return DragHandle(Text("row")); }, {})));
  colors(dragged, themes);
  Press(dragged, 5, 5);
  Send(dragged, PointerAction::kMove, 5, 30);
  CHECK(colors(dragged, themes) == std::vector{pale, pale});
}

}  // namespace
}  // namespace mimikit
