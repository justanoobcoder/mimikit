// Image widgets that play animated images, with the clock and the jobs of TestHost.

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "core/pixel_size.hpp"
#include "gif_builder.hpp"
#include "image/animation_player.hpp"
#include "image/image_state.hpp"
#include "mimikit/image.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "scene/bitmap.hpp"
#include "scene/frame.hpp"
#include "ui_test.hpp"

namespace mimikit {
namespace {

using std::chrono_literals::operator""ms;

using Bytes = std::vector<std::byte>;

// A GIF of 4 by 4 pixels, whose frames have one color each: a letter of GifPixels, for so long in
// hundredths of a second.
Bytes MakeFrames(const std::string& colors, const std::vector<int>& delays, int loops = 0) {
  GifFile file{.width = 4, .height = 4};
  file.palette.assign(kGifColors.begin(), kGifColors.end());
  if (loops >= 0) {
    file.loops = loops;
  }
  for (size_t i = 0; i < colors.size(); ++i) {
    const auto index = static_cast<uint8_t>(std::string("rgbw").find(colors[i]));
    file.images.push_back(
      {.width = 4, .height = 4, .indices = std::vector<uint8_t>(16, index), .delay = delays.at(i)});
  }
  return MakeGif(file);
}

// Red for 100 ms, green for 200 ms, blue for 50 ms; `loops` as in the file, none if negative.
ImageSource Rgb(int loops = 0) { return ImageSource::Bytes(MakeFrames("rgb", {10, 20, 5}, loops)); }

Element Fixed(const Prop<ImageSource>& source, float side = 4) {
  return Row({.align = Align::kStart},
             Image(source, {.size = Size{.width = side, .height = side}}));
}

// The color of a bitmap of one color, as a letter of GifPixels.
char Color(const Bitmap& bitmap) {
  const std::span<const uint8_t> pixel = bitmap.pixels().first(4);
  for (const char letter : std::string("rgbw")) {
    if (std::ranges::equal(pixel, GifPixels(std::string(1, letter)))) {
      return letter;
    }
  }
  return '?';
}

// Paints, and returns the color of the one picture, or - without one.
char Paint(TestWindow& window) {
  const std::vector<Picture> pictures = Pictures(window.Paint());
  REQUIRE(pictures.size() <= 1);
  return pictures.empty() ? '-' : Color(*pictures.front().bitmap);
}

// Brings a window up to where the animation shows its first frame, and the second one is decoded.
void Start(TestWindow& window) {
  window.Paint();
  CHECK(window.host.RunJobs() == 1);  // The still.
  window.Paint();
  CHECK(window.host.RunJobs() == 1);  // The first frame.
  CHECK(Paint(window) == 'r');
  CHECK(window.host.RunJobs() == 1);  // The second one.
}

TEST_CASE("an animated image shows each frame for its duration") {
  TestWindow window(Fixed(Rgb()));
  const auto start = window.host.now;
  Start(window);
  REQUIRE(window.host.wakeups == std::vector{start + 100ms});

  // Nothing is asked for again until then, and no frame is waited for.
  window.host.now = start + 99ms;
  const int invalidations = window.host.invalidations;
  CHECK(Paint(window) == 'r');
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.size() == 1);
  CHECK(window.host.invalidations == invalidations);

  window.host.now = start + 100ms;
  CHECK(Paint(window) == 'g');
  CHECK(window.host.wakeups.back() == start + 300ms);
  // It arrives before it is due, so nothing is painted for it.
  CHECK(window.host.RunJobs() == 1);
  CHECK(window.host.invalidations == invalidations);

