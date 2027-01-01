// A template for an app whose user chooses its colors: the Appearance page of its settings. Copy it
// and put the colors of your app into kSets: each entry is one more picture on the page, and the
// window and the pictures take their colors from it. The last picture is for colors of the user.

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace {

namespace ui = mimikit;

constexpr float kSidebarWidth = 209;
// Of the page beside the sidebar. In a wider window it stays in the middle, or the pictures of the
// themes would be stretched.
constexpr float kPageWidth = 650;
constexpr float kPreviewRadius = 8;

// Returns the color 0xRRGGBB.
constexpr ui::Color Rgb(unsigned int hex) {
  const auto channel = [hex](unsigned int shift) {
    return static_cast<float>((hex >> shift) & 0xFFU) / 255;
  };
  return {.red = channel(16), .green = channel(8), .blue = channel(0)};
}

ui::Color Faded(ui::Color color, float alpha) {
  color.alpha = alpha;
  return color;
}

// All colors of the app. The first five go into AppOptions, and mimikit finds the others of its
// widgets by them. What is below is for the widgets of the app.
struct Palette {
  ui::Color background{};
  ui::Color text{};
  ui::Color sidebar{};
  ui::Color accent{};
  ui::Color sidebar_text{};

  ui::Color gradient_end{};  // Of what goes from the accent to another color.
  ui::Color alert{};
  ui::Color star{};
  ui::Color done{};

  bool operator==(const Palette&) const = default;
};

struct ColorSet {
  const char* name = nullptr;
  Palette light{};
  Palette dark{};
};

// Examples: put those of your app here.
constexpr auto kSets = std::to_array<ColorSet>({
  {.name = "Violet",
   .light = {.background = Rgb(0xFFFFFF),
             .text = Rgb(0x1B1B22),
             .sidebar = Rgb(0xF3F1EE),
             .accent = Rgb(0x6D55F5),
             .sidebar_text = Rgb(0x4A4A55),
             .gradient_end = Rgb(0xD9468F),
             .alert = Rgb(0xD0312D),
             .star = Rgb(0xB86E00),
             .done = Rgb(0x16835A)},
   .dark = {.background = Rgb(0x0E0E14),
            .text = Rgb(0xF4F3EF),
            .sidebar = Rgb(0x101017),
            .accent = Rgb(0x8B7CFF),
            .sidebar_text = Rgb(0xB4B3BD),
            .gradient_end = Rgb(0xFF7EB6),
            .alert = Rgb(0xFF7EB6),
            .star = Rgb(0xFFB454),
            .done = Rgb(0x5EE6A8)}},
  {.name = "Mono",
   .light = {.background = Rgb(0xFFFFFF),
             .text = Rgb(0x111111),
             .sidebar = Rgb(0xF7F7F7),
             .accent = Rgb(0x222222),
             .sidebar_text = Rgb(0x444444),
             .gradient_end = Rgb(0x777777),
             .alert = Rgb(0xB3261E),
             .star = Rgb(0x8A6100),
             .done = Rgb(0x2E7D4F)},
   .dark = {.background = Rgb(0x000000),
            .text = Rgb(0xF2F2F2),
            .sidebar = Rgb(0x0A0A0A),
            .accent = Rgb(0xD0D0D0),
            .sidebar_text = Rgb(0xB0B0B0),
            .gradient_end = Rgb(0x8A8A8A),
            .alert = Rgb(0xFF8A80),
            .star = Rgb(0xE6C15A),
            .done = Rgb(0x8FD6A8)}},
  {.name = "Slate",
   .light = {.background = Rgb(0xF6F8FB),
             .text = Rgb(0x1F2937),
             .sidebar = Rgb(0xE6EBF2),
             .accent = Rgb(0x2F6FB0),
             .sidebar_text = Rgb(0x445064),
             .gradient_end = Rgb(0x2A8C9E),
             .alert = Rgb(0xBF3B4B),
             .star = Rgb(0x9A6700),
             .done = Rgb(0x2B7F5C)},
   .dark = {.background = Rgb(0x2B323E),
            .text = Rgb(0xE8ECF3),
            .sidebar = Rgb(0x242A35),
            .accent = Rgb(0x86BFD3),
            .sidebar_text = Rgb(0xC2CAD8),
            .gradient_end = Rgb(0x9DB6E8),
            .alert = Rgb(0xF29AA3),
            .star = Rgb(0xEBCB8B),
            .done = Rgb(0xA9D39A)}},
});

constexpr std::string_view kBell =
  "M4 6.5a4 4 0 0 1 8 0c0 3 1.5 4.5 1.5 4.5h-11S4 9.5 4 6.5M6.8 13.5a1.4 1.4 0 0 0 2.4 0";

// A line in the large picture of the Custom colors: an icon, as the path of an SVG of 16 by 16 that
// is drawn in lines, and its color.
struct PreviewLine {
  std::string_view icon{};
  ui::Color Palette::* color = nullptr;
};

// Add, remove or change lines here: the picture is as high as they need. An array needs at least
// one, so for none, take the For out of LargePreview too.
constexpr auto kPreviewLines = std::to_array<PreviewLine>({
  {"M8 1.8l1.9 4 4.3.6-3.1 3 .8 4.4L8 11.7l-3.9 2.1.8-4.4-3.1-3 4.3-.6z", &Palette::star},
  {"M3 8.5l3.5 3.5L13 4.5", &Palette::done},
  {kBell, &Palette::alert},
});

// What the user chose. An app would save it whenever it changes, and load it before the App is
// made; mail_settings.cpp writes and reads a file on a worker.
struct Look {
  ui::Signal<int> scheme{0};  // The place in ColorScheme.
  ui::Signal<int> set{0};     // The place in kSets, or CustomPlace.
  ui::Signal<Palette> custom_light{kSets[0].light};
  ui::Signal<Palette> custom_dark{kSets[0].dark};
  ui::Signal<int> icons{0};  // Of the sidebar: 0 for one color each, 1 for that of the text.

  static int CustomPlace() { return static_cast<int>(kSets.size()); }

  // The palette of the chosen set.
  Palette Of(bool dark) const {
    const int place = set.get();
    if (place == CustomPlace()) {
      return (dark ? custom_dark : custom_light).get();
    }
    const ColorSet& chosen = kSets[static_cast<std::size_t>(place)];
    return dark ? chosen.dark : chosen.light;
  }
};

using PaletteOf = std::function<Palette()>;

// Returns what follows one color of a palette.
std::function<ui::Color()> From(PaletteOf palette, ui::Color Palette::* color) {
  return [palette = std::move(palette), color] { return palette().*color; };
}

// The same for a paler one: `part` of the way from the background of the palette to that color.
std::function<ui::Color()> Dimmed(PaletteOf palette, ui::Color Palette::* color, float part) {
  return [palette = std::move(palette), color, part] {
    const Palette now = palette();
    const auto mix = [part](float from, float to) { return std::lerp(from, to, part); };
    const ui::Color from = now.background;
    const ui::Color to = now.*color;
    return ui::Color{.red = mix(from.red, to.red),
                     .green = mix(from.green, to.green),
                     .blue = mix(from.blue, to.blue)};
  };
}

// A bar in place of a text, over `part` of the width.
ui::Element Bar(std::function<ui::Color()> color, float part, float height = 4) {
  return ui::Row(
    {},
    ui::Grow(
      ui::Box({.fill = std::move(color), .radius = height / 2, .height = height}, ui::Column({})),
      part),
    ui::Grow(ui::Column({}), 1 - part));
}

// A picture of a window in the colors of `palette`, whose corners at the left and the right have
// these radii.
ui::Element Miniature(const PaletteOf& palette, float left, float right) {
  return ui::Row(
    {},
    ui::Grow(ui::Box({.fill = From(palette, &Palette::sidebar),
                      .corners = ui::Corners{.top_left = left, .bottom_left = left},
                      .padding = ui::Insets::All(6)},
                     Bar(From(palette, &Palette::accent), 1)),
             0.3F),
    ui::Box({.fill = Dimmed(palette, &Palette::text, 0.12F), .width = 1}, ui::Column({})),
    ui::Grow(ui::Box({.fill = From(palette, &Palette::background),
                      .corners = ui::Corners{.top_right = right, .bottom_right = right},
                      .padding = {.left = 7, .top = 8, .right = 7}},
                     ui::Column({.gap = 5}, Bar(From(palette, &Palette::text), 0.7F, 5),
                                Bar(Dimmed(palette, &Palette::text, 0.25F), 1),
                                Bar(Dimmed(palette, &Palette::text, 0.25F), 0.85F))),
             0.7F));
}

// Without a height, it is as high as the picture needs.
ui::Element Framed(std::optional<float> height, ui::Element picture) {
  return ui::Box({.border = ui::ThemeColor::kBorder,
                  .radius = kPreviewRadius,
                  .padding = ui::Insets::All(1),
                  .height = height},
                 std::move(picture));
}

ui::Element Preview(float height, const PaletteOf& palette) {
  constexpr float kInner = kPreviewRadius - 1;
  return Framed(height, Miniature(palette, kInner, kInner));
}

// Half of it light and half of it dark.
ui::Element Preview(float height, const PaletteOf& light, const PaletteOf& dark) {
  constexpr float kInner = kPreviewRadius - 1;
  return Framed(height, ui::Row({}, ui::Grow(Miniature(light, kInner, 0)),
                                ui::Grow(Miniature(dark, 0, kInner))));
}

ui::Element Dot(ui::Prop<ui::ThemedColor> color, float size) {
  return ui::Box({.fill = std::move(color),
                  .border = ui::ThemeColor::kSecondaryText,
                  .radius = size / 2,
                  .width = size,
                  .height = size},
                 ui::Column({}));
}

// Dots in the colors of `palette`, each partly over the one before.
ui::Element Dots(const PaletteOf& palette) {
  constexpr float kSize = 20;
  constexpr float kStep = 14;
  const auto dot = [&palette](int place, ui::Color Palette::* color) {
    return ui::Box({.padding = {.left = kStep * static_cast<float>(place)}},
                   Dot(From(palette, color), kSize));
  };
  return ui::Stack({.horizontal = ui::Align::kStart}, dot(0, &Palette::accent),
                   dot(1, &Palette::gradient_end), dot(2, &Palette::star), dot(3, &Palette::done),
                   dot(4, &Palette::alert));
}

// An icon of 16 by 16 made of lines.
ui::ImageSource Lines(std::string_view path) {
  return ui::ImageSource::Bytes(
    std::string(R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16" fill="none" )"
                R"(stroke="black" stroke-width="1.3" stroke-linecap="round" )"
                R"(stroke-linejoin="round"><path d=")") +
    std::string(path) + R"("/></svg>)");
}

ui::Element Card(ui::Element content) {
  return ui::Box({.fill = ui::ThemeColor::kCard, .border = ui::ThemeColor::kBorder, .radius = 12},
                 std::move(content));
}

ui::Element Heading(std::string text) {
  return ui::Box(
    {.padding = {.top = 12}},
    ui::Text(std::move(text),
             {.size = 11, .family = "monospace", .color = ui::ThemeColor::kSecondaryText}));
}

ui::Element SchemeChoice(const Look& look) {
  constexpr float kHeight = 104;
  const PaletteOf light = [look] { return look.Of(false); };
  const PaletteOf dark = [look] { return look.Of(true); };
  // In the order of ColorScheme.
  return ui::ChoiceGrid({.items = {{"System", [=] { return Preview(kHeight, light, dark); }},
                                   {"Light", [=] { return Preview(kHeight, light); }},
                                   {"Dark", [=] { return Preview(kHeight, dark); }}},
                         .selected = look.scheme,
                         .columns = 3,
                         .gap = 8,
                         .radius = kPreviewRadius,
                         .accessible_name = "Theme"});
}

ui::Element SetChoice(const Look& look) {
  constexpr float kHeight = 74;
  std::vector<ui::ChoiceItem> items;
  items.reserve(kSets.size() + 1);
  for (const ColorSet& set : kSets) {
    items.push_back({set.name, [&set] {
                       return Preview(
                         kHeight, [&set] { return set.light; }, [&set] { return set.dark; });
                     }});
  }
  items.push_back(
    {"Custom", [look] {
       const PaletteOf light = [look] { return look.custom_light.get(); };
       const PaletteOf dark = [look] { return look.custom_dark.get(); };
       return ui::Stack(
         {}, Preview(kHeight, light, dark),
         ui::Column({.align = ui::Align::kCenter, .justify = ui::Justify::kCenter}, Dots(dark)));
     }});
  return ui::ChoiceGrid({.items = std::move(items),
                         .selected = look.set,
                         .columns = 4,
                         .gap = 8,
                         .radius = kPreviewRadius,
                         .accessible_name = "Colors"});
}

// What the user edits of the custom colors.
struct Editor {
  ui::Signal<int> dark{0};     // Which palette: 0 for the light one, 1 for the dark one.
  ui::Signal<int> role{0};     // The place in kRoles.
  ui::Signal<int> swatch{-1};  // The place in kSwatches of its color, -1 for another.
  ui::Signal<std::string> hex{std::string()};  // What is in the field for it.
};

struct Role {
  const char* name = nullptr;
  ui::Color Palette::* color = nullptr;
};

constexpr std::array<Role, 9> kRoles = {{{"Background", &Palette::background},
                                         {"Text", &Palette::text},
                                         {"Sidebar", &Palette::sidebar},
                                         {"Sidebar text", &Palette::sidebar_text},
                                         {"Accent", &Palette::accent},
                                         {"Gradient end", &Palette::gradient_end},
                                         {"Delete & alerts", &Palette::alert},
                                         {"Stars & reminders", &Palette::star},
                                         {"Done", &Palette::done}}};

constexpr std::array<unsigned int, 16> kSwatches = {
  0x0E0E14, 0x000000, 0x2B323E, 0x4A4A55, 0xFFFFFF, 0xF3F1EE, 0xE6EBF2, 0xFF4B33,
  0xFFB454, 0xFFD75E, 0x16A765, 0x5EE6A8, 0x2A9DB5, 0x3B82F6, 0x8B7CFF, 0xFF7EB6};

std::string ToHex(ui::Color color) {
  constexpr std::string_view kDigits = "0123456789ABCDEF";
  std::string text = "#";
  for (const float channel : {color.red, color.green, color.blue}) {
    const auto value = static_cast<std::size_t>(std::lround(channel * 255));
    text += kDigits[value / 16];
    text += kDigits[value % 16];
  }
  return text;
}

// Reads "#RRGGBB", also without the "#".
std::optional<ui::Color> FromHex(std::string_view text) {
  if (text.starts_with('#')) {
    text.remove_prefix(1);
  }
  unsigned int hex = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), hex, 16);
  if (text.size() != 6 || error != std::errc() || end != text.data() + text.size()) {
    return std::nullopt;
  }
  return Rgb(hex);
}

