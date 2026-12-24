#ifndef MIMIKIT_TESTS_TEST_RENDERER_HPP_
#define MIMIKIT_TESTS_TEST_RENDERER_HPP_

#include <cstddef>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "renderer/opengl/opengl_renderer.hpp"
#include "renderer/renderer.hpp"
#include "renderer/vulkan/vulkan_renderer.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// Makes Vulkan and OpenGL render on Mesa's CPU renderers when the dev shell or the package asks for
// it, and Vulkan with nothing but the validation layer, which also checks synchronisation.
inline void PrepareEnvironment() {
  if (const char* icd = getenv("MIMIKIT_TEST_ICD"); icd != nullptr) {
    setenv("VK_DRIVER_FILES", icd, 1);
    // A session may set this to hide drivers such as lavapipe.
    unsetenv("VK_LOADER_DRIVERS_SELECT");
  }
  setenv("VK_LOADER_LAYERS_DISABLE", "~implicit~", 1);
  setenv("VK_LAYER_VALIDATE_SYNC", "1", 1);
  // Without it, what shaders read is not checked, such as the atlas that uploads write to.
  setenv("VK_LAYER_SYNCVAL_SHADER_ACCESSES_HEURISTIC", "1", 1);
  if (const char* vendor = getenv("MIMIKIT_TEST_EGL_VENDOR"); vendor != nullptr) {
    setenv("__EGL_VENDOR_LIBRARY_FILENAMES", vendor, 1);
    setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
  }
}

// Whether `MIMIKIT_TEST_RENDERER` asks for OpenGL and not for Vulkan, the default.
inline bool TestsOpenGl() {
  const char* renderer = getenv("MIMIKIT_TEST_RENDERER");
  return renderer != nullptr && std::string_view(renderer) == "opengl";
}

// The renderer that is tested, with validation; the test fails if the validation ever complains.
class TestRenderer {
 public:
  TestRenderer() {
    PrepareEnvironment();
    const auto on_message = [this](std::string_view message) { messages_.emplace_back(message); };
    auto created =
      TestsOpenGl()
        ? CreateOpenGlRenderer({.validation = true, .on_validation_message = on_message})
        : CreateVulkanRenderer({.validation = true, .on_validation_message = on_message});
    const std::string error = created ? "" : created.error().message;
    CHECK_MESSAGE(created.has_value(), error);
    if (created) {
      renderer_ = std::move(*created);
    }
  }
  TestRenderer(const TestRenderer&) = delete;
  TestRenderer& operator=(const TestRenderer&) = delete;
  ~TestRenderer() {
    // Destroying is validated too.
    renderer_.reset();
    for (const std::string& message : messages_) {
      FAIL_CHECK(message);
    }
  }

  Renderer* get() const { return renderer_.get(); }

  // Returns an image of the right size, black if drawing failed.
  Snapshot Draw(const Frame& frame) const {
    Snapshot blank{.size = frame.pixel_size};
    blank.rgba.resize(std::size_t{frame.pixel_size.width} * frame.pixel_size.height * 4);
    if (!renderer_) {
      return blank;
    }
    auto image = renderer_->DrawToImage(frame);
    const std::string error = image ? "" : image.error().message;
    CHECK_MESSAGE(image.has_value(), error);
    if (!image) {
      return blank;
    }
    CHECK(image->size == frame.pixel_size);
    CHECK(image->rgba.size() == blank.rgba.size());
    return std::move(*image);
  }

 private:
  std::vector<std::string> messages_;
  std::unique_ptr<Renderer> renderer_;
};

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_TEST_RENDERER_HPP_
