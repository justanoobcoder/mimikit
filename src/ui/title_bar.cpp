#include "ui/title_bar.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>

#include "ui/pressable.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"

namespace mimikit {

namespace {

enum class ButtonAction : uint8_t { kMinimize, kMaximize, kClose };

constexpr int kTitleWeight = 600;

}  // namespace

// A button of the title bar, which has its icon and no focus. Its label is its tooltip too.
class TitleBarButton final : public Pressable {
 public:
  explicit TitleBarButton(ButtonAction action) : Pressable(Role::kButton, false), action_(action) {}

  ButtonAction action() const { return action_; }

  // Calls it `label` and, for maximizing, shows the icon of restoring if `restores`.
  void Show(const std::string& label, bool restores) {
    restores_ = restores;
    if (label != label_) {
      label_ = label;
      TooltipChanged();
    }
  }

  bool focusable() const override { return false; }
  bool PressMovesFocus(Point /*point*/) const override { return false; }
  CursorShape cursor(Point /*point*/) const override { return CursorShape::kDefault; }
  const std::string* tooltip() const override { return &label_; }

  void Describe(AccessibleNode& node) const override {
    Pressable::Describe(node);
    node.name = label_;
  }

  void Paint(Painter& painter) override;

 protected:
  void OnClick() override;
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {.width = style::kTitleButtonSize, .height = style::kTitleButtonSize};
  }

 private:
  const ButtonAction action_;
  bool restores_ = false;
  std::string label_;
};

void TitleBarButton::Paint(Painter& painter) {
  PaintBehind(painter, look().state);
  const Theme& theme = painter.theme();
  // The bar tells its buttons by the text color whether the window is active.
  const Color color = painter.text_color();
  const Point center{.x = bounds().x + (bounds().width / 2),
                     .y = bounds().y + (bounds().height / 2)};
  constexpr float kHalf = style::kTitleIconSize / 2;
  const auto line = [&](float from_x, float from_y, float to_x, float to_y) {
    painter.DrawStroke({.from = {.x = center.x + from_x, .y = center.y + from_y},
                        .to = {.x = center.x + to_x, .y = center.y + to_y},
                        .width = style::kTitleIconWidth,
                        .color = color});
  };
  const auto square = [&](float x, float y, float side) {
    painter.DrawRect({.rect = {.x = center.x + x, .y = center.y + y, .width = side, .height = side},
                      .radius = 1,
                      .fill = Faded(theme.background, 0),
                      .border_width = style::kTitleIconWidth,
                      .border_color = color});
  };
  switch (action_) {
    case ButtonAction::kMinimize:
      line(-kHalf, 0, kHalf, 0);
      break;
    case ButtonAction::kMaximize: {
      if (!restores_) {
        square(-kHalf, -kHalf, style::kTitleIconSize);
        break;
      }
      // Two squares, of which the back one shows above and to the right of the front one.
      constexpr float kShift = 2;
      constexpr float kInset = style::kTitleIconWidth / 2;
      constexpr float kLeft = -kHalf + kShift + kInset;
      constexpr float kTop = -kHalf + kInset;
      constexpr float kRight = kHalf - kInset;
      constexpr float kBottom = kHalf - kShift - kInset;
      square(-kHalf, -kHalf + kShift, style::kTitleIconSize - kShift);
      line(kLeft, kTop, kRight, kTop);
      line(kRight, kTop, kRight, kBottom);
      line(kLeft, kTop, kLeft, -kHalf + kShift);
      line(kHalf - kShift, kBottom, kRight, kBottom);
      break;
    }
    case ButtonAction::kClose:
      line(-kHalf, -kHalf, kHalf, kHalf);
      line(-kHalf, kHalf, kHalf, -kHalf);
      break;
  }
}

void TitleBarButton::OnClick() {
  Root* const root = FindRoot();
  if (root == nullptr) {
    return;
  }
  switch (action_) {
    case ButtonAction::kMinimize:
      root->MinimizeWindow();
      break;
    case ButtonAction::kMaximize:
      root->ToggleMaximized();
      break;
    case ButtonAction::kClose:
      root->CloseWindow();
      break;
  }
}

