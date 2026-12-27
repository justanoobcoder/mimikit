#include "mimikit/image.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>
#include <png.h>

#include "core/pixel_size.hpp"
#include "image/image_state.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "scene/bitmap.hpp"
#include "scene/frame.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using std::chrono_literals::operator""ms;

// 40 by 20.
constexpr std::string_view kWide =
  R"(<svg xmlns="http://www.w3.org/2000/svg" width="40" height="20"><path d="M0 0H20V20H0Z"/></svg>)";

ImageSource Wide() { return ImageSource::Bytes(kWide); }

// Without its last `missing` bytes it has a size, but cannot be decoded.
ImageSource Png(uint32_t width, uint32_t height, size_t missing = 0) {
  png_image image{};
  image.version = PNG_IMAGE_VERSION;
  image.width = width;
  image.height = height;
  image.format = PNG_FORMAT_RGBA;
  const std::vector<uint8_t> pixels(size_t{width} * height * 4, 200);
  png_alloc_size_t size = 0;
  REQUIRE(png_image_write_to_memory(&image, nullptr, &size, 0, pixels.data(), 0, nullptr) != 0);
  std::vector<std::byte> png(size);
  REQUIRE(png_image_write_to_memory(&image, png.data(), &size, 0, pixels.data(), 0, nullptr) != 0);
  png.resize(size - missing);
  return ImageSource::Bytes(std::move(png));
}

std::vector<Picture> Pictures(const Frame& frame) {
  std::vector<Picture> pictures;
  for (const FrameItem& item : frame.items) {
    if (const auto* picture = std::get_if<Picture>(&item)) {
      pictures.push_back(*picture);
    }
  }
  return pictures;
}

// Paints, runs the jobs and paints again until no job is left, and returns the last frame.
Frame Settle(TestWindow& window, float width = 200, float height = 100, float scale = 1) {
  Frame frame = window.Paint(width, height, scale);
  while (window.host.RunJobs() > 0) {
    frame = window.Paint(width, height, scale);
  }
  return frame;
}

// The one picture of a settled window.
Picture Shown(TestWindow& window, float width = 200, float height = 100, float scale = 1) {
  const std::vector<Picture> pictures = Pictures(Settle(window, width, height, scale));
  REQUIRE(pictures.size() == 1);
  return pictures.front();
}

// A Row keeps the widget at the width it wants.
Element InRow(Element element) { return Row({.align = Align::kStart}, std::move(element)); }

TEST_CASE("an image is decoded once it is painted, and then asks for no more frames") {
  ImageOptions options{.size = Size{.width = 40, .height = 20}};
  SUBCASE("with a size") {}
  SUBCASE("with both sides") { options = {.width = 40, .height = 20}; }
  TestWindow window(InRow(Image(Wide(), std::move(options))));
  CHECK(window.host.jobs.empty());
  CHECK(Pictures(window.Paint()).empty());
  CHECK(window.host.jobs.size() == 1);
  window.Paint();
  CHECK(window.host.jobs.size() == 1);

  const int invalidations = window.host.invalidations;
  window.host.RunJobs();
  CHECK(window.host.invalidations == invalidations + 1);
  const std::vector<Picture> pictures = Pictures(window.Paint());
  REQUIRE(pictures.size() == 1);
  CHECK(pictures.front().rect == Rect{.width = 40, .height = 20});
  CHECK(pictures.front().bitmap->size() == PixelSize{40, 20});
  window.Paint();
  CHECK(window.host.invalidations == invalidations + 1);
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.empty());
}

TEST_CASE("an image with a size takes it before and after it arrives") {
  Probed below(10, 10);
  TestWindow window(Column({.align = Align::kStart},
                           Image(Wide(), {.size = Size{.width = 60, .height = 60}}),
                           std::move(below.element)));
  window.Paint();
  CHECK(below.probe->bounds().y == 60);
  const int arranges = below.probe->arranges();
  // In the middle of the size, in the shape of the image.
  CHECK(Shown(window).rect == Rect{.y = 15, .width = 60, .height = 30});
  CHECK(below.probe->arranges() == arranges);
}

