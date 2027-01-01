// Checkbox, Switch, Segmented, Select and ChoiceGrid, each bound to a signal.

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

ui::Element Dot(ui::Color color) {
  return ui::Box({.fill = color, .radius = 12, .width = 24, .height = 24}, ui::Row({}));
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.choices"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<bool> agreed{false};
  const ui::Signal<bool> wifi{true};
  const ui::Signal<int> size{1};
  const ui::Signal<int> city{-1};
  const ui::Signal<int> color{0};

  app->OpenWindow({.title = "Choices", .size = {.width = 420, .height = 320}}, [=] {
    return ui::Column(
      {.gap = 16, .padding = 16, .align = ui::Align::kStart},
      ui::Checkbox({.checked = agreed, .label = "I agree"}),
      ui::Switch({.on = wifi, .label = "Wi-Fi"}),
      ui::Segmented(
        {.items = {"Small", "Medium", "Large"}, .selected = size, .accessible_name = "Size"}),
      ui::Select({.items = std::vector<std::string>{"Amsterdam", "Berlin", "London", "Paris"},
                  .selected = city,
                  .placeholder = "Choose a city",
                  .accessible_name = "City"}),
      ui::ChoiceGrid({.items = {{.name = "Red", .content = [] { return Dot({.red = 0.8F}); }},
                                {.name = "Green", .content = [] { return Dot({.green = 0.6F}); }},
                                {.name = "Blue", .content = [] { return Dot({.blue = 0.9F}); }}},
                      .selected = color,
                      .gap = 4,
                      .radius = 12,
                      .show_names = false,
                      .accessible_name = "Color"}));
  });
  return app->Run();
}
