// TextField and TextArea: a placeholder, a number that is checked, and several lines.

#include <charconv>
#include <cstdlib>
#include <iostream>
#include <string>
#include <system_error>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

bool IsPort(const std::string& text) {
  int port = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), port);
  return error == std::errc() && end == text.data() + text.size() && port >= 1 && port <= 65535;
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.text_fields"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<std::string> search{std::string()};
  const ui::Signal<std::string> port{std::string("8080")};
  const ui::Signal<std::string> notes{std::string()};
  const ui::Computed<bool> wrong_port([port] { return !IsPort(port.get()); });

  app->OpenWindow({.title = "Text fields", .size = {.width = 420, .height = 360}}, [=] {
    return ui::Column(
      {.gap = 12, .padding = 16}, ui::TextField({.value = search, .placeholder = "Search"}),
      ui::TextField(
        {.value = port, .digits_only = true, .invalid = wrong_port, .accessible_name = "Port"}),
      ui::If(wrong_port,
             [] { return ui::Text("From 1 to 65535", {.color = ui::ThemeColor::kError}); }),
      ui::Grow(ui::TextArea({.value = notes, .placeholder = "Notes"})),
      ui::Text([notes] { return std::to_string(notes.get().size()) + " bytes"; },
               {.color = ui::ThemeColor::kSecondaryText}));
  });
  return app->Run();
}