TEST_CASE("an image without a size takes that of the image, and keeps its shape when narrower") {
  Probed below(10, 10);
  TestWindow window(Column({.align = Align::kStart}, Image(Wide()), std::move(below.element)));
  window.Paint();
  CHECK(below.probe->bounds().y == 0);
  Settle(window);
  CHECK(below.probe->bounds().y == 20);
  CHECK(Shown(window).rect == Rect{.width = 40, .height = 20});

  Shown(window, 30);
  CHECK(below.probe->bounds().y == 15);
}

TEST_CASE("an image without a size is found under an If, in a Scroll that is scrolled") {
  TestWindow window(Scroll(Column({}, Probed(10, 300).element,
                                  If(true, [] { return Image(Wide()); }), Probed(10, 10).element)));
  window.Paint();
  CHECK(window.host.jobs.empty());
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 1000}});
  CHECK(Pictures(Settle(window)).size() == 1);
}

TEST_CASE("an image out of view decodes nothing") {
  TestWindow window(Scroll(
    Column({}, Probed(10, 300).element, Image(Wide(), {.size = Size{.width = 40, .height = 20}}))));
  window.Paint();
  CHECK(window.host.jobs.empty());
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 1000}});
  window.Paint();
  CHECK(window.host.jobs.size() == 1);
}

TEST_CASE("contain, cover and fill put the picture into the bounds") {
  const Size square{.width = 40, .height = 40};
  SUBCASE("contain") {
    TestWindow window(InRow(Image(Wide(), {.size = square})));
    const Picture picture = Shown(window);
    CHECK(picture.rect == Rect{.y = 10, .width = 40, .height = 20});
    CHECK(picture.bitmap->size() == PixelSize{40, 20});
  }
  SUBCASE("cover") {
    TestWindow window(InRow(Image(Wide(), {.size = square, .fit = Fit::kCover})));
    const Frame frame = Settle(window);
    const Picture picture = Pictures(frame).at(0);
    CHECK(picture.rect == Rect{.x = -20, .width = 80, .height = 40});
    CHECK(picture.bitmap->size() == PixelSize{80, 40});
    const auto& clip = std::get<SetClip>(frame.items.at(0));
    CHECK(clip.rect == Rect{.width = 40, .height = 40});
  }
  SUBCASE("fill") {
    TestWindow window(InRow(Image(Wide(), {.size = square, .fit = Fit::kFill})));
    const Picture picture = Shown(window);
    CHECK(picture.rect == Rect{.width = 40, .height = 40});
    CHECK(picture.bitmap->size() == PixelSize{80, 40});
  }
}

TEST_CASE("a picture with another shape than its bounds goes where the options say") {
  const auto x = [](Fit fit, Align horizontal) {
    const Size low{.width = 100, .height = fit == Fit::kCover ? 100.0F : 20.0F};
    TestWindow window(InRow(Image(Wide(), {.size = low, .fit = fit, .horizontal = horizontal})));
    return Shown(window).rect.x;
  };
  CHECK(x(Fit::kContain, Align::kStart) == 0);
  CHECK(x(Fit::kContain, Align::kCenter) == 30);
  CHECK(x(Fit::kContain, Align::kEnd) == 60);
  CHECK(x(Fit::kCover, Align::kStart) == 0);
  CHECK(x(Fit::kCover, Align::kCenter) == -50);
  CHECK(x(Fit::kCover, Align::kEnd) == -100);
  TestWindow window(
    InRow(Image(Wide(), {.size = Size{.width = 40, .height = 60}, .vertical = Align::kEnd})));
  CHECK(Shown(window).rect == Rect{0, 40, 40, 20});
}

