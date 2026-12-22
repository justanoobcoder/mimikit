#include "renderer/vulkan/vulkan_renderer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

namespace mimikit {
namespace {

using Pixel = std::array<int, 4>;

constexpr Color kRed{1, 0, 0, 1};
constexpr Color kGreen{0, 1, 0, 1};
constexpr Color kBlue{0, 0, 1, 1};
constexpr Color kWhite{1, 1, 1, 1};
constexpr Color kClear{0, 0, 0, 0};
constexpr Pixel kRedPixel{255, 0, 0, 255};
constexpr Pixel kGreenPixel{0, 255, 0, 255};
constexpr Pixel kWhitePixel{255, 255, 255, 255};

// Makes Vulkan render on lavapipe when the dev shell or the package asks for it, with nothing but
// the validation layer, which also checks synchronisation.
void PrepareEnvironment() {
  if (const char* icd = getenv("MIMIKIT_TEST_ICD"); icd != nullptr) {
    setenv("VK_DRIVER_FILES", icd, 1);
    // A session may set this to hide drivers such as lavapipe.
    unsetenv("VK_LOADER_DRIVERS_SELECT");
  }
  setenv("VK_LOADER_LAYERS_DISABLE", "~implicit~", 1);
  setenv("VK_LAYER_VALIDATE_SYNC", "1", 1);
}

// A renderer with validation; the test fails if the layer ever complains.
class ValidatedRenderer {
 public:
  ValidatedRenderer() {
    PrepareEnvironment();
    auto created = CreateVulkanRenderer({
      .validation = true,
      .on_validation_message =
        [this](std::string_view message) { messages_.emplace_back(message); },
    });
    const std::string error = created ? "" : created.error().message;
    CHECK_MESSAGE(created.has_value(), error);
    if (created) {
      renderer_ = std::move(*created);
    }
  }
  ValidatedRenderer(const ValidatedRenderer&) = delete;
  ValidatedRenderer& operator=(const ValidatedRenderer&) = delete;
  ~ValidatedRenderer() {
    // Destroying is validated too.
    renderer_.reset();
    for (const std::string& message : messages_) {
      FAIL_CHECK(message);
    }
  }

  Renderer* get() const { return renderer_.get(); }

