// Reorderable: rows that are sorted by dragging, or with Alt+Up and Alt+Down.

#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.reorder"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<std::vector<std::string>> names(
    std::vector<std::string>{"Alice", "Bob", "Carol", "Dave", "Erin"});
  const ui::ImageSource grip = ui::ImageSource::Bytes(
    R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16">
         <path d="M2 4h12v2H2zM2 10h12v2H2z"/>
       </svg>)");

  app->OpenWindow({.title = "Reorder", .size = {.width = 320, .height = 320}}, [=] {
    const auto row = [grip](const ui::Signal<std::string>& name) {
      return ui::Row({.align = ui::Align::kCenter}, ui::Grow(ui::Text(name)),
                     ui::DragHandle(ui::Box({.padding = ui::Insets::All(6)},
                                            ui::Icon(grip, {.accessible_name = "Move"}))));
    };
    return ui::Scroll(ui::Column(
      {.padding = 16}, ui::Reorderable(names, [](const std::string& name) { return name; }, row,
                                       {.on_move =
                                          [names](std::size_t from, std::size_t to) {
                                            std::vector<std::string> list = names.Peek();
                                            ui::MoveItem(list, from, to);
                                            names.set(std::move(list));
                                          },
                                        .gap = 8,
                                        .separators = true,
                                        .accessible_name = "Names"})));
  });
  return app->Run();
}
