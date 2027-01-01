// MenuButton and ContextMenu: items with a check mark, a shortcut beside them, and a line between.

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.menus"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<bool> bold{false};
  const ui::Signal<std::string> last{std::string("Nothing chosen yet")};
  const auto items = [bold, last] {
    return std::vector<ui::MenuItem>{
      {.label = "Copy",
       .shortcut = {{.control = true, .key = "c"}},
       .on_click = [last] { last.set("Copy"); }},
      {.label = "Bold", .on_click = [bold] { bold.set(!bold.Peek()); }, .checked = bold.Peek()},
      {.label = "Paste", .disabled = true},
      {.label = "Delete",
       .on_click = [last] { last.set("Delete"); },
       .separator_before = true,
       .destructive = true}};
  };

  // The shortcut in the menu only shows the keys. This is what makes them work.
  app->OpenWindow(
    {.title = "Menus",
     .size = {.width = 420, .height = 260},
     .shortcuts = {{.keys = {.control = true, .key = "c"},
                    .on_press = [last] { last.set("Copy"); }}}},
    [=] {
      return ui::ContextMenu(
        ui::Column({.gap = 12, .padding = 16, .align = ui::Align::kStart},
                   ui::MenuButton({.label = "Edit", .items = items}),
                   ui::Text("Or press the right button anywhere in the window."), ui::Text(last)),
        items);
    });
  return app->Run();
}