TEST_CASE("a picture at its own size is not made to fit") {
  const auto place = [](Size size, Align align, float zoom = 1, float scale = 1) {
    TestWindow window(InRow(Image(
      Png(40, 20),
      {.size = size, .fit = Fit::kOwnSize, .zoom = zoom, .horizontal = align, .vertical = align})));
    return Shown(window, 200, 100, scale);
  };
  const Size large{.width = 100, .height = 60};
  CHECK(place(large, Align::kStart).rect == Rect{.x = 0, .y = 0, .width = 40, .height = 20});
  CHECK(place(large, Align::kCenter).rect == Rect{.x = 30, .y = 20, .width = 40, .height = 20});
  CHECK(place(large, Align::kEnd).rect == Rect{.x = 60, .y = 40, .width = 40, .height = 20});
  CHECK(place(large, Align::kStart, 1.5F).rect == Rect{.x = 0, .y = 0, .width = 60, .height = 30});
  // It reaches past the bounds on both sides, and is not reduced to them.
  const Picture cut = place({.width = 10, .height = 8}, Align::kCenter);
  CHECK(cut.rect == Rect{.x = -15, .y = -6, .width = 40, .height = 20});
  CHECK(cut.bitmap->size() == PixelSize{.width = 40, .height = 20});
  // At another scale of the window it has the same place, and an SVG the pixels of that.
  const auto wide = [](float scale) {
    TestWindow window(InRow(
      Image(Wide(), {.size = Size{.width = 100, .height = 60}, .fit = Fit::kOwnSize, .zoom = 2})));
    return Shown(window, 200, 100, scale);
  };
  CHECK(wide(1.5F).bitmap->size() == PixelSize{.width = 120, .height = 60});
  CHECK(place(large, Align::kStart, 1, 1.5F).rect.width == 40);
  // On whole pixels, so that it stays sharp.
  CHECK(place({.width = 41, .height = 21}, Align::kCenter).rect.width == 40);
  const Rect odd = place({.width = 41, .height = 21}, Align::kCenter).rect;
  CHECK(odd.x == std::round(odd.x));
  CHECK(odd.y == std::round(odd.y));
}

TEST_CASE("a huge picture at its own size in a small place is not decoded whole") {
  const std::string_view huge =
    R"(<svg xmlns="http://www.w3.org/2000/svg" width="8000" height="8000"><path d="M0 0H9V9H0Z"/></svg>)";
  TestWindow window(InRow(Image(
    ImageSource::Bytes(huge),
    {.size = Size{.width = 20, .height = 20}, .fit = Fit::kOwnSize, .horizontal = Align::kStart})));
  const Picture picture = Shown(window);
  CHECK(picture.rect.width == 8000);
  const PixelSize size = picture.bitmap->size();
  CHECK(uint64_t{size.width} * size.height <= uint64_t{8} * 1024 * 1024);
  CHECK(size.width > 2000);
}

TEST_CASE("a picture at its own size without a zoom shows nothing") {
  TestWindow window(InRow(
    Image(Wide(), {.size = Size{.width = 20, .height = 20}, .fit = Fit::kOwnSize, .zoom = 0})));
  for (const Picture& picture : Pictures(Settle(window))) {
    CHECK(picture.rect.width == 0);
  }
}

TEST_CASE("an image with a width or a height keeps its shape, also in a narrow place") {
  const auto shown = [](ImageOptions options, float width) {
    Probed below(5, 5);
    const Probe* after = below.probe;
    TestWindow window(Column({.align = Align::kStart}, Image(Wide(), std::move(options)),
                             std::move(below.element)));
    Settle(window, width);
    const Rect rect = Shown(window, width).rect;
    return std::pair(
      Rect{std::round(rect.x), std::round(rect.y), std::round(rect.width), std::round(rect.height)},
      std::round(after->bounds().y));
  };
  CHECK(shown({.width = 100}, 200) == std::pair(Rect{0, 0, 100, 50}, 50.0F));
  CHECK(shown({.height = 40}, 200) == std::pair(Rect{0, 0, 80, 40}, 40.0F));
  CHECK(shown({.width = 100}, 60) == std::pair(Rect{0, 0, 60, 30}, 30.0F));
  // Both sides shrink alike, and the picture keeps its shape in them.
  CHECK(shown({.width = 100, .height = 100}, 50) == std::pair(Rect{0, 13, 50, 25}, 50.0F));
}

TEST_CASE("the room of an image with a width and a height is there before it arrives") {
  Probed below(5, 5);
  const Probe* after = below.probe;
  TestWindow window(Column({}, Image(Wide(), {.width = 100, .height = 30}),
                           Image(Wide(), {.width = 100}), std::move(below.element)));
  window.Paint();
  CHECK(after->bounds().y == 30);
  Settle(window);
  CHECK(after->bounds().y == 80);
}

TEST_CASE("a failed image with a width has the room for its alt text") {
  Probed below(5, 5);
  const Probe* after = below.probe;
  Probed beside(5, 5);
  const Probe* right = beside.probe;
  TestWindow window(
    Column({},
           Row({}, Image(ImageSource::Bytes("no image"), {.width = 90, .alt = "A lake"}),
               std::move(beside.element)),
           std::move(below.element)));
  Settle(window);
  CHECK(right->bounds().x == 90);
  CHECK(after->bounds().y == LineHeight());
}

