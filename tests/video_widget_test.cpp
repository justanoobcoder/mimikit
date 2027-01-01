#include "mimikit/video.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "core/pixel_size.hpp"
#include "mimikit/widgets.hpp"
#include "scene/bitmap.hpp"
#include "scene/frame.hpp"
#include "ui/theme.hpp"
#include "ui/video_state.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

// An unbound stream: no App, so PushFrame shows the frame at once on this thread. The library's
// tests use it in place of a real App, which a unit test has none of.
VideoStream TestStream() {
  return detail::VideoState::Wrap(std::make_shared<detail::VideoState>(nullptr));
}

std::vector<std::byte> Bytes(std::vector<uint8_t> values) {
  std::vector<std::byte> bytes(values.size());
  for (size_t i = 0; i < values.size(); ++i) {
    bytes[i] = std::byte{values[i]};
  }
  return bytes;
}

// A solid `width` by `height` RGBA frame, each pixel `color`.
std::vector<std::byte> Solid(int width, int height, std::array<uint8_t, 4> color) {
  std::vector<uint8_t> values;
  values.reserve(static_cast<size_t>(width) * height * 4);
  for (int i = 0; i < width * height; ++i) {
    values.insert(values.end(), color.begin(), color.end());
  }
  return Bytes(std::move(values));
}

void Push(const VideoStream& stream, int width, int height) {
  const auto pushed = stream.PushFrame(Solid(width, height, {1, 2, 3, 255}), width, height,
                                       width * 4, VideoFormat::kRgba8);
  REQUIRE(pushed.has_value());
}

std::span<const uint8_t> Pixels(const Picture& picture) { return picture.bitmap->pixels(); }

TEST_CASE("a frame's bytes become a premultiplied RGBA bitmap") {
  SUBCASE("RGBA is kept as it is when opaque") {
    const std::vector<std::byte> data = Bytes({10, 20, 30, 255, 40, 50, 60, 255});
    const auto frame = detail::MakeVideoFrame(data, 2, 1, 8, VideoFormat::kRgba8, {});
    REQUIRE(frame.has_value());
    CHECK(frame->bitmap->size() == PixelSize{2, 1});
    CHECK(frame->bitmap->format() == BitmapFormat::kRgba);
    const std::span<const uint8_t> pixels = frame->bitmap->pixels();
    const std::vector<uint8_t> got(pixels.begin(), pixels.end());
    CHECK(got == std::vector<uint8_t>{10, 20, 30, 255, 40, 50, 60, 255});
  }
  SUBCASE("BGRA swaps red and blue") {
    const std::vector<std::byte> data = Bytes({30, 20, 10, 255});
    const auto frame = detail::MakeVideoFrame(data, 1, 1, 4, VideoFormat::kBgra8, {});
    REQUIRE(frame.has_value());
    const std::span<const uint8_t> pixels = frame->bitmap->pixels();
    CHECK(std::vector<uint8_t>(pixels.begin(), pixels.end()) ==
          std::vector<uint8_t>{10, 20, 30, 255});
  }
  SUBCASE("a translucent pixel is premultiplied") {
    const std::vector<std::byte> data = Bytes({200, 100, 50, 128});
    const auto frame = detail::MakeVideoFrame(data, 1, 1, 4, VideoFormat::kRgba8, {});
    REQUIRE(frame.has_value());
    const std::span<const uint8_t> pixels = frame->bitmap->pixels();
    CHECK(std::vector<uint8_t>(pixels.begin(), pixels.end()) ==
          std::vector<uint8_t>{100, 50, 25, 128});
  }
  SUBCASE("a stride wider than a row skips the padding") {
    // Two rows of one pixel, with four bytes of padding after each.
    const std::vector<std::byte> data = Bytes({1, 2, 3, 255, 9, 9, 9, 9, 4, 5, 6, 255, 9, 9, 9, 9});
    const auto frame = detail::MakeVideoFrame(data, 1, 2, 8, VideoFormat::kRgba8, {});
    REQUIRE(frame.has_value());
    const std::span<const uint8_t> pixels = frame->bitmap->pixels();
    CHECK(std::vector<uint8_t>(pixels.begin(), pixels.end()) ==
          std::vector<uint8_t>{1, 2, 3, 255, 4, 5, 6, 255});
  }
}

