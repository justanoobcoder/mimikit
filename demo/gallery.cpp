// An image browser: the pictures of a directory in a list, and the chosen one beside it.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace {

namespace fs = std::filesystem;
namespace ui = mimikit;

struct Photo {
  std::string path{};
  ui::ImageSource source{};  // One for the row and the large picture.

  bool operator==(const Photo&) const = default;
};

struct Listing {
  std::vector<std::string> paths{};  // Sorted.
  std::string error{};               // Empty if the directory could be read.
};

bool IsImage(const fs::path& path) {
  constexpr std::array<std::string_view, 6> kExtensions{".png", ".jpg",  ".jpeg",
                                                        ".gif", ".webp", ".svg"};
  std::string extension = path.extension().string();
  std::ranges::transform(extension, extension.begin(), [](char letter) {
    return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
  });
  return std::ranges::contains(kExtensions, extension);
}

// Runs on a worker, until it is done or `stop` is set.
template <typename Iterator>
Listing Walk(const fs::path& directory, const std::atomic<bool>& stop) {
  Listing listing;
  std::error_code error;
  for (Iterator file(directory, fs::directory_options::skip_permission_denied, error);
       !stop && !error && file != Iterator(); file.increment(error)) {
    std::error_code ignored;  // A file may go while it is looked at.
    if (IsImage(file->path()) && file->is_regular_file(ignored)) {
      listing.paths.push_back(file->path().string());
    }
  }
  if (error) {
    listing.error = error.message();
  }
  std::ranges::sort(listing.paths);
  return listing;
}

ui::ImageSource Svg(std::string_view path) {
  return ui::ImageSource::Bytes(
    R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16"><path d=")" +
    std::string(path) + R"("/></svg>)");
}

struct Icons {
  ui::ImageSource reload = Svg(
    "M8 3a5 5 0 1 0 4.9 6h-1.6A3.5 3.5 0 1 1 8 4.5c1 0 1.8.4 2.5 1L8.5 7.5H13.5V2.5L11.6 "
    "4.4A5 5 0 0 0 8 3z");
  ui::ImageSource picture = Svg("M2 3h12v10H2zM3.5 4.5v5.5l3-3 2.5 2.5 1.5-1.5 2 2V4.5z");
  ui::ImageSource previous = Svg("M10 3L5 8l5 5 1.2-1.2L7.4 8l3.8-3.8z");
  ui::ImageSource next = Svg("M6 3l5 5-5 5-1.2-1.2L8.6 8 4.8 4.2z");
  ui::ImageSource tick = Svg("M6.5 12.5L2.5 8.5l1.2-1.2 2.8 2.8 5.8-5.8 1.2 1.2z");
};

// What the window shows. Outlives the App, as handlers refer to it.
class Gallery {
 public:
  explicit Gallery(fs::path directory) : directory_(std::move(directory)) {}

  ui::ColorScheme scheme() const {
    return dark_.get() ? ui::ColorScheme::kDark : ui::ColorScheme::kSystem;
  }

  // Reads the directory, and again whenever that is to be done otherwise.
  void Start(ui::App& app) {
    read_effect_.emplace([this, &app] {
      deep_.get();
      Read(app);
    });
  }

  // Ends the walk that runs, which ~App would wait for.
  void Stop() {
    if (stop_) {
      *stop_ = true;
    }
  }

  ui::Element Content(ui::App& app) {
    return ui::Column(
      {.gap = 8, .padding = 12}, Toolbar(app),
      ui::If(reading_,
             [] { return ui::ProgressBar({.accessible_name = "Reading the directory"}); }),
      ui::Grow(ui::Row({.gap = 12}, ui::Grow(List()), ui::Grow(Large(), 2))), Footer());
  }

