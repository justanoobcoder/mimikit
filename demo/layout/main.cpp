// Column, Row, Grow, Percent, Wrap, Table, Box and Stack.

#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

ui::Element Card(std::string text) {
  return ui::Box({.fill = ui::ThemeColor::kCard,
                  .border = ui::ThemeColor::kBorder,
                  .radius = 8,
                  .padding = ui::Insets::All(8)},
                 ui::Text(std::move(text)));
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.layout"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  app->OpenWindow({.title = "Layout", .size = {.width = 480, .height = 420}}, [] {
    std::vector<ui::Element> tags;
    for (const char* tag : {"Apple", "Banana", "Cherry", "Dragon fruit", "Elderberry", "Fig"}) {
      tags.push_back(Card(tag));
    }
    return ui::Column(
      {.gap = 12, .padding = 16},
      ui::Row({.gap = 8}, Card("As needed"), ui::Grow(Card("Grow")), ui::Grow(Card("Grow 2"), 2)),
      ui::Percent(Card("Half of the width"), 50), ui::Wrap({.gap = 8}, std::move(tags)),
      ui::Table({.columns = {{}, {.grow = 1}}, .column_gap = 12, .row_gap = 8},
                ui::TableRow(ui::Text("Name"), Card("The labels line up")),
                ui::TableRow(ui::Text("Long label"), Card("And so do these"))),
      // Takes the height that is left, with a card in the corner.
      ui::Grow(ui::Stack({}, ui::Box({.border = ui::ThemeColor::kBorder, .radius = 8}, ui::Row({})),
                         ui::Box({.padding = ui::Insets::All(8),
                                  .horizontal = ui::Align::kEnd,
                                  .vertical = ui::Align::kEnd},
                                 Card("In the corner of a Stack")))));
  });
  return app->Run();
}
