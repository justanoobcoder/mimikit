// A file browser that only looks: directories are read and measured in the background, the rows
// have a context menu, and typing goes to a file.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace {

namespace fs = std::filesystem;
namespace ui = mimikit;

struct Entry {
  std::string name{};
  bool directory = false;
  uintmax_t size = 0;  // Of a file.

  bool operator==(const Entry&) const = default;
};

struct Listing {
  std::vector<Entry> entries{};
  std::string error{};  // Empty if the directory could be read.
};

enum class Order { kName, kSize };

// Runs on a worker.
Listing List(const fs::path& directory) {
  Listing listing;
  std::error_code error;
  for (fs::directory_iterator file(directory, error); !error && file != fs::directory_iterator();
       file.increment(error)) {
    std::error_code ignored;  // A file may go while it is looked at.
    Entry entry{.name = file->path().filename().string(), .directory = file->is_directory(ignored)};
    if (!entry.directory) {
      const uintmax_t size = file->file_size(ignored);
      entry.size = ignored ? 0 : size;
    }
    listing.entries.push_back(std::move(entry));
  }
  if (error) {
    listing.error = error.message();
  }
  return listing;
}

struct Total {
  uintmax_t bytes = 0;
  bool complete = true;  // The walk came to its end.
};

// Runs on a worker, until it is done or `stop` is set.
Total Measure(const fs::path& path, const std::atomic<bool>& stop) {
  std::error_code error;
  if (!fs::is_directory(path, error)) {
    const uintmax_t size = fs::file_size(path, error);
    return {.bytes = error ? 0 : size, .complete = !error};
  }
  uintmax_t total = 0;
  constexpr auto kOptions = fs::directory_options::skip_permission_denied;
  for (fs::recursive_directory_iterator file(path, kOptions, error);
       !stop && !error && file != fs::recursive_directory_iterator(); file.increment(error)) {
    std::error_code ignored;
    if (file->is_regular_file(ignored) && !file->is_symlink(ignored)) {
      const uintmax_t size = file->file_size(ignored);
      total += ignored ? 0 : size;
    }
  }
  return {.bytes = total, .complete = !error};
}

std::string SizeText(uintmax_t bytes) {
  constexpr uintmax_t kStep = 1024;
  if (bytes < kStep) {
    return std::to_string(bytes) + " B";
  }
  if (bytes < kStep * kStep) {
    return std::to_string(bytes / kStep) + " KiB";
  }
  return std::to_string(bytes / (kStep * kStep)) + " MiB";
}

// What the window shows, and the jobs behind it. Outlives the App, as handlers refer to it.
class Browser {
 public:
  explicit Browser(fs::path directory) : directory_(std::move(directory)) {}

  void Open(ui::App& app, const fs::path& directory) {
    directory_.set(directory);
    selected_.set(std::nullopt);
    filter_.set("");
    status_.set("Reading...");
    entries_.set({});  // The old ones are not in this directory.
    const int request = ++last_request_;
    app.Spawn([directory] { return List(directory); },
              [this, request](Listing listing) {
                if (request != last_request_) {
                  return;  // Another directory was opened meanwhile.
                }
                status_.set(listing.error.empty()
                              ? std::to_string(listing.entries.size()) + " entries"
                              : listing.error);
                entries_.set(std::move(listing.entries));
              });
  }

  // Ends the job that measures, if there is one.
  void StopMeasuring() {
    if (stop_) {
      *stop_ = true;
    }
  }

  ui::Element Content(ui::App& app) {
    return ui::Row(
      {.gap = 12, .padding = 12}, ui::Grow(Sidebar(app)),
      ui::Grow(ui::Column({.gap = 8}, ui::Text([this] { return directory_.get().string(); }),
                          ui::TextField({.value = filter_, .placeholder = "Filter"}),
                          ui::Grow(Files(app)), ui::Text(status_)),
               3),
      Details());
  }

 private:
  ui::Element Sidebar(ui::App& app) {
    const auto go = [this, &app](std::string label, const fs::path& target) {
      return ui::Button(
        {.label = std::move(label), .on_click = [this, &app, target] { Open(app, target); }});
    };
    const char* const home = std::getenv("HOME");  // NOLINT(concurrency-mt-unsafe): never set here.
    return ui::Scroll(ui::Column(
      {.gap = 8},
      ui::Button(
        {.label = "Up", .on_click = [this, &app] { Open(app, directory_.get().parent_path()); }}),
      go("Home", home != nullptr ? home : "/"), go("Computer", "/"), ui::Text("Sort by"),
      ui::Select({.items = std::vector<std::string>{"Name", "Size"}, .selected = order_}),
      ui::Checkbox({.checked = hidden_, .label = "Show hidden files"})));
  }