  // Painted late, but by less than a frame: the next one is not put off.
  window.host.now = start + 310ms;
  CHECK(Paint(window) == 'b');
  CHECK(window.host.wakeups.back() == start + 350ms);
  CHECK(window.host.RunJobs() == 1);
  window.host.now = start + 350ms;
  CHECK(Paint(window) == 'r');
  CHECK(window.host.wakeups.back() == start + 450ms);
  CHECK(window.host.wakeups.size() == 4);
}

TEST_CASE("an animation that was not painted goes on from where it was") {
  TestWindow window(Fixed(Rgb()));
  Start(window);
  window.host.now += 10'000ms;
  CHECK(Paint(window) == 'g');
  CHECK(window.host.wakeups.back() == window.host.now + 200ms);
  CHECK(window.host.RunJobs() == 1);
  CHECK(Paint(window) == 'g');
  CHECK(window.host.jobs.empty());
}

TEST_CASE("a frame that is late keeps the one before, and is painted when it arrives") {
  TestWindow window(Fixed(Rgb()));
  Start(window);
  window.host.now += 100ms;
  CHECK(Paint(window) == 'g');
  const size_t wakeups = window.host.wakeups.size();
  window.host.now += 500ms;
  CHECK(Paint(window) == 'g');
  CHECK(window.host.jobs.size() == 1);
  CHECK(window.host.wakeups.size() == wakeups);

  const int invalidations = window.host.invalidations;
  CHECK(window.host.RunJobs() == 1);
  CHECK(window.host.invalidations == invalidations + 1);
  CHECK(Paint(window) == 'b');
  CHECK(window.host.wakeups.back() == window.host.now + 50ms);
}

TEST_CASE("an animation that is over stays at its last frame and asks for nothing") {
  TestWindow window(Fixed(ImageSource::Bytes(MakeFrames("rg", {10, 10}, -1))));
  Start(window);
  window.host.now += 100ms;
  CHECK(Paint(window) == 'g');
  CHECK(window.host.RunJobs() == 1);  // Which finds the end.
  window.host.now += 100ms;
  const size_t wakeups = window.host.wakeups.size();
  const int invalidations = window.host.invalidations;
  for (int i = 0; i < 3; ++i) {
    CHECK(Paint(window) == 'g');
    window.host.now += 1000ms;
  }
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.size() == wakeups);
  CHECK(window.host.invalidations == invalidations);
}

TEST_CASE("decoding may fall behind an animation by a second, which quicker frames make up for") {
  detail::DecodeDebt debt;
  CHECK(debt.Add(1020ms, 20ms));
  CHECK(debt.Add(20ms, 20ms));
  CHECK(debt.Add(10ms, 510ms));
  CHECK(debt.Add(520ms, 20ms));
  CHECK_FALSE(debt.Add(21ms, 20ms));
}

TEST_CASE("quick frames save nothing up for slow ones") {
  detail::DecodeDebt debt;
  CHECK(debt.Add(0ms, 60'000ms));
  CHECK_FALSE(debt.Add(1021ms, 20ms));
}

TEST_CASE("an animation that decodes slower than it is shown stops at its last frame") {
  // One pixel after many megabytes of codes that only clear the table: 3 bits each, 100.
  std::vector<uint8_t> data;
  constexpr size_t kClears = size_t{16} << 20;
  data.reserve(kClears + 3);
  while (data.size() < kClears) {
    data.insert(data.end(), {0x24, 0x49, 0x92});
  }
  const std::vector<uint8_t> pixel = PackCodes({{0, 3}, {5, 3}});
  data.insert(data.end(), pixel.begin(), pixel.end());
  const GifImage image{.delay = 2, .data = std::pair{2, std::move(data)}};
  GifFile file{.images = {image, image}, .loops = 0};
  file.palette.assign(kGifColors.begin(), kGifColors.end());

  TestWindow window(Fixed(ImageSource::Bytes(MakeGif(file))));
  int frames = 0;
  window.Paint();
  constexpr int kMostFrames = 200;  // At 20 ms each: far more than it may fall behind in.
  while (frames < kMostFrames && window.host.RunJobs() > 0) {
    ++frames;
    window.host.now += 20ms;
    window.Paint();
  }
  CHECK(frames < kMostFrames);
  const size_t wakeups = window.host.wakeups.size();
  window.host.now += 1000ms;
  CHECK(Paint(window) == 'r');
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.size() == wakeups);
}

TEST_CASE("a first frame that is too slow to go on from is shown all the same") {
  int paints = 0;
  // Any frame is too slow for it.
  const auto player = std::make_shared<detail::AnimationPlayer>(
    std::make_shared<const Bytes>(MakeFrames("rg", {10, 10})), [&paints] { ++paints; },
    detail::DecodeDebt(std::chrono::nanoseconds(-1)));
  std::vector<std::unique_ptr<detail::Job>> jobs;
  const auto advance = [&](std::chrono::milliseconds at) {
    return player->Advance(
      detail::AnimationPlayer::TimePoint(at), {},
      [&](std::unique_ptr<detail::Job> job) { jobs.push_back(std::move(job)); });
  };
  CHECK(advance(0ms).bitmap == nullptr);
  REQUIRE(jobs.size() == 1);
  jobs[0]->Run();
  jobs[0]->Finish();
  CHECK(paints == 1);
  CHECK_FALSE(player->gave_up());
  const auto first = advance(10ms);
  REQUIRE(first.bitmap != nullptr);
  CHECK(Color(*first.bitmap) == 'r');
  const auto later = advance(1000ms);
  CHECK(later.bitmap == first.bitmap);
  CHECK_FALSE(later.wake.has_value());
  CHECK_FALSE(player->gave_up());
  CHECK(jobs.size() == 1);
}

TEST_CASE("the still image is released once the first frame is shown") {
  TestWindow window(Fixed(Rgb()));
  window.Paint();
  window.host.RunJobs();
  std::weak_ptr<const Bitmap> still = Pictures(window.Paint()).at(0).bitmap;
  CHECK_FALSE(still.expired());
  window.host.RunJobs();
  window.Paint();
  CHECK(still.expired());
}

TEST_CASE("an animated image without a size is measured, shown and played") {
  TestWindow window(Column({.align = Align::kStart}, Image(Rgb())));
  window.Paint();
  CHECK(window.host.RunJobs() == 1);  // The size.
  window.Paint();
  CHECK(window.host.RunJobs() == 1);  // The first frame, and no still image beside it.
  CHECK(Paint(window) == 'r');
  CHECK(window.host.RunJobs() == 1);
  window.host.now += 100ms;
  CHECK(Paint(window) == 'g');
}

TEST_CASE("a player without a first frame has the still image asked for") {
  const std::filesystem::path path =
    std::filesystem::temp_directory_path() / "mimikit_animated_image_test_replaced.gif";
  const auto write = [&path](const Bytes& data) {
    std::ofstream(path, std::ios::binary | std::ios::trunc)
      .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  };
  write(MakeFrames("rg", {10, 10}));
  // Without a size, the source is known to be animated before the first still image of it.
  TestWindow window(Column({.align = Align::kStart}, Image(ImageSource::File(path))));
  window.Paint();
  CHECK(window.host.RunJobs() == 1);  // The size.
  write(Bytes(10));
  CHECK(Paint(window) == '-');
  const int invalidations = window.host.invalidations;
  CHECK(window.host.RunJobs() == 1);  // The player's, which fails.
  CHECK(window.host.invalidations == invalidations + 1);
  write(MakeFrames("b", {10}));
  CHECK(Paint(window) == '-');
  CHECK(window.host.RunJobs() == 1);  // Now the still image.
  CHECK(Paint(window) == 'b');
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.empty());
  std::filesystem::remove(path);
}

