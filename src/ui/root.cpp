#include "ui/root.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "mimikit/signal.hpp"
#include "ui/painter.hpp"

namespace mimikit {
namespace {

// Whether `widget`, which may be null, is `top` or below it.
bool IsWithin(const Widget* widget, const Widget& top) {
  while (widget != nullptr && widget != &top) {
    widget = widget->parent();
  }
  return widget != nullptr;
}

// Adds the widgets of the tree at `widget` in tree order.
void CollectTree(Widget& widget, std::vector<Widget*>& list) {
  list.push_back(&widget);
  for (const std::unique_ptr<Widget>& child : widget.children()) {
    CollectTree(*child, list);
  }
}

// Scrolls everything around `widget` so that it can be seen.
void ScrollIntoView(const Widget& widget) {
  Rect area = widget.bounds();
  for (Widget* above = widget.parent(); above != nullptr; above = above->parent()) {
    area = above->Reveal(area);
  }
}

}  // namespace

Root::Root(Shaper& shaper, RootHost& host, Element content)
    : shaper_(shaper), host_(host), content_(std::move(content).Take()) {
  content_->set_root(this);
}

void Root::OnPointer(const PointerEvent& event) {
  const Batch batch;
  if (event.action == PointerAction::kLeave) {
    pointer_.reset();
    CancelPress();
    UpdateHover();
    return;
  }
  pointer_ = event.position;
  UpdateHover();
  if (event.action == PointerAction::kPress && pressed_ == nullptr) {
    lost_.reset();
    Widget* target = hovered_;
    while (target != nullptr && !target->focusable()) {
      target = target->parent();
    }
    SetFocus(target, false);
    if (event.button == PointerButton::kPrimary) {
      pressed_ = hovered_;
    }
  }
  // The members are read again after each call, which may have removed widgets.
  if (Widget* target = pressed_ != nullptr ? pressed_ : hovered_) {
    PointerEvent local = event;
    local.position = target->FromWindow(event.position);
    target->OnPointer(local);
  }
  if (event.action == PointerAction::kRelease && event.button == PointerButton::kPrimary) {
    pressed_ = nullptr;
    UpdateHover();
  }
}

void Root::OnScroll(const ScrollEvent& event) {
  const Batch batch;
  // Not the hovered widget, which is none while a press is elsewhere.
  for (Widget* widget = content_->HitTest(event.position); widget != nullptr;
       widget = widget->parent()) {
    if (widget->OnScroll(event.delta)) {
      return;
    }
  }
}

void Root::OnKey(const KeyEvent& event) {
  const Batch batch;
  if (event.key == Key::kTab && !HasCommandModifier(event.modifiers)) {
    if (event.pressed) {
      MoveFocus(event.modifiers.shift);
    }
    return;
  }
  for (Widget* widget = focused_; widget != nullptr; widget = widget->parent()) {
    if (widget->OnKey(event)) {
      return;
    }
  }
}

void Root::OnFocusChange(bool focused) {
  const Batch batch;
  window_focused_ = focused;
  if (!focused) {
    CancelPress();
    UpdateHover();
  }
  SetFocus(focused_, ring_);
}

void Root::OnTextInput(const TextInputEdit& edit) {
  const Batch batch;
  if (focused_ != nullptr) {
    focused_->OnTextInput(edit);
  }
}

void Root::OnTextInputLost() {
  const Batch batch;
  if (focused_ != nullptr) {
    focused_->OnTextInputLost();
  }
}

void Root::OnPaste(std::string_view text) {
  const Batch batch;
  if (focused_ != nullptr && focused_->id() == paste_target_) {
    focused_->OnPaste(text);
  }
}

void Root::Paint(Size size, Frame& frame) {
  const Batch batch;
  // What changes before the widgets are painted needs no other frame.
  invalid_ = true;
  LayoutContext context{.shaper = shaper_};
  content_->Arrange({.width = size.width, .height = size.height}, context);
  if (context.error && !error_reported_) {
    error_reported_ = true;
    host_.OnError(*context.error);
  }
  // Layout may have left the focused widget nothing to do with it, as a Scroll that now fits.
  if (focused_ != nullptr && !focused_->focusable()) {
    LoseFocus();
  }
  if (std::exchange(reveal_focus_, false) && focused_ != nullptr) {
    ScrollIntoView(*focused_);
    // A ListView may now show rows that it has not arranged.
    content_->Arrange({.width = size.width, .height = size.height}, context);
  }
  // Layout or scrolling may have moved another widget under the pointer.
  UpdateHover();
  invalid_ = false;
  frame.background = theme_.background;
  Painter painter(frame, size, theme_);
  content_->Paint(painter);
}

void Root::set_theme(const Theme& theme) {
  if (theme != theme_) {
    theme_ = theme;
    Invalidate();
  }
}

void Root::Invalidate() {
  if (!invalid_) {
    invalid_ = true;
    host_.Invalidate();
  }
}

void Root::TextInputChanged(const Widget& widget, TextChangeCause cause) {
  if (&widget == focused_) {
    host_.TextInputChanged(cause);
  }
}

void Root::RevealFocus(const Widget& widget) {
  if (&widget == focused_) {
    reveal_focus_ = true;
    Invalidate();
  }
}

void Root::SetClipboard(std::string text) { host_.SetClipboard(std::move(text)); }

void Root::RequestPaste(const Widget& widget) {
  paste_target_ = widget.id();
  host_.RequestPaste();
}

bool Root::HasFocusWithin(const Widget& top) const { return IsWithin(focused_, top); }

void Root::DropInput(const Widget& top) {
  if (IsWithin(pressed_, top)) {
    CancelPress();
  }
  if (IsWithin(focused_, top)) {
    LoseFocus();
  }
}

void Root::Detach(const Widget& top) {
  DropInput(top);
  if (IsWithin(hovered_, top)) {
    SetHover(nullptr);
  }
}

void Root::UpdateHover() {
  Widget* hit = pointer_ ? content_->HitTest(*pointer_) : nullptr;
  if (pressed_ != nullptr && hit != pressed_) {
    hit = nullptr;
  }
  SetHover(hit);
  // A press keeps the shape of its widget, also while the pointer is outside of it.
  const Widget* shaping = pressed_ != nullptr ? pressed_ : hovered_;
  const CursorShape cursor = shaping != nullptr ? shaping->cursor() : CursorShape::kDefault;
  if (cursor != cursor_) {
    cursor_ = cursor;
    host_.SetCursor(cursor);
  }
}

void Root::SetHover(Widget* widget) {
  if (widget == hovered_) {
    return;
  }
  Widget* old = std::exchange(hovered_, widget);
  if (old != nullptr) {
    old->OnHover(false);
  }
  if (hovered_ != nullptr) {
    hovered_->OnHover(true);
  }
}

void Root::SetFocus(Widget* widget, bool ring) {
  ring_ = ring;
  Widget* old = std::exchange(focused_, widget);
  if (old != nullptr && old != widget) {
    old->OnFocusChange(false, false);
  }
  // After the old field has ended its composition.
  TextInputClient* client = focused_ != nullptr ? focused_->text_input() : nullptr;
  if (client != text_input_) {
    text_input_ = client;
    host_.SetTextInput(client);
  }
  if (focused_ != nullptr) {
    focused_->OnFocusChange(window_focused_, window_focused_ && ring_);
  }
}

void Root::LoseFocus() {
  std::vector<Widget*> tree;
  CollectTree(*content_, tree);
  Place place{.id = focused_->id()};
  for (const Widget* widget : tree) {
    if (widget == focused_) {
      break;
    }
    place.before.push_back(widget->id());
  }
  std::ranges::sort(place.before);
  lost_ = std::move(place);
  SetFocus(nullptr, false);
}

void Root::MoveFocus(bool backwards) {
  // What changed since the last Paint may not have been told to the focus yet.
  if (focused_ != nullptr && !focused_->focusable()) {
    LoseFocus();
  }
  std::vector<Widget*> tree;
  CollectTree(*content_, tree);
  std::vector<Widget*> list;  // The focusable ones.
  size_t after = 0;           // How many of them are not after the place where the focus was lost.
  for (Widget* widget : tree) {
    if (widget->focusable()) {
      list.push_back(widget);
    }
    if (lost_ && std::ranges::binary_search(lost_->before, widget->id())) {
      after = list.size();
    }
  }
  if (list.empty()) {
    return;
  }
  const size_t count = list.size();
  const size_t step = backwards ? count - 1 : 1;
  const auto current = static_cast<size_t>(std::ranges::find(list, focused_) - list.begin());
  size_t next = 0;
  if (current < count) {
    next = (current + step) % count;
  } else {
    // Without a lost place, `after` is 0, and these are the two ends.
    next = (after + (backwards ? count - 1 : 0)) % count;
    // The widget that lost the focus may take it again, but is the last to be asked.
    if (lost_ && list[next]->id() == lost_->id) {
      next = (next + step) % count;
    }
  }
  lost_.reset();
  SetFocus(list[next], true);
  focused_->OnTabFocus();
  reveal_focus_ = true;
  // Also when the focus stayed where it was, out of sight.
  Invalidate();
}

void Root::CancelPress() {
  if (Widget* widget = std::exchange(pressed_, nullptr)) {
    widget->OnPointer({.action = PointerAction::kLeave});
  }
}

}  // namespace mimikit
