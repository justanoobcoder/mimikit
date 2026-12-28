#ifndef MIMIKIT_UI_PAINTER_HPP_
#define MIMIKIT_UI_PAINTER_HPP_

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"
#include "scene/bitmap.hpp"
#include "scene/frame.hpp"
#include "text/document_layout.hpp"
#include "text/text_layout.hpp"
#include "ui/theme.hpp"

namespace mimikit {

// What widgets draw with: appends to a frame, back to front.
class Painter {
 public:
  // `frame` must have its scale, and it and `themes` outlive the painter. `size` is that of the
  // window, and `now` the time that animations go by.
  Painter(Frame& frame, Size size, const Themes& themes, std::chrono::steady_clock::time_point now)
      : frame_(frame),
        themes_(themes),
        theme_(&themes.window),
        now_(now),
        text_color_(themes.window.text),
        states_{{.clip = {.width = size.width, .height = size.height}}} {}

  // It points into itself.
  Painter(const Painter&) = delete;
  Painter& operator=(const Painter&) = delete;

  // The theme, or its colors on a sidebar or the accent, see OnSidebar and set_on_accent. Stays
  // valid when that changes.
  const Theme& theme() const { return *theme_; }
  // Whether what is drawn lies on a fill in the accent color: theme() and text_color() are then
  // those of OnAccent. A widget that sets it for its children sets it back, before the text color.
  bool on_accent() const { return on_accent_; }
  void set_on_accent(bool on);
  // The same for the whole frame. A widget that is not finished moving calls Widget::RequestPaint
  // while it paints, and gets the next frame once this one was shown.
  std::chrono::steady_clock::time_point now() const { return now_; }
  // The color of a Text that the app gave none. A widget that sets it for its children sets it
  // back.
  Color text_color() const { return text_color_; }
  void set_text_color(Color color) { text_color_ = color; }
  // The opaque color that is below what is drawn, also one of the theme, as far as a Box filled it.
  // Elsewhere, such as in a dialog or on a selected row, the background of theme().
  Color below() const {
    return fill_.on_accent == on_accent_ ? fill_.seen.value_or(theme_->background)
                                         : theme_->background;
  }
  // The opaque color of the app that what is drawn lies on, see OnFill. None on those of theme().
  std::optional<Color> fill() const {
    return fill_.on_accent == on_accent_ && fill_.of_app ? fill_.seen : std::nullopt;
  }

  // Until the matching PopClip, draws only within `area` and the clips around it, and shows
  // everything `offset` further up and left than it says, in whole physical pixels.
  void PushClip(const Rect& area, Point offset);
  // The same without an offset, and cuts off at round corners too. Of round clips in each other,
  // only the corners of the innermost one cut.
  void PushRoundClip(const Rect& area, const Corners& corners);
  void PopClip();
  // Until the matching PopOpacity, draws only within `area` as PushClip does, and shows all of it
  // as one, translucent by `opacity`. See GroupStart for what it costs.
  void PushOpacity(const Rect& area, float opacity);
  void PopOpacity();
  // Until the matching PopOffset, shows everything `offset` further down and right than it says, in
  // whole physical pixels, within the same clip.
  void PushOffset(Point offset);
  void PopOffset() { states_.pop_back(); }
  // Has `paint` called by PaintOnTop, with the offset of now but without the clips: for what is
  // drawn over the widgets around it.
  void AddOnTop(std::function<void(Painter&)> paint);
  // Draws what was added after the first `kept`. For the Root, after each tree, and for a part that
  // is translucent as one, whose lifted widgets are too.
  void PaintOnTop(std::size_t kept = 0);
  // How many were added and are not drawn yet.
  std::size_t on_top() const { return on_top_.size(); }
  // Physical pixels per logical one.
  float scale() const { return frame_.scale; }
  // Whether anything drawn within `rect` could be seen.
  bool Visible(const Rect& rect) const;