TEST_CASE("an image of no size lies behind the others of a stack") {
  Probed text(120, 40);
  Probed below(5, 5);
  const Probe* after = below.probe;
  TestWindow window(Column(
    {}, Stack({}, Image(Wide(), {.size = Size{}, .fit = Fit::kCover}), std::move(text.element)),
    std::move(below.element)));
  const Picture picture = Shown(window);
  CHECK(picture.rect == Rect{0, -30, 200, 100});
  CHECK(after->bounds().y == 40);
}

TEST_CASE("the corners are those of what is seen of the picture") {
  const Size square{.width = 40, .height = 40};
  SUBCASE("contain") {
    TestWindow window(InRow(Image(Wide(), {.size = square, .radius = 8})));
    CHECK(Shown(window).clip.rect == Rect{.y = 10, .width = 40, .height = 20});
    CHECK(Shown(window).clip.radius == 8);
  }
  SUBCASE("cover") {
    TestWindow window(InRow(Image(Wide(), {.size = square, .fit = Fit::kCover, .radius = 8})));
    CHECK(Shown(window).clip.rect == Rect{.width = 40, .height = 40});
  }
  SUBCASE("none without a radius") {
    TestWindow window(InRow(Image(Wide(), {.size = square})));
    CHECK(Shown(window).clip.radius == 0);
  }
}

TEST_CASE("the corners scroll with the picture, on whole pixels") {
  TestWindow window(Scroll(Column(
    {.align = Align::kStart}, Probed(10, 30).element,
    Image(Wide(), {.size = Size{.width = 41, .height = 41}, .fit = Fit::kCover, .radius = 8}),
    Probed(10, 300).element)));
  Settle(window, 200, 100, 1.25F);
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 35}});
  const Picture picture = Shown(window, 200, 100, 1.25F);
  // 30 and 71 are 37.5 and 88.75 pixels, and the scroll 43.75, each on its own.
  CHECK(picture.clip.rect.y * 1.25F == doctest::Approx(38 - 44));
  CHECK(picture.clip.rect.height * 1.25F == doctest::Approx(89 - 38));
  CHECK(picture.clip.rect.width * 1.25F == doctest::Approx(51));
  CHECK(picture.clip.radius == 8);
}

TEST_CASE("a PNG is reduced to what is shown of it") {
  TestWindow window(InRow(Image(Png(400, 200), {.size = Size{.width = 100, .height = 100}})));
  CHECK(Shown(window).bitmap->size() == PixelSize{100, 50});
}

TEST_CASE("one source at one size is decoded once for all that show it") {
  const ImageSource source = Wide();
  TestWindow window(Column({.align = Align::kStart},
                           Image(source, {.size = Size{.width = 40, .height = 20}}),
                           Image(source, {.size = Size{.width = 40, .height = 20}})));
  window.Paint();
  CHECK(window.host.jobs.size() == 1);
  const std::vector<Picture> pictures = Pictures(Settle(window));
  REQUIRE(pictures.size() == 2);
  CHECK(pictures[0].bitmap == pictures[1].bitmap);
}

TEST_CASE("a new size is asked for once it is still, with the old picture stretched") {
  TestWindow window(Column({}, Image(Wide(), {.fit = Fit::kFill})));
  Settle(window, 40);
  const std::shared_ptr<const Bitmap> first = Shown(window, 40).bitmap;

  for (const float wider : {50.0F, 60.0F}) {
    const std::vector<Picture> pictures = Pictures(window.Paint(wider));
    CHECK(pictures.at(0).bitmap == first);
    CHECK(pictures.at(0).rect.width == wider);
    CHECK(window.host.jobs.empty());
    window.host.now += 100ms;
  }
  // One timer at a time: the next is asked for once the first is due.
  REQUIRE(window.host.wakeups.size() == 1);
  window.Paint(60);
  REQUIRE(window.host.wakeups.size() == 2);
  CHECK(window.host.jobs.empty());
  window.host.now = window.host.wakeups.back();
  window.Paint(60);
  CHECK(window.host.jobs.size() == 1);
}