TEST_CASE("an animated image out of view costs nothing, and resumes where it stopped") {
  TestWindow window(
    Scroll(Column({}, Probed(10, 300).element,
                  Image(Rgb(), {.size = Size{.width = 4, .height = 4}}), Probed(10, 300).element)));
  window.Paint();
  CHECK(window.host.jobs.empty());
  const auto scroll = [&window](float delta) {
    window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = delta}});
  };
  scroll(250);
  Start(window);

  scroll(-250);
  const size_t wakeups = window.host.wakeups.size();
  for (int i = 0; i < 3; ++i) {
    window.host.now += 1000ms;
    CHECK(Paint(window) == '-');
  }
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.size() == wakeups);

  scroll(250);
  CHECK(Paint(window) == 'g');
  CHECK(window.host.jobs.size() == 1);
  CHECK(window.host.wakeups.size() == wakeups + 1);
}

TEST_CASE("an animated image back in view before its time sets no second timer, and keeps it") {
  TestWindow window(Scroll(
    Column({}, Image(Rgb(), {.size = Size{.width = 4, .height = 4}}), Probed(10, 300).element)));
  const auto start = window.host.now;
  Start(window);
  const auto scroll = [&window](float delta) {
    window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = delta}});
  };
  window.host.now = start + 20ms;
  scroll(250);
  CHECK(Paint(window) == '-');
  window.host.now = start + 50ms;
  scroll(-250);
  CHECK(Paint(window) == 'r');
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups == std::vector{start + 100ms});

  window.host.now = start + 100ms;
  CHECK(Paint(window) == 'g');
  CHECK(window.host.wakeups.back() == start + 300ms);
}

