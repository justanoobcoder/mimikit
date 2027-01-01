#ifndef MIMIKIT_DEMO_DEMO_HPP_
#define MIMIKIT_DEMO_DEMO_HPP_

#include <functional>
#include <string>

#include "mimikit/geometry.hpp"
#include "scene/frame.hpp"

namespace demo {

struct Demo {
  std::string name{};
  // Fills in a frame for a window of the given logical size, `seconds` after the start. Without
  // --animate, `seconds` stays 0.
  std::function<void(mimikit::Size size, float seconds, mimikit::Frame& frame)> paint{};
};

// Shows a window until it is closed, then prints the number of frames, the peak memory and the CPU
// time. Returns the exit code. Options: --animate, --opengl (instead of Vulkan), --validate
// (Vulkan validation layers, with synchronization checks, or the debug output of OpenGL),
// --seconds=N.
int Run(int argc, char** argv, const Demo& demo);

}  // namespace demo

#endif  // MIMIKIT_DEMO_DEMO_HPP_
