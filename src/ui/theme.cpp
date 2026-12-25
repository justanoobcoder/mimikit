#include "ui/theme.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <variant>

#include "mimikit/color.hpp"

namespace mimikit {
namespace {

constexpr Color kBlack{};
constexpr Color kWhite{.red = 1, .green = 1, .blue = 1};
// Below this luminance, white has more contrast to a color than black.
constexpr float kMiddle = 0.179F;
// How far a fill goes to white or black under the pointer and when pressed.
constexpr float kHoveredPart = 0.12F;
constexpr float kPressedPart = 0.3F;
// The least contrasts of WCAG 2.2, level AA.
constexpr float kTextContrast = 4.5F;
constexpr float kMarkContrast = 3;

// The relative luminance of WCAG 2.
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

// Returns the color of `fill` with an opaque `top` laid over it, `part` as strong.
Color Covered(Color fill, Color top, float part) {
  const float below = fill.alpha * (1 - part);
  const float alpha = part + below;
  const auto channel = [&](float under, float over) {
    return ((over * part) + (under * below)) / alpha;
  };
  return {.red = channel(fill.red, top.red),
          .green = channel(fill.green, top.green),
          .blue = channel(fill.blue, top.blue),
          .alpha = alpha};
}

// Returns `base` with `part` of `accent`, or as much less as `text` on it needs to be readable.
Color Tinted(Color base, Color accent, float part, Color text) {
  while (part > 0 && Contrast(text, Mix(base, accent, part)) < kTextContrast) {
    part -= 0.01F;
  }
  return Mix(base, accent, std::max(part, 0.0F));
}

// Returns `mark`, or as little closer to `text` as it needs for `contrast` to each color of `under`
// and to `sidebar`. Without such a color `sidebar` does not count, as one that is far from the
// others must not cost the mark its color everywhere; and at last it is `text`.
Color Shown(Color mark, Color text, std::initializer_list<Color> under,
            float contrast = kMarkContrast, std::optional<Color> sidebar = std::nullopt) {
  std::optional<Color> beside;  // Shows on all but the sidebar.
  for (int percent = 0; percent < 100; ++percent) {
    const Color color = Mix(mark, text, static_cast<float>(percent) / 100);
    const auto shows = [&](Color below) { return Contrast(color, below) >= contrast; };
    if (!std::ranges::all_of(under, shows)) {
      continue;
    }
    if (!sidebar || shows(*sidebar)) {
      return color;
    }
    if (!beside) {
      beside = color;
    }
  }
  return beside.value_or(text);
}

// Returns `ring` as it shows on all that `theme` draws it on.
Color RingFor(const Theme& theme, Color ring) {
  return Shown(
    ring, theme.text,
    {theme.background, theme.card, theme.surface, theme.field, theme.selected_row, theme.track},
    kMarkContrast, theme.sidebar);
}

// Returns `link` as it can be read on all that text of `theme` lies on.
Color LinkFor(const Theme& theme, Color link) {
  return Shown(link, theme.text,
               {theme.background, theme.card, theme.surface, theme.field, theme.hovered_row,
                theme.selected_row, theme.selection},
               kTextContrast, theme.sidebar);
}

// Returns what a field with FieldFrame::kOnFocus under the pointer shows on `under`. Without the
// pointer, its text is easier to read.
Color UnderBareField(const Theme& theme, Color under) {
  return Covered(under, theme.bare_field_hovered, theme.bare_field_hovered.alpha);
}

// Changes the colors on such a field as far as they need it to show wherever the field may be.
void ShowOnBareField(Theme& theme) {
  const Color on_row = UnderBareField(theme, theme.selected_row);
  theme.error = Shown(theme.error, theme.text, {on_row});
  theme.bare_placeholder =
    Shown(theme.secondary_text, theme.text,
          {UnderBareField(theme, theme.background), UnderBareField(theme, theme.card),
           UnderBareField(theme, theme.surface), on_row},
          kTextContrast, UnderBareField(theme, theme.sidebar));
}

// Gives `theme` this background, and moves along the colors that lie on it.
void MoveTo(Theme& theme, Color background) {
  background.alpha = 1;
  const Color old = theme.background;
  theme.background = background;
  const auto moved = [](float value, float from, float to) {
    return std::clamp(value + to - from, 0.0F, 1.0F);
  };
  for (Color Theme::* const member :
       {&Theme::button, &Theme::button_hovered, &Theme::button_pressed, &Theme::button_disabled,
        &Theme::field, &Theme::field_border, &Theme::track, &Theme::selection, &Theme::selected_row,
        &Theme::hovered_row, &Theme::surface, &Theme::surface_border, &Theme::sidebar, &Theme::card,
        &Theme::border}) {
    Color& color = theme.*member;
    color.red = moved(color.red, old.red, background.red);
    color.green = moved(color.green, old.green, background.green);
    color.blue = moved(color.blue, old.blue, background.blue);
  }
}

// Gives `theme` this text, and the paler kinds of it between it and the background.
void SetText(Theme& theme, Color text) {
  // How far they are on the way to the background, about as in the themes of the library.
  constexpr float kSecondaryPart = 0.22F;
  constexpr float kPlaceholderPart = 0.34F;
  constexpr float kDisabledPart = 0.55F;

  text.alpha = 1;
  theme.text = text;
  theme.secondary_text =
    Shown(Mix(text, theme.background, kSecondaryPart), text,
          {theme.background, theme.card, theme.surface, theme.field, theme.hovered_row,
           theme.selected_row, theme.selection, theme.button_hovered, theme.button_pressed},
          kTextContrast, theme.sidebar);
  theme.placeholder = Shown(Mix(text, theme.background, kPlaceholderPart), text,
                            {theme.field, theme.hovered_row}, kTextContrast);
  theme.disabled_text = Mix(text, theme.background, kDisabledPart);
}

}  // namespace

Color Mix(Color from, Color to, float part) {
  return {.red = std::lerp(from.red, to.red, part),
          .green = std::lerp(from.green, to.green, part),
          .blue = std::lerp(from.blue, to.blue, part),
          .alpha = std::lerp(from.alpha, to.alpha, part)};
}

Theme WithBase(Theme theme, const BaseColors& colors) {
  if (colors.background) {
    MoveTo(theme, *colors.background);
  }
  if (colors.sidebar) {
    theme.sidebar = *colors.sidebar;
    theme.sidebar.alpha = 1;
  }
  if (colors.text) {
    SetText(theme, *colors.text);
  }
  if (colors == BaseColors{}) {
    return theme;
  }
  // Only now, as marks that were fitted to a text which is then replaced could lose their color.
  theme.field_border =
    Shown(theme.field_border, theme.text,
          {theme.background, theme.card, theme.surface, theme.field}, kMarkContrast, theme.sidebar);
  theme.error =
    Shown(theme.error, theme.text, {theme.background, theme.card, theme.surface, theme.field},
          kTextContrast, theme.sidebar);
  theme.ring = RingFor(theme, theme.ring);
  theme.link = LinkFor(theme, theme.link);
  ShowOnBareField(theme);
  return theme;
}

Theme WithAccent(Theme theme, Color accent) {
  // Below this luminance, white has a contrast of at least 3, which is enough for a shape such as a
  // knob.
  constexpr float kWhiteShows = 0.3F;

  accent.alpha = 1;
  const float luminance = Luminance(accent);
  const bool light = luminance > kMiddle;
  theme.accent = accent;
  // Away from the color on it, so that text stays readable. A white knob on a light accent loses
  // some contrast to it meanwhile, which a shape of its size can.
  theme.accent_hovered = Mix(accent, light ? kWhite : kBlack, kHoveredPart);
  theme.accent_pressed = Mix(accent, light ? kWhite : kBlack, kPressedPart);
  theme.on_accent = ColorOn(accent);
  theme.knob = luminance > kWhiteShows ? kBlack : kWhite;
  theme.selection = Tinted(theme.field, accent, 0.3F, theme.secondary_text);
  theme.selected_row = Tinted(theme.background, accent, 0.25F, theme.secondary_text);
  theme.ring = RingFor(theme, accent);
  theme.link = LinkFor(theme, accent);
  ShowOnBareField(theme);
  return theme;
}

Theme OnAccent(const Theme& theme) {
  const Color on = theme.on_accent;
  // Away from the text, so that it only gets easier to read.
  const auto shade = [&](float part) { return Mix(theme.accent, ColorOn(on), part); };
  Theme result = theme;
  for (Color Theme::* const member : {&Theme::text, &Theme::secondary_text, &Theme::error,
                                      &Theme::placeholder, &Theme::bare_placeholder, &Theme::ring,
                                      &Theme::link, &Theme::accent, &Theme::field_border}) {
    result.*member = on;
  }
  result.accent_hovered = Mix(on, theme.accent, kHoveredPart);
  result.accent_pressed = Mix(on, theme.accent, kPressedPart);
  result.on_accent = shade(0.6F);
  result.knob = result.on_accent;
  result.disabled_text = Mix(theme.accent, on, 0.6F);
  result.border = Mix(theme.accent, on, 0.3F);
  result.surface_border = result.border;
  result.scrollbar = Faded(on, 0.8F);
  for (Color Theme::* const member : {&Theme::background, &Theme::sidebar, &Theme::card,
                                      &Theme::surface, &Theme::button_disabled}) {
    result.*member = shade(0.1F);
  }
  result.button = shade(0.2F);
  result.hovered_row = shade(0.2F);
  result.bare_field = shade(0.2F);
  result.bare_field_hovered = shade(0.3F);
  result.track = shade(0.3F);
  result.button_hovered = shade(0.3F);
  result.field = shade(0.3F);
  result.button_pressed = shade(0.45F);
  result.selected_row = shade(0.45F);
  result.selection = shade(0.6F);
  return result;
}

Color ColorOn(Color fill) { return Luminance(fill) > kMiddle ? kBlack : kWhite; }

FillColors ColorsOfFill(Color fill, Color background, std::optional<Color> text) {
  // Beyond these luminances a step away from the text would hardly show. One towards it leaves a
  // contrast of at least 4.5 to black or white, whichever is on the fill. The step under the
  // pointer is still faint on a few strong colors in between, such as magenta; that of a press is
  // not.
  constexpr float kPale = 0.4F;
  constexpr float kDeep = 0.04F;

  Color opaque = fill;
  opaque.alpha = 1;
  const Color seen = Mix(background, opaque, fill.alpha);
  const float luminance = Luminance(seen);
  const Color on = ColorOn(seen);
  // ColorOn of the text is the end that is far from it.
  Color end = ColorOn(text.value_or(on));
  if (luminance > kPale) {
    end = kBlack;
  } else if (luminance < kDeep) {
    end = kWhite;
  }
  return {.normal = fill,
          .hovered = Covered(fill, end, kHoveredPart),
          .pressed = Covered(fill, end, kPressedPart),
          .on = on};
}

Color Resolve(const Theme& theme, const ThemedColor& color) {
  if (const Color* own = std::get_if<Color>(&color.value())) {
    return *own;
  }
  switch (*std::get_if<ThemeColor>(&color.value())) {
    case ThemeColor::kText:
      break;
    case ThemeColor::kSecondaryText:
      return theme.secondary_text;
    case ThemeColor::kDisabledText:
      return theme.disabled_text;
    case ThemeColor::kError:
      return theme.error;
    case ThemeColor::kAccent:
      return theme.accent;
    case ThemeColor::kLink:
      return theme.link;
    case ThemeColor::kOnAccent:
      return theme.on_accent;
    case ThemeColor::kBackground:
      return theme.background;
    case ThemeColor::kSidebar:
      return theme.sidebar;
    case ThemeColor::kCard:
      return theme.card;
    case ThemeColor::kBorder:
      return theme.border;
  }
  return theme.text;
}

Color ResolveMark(const Theme& theme, const ThemedColor& color) {
  return color == ThemedColor(ThemeColor::kAccent) ? theme.ring : Resolve(theme, color);
}

}  // namespace mimikit
