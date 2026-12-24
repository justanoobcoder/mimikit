// The parts of the OpenGL renderer that no other one has.

#include "renderer/opengl/opengl_renderer.hpp"

#include <cstdlib>
#include <string_view>

#include <GLES3/gl3.h>
#include <doctest/doctest.h>

#include "test_renderer.hpp"

namespace mimikit {
namespace {

// Without this, a driver that reports nothing at all would look like a clean run.
TEST_CASE("errors of OpenGL reach the callback") {
  PrepareEnvironment();
  int messages = 0;
  const auto renderer = CreateOpenGlRenderer(
    {.validation = true, .on_validation_message = [&messages](std::string_view) { ++messages; }});
  REQUIRE(renderer.has_value());
  CHECK(messages == 0);
  // The context of the renderer is current on this thread.
  glEnable(GL_TEXTURE_2D);
  CHECK(messages == 1);
  CHECK(glGetError() == GL_INVALID_ENUM);
}

TEST_CASE("a renderer on the CPU is only made if that is allowed") {
  PrepareEnvironment();
  if (std::getenv("MIMIKIT_TEST_EGL_VENDOR") == nullptr) {
    return;  // This may be a GPU.
  }
  const auto renderer = CreateOpenGlRenderer({.allow_software = false});
  REQUIRE_FALSE(renderer.has_value());
  CHECK(renderer.error().message == "OpenGL runs only on the CPU");
  // The failure leaves nothing behind that would be in the way.
  CHECK(CreateOpenGlRenderer({}).has_value());
}

TEST_CASE("a target needs a surface of the renderer's display") {
  PrepareEnvironment();
  const auto renderer = CreateOpenGlRenderer({});
  REQUIRE(renderer.has_value());
  CHECK_FALSE((*renderer)->CreateTarget({}).has_value());
  int other = 0;
  CHECK_FALSE((*renderer)->CreateTarget({.display = &other, .surface = &other}).has_value());
}

}  // namespace
}  // namespace mimikit