TEST_CASE("a new scale is followed") {
  TestWindow window(InRow(Image(Wide())));
  Shown(window);
  window.Paint(200, 100, 2);
  CHECK(window.host.jobs.empty());
  window.host.now += 150ms;
  CHECK(Shown(window, 200, 100, 2).bitmap->size() == PixelSize{80, 40});
}

TEST_CASE("another source replaces the picture at once") {
  const Signal<ImageSource> source(Wide());
  TestWindow window(InRow(Image(source, {.size = Size{.width = 40, .height = 20}})));
  Shown(window);
  source.set(Png(8, 4));
  CHECK(Pictures(window.Paint()).empty());
  CHECK(window.host.jobs.size() == 1);
  CHECK(Shown(window).bitmap->size() == PixelSize{8, 4});

  source.set(ImageSource());
  CHECK(Pictures(window.Paint()).empty());
  CHECK(window.host.jobs.empty());
}

TEST_CASE("a source that changes while it is decoded shows only the new one") {
  const Signal<ImageSource> source(Wide());
  TestWindow window(InRow(Image(source, {.size = Size{.width = 40, .height = 20}})));
  window.Paint();
  source.set(Png(8, 4));
  CHECK(window.host.RunJobs() == 1);
  CHECK(Pictures(window.Paint()).empty());
  CHECK(Shown(window).bitmap->size() == PixelSize{8, 4});
}

TEST_CASE("a function that makes a source is not called again for each decode") {
  const Signal<int> side(4);
  TestWindow window(InRow(Image([side] { return Png(side.get(), side.get()); })));
  CHECK(Shown(window).bitmap->size() == PixelSize{4, 4});
  CHECK(window.host.jobs.empty());
  side.set(8);
  CHECK(Shown(window).bitmap->size() == PixelSize{8, 8});
}

TEST_CASE("an image may go while its job runs") {
  const Signal<bool> shown(true);
  const ImageSource source = Wide();
  auto window =
    std::make_unique<TestWindow>(Column({}, If(shown, [source] { return Image(source); })));
  window->Paint();
  SUBCASE("the widget") {
    shown.set(false);
    CHECK(window->host.RunJobs() == 1);
    CHECK(Pictures(window->Paint()).empty());
  }
  SUBCASE("the window") {
    std::vector<std::unique_ptr<detail::Job>> jobs = std::move(window->host.jobs);
    window.reset();
    jobs.at(0)->Run();
    const Batch batch;
    jobs.at(0)->Finish();
  }
}

TEST_CASE("a failed image shows its alt text, cut to the width") {
  const std::string alt = "A picture of a lake in the morning";
  TestWindow window(InRow(
    Image(ImageSource::Bytes("broken"), {.size = Size{.width = 80, .height = 40}, .alt = alt})));
  const Frame frame = Settle(window);
  CHECK(Pictures(frame).empty());
  const std::vector<GlyphRun> runs = Runs(frame);
  REQUIRE_FALSE(runs.empty());
  CHECK(runs.front().color == kLightTheme.placeholder);
  CHECK(runs.back().origin.x + runs.back().glyphs.back().position.x < 80);
  CHECK(window.host.errors.empty());
  CHECK(window.host.jobs.empty());
}

TEST_CASE("an image without a size whose pixels are broken is as large as its alt text") {
  Probed below(10, 10);
  TestWindow window(Column({.align = Align::kStart}, Image(Png(100, 400, 40), {.alt = "Lake"}),
                           std::move(below.element)));
  const Frame frame = Settle(window);
  CHECK(Pictures(frame).empty());
  CHECK_FALSE(Runs(frame).empty());
  CHECK(below.probe->bounds().y == TextSize("Lake").height);
}

TEST_CASE("a failed image without a size is as large as its alt text, or nothing") {
  Probed below(10, 10);
  const Signal<std::string> alt("");
  TestWindow window(Column({.align = Align::kStart},
                           Image(ImageSource::File("/nonexistent"), {.alt = alt}),
                           std::move(below.element)));
  CHECK(Runs(Settle(window)).empty());
  CHECK(below.probe->bounds().y == 0);
  alt.set("Lake");
  CHECK_FALSE(Runs(window.Paint()).empty());
  CHECK(below.probe->bounds().y == TextSize("Lake").height);
}