TEST_CASE("a frame that cannot be taken is an error") {
  const std::vector<std::byte> one = Bytes({0, 0, 0, 0});
  CHECK_FALSE(detail::MakeVideoFrame(one, 0, 1, 4, VideoFormat::kRgba8, {}).has_value());
  CHECK_FALSE(detail::MakeVideoFrame(one, 1, -1, 4, VideoFormat::kRgba8, {}).has_value());
  CHECK_FALSE(detail::MakeVideoFrame(one, 1, 1, 3, VideoFormat::kRgba8, {}).has_value());
  CHECK_FALSE(detail::MakeVideoFrame(one, 2, 1, 8, VideoFormat::kRgba8, {}).has_value());
  CHECK_FALSE(detail::MakeVideoFrame(one, 20000, 1, 80000, VideoFormat::kRgba8, {}).has_value());
  // A whole row is enough even if the last one is not padded.
  CHECK(detail::MakeVideoFrame(one, 1, 1, 4, VideoFormat::kRgba8, {}).has_value());
}

TEST_CASE("an empty stream pushes nothing") {
  const VideoStream empty;
  CHECK(empty.state() == nullptr);
  CHECK_FALSE(empty.PushFrame(Bytes({0, 0, 0, 0}), 1, 1, 4, VideoFormat::kRgba8).has_value());
}

TEST_CASE("a video widget shows nothing until a frame is pushed, then draws it") {
  const VideoStream stream = TestStream();
  TestWindow window(
    Row({.align = Align::kStart},
        Video(stream, {.size = Size{.width = 40, .height = 20}, .fit = Fit::kFill})));
  CHECK(Pictures(window.Paint()).empty());

  const int invalidations = window.host.invalidations;
  REQUIRE(
    stream.PushFrame(Solid(40, 20, {1, 2, 3, 255}), 40, 20, 160, VideoFormat::kRgba8).has_value());
  CHECK(window.host.invalidations > invalidations);
  const std::vector<Picture> pictures = Pictures(window.Paint());
  REQUIRE(pictures.size() == 1);
  CHECK(pictures.front().rect == Rect{.width = 40, .height = 20});
  CHECK(pictures.front().bitmap->size() == PixelSize{40, 20});
  CHECK(Pixels(pictures.front()).front() == 1);
}

TEST_CASE("a pushed frame does not relayout, whatever its size") {
  const VideoStream stream = TestStream();
  Probed below(10, 10);
  TestWindow window(Column({.align = Align::kStart},
                           Video(stream, {.size = Size{.width = 60, .height = 40}}),
                           std::move(below.element)));
  window.Paint();
  CHECK(below.probe->bounds().y == 40);
  const int arranges = below.probe->arranges();

  REQUIRE(stream.PushFrame(Solid(8, 8, {9, 9, 9, 255}), 8, 8, 32, VideoFormat::kRgba8).has_value());
  window.Paint();
  REQUIRE(stream.PushFrame(Solid(320, 240, {9, 9, 9, 255}), 320, 240, 1280, VideoFormat::kRgba8)
            .has_value());
  window.Paint();
  // The widget keeps the size the options give it, so nothing below it moved.
  CHECK(below.probe->bounds().y == 40);
  CHECK(below.probe->arranges() == arranges);
}

TEST_CASE("the fit places the frame in the widget") {
  const VideoStream stream = TestStream();
  const auto shown = [&stream](Fit fit) {
    TestWindow window(
      Row({.align = Align::kStart}, Video(stream, {.size = Size{40, 40}, .fit = fit})));
    REQUIRE(stream.PushFrame(Solid(40, 20, {1, 2, 3, 255}), 40, 20, 160, VideoFormat::kRgba8)
              .has_value());
    return Pictures(window.Paint());
  };
  SUBCASE("contain fits inside and centres") {
    const std::vector<Picture> pictures = shown(Fit::kContain);
    REQUIRE(pictures.size() == 1);
    CHECK(pictures.front().rect == Rect{.y = 10, .width = 40, .height = 20});
  }
  SUBCASE("cover fills and is cut to the bounds") {
    const std::vector<Picture> pictures = shown(Fit::kCover);
    REQUIRE(pictures.size() == 1);
    CHECK(pictures.front().rect == Rect{.x = -20, .width = 80, .height = 40});
  }
  SUBCASE("fill stretches to the bounds") {
    const std::vector<Picture> pictures = shown(Fit::kFill);
    REQUIRE(pictures.size() == 1);
    CHECK(pictures.front().rect == Rect{.width = 40, .height = 40});
  }
}