 private:
  void Read(ui::App& app) {
    reading_.set(true);
    const int request = ++last_request_;
    Stop();  // The walk before, whose result is not wanted any more.
    stop_ = std::make_shared<std::atomic<bool>>(false);
    app.Spawn(
      [directory = directory_, deep = deep_.Peek(), stop = stop_] {
        return deep ? Walk<fs::recursive_directory_iterator>(directory, *stop)
                    : Walk<fs::directory_iterator>(directory, *stop);
      },
      [this, request](Listing listing) {
        if (request != last_request_) {
          return;  // It was asked for again meanwhile.
        }
        std::vector<Photo> photos;
        photos.reserve(listing.paths.size());
        for (std::string& path : listing.paths) {
          ui::ImageSource source = ui::ImageSource::File(path);
          photos.push_back({.path = std::move(path), .source = std::move(source)});
        }
        selected_.set(photos.empty() ? std::nullopt : std::optional(photos.front().path));
        photos_.set(std::move(photos));
        error_.set(std::move(listing.error));
        reading_.set(false);
      });
  }

  ui::Element Toolbar(ui::App& app) {
    return ui::Row({.gap = 8, .align = ui::Align::kCenter},
                   ui::Tooltip(ui::Button({.icon = icons_.reload,
                                           .on_click = [this, &app] { Read(app); },
                                           .disabled = reading_,
                                           .accessible_name = "Reload"}),
                               "Read the directory again"),
                   ui::MenuButton({.label = "Show",
                                   .icon = icons_.picture,
                                   .items =
                                     [this] {
                                       return std::vector<ui::MenuItem>{
                                         FitItem("Whole", ui::Fit::kContain),
                                         FitItem("Filling", ui::Fit::kCover),
                                         FitItem("Stretched", ui::Fit::kFill),
                                         FitItem("Own size", ui::Fit::kOwnSize),
                                         {.label = "Dark window",
                                          .icon = Tick(dark_.get()),
                                          .on_click = [this] { dark_.set(!dark_.Peek()); },
                                          .separator_before = true}};
                                     }}),
                   ui::Grow(ui::TextField({.value = filter_, .placeholder = "Filter"})),
                   ui::Tooltip(ui::Slider({.value = thumbnail_, .min = 32, .max = 128, .step = 32}),
                               "Size of the pictures in the list"),
                   ui::Switch({.on = deep_, .label = "Subdirectories"}));
  }

  ui::MenuItem FitItem(std::string label, ui::Fit fit) const {
    return {.label = std::move(label), .icon = Tick(fit_.get() == fit), .on_click = [this, fit] {
              fit_.set(fit);
            }};
  }

  ui::ImageSource Tick(bool shown) const { return shown ? icons_.tick : ui::ImageSource(); }

  ui::Element List() {
    // Built again for another size, which an Image cannot change.
    return ui::Column(
      {}, ui::For([this] { return std::vector<double>{thumbnail_.get()}; },
                  [](double height) { return height; },
                  [this](const ui::Signal<double>& size) {
                    const auto height = static_cast<float>(size.get());
                    return ui::Grow(ui::ListView(
                      shown_, &Photo::path,
                      [height](const ui::Signal<Photo>& photo) { return Item(photo, height); },
                      {.selected = selected_,
                       .text = [](const Photo& photo) { return Name(photo); },
                       .accessible_name = "Pictures"}));
                  }));
  }

  static ui::Element Item(const ui::Signal<Photo>& photo, float height) {
    return ui::Row({.gap = 8, .padding = 6, .align = ui::Align::kCenter},
                   ui::Image([photo] { return photo.get().source; },
                             {.size = ui::Size{.width = height * 4 / 3, .height = height},
                              .fit = ui::Fit::kCover}),
                   ui::Grow(ui::Text([photo] { return Name(photo.get()); }, {.max_lines = 1})));
  }

  ui::Element Large() {
    // It takes the room there is, whatever the size of the picture.
    return ui::Column(
      {},
      ui::For([this] { return std::vector<ui::Fit>{fit_.get()}; }, [](ui::Fit fit) { return fit; },
              [this](const ui::Signal<ui::Fit>& fit) {
                return ui::Grow(ui::Image(
                  [this] {
                    const std::optional<size_t> place = place_.get();
                    return place ? shown_.get()[*place].source : ui::ImageSource();
                  },
                  {.size = ui::Size{}, .fit = fit.get(), .alt = "This picture cannot be shown"}));
              }));
  }

