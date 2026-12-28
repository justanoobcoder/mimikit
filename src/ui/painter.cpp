#include "ui/painter.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <utility>
#include <variant>

#include "ui/style.hpp"

namespace mimikit {

void Painter::PushClip(const Rect& area, Point offset) {
  const State& outer = states_.back();
  Push({.clip = Intersect(Shown(area), outer.clip),
        .round = outer.round,
        .offset = {.x = outer.offset.x + Pixel(offset.x), .y = outer.offset.y + Pixel(offset.y)}});
}

void Painter::PushRoundClip(const Rect& area, const Corners& corners) {
  State inner = states_.back();
  const Rect shown = Shown(area);
  inner.clip = Intersect(shown, inner.clip);
  if (corners != Corners{}) {
    inner.round = {.rect = shown, .corners = corners};
  }
  Push(inner);
}

void Painter::Push(const State& inner) {
  states_.push_back(inner);
  frame_.items.emplace_back(SetClip{.rect = inner.clip, .round = inner.round});
}

void Painter::PopClip() {
  states_.pop_back();
  SetClip outer;
  if (states_.size() > 1) {
    outer.rect = states_.back().clip;
    outer.round = states_.back().round;
  }
  frame_.items.emplace_back(outer);
}

void Painter::PushOpacity(const Rect& area, float opacity) {
  PushClip(area, {});
  frame_.items.emplace_back(GroupStart{.opacity = opacity});
}

void Painter::PopOpacity() {
  frame_.items.emplace_back(GroupEnd{});
  PopClip();
}

void Painter::PushOffset(Point offset) {
  const State& outer = states_.back();
  // Less the pixels rather than the pixels of less, so that all offsets are rounded alike.
  states_.push_back(
    {.clip = outer.clip,
     .round = outer.round,
     .offset = {.x = outer.offset.x - Pixel(offset.x), .y = outer.offset.y - Pixel(offset.y)}});
}

void Painter::set_on_accent(bool on) {
  on_accent_ = on;
  ChooseTheme();
}

void Painter::ChooseTheme() {
  if (on_accent_ && !accent_theme_) {
    accent_theme_ = OnAccent(themes_.window);
  }
  theme_ = on_sidebar_ ? &*themes_.sidebar : &themes_.window;
  if (on_accent_) {
    theme_ = &*accent_theme_;
  }
  text_color_ = theme_->text;
}

void Painter::AddOnTop(std::function<void(Painter&)> paint) {
  on_top_.push_back(
    {.on_sidebar = on_sidebar_, .offset = states_.back().offset, .paint = std::move(paint)});
}

void Painter::PaintOnTop(size_t kept) {
  if (on_top_.size() == kept) {
    return;
  }
  const bool outer_sidebar = on_sidebar_;
  const Color outer_text = text_color_;
  // What the frame is limited to now: that of a group, or the window.
  const State outer = states_.back();
  // By index: what is drawn may add more.
  for (size_t i = kept; i < on_top_.size(); ++i) {
    const OnTop item = std::move(on_top_[i]);
    states_.push_back({.clip = outer.clip, .round = outer.round, .offset = item.offset});
    on_sidebar_ = item.on_sidebar;
    ChooseTheme();
    item.paint(*this);
    states_.pop_back();
  }
  on_top_.resize(kept);
  on_sidebar_ = outer_sidebar;
  ChooseTheme();
  text_color_ = outer_text;
}

OnSidebar::OnSidebar(Painter& painter, const std::optional<ThemedColor>& fill)
    : painter_(painter),
      outer_text_(painter.text_color_),
      changed_(painter.themes_.sidebar && !painter.on_accent_ && !painter.on_sidebar_ &&
               fill == ThemedColor(ThemeColor::kSidebar)) {
  if (changed_) {
    painter.on_sidebar_ = true;
    painter.ChooseTheme();
  }
}

OnSidebar::~OnSidebar() {
  if (changed_) {
    painter_.on_sidebar_ = false;
    painter_.ChooseTheme();
    painter_.set_text_color(outer_text_);
  }
}

OnFill::OnFill(Painter& painter, const std::optional<ThemedColor>& fill,
               const std::optional<ThemedColor>& end)
    : painter_(painter), outer_(painter.fill_) {
  if (!fill) {
    return;
  }
  const Theme& theme = painter.theme();
  const auto of_app = [](const ThemedColor& color) {
    return std::holds_alternative<Color>(color.value());
  };
  Color color = Resolve(theme, *fill);
  if (end) {
    color = Mix(color, Resolve(theme, *end), 0.5F);
  }
  const float part = std::exchange(color.alpha, 1.0F);
  painter.fill_ = {
    .seen = Mix(painter.below(), color, part),
    .of_app = of_app(*fill) || (end && of_app(*end)) || (part < 1 && painter.fill()),
    .on_accent = painter.on_accent_,
  };
}

OnFill::~OnFill() { painter_.fill_ = outer_; }

bool Painter::Visible(const Rect& rect) const {
  return !IsEmpty(Intersect(Shown(rect), states_.back().clip));
}

void Painter::DrawRect(RoundedRect rect) {
  rect.rect = Shown(rect.rect);
  frame_.items.emplace_back(rect);
}

void Painter::DrawSeparator(Point start, float width, Color color) {
  Rect line = Shown({.x = start.x, .y = start.y, .width = width});
  line.height = Thickness(style::kSeparatorWidth);
  frame_.items.emplace_back(RoundedRect{.rect = line, .fill = color});
}

void Painter::DrawVerticalSeparator(Point start, float height, Color color) {
  Rect line = Shown({.x = start.x, .y = start.y, .height = height});
  line.width = Thickness(style::kSeparatorWidth);
  frame_.items.emplace_back(RoundedRect{.rect = line, .fill = color});
}

void Painter::DrawStroke(Stroke stroke) {
  stroke.from = Scrolled(stroke.from);
  stroke.to = Scrolled(stroke.to);
  frame_.items.emplace_back(stroke);
}

void Painter::DrawPicture(std::shared_ptr<const Bitmap> bitmap, const Rect& rect, Color color,
                          RoundedClip clip) {
  clip.rect = Shown(clip.rect);
  frame_.items.emplace_back(
    Picture{.bitmap = std::move(bitmap), .rect = Shown(rect), .color = color, .clip = clip});
}

void Painter::DrawRingAround(const Rect& rect, float radius) {
  constexpr float kSpace = style::kToggleRingSpace;
  DrawRect({.rect = {.x = rect.x - kSpace,
                     .y = rect.y - kSpace,
                     .width = rect.width + (2 * kSpace),
                     .height = rect.height + (2 * kSpace)},
            .radius = radius + kSpace,
            .border_width = style::kRingWidth,
            .border_color = theme().ring});
}

void Painter::DrawDownArrow(Point tip, Color color) {
  for (const float side : {-style::kArrowSize, style::kArrowSize}) {
    DrawStroke({.from = {.x = tip.x + side, .y = tip.y - style::kArrowSize},
                .to = tip,
                .width = style::kArrowWidth,
                .color = color});
  }
}

void Painter::DrawTick(const Rect& box, Color color) {
  const auto at = [&box](float x, float y) {
    return Point{.x = box.x + (box.width * x), .y = box.y + (box.height * y)};
  };
  const Point corner = at(0.42F, 0.70F);
  DrawStroke({.from = at(0.22F, 0.50F), .to = corner, .width = style::kTickWidth, .color = color});
  DrawStroke({.from = corner, .to = at(0.78F, 0.32F), .width = style::kTickWidth, .color = color});
}

void Painter::DrawText(const TextLayout& layout, Point origin, Color color) {
  DrawGlyphRuns(layout, origin, color);
}

void Painter::DrawText(const TextLayout& layout, Point origin,
                       std::span<const TextColorRun> colors) {
  DrawGlyphRuns(layout, origin, colors);
}

void Painter::DrawText(const DocumentLayout& layout, Point origin, Color color) {
  DrawGlyphRuns(layout, origin, color);
}

template <typename Layout, typename Colors>
void Painter::DrawGlyphRuns(const Layout& layout, Point origin, const Colors& colors) {
  const Point shown = Scrolled(origin);
  const Rect& clip = states_.back().clip;
  for (GlyphRun& run : layout.GlyphRuns(shown, colors, clip.y, clip.y + clip.height)) {
    frame_.items.emplace_back(std::move(run));
  }
}

Point Painter::Scrolled(Point point) const {
  const Point offset = states_.back().offset;
  return {.x = point.x - (offset.x / frame_.scale), .y = point.y - (offset.y / frame_.scale)};
}

Rect Painter::Snapped(const Rect& rect, Point offset) const {
  const float left = Pixel(rect.x) - offset.x;
  const float top = Pixel(rect.y) - offset.y;
  return {.x = left / frame_.scale,
          .y = top / frame_.scale,
          .width = (Pixel(rect.x + rect.width) - offset.x - left) / frame_.scale,
          .height = (Pixel(rect.y + rect.height) - offset.y - top) / frame_.scale};
}

// Not std::round, which goes away from zero: a half must go the same way on both sides of it.
float Painter::Pixel(float length) const { return std::floor((length * frame_.scale) + 0.5F); }

}  // namespace mimikit
