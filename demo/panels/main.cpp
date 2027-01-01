// SidePanel, which hides at the edge of the window, and Split, whose line can be dragged.

#include <cstdlib>
#include <iostream>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.panels"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<bool> pinned{true};
  const ui::Signal<float> list_width{200};

  app->OpenWindow({.title = "Panels", .size = {.width = 720, .height = 400}}, [=] {
    const auto toggle = [pinned] { pinned.set(!pinned.Peek()); };
    return ui::SidePanel(
      {.pinned = pinned},
      ui::Box(
        {.width = 180},
        ui::Column(
          {.gap = 12, .padding = 12}, ui::Text("SidePanel", {.weight = 700}),
          ui::Text("Unpinned, it comes while the pointer is at the left edge."),
          ui::Button({.label = [pinned] { return std::string(pinned.get() ? "Unpin" : "Pin"); },
                      .on_click = toggle}))),
      ui::Split(
        {.size = list_width,
         .min = 120,
         .max = 320,
         .min_content = 160,
         .initial = 200,
         .accessible_name = "Width of the list"},
        ui::Column({.padding = 12}, ui::Text("The panel of a Split")),
        ui::Column({.padding = 12}, ui::Text("Its content. Drag the line, or double-click it."))));
  });
  return app->Run();
}