TEST_CASE("images shrink in a row, down to nothing") {
  Probed beside(100, 10);
  TestWindow window(Row({.align = Align::kStart}, Image(Wide()), std::move(beside.element)));
  Shown(window);
  CHECK(Shown(window, 120).rect == Rect{.width = 20, .height = 10});
  window.Paint(90);
  CHECK(beside.probe->bounds().x == 0);
}

TEST_CASE("an icon is a mask of its square in the color of the text") {
  TestWindow window(InRow(Icon(Wide())));
  const Picture picture = Shown(window);
  CHECK(picture.bitmap->format() == BitmapFormat::kMask);
  CHECK(picture.bitmap->size() == PixelSize{16, 8});
  CHECK(picture.rect == Rect{.y = 4, .width = 16, .height = 8});
  CHECK(picture.color == kLightTheme.text);
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.empty());

  window.root.set_theme(kDarkTheme);
  CHECK(Shown(window).color == kDarkTheme.text);
}

TEST_CASE(
  "an image without a size is measured first, and decoded once in the size it is shown at") {
  const ImageSource source = Png(800, 400);
  TestWindow window(Column({.align = Align::kStart}, Image(source)));
  window.Paint();
  CHECK(window.host.RunJobs() == 1);
  CHECK(source.state()->natural_size() == PixelSize{800, 400});
  CHECK(Pictures(window.Paint()).empty());
  CHECK(window.host.RunJobs() == 1);
  const std::vector<Picture> pictures = Pictures(window.Paint());
  REQUIRE(pictures.size() == 1);
  CHECK(pictures.front().bitmap->size() == PixelSize{200, 100});
  CHECK(window.host.jobs.empty());
}

TEST_CASE("of images without a size in a Scroll only those in view are decoded") {
  const std::vector<int> ids{0, 1, 2, 3, 4, 5};
  TestWindow window(
    Scroll(Column({}, For(
                        ids, [](int id) { return id; },
                        [](const Signal<int>& /*id*/) { return Image(Png(400, 200)); }))));
  window.Paint();
  CHECK(window.host.RunJobs() == 6);
  window.Paint();
  // Each is 200 by 100, as high as the window.
  CHECK(window.host.jobs.size() == 1);
}

TEST_CASE("images that are gone before their turn are not decoded") {
  const Signal<bool> shown(true);
  const ImageSource source = ImageSource::Bytes("broken");
  TestWindow window(Column({}, If(shown, [source] { return Image(source); })));
  window.Paint();
  shown.set(false);
  window.Paint();
  CHECK(window.host.RunJobs() == 1);
  CHECK_FALSE(source.state()->failed());
}

TEST_CASE("an icon is decoded in the physical pixels it covers, and placed on whole ones") {
  TestWindow window(Row({.padding = 1, .align = Align::kStart}, Icon(Wide(), {.size = 20})));
  const Picture picture = Shown(window, 200, 100, 1.25F);
  CHECK(picture.bitmap->size() == PixelSize{25, 13});
  // The square starts at pixel 1, and 6 pixels are above the picture.
  CHECK(picture.rect.x == doctest::Approx(1 / 1.25F));
  CHECK(picture.rect.y == doctest::Approx(7 / 1.25F));
  CHECK(picture.rect.width == doctest::Approx(25 / 1.25F));
  CHECK(picture.rect.height == doctest::Approx(13 / 1.25F));

  // Another scale is asked for at once.
  window.Paint(200, 100, 2);
  CHECK(window.host.jobs.size() == 1);
  CHECK(Shown(window, 200, 100, 2).bitmap->size() == PixelSize{40, 20});
}

TEST_CASE("an icon takes the color of the app and follows it") {
  const Signal<Color> color(kRed);
  TestWindow window(InRow(Icon(Wide(), {.color = color})));
  CHECK(Shown(window).color == kRed);
  color.set(Color{.blue = 1});
  CHECK(Shown(window).color == Color{.blue = 1});
}

TEST_CASE("a PNG icon is stretched to its square") {
  TestWindow window(InRow(Icon(Png(40, 40))));
  const Picture picture = Shown(window);
  CHECK(picture.bitmap->size() == PixelSize{20, 20});
  CHECK(picture.rect == Rect{.width = 16, .height = 16});
}

