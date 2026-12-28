#include "ui/root.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <memory>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "mimikit/signal.hpp"
#include "text/unicode.hpp"
#include "ui/accessible_tree.hpp"
#include "ui/focus_request.hpp"
#include "ui/painter.hpp"
#include "ui/scrolling.hpp"
#include "ui/shortcut_label.hpp"
#include "ui/style.hpp"
#include "ui/tooltip.hpp"

namespace mimikit {
namespace {

// How long a view takes to get where a notch of the wheel scrolls it.
constexpr std::chrono::milliseconds kGlideTime{150};
// The same after the fingers left a touchpad while they moved.
constexpr std::chrono::milliseconds kFlingTime{1000};
// In logical pixels per second: slower fingers were about to rest, and faster ones are held back.
constexpr float kLeastFling = 50;
constexpr float kMostFling = 8000;
// The last bit of it, which is taken in one step, in logical pixels.
constexpr float kFlingRest = 0.5F;
// How far from the edge of a view a drag starts to scroll it, but at most a quarter of its height.
constexpr float kEdgeZone = 32;
// How fast it scrolls there at least, and at the edge and beyond, in logical pixels per second. A
// slower one would draw many frames for each pixel.
constexpr float kLeastEdgeSpeed = 30;
constexpr float kEdgeSpeed = 900;

// How many times as far fingers go along one axis for the other to be left out.
constexpr float kStraight = 2;

// Returns the way of `distance` along `axis`.
Point Along(Axis axis, float distance) {
  return axis == Axis::kHorizontal ? Point{.x = distance} : Point{.y = distance};
}

// Leaves out the axis along which fingers only strayed.
Point Straighten(Point way) {
  if (std::abs(way.x) * kStraight < std::abs(way.y)) {
    way.x = 0;
  } else if (std::abs(way.y) * kStraight < std::abs(way.x)) {
    way.y = 0;
  }
  return way;
}

// How fast a drag held `depth` zones into the edge zone of a view scrolls it, in pixels per second.
// Squared, for a slow start and fine control.
float ZoneSpeed(float depth) {
  depth = std::min(depth, 1.0F);
  return kLeastEdgeSpeed + ((kEdgeSpeed - kLeastEdgeSpeed) * depth * depth);
}

// Adds the widgets of the tree at `widget` in tree order.
void CollectTree(Widget& widget, std::vector<Widget*>& list) {
  list.push_back(&widget);
  for (const std::unique_ptr<Widget>& child : widget.children()) {
    CollectTree(*child, list);
  }
}

// Returns the widget with this id in `list`, or null.
Widget* FindIn(const std::vector<Widget*>& list, uint64_t id) {
  const auto found = std::ranges::find(list, id, &Widget::id);
  return found != list.end() ? *found : nullptr;
}

// Returns whether `event` is the press of a key other than a modifier alone.
bool TypesOrActs(const KeyEvent& event) {
  return event.pressed && (event.key != Key::kUnknown || !event.symbol.empty());
}

// Returns whether a press on `widget`, which may be null, leaves the focus where it is.
bool KeepsFocus(const Widget* widget) {
  while (widget != nullptr && !widget->keeps_focus()) {
    widget = widget->parent();
  }
  return widget != nullptr;
}

// Returns whether the widget with this id is `top` or below it.
bool HasId(const Widget& top, uint64_t id) {
  return top.id() == id ||
         std::ranges::any_of(top.children(), [id](const std::unique_ptr<Widget>& child) {
           return HasId(*child, id);
         });
}

// Returns where `area`, relative to the top left corner of `widget`, is in the window. Without one,
// where the bounds of the widget are.
Rect PlaceOfArea(const Widget& widget, const std::optional<Rect>& area) {
  const Rect& bounds = widget.bounds();
  Rect part = bounds;
  if (area) {
    part = *area;
    part.x += bounds.x;
    part.y += bounds.y;
  }
  return widget.PlaceInWindow(part);
}

// Returns the part of `area` of `widget` that is seen in `window`: cut by all that clips it. Empty
// if none.
Rect SeenPart(const Widget& widget, const std::optional<Rect>& area, const Rect& window) {
  return widget.ClipInWindow(Intersect(PlaceOfArea(widget, area), window));
}

// Scrolls everything around `widget` so that it can be seen: all of it, or in a view that is not
// high or wide enough for that, what of it matters most.
void ScrollIntoView(const Widget& widget) {
  Rect area = widget.bounds();
  Rect focus = widget.FocusArea();
  for (Widget* above = widget.parent(); above != nullptr; above = above->parent()) {
    if (above->clips_children() && area.height > above->bounds().height) {
      area = focus;
    }
    if (above->clips_children() && area.width > above->bounds().width) {
      area.x = focus.x;
      area.width = focus.width;
    }
    area = above->Reveal(area);
    // Where it is in the coordinates of `above`, which has scrolled by now.
    focus.x -= above->scroll_offset().x;
    focus.y -= above->scroll_offset().y;
  }
}

// Whether the key is one that asks for a context menu.
bool AsksForMenu(const KeyEvent& event) {
  // Once for each press: a held key may have been used for something else.
  return !event.repeated && !HasCommandModifier(event.modifiers) &&
         (event.key == Key::kMenu || (event.key == Key::kF10 && event.modifiers.shift));
}

// Returns where a menu that a key asks for at `target` belongs.
Rect MenuAnchor(Widget& target, const Rect& window) {
  if (const TextInputClient* text = target.text_input()) {
    return text->GetCaretRect();
  }
  const Rect& bounds = target.bounds();
  const Rect focus = target.FocusArea();
  if (focus != bounds) {
    const Rect seen = SeenPart(target,
                               Rect{.x = focus.x - bounds.x,
                                    .y = focus.y - bounds.y,
                                    .width = focus.width,
                                    .height = focus.height},
                               window);
    if (!IsEmpty(seen)) {
      return seen;
    }
  } else if (!target.clips_children()) {
    return target.PlaceInWindow(bounds);
  }
  // It can be as large as the screen, with no room for a menu above or below it.
  Rect corner = SeenPart(target, std::nullopt, window);
  if (IsEmpty(corner)) {
    corner = target.PlaceInWindow(target.bounds());
  }
  corner.width = 1;
  corner.height = 1;
  return corner;
}

// Whether a shortcut with `key` is another one with Shift. An ASCII digit or sign is not: which of
// them need Shift depends on the layout.
bool ShiftCounts(const std::string& key) {
  const bool sign =
    key.size() == 1 && key[0] > ' ' && key[0] <= '~' && (key[0] < 'a' || key[0] > 'z');
  return !sign;
}

// Stands for the window where the id of a widget says whose shortcut ran.
constexpr uint64_t kWindowShortcuts = 0;

// Whether a key press is for `shortcut`, and that does something now.
bool IsFor(const KeyEvent& event, const WindowShortcut& shortcut) {
  const std::string_view key = ShortcutKey(event);
  const Shortcut& keys = shortcut.keys;
  const KeyModifiers& held = event.modifiers;
  return event.pressed && !key.empty() && keys.key == key && keys.control == held.control &&
         keys.alt == held.alt && keys.super == held.super &&
         (keys.shift == held.shift || !ShiftCounts(keys.key)) && shortcut.on_press &&
         !shortcut.disabled.get();
}

// Returns whether `widget` is `top` or below it. Unlike Root::IsWithin, not for what is in a dialog
// that belongs to a widget there.
bool IsBelow(const Widget* widget, const Widget& top) {
  while (widget != nullptr && widget != &top) {
    widget = widget->parent();
  }
  return widget != nullptr;
}

}  // namespace

Root::Root(Shaper& shaper, RootHost& host, Element content)
    : shaper_(shaper), host_(host), content_(std::move(content).Take()) {
  content_->set_root(this);
}

void Root::OnPointer(const PointerEvent& event) {
  if (event.action == PointerAction::kPress && !layers_.empty() &&
      HitTest(event.position) == nullptr && !SettleEdit()) {
    const Batch batch;
    pointer_ = event.position;
    UpdateHover();
    return;
  }
  const Batch batch;
  if (event.action == PointerAction::kLeave) {
    pointer_.reset();
    CancelPress();
    fingers_way_ = Point{};  // Nobody tells when they are lifted.
    UpdateHover();
    return;
  }
  pointer_ = event.position;
  UpdateHover();
  const std::optional<WindowEdge> edge = EdgeUnderPointer();
  if (event.action == PointerAction::kPress) {
    ExpireFocusRequests();
    new_focus_.reset();
    StopGlides();  // What is pressed stays under the pointer.
    keyboard_ = false;
    SetTooltip({.spot = FindTooltip()});
    if (swipe_ && swipe_->fingers) {
      EndSwipe(SwipePhase::kCancel);
    }
    // One on the open widget itself waits for the release, as it may start another swipe.
    if (swiped_ != nullptr &&
        (event.button != PointerButton::kPrimary || !IsWithin(hovered_, *swiped_))) {
      CloseSwiped();
    }
  } else if (event.action == PointerAction::kMove && pressed_ == nullptr) {
    RestTooltip();
  } else if (event.action == PointerAction::kMove) {
    SwipeByPointer(event.position);
  }
  // The focus stays where it is for a press on the frame, but a click ends a composition, also as
  // the close button would lose it.
  if (event.action == PointerAction::kPress && focused_ != nullptr &&
      (edge || (bar_ && IsBelow(hovered_, *bar_)))) {
    focused_->FinishEdit();
  }
  // A press at an edge of the window is for resizing it, and nothing else gets it.
  if (event.action == PointerAction::kPress && edge) {
    if (event.button == PointerButton::kPrimary) {
      host_.StartResize(*edge);
    }
    return;
  }
  if (event.action == PointerAction::kPress && pressed_ == nullptr) {
    // From the inside out, as Escape does: a card first, and the layer by the next press.
    bool closed = false;
    for (const Card& card : cards_) {
      if (TakesInput(card) && !IsWithin(hovered_, *card.owner)) {
        closed = card.top->OnPressOutside() || closed;
      }
    }
    if (!closed && hovered_ == nullptr && !layers_.empty() &&
        !IsEmpty(layers_.back().top->bounds())) {  // Not before its first Paint.
      layers_.back().top->OnPressOutside();
    }
  }
  // A press beside a dialog does nothing else, not even take the focus from what is in it.
  if (event.action == PointerAction::kPress && pressed_ == nullptr &&
      (layers_.empty() || hovered_ != nullptr)) {
    const bool used =
      hovered_ == nullptr || hovered_->PressMovesFocus(hovered_->FromWindow(event.position));
    if (used && !KeepsFocus(hovered_)) {
      Widget* target = hovered_;
      bool on_lost = false;
      while (target != nullptr && !target->focusable()) {
        on_lost = on_lost || (lost_ && target->id() == lost_->id);
        target = target->parent();
      }
      // The second press of a double click may find that the first one has disabled the widget.
      if (target != nullptr || !on_lost) {
        lost_.reset();
      }
      SetFocus(target, false, true);
    } else if (used) {
      FinishEdit();  // A list selects at the press, and a menu takes the input method.
    }
    if (event.button == PointerButton::kPrimary) {
      pressed_ = hovered_;
      press_at_ = event.position;
    } else if (event.button == PointerButton::kSecondary && hovered_ != nullptr && used) {
      // A point has no area, which would look like nothing to be seen.
      RequestContextMenu(
        *hovered_,
        {.target = hovered_,
         .by_pointer = true,
         .anchor = {.x = event.position.x, .y = event.position.y, .width = 1, .height = 1}});
    }
  }
  if (event.action == PointerAction::kRelease && pressed_ != nullptr) {
    // As for a shortcut: a click may read or change the text. Not every press moves the focus.
    FinishEdit();
  }
  // The members are read again after each call, which may have removed widgets.
  if (Widget* target = pressed_ != nullptr ? pressed_ : hovered_) {
    PointerEvent local = event;
    local.position = target->FromWindow(event.position);
    target->OnPointer(local);
  }
  if (event.action == PointerAction::kRelease && event.button == PointerButton::kPrimary) {
    Widget* const released = std::exchange(pressed_, nullptr);
    if (swipe_) {
      EndSwipe(SwipePhase::kEnd);
    } else if (released != nullptr && released == swiped_) {
      CloseSwiped();
    }
    UpdateHover();
    TellUseChange(released);
  }
}

void Root::ScalePointer(float factor) {
  for (std::optional<Point>* const place : {&pointer_, &files_, &press_at_}) {
    if (*place) {
      **place = {.x = (*place)->x * factor, .y = (*place)->y * factor};
    }
  }
}

bool Root::OnFilesOver(std::optional<Point> position) {
  const Batch batch;
  files_ = position;
  UpdateFileTarget();
  return file_target_ != nullptr;
}

void Root::OnFilesDropped(Point position, const std::vector<std::string>& paths) {
  const Batch batch;
  // Others may be dragged over the window by now.
  if (Widget* const target = FindFileTarget(position)) {
    FinishEdit();  // As for a click: the app may read or change the text.
    target->OnFilesDropped(paths);
  }
}

Widget* Root::FindFileTarget(Point point) const {
  Widget* widget = popup_owner_ == nullptr ? HitTest(point) : nullptr;
  if (widget != nullptr) {
    widget = Deepest(widget, point);
  }
  while (widget != nullptr && !widget->takes_files()) {
    widget = widget->parent();
  }
  return widget;
}

void Root::UpdateFileTarget() {
  Widget* const target = files_ ? FindFileTarget(*files_) : nullptr;
  Widget* const old = std::exchange(file_target_, target);
  if (old == target) {
    return;
  }
  if (old != nullptr) {
    old->OnFilesOver(false);
  }
  if (target != nullptr) {
    target->OnFilesOver(true);
  }
}

void Root::OnScroll(ScrollEvent event) {
  const Batch batch;
  SetTooltip({.spot = FindTooltip()});
  if (event.fingers && SwipeByFingers(event)) {
    return;
  }
  // Fingers that are lifted at once only touched.
  if (event.delta != Point{} && !event.lifted) {
    CloseSwiped();
  }
  if (event.wheel) {
    ScrollAlong(Axis::kHorizontal, event.delta.x, event);
    ScrollAlong(Axis::kVertical, event.delta.y, event);
    return;
  }
  const Point delta = Straighten(event.delta);
  if (delta != Point{}) {
    StopGlides();
  }
  ScrollAlong(Axis::kHorizontal, delta.x, event);
  ScrollAlong(Axis::kVertical, delta.y, event);
  const Point velocity = Straighten(event.velocity);
  Fling(Axis::kHorizontal, velocity.x, event.position);
  Fling(Axis::kVertical, velocity.y, event.position);
}

void Root::ScrollAlong(Axis axis, float delta, const ScrollEvent& event) {
  if (delta == 0) {
    return;
  }
  // Not the hovered widget, which is none while a press is elsewhere.
  for (Widget* widget = HitTree(event.position); widget != nullptr; widget = widget->parent()) {
    if (event.wheel &&
        (TurnsGlide(*widget, axis, delta) || widget->CanScroll(Along(axis, delta)))) {
      GlideBy(*widget, axis, delta);
      return;
    }
    if (!event.wheel && widget->OnScroll(Along(axis, delta))) {
      return;
    }
  }
}

void Root::Fling(Axis axis, float velocity, Point position) {
  if (std::abs(velocity) < kLeastFling) {
    return;
  }
  // A Transition starts at three times its mean speed, so this one goes on at that of the fingers.
  const float distance = std::clamp(velocity, -kMostFling, kMostFling) *
                         std::chrono::duration<float>(kFlingTime).count() / 3;
  for (Widget* widget = HitTree(position); widget != nullptr; widget = widget->parent()) {
    if (widget->CanScroll(Along(axis, distance))) {
      Glide& glide = glides_[static_cast<size_t>(axis)].emplace(
        Glide{.view = widget, .target = distance, .way = Transition(kFlingTime), .fling = true});
      glide.way.MoveTo(distance, Now());
      Invalidate();
      return;
    }
  }
}

void Root::OnKey(const KeyEvent& event) {
  if (event.pressed && event.key == Key::kEscape && !layers_.empty() && !SettleEdit()) {
    return;
  }
  const Batch batch;
  if (event.repeated && shortcut_held_) {
    // It would go to what the shortcut has focused, which then types the key.
    RepeatShortcut(event);
    return;
  }
  // A modifier does not end the repetition of the key held with it.
  if (TypesOrActs(event)) {
    ExpireFocusRequests();
    shortcut_held_.reset();
    tab_held_ = tab_held_ && event.repeated;
    StopGlides();  // It may scroll too.
  }
  if (event.pressed) {
    keyboard_ = true;
    SetTooltip({.spot = FindTooltip()});
    // The key may come before the first frame of a layer or popup.
    FocusFirst(false);
  }
  if (event.pressed && event.key == Key::kEscape) {
    if (swipe_) {
      CancelPress();
      return;
    }
    if (CloseSwiped()) {
      return;
    }
  }
  if (event.key == Key::kTab && focused_ != nullptr &&
      RunShortcut(event, focused_->shortcuts(), focused_->id())) {
    return;
  }
  // Control tells moving the focus from a Tab of the widget.
  const bool takes_tab = focused_ != nullptr && focused_->takes_tab();
  if (event.key == Key::kTab && event.modifiers.control == takes_tab && !event.modifiers.alt &&
      !event.modifiers.super) {
    if (event.pressed) {
      MoveFocus(event.modifiers.shift);
      tab_held_ = true;
    }
    return;
  }
  if (event.repeated && tab_held_) {
    // It has reached a widget that takes Tab, which would type it.
    return;
  }
  if (event.pressed) {
    // The key may come before the next frame. Tab goes on from `lost_` by itself.
    RegainFocus();
  }
  Widget* const target = KeyTarget();
  if (target != nullptr && event.pressed && AsksForMenu(event) && !target->takes_menu_keys() &&
      RequestContextMenu(*target,
                         {.target = target, .anchor = MenuAnchor(*target, content_->bounds())})) {
    return;
  }
  for (Widget* widget = target; widget != nullptr; widget = widget->parent()) {
    if (RunShortcut(event, widget->shortcuts(), widget->id())) {
      return;
    }
    if (widget != target && TypesOrActs(event)) {
      FinishEdit();  // As for a shortcut: a list may select or activate its row.
    }
    if (widget->OnKey(event)) {
      return;
    }
  }
  if (layers_.empty()) {
    RunShortcut(event, shortcuts_, kWindowShortcuts);
  }
}

Widget* Root::KeyTarget() const {
  // Without a focus, a dialog or popup still has its Escape.
  return focused_ == nullptr && (popup_ || !layers_.empty()) ? &TopTree() : focused_;
}

bool Root::RunShortcut(const KeyEvent& event, std::span<const WindowShortcut> shortcuts,
                       uint64_t owner) {
  if (event.repeated) {
    return false;
  }
  const auto found = std::ranges::find_if(
    shortcuts, [&event](const WindowShortcut& shortcut) { return IsFor(event, shortcut); });
  if (found == shortcuts.end()) {
    return false;
  }
  shortcut_held_ = {.owner = owner, .index = static_cast<size_t>(found - shortcuts.begin())};
  if (focused_ != nullptr) {
    focused_->FinishEdit();
  }
  found->on_press();
  return true;
}

void Root::RepeatShortcut(const KeyEvent& event) {
  std::span<const WindowShortcut> shortcuts;
  if (shortcut_held_->owner == kWindowShortcuts) {
    if (layers_.empty()) {
      shortcuts = shortcuts_;
    }
  } else {
    for (const Widget* widget = KeyTarget(); widget != nullptr; widget = widget->parent()) {
      if (widget->id() == shortcut_held_->owner) {
        shortcuts = widget->shortcuts();
      }
    }
  }
  if (shortcut_held_->index >= shortcuts.size()) {
    return;
  }
  const WindowShortcut& shortcut = shortcuts[shortcut_held_->index];
  if (shortcut.repeats && IsFor(event, shortcut)) {
    FinishEdit();
    shortcut.on_press();
  }
}

void Root::OnFocusChange(bool focused) {
  const Batch batch;
  window_focused_ = focused;
  if (!focused) {
    CancelPress();
    UpdateHover();
  }
  SetFocus(focused_, ring_, focus_by_press_);
}

void Root::OnTextInput(const TextInputEdit& edit) {
  const Batch batch;
  if (!edit.commit.empty() || !edit.preedit.empty()) {
    ExpireFocusRequests();  // The input method took the keys.
  }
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

void Root::OnPopupClosed() {
  const Batch batch;
  if (Widget* owner = std::exchange(popup_owner_, nullptr)) {
    UpdateTextInput();
    Invalidate();  // Finds what is hovered now.
    owner->OnPopupClosed();
  }
}

void Root::Paint(Size size, Frame& frame) {
  const Batch batch;
  focus_request_.reset();  // The layer above it stays.
  // What changes before the widgets are painted needs no other frame.
  invalid_ = true;
  if (reveal_focus_ || reveal_) {
    StopGlides();
  }
  AdvanceGlides();
  ScrollAtEdge();
  LayoutContext context{.shaper = shaper_};
  Arrange(size, context);
  if (context.error && !error_reported_) {
    error_reported_ = true;
    host_.OnError(*context.error);
  }
  // Layout may have left the focused widget nothing to do with it, as a Scroll that now fits.
  if (focused_ != nullptr && !focused_->focusable()) {
    LoseFocus();
  }
  if (const std::optional<uint64_t> asked = std::exchange(new_focus_, std::nullopt)) {
    if (Widget* const widget = Find(*asked); widget != nullptr && widget->focusable()) {
      FocusByTab(*widget, keyboard_);
    }
  }
  RegainFocus();
  FocusFirst(true);
  for (const Card& card : cards_) {
    card.top->OnFocusSettled();
  }
  const Widget* shown = std::exchange(reveal_focus_, false) ? focused_ : nullptr;
  if (const std::optional<uint64_t> asked = std::exchange(reveal_, std::nullopt)) {
    shown = Find(*asked);
  }
  if (shown != nullptr) {
    ScrollIntoView(*shown);
    // A ListView may now show rows that it has not arranged.
    Arrange(size, context);
  }
  if (popup_owner_ != nullptr) {
    // The popup is put beside what is seen of its widget: next to the whole of one that is partly
    // scrolled away, it could be far from it, over something else.
    const Rect anchor = SeenPart(*popup_owner_, popup_area_, content_->bounds());
    if (anchor != popup_anchor_) {
      popup_anchor_ = anchor;
      // Closed once nothing of the widget is seen, or if the popup cannot follow.
      if (IsEmpty(anchor) || !host_.MovePopup(anchor)) {
        DismissPopup();
      }
    }
  }
  // Layout or scrolling may have moved another widget under the pointer.
  UpdateHover();
  UpdateFileTarget();
  invalid_ = false;
  if (glides_[0] || glides_[1] || edge_scroll_) {
    Invalidate();
  }
  frame.background = popup_ ? Color{.alpha = 0} : themes_.window.background;
  Painter painter(frame, size, themes_, host_.Now());
  pictures_.StartFrame();
  PaintTree(*content_, painter);
  for (const Layer& layer : layers_) {
    PaintTree(*layer.top, painter);
  }
  if (bar_) {
    bar_->Paint(painter);
    bar_->PaintBorder(painter, size);
  }
  PaintTooltipLayer(painter, size);
  pictures_.EndFrame();
}

bool Root::TurnsGlide(const Widget& view, Axis axis, float delta) const {
  const std::optional<Glide>& glide = glides_[static_cast<size_t>(axis)];
  return glide && glide->view == &view && delta * (glide->target - glide->done) < 0;
}

void Root::GlideBy(Widget& view, Axis axis, float delta) {
  std::optional<Glide>& glide = glides_[static_cast<size_t>(axis)];
  if (TurnsGlide(view, axis, delta)) {
    glide.reset();
    if (!view.CanScroll(Along(axis, delta))) {
      return;  // It has not left its end yet.
    }
  }
  if (reduced_motion_) {
    glide.reset();
    view.OnScroll(Along(axis, delta));
    return;
  }
  if (!glide || glide->view != &view || glide->fling) {
    glide = Glide{.view = &view, .way = Transition(kGlideTime)};
  }
  glide->target += delta;
  glide->way.MoveTo(glide->target, Now());
  Invalidate();
}

void Root::AdvanceGlides() {
  const auto now = Now();
  for (const Axis axis : {Axis::kHorizontal, Axis::kVertical}) {
    std::optional<Glide>& glide = glides_[static_cast<size_t>(axis)];
    if (!glide) {
      continue;
    }
    float at = glide->way.At(now);
    // No rest is left that is too small for the view to use, as those of many notches would add up.
    // One of the fingers would take many frames for its last pixel.
    if (std::abs(glide->target - at) < (glide->fling ? kFlingRest : 2 * kLeastScroll)) {
      at = glide->target;
    }
    // A step too small to be used is left for the next one.
    if (glide->view->OnScroll(Along(axis, at - glide->done))) {
      glide->done = at;
    }
    if (!glide->way.IsMoving(now) ||
        !glide->view->CanScroll(Along(axis, glide->target - glide->done))) {
      glide.reset();
    }
  }
}

std::optional<Root::EdgeScroll> Root::FindEdgeScroll(const Widget& dragged, Axis axis) const {
  const auto start = [axis](const Rect& rect) {
    return axis == Axis::kHorizontal ? rect.x : rect.y;
  };
  const auto length = [axis](const Rect& rect) {
    return axis == Axis::kHorizontal ? rect.width : rect.height;
  };
  const Rect area = content_->bounds();
  const Rect window{.width = size_.width, .height = size_.height};
  const Rect all = dragged.PlaceInWindow(dragged.bounds());
  const float pointer = axis == Axis::kHorizontal ? pointer_->x : pointer_->y;
  const bool past_only = dragged.scrolls_only_past_edges();
  // A selection also goes on in the views between what was pressed and what all of it is in.
  bool within = past_only && pressed_ != &dragged;
  Widget* const first = within ? pressed_->parent() : dragged.parent();
  for (Widget* view = first; view != nullptr; view = view->parent()) {
    within = within && view != &dragged;
    if (!view->clips_children()) {
      continue;
    }
    if (within && view->role() == Role::kList) {
      continue;  // A ListView drops the rows that leave it, which would end the selection.
    }
    const Rect seen = SeenPart(*view, std::nullopt, area);
    if (IsEmpty(seen)) {
      continue;
    }
    const float begin = start(seen);
    const float end = begin + length(seen);
    // How far the pointer is beyond each edge, or into its zone.
    const float zone = std::min(kEdgeZone, length(seen) / 4);
    const float before = past_only ? PastEdge(-pointer, -begin, 0) : begin + zone - pointer;
    const float after = past_only ? PastEdge(pointer, end, length(window)) : pointer - end + zone;
    // How much of the dragged widget is still hidden there. A view in it says so by CanScroll.
    float hidden = after > 0 ? start(all) + length(all) - end : begin - start(all);
    if (within) {
      hidden = length(seen);
    }
    const float way = after > 0 ? hidden : -hidden;
    const float past = std::max(before, after);
    if (past > 0 && hidden > kLeastScroll && view->CanScroll(Along(axis, way))) {
      return EdgeScroll{.view = view,
                        .speed = past_only ? PastEdgeSpeed(past) : ZoneSpeed(past / zone),
                        .hidden = way};
    }
  }
  return std::nullopt;
}

void Root::ScrollAtEdge() {
  const auto last = std::exchange(edge_scroll_, std::nullopt);
  const Widget* dragged = pressed_;
  while (dragged != nullptr && !dragged->scrolls_at_edges()) {
    dragged = dragged->parent();
  }
  if (dragged == nullptr || !pointer_) {
    return;
  }
  const std::optional<EdgeScroll> down = FindEdgeScroll(*dragged, Axis::kVertical);
  // Rows are only moved up and down.
  const std::optional<EdgeScroll> across =
    dragged->scrolls_only_past_edges() ? FindEdgeScroll(*dragged, Axis::kHorizontal) : std::nullopt;
  if (!down && !across) {
    return;
  }
  edge_scroll_ = last;
  const float time = DragStep(edge_scroll_, Now());
  for (const auto& [scroll, axis] :
       {std::pair{down, Axis::kVertical}, std::pair{across, Axis::kHorizontal}}) {
    if (scroll) {
      const float step = std::min(scroll->speed * time, std::abs(scroll->hidden));
      scroll->view->OnScroll(Along(axis, std::copysign(step, scroll->hidden)));
    }
  }
}

void Root::StopGlide(const Widget& view) {
  for (std::optional<Glide>& glide : glides_) {
    if (glide && glide->view == &view) {
      glide.reset();
    }
  }
}

void Root::Arrange(Size size, LayoutContext& context) {
  size_ = size;
  Rect area{.width = size.width, .height = size.height};
  if (bar_) {
    bar_->Arrange({.width = size.width, .height = style::kTitleBarHeight}, context);
    area.y = style::kTitleBarHeight;
    area.height = std::max(size.height - style::kTitleBarHeight, 0.0F);
  }
  // By index: a ListView makes and destroys rows, which may open and close layers above its own.
  ArrangeTree(*content_, area, context);
  for (size_t i = 0; i < layers_.size(); ++i) {  // NOLINT(modernize-loop-convert)
    layers_[i].top->OnOwnerArranged(area);
    ArrangeTree(*layers_[i].top, area, context);
  }
}

void Root::ArrangeTree(Widget& top, const Rect& area, LayoutContext& context) {
  top.Arrange(area, context);
  // Likewise. The owner of a card is in the tree or in a card that was opened before it.
  for (size_t i = 0; i < cards_.size(); ++i) {  // NOLINT(modernize-loop-convert)
    if (TreeOf(*cards_[i].owner) == &top) {
      cards_[i].top->OnOwnerArranged(area);
      cards_[i].top->Arrange(area, context);
    }
  }
}

void Root::PaintTree(Widget& top, Painter& painter) {
  top.Paint(painter);
  painter.PaintOnTop();
  for (const Card& card : cards_) {
    if (TreeOf(*card.owner) == &top) {
      card.top->Paint(painter);
      painter.PaintOnTop();
    }
  }
}

void Root::set_themes(const Themes& themes) {
  if (themes != themes_) {
    themes_ = themes;
    Invalidate();
  }
}

void Root::set_frame(const WindowFrameState& frame) {
  invalid_ = true;  // Until the Paint that follows, so that nothing here asks for one.
  frame_ = frame;
  if (frame.title_bar == (bar_ != nullptr)) {
    UpdateTitleBar();
    return;
  }
  if (bar_) {
    Detach(*bar_);
    bar_.reset();
  } else {
    bar_ = std::make_unique<TitleBar>();
    UpdateTitleBar();
    bar_->set_root(this);
  }
}

void Root::set_title(std::string title) {
  title_ = std::move(title);
  UpdateTitleBar();
}

void Root::set_title_bar_labels(TitleBarLabels labels) {
  title_bar_labels_ = std::move(labels);
  UpdateTitleBar();
}

void Root::UpdateTitleBar() {
  if (bar_) {
    bar_->Show(frame_, title_, title_bar_labels_);
  }
}

void Root::StartMove() {
  CancelPress();
  host_.StartMove();
}

void Root::ShowWindowMenu(Point position) {
  CancelPress();
  host_.ShowWindowMenu(position);
}

Widget* Root::HitTest(Point point) const {
  if (bar_ && Contains(bar_->bounds(), point)) {
    return bar_->HitTest(point);
  }
  return HitTree(point);
}

Widget* Root::HitTree(Point point) const {
  for (const Card& card : cards_ | std::views::reverse) {
    Widget* const hit = TakesInput(card) ? card.top->HitTest(point) : nullptr;
    if (hit != nullptr) {
      return hit;
    }
  }
  return TopTree().HitTest(point);
}

std::optional<WindowEdge> Root::EdgeUnderPointer() const {
  // Not during a press, whose drag may come near an edge.
  if (!pointer_ || popup_owner_ != nullptr || pressed_ != nullptr) {
    return std::nullopt;
  }
  return ResizeEdgeAt(frame_, size_, *pointer_);
}

void Root::Invalidate() {
  if (!invalid_) {
    invalid_ = true;
    host_.Invalidate();
  }
}

void Root::TextInputChanged(const Widget& widget, TextChangeCause cause) {
  if (&widget == focused_ && text_input_ != nullptr) {
    host_.TextInputChanged(cause);
  }
}

void Root::TakeFocus(Widget& widget) {
  if (IsWithin(&widget, TopTree())) {
    if (widget.focusable()) {
      FocusByTab(widget, keyboard_);
    }
    return;
  }
  // The same handler may have closed the dialog, whose effect then runs after this one.
  focus_request_ = widget.id();
  Invalidate();
}

void Root::FocusWhenShown(const Widget& widget) {
  new_focus_ = widget.id();
  Invalidate();
}

void Root::RevealFocus(const Widget& widget) {
  if (&widget == focused_) {
    reveal_focus_ = true;
    Invalidate();
  }
}

void Root::SetClipboard(ClipboardKind kind, std::string text) {
  host_.SetClipboard(kind, std::move(text));
}

void Root::RequestPaste(const Widget& widget, ClipboardKind kind) {
  paste_target_ = widget.id();
  host_.RequestPaste(kind);
}

void Root::DismissPopup() {
  host_.ClosePopup();
  OnPopupClosed();
}

bool Root::RequestContextMenu(Widget& target, ContextRequest request) {
  for (Widget* widget = &target; widget != nullptr; widget = widget->parent()) {
    if (widget->OnContextMenu(request)) {
      return true;
    }
  }
  return false;
}

bool Root::OpenPopup(Widget& owner, Size size, Element content, const std::optional<Rect>& anchor) {
  if (popup_owner_ != nullptr) {
    return false;
  }
  GiveUpHolds();
  Invalidate();  // Nothing is hovered from now on.
  popup_owner_ = &owner;
  UpdateTextInput();
  popup_area_ = anchor;
  popup_anchor_ = SeenPart(owner, anchor, content_->bounds());
  // A widget out of sight can still get a key. Its whole place then has the window system put the
  // popup at the edge of the window nearest to it.
  host_.OpenPopup(IsEmpty(popup_anchor_) ? PlaceOfArea(owner, anchor) : popup_anchor_, size,
                  std::move(content));
  return true;
}

void Root::GiveUpHolds() {
  const Batch batch;
  CancelPress();
  if (focused_ != nullptr) {
    focused_->OnKeysLost();
  }
}

void Root::ClosePopup(const Widget& owner) {
  if (popup_owner_ == &owner) {
    popup_owner_ = nullptr;
    UpdateTextInput();
    Invalidate();  // Finds what is hovered now.
    host_.ClosePopup();
  }
}

bool Root::HasFocusWithin(const Widget& top) const { return IsWithin(focused_, top); }

bool Root::HoldsFocus(const Widget& top) const {
  return HasFocusWithin(top) || std::ranges::any_of(layers_, [&](const Layer& layer) {
           return IsWithin(layer.owner, top);
         });
}

void Root::FinishEdit() const {
  if (focused_ != nullptr) {
    focused_->FinishEdit();
  }
}

bool Root::SettleEdit() const {
  const uint64_t top = layers_.back().top->id();
  {
    const Batch batch;
    FinishEdit();
  }
  return !layers_.empty() && layers_.back().top->id() == top;
}

bool Root::IsInUse(const Widget& top) const {
  return IsBelow(hovered_, top) || IsBelow(pressed_, top) ||
         (window_focused_ && IsBelow(focused_, top));
}

bool Root::IsWithin(const Widget* widget, const Widget& top) const {
  while (widget != nullptr && widget != &top) {
    if (widget->parent() != nullptr) {
      widget = widget->parent();
      continue;
    }
    if (const auto card = std::ranges::find(cards_, widget, &Card::top); card != cards_.end()) {
      widget = card->owner;
      continue;
    }
    const auto layer = std::ranges::find(layers_, widget, &Layer::top);
    widget = layer != layers_.end() ? layer->owner : nullptr;
  }
  return widget != nullptr;
}

const Widget* Root::TreeOf(const Widget& widget) const {
  const Widget* top = &widget;
  while (true) {
    while (top->parent() != nullptr) {
      top = top->parent();
    }
    const auto card = std::ranges::find(cards_, top, &Card::top);
    if (card == cards_.end()) {
      return top;
    }
    top = card->owner;
  }
}

void Root::DropInput(const Widget& top) {
  if (IsWithin(pressed_, top) || (swipe_ && IsWithin(swipe_->widget, top))) {
    CancelPress();
  }
  if (popup_owner_ != nullptr && IsWithin(popup_owner_, top)) {
    // Told, as it did not ask for this.
    DismissPopup();
  }
  if (IsWithin(focused_, top)) {
    LoseFocus();
  }
}

bool Root::FocusMustShow() const {
  return focused_ != nullptr && (!focus_by_press_ || focused_->takes_typing());
}

bool Root::MustShow(const Widget& top) const {
  return IsBelow(popup_owner_, top) || (IsBelow(focused_, top) && FocusMustShow());
}

bool Root::IsBusy(const Widget& top) const {
  const auto within = [&](const auto& shown) { return IsWithin(shown.owner, top); };
  return IsBelow(popup_owner_, top) || IsBelow(pressed_, top) ||
         std::ranges::any_of(layers_, within) || std::ranges::any_of(cards_, within);
}

bool Root::HoldsOpen(const Widget& top) const {
  return MustShow(top) || IsBusy(top) || std::ranges::any_of(layers_, [&](const Layer& layer) {
           return layer.below.must_show && HasId(top, layer.below.place->id);
         });
}

void Root::ReleaseInput(const Widget& top) {
  if (IsBelow(popup_owner_, top)) {
    DismissPopup();
  }
  if (IsBelow(focused_, top)) {
    SetFocus(nullptr, false);
  }
  // After the popup and the focus, which would bring a SidePanel back when it hears of the press.
  if (IsBelow(pressed_, top) || (swipe_ && IsBelow(swipe_->widget, top))) {
    CancelPress();
  }
  if (lost_ && HasId(top, lost_->id)) {
    lost_.reset();
  }
  for (Layer& layer : layers_) {
    if (layer.below.place && HasId(top, layer.below.place->id)) {
      layer.below = {};
    }
  }
}

bool Root::IsWithinAny(const Widget* widget, std::span<const Widget* const> tops) const {
  return std::ranges::any_of(tops, [&](const Widget* top) { return IsWithin(widget, *top); });
}

void Root::Detach(std::span<const Widget* const> tops) {
  // Before the layers go, which IsWithin follows.
  if (IsWithinAny(tooltip_.spot.owner, tops)) {
    SetTooltip({});
  }
  for (std::optional<Glide>& glide : glides_) {
    if (glide && IsWithinAny(glide->view, tops)) {
      glide.reset();
    }
  }
  // These are told, as a Show keeps them.
  if (IsWithinAny(swiped_, tops)) {
    std::exchange(swiped_, nullptr)->OnSwipe({.phase = SwipePhase::kClose});
  }
  if (IsWithinAny(file_target_, tops)) {
    std::exchange(file_target_, nullptr)->OnFilesOver(false);
  }
  std::vector<Card> cards;  // Those that stay.
  std::ranges::copy_if(cards_, std::back_inserter(cards),
                       [&](const Card& card) { return !IsWithinAny(card.top, tops); });
  if (!layers_.empty()) {
    CloseLayers(tops);
  }
  for (const Widget* top : tops) {
    DropInput(*top);
  }
  // The pointer is still over what these were in, at least until the next layout.
  Widget* over = over_;
  while (IsWithinAny(over, tops)) {
    over = over->parent();
  }
  if (IsWithinAny(hovered_, tops)) {
    SetHover(nullptr, over);
  } else {
    SetOver(over);
  }
  if (cards.size() != cards_.size()) {
    cards_ = std::move(cards);
    Invalidate();
  }
}

void Root::OpenCard(Widget& top, const Widget& owner) {
  cards_.push_back({.top = &top, .owner = &owner});
  top.set_root(this);
  Invalidate();
}

void Root::OpenLayer(Widget& top, const Widget& owner) {
  CancelPress();
  CloseSwiped();
  StopGlides();
  if (popup_owner_ != nullptr) {
    DismissPopup();  // It belongs to what the layer covers.
  }
  // Copied, not moved, into the layer: a move makes GCC 16 warn (maybe-uninitialized) in release.
  const Below below{.place = focused_ != nullptr ? std::optional<Place>(PlaceOf(*focused_)) : lost_,
                    .focused = focused_ != nullptr,
                    .by_press = focus_by_press_,
                    .must_show = FocusMustShow()};
  SetFocus(nullptr, false);
  lost_.reset();
  layers_.push_back({.top = &top, .owner = &owner, .below = below});
  // Nothing of the new layer is arranged yet, so nothing is hovered.
  UpdateHover();
  // Last: a layer that belongs to a widget in this one comes above it.
  top.set_root(this);
  Invalidate();
}

void Root::CloseLayers(std::span<const Widget* const> removed) {
  std::vector<Layer> kept;
  // What was below the lowest of a run of closed layers is below the one above the run.
  std::optional<Below> below;
  for (const Layer& layer : layers_) {
    if (IsWithinAny(layer.top, removed)) {
      if (!below) {
        below = layer.below;
      }
      continue;
    }
    kept.push_back(layer);
    if (below) {
      kept.back().below = *std::exchange(below, std::nullopt);
    }
  }
  if (kept.size() == layers_.size()) {
    return;
  }
  // The top layer goes, and with it all that has input.
  if (below) {
    CancelPress();
    if (popup_owner_ != nullptr) {
      ClosePopup(*popup_owner_);  // It is in the top layer, as opening one closes the popup.
    }
    SetFocus(nullptr, false);
    SetHover(nullptr);
    lost_.reset();
  }
  layers_ = std::move(kept);
  if (below) {
    Restore(*below, removed);
    // Not found while another layer is above it, which the same handler may close next.
    Widget* const wanted = focus_request_ ? Find(*focus_request_) : nullptr;
    if (wanted != nullptr && !IsWithinAny(wanted, removed)) {
      focus_request_.reset();
      TakeFocus(*wanted);
    }
  }
  Invalidate();
}

Widget* Root::Find(uint64_t id) const {
  std::vector<Widget*> tree;
  CollectTree(TopTree(), tree);
  for (const Card& card : cards_) {
    if (TakesInput(card)) {
      CollectTree(*card.top, tree);
    }
  }
  return FindIn(tree, id);
}

void Root::Restore(const Below& below, std::span<const Widget* const> removed) {
  if (!below.place) {
    return;
  }
  if (below.focused) {
    Widget* const widget = Find(below.place->id);
    if (widget != nullptr && widget->focusable() && !IsWithinAny(widget, removed)) {
      SetFocus(widget, keyboard_, below.by_press && !keyboard_);
      return;
    }
  }
  lost_ = below.place;
  focus_by_press_ = below.by_press;
}

void Root::FocusFirst(bool arranged) {
  if (layers_.empty() && !popup_) {
    return;
  }
  bool& pending = layers_.empty() ? focus_pending_ : layers_.back().focus_pending;
  if (!pending) {
    return;
  }
  if (focused_ != nullptr) {
    pending = false;
    return;
  }
  std::vector<Widget*> tree;
  CollectTree(TopTree(), tree);
  const auto first = std::ranges::find_if(tree, &Widget::tab_stop);
  // A Scroll does not know before it is arranged.
  pending = !arranged && first == tree.end();
  if (first != tree.end()) {
    lost_.reset();
    SetFocus(*first, keyboard_);
    reveal_focus_ = true;
  }
}

void Root::UpdateHover() {
  // While a popup is open, a press would only close it.
  // Nothing under an edge that resizes the window is hovered.
  const std::optional<WindowEdge> edge = EdgeUnderPointer();
  const bool reachable = pointer_ && popup_owner_ == nullptr && !edge;
  Widget* hit = reachable ? HitTest(*pointer_) : nullptr;
  if (pressed_ != nullptr && hit != pressed_) {
    hit = nullptr;
  }
  SetHover(hit);
  if (awaits_pointer_ && !PointerIsAway()) {
    awaits_pointer_ = false;
    Invalidate();
  }
  for (Widget* widget = over_; widget != nullptr; widget = widget->parent()) {
    widget->OnPointerWithin(widget->FromWindow(*pointer_));
  }
  if (tooltip_.spot.owner != nullptr && !FindTooltip().IsAt(tooltip_.spot)) {
    SetTooltip({});
  }
  // A press keeps the shape of its widget, also while the pointer is outside of it.
  const Widget* shaping = pressed_ != nullptr ? pressed_ : hovered_;
  CursorShape cursor = CursorShape::kDefault;
  if (edge) {
    cursor = ResizeCursor(*edge);
  } else if (shaping != nullptr && pointer_) {
    cursor = shaping->cursor(shaping->FromWindow(*pointer_));
  }
  if (cursor != cursor_) {
    cursor_ = cursor;
    host_.SetCursor(cursor);
  }
}

Widget* Root::Deepest(Widget* hit, Point point) {
  while (hit != nullptr) {
    Widget* const next = hit->Beneath(hit->FromWindow(point));
    if (next == hit) {
      break;
    }
    hit = next;
  }
  return hit;
}

bool Root::TooltipSpot::IsAt(const TooltipSpot& other) const {
  if (owner != other.owner || link.has_value() != other.link.has_value()) {
    return false;
  }
  return !link || (link->link == other.link->link && link->target == other.link->target);
}

Root::TooltipSpot Root::FindTooltip() const {
  if (hovered_ == nullptr || !pointer_) {
    return {};
  }
  for (Widget* widget = Deepest(hovered_, *pointer_); widget != nullptr;
       widget = widget->parent()) {
    if (std::optional<LinkSpot> link = widget->LinkSpotAt(widget->FromWindow(*pointer_))) {
      return {.owner = widget, .link = std::move(link)};
    }
    if (widget->tooltip() != nullptr) {
      return {.owner = widget};
    }
  }
  return {};
}

void Root::SetTooltip(TooltipState state) {
  if (tooltip_.shown) {
    Invalidate();
  }
  tooltip_ = std::move(state);
}

void Root::RestTooltip() {
  TooltipSpot spot = FindTooltip();
  if (!spot.IsAt(tooltip_.spot)) {
    SetTooltip({.spot = std::move(spot)});
    Widget* const owner = tooltip_.spot.owner;
    if (owner == nullptr) {
      return;
    }
    // That of a link is asked for here, as the app may do anything then but not in Paint.
    if (tooltip_.spot.link) {
      tooltip_.content = owner->TooltipOfLink(tooltip_.spot.link->target);
    }
  } else if (!tooltip_.since) {
    // Shown or dismissed, or there is none. It goes along to another line of its link.
    if (tooltip_.shown && spot.link && spot.link->area != tooltip_.spot.link->area) {
      Invalidate();
    }
    return;
  }
  tooltip_.since = host_.Now();
  WakeForTooltip(*tooltip_.since + kTooltipDelay);
}

void Root::WakeForTooltip(std::chrono::steady_clock::time_point when) {
  // A timer cannot be taken back, so there is one at a time.
  if (host_.Now() >= tooltip_wake_) {
    tooltip_wake_ = when;
    host_.InvalidateAt(when);
  }
}

void Root::PaintTooltipLayer(Painter& painter, Size window) {
  if (tooltip_.since) {
    const auto due = *tooltip_.since + kTooltipDelay;
    if (painter.now() >= due) {
      tooltip_.since.reset();
      tooltip_.shown = true;
    } else {
      WakeForTooltip(due);
    }
  }
  if (tooltip_.shown) {
    // Where it is now, as a layout or the pointer may have moved it. UpdateHover ran before.
    tooltip_.spot = FindTooltip();
    const std::optional<LinkSpot>& link = tooltip_.spot.link;
    Widget& owner = *tooltip_.spot.owner;
    if (!link && !tooltip_.content) {
      tooltip_.content = MakeTooltip(*owner.tooltip());
    }
    if (tooltip_.content) {
      std::optional<Rect> area;
      if (link) {
        area = link->area;
        area->x -= owner.bounds().x;
        area->y -= owner.bounds().y;
      }
      const Rect seen = SeenPart(owner, area, {.width = window.width, .height = window.height});
      PaintTooltip(painter, shaper_, *tooltip_.content, seen, window);
    }
  }
}

void Root::TooltipChanged(const Widget& widget) {
  if (&widget == tooltip_.spot.owner && tooltip_.shown) {
    tooltip_.content.reset();  // Made anew from the text.
    Invalidate();
  } else {
    AccessibleChanged();
  }
}

void Root::SetHover(Widget* widget) {
  SetHover(widget, widget != nullptr ? Deepest(widget, *pointer_) : nullptr);
}

void Root::SetHover(Widget* widget, Widget* over) {
  if (widget == hovered_) {
    SetOver(over);
    return;
  }
  Widget* old = std::exchange(hovered_, widget);
  if (old != nullptr) {
    old->OnHover(false);
  }
  SetOver(over);
  if (hovered_ != nullptr) {
    hovered_->OnHover(true);
  }
  TellUseChange(old);
  TellUseChange(hovered_);
}

void Root::SetOver(Widget* widget) {
  Widget* const old = std::exchange(over_, widget);
  for (Widget* left = old; left != nullptr && !IsBelow(over_, *left); left = left->parent()) {
    left->OnPointerWithin(std::nullopt);
  }
}

void Root::TellUseChange(Widget* widget) {
  for (; widget != nullptr; widget = widget->parent()) {
    widget->OnUseChange();
  }
}

void Root::SetFocus(Widget* widget, bool ring, bool by_press) {
  ring_ = ring;
  focus_by_press_ = by_press;
  Widget* old = std::exchange(focused_, widget);
  if (old != nullptr && old != widget) {
    old->OnFocusChange(false, false);
  }
  // After the old field has ended its composition.
  UpdateTextInput();
  if (focused_ != nullptr) {
    focused_->OnFocusChange(window_focused_, window_focused_ && ring_);
  }
  if (old != widget) {
    TellUseChange(old);
    // Not every widget shows whether it has the focus, but assistive technology is told after a
    // Paint.
    Invalidate();
  }
  TellUseChange(focused_);
}

void Root::UpdateTextInput() {
  const bool takes_text = focused_ != nullptr && popup_owner_ == nullptr;
  TextInputClient* client = takes_text ? focused_->text_input() : nullptr;
  if (client != text_input_) {
    text_input_ = client;
    host_.SetTextInput(client);
  }
}

Root::Place Root::PlaceOf(const Widget& widget) const {
  std::vector<Widget*> tree;
  CollectTree(TopTree(), tree);
  Place place{.id = widget.id()};
  for (const Widget* before : tree) {
    if (before == &widget) {
      break;
    }
    place.before.push_back(before->id());
  }
  std::ranges::sort(place.before);
  return place;
}

void Root::ClearFocus() {
  const Batch batch;
  lost_.reset();
  new_focus_.reset();
  focus_request_.reset();
  if (focused_ != nullptr) {
    SetFocus(nullptr, false);
  }
}

void Root::LoseFocus() {
  lost_ = PlaceOf(*focused_);
  SetFocus(nullptr, false, focus_by_press_);
}

void Root::RegainFocus() {
  if (!lost_) {
    return;
  }
  Widget* const widget = Find(lost_->id);
  if (widget != nullptr && widget->focusable()) {
    lost_.reset();
    SetFocus(widget, keyboard_, focus_by_press_ && !keyboard_);
  }
}

void Root::MoveFocus(bool backwards) {
  // What changed since the last Paint may not have been told to the focus yet.
  if (focused_ != nullptr && !focused_->focusable()) {
    LoseFocus();
  }
  if (focused_ != nullptr && focused_->tab_stop() && focused_->MoveFocusWithin(backwards)) {
    new_focus_.reset();
    SetFocus(focused_, true);
    reveal_focus_ = true;
    Invalidate();
    return;
  }
  std::vector<Widget*> tree;
  CollectTree(TopTree(), tree);
  // Where to go on from if the focus is not on a tab stop: the place where it was lost, or that of
  // the widget which only a press gave it to.
  const std::optional<Place> from =
    focused_ != nullptr && !focused_->tab_stop() ? std::optional<Place>(PlaceOf(*focused_)) : lost_;
  std::vector<Widget*> list;  // The tab stops.
  size_t after = 0;           // How many of them are not after `from`.
  for (Widget* widget : tree) {
    if (widget->tab_stop()) {
      list.push_back(widget);
    }
    if (from && std::ranges::binary_search(from->before, widget->id())) {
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
    // Without a place to go on from, `after` is 0, and these are the two ends.
    next = (after + (backwards ? count - 1 : 0)) % count;
    // The widget that lost the focus may take it again, but is the last to be asked.
    if (lost_ && list[next]->id() == lost_->id) {
      next = (next + step) % count;
    }
  }
  FocusByTab(*list[next], true, backwards);
}

void Root::FocusByTab(Widget& widget, bool ring, bool backwards) {
  lost_.reset();
  new_focus_.reset();
  SetFocus(&widget, ring);
  widget.OnTabFocus(backwards);
  reveal_focus_ = true;
  // Also when the focus stayed where it was, out of sight.
  Invalidate();
}

void Root::CancelPress() {
  press_at_.reset();
  EndSwipe(SwipePhase::kCancel);
  if (Widget* widget = std::exchange(pressed_, nullptr)) {
    widget->OnPointer({.action = PointerAction::kLeave});
    TellUseChange(widget);
  }
}

Widget* Root::FindSwipeable(Point point, float distance, bool fingers) const {
  for (Widget* widget = Deepest(HitTree(point), point); widget != nullptr;
       widget = widget->parent()) {
    if (widget->CanSwipe(distance, fingers)) {
      return widget;
    }
    // The view moves over the content, which goes the other way.
    if (fingers && widget->CanScroll({.x = -distance})) {
      return nullptr;
    }
  }
  return nullptr;
}

void Root::StartSwipe(const Swipe& swipe) {
  CancelPress();
  if (swiped_ != swipe.widget) {
    CloseSwiped();
  }
  StopGlides();
  swipe_ = swipe;
  swiped_ = swipe.widget;
}

void Root::SwipeByPointer(Point position) {
  if (press_at_) {
    const Point way{.x = position.x - press_at_->x, .y = position.y - press_at_->y};
    if (std::hypot(way.x, way.y) < style::kDragThreshold) {
      return;
    }
    const Point from = *std::exchange(press_at_, std::nullopt);
    if (std::abs(way.x) <= std::abs(way.y) || pressed_->drags()) {
      return;
    }
    Widget* const widget = FindSwipeable(from, way.x, false);
    if (widget == nullptr) {
      return;
    }
    StartSwipe({.widget = widget, .from = from.x});
    // It has the pointer from now on, and what was pressed gets no click.
    pressed_ = widget;
    TellUseChange(widget);
    UpdateHover();
  }
  if (swipe_) {
    swipe_->widget->OnSwipe({.phase = SwipePhase::kMove, .distance = position.x - swipe_->from});
  }
}

bool Root::SwipeByFingers(ScrollEvent& event) {
  if (!swipe_ && fingers_way_) {
    const Point way{.x = fingers_way_->x + event.delta.x, .y = fingers_way_->y + event.delta.y};
    const bool possible =
      pressed_ == nullptr && (FindSwipeable(event.position, 1, true) != nullptr ||
                              FindSwipeable(event.position, -1, true) != nullptr);
    if (possible && !event.lifted && std::hypot(way.x, way.y) < style::kDragThreshold) {
      fingers_way_ = way;
      StopGlides();
      return true;
    }
    fingers_way_.reset();
    event.delta = way;  // With what was held back.
    if (possible && Straighten(way).y == 0 && std::hypot(way.x, way.y) >= style::kDragThreshold) {
      if (Widget* const widget = FindSwipeable(event.position, -way.x, true)) {
        StartSwipe({.widget = widget, .fingers = true});
      }
    }
  }
  if (event.lifted) {
    fingers_way_ = Point{};
  }
  if (!swipe_ || !swipe_->fingers) {
    return false;
  }
  swipe_->distance -= event.delta.x;
  swipe_->widget->OnSwipe(
    {.phase = SwipePhase::kMove, .distance = swipe_->distance, .fingers = true});
  if (event.lifted) {
    EndSwipe(SwipePhase::kEnd, -event.velocity.x);
  }
  return true;
}

void Root::EndSwipe(SwipePhase phase, float velocity) {
  if (const std::optional<Swipe> swipe = std::exchange(swipe_, std::nullopt)) {
    if (phase == SwipePhase::kEnd) {
      FinishEdit();  // As for a click: it may run an action.
    }
    swipe->widget->OnSwipe({.phase = phase, .velocity = velocity});
  }
}

bool Root::CloseSwiped() {
  if (swipe_) {
    return false;  // It is about to be opened or closed by that.
  }
  Widget* const widget = std::exchange(swiped_, nullptr);
  if (widget == nullptr || !widget->swiped_open()) {
    return false;
  }
  widget->OnSwipe({.phase = SwipePhase::kClose});
  return true;
}

AccessibleTree Root::GetAccessibleTree() const {
  const detail::UntrackedScope untracked;
  const Rect window{.width = size_.width, .height = size_.height};
  AccessibleTree tree{.active = window_focused_};
  tree.nodes.push_back({.role = Role::kWindow, .states = {.visible = true}, .bounds = window});
  if (bar_) {
    AccessibleTreeBuilder builder(window, focused_, tree);
    bar_->AddAccessibleNodes(builder);
  }
  AccessibleTreeBuilder builder(content_->bounds(), focused_, tree);
  builder.Add(*content_, 0);
  for (const Layer& layer : layers_) {
    builder.Add(*layer.top, 0);
  }
  for (const Card& card : cards_) {
    builder.Add(*card.top, 0);
  }
  return tree;
}

Root::TextNode Root::FindText(AccessibleId id) const {
  std::vector<Widget*> all;
  CollectTree(*content_, all);
  for (const Layer& layer : layers_) {
    CollectTree(*layer.top, all);
  }
  for (const Card& card : cards_) {
    CollectTree(*card.top, all);
  }
  const Widget* const found = id.part == 0 ? FindIn(all, id.widget) : nullptr;
  if (found == nullptr) {
    return {};
  }
  return {.widget = found, .text = found->accessible_text()};
}

std::optional<AccessibleText> Root::GetAccessibleText(AccessibleId id) const {
  const TextNode node = FindText(id);
  if (node.text == nullptr) {
    return std::nullopt;
  }
  return AccessibleText{.text = node.text->text(), .selection = node.text->selection()};
}

Rect Root::GetAccessibleTextBounds(AccessibleId id, TextRange range) const {
  const TextNode node = FindText(id);
  if (node.text == nullptr) {
    return {};
  }
  range = {.begin = FloorCodePoint(node.text->text(), range.begin),
           .end = FloorCodePoint(node.text->text(), range.end)};
  const Rect bounds = range.begin < range.end ? node.text->GetTextBounds(range) : Rect{};
  return IsEmpty(bounds) ? Rect{} : node.widget->PlaceInWindow(bounds);
}

TextRange Root::GetAccessibleLine(AccessibleId id, size_t offset) const {
  const TextNode node = FindText(id);
  return node.text == nullptr ? TextRange{}
                              : node.text->GetLine(FloorCodePoint(node.text->text(), offset));
}

std::optional<size_t> Root::GetAccessibleOffsetAt(AccessibleId id, Point point) const {
  const TextNode node = FindText(id);
  return node.text == nullptr ? std::nullopt
                              : node.text->FindLetter(node.widget->FromWindow(point));
}

bool Root::IsUnder(AccessibleId id, Point point) const {
  const Widget* widget = bar_ ? bar_->FindButton(id.widget) : nullptr;
  if (widget == nullptr) {
    widget = Find(id.widget);
  }
  if (widget == nullptr || popup_owner_ != nullptr ||
      !Contains(widget->ClipInWindow(widget->PlaceInWindow(widget->bounds())), point)) {
    return false;
  }
  const auto is_in = [](const Widget* inner, const Widget* outer) {
    while (inner != nullptr && inner != outer) {
      inner = inner->parent();
    }
    return inner != nullptr;
  };
  const Widget* const hit = Deepest(HitTest(point), point);
  if (is_in(hit, widget)) {
    return true;
  }
  // What is around it may take the pointer for it, as a button does for its label. But where a view
  // takes it for its scrollbar, what could use it by itself does not get it.
  if (hit == nullptr || !is_in(widget, hit)) {
    return false;
  }
  if (id.part == kItemPart) {
    return hit == widget->parent() && hit->role() == Role::kRadioGroup;  // Which has no scrollbar.
  }
  const AccessibleNode node = DescribeWidget(*widget);
  return !node.clickable && !node.states.editable;
}

bool Root::Perform(AccessibleId id, const AccessibleAction& action) {
  using Kind = AccessibleAction::Kind;
  const Batch batch;
  ExpireFocusRequests();
  // The title bar also works while a layer is open.
  Widget* widget = bar_ ? bar_->FindButton(id.widget) : nullptr;
  if (widget == nullptr) {
    widget = Find(id.widget);
  }
  // Before the first Paint there is nothing to act on.
  if (widget == nullptr || IsEmpty({.width = size_.width, .height = size_.height})) {
    return false;
  }
  Widget* const list = id.part == kItemPart ? widget->parent() : nullptr;  // Of an item.
  const bool of_part = id.part >= kFirstPart;
  const size_t part = of_part ? id.part - kFirstPart : 0;
  size_t child = 0;
  AccessibleNode node;
  if (of_part) {
    std::vector<AccessibleNode> parts = widget->DescribeParts();
    if (part >= parts.size()) {
      return false;
    }
    node = std::move(parts[part]);
  } else if (list != nullptr) {
    child = static_cast<size_t>(
      std::ranges::find(list->children(), widget, &std::unique_ptr<Widget>::get) -
      list->children().begin());
    if (!list->DescribeItem(child, node)) {
      return false;
    }
  } else if (id.part == 0) {
    node = DescribeWidget(*widget);
  } else {
    return false;
  }
  if (node.states.disabled) {
    return false;
  }
  if (action.kind == Kind::kScrollTo) {
    reveal_ = id.widget;
    Invalidate();
    return true;
  }
  if (popup_owner_ != nullptr) {
    // It has the input of this window. All that is left here is to close it where it was opened.
    if (action.kind != Kind::kClick || !node.states.expanded) {
      return false;
    }
    DismissPopup();
    return true;
  }
  bool edits_text = false;
  switch (action.kind) {
    case Kind::kFocus:
      if (!node.states.focusable) {
        return false;
      }
      TakeFocus(*widget);
      if (of_part) {
        widget->OnPartAction(part, action);  // After OnTabFocus, which starts at an end.
      }
      return true;
    case Kind::kClick:
      if (!node.clickable) {
        return false;
      }
      if (node.states.expandable) {
        // Its popup would close at once if nothing of it were seen.
        StopGlides();
        ScrollIntoView(*widget);
      }
      break;
    case Kind::kShowMenu: {
      FinishEdit();  // The app may read the text for the items.
      if (of_part) {
        widget->OnPartAction(part, {.kind = Kind::kFocus});
      }
      StopGlides();
      ScrollIntoView(*widget);
      // As a press selects the row first. Only a list that several can be selected in has its own
      // way for that.
      if (list != nullptr && !list->OnItemAction(child, action)) {
        list->OnItemAction(child, {.kind = Kind::kSelect});
      }
      Widget* const target = list != nullptr ? Find(Unwrapped(*widget).id()) : widget;
      return RequestContextMenu(
        *target, {.target = target, .anchor = MenuAnchor(*widget, content_->bounds())});
    }
    case Kind::kMoveUp:
    case Kind::kMoveDown:
      if (!node.movable) {
        return false;
      }
      break;
    case Kind::kSetValue:
    case Kind::kSelect:
    case Kind::kDeselect:
    case Kind::kSelectAll:
    case Kind::kClearSelection:
      break;
    case Kind::kSetSelection:
    case Kind::kReplaceText:
    case Kind::kSetText:
    case Kind::kCopyText:
    case Kind::kCutText:
    case Kind::kPasteText:
      edits_text = node.has_text && (action.kind == Kind::kSetSelection || node.states.editable);
      // The window system gives the clipboard only to the window with the focus. A text that is cut
      // would be lost.
      if (!window_focused_ && (action.kind == Kind::kCopyText || action.kind == Kind::kCutText ||
                               action.kind == Kind::kPasteText)) {
        return false;
      }
      if (!edits_text) {
        return false;
      }
      break;
    default:
      return false;
  }
  // Not the text that the action is for: its offsets are from before a composition ends.
  if (focused_ != nullptr && (!edits_text || focused_ != widget)) {
    focused_->FinishEdit();  // As for a shortcut: the app may read the text now.
  }
  if (of_part) {
    return widget->OnPartAction(part, action);
  }
  return list != nullptr ? list->OnItemAction(child, action) : widget->OnAction(action);
}

}  // namespace mimikit