TEST_CASE("the corners cut the frame") {
  const VideoStream stream = TestStream();
  TestWindow window(Row({.align = Align::kStart},
                        Video(stream, {.size = Size{40, 20}, .fit = Fit::kFill, .radius = 8})));
  REQUIRE(
    stream.PushFrame(Solid(40, 20, {1, 2, 3, 255}), 40, 20, 160, VideoFormat::kRgba8).has_value());
  const std::vector<Picture> pictures = Pictures(window.Paint());
  REQUIRE(pictures.size() == 1);
  CHECK(pictures.front().clip.rect == Rect{.width = 40, .height = 20});
  CHECK(pictures.front().clip.radius == 8);
}

TEST_CASE("a background fills the widget behind the frame") {
  const VideoStream stream = TestStream();
  TestWindow window(Row(
    {.align = Align::kStart},
    Video(
      stream,
      {.size = Size{40, 40}, .fit = Fit::kContain, .radius = 6, .background = ThemedColor(kRed)})));
  // The fill is there before the first frame.
  CHECK(Filled(window.Paint(), kRed) == std::vector<Rect>{Rect{.width = 40, .height = 40}});
  REQUIRE(
    stream.PushFrame(Solid(40, 20, {1, 2, 3, 255}), 40, 20, 160, VideoFormat::kRgba8).has_value());
  const Frame frame = window.Paint();
  CHECK(Filled(frame, kRed) == std::vector<Rect>{Rect{.width = 40, .height = 40}});
  REQUIRE(Pictures(frame).size() == 1);
}

TEST_CASE("one stream feeds several widgets the same frame") {
  const VideoStream stream = TestStream();
  TestWindow window(Column({.align = Align::kStart}, Video(stream, {.size = Size{20, 20}}),
                           Video(stream, {.size = Size{20, 20}})));
  REQUIRE(
    stream.PushFrame(Solid(20, 20, {7, 7, 7, 255}), 20, 20, 80, VideoFormat::kRgba8).has_value());
  const std::vector<Picture> pictures = Pictures(window.Paint());
  REQUIRE(pictures.size() == 2);
  CHECK(pictures[0].bitmap == pictures[1].bitmap);
}

TEST_CASE("only the latest frame waits for the UI thread") {
  const VideoStream stream = TestStream();
  detail::VideoState& state = *stream.state();
  const TestWindow window(Video(stream));
  const auto frame = [](uint8_t red) {
    return *detail::MakeVideoFrame(Solid(1, 1, {red, 0, 0, 255}), 1, 1, 4, VideoFormat::kRgba8, {});
  };
  detail::VideoFrame first = frame(1);
  const std::weak_ptr<const Bitmap> dropped = first.bitmap;
  const detail::VideoFrame second = frame(2);
  CHECK(state.Offer(std::move(first)));
  // One call is due already, and the first frame is not kept for it.
  CHECK_FALSE(state.Offer(second));
  CHECK(dropped.expired());
  CHECK(state.shown().bitmap == nullptr);
  state.ShowWaiting();
  CHECK(state.shown().bitmap == second.bitmap);
  CHECK(state.Offer(frame(3)));
}