const ui::Signal<Palette>& Edited(const Look& look, int dark) {
  return dark == 1 ? look.custom_dark : look.custom_light;
}

// The color that is edited now. Subscribes nothing.
ui::Color ColorNow(const Look& look, const Editor& editor) {
  return Edited(look, editor.dark.Peek()).Peek().*
         kRoles[static_cast<std::size_t>(editor.role.Peek())].color;
}

// Sets that color, and has the field and the dots show it.
void SetColor(const Look& look, const Editor& editor, ui::Color color) {
  const ui::Signal<Palette>& edited = Edited(look, editor.dark.Peek());
  Palette palette = edited.Peek();
  palette.*kRoles[static_cast<std::size_t>(editor.role.Peek())].color = color;
  edited.set(palette);
  // Not while the user types the same color in another way.
  if (FromHex(editor.hex.Peek()) != color) {
    editor.hex.set(ToHex(color));
  }
  const auto* const swatch =
    std::ranges::find_if(kSwatches, [color](unsigned int hex) { return Rgb(hex) == color; });
  editor.swatch.set(swatch == kSwatches.end() ? -1 : static_cast<int>(swatch - kSwatches.begin()));
}

// Keeps the color that is edited, the field for it and the dots below that the same, and starts
// with the palette that is shown, for as long as the effects live.
std::vector<ui::Effect> Connect(const Look& look, const Editor& editor,
                                const ui::Computed<bool>& shown_dark) {
  std::vector<ui::Effect> effects;
  effects.reserve(4);
  effects.emplace_back([editor, shown_dark] { editor.dark.set(shown_dark.get() ? 1 : 0); });
  // Before the two below, which would else write what is in the field to another role.
  effects.emplace_back([look, editor] {
    const Role& role = kRoles[static_cast<std::size_t>(editor.role.get())];
    SetColor(look, editor, Edited(look, editor.dark.get()).get().*role.color);
  });
  effects.emplace_back([look, editor] {
    if (const std::optional<ui::Color> color = FromHex(editor.hex.get())) {
      SetColor(look, editor, *color);
    } else {
      editor.swatch.set(-1);  // So that a click on any dot is a change.
    }
  });
  effects.emplace_back([look, editor] {
    if (const int swatch = editor.swatch.get(); swatch >= 0) {
      SetColor(look, editor, Rgb(kSwatches[static_cast<std::size_t>(swatch)]));
    }
  });
  return effects;
}

