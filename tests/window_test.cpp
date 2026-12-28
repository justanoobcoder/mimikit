#include "app/window.hpp"

#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

#include "app/render_thread.hpp"
#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "fakes.hpp"
#include "mimikit/geometry.hpp"

namespace mimikit {
namespace {

constexpr WindowMetrics kSmall = {
  .size = {.width = 100, .height = 80}, .pixel_size = {.width = 125, .height = 100}, .scale = 1.25};
constexpr WindowMetrics kLarge = {
  .size = {.width = 200, .height = 80}, .pixel_size = {.width = 250, .height = 100}, .scale = 1.25};

enum class Failure : std::uint8_t { kNone, kRenderer, kTarget };

struct Fixture {
  explicit Fixture(Failure failure = Failure::kNone,
                   std::chrono::milliseconds idle = RenderThread::kIdleBeforeRelease)
      : render_thread(
          [this, failure](std::vector<Error>&) -> std::expected<std::unique_ptr<Renderer>, Error> {
            if (failure == Failure::kRenderer) {
              return std::unexpected(Error{"no GPU"});
            }
            return std::make_unique<FakeRenderer>(&log, failure != Failure::kTarget);
          },
          idle) {
    auto created = Window::Create(platform, render_thread, {}, 1,
                                  {.paint =
                                     [this](const WindowMetrics&, Frame&) {
                                       ++paints;
                                       if (animate) {
                                         window->Invalidate();
                                       }
                                     },
                                   .on_close_requested = [this] { ++closes; },
                                   .on_error = [this](const Error& e) { error = e.message; }});
    REQUIRE(created.has_value());
    window = std::move(*created);
  }

  void Finish() { mimikit::Finish(render_thread); }

