#ifndef MIMIKIT_TESTS_UI_TEST_HPP_
#define MIMIKIT_TESTS_UI_TEST_HPP_

// What the tests of the widgets share: widgets that count and record, a window to show a tree in,
// and input for it.

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "core/input.hpp"
#include "core/text_input.hpp"
#include "core/window_frame.hpp"
#include "mimikit/app.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "test_fonts.hpp"
#include "ui/root.hpp"
#include "ui/root_host.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {

inline constexpr Color kRed{.red = 1};

// A widget of a fixed size, or around one child, that counts what layout asks of it.
class Probe : public Widget {
 public:
  explicit Probe(Size size) : Widget(Role::kGroup), size_(size) {}
  explicit Probe(Element child) : Widget(Role::kGroup) { Append(std::move(child).Take()); }

  void Paint(Painter& painter) override {
    painter.DrawRect({.rect = bounds()});
    Widget::Paint(painter);
  }

  int measures() const { return measures_; }
  int arranges() const { return arranges_; }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    ++measures_;
    return children().empty() ? size_ : children()[0]->Measure(constraints, context);
  }

  float OnMinWidth(LayoutContext& context) override {
    return children().empty() ? Widget::OnMinWidth(context) : children()[0]->MinWidth(context);
  }

  void OnArrange(LayoutContext& context) override {
    ++arranges_;
    if (!children().empty()) {
      children()[0]->Arrange(bounds(), context);
    }
  }

 private:
  Size size_{};
  int measures_ = 0;
  int arranges_ = 0;
};

// A Probe for a tree that is being built, and a pointer to look at it later.
struct Probed {
  explicit Probed(float width = 0, float height = 0)
      : Probed(std::make_unique<Probe>(Size{.width = width, .height = height})) {}
  explicit Probed(Element child) : Probed(std::make_unique<Probe>(std::move(child))) {}
  explicit Probed(std::unique_ptr<Probe> widget)
      : probe(widget.get()), element(std::move(widget)) {}

  Probe* probe;
  Element element;
};

using Log = std::vector<std::string>;

// A focusable widget of 40 by 20, or around others, that records what it is told.
class Control : public Widget {
 public:
  Control(Log* log, std::string name, std::function<void()> on_key = {})
      : Widget(Role::kGroup), log_(log), name_(std::move(name)), on_key_(std::move(on_key)) {}

  bool focusable() const override { return can_focus; }
  CursorShape cursor(Point /*point*/) const override { return shape; }
  void OnPointer(const PointerEvent& event) override {
    constexpr const char* kActions[] = {"move", "press", "release", "leave"};
    Note(kActions[static_cast<int>(event.action)]);
  }
  bool OnKey(const KeyEvent& /*event*/) override {
    Note("key");
    if (on_key_) {
      on_key_();
    }
    return handles_keys;
  }
  void OnHover(bool hovered) override { Note(hovered ? "over" : "out"); }
  void OnFocusChange(bool focused, bool ring) override {
    const char* shown = ring ? "ring" : "focus";
    Note(focused ? shown : "blur");
  }

  using Widget::Append;
  using Widget::DropInput;
  using Widget::Remove;

  bool can_focus = true;
  bool handles_keys = true;
  CursorShape shape = CursorShape::kDefault;

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    Size size{.width = 40, .height = 20};
    for (const std::unique_ptr<Widget>& child : children()) {
      size = child->Measure(constraints, context);
    }
    return size;
  }

  void OnArrange(LayoutContext& context) override {
    for (const std::unique_ptr<Widget>& child : children()) {
      child->Arrange(bounds(), context);
    }
  }

 private:
  void Note(const char* what) { log_->push_back(name_ + " " + what); }

  Log* log_;
  std::string name_;
  std::function<void()> on_key_;
};

// Counts how often text is shaped: each preparation matches its font once.
class CountingProvider : public FontProvider {
 public:
  std::expected<std::shared_ptr<const FontFace>, Error> Match(const FontQuery& query) override {
    ++matches;
    if (broken) {
      return std::unexpected(Error{"no fonts"});
    }
    return TestFonts().Match(query);
  }

  std::shared_ptr<const FontFace> Fallback(const FontQuery& query, std::u32string_view code_points,
                                           bool emoji) override {
    return TestFonts().Fallback(query, code_points, emoji);
  }

  int matches = 0;
  bool broken = false;
};

struct TestPopup {
  Rect anchor{};
  Size size{};
  Element content;
};

// Records what a Root asks of its host.
class TestHost final : public RootHost {
 public:
  void Invalidate() override { ++invalidations; }
  std::chrono::steady_clock::time_point Now() const override { return now; }
  void InvalidateAt(std::chrono::steady_clock::time_point when) override {
    wakeups.push_back(when);
  }
  void SetCursor(CursorShape shape) override { cursors.push_back(shape); }
  void SetTextInput(TextInputClient* client) override { text_input = client; }
  void TextInputChanged(TextChangeCause cause) override { changes.push_back(cause); }
  void AccessibleChanged() override { ++accessible_changes; }
  void SetClipboard(ClipboardKind kind, std::string text) override {
    (kind == ClipboardKind::kPrimary ? primary : clipboard) = std::move(text);
  }
  void RequestPaste(ClipboardKind kind) override {
    ++(kind == ClipboardKind::kPrimary ? primary_requests : paste_requests);
  }
  void OpenPopup(const Rect& anchor, Size size, Element content) override {
    popups.push_back({.anchor = anchor, .size = size, .content = std::move(content)});
  }
  bool MovePopup(const Rect& anchor) override {
    moves.push_back(anchor);
    return can_move;
  }
  void ClosePopup() override { ++popups_closed; }
  void StartMove() override { ++moves_started; }
  void StartResize(WindowEdge edge) override { resizes.push_back(edge); }
  void MinimizeWindow() override { ++minimizes; }
  void ToggleMaximized() override { ++maximize_toggles; }
  void ShowWindowMenu(Point position) override { window_menus.push_back(position); }
  void CloseWindow() override { ++closes; }
  void RunJob(std::unique_ptr<detail::Job> job) override { jobs.push_back(std::move(job)); }
  void Post(std::move_only_function<void()> task) override { tasks.push_back(std::move(task)); }
  void OnError(const Error& error) override { errors.push_back(error.message); }