ui::Element Names(ui::Prop<std::string> title, std::string note) {
  return ui::Column(
    {.gap = 1}, ui::Text(std::move(title), {.weight = 600}),
    ui::Text(std::move(note), {.size = 12, .color = ui::ThemeColor::kSecondaryText}));
}

// A part of a card with the control at the right.
ui::Element Beside(ui::Prop<std::string> title, std::string note, ui::Element control) {
  return ui::Row({.gap = 16, .align = ui::Align::kCenter},
                 ui::Grow(Names(std::move(title), std::move(note))), std::move(control));
}

ui::Element Part(ui::Element content) {
  return ui::Column(
    {}, ui::Separator(),
    ui::Box({.padding = {.left = 16, .top = 12, .right = 16, .bottom = 12}}, std::move(content)));
}

// A picture of a window that shows every color of `palette`.
ui::Element LargePreview(const PaletteOf& palette) {
  constexpr float kInner = kPreviewRadius - 1;
  const auto folder = [&palette](ui::Color Palette::* color) {
    return ui::Row(
      {.gap = 5, .align = ui::Align::kCenter},
      ui::Box({.fill = From(palette, color), .radius = 2, .width = 5, .height = 5}, ui::Column({})),
      ui::Grow(Bar(From(palette, &Palette::sidebar_text), 0.8F)));
  };
  const auto line = [palette](const ui::Signal<std::size_t>& place) {
    const PreviewLine& shown = kPreviewLines[place.Peek()];
    return ui::Row({.gap = 8, .align = ui::Align::kCenter},
                   ui::Grow(ui::Column({.gap = 4}, Bar(From(palette, &Palette::text), 0.8F),
                                       Bar(Dimmed(palette, &Palette::text, 0.5F), 0.6F))),
                   ui::Icon(Lines(shown.icon), {.size = 12, .color = From(palette, shown.color)}));
  };
  std::vector<std::size_t> places(kPreviewLines.size());
  std::ranges::iota(places, std::size_t{0});
  return Framed(
    std::nullopt,
    ui::Row(
      {},
      ui::Box(
        {.fill = From(palette, &Palette::sidebar),
         .corners = ui::Corners{.top_left = kInner, .bottom_left = kInner},
         .padding = ui::Insets::All(8),
         .width = 58},
        ui::Column({.gap = 9}, Bar(From(palette, &Palette::accent), 1), folder(&Palette::accent),
                   folder(&Palette::alert), folder(&Palette::star), folder(&Palette::done))),
      ui::Box({.fill = Dimmed(palette, &Palette::text, 0.12F), .width = 1}, ui::Column({})),
      ui::Grow(ui::Box(
        {.fill = From(palette, &Palette::background),
         .corners = ui::Corners{.top_right = kInner, .bottom_right = kInner},
         .padding = ui::Insets::All(10)},
        ui::Column(
          {.gap = 12},
          ui::For(
            places, [](std::size_t place) { return place; }, line),
          ui::Row({.justify = ui::Justify::kEnd},
                  ui::Box({.fill = From(palette, &Palette::accent),
                           .fill_end = From(palette, &Palette::gradient_end),
                           .fill_direction = ui::GradientDirection::kRight,
                           .radius = 5,
                           .padding = {.left = 12, .top = 4, .right = 12, .bottom = 4}},
                          ui::Text("Send", {.size = 11,
                                            .weight = 600,
                                            .color = From(palette, &Palette::background)}))))))));
}

