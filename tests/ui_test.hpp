#ifndef MIMIKIT_TESTS_UI_TEST_HPP_
#define MIMIKIT_TESTS_UI_TEST_HPP_

// What the tests of the widgets share: a widget that counts, and a window to show a tree in.

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <doctest/doctest.h>

#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "test_fonts.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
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
struct Box {
  explicit Box(float width = 0, float height = 0)
      : Box(std::make_unique<Probe>(Size{.width = width, .height = height})) {}
  explicit Box(Element child) : Box(std::make_unique<Probe>(std::move(child))) {}
  explicit Box(std::unique_ptr<Probe> widget) : probe(widget.get()), element(std::move(widget)) {}

  Probe* probe;
  Element element;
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

// A window that shows `content`.
struct TestWindow {
  explicit TestWindow(Element content, bool broken = false)
      : root(
          shaper, std::move(content), [this] { ++invalidations; },
          [this](const Error& error) { errors.push_back(error.message); }) {
    fonts.broken = broken;
  }

  Frame Paint(float width = 200, float height = 100, float scale = 1) {
    Frame frame{.scale = scale};
    root.Paint({.width = width, .height = height}, frame);
    return frame;
  }

  CountingProvider fonts;
  Shaper shaper{fonts};
  int invalidations = 0;
  std::vector<std::string> errors;
  Root root;
};

inline std::vector<GlyphRun> Runs(const Frame& frame) {
  std::vector<GlyphRun> runs;
  for (const FrameItem& item : frame.items) {
    if (const auto* run = std::get_if<GlyphRun>(&item)) {
      runs.push_back(*run);
    }
  }
  return runs;
}

inline Size TextSize(const std::string& text, std::optional<float> width = std::nullopt) {
  Shaper shaper(TestFonts());
  const auto layout = TextLayout::Create(shaper, text, {.size = style::kTextSize}, width);
  REQUIRE(layout.has_value());
  return layout->size();
}

}  // namespace mimikit

#endif  // MIMIKIT_TESTS_UI_TEST_HPP_