  // Runs and finishes the jobs, as the workers and the event loop do. Returns how many.
  size_t RunJobs() {
    const std::vector<std::unique_ptr<detail::Job>> running = std::exchange(jobs, {});
    for (const std::unique_ptr<detail::Job>& job : running) {
      job->Run();
      const Batch batch;
      job->Finish();
    }
    return running.size();
  }

  // Runs the tasks, as the event loop does. Returns how many.
  size_t RunTasks() {
    std::vector<std::move_only_function<void()>> running = std::exchange(tasks, {});
    for (std::move_only_function<void()>& task : running) {
      const Batch batch;
      task();
    }
    return running.size();
  }

  std::vector<std::unique_ptr<detail::Job>> jobs;
  std::vector<std::move_only_function<void()>> tasks;

  int invalidations = 0;
  int accessible_changes = 0;                   // Without a paint.
  std::chrono::steady_clock::time_point now{};  // Moved on by the test.
  std::vector<std::chrono::steady_clock::time_point> wakeups;
  std::vector<CursorShape> cursors;
  TextInputClient* text_input = nullptr;
  std::vector<TextChangeCause> changes;
  std::string clipboard;
  int paste_requests = 0;
  std::string primary;  // The text selected last.
  int primary_requests = 0;
  std::vector<TestPopup> popups;
  std::vector<Rect> moves;  // Of the popup.
  bool can_move = true;
  int popups_closed = 0;
  int moves_started = 0;  // Of the window.
  std::vector<WindowEdge> resizes;
  int minimizes = 0;
  int maximize_toggles = 0;
  std::vector<Point> window_menus;
  int closes = 0;
  std::vector<std::string> errors;
};

// A window that shows `content`.
struct TestWindow {
  explicit TestWindow(Element content, bool broken = false)
      : root(shaper, host, std::move(content)) {
    fonts.broken = broken;
  }

  Frame Paint(float width = 200, float height = 100, float scale = 1) {
    Frame frame{.scale = scale};
    root.Paint({.width = width, .height = height}, frame);
    return frame;
  }

  CountingProvider fonts;
  Shaper shaper{fonts};
  TestHost host;
  Root root;
};

inline void Send(TestWindow& window, PointerAction action, float x, float y,
                 PointerButton button = PointerButton::kNone) {
  window.root.OnPointer({.action = action, .position = {.x = x, .y = y}, .button = button});
}
// Of the primary button.
inline void Press(TestWindow& window, float x, float y) {
  Send(window, PointerAction::kPress, x, y, PointerButton::kPrimary);
}
inline void Release(TestWindow& window, float x, float y) {
  Send(window, PointerAction::kRelease, x, y, PointerButton::kPrimary);
}
inline void ClickAt(TestWindow& window, float x, float y) {
  Press(window, x, y);
  Release(window, x, y);
}
// Presses a key, without releasing it.
inline void Down(TestWindow& window, Key key, KeyModifiers modifiers = {}) {
  window.root.OnKey({.key = key, .modifiers = modifiers});
}

inline std::vector<GlyphRun> Runs(const Frame& frame) {
  std::vector<GlyphRun> runs;
  for (const FrameItem& item : frame.items) {
    if (const auto* run = std::get_if<GlyphRun>(&item)) {
      runs.push_back(*run);
    }
  }
  return runs;
}

inline std::vector<Picture> Pictures(const Frame& frame) {
  std::vector<Picture> pictures;
  for (const FrameItem& item : frame.items) {
    if (const auto* picture = std::get_if<Picture>(&item)) {
      pictures.push_back(*picture);
    }
  }
  return pictures;
}

inline Size TextSize(const std::string& text, std::optional<float> width = std::nullopt) {
  Shaper shaper(TestFonts());
  const auto layout = TextLayout::Create(shaper, text, {.size = style::kTextSize}, width);
  REQUIRE(layout.has_value());
  return layout->size();
}

// The width of a text in the style of the widgets, and the height of a line of it.
inline float Width(const std::string& text) { return TextSize(text).width; }
inline float LineHeight() { return TextSize("").height; }

// Where the rectangles with this fill are, in the order they are drawn.
inline std::vector<Rect> Filled(const Frame& frame, Color color) {
  std::vector<Rect> rects;
  for (const FrameItem& item : frame.items) {
    if (const auto* rect = std::get_if<RoundedRect>(&item);
        rect != nullptr && rect->fill == color) {
      rects.push_back(rect->rect);
    }
  }
  return rects;
}

// Those of the text color that are high enough for a caret, and those that are not, in the light
// theme.
inline std::vector<Rect> Carets(const Frame& frame) {
  std::vector<Rect> carets = Filled(frame, kLightTheme.text);
  std::erase_if(carets, [](const Rect& rect) { return rect.height < 4; });  // Underlines.
  return carets;
}

inline std::vector<Rect> Underlines(const Frame& frame) {
  std::vector<Rect> lines = Filled(frame, kLightTheme.text);
  std::erase_if(lines, [](const Rect& rect) { return rect.height >= 4; });
  return lines;
}

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_UI_TEST_HPP_