TEST_CASE("frames that nobody sees wake nobody, and the next video finds the latest") {
  const VideoStream stream = TestStream();
  detail::VideoState& state = *stream.state();
  const auto frame = [](uint8_t red) {
    return *detail::MakeVideoFrame(Solid(1, 1, {red, 0, 0, 255}), 1, 1, 4, VideoFormat::kRgba8, {});
  };
  CHECK_FALSE(state.Offer(frame(1)));
  CHECK_FALSE(state.Offer(frame(2)));
  const Signal<bool> seen(true);
  TestWindow window(If(seen, [stream] { return Video(stream, {.size = Size{20, 20}}); }));
  const auto red = [&window] { return Pixels(Pictures(window.Paint()).at(0))[0]; };
  CHECK(red() == 2);
  seen.set(false);
  window.Paint();
  SUBCASE("the last one that was seen") {
    seen.set(true);
    CHECK(red() == 2);
  }
  SUBCASE("a newer one, which alone is kept") {
    const std::weak_ptr<const Bitmap> late = [&] {
      const detail::VideoFrame last = frame(3);
      state.Offer(last);
      return last.bitmap;
    }();
    CHECK_FALSE(state.Offer(frame(4)));
    CHECK(late.expired());
    CHECK(state.shown().bitmap == nullptr);
    seen.set(true);
    CHECK(red() == 4);
  }
  SUBCASE("one that was due when the video went") {
    seen.set(true);
    window.Paint();
    CHECK(state.Offer(frame(5)));
    seen.set(false);
    window.Paint();
    SUBCASE("before the next one comes") { state.ShowWaiting(); }
    SUBCASE("after that") {}
    seen.set(true);
    CHECK(red() == 5);
    state.ShowWaiting();
    CHECK(red() == 5);
  }
}

TEST_CASE("another thread may drop the last copy of a stream") {
  VideoStream stream = TestStream();
  Push(stream, 4, 4);
  std::thread([last = std::exchange(stream, {})] { CHECK(last.state() != nullptr); }).join();
}

TEST_CASE("a video out of view asks for one repaint, and shows the latest frame once it is seen") {
  const VideoStream stream = TestStream();
  TestWindow window(
    Scroll(Column({.align = Align::kStart}, Probed(10, 300).element,
                  Video(stream, {.size = Size{.width = 40, .height = 40}, .fit = Fit::kFill}))));
  window.Paint();
  const int before = window.host.invalidations;
  for (int i = 1; i <= 3; ++i) {
    Push(stream, 4 * i, 4 * i);
    CHECK(Pictures(window.Paint()).empty());
  }
  CHECK(window.host.invalidations == before + 1);
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 1000}});
  const std::vector<Picture> pictures = Pictures(window.Paint());
  REQUIRE(pictures.size() == 1);
  CHECK(pictures.front().bitmap->size() == PixelSize{12, 12});
  // In view, each frame is asked for again.
  const int seen = window.host.invalidations;
  Push(stream, 4, 4);
  CHECK(window.host.invalidations == seen + 1);
}

TEST_CASE("frames are halved for the largest video that shows them") {
  const VideoStream stream = TestStream();
  const Signal<bool> large(false);
  TestWindow window(Column(
    {.align = Align::kStart}, Video(stream, {.size = Size{.width = 40, .height = 20}}),
    If(large, [stream] { return Video(stream, {.size = Size{.width = 100, .height = 50}}); })));
  const auto shown = [&] {
    Push(stream, 160, 80);
    return Pictures(window.Paint()).at(0);
  };
  // Not known before the first paint of a frame.
  CHECK(shown().bitmap->size() == PixelSize{160, 80});
  const Picture small = shown();
  CHECK(small.bitmap->size() == PixelSize{40, 20});
  CHECK(small.rect == Rect{.width = 40, .height = 20});
  // At twice the scale it covers twice the pixels.
  Push(stream, 160, 80);
  window.Paint(200, 100, 2);
  Push(stream, 160, 80);
  CHECK(Pictures(window.Paint(200, 100, 2)).at(0).bitmap->size() == PixelSize{80, 40});
  large.set(true);
  shown();
  CHECK(shown().bitmap->size() == PixelSize{160, 80});
  large.set(false);
  window.Paint();
  CHECK(shown().bitmap->size() == PixelSize{40, 20});
}