  ui::Element Footer() {
    return ui::Row(
      {.gap = 8, .align = ui::Align::kCenter}, Step("Previous picture", icons_.previous, -1),
      Step("Next picture", icons_.next, 1),
      ui::Grow(ui::Text(
        [this] {
          if (!error_.get().empty()) {
            return error_.get();
          }
          return std::to_string(shown_.get().size()) + " pictures";
        },
        {.max_lines = 1})),
      ui::ProgressBar({.value = [this] -> std::optional<double> {
                         const std::optional<size_t> place = place_.get();
                         const size_t count = shown_.get().size();
                         return place ? static_cast<double>(*place + 1) / static_cast<double>(count)
                                      : 0;
                       },
                       .accessible_name = "Place in the list"}));
  }

  ui::Element Step(std::string tip, const ui::ImageSource& icon, int by) {
    // The place of the picture to go to, if there is one.
    const auto target = [this, by] -> std::optional<size_t> {
      const std::optional<size_t> place = place_.get();
      if (!place || (by < 0 && *place == 0) || (by > 0 && *place + 1 == shown_.get().size())) {
        return std::nullopt;
      }
      return by < 0 ? *place - 1 : *place + 1;
    };
    return ui::Tooltip(ui::Button({.icon = icon,
                                   .on_click =
                                     [this, target] {
                                       if (const std::optional<size_t> place = target()) {
                                         selected_.set(shown_.get()[*place].path);
                                       }
                                     },
                                   .disabled = [target] { return !target(); }}),
                       std::move(tip));
  }

  static std::string Name(const Photo& photo) { return fs::path(photo.path).filename().string(); }

  const fs::path directory_;
  const Icons icons_;
  const ui::Signal<bool> reading_{false};
  const ui::Signal<std::string> error_{std::string()};
  const ui::Signal<std::vector<Photo>> photos_{std::vector<Photo>()};
  const ui::Signal<std::string> filter_{std::string()};
  const ui::Signal<bool> deep_{false};
  const ui::Signal<double> thumbnail_{64.0};  // The height.
  const ui::Signal<ui::Fit> fit_{ui::Fit::kContain};
  const ui::Signal<bool> dark_{false};
  const ui::Signal<std::optional<std::string>> selected_{std::nullopt};
  int last_request_ = 0;
  std::shared_ptr<std::atomic<bool>> stop_;  // Of the latest walk.
  // The pictures that pass the filter.
  const ui::Computed<std::vector<Photo>> shown_{[this] {
    std::vector<Photo> shown = photos_.get();
    std::erase_if(shown, [filter = filter_.get()](const Photo& photo) {
      return !Name(photo).contains(filter);
    });
    return shown;
  }};
  // Where the selected one is among them.
  const ui::Computed<std::optional<size_t>> place_{[this] -> std::optional<size_t> {
    const std::vector<Photo> shown = shown_.get();
    const auto photo = std::ranges::find(shown, selected_.get(), &Photo::path);
    return photo == shown.end() ? std::nullopt : std::optional<size_t>(photo - shown.begin());
  }};
  std::optional<ui::Effect> read_effect_;  // Last, as it uses the others.
};

}  // namespace

int main(int argc, char** argv) {
  std::error_code error;
  const fs::path directory = fs::absolute(argc > 1 ? argv[1] : ".", error);
  if (error) {
    std::cerr << error.message() << '\n';
    return EXIT_FAILURE;
  }
  Gallery gallery(directory.lexically_normal());
  auto app = ui::App::Create(
    {.id = "dev.mimikit.gallery", .color_scheme = [&gallery] { return gallery.scheme(); }});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  app->OpenWindow({.title = "Gallery", .size = {.width = 900, .height = 600}},
                  [&] { return gallery.Content(*app); });
  gallery.Start(*app);
  const int exit_code = app->Run();
  gallery.Stop();
  return exit_code;
}
