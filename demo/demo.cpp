#include "demo.hpp"

#include <sys/resource.h>

#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "app/render_thread.hpp"
#include "app/window.hpp"
#include "platform/wayland/wayland_platform.hpp"
#include "renderer/opengl/opengl_renderer.hpp"
#include "renderer/vulkan/vulkan_renderer.hpp"

namespace demo {
namespace {

using Clock = std::chrono::steady_clock;

struct Options {
  bool animate = false;
  bool validate = false;
  bool opengl = false;
  int seconds = 0;  // 0 runs until the window is closed.
};

Options ParseOptions(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    constexpr std::string_view kSeconds = "--seconds=";
    if (arg == "--animate") {
      options.animate = true;
    } else if (arg == "--validate") {
      options.validate = true;
    } else if (arg == "--opengl") {
      options.opengl = true;
    } else if (arg.starts_with(kSeconds)) {
      std::from_chars(arg.data() + kSeconds.size(), arg.data() + arg.size(), options.seconds);
    }
  }
  return options;
}

}  // namespace

int Run(int argc, char** argv, const Demo& demo) {
  const Clock::time_point start = Clock::now();
  const Options options = ParseOptions(argc, argv);

  if (options.validate) {
    // The layer checks synchronization only on request.
    setenv("VK_LAYER_VALIDATE_SYNC", "1", 1);
    // Also what shaders read, such as the glyph atlas.
    setenv("VK_LAYER_SYNCVAL_SHADER_ACCESSES_HEURISTIC", "1", 1);
  }
  auto platform = mimikit::CreateWaylandPlatform();
  if (!platform) {
    std::cerr << platform.error().message << '\n';
    return EXIT_FAILURE;
  }
  mimikit::RenderThread render_thread(
    [&options, display = (*platform)->native_display()](std::vector<mimikit::Error>& /*warnings*/) {
      const auto print = [](std::string_view message) {
        std::cerr << "validation: " << message << '\n';
      };
      return options.opengl ? mimikit::CreateOpenGlRenderer({.display = display,
                                                             .validation = options.validate,
                                                             .on_validation_message = print})
                            : mimikit::CreateVulkanRenderer({.display = display,
                                                             .validation = options.validate,
                                                             .on_validation_message = print});
    });

  int frames = 0;
  int exit_code = EXIT_SUCCESS;
  std::unique_ptr<mimikit::Window> window;
  auto created = mimikit::Window::Create(
    **platform, render_thread,
    {.app_id = "dev.mimikit." + demo.name,
     .title = "mimikit " + demo.name,
     .size = {.width = 640, .height = 400}},
    {.paint =
       [&](const mimikit::WindowMetrics& metrics, mimikit::Frame& frame) {
         ++frames;
         const std::chrono::duration<float> elapsed = Clock::now() - start;
         if (frames == 2) {
           // Painted once the window system reported that the first frame was shown.
           std::cout << "first frame shown after " << elapsed.count() * 1000 << " ms\n";
         }
         demo.paint(metrics.size, options.animate ? elapsed.count() : 0, frame);
         // The first frame is always followed by one more, for the measurement above.
         if (options.animate || frames == 1) {
           window->Invalidate();
         }
       },
     .on_close_requested = [&] { (*platform)->Quit(); },
     .on_error =
       [&](const mimikit::Error& error) {
         std::cerr << error.message << '\n';
         exit_code = EXIT_FAILURE;
         (*platform)->Quit();
       }});
  if (!created) {
    std::cerr << created.error().message << '\n';
    return EXIT_FAILURE;
  }
  window = std::move(*created);

  std::jthread timer;  // The platform has no timers yet.
  if (options.seconds > 0) {
    timer = std::jthread([&platform, seconds = options.seconds](const std::stop_token& stop) {
      std::mutex mutex;
      std::condition_variable_any stopped;
      std::unique_lock lock(mutex);
      stopped.wait_for(lock, stop, std::chrono::seconds(seconds), [] { return false; });
      (*platform)->Post([&platform] { (*platform)->Quit(); });
    });
  }

  if (const auto run = (*platform)->Run(); !run) {
    std::cerr << run.error().message << '\n';
    exit_code = EXIT_FAILURE;
  }
  window.reset();

  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  const auto milliseconds = [](const timeval& time) {
    return (time.tv_sec * 1000) + (time.tv_usec / 1000);
  };
  std::cout << frames << " frames, " << usage.ru_maxrss / 1024 << " MiB peak memory, "
            << milliseconds(usage.ru_utime) + milliseconds(usage.ru_stime) << " ms CPU time\n";
  return exit_code;
}

}  // namespace demo