ui::Element RoleChoice(const Editor& editor, const PaletteOf& palette) {
  std::vector<ui::ChoiceItem> items;
  items.reserve(kRoles.size());
  for (const Role& role : kRoles) {
    items.push_back({role.name, [role, palette] {
                       return ui::Box({.border = ui::ThemeColor::kBorder,
                                       .radius = 6,
                                       .padding = {.left = 8, .top = 5, .right = 8, .bottom = 5}},
                                      ui::Row({.gap = 8, .align = ui::Align::kCenter},
                                              Dot(From(palette, role.color), 16),
                                              ui::Text(role.name, {.max_lines = 1})));
                     }});
  }
  return ui::ChoiceGrid({.items = std::move(items),
                         .selected = editor.role,
                         .columns = 2,
                         .radius = 6,
                         .show_names = false,
                         .accessible_name = "Color to change"});
}

ui::Element Swatches(const Editor& editor) {
  constexpr float kSize = 20;
  std::vector<ui::ChoiceItem> items;
  items.reserve(kSwatches.size());
  for (const unsigned int hex : kSwatches) {
    items.push_back({ToHex(Rgb(hex)), [hex] { return Dot(Rgb(hex), kSize); }});
  }
  return ui::ChoiceGrid({.items = std::move(items),
                         .selected = editor.swatch,
                         .radius = kSize / 2,
                         .show_names = false,
                         .accessible_name = "Suggested colors"});
}

