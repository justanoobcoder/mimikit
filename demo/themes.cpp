// A template for an app whose user chooses its colors: the Appearance page of its settings. Copy it
// and put the colors of your app into Sets: each entry is one more picture on the page, and the
// window and the pictures take their colors from it. The last picture is for colors of the user.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace {

namespace ui = mimikit;

constexpr float kSidebarWidth = 209;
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

// All colors of the app. The first four go into AppOptions, and mimikit finds the others of its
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
  std::string name{};
  Palette light{};
  Palette dark{};
};

// Examples: put those of your app here.
const std::vector<ColorSet>& Sets() {
  static const std::vector<ColorSet> kSets = {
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
  };
  return kSets;
}

// What the user chose. An app would save it whenever it changes, and load it before the App is
// made; mail_settings.cpp writes and reads a file on a worker.
struct Look {
  ui::Signal<int> scheme{0};  // The place in ColorScheme.
  ui::Signal<int> set{0};     // The place in Sets, or CustomPlace.
  ui::Signal<Palette> custom_light{Sets()[0].light};
  ui::Signal<Palette> custom_dark{Sets()[0].dark};

  static int CustomPlace() { return static_cast<int>(Sets().size()); }

  // The palette of the chosen set.
  Palette Of(bool dark) const {
    const int place = set.get();
    if (place == CustomPlace()) {
      return (dark ? custom_dark : custom_light).get();
    }
    const ColorSet& chosen = Sets()[static_cast<std::size_t>(place)];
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

ui::Element Framed(float height, ui::Element picture) {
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
  items.reserve(Sets().size() + 1);
  for (const ColorSet& set : Sets()) {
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

ui::Element Appearance(const Look& look) {
  return ui::Column(
    {.gap = 12, .padding = 32}, ui::Text("Appearance", {.size = 26, .weight = 700}),
    Heading("THEME"), Card(ui::Box({.padding = ui::Insets::All(12)}, SchemeChoice(look))),
    Heading("COLORS"),
    Card(ui::Column({}, ui::Box({.padding = ui::Insets::All(12)}, SetChoice(look)))));
}

struct Page {
  std::string title{};
  ui::ImageSource icon{};
  ui::Color Palette::* color = nullptr;  // Of the icon.
};

// An icon of 16 by 16 made of lines.
ui::ImageSource Lines(std::string_view path) {
  return ui::ImageSource::Bytes(
    std::string(R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16" fill="none" )"
                R"(stroke="black" stroke-width="1.3" stroke-linecap="round" )"
                R"(stroke-linejoin="round"><path d=")") +
    std::string(path) + R"("/></svg>)");
}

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
    {"Notifications",
     Lines("M4 6.5a4 4 0 0 1 8 0c0 3 1.5 4.5 1.5 4.5h-11S4 9.5 4 6.5M6.8 13.5a1.4 1.4 0 0 0 2.4 0"),
     &Palette::alert},
    {"About", Lines("M8 1.8a6.2 6.2 0 1 0 0 12.4a6.2 6.2 0 1 0 0-12.4M8 7.5v3.5M8 5h.1"),
     &Palette::gradient_end},
  }};
}

constexpr int kAppearancePage = 2;

ui::Element PageRow(const Page& item, int place, const ui::Signal<int>& page,
                    const PaletteOf& palette) {
  const auto fill = [page, place, palette] {
    return Faded(palette().accent, page.get() == place ? 0.18F : 0);
  };
  const auto icon = [palette, color = item.color] { return palette().*color; };
  return ui::Box(
    {.fill = fill, .radius = 6},
    ui::Clickable(
      {.on_click = [page, place] { page.set(place); }},
      ui::Box(
        {.padding = {.left = 10, .top = 7, .right = 10, .bottom = 7}},
        ui::Row({.gap = 10, .align = ui::Align::kCenter}, ui::Icon(item.icon, {.color = icon}),
                ui::Text(item.title, {.color = From(palette, &Palette::sidebar_text)})))));
}

ui::Element Content(const Look& look, const PaletteOf& palette) {
  const ui::Signal<int> page{kAppearancePage};
  const std::array<Page, 5> pages = Pages();
  const auto row = [&](std::size_t place) {
    return PageRow(pages[place], static_cast<int>(place), page, palette);
  };
  return ui::Row(
    {},
    ui::Box(
      {.fill = ui::ThemeColor::kSidebar, .padding = ui::Insets::All(12), .width = kSidebarWidth},
      ui::Column({.gap = 2}, row(0), row(1), row(2), row(3), row(4))),
    ui::VerticalSeparator(),
    ui::Grow(ui::Column({},
                        ui::If([page] { return page.get() == kAppearancePage; },
                               [look] { return ui::Grow(ui::Scroll(Appearance(look))); }),
                        ui::If([page] { return page.get() != kAppearancePage; },
                               [] {
                                 return ui::Column(
                                   {.padding = 32},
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
     .text = [palette] { return palette.get().text; }});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Effect follow(
    [look, palette, dark = app->dark()] { palette.set(look.Of(dark.get())); });
  app->OpenWindow({.title = "Settings", .size = {860, 640}, .min_size = {800, 400}},
                  [&] { return Content(look, [palette] { return palette.get(); }); });
  return app->Run();
}
