// The smallest app: a signal, a field that writes it, and a text that follows it.

#include <cstdlib>
#include <iostream>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.hello"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<std::string> name("world");

  app->OpenWindow({.title = "Hello", .size = {.width = 480, .height = 320}}, [name] {
    return ui::Column({.gap = 12, .padding = 16},
                      ui::TextField({.value = name, .placeholder = "Your name"}),
                      ui::Text([name] { return "Hello, " + name.get(); }),
                      ui::Button({.label = "Clear", .on_click = [name] { name.set(""); }}));
  });
  return app->Run();
}
