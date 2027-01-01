// A player for a day of recordings, with controls over the video that hide while the pointer rests.
// The recordings are made up. Written with the public headers only.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

constexpr int kWidth = 320;  // Of each generated frame, in pixels.
constexpr int kHeight = 180;
constexpr double kDay = 24;  // In hours, as the timeline.
constexpr std::chrono::milliseconds kFrameTime{40};
constexpr double kHoursPerFrame = 1.0 / 3600;  // Much faster than the real time.

// When something was recorded, in hours.
struct Span {
  double start = 0;
  double end = 0;
  bool motion = false;
};

constexpr Span kSpans[] = {{.start = 0, .end = 6.5},
                           {.start = 6.5, .end = 7.25, .motion = true},
                           {.start = 9, .end = 12},
                           {.start = 12, .end = 12.5, .motion = true},
                           {.start = 14, .end = 21}};

ui::ImageSource Svg(std::string_view path) {
  return ui::ImageSource::Bytes(
    R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16"><path d=")" +
    std::string(path) + R"("/></svg>)");
}

struct Icons {
  ui::ImageSource play = Svg("M4 2.5v11l9-5.5z");
  ui::ImageSource pause = Svg("M4 3h3v10H4zM9 3h3v10H9z");
  ui::ImageSource rewind = Svg("M8 3v10L2 8zM14 3v10L8 8z");
  ui::ImageSource more = Svg("M7 2h2v2H7zM7 7h2v2H7zM7 12h2v2H7z");
};

std::string Clock(double hour) {
  const auto seconds = std::min(static_cast<int>(std::lround(hour * 3600)), (24 * 3600) - 1);
  return std::format("{:02}:{:02}:{:02}", seconds / 3600, seconds / 60 % 60, seconds % 60);
}

// The spans of the day beside each other, each as wide as its part of it.
ui::Element Day() {
  std::vector<ui::Element> parts;
  const auto add = [&parts](double hours, const ui::ThemedColor& color) {
    if (hours > 0) {
      parts.push_back(
        ui::Grow(ui::Box({.fill = color, .height = 24}, ui::Row({})), static_cast<float>(hours)));
    }
  };
  double end = 0;
  for (const Span& span : kSpans) {
    add(span.start - end, ui::ThemeColor::kBorder);
    add(span.end - span.start, span.motion ? ui::ThemedColor(ui::Color{0.93F, 0.55F, 0.1F, 1})
                                           : ui::ThemedColor(ui::ThemeColor::kAccent));
    end = span.end;
  }
  add(kDay - end, ui::ThemeColor::kBorder);
  return ui::Row({}, std::move(parts));
}

// What the window shows. Outlives the App, as handlers refer to it.
class Player {
 public:
  void Start(ui::App& app) {
    app_ = &app;
    feed_.emplace(ui::VideoStream::Create(app));
    // Whichever way the button is let go of, this hears of it.
    follow_.emplace([this] {
      if (playing_.get() || rewinding_.get()) {
        Tick();
      } else {
        next_.Cancel();
        Show();
      }
    });
  }

  ui::Element Content() {
    const std::function<bool()> shown = [this] { return used_.get() || !playing_.get(); };
    return ui::HoverArea(
      {.hovered = used_, .idle_after = std::chrono::seconds(3)},
      ui::Stack({.vertical = ui::Align::kEnd},
                ui::Video(*feed_, {.fit = ui::Fit::kFill, .accessible_name = "Recording"}),
                ui::Fade(shown, Controls())));
  }

  void TogglePlaying() { playing_.set(!playing_.Peek()); }

 private:
  ui::Element Controls() {
    return ui::Box(
      {.padding = ui::Insets::All(12)},
      ui::Box(
        {.fill = ui::ThemeColor::kCard, .radius = 10, .padding = ui::Insets::All(8)},
        ui::Column(
          {.gap = 4},
          ui::Slider(
            {.value = hour_, .max = kDay, .accessible_name = "Time of the day", .hovered = over_},
            Day()),
          Buttons())));
  }