namespace {

bool Shows(const WindowFrameState& frame, ButtonAction action) {
  switch (action) {
    case ButtonAction::kMinimize:
      return frame.can_minimize;
    case ButtonAction::kMaximize:
      return frame.can_maximize;
    case ButtonAction::kClose:
      return true;
  }
  return false;
}

const std::string& Label(const TitleBarLabels& labels, ButtonAction action, bool restores) {
  switch (action) {
    case ButtonAction::kMinimize:
      return labels.minimize;
    case ButtonAction::kMaximize:
      return restores ? labels.restore : labels.maximize;
    case ButtonAction::kClose:
      break;
  }
  return labels.close;
}

// Returns `left` or `right` if a resize drags that side too, and else `middle`.
WindowEdge Corner(const EdgeSet& at, WindowEdge left, WindowEdge middle, WindowEdge right) {
  if (at.left) {
    return left;
  }
  return at.right ? right : middle;
}

}  // namespace

TitleBar::TitleBar() : Widget(Role::kGroup) {
  constexpr std::array kActions{ButtonAction::kMinimize, ButtonAction::kMaximize,
                                ButtonAction::kClose};
  for (size_t i = 0; i < buttons_.size(); ++i) {
    auto button = std::make_unique<TitleBarButton>(kActions[i]);
    buttons_[i] = button.get();
    Append(std::move(button));
  }
}

void TitleBar::Show(const WindowFrameState& frame, std::string_view title,
                    const TitleBarLabels& labels) {
  const bool new_title = title != title_;
  const bool new_buttons =
    frame.can_minimize != frame_.can_minimize || frame.can_maximize != frame_.can_maximize;
  const bool new_look = frame.active != frame_.active || frame.maximized != frame_.maximized ||
                        frame.resizable != frame_.resizable;
  for (TitleBarButton* button : buttons_) {
    const ButtonAction action = button->action();
    // What goes may be under the pointer.
    if (Root* const root = FindRoot(); root != nullptr && !Shows(frame, action)) {
      root->Detach(*button);
    }
    const bool restores = action == ButtonAction::kMaximize && frame.maximized;
    button->Show(Label(labels, action, restores), restores);
  }
  frame_ = frame;
  if (new_title) {
    title_ = title;
    prepared_.reset();
  }
  if (new_title || new_buttons) {
    RequestLayout();
  } else if (new_look) {
    RequestPaint();
  }
}

void TitleBar::Paint(Painter& painter) {
  const Theme& theme = painter.theme();
  painter.DrawRect({.rect = bounds(), .fill = theme.background});
  painter.DrawSeparator(
    {.x = bounds().x,
     .y = bounds().y + bounds().height - painter.Thickness(style::kSeparatorWidth)},
    bounds().width, theme.border);
  const Color before = painter.text_color();
  painter.set_text_color(frame_.active ? theme.text : theme.secondary_text);
  if (layout_) {
    painter.DrawText(*layout_, title_at_, painter.text_color());
  }
  Widget::Paint(painter);
  painter.set_text_color(before);
}

void TitleBar::PaintBorder(Painter& painter, Size window) const {
  if (frame_.maximized) {
    return;
  }
  const Color color = painter.theme().border;
  const float thickness = painter.Thickness(style::kSeparatorWidth);
  if (frame_.resizable.top) {
    painter.DrawSeparator({}, window.width, color);
  }
  if (frame_.resizable.bottom) {
    painter.DrawSeparator({.y = window.height - thickness}, window.width, color);
  }
  if (frame_.resizable.left) {
    painter.DrawVerticalSeparator({}, window.height, color);
  }
  if (frame_.resizable.right) {
    painter.DrawVerticalSeparator({.x = window.width - thickness}, window.height, color);
  }
}

void TitleBar::AddAccessibleNodes(AccessibleTreeBuilder& builder) const {
  for (const TitleBarButton* button : buttons_) {
    if (Shows(frame_, button->action())) {
      builder.Add(*button, 0);
    }
  }
}

Widget* TitleBar::FindButton(uint64_t id) const {
  const auto* const found = std::ranges::find_if(buttons_, [&](const TitleBarButton* button) {
    return button->id() == id && Shows(frame_, button->action());
  });
  return found != buttons_.end() ? *found : nullptr;
}

