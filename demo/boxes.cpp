// Shows rounded rectangles in a window, to try resizing, scaling and hiding by hand and to measure
// start-up. Options: --animate, --validate (Vulkan validation layers, with synchronization checks),
// --seconds=N.

#include <sys/resource.h>

#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string_view>
#include <thread>
#include <utility>

#include "app/render_thread.hpp"
#include "app/window.hpp"
#include "platform/wayland/wayland_platform.hpp"
#include "renderer/vulkan/vulkan_renderer.hpp"

namespace {

using Clock = std::chrono::steady_clock;

struct Options {
  bool animate = false;
  bool validate = false;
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
    } else if (arg.starts_with(kSeconds)) {
      std::from_chars(arg.data() + kSeconds.size(), arg.data() + arg.size(), options.seconds);
    }
  }
  return options;
}

// Paints a card with a border that touches the window's edges, so that a frame stretched or cut
// off while resizing is easy to see.
void PaintBoxes(mimikit::Size size, float phase, mimikit::Frame& frame) {
  frame.background = {.red = 0.12F, .green = 0.12F, .blue = 0.18F};
  frame.items.emplace_back(
    mimikit::RoundedRect{.rect = {.width = size.width, .height = size.height},
                         .radius = 12,
                         .fill = {.red = 0.19F, .green = 0.2F, .blue = 0.27F},
                         .border_width = 2,
                         .border_color = {.red = 0.54F, .green = 0.71F, .blue = 0.98F}});
  constexpr int kCount = 6;
  const float step = size.width / (kCount + 1);
  for (int i = 0; i < kCount; ++i) {
    const auto index = static_cast<float>(i);
    const float side = step * 0.7F;
    const float bounce = std::sin(phase + index) * size.height * 0.2F;
    frame.items.emplace_back(
      mimikit::RoundedRect{.rect = {.x = (step * (index + 1)) - (side / 2),
                                    .y = ((size.height - side) / 2) + bounce,
                                    .width = side,
                                    .height = side},
                           .radius = side * index / (2 * (kCount - 1)),
                           .fill = {.red = 0.95F, .green = 0.55F, .blue = 0.66F, .alpha = 0.8F}});
  }
}

}  // namespace

int main(int argc, char** argv) {
  const Clock::time_point start = Clock::now();
  const Options options = ParseOptions(argc, argv);

  if (options.validate) {
    // The layer checks synchronization only on request.
    setenv("VK_LAYER_VALIDATE_SYNC", "1", 1);
  }
  auto platform = mimikit::CreateWaylandPlatform();
  if (!platform) {
    std::cerr << platform.error().message << '\n';
    return EXIT_FAILURE;
  }
  mimikit::RenderThread render_thread([validate = options.validate] {
    return mimikit::CreateVulkanRenderer(
      {.validation = validate, .on_validation_message = [](std::string_view message) {
         std::cerr << "validation: " << message << '\n';
       }});
  });

  int frames = 0;
  int exit_code = EXIT_SUCCESS;
  std::unique_ptr<mimikit::Window> window;
  auto created = mimikit::Window::Create(
    **platform, render_thread,
    {.app_id = "dev.mimikit.boxes",
     .title = "mimikit boxes",
     .size = {.width = 640, .height = 400}},
    {.paint =
       [&](mimikit::Size size, mimikit::Frame& frame) {
         ++frames;
         const std::chrono::duration<float> elapsed = Clock::now() - start;
         if (frames == 2) {
           // Painted once the window system reported that the first frame was shown.
           std::cout << "first frame shown after " << elapsed.count() * 1000 << " ms\n";
         }
         PaintBoxes(size, options.animate ? elapsed.count() * 2 : 0, frame);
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
