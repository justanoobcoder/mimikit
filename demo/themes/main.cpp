// Lets the user choose the colors of the app: each set is a Palette, which the AppOptions follow.

#include <array>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

struct Palette {
  const char* name = nullptr;
  ui::ColorScheme scheme = ui::ColorScheme::kLight;
  ui::Color background{};
  ui::Color text{};
  ui::Color accent{};
};

// Put the colors of your app here.
constexpr std::array<Palette, 3> kPalettes{{
  {.name = "Paper",
   .background = {.red = 0.98F, .green = 0.96F, .blue = 0.91F},
   .text = {.red = 0.24F, .green = 0.2F, .blue = 0.16F},
   .accent = {.red = 0.7F, .green = 0.33F, .blue = 0.14F}},
  {.name = "Mint",
   .background = {.red = 0.94F, .green = 0.98F, .blue = 0.96F},
   .text = {.red = 0.08F, .green = 0.22F, .blue = 0.18F},
   .accent = {.red = 0.05F, .green = 0.5F, .blue = 0.38F}},
  {.name = "Night",
   .scheme = ui::ColorScheme::kDark,
   .background = {.red = 0.1F, .green = 0.1F, .blue = 0.16F},
   .text = {.red = 0.87F, .green = 0.88F, .blue = 0.95F},
   .accent = {.red = 0.6F, .green = 0.5F, .blue = 0.95F}},
}};

// A picture of a palette: a line of text and a button on its background.
ui::Element Preview(const Palette& palette) {
  const auto bar = [](ui::Color color, float width) {
    return ui::Box({.fill = color, .radius = 4, .width = width, .height = 8}, ui::Row({}));
  };
  return ui::Box({.fill = palette.background,
                  .border = ui::ThemeColor::kBorder,
                  .radius = 8,
                  .padding = ui::Insets::All(12),
                  .width = 100},
                 ui::Column({.gap = 8, .align = ui::Align::kStart}, bar(palette.text, 60),
                            bar(palette.accent, 30)));
}

}  // namespace

int main() {
  const ui::Signal<int> chosen{0};
  const auto palette = [chosen] { return kPalettes.at(static_cast<std::size_t>(chosen.get())); };
  auto app = ui::App::Create({.id = "dev.mimikit.themes",
                              .color_scheme = [palette] { return palette().scheme; },
                              .accent = [palette] { return palette().accent; },
                              .background = [palette] { return palette().background; },
                              .text = [palette] { return palette().text; }});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<bool> on{true};

  app->OpenWindow({.title = "Themes", .size = {.width = 420, .height = 260}}, [chosen, on] {
    std::vector<ui::ChoiceItem> items;
    items.reserve(kPalettes.size());
    for (const Palette& one : kPalettes) {
      items.push_back({.name = one.name, .content = [one] { return Preview(one); }});
    }
    return ui::Column({.gap = 16, .padding = 16, .align = ui::Align::kStart},
                      ui::ChoiceGrid({.items = std::move(items),
                                      .selected = chosen,
                                      .gap = 8,
                                      .radius = 8,
                                      .accessible_name = "Theme"}),
                      ui::Switch({.on = on, .label = "All widgets follow"}),
                      ui::Button({.label = "So does this", .kind = ui::ButtonKind::kPrimary}));
  });
  return app->Run();
}