TEST_CASE("a reduced frame has the place of a whole one") {
  const VideoStream stream = TestStream();
  TestWindow window(
    Row({.align = Align::kStart}, Video(stream, {.size = Size{.width = 30, .height = 30}})));
  Push(stream, 241, 121);
  const Picture whole = Pictures(window.Paint()).at(0);
  Push(stream, 241, 121);
  const Picture reduced = Pictures(window.Paint()).at(0);
  CHECK(reduced.bitmap->size() == PixelSize{31, 16});
  CHECK(reduced.rect == whole.rect);
}

TEST_CASE("a new frame replaces the one shown") {
  const VideoStream stream = TestStream();
  TestWindow window(Row({.align = Align::kStart}, Video(stream, {.size = Size{20, 20}})));
  REQUIRE(
    stream.PushFrame(Solid(20, 20, {1, 1, 1, 255}), 20, 20, 80, VideoFormat::kRgba8).has_value());
  const std::shared_ptr<const Bitmap> first = Pictures(window.Paint()).front().bitmap;
  REQUIRE(
    stream.PushFrame(Solid(20, 20, {2, 2, 2, 255}), 20, 20, 80, VideoFormat::kRgba8).has_value());
  const std::shared_ptr<const Bitmap> second = Pictures(window.Paint()).front().bitmap;
  CHECK(first != second);
  CHECK(Pixels(Pictures(window.Paint()).front()).front() == 2);
}

// The place of a video, by its background, in a window of 200 by 100 or as given.
Rect PlaceOf(TestWindow& window, float width = 200, float height = 100) {
  const std::vector<Rect> places = Filled(window.Paint(width, height), kRed);
  REQUIRE(places.size() == 1);
  return places.front();
}

constexpr Color kCaption{0, 0, 1, 1};

// A video that shows its place, with a caption at its bottom, in the middle of the first of two
// cells beside each other above another row.
struct Tile {
  explicit Tile(float ratio)
      : window(Column(
          {},
          Grow(Row({},
                   Grow(Box({.horizontal = Align::kCenter, .vertical = Align::kCenter},
                            Clickable({.on_click = [this] { ++clicks; }},
                                      Stack({.vertical = Align::kEnd},
                                            Video(TestStream(), {.background = ThemedColor(kRed),
                                                                 .aspect_ratio = ratio}),
                                            Box({.fill = kCaption, .height = 10}, Row({})))))),
                   Grow(Row({})))),
          Grow(Row({})))) {}

  bool Hits(float x, float y) {
    const int before = clicks;
    ClickAt(window, x, y);
    return clicks > before;
  }

  int clicks = 0;
  TestWindow window;
};

TEST_CASE("a tile with an aspect ratio is as large as the picture, in the middle of its cell") {
  Tile tile(2);
  SUBCASE("in a cell that is too high") {
    // Of 100 by 150.
    CHECK(PlaceOf(tile.window, 200, 300) == Rect{0, 50, 100, 50});
    CHECK(Filled(tile.window.Paint(200, 300), kCaption) == std::vector{Rect{0, 90, 100, 10}});
    CHECK(tile.Hits(1, 51));
    CHECK(tile.Hits(99, 99));
    CHECK_FALSE(tile.Hits(50, 49));
    CHECK_FALSE(tile.Hits(50, 101));
  }
  SUBCASE("in a cell that is too wide") {
    // Of 200 by 50.
    CHECK(PlaceOf(tile.window, 400, 100) == Rect{50, 0, 100, 50});
    CHECK(Filled(tile.window.Paint(400, 100), kCaption) == std::vector{Rect{50, 40, 100, 10}});
    CHECK(tile.Hits(51, 1));
    CHECK(tile.Hits(149, 49));
    CHECK_FALSE(tile.Hits(49, 25));
    CHECK_FALSE(tile.Hits(151, 25));
  }
  SUBCASE("in a cell of its shape") {
    CHECK(PlaceOf(tile.window, 200, 100) == Rect{0, 0, 100, 50});
  }
}

