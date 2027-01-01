// ListView: 10,000 rows, of which only those in view exist. Several can be selected and deleted.

#include <cstdlib>
#include <iostream>
#include <numeric>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.list"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  std::vector<int> numbers(10'000);
  std::ranges::iota(numbers, 1);
  const ui::Signal<std::vector<int>> rows{std::move(numbers)};
  const ui::Signal<std::vector<int>> selection{std::vector<int>{}};
  const auto remove = [rows, selection] {
    const std::vector<int> selected = selection.Peek();
    const std::unordered_set<int> keys(selected.begin(), selected.end());
    rows.Update([&keys](std::vector<int>& list) {
      std::erase_if(list, [&keys](int row) { return keys.contains(row); });
    });
    selection.set({});
  };

  app->OpenWindow({.title = "List",
                   .size = {.width = 360, .height = 480},
                   .shortcuts = {{.keys = {.key = "Delete"}, .on_press = remove}}},
                  [=] {
                    return ui::Column(
                      {.gap = 12, .padding = 16}, ui::Text([rows, selection] {
                        return std::to_string(selection.get().size()) + " of " +
                               std::to_string(rows.get().size()) + " selected";
                      }),
                      ui::Grow(ui::ContextMenu(
                        ui::ListView(
                          rows, [](int row) { return row; },
                          [](const ui::Signal<int>& row) {
                            return ui::Box({.padding = ui::Insets::All(6)}, ui::Text([row] {
                                             return "Row " + std::to_string(row.get());
                                           }));
                          },
                          {.selection = selection, .accessible_name = "Rows"}),
                        [remove] {
                          return std::vector<ui::MenuItem>{{.label = "Delete",
                                                            .shortcut = {{.key = "Delete"}},
                                                            .on_click = remove,
                                                            .destructive = true}};
                        })));
                  });
  return app->Run();
}
