#include "mimikit/app.hpp"

#include <cstddef>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app/app_core.hpp"
#include "app/render_thread.hpp"
#include "app/renderer_choice.hpp"
#include "platform/linux/fontconfig_provider.hpp"
#include "platform/platform.hpp"
#include "platform/wayland/wayland_platform.hpp"
#include "renderer/opengl/opengl_renderer.hpp"
#include "renderer/vulkan/vulkan_renderer.hpp"

namespace mimikit {
namespace {

// Returns the place that `filter` has at the start, if it is one in `filters`.
std::optional<size_t> PlaceOf(const std::optional<Signal<int>>& filter,
                              const std::vector<FileFilter>& filters) {
  const int place = filter ? filter->Peek() : -1;
  return place >= 0 && std::cmp_less(place, filters.size())
           ? std::optional(static_cast<size_t>(place))
           : std::nullopt;
}

// Has `filter` set to the one the user left the dialog at, and then `done` called.
FileDialogDone Telling(std::optional<Signal<int>> filter,
                       std::move_only_function<void(FilesResult)> done) {
  return [filter = std::move(filter), done = std::move(done)](FilesResult files,
                                                              std::optional<size_t> place) mutable {
    if (filter && place) {
      filter->set(static_cast<int>(*place));
    }
    done(std::move(files));
  };
}

// Has `done` called with the only file of a result.
std::move_only_function<void(FilesResult)> ForOne(std::move_only_function<void(FileResult)> done) {
  return [done = std::move(done)](FilesResult files) mutable {
    done(std::move(files).transform([](std::vector<std::string> paths) {
      return paths.empty() ? std::nullopt : std::optional(std::move(paths.front()));
    }));
  };
}

}  // namespace

std::expected<App, Error> App::Create(AppOptions options) {
  // Declared first, so that it also outlives the render thread when the fonts fail.
  auto platform = CreateWaylandPlatform();
  if (!platform) {
    return std::unexpected(std::move(platform).error());
  }
  // Before the fonts, so that the driver loads while they do.
  std::vector<Error> warnings;
  const RendererKind kind =
    ParseRendererKind(std::getenv("MIMIKIT_RENDERER"), options.renderer, warnings);
  auto render_thread = std::make_unique<RenderThread>(
    [kind, display = (*platform)->native_display(),
     earlier = std::move(warnings)](std::vector<Error>& late) mutable {
      late = std::move(earlier);
      return ChooseRenderer(
        kind,
        {.vulkan =
           [display](bool allow_software) {
             return CreateVulkanRenderer({.display = display, .allow_software = allow_software});
           },
         .opengl =
           [display](bool allow_software) {
             return CreateOpenGlRenderer({.display = display, .allow_software = allow_software});
           }},
        late);
    });
  auto fonts = FontconfigProvider::Create();
  if (!fonts) {
    return std::unexpected(std::move(fonts).error());
  }
  return App(std::make_unique<AppCore>(std::move(*platform), std::move(render_thread),
                                       std::move(*fonts), std::move(options)));
}

App::App(std::unique_ptr<AppCore> core) : core_(std::move(core)) {}

App::App(App&& other) noexcept = default;

App& App::operator=(App&& other) noexcept = default;

App::~App() = default;

void App::OpenWindow(WindowOptions options, const std::function<Element()>& build) {
  core_->OpenWindow(std::move(options), build);
}

Computed<bool> App::dark() const { return core_->dark(); }

int App::Run() { return core_->Run(); }

void App::Quit() { core_->Quit(); }

void App::Post(std::move_only_function<void()> task) { core_->Post(std::move(task)); }

void App::OpenUrl(const std::string& url,
                  std::move_only_function<void(std::expected<void, Error>)> done) {
  core_->OpenUrl(url, std::move(done));
}

void App::OpenFile(OpenFileOptions options, std::move_only_function<void(FileResult)> done) {
  const std::optional<size_t> filter = PlaceOf(options.filter, options.filters);
  core_->ShowFileDialog({.title = std::move(options.title),
                         .directory = std::move(options.directory),
                         .filters = std::move(options.filters),
                         .filter = filter},
                        Telling(std::move(options.filter), ForOne(std::move(done))));
}

void App::OpenFiles(OpenFileOptions options, std::move_only_function<void(FilesResult)> done) {
  const std::optional<size_t> filter = PlaceOf(options.filter, options.filters);
  core_->ShowFileDialog({.multiple = true,
                         .title = std::move(options.title),
                         .directory = std::move(options.directory),
                         .filters = std::move(options.filters),
                         .filter = filter},
                        Telling(std::move(options.filter), std::move(done)));
}

void App::OpenDirectory(OpenDirectoryOptions options,
                        std::move_only_function<void(FileResult)> done) {
  core_->ShowFileDialog({.choose_directory = true,
                         .title = std::move(options.title),
                         .directory = std::move(options.directory)},
                        Telling(std::nullopt, ForOne(std::move(done))));
}

void App::SaveFile(SaveFileOptions options, std::move_only_function<void(FileResult)> done) {
  const std::optional<size_t> filter = PlaceOf(options.filter, options.filters);
  core_->ShowFileDialog({.save = true,
                         .title = std::move(options.title),
                         .name = std::move(options.name),
                         .directory = std::move(options.directory),
                         .filters = std::move(options.filters),
                         .filter = filter},
                        Telling(std::move(options.filter), ForOne(std::move(done))));
}

void App::SpawnJob(std::unique_ptr<detail::Job> job) { core_->Spawn(std::move(job)); }

}  // namespace mimikit
