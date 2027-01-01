// Files that are chosen in the dialog of the desktop or dropped on a DropArea, and opened by a
// click.

#include <cstdlib>
#include <expected>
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
  const auto open = [&app, problem](const std::string& path) {
    app->OpenPath(path, [problem](const std::expected<void, ui::Error>& opened) {
      problem.set(opened ? "" : opened.error().message);
    });
  };

  app->OpenWindow({.title = "Files", .size = {.width = 480, .height = 320}}, [=] {
    return ui::DropArea(
      {.on_drop =
         [files, problem](const std::vector<std::string>& paths) {
           problem.set("");
           files.set(paths);
         }},
      ui::Scroll(ui::Column({.gap = 12, .padding = 16, .align = ui::Align::kStart},
                            ui::Button({.label = "Choose files...", .on_click = choose}),
                            ui::If([files] { return files.get().empty(); },
                                   [] { return ui::Text("Or drop some here."); }),
                            ui::For(
                              files, [](const std::string& path) { return path; },
                              [open](const ui::Signal<std::string>& path) {
                                return ui::Button({.label = path,
                                                   .on_click = [open, path] { open(path.Peek()); },
                                                   .kind = ui::ButtonKind::kFlat});
                              }),
                            ui::Text(problem, {.color = ui::ThemeColor::kError}))));
  });
  return app->Run();
}
