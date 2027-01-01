// Fade and HoverArea: controls over a picture that hide while the pointer rests. F11 is fullscreen.

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

// At the lower edge of the window.
ui::Element Controls(const ui::Signal<bool>& full) {
  return ui::Box(
    {.padding = ui::Insets::All(12), .vertical = ui::Align::kEnd},
    ui::Button(
      {.label = [full] { return std::string(full.get() ? "Leave fullscreen" : "Fullscreen"); },
       .on_click = [full] { full.set(!full.Peek()); },
       .kind = ui::ButtonKind::kPrimary}));
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.fade"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<bool> used{false};
  const ui::Signal<bool> full{false};

  app->OpenWindow(
    {.title = "Fade",
     .size = {.width = 480, .height = 320},
     .shortcuts = {{.keys = {.key = "F11"}, .on_press = [full] { full.set(!full.Peek()); }}},
     .fullscreen = full,
     .hide_idle_pointer = true},
    [=] {
      return ui::HoverArea(
        {.hovered = used, .idle_after = std::chrono::seconds(3)},
        // The Box stands for a video.
        ui::Stack({},
                  ui::Box({.fill = ui::Color{.red = 0.2F, .green = 0.3F, .blue = 0.6F},
                           .fill_end = ui::Color{.red = 0.7F, .green = 0.4F, .blue = 0.4F}},
                          ui::Row({})),
                  ui::Fade(used, Controls(full))));
    });
  return app->Run();
}