  // Returns an image of the right size, black if drawing failed.
  Image Draw(const Frame& frame) const {
    Image blank{.size = frame.pixel_size};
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

Pixel At(const Image& image, uint32_t x, uint32_t y) {
  const std::size_t offset = (std::size_t{y} * image.size.width + x) * 4;
  return {image.rgba.at(offset), image.rgba.at(offset + 1), image.rgba.at(offset + 2),
          image.rgba.at(offset + 3)};
}

// Allows for the GPU's rounding to 8 bits.
void CheckPixel(const Image& image, uint32_t x, uint32_t y, const Pixel& expected) {
  const Pixel actual = At(image, x, y);
  CAPTURE(x);
  CAPTURE(y);
  for (std::size_t channel = 0; channel < expected.size(); ++channel) {
    CAPTURE(channel);
    CHECK(actual.at(channel) >= expected.at(channel) - 1);
    CHECK(actual.at(channel) <= expected.at(channel) + 1);
  }
}

Frame MakeFrame(uint32_t width, uint32_t height, const Color& background,
                std::vector<RoundedRect> rects) {
  return {
    .pixel_size = {width, height}, .background = background, .items = {rects.begin(), rects.end()}};
}

// The top left corner of the i-th cell in a grid of 50 columns of 4x4 pixels.
std::pair<uint32_t, uint32_t> Cell(uint32_t i) {
  const uint32_t column = i % 50;
  const uint32_t row = i / 50;
  return {column * 4, row * 4};
}

TEST_CASE("an empty frame is the premultiplied background") {
  const ValidatedRenderer renderer;
  const Image opaque = renderer.Draw(MakeFrame(8, 4, {0.2F, 0.4F, 0.6F, 1}, {}));
  CheckPixel(opaque, 0, 0, {51, 102, 153, 255});
  CheckPixel(opaque, 7, 3, {51, 102, 153, 255});
  const Image translucent = renderer.Draw(MakeFrame(8, 4, {1, 0.4F, 0, 0.5F}, {}));
  CheckPixel(translucent, 3, 2, {128, 51, 0, 128});
}

TEST_CASE("a rectangle has a fill, round corners and antialiased edges") {
  const ValidatedRenderer renderer;
  const Image image = renderer.Draw(
    MakeFrame(64, 48, kWhite, {{.rect = {10, 10, 40, 30}, .radius = 10, .fill = kRed}}));
  CheckPixel(image, 30, 25, kRedPixel);
  CheckPixel(image, 30, 10, kRedPixel);
  CheckPixel(image, 10, 25, kRedPixel);
  CheckPixel(image, 30, 9, kWhitePixel);
  CheckPixel(image, 50, 25, kWhitePixel);
  CheckPixel(image, 10, 10, kWhitePixel);
  CheckPixel(image, 49, 39, kWhitePixel);
  // The arc of the top left corner crosses this pixel.
  const Pixel edge = At(image, 12, 13);
  CHECK(edge.at(1) > 20);
  CHECK(edge.at(1) < 235);

  // A straight edge through the middle of a pixel covers half of it.
  const Image half =
    renderer.Draw(MakeFrame(32, 32, kClear, {{.rect = {10.5F, 4, 10, 10}, .fill = kRed}}));
  CheckPixel(half, 10, 8, {128, 0, 0, 128});
  CheckPixel(half, 11, 8, kRedPixel);
  CheckPixel(half, 9, 8, {0, 0, 0, 0});
}

TEST_CASE("the radius is at most half of the shorter side") {
  const ValidatedRenderer renderer;
  const Image image = renderer.Draw(
    MakeFrame(48, 32, kWhite, {{.rect = {4, 4, 40, 20}, .radius = 1000, .fill = kRed}}));
  CheckPixel(image, 24, 4, kRedPixel);
  CheckPixel(image, 5, 14, kRedPixel);
  CheckPixel(image, 5, 5, kWhitePixel);
}

TEST_CASE("the border is inside the rectangle, over the fill") {
  const ValidatedRenderer renderer;
  const Image image = renderer.Draw(MakeFrame(
    64, 48, kWhite,
    {{.rect = {10, 10, 40, 30}, .fill = kRed, .border_width = 4, .border_color = kGreen}}));
  CheckPixel(image, 9, 25, kWhitePixel);
  CheckPixel(image, 10, 25, kGreenPixel);
  CheckPixel(image, 13, 25, kGreenPixel);
  CheckPixel(image, 14, 25, kRedPixel);
  CheckPixel(image, 30, 25, kRedPixel);
  CheckPixel(image, 30, 39, kGreenPixel);

  const Image translucent = renderer.Draw(MakeFrame(
    32, 32, kClear,
    {{.rect = {0, 0, 32, 32}, .fill = kRed, .border_width = 4, .border_color = {0, 0, 1, 0.5F}}}));
  CheckPixel(translucent, 1, 16, {127, 0, 128, 255});
}

TEST_CASE("rectangles are painted in order and blended with their alpha") {
  const ValidatedRenderer renderer;
  const Image image =
    renderer.Draw(MakeFrame(48, 32, kClear,
                            {{.rect = {0, 0, 24, 24}, .fill = kRed},
                             {.rect = {8, 8, 24, 24}, .fill = kGreen},
                             {.rect = {16, 0, 32, 32}, .fill = {0, 0, 1, 0.5F}}}));
  CheckPixel(image, 4, 4, kRedPixel);
  CheckPixel(image, 12, 12, kGreenPixel);
  CheckPixel(image, 20, 4, {127, 0, 128, 255});
  CheckPixel(image, 20, 12, {0, 127, 128, 255});
  CheckPixel(image, 40, 4, {0, 0, 128, 128});
}

TEST_CASE("rectangles keep their order around a glyph run") {
  const ValidatedRenderer renderer;
  Frame frame = MakeFrame(16, 16, kClear, {});
  frame.items = {RoundedRect{.rect = {0, 0, 16, 16}, .fill = kRed}, GlyphRun{},
                 RoundedRect{.rect = {4, 4, 8, 8}, .fill = kGreen}};
  const Image image = renderer.Draw(frame);
  CheckPixel(image, 1, 1, kRedPixel);
  CheckPixel(image, 8, 8, kGreenPixel);
}

TEST_CASE("the scale maps logical to physical pixels") {
  const ValidatedRenderer renderer;
  Frame frame = MakeFrame(40, 40, kWhite, {{.rect = {8, 8, 16, 16}, .fill = kRed}});
  frame.scale = 1.25F;
  const Image image = renderer.Draw(frame);
  CheckPixel(image, 9, 20, kWhitePixel);
  CheckPixel(image, 10, 20, kRedPixel);
  CheckPixel(image, 29, 20, kRedPixel);
  CheckPixel(image, 30, 20, kWhitePixel);
}

TEST_CASE("any number of rectangles is drawn") {
  const ValidatedRenderer renderer;
  // Grows the instance buffer twice, then draws into the larger one again.
  for (const uint32_t count : {3U, 100U, 1000U, 2U}) {
    CAPTURE(count);
    std::vector<RoundedRect> rects;
    rects.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
      const auto [x, y] = Cell(i);
      rects.push_back({.rect = {static_cast<float>(x), static_cast<float>(y), 3, 3}, .fill = kRed});
    }
    const Image image = renderer.Draw(MakeFrame(200, 80, kWhite, std::move(rects)));
    for (uint32_t i = 0; i < count; ++i) {
      const auto [x, y] = Cell(i);
      CheckPixel(image, x + 1, y + 1, kRedPixel);
    }
    CheckPixel(image, 199, 79, kWhitePixel);
  }
}

TEST_CASE("one renderer draws frames of different sizes") {
  const ValidatedRenderer renderer;
  for (const PixelSize size : {PixelSize{16, 16}, {640, 480}, {1, 1}, {33, 7}}) {
    CAPTURE(size.width);
    // The second rectangle is outside of every frame.
    const Image image = renderer.Draw(MakeFrame(
      size.width, size.height, kWhite,
      {{.rect = {0, 0, 1000, 1000}, .fill = kRed}, {.rect = {-20, -20, 10, 10}, .fill = kBlue}}));
    CheckPixel(image, 0, 0, kRedPixel);
    CheckPixel(image, size.width - 1, size.height - 1, kRedPixel);
  }
}

TEST_CASE("what cannot be drawn is an error") {
  const ValidatedRenderer renderer;
  if (renderer.get() == nullptr) {
    return;
  }
  CHECK_FALSE(renderer.get()->DrawToImage(MakeFrame(0, 8, kWhite, {})).has_value());
  CHECK_FALSE(renderer.get()->DrawToImage(MakeFrame(8, 1U << 30U, kWhite, {})).has_value());
  CHECK_FALSE(renderer.get()->CreateTarget({}).has_value());
}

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

TEST_CASE("a line thinner than a pixel is faint, not half a pixel wide") {
  const ValidatedRenderer renderer;
  // 0.2 pixels wide, centred on the column of pixels at x = 4.
  const Image image = renderer.Draw(
    MakeFrame(9, 9, Color{.alpha = 1},
              {{.rect = {.x = 4.4F, .y = 0, .width = 0.2F, .height = 9}, .fill = {1, 1, 1, 1}}}));
  CheckPixel(image, 4, 4, {51, 51, 51, 255});
}

}  // namespace
}  // namespace mimikit
