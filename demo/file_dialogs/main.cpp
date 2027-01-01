// Files that are chosen in the dialog of the desktop or dropped on a DropArea, and opened by a
// click.

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.file_dialogs"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<std::vector<std::string>> files{std::vector<std::string>{}};
  const ui::Signal<std::string> problem{std::string()};
  const auto choose = [&app, files, problem] {
    app->OpenFiles({.title = "Choose files"}, [files, problem](const ui::FilesResult& chosen) {
      problem.set(chosen ? "" : chosen.error().message);
      if (chosen && !chosen->empty()) {
        files.set(*chosen);
      }
    });
  };

  app->OpenWindow({.title = "Files", .size = {.width = 480, .height = 320}}, [=, &app] {
    return ui::DropArea(
      {.on_drop = [files](const std::vector<std::string>& paths) { files.set(paths); }},
      ui::Column({.gap = 12, .padding = 16, .align = ui::Align::kStart},
                 ui::Button({.label = "Choose files...", .on_click = choose}),
                 ui::If([files] { return files.get().empty(); },
                        [] { return ui::Text("Or drop some here."); }),
                 ui::For(
                   files, [](const std::string& path) { return path; },
                   [&app](const ui::Signal<std::string>& path) {
                     return ui::Button({.label = path,
                                        .on_click = [&app, path] { app->OpenPath(path.Peek()); },
                                        .kind = ui::ButtonKind::kFlat});
                   }),
                 ui::Text(problem, {.color = ui::ThemeColor::kError})));
  });
  return app->Run();
}
