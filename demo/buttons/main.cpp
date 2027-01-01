// Button: its kinds, an icon with a Tooltip, a color of its own, and one that is held.

#include <cstdlib>
#include <iostream>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.buttons"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<int> clicks{0};
  const ui::Signal<bool> held{false};
  const ui::ImageSource plus = ui::ImageSource::Bytes(
    R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16">
         <path d="M7 2h2v5h5v2H9v5H7V9H2V7h5z"/>
       </svg>)");

  app->OpenWindow({.title = "Buttons", .size = {.width = 480, .height = 240}}, [=] {
    const auto count = [clicks] { clicks.Update([](int& value) { ++value; }); };
    return ui::Column(
      {.gap = 12, .padding = 16},
      ui::Text([clicks] { return "Clicks: " + std::to_string(clicks.get()); }),
      ui::Wrap(
        {.gap = 8}, ui::Button({.label = "Normal", .on_click = count}),
        ui::Button({.label = "Primary", .on_click = count, .kind = ui::ButtonKind::kPrimary}),
        ui::Button({.label = "Flat", .on_click = count, .kind = ui::ButtonKind::kFlat}),
        ui::Tooltip(ui::Button({.icon = plus, .on_click = count}), "Add one"),
        ui::Button({.label = "Reset",
                    .on_click = [clicks] { clicks.set(0); },
                    .disabled = [clicks] { return clicks.get() == 0; },
                    .fill = ui::Color{.red = 0.8F, .green = 0.2F, .blue = 0.2F}})),
      ui::Row({.gap = 8, .align = ui::Align::kCenter},
              ui::Button({.label = "Hold me", .pressed = held}),
              ui::Text([held] { return std::string(held.get() ? "Held" : "Not held"); })));
  });
  return app->Run();
}
