// Shortcuts of a window, which zoom it and go to a field, and a ShortcutField that records one.

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

// Whether the window itself uses `keys`.
bool IsTaken(const ui::Shortcut& keys) {
  return keys == ui::Shortcut{.control = true, .key = "="} ||
         keys == ui::Shortcut{.control = true, .key = "-"} ||
         keys == ui::Shortcut{.control = true, .key = "0"};
}

}  // namespace

int main() {
  const ui::Signal<float> zoom{1};
  auto app = ui::App::Create({.id = "dev.mimikit.shortcuts", .zoom = zoom});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<std::optional<ui::Shortcut>> recorded{std::nullopt};
  const ui::Signal<std::string> problem{std::string()};
  const ui::Signal<std::string> query{std::string()};
  const ui::FocusHandle search;
  const auto zoom_by = [zoom](float step) { zoom.set(std::clamp(zoom.Peek() + step, 0.5F, 3.0F)); };

  app->OpenWindow(
    {.title = "Shortcuts",
     .size = {.width = 420, .height = 260},
     .shortcuts = {{.keys = {.control = true, .key = "="}, .on_press = [=] { zoom_by(0.1F); }},
                   {.keys = {.control = true, .key = "-"}, .on_press = [=] { zoom_by(-0.1F); }},
                   {.keys = {.control = true, .key = "0"}, .on_press = [zoom] { zoom.set(1); }},
                   {.keys = {.key = "/"}, .on_press = [search] { search.Focus(); }}}},
    [=] {
      return ui::Column(
        {.gap = 12, .padding = 16},
        ui::TextField({.value = query, .placeholder = "Search", .hint = "/", .focus = search}),
        ui::Text("Ctrl and =, - or 0 change the size of everything."), ui::Separator(),
        ui::ShortcutField(
          {.value = recorded,
           .accept =
             [problem](const ui::Shortcut& keys) {
               const bool taken = IsTaken(keys);
               problem.set(taken ? ui::ShortcutLabel(keys) + " is taken" : "");
               return !taken;
             },
           .on_missing_modifier = [problem] { problem.set("Needs Ctrl, Alt or Super"); },
           .placeholder = "Click to record a shortcut",
           .accessible_name = "Recorded shortcut"}),
        ui::Text(problem, {.color = ui::ThemeColor::kError}));
    });
  return app->Run();
}