TEST_CASE("captions at both sides of a picture leave the tile as large as that") {
  Probed left(30, 10);
  Probed right(10, 10);
  TestWindow window(
    Box({.horizontal = Align::kCenter, .vertical = Align::kCenter},
        Stack({.vertical = Align::kEnd},
              Video(TestStream(), {.background = ThemedColor(kRed), .aspect_ratio = 1}),
              Row({}, std::move(left.element)),
              Row({.justify = Justify::kEnd}, std::move(right.element)))));
  CHECK(PlaceOf(window) == Rect{50, 0, 100, 100});
  CHECK(left.probe->bounds() == Rect{50, 90, 30, 10});
  CHECK(right.probe->bounds() == Rect{140, 90, 10, 10});
}

TEST_CASE("a video with an aspect ratio needs only one side") {
  const auto place = [](VideoOptions options, bool in_column = true) {
    options.background = ThemedColor(kRed);
    Element video = Video(TestStream(), std::move(options));
    TestWindow window(in_column ? Column({.align = Align::kStart}, std::move(video))
                                : Row({.align = Align::kStart}, std::move(video)));
    return PlaceOf(window);
  };
  // A Column does not limit the height.
  CHECK(place({.aspect_ratio = 4}) == Rect{0, 0, 200, 50});
  CHECK(place({.aspect_ratio = 0.5F}) == Rect{0, 0, 200, 400});
  CHECK(place({.aspect_ratio = 0.5F}, false) == Rect{0, 0, 50, 100});
  CHECK(place({.width = 80, .aspect_ratio = 2}) == Rect{0, 0, 80, 40});
  CHECK(place({.height = 40, .aspect_ratio = 2}) == Rect{0, 0, 80, 40});
  // Within the room.
  CHECK(place({.width = 300, .aspect_ratio = 4}) == Rect{0, 0, 200, 50});
  CHECK(place({.height = 300, .aspect_ratio = 0.5F}, false) == Rect{0, 0, 50, 100});
  CHECK(place({.width = 80, .aspect_ratio = 0.5F}, false) == Rect{0, 0, 50, 100});
  CHECK(place({.height = 90, .aspect_ratio = 4}) == Rect{0, 0, 200, 50});
  // Without a choice it does nothing.
  CHECK(place({.width = 80, .height = 70, .aspect_ratio = 2}) == Rect{0, 0, 80, 70});
  CHECK(place({.size = Size{80, 70}, .aspect_ratio = 2}) == Rect{0, 0, 80, 70});
}

TEST_CASE("a video with an aspect ratio keeps it in a Row that is short of room") {
  TestWindow window(Row({.align = Align::kStart}, Box({.width = 140}, Text("")),
                        Video(TestStream(), {.background = ThemedColor(kRed), .aspect_ratio = 2})));
  CHECK(PlaceOf(window) == Rect{140, 0, 60, 30});
}

TEST_CASE("an aspect ratio that is none is as without one") {
  for (const float ratio : {0.0F, -2.0F, std::numeric_limits<float>::quiet_NaN(),
                            std::numeric_limits<float>::infinity()}) {
    CAPTURE(ratio);
    TestWindow window(
      Row({}, Video(TestStream(), {.background = ThemedColor(kRed), .aspect_ratio = ratio})));
    CHECK(PlaceOf(window) == Rect{0, 0, 200, 100});
  }
  // One that divides to an endless height is as without a limit.
  for (const float ratio : {1e-40F, 1e38F}) {
    CAPTURE(ratio);
    Probed below(10, 10);
    TestWindow window(
      Column({}, Video(TestStream(), {.aspect_ratio = ratio}), std::move(below.element)));
    window.Paint();
    CHECK(below.probe->bounds().y < 1);
  }
}

TEST_CASE("a frame does not lay out a video with an aspect ratio") {
  const VideoStream stream = TestStream();
  Probed below(10, 10);
  TestWindow window(
    Column({.align = Align::kStart}, Video(stream, {.aspect_ratio = 4}), std::move(below.element)));
  window.Paint();
  CHECK(below.probe->bounds().y == 50);
  const int arranges = below.probe->arranges();
  Push(stream, 8, 8);
  // Of another shape, it is placed as `fit` says.
  CHECK(Pictures(window.Paint()).at(0).rect == Rect{75, 0, 50, 50});
  CHECK(below.probe->arranges() == arranges);
}

}  // namespace
}  // namespace mimikit