void TitleBar::OnPointer(const PointerEvent& event) {
  Root* const root = FindRoot();
  if (root == nullptr) {
    return;
  }
  const bool primary = event.button == PointerButton::kPrimary;
  switch (event.action) {
    case PointerAction::kPress:
      if (primary && event.clicks == 2 && frame_.can_maximize) {
        root->ToggleMaximized();
      } else if (primary) {
        press_ = event.position;
      } else if (event.button == PointerButton::kSecondary && frame_.has_menu) {
        press_.reset();
        root->ShowWindowMenu(event.position);
      }
      break;
    case PointerAction::kMove:
      if (press_ && std::hypot(event.position.x - press_->x, event.position.y - press_->y) >=
                      style::kDragThreshold) {
        press_.reset();
        root->StartMove();
      }
      break;
    case PointerAction::kRelease:
      if (primary) {
        press_.reset();
      }
      break;
    case PointerAction::kLeave:
      press_.reset();
      break;
  }
}

Size TitleBar::OnMeasure(const Constraints& constraints, LayoutContext& /*context*/) {
  return {.width = constraints.min.width, .height = style::kTitleBarHeight};
}

void TitleBar::OnArrange(LayoutContext& context) {
  constexpr float kSize = style::kTitleButtonSize;
  float right = bounds().x + bounds().width;
  for (size_t i = buttons_.size(); i-- > 0;) {
    TitleBarButton* const button = buttons_[i];
    Rect place{};
    if (Shows(frame_, button->action())) {
      right -= style::kTitleButtonGap + kSize;
      place = {.x = right,
               .y = bounds().y + ((bounds().height - kSize) / 2),
               .width = kSize,
               .height = kSize};
    }
    button->Arrange(place, context);
  }

  layout_.reset();
  if (title_.empty()) {
    return;
  }
  if (!prepared_) {
    auto prepared = PreparedText::Create(
      context.shaper, title_, {.font = {.weight = kTitleWeight}, .size = style::kTextSize});
    if (!prepared) {
      context.error = prepared.error();
      return;
    }
    prepared_ = std::move(*prepared);
  }
  const float least = bounds().x + style::kTitlePaddingX;
  const float room = right - style::kTitlePaddingX - least;
  if (room <= 0) {
    return;
  }
  layout_ = prepared_->Wrap(std::min(prepared_->natural_width(), room), 1);
  const Size size = layout_->size();
  const float centered = bounds().x + ((bounds().width - size.width) / 2);
  title_at_ = {.x = std::clamp(centered, least, std::max(least + room - size.width, least)),
               .y = bounds().y + ((bounds().height - size.height) / 2)};
}

std::optional<WindowEdge> ResizeEdgeAt(const WindowFrameState& frame, Size window, Point point) {
  if (frame.maximized || window.width <= 0 || window.height <= 0) {
    return std::nullopt;
  }
  const EdgeSet& can = frame.resizable;
  const auto near = [&window, &point, &can](float zone) {
    return EdgeSet{.top = can.top && point.y < zone,
                   .bottom = can.bottom && point.y >= window.height - zone,
                   .left = can.left && point.x < zone,
                   .right = can.right && point.x >= window.width - zone};
  };
  EdgeSet at = near(style::kResizeZone);
  const EdgeSet corner = near(style::kResizeCornerZone);
  // Near a corner, an edge stands for both.
  if (at.top || at.bottom) {
    at.left = corner.left;
    at.right = corner.right;
  }
  if (at.left || at.right) {
    at.top = at.top || corner.top;
    at.bottom = at.bottom || corner.bottom;
  }
  if (at.top) {
    return Corner(at, WindowEdge::kTopLeft, WindowEdge::kTop, WindowEdge::kTopRight);
  }
  if (at.bottom) {
    return Corner(at, WindowEdge::kBottomLeft, WindowEdge::kBottom, WindowEdge::kBottomRight);
  }
  if (at.left) {
    return WindowEdge::kLeft;
  }
  return at.right ? std::optional(WindowEdge::kRight) : std::nullopt;
}

CursorShape ResizeCursor(WindowEdge edge) {
  switch (edge) {
    case WindowEdge::kTop:
    case WindowEdge::kBottom:
      return CursorShape::kResizeVertical;
    case WindowEdge::kLeft:
    case WindowEdge::kRight:
      return CursorShape::kResizeHorizontal;
    case WindowEdge::kTopLeft:
    case WindowEdge::kBottomRight:
      return CursorShape::kResizeDiagonalDown;
    case WindowEdge::kTopRight:
    case WindowEdge::kBottomLeft:
      return CursorShape::kResizeDiagonalUp;
  }
  return CursorShape::kDefault;
}

}  // namespace mimikit