  ui::Element Files(ui::App& app) {
    return ui::ListView(
      [this] { return Shown(); }, &Entry::name,
      [this, &app](const ui::Signal<Entry>& entry) {
        return ui::ContextMenu(
          ui::Row({.gap = 8, .padding = 6},
                  ui::Grow(ui::Text(
                    [entry] { return entry.get().name + (entry.get().directory ? "/" : ""); },
                    {.max_lines = 1})),
                  ui::Text([entry] {
                    return entry.get().directory ? std::string() : SizeText(entry.get().size);
                  })),
          [this, &app, entry] {
            const std::string name = entry.get().name;
            return std::vector<ui::MenuItem>{
              {.label = "Open",
               .on_click = [this, &app, name] { Open(app, directory_.get() / name); },
               .disabled = !entry.get().directory},
              {.label = "Size...",
               .on_click = [this, &app, name] { ShowSize(app, name); },
               .separator_before = true}};
          });
      },
      {.selected = selected_,
       .on_activate =
         [this, &app](const std::string& name) {
           const std::vector<Entry> entries = entries_.get();
           const auto entry = std::ranges::find(entries, name, &Entry::name);
           if (entry != entries.end() && entry->directory) {
             Open(app, directory_.get() / name);
           }
         },
       .text = [](const Entry& entry) { return entry.name; }});
  }

  ui::Element Details() {
    return ui::Dialog({.open = details_, .title = measured_name_}, [this] {
      return ui::Column(
        {.gap = 16}, ui::Text(measured_),
        ui::Row({.justify = ui::Justify::kEnd},
                ui::Button({.label = "Close", .on_click = [this] { details_.set(false); }})));
    });
  }

  void ShowSize(ui::App& app, const std::string& name) {
    StopMeasuring();
    stop_ = std::make_shared<std::atomic<bool>>(false);
    measured_name_.set(name);
    measured_.set("Measuring...");
    details_.set(true);
    app.Spawn([path = directory_.get() / name, stop = stop_] { return Measure(path, *stop); },
              [this, stop = stop_](Total total) {
                if (!*stop) {
                  measured_.set((total.complete ? "" : "At least ") + SizeText(total.bytes));
                }
              });
  }

  // The entries that pass the filter, directories first.
  std::vector<Entry> Shown() const {
    std::vector<Entry> shown = entries_.get();
    std::erase_if(shown, [filter = filter_.get(), hidden = hidden_.get()](const Entry& entry) {
      return !entry.name.contains(filter) || (!hidden && entry.name.starts_with('.'));
    });
    const bool by_size = static_cast<Order>(order_.get()) == Order::kSize;
    std::ranges::sort(shown, [by_size](const Entry& a, const Entry& b) {
      if (a.directory != b.directory) {
        return a.directory;
      }
      return by_size && a.size != b.size ? a.size > b.size : a.name < b.name;
    });
    return shown;
  }

  const ui::Signal<fs::path> directory_;
  const ui::Signal<std::vector<Entry>> entries_{std::vector<Entry>()};
  const ui::Signal<std::optional<std::string>> selected_{std::nullopt};
  const ui::Signal<std::string> filter_{std::string()};
  const ui::Signal<std::string> status_{std::string()};
  const ui::Signal<int> order_{static_cast<int>(Order::kName)};
  const ui::Signal<bool> hidden_{false};
  const ui::Signal<bool> details_{false};  // Whether the dialog with a size is open.
  const ui::Signal<std::string> measured_name_{std::string()};
  const ui::Signal<std::string> measured_{std::string()};
  int last_request_ = 0;                     // Of the directories asked for.
  std::shared_ptr<std::atomic<bool>> stop_;  // Of the job that measures.
  // However the dialog is closed. Last, as it uses the others.
  const ui::Effect stop_effect_{[this] {
    if (!details_.get()) {
      StopMeasuring();
    }
  }};
};

}  // namespace

int main(int argc, char** argv) {
  std::error_code error;
  const fs::path start = fs::absolute(argc > 1 ? argv[1] : ".", error);
  if (error) {
    std::cerr << error.message() << '\n';
    return EXIT_FAILURE;
  }
  Browser browser(start.lexically_normal());
  auto app = ui::App::Create({.id = "dev.mimikit.files"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  app->OpenWindow({.title = "Files", .size = {.width = 760, .height = 520}},
                  [&] { return browser.Content(*app); });
  browser.Open(*app, start.lexically_normal());
  const int code = app->Run();
  browser.StopMeasuring();  // The App waits for the job.
  return code;
}
