// The parts of the Vulkan renderer that no other one has.

#include "renderer/vulkan/vulkan_renderer.hpp"

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <doctest/doctest.h>
#include <vulkan/vulkan.h>

// Beside the renderer's headers, so that a type name used by both fails to compile.
#include "mimikit/signal.hpp"
#include "renderer/draw_list.hpp"
#include "renderer/vulkan/device.hpp"
#include "renderer/vulkan/frame_slot.hpp"
#include "renderer/vulkan/memory.hpp"
#include "renderer/vulkan/offscreen.hpp"
#include "renderer/vulkan/pipeline.hpp"
#include "renderer/vulkan/texture_cache.hpp"
#include "renderer/vulkan/vulkan_atlas.hpp"
#include "test_fonts.hpp"
#include "test_frames.hpp"
#include "test_renderer.hpp"

namespace mimikit {
namespace {

// Without this, a layer that reports nothing at all would look like a clean run.
TEST_CASE("validation messages reach the callback") {
  PrepareEnvironment();
  // The layer warns when its old and new settings are mixed, and the sync check is a new one.
  setenv("VK_LAYER_ENABLES", "VK_VALIDATION_FEATURE_ENABLE_BEST_PRACTICES_EXT", 1);
  int messages = 0;
  auto renderer = CreateVulkanRenderer({
    .validation = true,
    .on_validation_message = [&messages](std::string_view) { ++messages; },
  });
  unsetenv("VK_LAYER_ENABLES");
  CHECK(renderer.has_value());
  CHECK(messages > 0);
}

TEST_CASE("a renderer on the CPU is only made if that is allowed") {
  PrepareEnvironment();
  if (std::getenv("MIMIKIT_TEST_ICD") == nullptr) {
    return;  // There may be a GPU.
  }
  CHECK_FALSE(CreateVulkanRenderer({.allow_software = false}).has_value());
  CHECK(CreateVulkanRenderer({}).has_value());
}

TEST_CASE("only what is drawn under another clip starts a batch") {
  PrepareEnvironment();
  auto device = Device::Create({});
  REQUIRE(device.has_value());
  VulkanAtlas atlas(**device);
  TextureCache textures(**device);
  const auto font = LoadTestFont("DejaVuSans.ttf");
  const RoundedRect box{.rect = {0, 0, 8, 8}, .fill = kRed};
  DrawList list;

  // Nothing under the clips: outside them, or a clip that is empty or replaced at once.
  Frame frame = TextFrame({box, SetClip{Rect{32, 32, 16, 16}}, box, Run(font, kDejaVuM, 8, {0, 8}),
                           SetClip{Rect{}}, box, Run(font, kDejaVuM, 8, {0, 8}),
                           SetClip{Rect{0, 0, 1, 1}}, SetClip{}, box});
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  REQUIRE(list.batches.size() == 1);
  CHECK(list.batches[0].count == 2);
  CHECK(list.glyphs.empty());

  // A glyph near the clip but outside it is rasterized, as its size is not known before.
  frame.items = {SetClip{Rect{32, 32, 16, 16}}, Run(font, kDejaVuM, 8, {20, 40})};
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  CHECK(list.glyphs.empty());
  CHECK(list.batches.empty());

  frame.items = {box, SetClip{Rect{0, 0, 4, 4}}, box, box, SetClip{}, box};
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  REQUIRE(list.batches.size() == 3);
  CHECK(list.batches[1].first == 1);
  CHECK(list.batches[1].count == 2);
  CHECK(list.batches[1].scissor.width == 4);
  CHECK(list.batches[2].scissor.width == 64);
}

TEST_CASE("a stroke outside of the clip is not in the draw list") {
  const Stroke stroke{{4, 4}, {28, 28}, 6, kRed};
  PrepareEnvironment();
  auto device = Device::Create({});
  REQUIRE(device.has_value());
  VulkanAtlas atlas(**device);
  TextureCache textures(**device);
  DrawList list;
  // Beyond the frame on each side, then in the frame but outside the clip.
  Frame frame = TextFrame({Stroke{{-9, 0}, {-4, 9}, 6, kRed}, Stroke{{0, -9}, {9, -4}, 6, kRed},
                           Stroke{{68, 0}, {70, 9}, 6, kRed}, Stroke{{0, 68}, {9, 70}, 6, kRed},
                           SetClip{Rect{40, 40, 8, 8}}, stroke});
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  CHECK(list.strokes.empty());
  CHECK(list.batches.empty());
  // Only its round end is in the frame; neighbours share a batch.
  frame.items = {Stroke{{-9, 8}, {-2, 8}, 6, kRed}, stroke};
  REQUIRE(BuildDrawList(frame, atlas, textures, list).has_value());
  REQUIRE(list.batches.size() == 1);
  CHECK(list.batches[0].count == 2);
}

// As when the swapchain is out of date between preparing a frame and drawing it.
TEST_CASE("the pictures of a frame that is prepared and dropped are uploaded later") {
  PrepareEnvironment();
  std::vector<std::string> messages;
  {
    auto device = Device::Create({
      .validation = true,
      .on_validation_message =
        [&messages](std::string_view message) { messages.emplace_back(message); },
    });
    REQUIRE(device.has_value());
    VulkanAtlas atlas(**device);
    TextureCache textures(**device);
    Pipelines pipelines((*device)->handle());
    auto dropped = FrameSlot::Create(**device, atlas, textures);
    auto drawn = FrameSlot::Create(**device, atlas, textures);
    REQUIRE(dropped.has_value());
    REQUIRE(drawn.has_value());

    auto gone = Solid({4, 4}, kRedPixel);
    const auto kept = Solid({4, 4}, kGreenPixel);
    const auto mask = Mask({4, 4}, std::vector<uint8_t>(16, 255));
    {
      const Frame frame = TextFrame({Picture{.bitmap = gone, .rect = {0, 0, 4, 4}},
                                     Picture{.bitmap = kept, .rect = {8, 0, 4, 4}},
                                     Picture{.bitmap = mask, .rect = {16, 0, 4, 4}}});
      REQUIRE(dropped->Prepare(frame).has_value());
    }
    gone.reset();
    CHECK(textures.stats().uploads == 0);
    const Frame frame = TextFrame({Picture{.bitmap = kept, .rect = {8, 0, 4, 4}},
                                   Picture{.bitmap = mask, .rect = {16, 0, 4, 4}, .color = kRed}});
    const auto image = DrawOffscreen(**device, *drawn, pipelines, frame);
    REQUIRE(image.has_value());
    CheckPixel(*image, 9, 1, kGreenPixel);
    CheckPixel(*image, 17, 1, kRedPixel);
    CHECK(textures.stats().textures == 1);
    CHECK(textures.stats().uploads == 1);
  }
  for (const std::string& message : messages) {
    FAIL_CHECK(message);
  }
}

// `DrawToImage` waits for the GPU, so this drives two slots by hand, as a window target does.
TEST_CASE("glyphs are uploaded and the atlas replaced while frames are in flight") {
  PrepareEnvironment();
  std::vector<std::string> messages;
  {
    auto device = Device::Create({
      .validation = true,
      .on_validation_message =
        [&messages](std::string_view message) { messages.emplace_back(message); },
    });
    REQUIRE(device.has_value());
    VulkanAtlas atlas(**device);
    TextureCache textures(**device);
    Pipelines pipelines((*device)->handle());

    constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;
    constexpr VkExtent2D kExtent{64, 64};
    struct InFlight {
      FrameSlot slot;
      GpuImage image;
      UniqueImageView view;
    };
    std::vector<InFlight> in_flight;
    for (int i = 0; i < 2; ++i) {
      auto slot = FrameSlot::Create(**device, atlas, textures);
      auto image = GpuImage::Create((*device)->allocator(), kFormat, kExtent,
                                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
      REQUIRE(slot.has_value());
      REQUIRE(image.has_value());
      auto view = CreateColorView((*device)->handle(), image->handle(), kFormat);
      REQUIRE(view.has_value());
      in_flight.push_back({std::move(*slot), std::move(*image), std::move(*view)});
    }

    const auto font = LoadTestFont("DejaVuSans.ttf");
    const auto emoji = LoadTestFont("NotoColorEmoji.ttf");
    std::shared_ptr<const Bitmap> previous;
    for (int i = 0; i < 24; ++i) {
      // New glyphs in every frame: small ones that fit, and large ones that fill the atlas.
      const auto step = static_cast<float>(i);
      // A new picture too, while the one before it is still drawn by the frame in flight.
      auto picture = Solid({8, 8}, {255, 0, 0, 255});
      const Frame frame = TextFrame({
        Picture{.bitmap = picture, .rect = {40, 40, 8, 8}},
        Picture{.bitmap = previous ? previous : picture, .rect = {50, 40, 8, 8}},
        Picture{.bitmap = Mask({4, 4}, std::vector<uint8_t>(16, 255)), .rect = {0, 50, 4, 4}},
        Run(font, kDejaVuM, 10 + step, {0, 30}),
        Run(emoji, kEmojiGrinning, 20 + step, {20, 30}),
        Run(font, kDejaVuM, 700 + (8 * step), {0, 400}),
        Run(font, kDejaVuA, 900 + (4 * step), {0, 400}),
      });
      InFlight& current = in_flight[i % 2];
      REQUIRE((*device)->CollectGarbage().has_value());
      REQUIRE(current.slot.Prepare(frame).has_value());
      auto commands = current.slot.Begin();
      REQUIRE(commands.has_value());
      TransitionImage(
        *commands, current.image.handle(),
        {VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
         VK_ACCESS_2_NONE},
        {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
         VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
      REQUIRE(
        current.slot.Render(pipelines, kFormat, current.view.get(), kExtent, Color{.alpha = 1})
          .has_value());
      REQUIRE(current.slot.Submit(VK_NULL_HANDLE, VK_NULL_HANDLE).has_value());
      previous = std::move(picture);
    }
    CHECK(textures.stats().uploads == 24);
    CHECK(textures.stats().textures <= 3);
    CHECK(atlas.stats().replacements > 2);
    CHECK(atlas.stats().coverage_side == 4096);
    REQUIRE((*device)->Wait((*device)->last_submitted()).has_value());
  }
  for (const std::string& message : messages) {
    FAIL_CHECK(message);
  }
}

}  // namespace
}  // namespace mimikit