  ui::Element Buttons() {
    return ui::Row(
      {.gap = 8, .align = ui::Align::kCenter},
      ui::Tooltip(
        ui::Button({.icon = icons_.rewind, .kind = ui::ButtonKind::kFlat, .pressed = rewinding_}),
        "Rewind while held"),
      ui::Tooltip(
        ui::Button({.icon = [this] { return playing_.get() ? icons_.pause : icons_.play; },
                    .on_click = [this] { TogglePlaying(); },
                    .kind = ui::ButtonKind::kFlat}),
        [this] { return std::string(playing_.get() ? "Pause" : "Play"); }),
      ui::Text([this] { return Clock(hour_.get()); }),
      ui::Grow(ui::Text(
        [this] {
          const std::optional<double> over = over_.get();
          return over ? "Go to " + Clock(*over) : std::string();
        },
        {.color = ui::ThemeColor::kSecondaryText})),
      ui::Tooltip(
        ui::MenuButton(
          {.icon = icons_.more,
           .items =
             [this] {
               return std::vector<ui::MenuItem>{
                 {.label = "Start again at the end",
                  .on_click = [this] { loop_.set(!loop_.Peek()); },
                  .checked = loop_.Peek()},
                 {.label = "Go to the start", .on_click = [this] { hour_.set(0); }},
                 {.label = "Delete the recordings", .separator_before = true, .destructive = true}};
             },
           .kind = ui::ButtonKind::kFlat,
           .arrow = false}),
        "More"));
  }

  // Goes on by a frame, and asks for the next one.
  void Tick() {
    next_.Cancel();
    const double step = rewinding_.Peek() ? -8 * kHoursPerFrame : kHoursPerFrame;
    double hour = std::max(hour_.Peek() + step, 0.0);
    if (hour >= kDay) {
      hour = loop_.Peek() ? 0 : kDay;
    }
    hour_.set(hour);
    Show();
    next_ = app_->PostAfter(kFrameTime, [this] { Tick(); });
  }

  // Shows a gradient that goes with the time.
  void Show() {
    const auto tick = static_cast<int>(hour_.Peek() / kHoursPerFrame);
    std::vector<std::byte> pixels(static_cast<size_t>(kWidth) * kHeight * 4);
    for (int y = 0; y < kHeight; ++y) {
      for (int x = 0; x < kWidth; ++x) {
        const size_t at = ((static_cast<size_t>(y) * kWidth) + x) * 4;
        pixels[at] = static_cast<std::byte>((x + tick) & 0xFF);
        pixels[at + 1] = static_cast<std::byte>((y - tick) & 0xFF);
        pixels[at + 2] = static_cast<std::byte>((x + y) & 0xFF);
        pixels[at + 3] = std::byte{255};
      }
    }
    static_cast<void>(
      feed_->PushFrame(pixels, kWidth, kHeight, kWidth * 4, ui::VideoFormat::kRgba8));
  }

  const Icons icons_;
  ui::App* app_ = nullptr;
  std::optional<ui::VideoStream> feed_;
  const ui::Signal<double> hour_{8.0};
  const ui::Signal<std::optional<double>> over_{std::nullopt};
  const ui::Signal<bool> playing_{false};
  const ui::Signal<bool> rewinding_{false};
  const ui::Signal<bool> used_{false};
  const ui::Signal<bool> loop_{true};
  ui::Timer next_;
  std::optional<ui::Effect> follow_;
};

}  // namespace

int main() {
  Player player;
  auto created = ui::App::Create({.id = "dev.mimikit.player"});
  if (!created) {
    std::cerr << created.error().message << '\n';
    return EXIT_FAILURE;
  }
  ui::App app = std::move(*created);
  player.Start(app);

  const ui::Signal<bool> full(false);
  app.OpenWindow(
    {.title = "Player",
     .size = {.width = 720, .height = 440},
     .shortcuts = {{.keys = {.key = "p"}, .on_press = [&player] { player.TogglePlaying(); }},
                   {.keys = {.key = "F11"}, .on_press = [full] { full.set(!full.Peek()); }}},
     .fullscreen = full,
     .hide_idle_pointer = true},
    [&player] { return player.Content(); });
  return app.Run();
}