TEST_CASE("icons of one source share their mask, and a new source replaces it") {
  const Signal<ImageSource> source(Wide());
  TestWindow window(Row({.align = Align::kStart}, Icon(source), Icon(source)));
  window.Paint();
  CHECK(window.host.jobs.size() == 1);
  std::vector<Picture> pictures = Pictures(Settle(window));
  REQUIRE(pictures.size() == 2);
  CHECK(pictures[0].bitmap == pictures[1].bitmap);

  source.set(ImageSource::Bytes("broken"));
  CHECK(Pictures(window.Paint()).empty());
  CHECK(Pictures(Settle(window)).empty());
  CHECK(window.host.errors.empty());
}

TEST_CASE("an icon does not shrink, and is centred where it is stretched") {
  Probed beside(100, 10);
  TestWindow window(Column({}, Row({}, Icon(Wide()), std::move(beside.element)), Icon(Wide())));
  const std::vector<Picture> pictures = Pictures(Settle(window, 50));
  REQUIRE(pictures.size() == 2);
  CHECK(beside.probe->bounds().x == 16);
  CHECK(pictures[1].rect.x == 17);
}

TEST_CASE("a button shows its icon before the label, in the color of the label") {
  const Signal<bool> disabled(false);
  TestWindow window(InRow(Button({.label = "Save", .icon = Wide(), .disabled = disabled})));
  TestWindow plain(InRow(Button({.label = "Save"})));
  const float label = std::get<GlyphRun>(plain.Paint().items.back()).origin.x;
  const Frame frame = Settle(window);
  const std::vector<Picture> pictures = Pictures(frame);
  REQUIRE(pictures.size() == 1);
  CHECK(pictures.front().rect.x == style::kButtonPaddingX);
  CHECK(pictures.front().color == kLightTheme.text);
  bool found = false;
  for (const FrameItem& item : frame.items) {
    if (const auto* run = std::get_if<GlyphRun>(&item)) {
      CHECK(run->origin.x == label + style::kIconSize + style::kIconGap);
      found = true;
    }
  }
  CHECK(found);
  disabled.set(true);
  CHECK(Shown(window).color == kLightTheme.disabled_text);
}

TEST_CASE("the icon of a button follows the colors that the app gives the button") {
  TestWindow filled(InRow(Button({.icon = Wide(), .fill = Color{.red = 0.5F}})));
  CHECK(Shown(filled).color == Color{1, 1, 1});
  TestWindow colored(InRow(Button({.icon = Wide(), .color = kRed})));
  CHECK(Shown(colored).color == kRed);
}

TEST_CASE("a button without a label is as wide as its icon, and as high as one with a label") {
  Probed beside(10, 10);
  Probed below(10, 10);
  TestWindow window(
    Column({.align = Align::kStart},
           Row({.align = Align::kStart}, Button({.icon = Wide()}), std::move(beside.element)),
           std::move(below.element)));
  Shown(window);
  CHECK(beside.probe->bounds().x == style::kIconSize + (2 * style::kButtonPaddingX));
  CHECK(below.probe->bounds().y ==
        std::max(style::kIconSize, TextSize("Save").height) + (2 * style::kButtonPaddingY));
}

TEST_CASE("the icon of a button follows a signal, and has its room while there is none") {
  const Signal<ImageSource> source{ImageSource()};
  Probed beside(10, 10);
  TestWindow window(Row({.align = Align::kStart}, Button({.label = "Save", .icon = source}),
                        std::move(beside.element)));
  CHECK(Pictures(Settle(window)).empty());
  const float x = beside.probe->bounds().x;
  source.set(Wide());
  Shown(window);
  CHECK(beside.probe->bounds().x == x);
}

TEST_CASE("a menu button has its icon, label and arrow beside each other") {
  Probed icon(10, 10);
  Probed plain(10, 10);
  TestWindow with(Row({.align = Align::kStart}, MenuButton({.label = "File", .icon = Wide()}),
                      std::move(icon.element)));
  TestWindow without(
    Row({.align = Align::kStart}, MenuButton({.label = "File"}), std::move(plain.element)));
  Shown(with);
  without.Paint();
  CHECK(icon.probe->bounds().x == plain.probe->bounds().x + style::kIconSize + style::kIconGap);
}