TEST_CASE("a frame that arrives for an image that was waiting out of view starts nothing") {
  TestWindow window(Scroll(
    Column({}, Image(Rgb(), {.size = Size{.width = 4, .height = 4}}), Probed(10, 300).element)));
  Start(window);
  window.host.now += 100ms;
  CHECK(Paint(window) == 'g');
  window.host.now += 200ms;
  CHECK(Paint(window) == 'g');
  window.root.OnScroll({.position = {.x = 5, .y = 5}, .delta = {.y = 250}});
  window.Paint();
  CHECK(window.host.RunJobs() == 1);
  CHECK(Paint(window) == '-');
  CHECK(window.host.jobs.empty());
}

TEST_CASE("another source drops the player at once, also while its job runs") {
  const Signal<ImageSource> source(Rgb());
  TestWindow window(Fixed(source));
  Start(window);
  window.host.now += 100ms;
  CHECK(Paint(window) == 'g');  // With a job for the third.
  source.set(ImageSource::Bytes(MakeFrames("wb", {10, 10})));
  CHECK(Paint(window) == '-');
  CHECK(window.host.jobs.size() == 2);
  CHECK(window.host.RunJobs() == 2);
  CHECK(Paint(window) == 'w');
  CHECK(window.host.RunJobs() == 1);
  CHECK(Paint(window) == 'w');
  CHECK(window.host.RunJobs() == 1);
  window.host.now += 100ms;
  CHECK(Paint(window) == 'b');

  source.set(ImageSource());
  CHECK(Paint(window) == '-');
}

TEST_CASE("an animated image may go while its job runs") {
  const Signal<bool> shown(true);
  const ImageSource source = Rgb();
  auto window =
    std::make_unique<TestWindow>(Column({}, If(shown, [source] { return Image(source); })));
  window->Paint();
  window->host.RunJobs();
  window->Paint();
  window->host.RunJobs();
  window->Paint();
  window->Paint();
  REQUIRE_FALSE(window->host.jobs.empty());
  SUBCASE("the widget") {
    shown.set(false);
    window->host.RunJobs();
    CHECK(Pictures(window->Paint()).empty());
    CHECK(window->host.jobs.empty());
  }
  SUBCASE("the window") {
    std::vector<std::unique_ptr<detail::Job>> jobs = std::move(window->host.jobs);
    window.reset();
    for (const std::unique_ptr<detail::Job>& job : jobs) {
      job->Run();
      const Batch batch;
      job->Finish();
    }
  }
}

TEST_CASE("the frames follow a new size once it is still, and no still image is decoded again") {
  const Signal<float> width(4);
  TestWindow window(Column({}, Image(Rgb(), {.fit = Fit::kFill})));
  window.Paint(4);
  window.host.RunJobs();
  window.Paint(4);
  window.host.RunJobs();
  window.Paint(4);
  CHECK(Pictures(window.Paint(4)).at(0).bitmap->size() == PixelSize{4, 4});
  window.host.RunJobs();

  CHECK(Pictures(window.Paint(2)).at(0).bitmap->size() == PixelSize{4, 4});
  CHECK(window.host.jobs.empty());
  window.host.now += 150ms;
  // The second frame was decoded at the old size, the third one is asked at the new.
  CHECK(Pictures(window.Paint(2)).at(0).bitmap->size() == PixelSize{4, 4});
  CHECK(window.host.RunJobs() == 1);
  window.host.now += 200ms;
  const Picture picture = Pictures(window.Paint(2)).at(0);
  CHECK(picture.bitmap->size() == PixelSize{2, 2});
  CHECK(Color(*picture.bitmap) == 'b');
  CHECK(window.host.jobs.size() == 1);
}

TEST_CASE("an animated image that is not to play shows its first frame until it is") {
  const Signal<bool> animated{false};
  TestWindow window(
    Row({.align = Align::kStart},
        Image(Rgb(), {.size = Size{.width = 4, .height = 4}, .animated = animated})));
  window.Paint();
  CHECK(window.host.RunJobs() == 1);
  CHECK(Paint(window) == 'r');
  window.host.now += 1000ms;
  CHECK(Paint(window) == 'r');
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.empty());

  // It plays from the start.
  int invalidations = window.host.invalidations;
  animated.set(true);
  CHECK(window.host.invalidations > invalidations);
  CHECK(Paint(window) == 'r');
  CHECK(window.host.RunJobs() == 1);
  CHECK(Paint(window) == 'r');
  CHECK(window.host.RunJobs() == 1);
  window.host.now += 100ms;
  CHECK(Paint(window) == 'g');

  // Back to the first frame, whatever a job of the player still brings.
  REQUIRE(window.host.jobs.size() == 1);
  const size_t wakeups = window.host.wakeups.size();
  invalidations = window.host.invalidations;
  animated.set(false);
  CHECK(window.host.invalidations > invalidations);
  CHECK(Paint(window) == 'g');  // Until that is decoded.
  window.host.RunJobs();
  CHECK(Paint(window) == 'r');
  window.host.now += 1000ms;
  CHECK(Paint(window) == 'r');
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.size() == wakeups);
}