  DrawLog log;
  FakePlatform platform{&log.events};
  bool animate = false;
  int paints = 0;
  int closes = 0;
  std::string error;
  RenderThread render_thread;
  std::unique_ptr<Window> window;
};

TEST_CASE("a window draws nothing before it is configured") {
  Fixture f;
  f.window->Invalidate();
  CHECK(f.paints == 0);
}

TEST_CASE("a frame is drawn on the render thread and committed") {
  Fixture f;
  f.platform.delegate().OnConfigure(kSmall);
  f.Finish();
  CHECK(f.log.sizes == std::vector{kSmall.pixel_size});
  CHECK(f.log.threads.front() != std::this_thread::get_id());
  CHECK(f.platform.commits() == 1);
}

TEST_CASE("changes while a frame is in flight become one frame") {
  Fixture f;
  f.platform.delegate().OnConfigure(kSmall);
  f.window->Invalidate();
  f.platform.delegate().OnConfigure(kLarge);
  CHECK(f.paints == 1);

  f.platform.delegate().OnFrameDone();
  CHECK(f.paints == 2);
  f.Finish();
  CHECK(f.log.sizes == std::vector{kSmall.pixel_size, kLarge.pixel_size});
}

TEST_CASE("an unchanged window stops drawing") {
  Fixture f;
  f.platform.delegate().OnConfigure(kSmall);
  f.platform.delegate().OnFrameDone();
  f.platform.delegate().OnFrameDone();
  CHECK(f.paints == 1);
}

TEST_CASE("a configure with the same metrics still draws, because the platform waits for it") {
  Fixture f;
  f.platform.delegate().OnConfigure(kSmall);
  f.platform.delegate().OnFrameDone();
  f.platform.delegate().OnConfigure(kSmall);
  CHECK(f.paints == 2);
}

TEST_CASE("a close request reaches the owner") {
  Fixture f;
  f.platform.delegate().OnCloseRequested();
  CHECK(f.closes == 1);
}

TEST_CASE("a drawing error reaches the owner on the UI thread") {
  Fixture f;
  f.log.fail = true;
  f.platform.delegate().OnConfigure(kSmall);
  f.Finish();
  CHECK(f.error.empty());
  REQUIRE(f.platform.Run().has_value());
  CHECK(f.error == "draw failed");
}

TEST_CASE("a renderer that cannot start is reported by the window") {
  Fixture f(Failure::kRenderer);
  f.platform.delegate().OnConfigure(kSmall);
  f.Finish();
  REQUIRE(f.platform.Run().has_value());
  CHECK(f.error == "no GPU");
}

TEST_CASE("an error that arrives after the window is gone is dropped") {
  Fixture f;
  f.log.fail = true;
  f.platform.delegate().OnConfigure(kSmall);
  f.Finish();
  f.window.reset();
  REQUIRE(f.platform.Run().has_value());
  CHECK(f.error.empty());
}

TEST_CASE("a target that cannot be created is reported by the window") {
  Fixture f(Failure::kTarget);
  f.Finish();
  REQUIRE(f.platform.Run().has_value());
  CHECK(f.error == "no surface");
}

TEST_CASE("a change made while painting draws another frame") {
  Fixture f;
  f.animate = true;
  f.platform.delegate().OnConfigure(kSmall);
  CHECK(f.paints == 1);
  f.platform.delegate().OnFrameDone();
  CHECK(f.paints == 2);
}

TEST_CASE("closing a window detaches the delegate, then destroys the target, then the window") {
  Fixture f;
  f.Finish();
  f.log.events.Take();
  f.window.reset();
  f.Finish();
  // The second target is the one `Finish` makes.
  CHECK(f.log.events.Take() == std::vector<std::string>{"delegate", "target", "target"});
  // The platform's window belongs to the UI thread.
  REQUIRE(f.platform.Run().has_value());
  CHECK(f.log.events.Take() == std::vector<std::string>{"window"});
}

TEST_CASE("an idle render thread has the renderer release what it does not need, once") {
  Fixture f(Failure::kNone, std::chrono::milliseconds(1));
  // The last job there is: only a release after it counts, and none can come after that one.
  f.render_thread.RemoveTarget(f.render_thread.AddTarget({}, [](const Error&) {}),
                               [&f] { f.log.widgets_gone = true; });
  for (int i = 0; i < 3000 && !f.log.released_after_widgets; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  REQUIRE(f.log.released_after_widgets);
  const int releases = f.log.releases;
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK(f.log.releases == releases);
}

// As between the frames of an animation. A time that never passes stands for one that has not yet,
// and ending the thread must not wait for it.
TEST_CASE("the renderer is not asked to release as soon as the render thread runs out of work") {
  Fixture f(Failure::kNone, std::chrono::hours(1));
  f.platform.delegate().OnConfigure(kSmall);
  f.Finish();
  f.Finish();
  CHECK(f.log.releases == 0);
}

TEST_CASE("closing a window does not wait for the render thread") {
  Fixture f;
  std::mutex busy;
  std::unique_lock lock(busy);
  // Occupies the render thread until the window is gone; a wait would never end.
  f.render_thread.RemoveTarget(f.render_thread.AddTarget({}, [](const Error&) {}),
                               [&busy] { const std::scoped_lock wait(busy); });
  f.platform.delegate().OnConfigure(kSmall);
  f.window.reset();
  lock.unlock();
  f.Finish();
  // The frame still in the queue is not drawn, or the closed window would flash up.
  CHECK(f.paints == 1);
  CHECK(f.log.sizes.empty());
}

// A field and a content that say where they are, in the pixels of the widgets.
class PlacedField final : public TextInputClient {
 public:
  const std::string& text() const override { return text_; }
  TextSelection selection() const override { return {}; }
  Rect GetCaretRect() const override { return {.x = 10, .y = 20, .width = 1, .height = 16}; }
  bool password() const override { return true; }
  bool multiline() const override { return true; }

 private:
  std::string text_ = "text";
};

class PlacedSource final : public AccessibleSource {
 public:
  AccessibleTree GetAccessibleTree() const override {
    return {.nodes = {{.bounds = {.x = 1, .y = 2, .width = 3, .height = 4}}}};
  }
  std::optional<AccessibleText> GetAccessibleText(AccessibleId /*id*/) const override {
    return AccessibleText{.text = "text"};
  }
  Rect GetAccessibleTextBounds(AccessibleId /*id*/, TextRange range) const override {
    return {.x = static_cast<float>(range.begin), .y = 2, .width = 3, .height = 4};
  }
  TextRange GetAccessibleLine(AccessibleId /*id*/, size_t offset) const override {
    return {.begin = offset, .end = 9};
  }
  std::optional<size_t> GetAccessibleOffsetAt(AccessibleId /*id*/, Point point) const override {
    return static_cast<size_t>(point.x);
  }
  bool IsUnder(AccessibleId id, Point point) const override {
    return id.widget == 7 && point == Point{15, 10};
  }
  bool Perform(AccessibleId id, const AccessibleAction& /*action*/) override {
    return id.widget == 7;
  }
};

TEST_CASE("a window with a zoom converts everything between the widgets and the platform") {
  DrawLog log;
  FakePlatform platform(&log.events);
  RenderThread render_thread([&log](std::vector<Error>&) {
    return std::expected<std::unique_ptr<Renderer>, Error>(
      std::make_unique<FakeRenderer>(&log, true));
  });
  WindowMetrics painted;
  float frame_scale = 0;
  PointerEvent pointer;
  ScrollEvent scroll;
  std::optional<Point> files;
  Point dropped;
  const WindowCallbacks callbacks{
    .paint =
      [&](const WindowMetrics& metrics, const Frame& frame) {
        painted = metrics;
        frame_scale = frame.scale;
      },
    .on_close_requested = [] {},
    .on_pointer = [&](const PointerEvent& event) { pointer = event; },
    .on_scroll = [&](const ScrollEvent& event) { scroll = event; },
    .on_files_over =
      [&](std::optional<Point> at) {
        files = at;
        return true;
      },
    .on_files_dropped = [&](Point at, const std::vector<std::string>&) { dropped = at; },
    .on_error = [](const Error&) {}};
  const WindowLimits limits{
    .min_size = {80, 40}, .title_bar_height = 36, .title_bar_min_width = 150};
  auto window =
    Window::Create(platform, render_thread, {.size = {300, 200}, .limits = limits}, 2, callbacks);
  REQUIRE(window);
  CHECK(platform.windows()[0].size == Size{600, 400});
  CHECK(platform.windows()[0].limits ==
        WindowLimits{.min_size = {160, 80}, .title_bar_height = 72, .title_bar_min_width = 300});
  auto& made = static_cast<FakePlatformWindow&>(*platform.window(0));
  WindowDelegate& delegate = platform.delegate();

  delegate.OnConfigure({.size = {600, 400}, .pixel_size = {750, 500}, .scale = 1.25F});
  CHECK(painted == WindowMetrics{.size = {300, 200}, .pixel_size = {750, 500}, .scale = 2.5F});
  CHECK(frame_scale == 2.5F);
  delegate.OnPointer({.position = {30, 50}, .clicks = 2});
  CHECK(pointer.position == Point{15, 25});
  CHECK(pointer.clicks == 2);
  delegate.OnScroll(
    {.position = {30, 50}, .delta = {0, 10}, .fingers = true, .velocity = {4, 100}});
  CHECK(scroll.position == Point{15, 25});
  CHECK(scroll.delta == Point{0, 5});
  CHECK(scroll.velocity == Point{2, 50});
  CHECK(scroll.fingers);
  CHECK(delegate.OnFilesOver(Point{30, 50}));
  CHECK(files == Point{15, 25});
  delegate.OnFilesOver(std::nullopt);
  CHECK(files == std::nullopt);
  delegate.OnFilesDropped({30, 50}, {});
  CHECK(dropped == Point{15, 25});

  PlacedField other;
  PlacedField mine;
  (*window)->SetTextInput(&mine);
  const TextInputClient* const first = made.text_input;
  REQUIRE(first != nullptr);
  CHECK(first->GetCaretRect() == Rect{20, 40, 2, 32});
  CHECK(first->text() == "text");
  CHECK(first->password());
  CHECK(first->multiline());
  // Another field is another client to the platform, which only so tells them apart.
  (*window)->SetTextInput(&mine);
  CHECK(made.text_input == first);
  (*window)->SetTextInput(&other);
  CHECK(made.text_input != first);
  (*window)->SetTextInput(nullptr);
  CHECK(made.text_input == nullptr);

  PlacedSource source;
  (*window)->SetAccessibleSource(&source);
  REQUIRE(made.accessible != nullptr);
  CHECK(made.accessible->GetAccessibleTree().nodes[0].bounds == Rect{2, 4, 6, 8});
  CHECK(made.accessible->GetAccessibleTextBounds({}, {.begin = 5}) == Rect{10, 4, 6, 8});
  CHECK(made.accessible->GetAccessibleOffsetAt({}, {30, 0}) == 15);
  CHECK(made.accessible->GetAccessibleText({})->text == "text");
  CHECK(made.accessible->GetAccessibleLine({}, 3).begin == 3);
  CHECK(made.accessible->IsUnder({.widget = 7}, {30, 20}));
  CHECK(made.accessible->Perform({.widget = 7}, {}));

  const auto popup = Window::CreatePopup(
    platform, render_thread, **window,
    {.anchor = {.x = 1, .y = 2, .width = 30, .height = 10}, .size = {50.2F, 60}}, callbacks);
  REQUIRE(popup);
  CHECK(platform.popups[0].anchor == Rect{2, 4, 60, 20});
  CHECK(platform.popups[0].size == Size{101, 120});  // Not less than it needs.

  // Another zoom: the same window, whose content has less room.
  delegate.OnFrameDone();
  (*window)->SetZoom(2.5F);
  CHECK(painted.size == Size{240, 160});
  CHECK(painted.pixel_size == PixelSize{750, 500});
  CHECK(frame_scale == 3.125F);
  CHECK(made.limits.min_size == Size{200, 100});
  CHECK(made.limits.title_bar_height == 90);

  // Not smaller than the content needs, and exact where the product is.
  (*window)->SetZoom(1.1F);
  CHECK(made.limits.min_size == Size{88, 44});
  (*window)->SetZoom(1.01F);
  CHECK(made.limits.min_size == Size{81, 41});

  // A window that grows is drawn once.
  delegate.OnFrameDone();
  delegate.OnFrameDone();
  made.on_limits = [&] {
    delegate.OnConfigure({.size = {700, 400}, .pixel_size = {875, 500}, .scale = 1.25F});
  };
  painted = {};
  (*window)->SetZoom(2);
  CHECK(painted.size == Size{350, 200});
  painted = {};
  delegate.OnFrameDone();
  CHECK(painted == WindowMetrics{});
}

// A window under a pointer, on a clock that the test moves.
struct PointerFixture : Fixture {
  PointerFixture() { platform.now.emplace(); }

  void Send(PointerAction action, Point position) {
    platform.delegate().OnPointer({.action = action, .position = position});
  }
  void Advance(std::chrono::milliseconds time) {
    *platform.now += time;
    for (auto& [when, task] : std::exchange(platform.timers, {})) {
      if (when <= *platform.now) {
        task();
      } else {
        platform.timers.emplace_back(when, std::move(task));
      }
    }
  }
  bool hidden() const {
    return !platform.cursors().empty() && platform.cursors().back() == CursorShape::kHidden;
  }
};

TEST_CASE("a pointer that rests over a fullscreen window is hidden until it is used") {
  using std::chrono::milliseconds;
  PointerFixture f;
  f.window->HideIdlePointer();
  f.window->SetFullscreen(true);
  CHECK(f.platform.timers.empty());  // There is no pointer.
  f.Send(PointerAction::kMove, {1, 1});
  f.window->SetCursor(CursorShape::kText);
  f.Advance(milliseconds(2000));
  f.Send(PointerAction::kMove, {2, 1});
  CHECK(f.platform.timers.size() == 1);
  f.Advance(milliseconds(1000));
  CHECK_FALSE(f.hidden());  // It moved a second ago.
  f.Advance(milliseconds(1999));
  CHECK_FALSE(f.hidden());
  f.Advance(milliseconds(1));
  CHECK(f.hidden());
  CHECK(f.platform.timers.empty());

  SUBCASE("a movement") {
    f.Send(PointerAction::kMove, {3, 1});
    CHECK(f.platform.cursors().back() == CursorShape::kText);
    f.Advance(milliseconds(3000));
    CHECK(f.hidden());
  }
  SUBCASE("the same position again is no movement") {
    f.Send(PointerAction::kMove, {2, 1});
    CHECK(f.hidden());
  }
  SUBCASE("a click") {
    f.Send(PointerAction::kPress, {2, 1});
    CHECK_FALSE(f.hidden());
  }
  SUBCASE("the wheel") {
    f.platform.delegate().OnScroll({.position = {2, 1}});
    CHECK_FALSE(f.hidden());
  }
  SUBCASE("another shape shows only once it moves") {
    f.window->SetCursor(CursorShape::kPointer);
    CHECK(f.hidden());
    f.Send(PointerAction::kMove, {3, 1});
    CHECK(f.platform.cursors().back() == CursorShape::kPointer);
  }
  SUBCASE("it leaves the window") {
    f.Send(PointerAction::kLeave, {});
    CHECK_FALSE(f.hidden());
    CHECK(f.platform.timers.empty());
  }
  SUBCASE("the app ends fullscreen") {
    f.window->SetFullscreen(false);
    CHECK_FALSE(f.hidden());
    CHECK(f.platform.timers.empty());
  }
  SUBCASE("the window system ends fullscreen") {
    f.platform.delegate().OnFullscreen(false);
    CHECK_FALSE(f.hidden());
  }
}

TEST_CASE("a pointer that rests is hidden only where it is asked for") {
  constexpr std::chrono::seconds kLong(10);
  PointerFixture f;
  SUBCASE("not by default") {
    f.window->SetFullscreen(true);
    f.Send(PointerAction::kMove, {1, 1});
    CHECK(f.platform.timers.empty());
  }
  SUBCASE("not before the window is fullscreen") {
    f.window->HideIdlePointer();
    f.Send(PointerAction::kMove, {1, 1});
    CHECK(f.platform.timers.empty());
    f.window->SetFullscreen(true);
    f.Advance(kLong);
    CHECK(f.hidden());
  }
  SUBCASE("not after the window is fullscreen, or gone") {
    f.window->HideIdlePointer();
    f.window->SetFullscreen(true);
    f.Send(PointerAction::kMove, {1, 1});
    SUBCASE("ended") { f.window->SetFullscreen(false); }
    SUBCASE("gone") { f.window.reset(); }
    f.Advance(kLong);
    CHECK_FALSE(f.hidden());
  }
}

}  // namespace
}  // namespace mimikit
