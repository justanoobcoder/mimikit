// Popover: a small form beside the button that opens it.

#include <cstdlib>
#include <iostream>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.popover"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<bool> open{false};
  const ui::Signal<bool> sound{true};
  const ui::Signal<double> volume{0.5};

  app->OpenWindow({.title = "Popover", .size = {.width = 420, .height = 280}}, [=] {
    return ui::Column(
      {.padding = 16, .align = ui::Align::kStart},
      ui::Popover({.open = open, .padding = 12, .accessible_name = "Sound"},
                  ui::Button({.label = "Sound", .on_click = [open] { open.set(true); }}), [=] {
                    return ui::Box(
                      {.width = 200},
                      ui::Column({.gap = 12}, ui::Switch({.on = sound, .label = "On"}),
                                 ui::Slider({.value = volume,
                                             .disabled = [sound] { return !sound.get(); },
                                             .accessible_name = "Volume"})));
                  }));
  });
  return app->Run();
}
