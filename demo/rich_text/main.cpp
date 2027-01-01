// RichText with a link, in a SelectionArea that selects over several texts.

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.rich_text"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  app->OpenWindow({.title = "Rich text", .size = {.width = 420, .height = 240}}, [&app] {
    const std::vector<ui::TextPart> parts{{.text = "A text can be "},
                                          {.text = "bold", .weight = 700},
                                          {.text = ", "},
                                          {.text = "italic", .italic = true},
                                          {.text = ", "},
                                          {.text = "colored", .color = ui::ThemeColor::kAccent},
                                          {.text = " or "},
                                          {.text = "struck out", .strikethrough = true},
                                          {.text = ", and have "},
                                          {.text = "a link", .link = "https://example.org"},
                                          {.text = "."}};
    return ui::SelectionArea(ui::Column(
      {.gap = 8, .padding = 16},
      ui::Text("Rich text", {.size = 24, .weight = 700, .selectable = true}),
      ui::RichText(parts, {.text = {.selectable = true},
                           .on_link = [&app](const std::string& link) { app->OpenUrl(link); }}),
      ui::Text("Drag from the title down to here.", {.selectable = true})));
  });
  return app->Run();
}
