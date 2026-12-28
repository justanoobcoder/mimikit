// The parts of the OpenGL renderer that no other one has.

#include "renderer/opengl/opengl_renderer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include <GLES3/gl3.h>
#include <doctest/doctest.h>

#include "renderer/opengl/context.hpp"
#include "renderer/opengl/frame_painter.hpp"
#include "renderer/opengl/handle.hpp"
#include "test_fonts.hpp"
#include "test_frames.hpp"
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

// Windows cannot be tested, but what is drawn for one can: into an image, whose rows then go up.
TEST_CASE("a frame for a window is the one for an image, upside down") {
  PrepareEnvironment();
  std::vector<std::string> messages;
  {
    const auto context = OpenGlContext::Create(
      {.validation = true, .on_validation_message = [&messages](std::string_view message) {
         messages.emplace_back(message);
       }});
    REQUIRE(context.has_value());
    FramePainter painter(**context);
    constexpr PixelSize kSize{64, 48};
    const auto font = LoadTestFont("DejaVuSans.ttf");
    // Something of each kind, and clips, none of it symmetric from top to bottom.
    const Frame frame = TextFrame(
      {
        RoundedRect{.rect = {2, 2, 40, 12}, .radius = 6, .fill = kRed, .fill_end = kBlue},
        Stroke{.from = {4, 40}, .to = {40, 30}, .width = 3, .color = kGreen},
        SetClip{.rect = Rect{20, 4, 30, 20}},
        Run(font, kDejaVuM, 24, {16, 30}),
        Picture{.bitmap = Image({2, 2}, {kRedPixel, kRedPixel, kGreenPixel, kWhitePixel}),
                .rect = {36, 10, 12, 12}},
        SetClip{.rect = Rect{4, 16, 20, 14},
                .round = SetClip::Round{.rect = {4, 16, 20, 14}, .corners = {.top_left = 8}}},
        RoundedRect{.rect = {0, 0, 64, 48}, .fill = kBlue},
        SetClip{.rect = Rect{40, 2, 20, 40}},
        GroupStart{.opacity = 0.5F},
        RoundedRect{.rect = {42, 4, 30, 30}, .fill = kGreen},
        GroupStart{.opacity = 0.5F},
        RoundedRect{.rect = {42, 24, 30, 30}, .fill = kRed},
        GroupEnd{},
        GroupEnd{},
        SetClip{},
      },
      kClear, kSize.width, kSize.height);

    const auto image = MakeGl<UniqueRenderbuffer>(glGenRenderbuffers);
    glBindRenderbuffer(GL_RENDERBUFFER, image.get());
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 64, 48);
    const auto framebuffer = MakeGl<UniqueFramebuffer>(glGenFramebuffers);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer.get());
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, image.get());

    const auto draw = [&painter, &frame](bool window) {
      REQUIRE(painter.Paint(frame, window).has_value());
      std::vector<uint8_t> pixels(std::size_t{kSize.width} * kSize.height * 4);
      glReadPixels(0, 0, 64, 48, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
      return pixels;
    };
    const std::vector<uint8_t> upright = draw(false);
    const std::vector<uint8_t> turned = draw(true);
    constexpr std::size_t kRow = std::size_t{kSize.width} * 4;
    std::vector<uint8_t> flipped;
    for (std::size_t row = kSize.height; row > 0; --row) {
      const auto first = turned.begin() + static_cast<std::ptrdiff_t>((row - 1) * kRow);
      flipped.insert(flipped.end(), first, first + static_cast<std::ptrdiff_t>(kRow));
    }
    CHECK((flipped == upright));
    CHECK((turned != upright));
    CHECK(std::ranges::any_of(upright, [](uint8_t channel) { return channel != 0; }));
  }
  for (const std::string& message : messages) {
    FAIL_CHECK(message);
  }
}

}  // namespace
}  // namespace mimikit
