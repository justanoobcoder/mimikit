// Slider and ProgressBar, and a Slider on a track of its own that tells what is under the pointer.

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

std::string Clock(double hour) {
  const int minutes = static_cast<int>(std::lround(hour * 60));
  const int rest = minutes % 60;
  return std::to_string(minutes / 60) + (rest < 10 ? ":0" : ":") + std::to_string(rest);
}

// The track of the second slider: a day whose working hours, 8 to 17, have a color.
ui::Element Day() {
  const auto part = [](float hours, ui::ThemeColor color) {
    return ui::Grow(ui::Box({.fill = color, .height = 24}, ui::Row({})), hours);
  };
  return ui::Row({}, part(8, ui::ThemeColor::kBorder), part(9, ui::ThemeColor::kAccent),
                 part(7, ui::ThemeColor::kBorder));
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.sliders"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<double> volume{40};
  const ui::Signal<double> hour{9};
  const ui::Signal<std::optional<double>> over{std::nullopt};

  app->OpenWindow({.title = "Sliders", .size = {.width = 480, .height = 260}}, [=] {
    return ui::Column(
      {.gap = 12, .padding = 16},
      ui::Text([volume] { return "Volume: " + std::to_string(std::lround(volume.get())); }),
      ui::Slider({.value = volume, .max = 100, .step = 1, .accessible_name = "Volume"}),
      ui::ProgressBar({.value = [volume] { return std::optional<double>(volume.get() / 100); },
                       .accessible_name = "Volume as progress"}),
      ui::Separator(), ui::Text([hour, over] {
        return "Time: " + Clock(hour.get()) +
               (over.get() ? ", under the pointer: " + Clock(*over.get()) : "");
      }),
      ui::Slider({.value = hour, .max = 24, .accessible_name = "Time of the day", .hovered = over},
                 Day()));
  });
  return app->Run();
}