TEST_CASE("the labels of a menu line up if one of its items has an icon") {
  const ImageSource source = Wide();
  TestWindow window(Column({.align = Align::kStart},
                           MenuButton({.label = "File", .items = [source] {
                                         return std::vector<MenuItem>{
                                           {.label = "Open"},
                                           {.label = "Open", .icon = source},
                                           {.label = "Open", .icon = source, .disabled = true}};
                                       }})));
  window.root.OnFocusChange(true);
  window.Paint();
  Press(window, 10, 10);
  Release(window, 10, 10);
  REQUIRE(window.host.popups.size() == 1);
  const Size size = window.host.popups.back().size;
  TestWindow popup(std::move(window.host.popups.back().content));
  popup.root.set_popup();
  const Frame frame = Settle(popup, size.width, size.height);

  std::vector<float> labels;
  for (const FrameItem& item : frame.items) {
    if (const auto* run = std::get_if<GlyphRun>(&item)) {
      labels.push_back(run->origin.x);
    }
  }
  REQUIRE(labels.size() == 3);
  CHECK(labels[0] == labels[1]);
  CHECK(labels[1] == labels[2]);
  const std::vector<Picture> pictures = Pictures(frame);
  REQUIRE(pictures.size() == 2);
  CHECK(pictures[0].color == kLightTheme.text);
  CHECK(pictures[1].color == kLightTheme.disabled_text);
  CHECK(pictures[0].bitmap == pictures[1].bitmap);
}

TEST_CASE("large images that are far out of view let go of their pixels, and get them back") {
  // 4 MiB each.
  constexpr int kCount = 40;
  constexpr float kSide = 1024;
  std::vector<Element> images;
  images.reserve(kCount);
  for (int i = 0; i < kCount; ++i) {
    images.push_back(Image(Png(1024, 1024), {.size = Size{.width = kSide, .height = kSide}}));
  }
  const ScrollHandle page;
  TestWindow window(Scroll(Column({}, std::move(images)), {.handle = page}));
  std::vector<std::weak_ptr<const Bitmap>> bitmaps;
  for (int i = 0; i < kCount; ++i) {
    page.ScrollTo({.y = kSide * static_cast<float>(i)});
    const std::vector<Picture> pictures = Pictures(Settle(window, kSide, kSide));
    REQUIRE(pictures.size() == 1);
    bitmaps.push_back(pictures.front().bitmap);
  }
  const auto held = [&bitmaps] {
    return std::ranges::count_if(bitmaps, [](const auto& bitmap) { return !bitmap.expired(); });
  };
  // The one in view, and the last ones before it.
  CHECK(held() == 17);
  CHECK(bitmaps.front().expired());
  CHECK_FALSE(bitmaps[kCount - 17].expired());

  // One that is still there needs no job.
  page.ScrollTo({.y = kSide * (kCount - 10)});
  CHECK(Pictures(window.Paint(kSide, kSide)).size() == 1);
  CHECK(window.host.jobs.empty());
  // Another one is decoded again, in the same place.
  page.ScrollTo({});
  CHECK(Pictures(window.Paint(kSide, kSide)).empty());
  CHECK(window.host.jobs.size() == 1);
  const std::vector<Picture> back = Pictures(Settle(window, kSide, kSide));
  REQUIRE(back.size() == 1);
  CHECK(back.front().rect == Rect{.width = kSide, .height = kSide});
  CHECK(held() == 16);
}

TEST_CASE("large images that arrive once they are out of view are let go of too") {
  constexpr int kCount = 40;
  constexpr float kSide = 1024;
  std::vector<ImageSource> sources;
  std::vector<Element> images;
  sources.reserve(kCount);
  images.reserve(kCount);
  for (int i = 0; i < kCount; ++i) {
    sources.push_back(Png(1024, 1024));
    images.push_back(Image(sources.back(), {.size = Size{.width = kSide, .height = kSide}}));
  }
  const ScrollHandle page;
  TestWindow window(Scroll(Column({}, std::move(images)), {.handle = page}));
  for (int i = 0; i < kCount; ++i) {
    page.ScrollTo({.y = kSide * static_cast<float>(i)});
    window.Paint(kSide, kSide);
  }
  CHECK(Pictures(Settle(window, kSide, kSide)).size() == 1);
  int held = 0;
  for (const ImageSource& source : sources) {
    const DecodeRequest request{.size = PixelSize{1024, 1024}};
    held += source.state()->Request(request, [](auto) {}).ticket ? 0 : 1;
  }
  CHECK(held == 17);
}

}  // namespace
}  // namespace mimikit
