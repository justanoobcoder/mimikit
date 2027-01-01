// Image: one picture with each Fit, or another one from a file.

#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

ui::Element Example(const ui::Signal<ui::ImageSource>& picture, ui::Fit fit, std::string name) {
  return ui::Column({.gap = 4},
                    ui::Box({.border = ui::ThemeColor::kBorder, .padding = ui::Insets::All(1)},
                            ui::Image(picture, {.size = ui::Size{.width = 140, .height = 140},
                                                .fit = fit,
                                                .alt = "The chosen picture"})),
                    ui::Text(std::move(name), {.align = ui::TextAlign::kCenter}));
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.images"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<ui::ImageSource> picture{ui::ImageSource::Bytes(
    R"(<svg xmlns="http://www.w3.org/2000/svg" width="320" height="180">
         <path fill="#8ecae6" d="M0 0h320v180H0z"/>
         <circle fill="#ffb703" cx="250" cy="50" r="25"/>
         <path fill="#2a6f4e" d="M0 180l110-120 70 75 40-35 100 80z"/>
       </svg>)")};
  const auto choose = [&app, picture] {
    app->OpenFile({.title = "Choose a picture"}, [picture](const ui::FileResult& file) {
      if (file && *file) {
        picture.set(ui::ImageSource::File(**file));
      }
    });
  };

  app->OpenWindow({.title = "Images", .size = {.width = 560, .height = 280}}, [=] {
    return ui::Column({.gap = 12, .padding = 16, .align = ui::Align::kStart},
                      ui::Row({.gap = 12}, Example(picture, ui::Fit::kContain, "kContain"),
                              Example(picture, ui::Fit::kCover, "kCover"),
                              Example(picture, ui::Fit::kFill, "kFill")),
                      ui::Button({.label = "Choose a picture...", .on_click = choose}));
  });
  return app->Run();
}