// A new field for each role of each palette, or Undo would bring the color of one to another.
ui::Element HexField(const Editor& editor) {
  const auto edited = [editor] { return std::vector{(2 * editor.role.get()) + editor.dark.get()}; };
  return ui::Box({.width = 110},
                 ui::For(
                   edited, [](int key) { return key; },
                   [hex = editor.hex](const ui::Signal<int>& /*key*/) {
                     return ui::TextField({.value = hex,
                                           .invalid = [hex] { return !FromHex(hex.get()); },
                                           .accessible_name = "Hex color"});
                   }));
}

// Shown below the sets while the custom one is chosen.
ui::Element CustomColors(const Look& look, const Editor& editor) {
  const auto copy_items = [look, editor] {
    std::vector<ui::MenuItem> items;
    items.reserve(kSets.size());
    for (const ColorSet& set : kSets) {
      items.push_back({.label = set.name, .on_click = [look, editor, &set] {
                         look.custom_light.set(set.light);
                         look.custom_dark.set(set.dark);
                         SetColor(look, editor, ColorNow(look, editor));
                       }});
    }
    return items;
  };
  const PaletteOf palette = [look, dark = editor.dark] { return Edited(look, dark.get()).get(); };
  return ui::Column(
    {},
    Part(Beside("Start from", "Copies the light and dark colors of a set, to change from there",
                ui::MenuButton({.label = "Choose…", .items = copy_items}))),
    Part(Beside(
      "Editing", "The light and dark themes each have their own colors",
      ui::Segmented(
        {.items = {"Light", "Dark"}, .selected = editor.dark, .accessible_name = "Editing"}))),
    Part(ui::Row({.gap = 8, .align = ui::Align::kStart},
                 ui::Box({.padding = {.top = 8}, .width = 176}, LargePreview(palette)),
                 ui::Grow(RoleChoice(editor, palette)))),
    Part(ui::Column({.gap = 8},
                    Beside(
                      [role = editor.role] {
                        return std::string(kRoles[static_cast<std::size_t>(role.get())].name);
                      },
                      "A hex color, or one of these", HexField(editor)),
                    ui::If([hex = editor.hex] { return !FromHex(hex.get()); },
                           [] {
                             return ui::Text(
                               "Write it as #8B7CFF. Until then, the color stays as it was.",
                               {.size = 12, .color = ui::ThemeColor::kError});
                           }),
                    Swatches(editor))),
    Part(Beside("Sidebar icons", "Each in its own color, or all in that of the sidebar text",
                ui::Segmented({.items = {"Multicolor", "One color"},
                               .selected = look.icons,
                               .accessible_name = "Sidebar icons"}))));
}

