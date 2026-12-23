#include "image/animation.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/pixel_size.hpp"
#include "gif_builder.hpp"
#include "image/decoder.hpp"
#include "scene/bitmap.hpp"
#include "webp_builder.hpp"

namespace mimikit {
namespace {

using Bytes = std::vector<std::byte>;
using Pixels = std::vector<uint8_t>;
using std::chrono::milliseconds;

const GifPalette kColors(kGifColors.begin(), kGifColors.end());

std::unique_ptr<AnimationDecoder> Create(Bytes data) {
  auto decoder = CreateAnimation(std::make_shared<const Bytes>(std::move(data)));
  REQUIRE_MESSAGE(decoder.has_value(), decoder.error().message);
  return *std::move(decoder);
}

std::optional<AnimationFrame> Next(AnimationDecoder& decoder, const DecodeRequest& request = {}) {
  auto frame = decoder.Next(request);
  REQUIRE_MESSAGE(frame.has_value(), frame.error().message);
  return *std::move(frame);
}

Pixels PixelsOf(const AnimationFrame& frame) {
  return {frame.bitmap->pixels().begin(), frame.bitmap->pixels().end()};
}

// The pixels of the next frame, of which there must be one.
Pixels Shown(AnimationDecoder& decoder) {
  const std::optional<AnimationFrame> frame = Next(decoder);
  REQUIRE(frame.has_value());
  return PixelsOf(*frame);
}

// The frames until the end, at most `limit`.
int Count(AnimationDecoder& decoder, int limit = 100) {
  int frames = 0;
  while (frames < limit && Next(decoder)) {
    ++frames;
  }
  return frames;
}

// An image at `left` of a screen of one row, in one color.
GifImage Dot(int left, int color, int disposal = 0, int width = 1) {
  GifImage image{.left = left, .width = width, .disposal = disposal};
  image.indices.assign(static_cast<size_t>(width), static_cast<uint8_t>(color));
  return image;
}

GifFile Screen(int width, std::vector<GifImage> images) {
  return {.width = width, .palette = kColors, .images = std::move(images)};
}

TEST_CASE("an image that is kept stays under the next ones") {
  for (const int disposal : {0, 1, 5, 7}) {
    CAPTURE(disposal);
    const auto decoder =
      Create(MakeGif(Screen(3, {Dot(0, 0, disposal), Dot(1, 1, disposal), Dot(2, 2)})));
    CHECK(Shown(*decoder) == GifPixels("r.."));
    CHECK(Shown(*decoder) == GifPixels("rg."));
    CHECK(Shown(*decoder) == GifPixels("rgb"));
  }
}

TEST_CASE("a cleared image leaves its area transparent") {
  const auto decoder =
    Create(MakeGif(Screen(4, {Dot(0, 0, 0, 4), Dot(1, 1, 2, 2), Dot(3, 2), Dot(0, 3)})));
  CHECK(Shown(*decoder) == GifPixels("rrrr"));
  CHECK(Shown(*decoder) == GifPixels("rggr"));
  CHECK(Shown(*decoder) == GifPixels("r..b"));
  CHECK(Shown(*decoder) == GifPixels("w..b"));
}

TEST_CASE("a restored image gives back what was under it") {
  const auto decoder = Create(
    MakeGif(Screen(4, {Dot(0, 0, 0, 4), Dot(1, 1, 3, 2), Dot(2, 2, 3, 9), Dot(0, 3), Dot(3, 1)})));
  CHECK(Shown(*decoder) == GifPixels("rrrr"));
  CHECK(Shown(*decoder) == GifPixels("rggr"));
  CHECK(Shown(*decoder) == GifPixels("rrbb"));
  CHECK(Shown(*decoder) == GifPixels("wrrr"));
  CHECK(Shown(*decoder) == GifPixels("wrrg"));

  // 4 is read as 3.
  const auto four = Create(MakeGif(Screen(2, {Dot(0, 0, 0, 2), Dot(1, 1, 4), Dot(0, 2)})));
  CHECK(Shown(*four) == GifPixels("rr"));
  CHECK(Shown(*four) == GifPixels("rg"));
  CHECK(Shown(*four) == GifPixels("br"));

  // The first image, and one beyond the screen.
  const auto first = Create(MakeGif(Screen(2, {Dot(0, 0, 3), Dot(5, 1, 3), Dot(1, 2)})));
  CHECK(Shown(*first) == GifPixels("r."));
  CHECK(Shown(*first) == GifPixels(".."));
  CHECK(Shown(*first) == GifPixels(".b"));
}

TEST_CASE("an image without pixels changes nothing") {
  for (const int disposal : {0, 2, 3}) {
    CAPTURE(disposal);
    const auto decoder =
      Create(MakeGif(Screen(2, {Dot(0, 0), Dot(1, 1, disposal, 0), Dot(1, 2, disposal)})));
    CHECK(Shown(*decoder) == GifPixels("r."));
    CHECK(Shown(*decoder) == GifPixels("r."));
    CHECK(Shown(*decoder) == GifPixels("rb"));
  }
}

TEST_CASE("an image of a part of the screen lies on the ones before") {
  GifFile file = Screen(3, {Dot(0, 0, 0, 3), Dot(1, 1, 0, 2)});
  file.images[1].indices = {1, 3};
  file.images[1].transparent = 3;
  const auto decoder = Create(MakeGif(file));
  CHECK(Shown(*decoder) == GifPixels("rrr"));
  CHECK(Shown(*decoder) == GifPixels("rgr"));
}

TEST_CASE("durations are those of the file, but 100 ms for 10 ms or less") {
  GifFile file = Screen(1, {Dot(0, 0), Dot(0, 1), Dot(0, 2), Dot(0, 3)});
  const int delays[] = {0, 1, 2, 500};
  for (size_t i = 0; i < file.images.size(); ++i) {
    file.images[i].delay = delays[i];
  }
  const auto gif = Create(MakeGif(file));
  for (const int duration : {100, 100, 20, 5000}) {
    CHECK(Next(*gif)->duration == milliseconds(duration));
  }

  const auto webp = Create(MakeAnimatedWebp(1, 1,
                                            {{.pixels = GifPixels("r"), .duration = 10},
                                             {.pixels = GifPixels("g"), .duration = 11},
                                             {.pixels = GifPixels("b"), .duration = 3000}},
                                            1));
  for (const int duration : {100, 11, 3000}) {
    CHECK(Next(*webp)->duration == milliseconds(duration));
  }
}

TEST_CASE("a GIF repeats its count of times after the first, and each pass starts clear") {
  GifFile file = Screen(2, {Dot(0, 0, 3), Dot(1, 1)});
  CHECK(Count(*Create(MakeGif(file))) == 2);
  file.loops = 1;
  CHECK(Count(*Create(MakeGif(file))) == 4);
  file.loops = 3;
  CHECK(Count(*Create(MakeGif(file))) == 8);
  file.loops = 0;
  CHECK(Count(*Create(MakeGif(file))) == 100);

  file.images = {Dot(0, 0), Dot(1, 1)};
  const auto decoder = Create(MakeGif(file));
  for (int pass = 0; pass < 3; ++pass) {
    CHECK(Shown(*decoder) == GifPixels("r."));
    CHECK(Shown(*decoder) == GifPixels("rg"));
  }
}

TEST_CASE("the loop count of ANIMEXTS1.0 is read too") {
  GifFile file = Screen(1, {Dot(0, 0)});
  file.loops = 2;
  Bytes gif = MakeGif(file);
  const std::string_view name = "NETSCAPE2.0";
  const auto found = std::ranges::search(gif, std::as_bytes(std::span(name)));
  REQUIRE(!found.empty());
  std::ranges::copy(std::as_bytes(std::span(std::string_view("ANIMEXTS1.0"))), found.begin());
  CHECK(Count(*Create(gif)) == 3);
}

TEST_CASE("a WebP plays its count of times") {
  const std::vector<WebpFrame> frames{{.pixels = GifPixels("r.")}, {.pixels = GifPixels("gg")}};
  CHECK(Count(*Create(MakeAnimatedWebp(2, 1, frames, 1))) == 2);
  CHECK(Count(*Create(MakeAnimatedWebp(2, 1, frames, 3))) == 6);
  CHECK(Count(*Create(MakeAnimatedWebp(2, 1, frames, 0))) == 100);

  const auto decoder = Create(MakeAnimatedWebp(2, 1, frames, 2));
  for (int pass = 0; pass < 2; ++pass) {
    CHECK(Shown(*decoder) == GifPixels("r."));
    CHECK(Shown(*decoder) == GifPixels("gg"));
  }
  CHECK_FALSE(Next(*decoder).has_value());
  CHECK_FALSE(Next(*decoder).has_value());
}

Bytes Gif() {
  GifFile file{.width = 4, .height = 4, .palette = kColors, .loops = 1};
  file.images.push_back({.width = 4, .height = 4, .disposal = 1});
  file.images.push_back({.left = 1, .top = 1, .width = 2, .height = 2, .disposal = 3});
  file.images[1].indices = {1, 2, 3, 1};
  return MakeGif(file);
}

Bytes Webp() {
  Pixels first;
  Pixels second;
  for (int i = 0; i < 4 * 4; ++i) {
    first.insert(first.end(), {200, 100, 50, static_cast<uint8_t>(i * 16)});
    second.insert(second.end(), {static_cast<uint8_t>(i), 2, 3, 255});
  }
  return MakeAnimatedWebp(4, 4, {{.pixels = first}, {.pixels = second}}, 2);
}

TEST_CASE("the first frame is what DecodeImage gives") {
  for (const Bytes& data : {Gif(), Webp()}) {
    for (const DecodeRequest& request :
         {DecodeRequest{}, DecodeRequest{.size = PixelSize{2, 2}}, DecodeRequest{.mask = true}}) {
      const auto still = DecodeImage(data, request);
      REQUIRE(still.has_value());
      const auto frame = Next(*Create(data), request);
      CHECK(frame->bitmap->format() == still->bitmap->format());
      CHECK(std::ranges::equal(frame->bitmap->pixels(), still->bitmap->pixels()));
    }
  }
}

TEST_CASE("a first WebP frame of a part of the canvas lies on transparent pixels") {
  // Opaque red, 2x2 at (2, 2) of 6x4.
  Pixels red;
  for (int i = 0; i < 4; ++i) {
    red.insert(red.end(), {255, 0, 0, 255});
  }
  const Bytes webp =
    MakeWebpOfParts(6, 4, {{.x = 2, .y = 2, .pixels = red}, {.x = 0, .y = 0, .pixels = red}});
  const auto still = DecodeImage(webp, {});
  REQUIRE(still.has_value());
  Pixels expected;
  for (int y = 0; y < 4; ++y) {
    const Pixels row = GifPixels(y < 2 ? "......" : "..rr..");
    expected.insert(expected.end(), row.begin(), row.end());
  }
  CHECK(std::ranges::equal(still->bitmap->pixels(), expected));
  CHECK(Shown(*Create(webp)) == expected);
}

TEST_CASE("a reduced frame with transparent pixels is what DecodeImage gives") {
  // Odd sides, whose last column and row are halved with themselves.
  GifFile file{.width = 5, .height = 3, .palette = kColors, .images = {{.width = 5, .height = 3}}};
  file.images[0].indices = {0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2};
  file.images[0].transparent = 1;
  const Bytes gif = MakeGif(file);
  for (const PixelSize size : {PixelSize{3, 2}, PixelSize{1, 1}}) {
    const auto still = DecodeImage(gif, {.size = size});
    REQUIRE(still.has_value());
    CHECK(still->bitmap->size() != PixelSize{5, 3});
    CHECK(std::ranges::equal(Next(*Create(gif), {.size = size})->bitmap->pixels(),
                             still->bitmap->pixels()));
  }
}

TEST_CASE("each frame may be asked for in another size, on any thread") {
  for (const Bytes& data : {Gif(), Webp()}) {
    const auto decoder = Create(data);
    CHECK(Next(*decoder)->bitmap->size() == PixelSize{4, 4});
    std::jthread([&decoder] {
      CHECK(Next(*decoder, {.size = PixelSize{2, 2}})->bitmap->size() == PixelSize{2, 2});
    }).join();
    const auto mask = Next(*decoder, {.size = PixelSize{1, 1}, .mask = true});
    CHECK(mask->bitmap->format() == BitmapFormat::kMask);
    CHECK(mask->bitmap->size() == PixelSize{1, 1});
    CHECK(Next(*decoder, {.measure = true})->bitmap->size() == PixelSize{4, 4});
  }
}

TEST_CASE("an image is animated if it has several frames and is not too large") {
  const auto animated = [](const Bytes& data) {
    const auto measured = DecodeImage(data, {.measure = true});
    REQUIRE(measured.has_value());
    const auto decoded = DecodeImage(data, {.size = PixelSize{1, 1}});
    REQUIRE(decoded.has_value());
    CHECK(decoded->animated == measured->animated);
    return measured->animated;
  };
  CHECK(animated(Gif()));
  CHECK(animated(Webp()));
  CHECK_FALSE(animated(MakeGif(Screen(1, {Dot(0, 0)}))));
  CHECK_FALSE(animated(MakeAnimatedWebp(1, 1, {{.pixels = GifPixels("r")}})));

  // Only measured, as decoding 16 million pixels takes long under ThreadSanitizer.
  GifFile large = Screen(4097, {Dot(0, 0), Dot(1, 1)});
  large.height = 4096;
  CHECK_FALSE(DecodeImage(MakeGif(large), {.measure = true})->animated);
  CHECK_FALSE(CreateAnimation(std::make_shared<const Bytes>(MakeGif(large))).has_value());
  large.width = 4096;
  CHECK(DecodeImage(MakeGif(large), {.measure = true})->animated);
}

TEST_CASE("a huge interlaced image is decoded for a still, but not while animating") {
  GifFile file = Screen(1, {Dot(0, 0), Dot(0, 1)});
  for (GifImage& image : file.images) {
    // Beyond the screen but for its first column, and one row more than a canvas may have.
    image.width = 4096;
    image.height = 4097;
    image.interlaced = true;
    image.data = {2, PackCodes({{4, 3}, {7, 3}})};
  }
  const Bytes gif = MakeGif(file);
  CHECK(DecodeImage(gif, {}).error().message == "GIF: the image data is broken");
  CHECK(Create(gif)->Next({}).error().message == "GIF: an image is too large to be animated");

  // Beyond the screen nothing of it is decompressed.
  for (GifImage& image : file.images) {
    image.left = 1;
  }
  CHECK(Create(MakeGif(file))->Next({}).has_value());
}

TEST_CASE("an image that is far wider than its screen is not animated") {
  GifFile file = Screen(1, {Dot(0, 0), Dot(0, 1)});
  file.height = 4096;
  for (GifImage& image : file.images) {
    image.width = 4097;
    image.height = 4096;
    image.data = {2, PackCodes({{4, 3}, {7, 3}})};
  }
  CHECK(Create(MakeGif(file))->Next({}).error().message ==
        "GIF: an image is too large to be animated");
}

TEST_CASE("only a GIF or a WebP with a whole header can be animated") {
  CHECK_FALSE(CreateAnimation(std::make_shared<const Bytes>()).has_value());
  CHECK_FALSE(CreateAnimation(std::make_shared<const Bytes>(100)).has_value());
  Bytes gif = Gif();
  gif.resize(10);
  CHECK_FALSE(CreateAnimation(std::make_shared<const Bytes>(gif)).has_value());
  // A single frame is fine.
  CHECK(Count(*Create(MakeGif(Screen(1, {Dot(0, 0)})))) == 1);
}

TEST_CASE("a GIF without an image is an error, not a loop") {
  GifFile file = Screen(1, {});
  file.loops = 0;
  const auto decoder = Create(MakeGif(file));
  CHECK_FALSE(decoder->Next({}).has_value());
  CHECK_FALSE(Next(*decoder).has_value());
}

TEST_CASE("damage in a later frame is an error after the good ones") {
  GifFile file = Screen(2, {Dot(0, 0), Dot(1, 1)});
  file.loops = 0;
  file.images[1].data = {2, PackCodes({{4, 3}, {7, 3}, {5, 3}})};
  const auto broken = Create(MakeGif(file));
  CHECK(Shown(*broken) == GifPixels("r."));
  CHECK_FALSE(broken->Next({}).has_value());
  CHECK_FALSE(Next(*broken).has_value());

  file.images[1] = Dot(1, 1);
  file.trailer = false;
  Bytes cut = MakeGif(file);
  cut.resize(cut.size() - 3);
  const auto truncated = Create(cut);
  CHECK(Shown(*truncated) == GifPixels("r."));
  CHECK_FALSE(truncated->Next({}).has_value());

  // The last bytes of a WebP are those of its last frame.
  Bytes webp = Webp();
  const std::string_view chunk = "VP8L";
  const auto last = std::ranges::find_end(webp, std::as_bytes(std::span(chunk)));
  REQUIRE(!last.empty());
  // Not the header of the frame, which the demuxer reads at the start: 8 bytes of the chunk, 5 of
  // the bitstream.
  std::fill(last.begin() + 13, webp.end(), std::byte{0xFF});
  const auto damaged = Create(webp);
  CHECK(Next(*damaged).has_value());
  CHECK_FALSE(damaged->Next({}).has_value());
  CHECK_FALSE(Next(*damaged).has_value());
}

// Plays what can be made of the data, for a few passes.
void Play(const Bytes& data) {
  const auto decoder = CreateAnimation(std::make_shared<const Bytes>(data));
  if (!decoder) {
    CHECK_FALSE(decoder.error().message.empty());
    return;
  }
  for (int frame = 0; frame < 6; ++frame) {
    const auto next = (*decoder)->Next({});
    if (!next || !*next) {
      break;
    }
  }
}

TEST_CASE("truncated and corrupt animations do not crash") {
  // The same changes in every run, so that a failure repeats.
  std::mt19937 random(1);  // NOLINT(bugprone-random-generator-seed)
  for (const Bytes& data : {Gif(), Webp()}) {
    for (size_t length = 0; length < data.size(); ++length) {
      Play({data.begin(), data.begin() + static_cast<ptrdiff_t>(length)});
    }
    for (int round = 0; round < 2000; ++round) {
      Bytes broken = data;
      for (int change = 0; change < 1 + (round % 4); ++change) {
        broken[random() % broken.size()] ^= static_cast<std::byte>(1U << (random() % 8));
      }
      // Large canvases would only slow the test down.
      const auto measured = DecodeImage(broken, {.measure = true});
      if (measured &&
          uint64_t{measured->natural_size.width} * measured->natural_size.height > 4096) {
        continue;
      }
      Play(broken);
    }
  }
}

}  // namespace
}  // namespace mimikit