  // Returns `rect` with its edges on the nearest physical pixels, as DrawRect moves them, for what
  // is placed inside one.
  Rect Snapped(const Rect& rect) const { return Snapped(rect, {}); }
  // Draws a rectangle with its edges moved to the nearest physical pixels, so that they are sharp
  // at any scale. Rectangles that share an edge still do.
  void DrawRect(RoundedRect rect);
  // Returns `length` in whole physical pixels, at least one, for a line as thick at any place.
  float Thickness(float length) const { return std::max(Pixel(length), 1.0F) / frame_.scale; }
  // Draws a thin horizontal line down from `start`, as thick at any place.
  void DrawSeparator(Point start, float width, Color color);
  // The same, to the right of `start` and downwards.
  void DrawVerticalSeparator(Point start, float height, Color color);
  // Draws `stroke`. Its ends are not moved to pixels, so that its direction stays what it says.
  void DrawStroke(Stroke stroke);
  // Draws `bitmap` over `rect`, with its edges moved as by DrawRect: one of the size of
  // Snapped(rect) in physical pixels is drawn pixel by pixel. See Picture for `color`. The edges of
  // `clip` are moved in the same way.
  void DrawPicture(std::shared_ptr<const Bitmap> bitmap, const Rect& rect, Color color = {},
                   RoundedClip clip = {});
  // Draws the focus ring around the box, pill or knob `rect`, whose corners have `radius`. It takes
  // style::kToggleRingSpace on each side.
  void DrawRingAround(const Rect& rect, float radius);
  // Draws the arrow of a Select or a MenuButton, which points down to `tip`.
  void DrawDownArrow(Point tip, Color color);
  // Draws a tick that fits into `box`, such as that of a Checkbox.
  void DrawTick(const Rect& box, Color color);
  // Draws `layout` with its top left corner at `origin`, which is not moved: the renderer puts the
  // glyphs on pixels itself. Lines far outside of the clip are left out.
  void DrawText(const TextLayout& layout, Point origin, Color color);
  void DrawText(const TextLayout& layout, Point origin, std::span<const TextColorRun> colors);
  void DrawText(const DocumentLayout& layout, Point origin, Color color);

 private:
  friend class OnFill;
  friend class OnSidebar;

  struct State {
    Rect clip{};  // In window coordinates.
    std::optional<SetClip::Round> round{};
    Point offset{};  // Of all of them together, in whole physical pixels.
  };
  struct Fill {
    std::optional<Color> seen{};  // Without one, the background of the theme.
    bool of_app = false;          // Not only colors of the theme, which suit each other.
    bool on_accent = false;       // What on_accent() was: a selected row covers what is below it.
  };
  struct OnTop {
    bool on_sidebar = false;
    Point offset{};
    std::function<void(Painter&)> paint{};
  };

  // Has theme() and text_color() be those of what is drawn on now.
  void ChooseTheme();
  // Begins the clip of `inner`.
  void Push(const State& inner);
  // As DrawText, for all of its kinds.
  template <typename Layout, typename Colors>
  void DrawGlyphRuns(const Layout& layout, Point origin, const Colors& colors);
  // Returns `rect` on whole physical pixels, `offset` of them further up and left. Its edges are
  // rounded before the offset is taken off, so that it keeps its size while it scrolls.
  Rect Snapped(const Rect& rect, Point offset) const;
  // Returns `rect` where it is shown in the window.
  Rect Shown(const Rect& rect) const { return Snapped(rect, states_.back().offset); }
  // Returns where `point` is shown in the window, without moving it to a pixel.
  Point Scrolled(Point point) const;
  // Returns the physical pixel edge nearest to the logical `length`.
  float Pixel(float length) const;

  Frame& frame_;
  const Themes& themes_;
  std::optional<Theme> accent_theme_;  // Made when it is first needed.
  const Theme* theme_;                 // One of those of `themes_`, or `accent_theme_`.
  bool on_sidebar_ = false;            // Of a sidebar that has a theme. Also below a selected row.
  bool on_accent_ = false;
  std::chrono::steady_clock::time_point now_;
  Color text_color_;
  Fill fill_;
  std::vector<State> states_;  // The window, then one for each clip or offset.
  std::vector<OnTop> on_top_;
};

// While it exists, and if `fill` is ThemeColor::kSidebar, theme() and text_color() of `painter` are
// those of what lies on a sidebar, for an app that gave that a text color. Not in a selected row.
class OnSidebar {
 public:
  OnSidebar(Painter& painter, const std::optional<ThemedColor>& fill);
  OnSidebar(const OnSidebar&) = delete;
  OnSidebar& operator=(const OnSidebar&) = delete;
  ~OnSidebar();

 private:
  Painter& painter_;
  const Color outer_text_;
  const bool changed_;
};

// While it exists, and if there is a `fill`, Painter::fill() is what that shows, also if it is
// translucent. `end` is that of a gradient, which counts as the color in its middle.
class OnFill {
 public:
  OnFill(Painter& painter, const std::optional<ThemedColor>& fill,
         const std::optional<ThemedColor>& end);
  OnFill(const OnFill&) = delete;
  OnFill& operator=(const OnFill&) = delete;
  ~OnFill();

 private:
  Painter& painter_;
  const Painter::Fill outer_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_PAINTER_HPP_
