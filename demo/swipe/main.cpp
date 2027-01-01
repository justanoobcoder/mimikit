// Swipeable rows, and a Toaster whose toast takes a deletion back.

#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

using Names = ui::Signal<std::vector<std::string>>;

void Delete(const Names& names, const ui::ToastHandle& toasts, const std::string& name) {
  const std::vector<std::string> before = names.Peek();
  names.Update([&name](std::vector<std::string>& list) { std::erase(list, name); });
  toasts.Show({.text = name + " deleted", .action = "Undo", .on_action = [names, before] {
                 names.set(before);
               }});
}

// The menu has what a swipe does, for the keyboard.
ui::Element Row(const Names& names, const ui::ToastHandle& toasts, const std::string& name) {
  const auto remove = [=] { Delete(names, toasts, name); };
  return ui::ContextMenu(
    ui::Swipeable({.trailing = {{.label = "Delete",
                                 .color = ui::Color{.red = 0.8F, .green = 0.2F, .blue = 0.2F},
                                 .on_action = remove}}},
                  ui::Box({.padding = ui::Insets::All(12)}, ui::Text(name))),
    [remove] { return std::vector<ui::MenuItem>{{.label = "Delete", .on_click = remove}}; });
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.swipe"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const Names names(std::vector<std::string>{"Milk", "Bread", "Coffee", "Rice", "Tea"});
  const ui::Signal<std::optional<std::string>> selected{std::nullopt};
  const ui::ToastHandle toasts;

  app->OpenWindow({.title = "Swipe", .size = {.width = 360, .height = 320}}, [=] {
    return ui::Toaster(toasts, ui::ListView(
                                 names, [](const std::string& name) { return name; },
                                 [=](const ui::Signal<std::string>& name) {
                                   return Row(names, toasts, name.Peek());
                                 },
                                 {.selected = selected, .accessible_name = "Groceries"}));
  });
  return app->Run();
}