ui::Element Appearance(const Look& look, const Editor& editor) {
  ui::Element page = ui::Column(
    {.gap = 12, .padding = 32}, ui::Text("Appearance", {.size = 26, .weight = 700}),
    Heading("THEME"), Card(ui::Box({.padding = ui::Insets::All(12)}, SchemeChoice(look))),
    Heading("COLORS"),
    Card(ui::Column({}, ui::Box({.padding = ui::Insets::All(12)}, SetChoice(look)),
                    ui::If([set = look.set] { return set.get() == Look::CustomPlace(); },
                           [look, editor] { return CustomColors(look, editor); }))));
  return ui::Column({.align = ui::Align::kCenter}, ui::Box({.width = kPageWidth}, std::move(page)));
}

struct Page {
  std::string title{};
  ui::ImageSource icon{};
  ui::Color Palette::* color = nullptr;  // Of the icon.
};

std::array<Page, 5> Pages() {
  return {{
    {"General", Lines("M2 4h6M11 4h3M9.5 2.5v3M2 8h2M7 8h7M5.5 6.5v3M2 12h6M11 12h3M9.5 10.5v3"),
     &Palette::done},
    {"Accounts",
     Lines("M6 7.5a2.5 2.5 0 1 0 0-5a2.5 2.5 0 1 0 0 5M1.5 13.5a4.5 4.5 0 0 1 9 0"
           "M11 2.8a2.5 2.5 0 0 1 0 4.4M12.5 9.7a4.5 4.5 0 0 1 2 3.8"),
     &Palette::star},
    {"Appearance",
     Lines("M1.5 8C4 2.7 12 2.7 14.5 8C12 13.3 4 13.3 1.5 8M8 6a2 2 0 1 0 0 4a2 2 0 1 0 0-4"),
     &Palette::accent},
    {"Notifications", Lines(kBell), &Palette::alert},
    {"About", Lines("M8 1.8a6.2 6.2 0 1 0 0 12.4a6.2 6.2 0 1 0 0-12.4M8 7.5v3.5M8 5h.1"),
     &Palette::gradient_end},
  }};
}