TEST_CASE("an icon of an animated image stays still") {
  TestWindow window(Row({.align = Align::kStart}, Icon(Rgb())));
  window.Paint();
  CHECK(window.host.RunJobs() == 1);
  CHECK(Pictures(window.Paint()).size() == 1);
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.empty());
}

TEST_CASE("a GIF of one image is not played") {
  TestWindow window(Fixed(ImageSource::Bytes(MakeFrames("r", {10}))));
  window.Paint();
  CHECK(window.host.RunJobs() == 1);
  CHECK(Paint(window) == 'r');
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.empty());
}

TEST_CASE("a damaged later frame leaves the last good one, and no alt text") {
  GifFile file{.width = 4, .height = 4, .loops = 0};
  file.palette.assign(kGifColors.begin(), kGifColors.end());
  file.images.push_back({.width = 4, .height = 4, .delay = 10});
  file.images.push_back({.width = 4, .height = 4, .data = {{2, PackCodes({{4, 3}, {7, 3}})}}});
  const ImageSource source = ImageSource::Bytes(MakeGif(file));
  TestWindow window(Row({.align = Align::kStart},
                        Image(source, {.size = Size{.width = 4, .height = 4}, .alt = "Broken"})));
  Start(window);
  window.host.now += 1000ms;
  const Frame frame = window.Paint();
  CHECK(Color(*Pictures(frame).at(0).bitmap) == 'r');
  CHECK(Runs(frame).empty());
  CHECK(window.host.jobs.empty());
  CHECK_FALSE(source.state()->failed());
}

TEST_CASE("an animation that cannot be opened leaves the still image") {
  const std::filesystem::path path =
    std::filesystem::temp_directory_path() / "mimikit_animated_image_test.gif";
  const auto write = [&path](const Bytes& data) {
    std::ofstream(path, std::ios::binary | std::ios::trunc)
      .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  };
  write(MakeFrames("rg", {10, 10}));
  TestWindow window(Fixed(ImageSource::File(path)));
  window.Paint();
  window.host.RunJobs();
  CHECK(Paint(window) == 'r');
  write(Bytes(10));
  CHECK(window.host.RunJobs() == 1);
  std::filesystem::remove(path);
  window.host.now += 1000ms;
  CHECK(Paint(window) == 'r');
  CHECK(window.host.jobs.empty());
  CHECK(window.host.wakeups.empty());
}

TEST_CASE("the still image of an animation that cannot be opened stays while it is in view") {
  const std::filesystem::path path =
    std::filesystem::temp_directory_path() / "mimikit_animated_image_in_view_test.gif";
  const auto write = [&path](const Bytes& data) {
    std::ofstream(path, std::ios::binary | std::ios::trunc)
      .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  };
  write(MakeFrames("rg", {10, 10}));
  // More of 4 MiB each than a window keeps out of view.
  constexpr int kCount = 20;
  constexpr float kSide = 1024;
  std::vector<Element> images;
  images.reserve(kCount);
  for (int i = 0; i < kCount; ++i) {
    images.push_back(Image(ImageSource::Bytes(R"(<svg xmlns="http://www.w3.org/2000/svg" width="1"
                                                 height="1"><path d="M0 0H1V1H0Z"/></svg>)"),
                           {.size = Size{.width = kSide, .height = kSide}}));
  }
  const ScrollHandle page;
  TestWindow window(Column({}, Fixed(ImageSource::File(path)),
                           Grow(Scroll(Column({}, std::move(images)), {.handle = page}))));
  window.Paint(kSide, kSide);
  window.host.RunJobs();
  write(Bytes(10));  // After the job of the still, and before that of the player.
  for (int i = 0; i < kCount; ++i) {
    page.ScrollTo({.y = kSide * static_cast<float>(i)});
    window.Paint(kSide, kSide);
    window.host.RunJobs();
    const std::vector<Picture> pictures = Pictures(window.Paint(kSide, kSide));
    REQUIRE_FALSE(pictures.empty());
    CHECK(Color(*pictures.front().bitmap) == 'r');
  }
  std::filesystem::remove(path);
}

}  // namespace
}  // namespace mimikit