constexpr int kAppearancePage = 2;

ui::Element PageRow(const Page& item, int place, const ui::Signal<int>& page, const Look& look,
                    const PaletteOf& palette) {
  const auto fill = [page, place, palette] {
    return Faded(palette().accent, page.get() == place ? 0.18F : 0);
  };
  const auto icon = [icons = look.icons, palette, color = item.color] {
    return palette().*(icons.get() == 0 ? color : &Palette::sidebar_text);
  };
  return ui::Box(
    {.fill = fill, .radius = 6},
    ui::Clickable({.on_click = [page, place] { page.set(place); }},
                  ui::Box({.padding = {.left = 10, .top = 7, .right = 10, .bottom = 7}},
                          ui::Row({.gap = 10, .align = ui::Align::kCenter},
                                  ui::Icon(item.icon, {.color = icon}), ui::Text(item.title)))));
}

ui::Element Content(const Look& look, const PaletteOf& palette, const Editor& editor) {
  const ui::Signal<int> page{kAppearancePage};
  const std::array<Page, 5> pages = Pages();
  const auto row = [&](std::size_t place) {
    return PageRow(pages[place], static_cast<int>(place), page, look, palette);
  };
  return ui::Row(
    {},
    ui::Box(
      {.fill = ui::ThemeColor::kSidebar, .padding = ui::Insets::All(12), .width = kSidebarWidth},
      ui::Column({.gap = 2}, row(0), row(1), row(2), row(3), row(4))),
    ui::VerticalSeparator(),
    ui::Grow(
      ui::Column({},
                 ui::If([page] { return page.get() == kAppearancePage; },
                        [look, editor] { return ui::Grow(ui::Scroll(Appearance(look, editor))); }),
                 ui::If([page] { return page.get() != kAppearancePage; },
                        [] {
                          return ui::Column({.padding = 32},
                                            ui::Text("This page is empty in the demo.",
                                                     {.color = ui::ThemeColor::kSecondaryText}));
                        }))));
}

}  // namespace

int main() {
  const Look look;
  // The palette of now. The App needs it to be made, and only the App knows whether it is dark, so
  // an Effect sets it below.
  const ui::Signal<Palette> palette{look.Of(false)};
  auto app = ui::App::Create(
    {.id = "dev.mimikit.themes",
     .color_scheme = [scheme = look.scheme] { return static_cast<ui::ColorScheme>(scheme.get()); },
     .accent = [palette] { return palette.get().accent; },
     .background = [palette] { return palette.get().background; },
     .sidebar = [palette] { return palette.get().sidebar; },
     .text = [palette] { return palette.get().text; },
     .sidebar_text = [palette] { return palette.get().sidebar_text; }});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Effect follow(
    [look, palette, dark = app->dark()] { palette.set(look.Of(dark.get())); });
  const Editor editor;
  const std::vector<ui::Effect> effects = Connect(look, editor, app->dark());
  app->OpenWindow({.title = "Settings", .size = {860, 640}, .min_size = {860, 400}},
                  [&] { return Content(look, [palette] { return palette.get(); }, editor); });
  return app->Run();
}
