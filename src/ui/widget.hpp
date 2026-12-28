#ifndef MIMIKIT_UI_WIDGET_HPP_
#define MIMIKIT_UI_WIDGET_HPP_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/app.hpp"
#include "mimikit/element.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/shortcut.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"
#include "ui/widget_text.hpp"

namespace mimikit {

class Transition;

class Root;
class Widget;

enum class Axis : uint8_t { kHorizontal, kVertical };

inline constexpr float kUnbounded = std::numeric_limits<float>::infinity();

// The sizes a widget may take. `min` is finite and not above `max`.
struct Constraints {
  Size min{};
  Size max{.width = kUnbounded, .height = kUnbounded};

  bool operator==(const Constraints&) const = default;
};

// What layout needs from the window. Building a tree needs none of it.
struct LayoutContext {
  Shaper& shaper;
  std::optional<Error> error{};  // What went wrong in a widget, for the Root to report.
};

// The user asks for the context menu of a widget.
struct ContextRequest {
  // Where it starts: the widget under the pointer, or the focused one.
  const Widget* target = nullptr;
  bool by_pointer = false;  // A press of the secondary button, and not a key.
  // Where the menu belongs, in window coordinates: a point for the pointer, or else the caret of a
  // text field, the selected row of a list, the FocusArea of a widget that has one, a corner of any
  // other widget that clips its children, as those can fill the window, or the whole target.
  Rect anchor{};
};

enum class HandleAction : uint8_t {
  kLift,  // A drag started.
  kMove,
  kDrop,
  kCancel,
  kStepUp,  // A key moves the row by one place.
  kStepDown,
};

// The user moves what a DragHandle belongs to.
struct HandleEvent {
  HandleAction action = HandleAction::kMove;
  // In the window: where the button went down for kLift, where the pointer is for kMove and kDrop.
  Point position{};
};

enum class SwipePhase : uint8_t {
  kMove,  // Also starts one.
  kEnd,
  kCancel,
  kClose,  // The user turned to something else, after a swipe that left the widget open.
};

// The user drags a widget to the side, with the pointer or with fingers on a touchpad.
struct SwipeEvent {
  SwipePhase phase = SwipePhase::kMove;
  float distance = 0;  // For kMove: how far since the start, more than 0 to the right.
  // For kMove: by fingers, which can go on past the end. Their way back then counts from there,
  // while a pointer first has to come back to where it reached the end.
  bool fingers = false;
  float velocity = 0;  // For kEnd: that of the fingers, in logical pixels per second.
};

// A link under the pointer.
struct LinkSpot {
  size_t link = 0;  // Which one of the widget.
  std::string target{};
  Rect area{};  // What of it is there, as the part on one line, in the coordinates of bounds().
};

class AreaText;
class SelectionAreaWidget;

// A node of the UI tree. A widget owns its children and its effects. UI thread only.
//
// A change asks for what it needs: RequestLayout when a size may change, RequestPaint when only the
// look does. Both do no harm in a tree that no Root shows.
class Widget {
 public:
  Widget(const Widget&) = delete;
  Widget& operator=(const Widget&) = delete;
  virtual ~Widget() = default;

  // Unique among all widgets of the process, and the same for the life of the widget.
  uint64_t id() const { return id_; }
  Role role() const { return role_; }
  Widget* parent() const { return parent_; }
  std::span<const std::unique_ptr<Widget>> children() const { return children_; }
  // The share of the free space that a Column or Row gives the widget; 0 to not grow.
  float grow() const { return grow_; }
  void set_grow(float grow) { grow_ = grow; }
  // The part of the width of its Column, Row, Wrap or Stack that the widget takes, 1 for all of it.
  std::optional<float> part() const { return part_; }
  void set_part(float part) { part_ = part; }
  // The sizes that the app limits the widget to. A container that gives it more leaves the rest
  // empty, at the right and the bottom.
  virtual Constraints limits() const { return {}; }
  // Where Arrange put the widget, in window coordinates. Below a Scroll, which shows its children
  // moved (see scroll_offset), they are not where it appears in the window; FromWindow turns a
  // point of the window into these coordinates.
  const Rect& bounds() const { return bounds_; }
  // Makes this the top of the tree that `root` shows, which must outlive the widget.
  void set_root(Root* root);

  // Returns the size the widget takes within `constraints`. Kept until the next RequestLayout.
  Size Measure(const Constraints& constraints, LayoutContext& context);
  // Returns the narrowest width that a Row which is short of room makes the widget. Kept until the
  // next RequestLayout.
  float MinWidth(LayoutContext& context);
  // For the container of a widget that takes a part() of its width: returns `constraints` with that
  // part of the largest width as the only one. Without a part or a largest width, as they are.
  Constraints WithPart(Constraints constraints, LayoutContext& context);
  // Gives the widget its place, and arranges its children in it. Does nothing if neither the place
  // nor anything in the widget changed. A widget must arrange all of its children.
  void Arrange(const Rect& rect, LayoutContext& context);
  // The height of the first line of a widget that shows lines of text, after Measure; 0 otherwise.
  virtual float line_height() const { return 0; }
  // Draws the widget and its children, after Arrange. A child is left out if neither it nor
  // anything below it is where the painter draws.
  virtual void Paint(Painter& painter);

  // Whether a Column, Row or Stack places the children of this widget as its own, as for If and
  // For.
  virtual bool transparent() const { return false; }
  // For such a Column, Row or Stack, after it arranged those children: gives the transparent
  // widgets in this subtree bounds around what they hold. Does nothing for other widgets.
  void Enclose();

  // Scrolling. A widget may show its children moved, without arranging them again; their bounds()
  // and the points they are given are then not window coordinates. A Scroll, a ListView, a
  // Swipeable and what holds the panel of a SidePanel do.

  // How far above and left of their bounds() the children are shown and hit.
  virtual Point scroll_offset() const { return {}; }
  // Turns a point of the window into the coordinates of bounds() of this widget.
  Point FromWindow(Point point) const;
  // Turns a point in the coordinates of bounds() of this widget into one of the window.
  Point ToWindow(Point point) const;
  // Returns where `area`, in the coordinates of bounds(), is in the window.
  Rect PlaceInWindow(const Rect& area) const;
  // Returns what is left of `area`, a part of this widget in the window, by the widgets around it
  // that clip their children. Empty if nothing.
  Rect ClipInWindow(Rect area) const;
  // Whether no child is shown outside bounds().
  virtual bool clips_children() const { return false; }
  // For such a widget: where its children are shown, in the coordinates of bounds().
  virtual Rect ClipArea() const { return bounds_; }
  // Scrolls as little as needed to show `area`, which is in the coordinates of the children.
  // Returns where it is then shown, in those of this widget.
  virtual Rect Reveal(const Rect& area) { return area; }
  // What of this widget, in the coordinates of bounds(), must be seen where the whole of it does
  // not fit a view that reveals it, such as the caret of a text that is higher than that. A menu
  // that a key asks for belongs there too.
  virtual Rect FocusArea() const { return bounds_; }

  // Returns the widget at `point`, in the coordinates of bounds(): the deepest one whose bounds
  // contain it, later children on top, or null; never a transparent one. Children may reach past
  // their parent; a parent that clips them overrides this. Children whose extent does not contain
  // the point are not asked.
  virtual Widget* HitTest(Point point);
  // Whether this widget only places its children and shows nothing itself, so that where none of
  // them is, a Stack hands the pointer to what lies below.
  virtual bool only_places() const { return false; }

  // Tooltips, which the Root shows.

  // The text of the tooltip of this widget and all in it, which may be empty; null without one.
  virtual const std::string* tooltip() const { return nullptr; }
  // Returns the link of this widget at `point`, in the coordinates of bounds(), or nothing. It then
  // has a tooltip of its own, in place of tooltip().
  virtual std::optional<LinkSpot> LinkSpotAt(Point /*point*/) const { return std::nullopt; }
  // Returns what that tooltip shows, see MakeLinkTooltip; null for an empty one. Runs code of the
  // app, so it is called as a handler of input is.
  virtual std::unique_ptr<Widget> TooltipOfLink(const std::string& /*target*/) const {
    return nullptr;
  }
  // For a widget that HitTest returns in place of what is in it: returns the deepest widget at
  // `point` all the same, for its tooltip and OnPointerWithin, or this one.
  virtual Widget* Beneath(Point /*point*/) { return this; }

  // Input, which the Root hands to the widgets. A handler may change signals, but must not destroy
  // its own widget or one above it: effects, which may, run after it.

  // Whether the widget can get the keyboard focus now.
  virtual bool focusable() const { return false; }
  // Whether Tab and Shift+Tab stop here, and a new dialog or popup may focus it first. A widget
  // that is focusable() but not this gets the focus only by a press, or from TakeFocus.
  virtual bool tab_stop() const { return focusable(); }
  // Whether a press at `point`, in the coordinates of bounds(), on this widget moves the focus, or
  // takes it away. One that does not opens no context menu either. A scrollbar says no.
  virtual bool PressMovesFocus(Point /*point*/) const { return true; }
  // The shape of the pointer at `point`, in the coordinates of bounds(), over this widget, not over
  // its children. During a press on it, `point` may be outside. The Root asks after pointer events
  // and in Paint, so a widget that changes it asks for a repaint.
  virtual CursorShape cursor(Point /*point*/) const { return CursorShape::kDefault; }
  // A pointer event over this widget. After a press of the primary button, all of them until the
  // release, wherever the pointer is; `kLeave` then ends the press without a click.
  virtual void OnPointer(const PointerEvent& /*event*/) {}
  // Whether files of another app can be dropped on this widget and all in it.
  virtual bool takes_files() const { return false; }
  // For such a widget, unless one below it is meant: files are over it now, or no longer.
  virtual void OnFilesOver(bool /*over*/) {}
  // Likewise: they were dropped.
  virtual void OnFilesDropped(const std::vector<std::string>& /*paths*/) {}
  // Whether a press on this widget or one below it leaves the focus where it is, as on a card that
  // completes what is typed.
  virtual bool keeps_focus() const { return false; }
  // For the top of a layer or a card: a press beside what it shows, for a card also beside its
  // owner. Returns whether that closes a card, so that the press does not also close what is below.
  virtual bool OnPressOutside() { return false; }
  // For the same: its owner has its place now, and this one is arranged in `area` next.
  virtual void OnOwnerArranged(const Rect& /*area*/) {}
  // For the top of a card, in each Paint: the focus is where it stays now. Before that it can be
  // nowhere for a moment, as while a layer takes it or its widget is made anew.
  virtual void OnFocusSettled() {}
  // The touchpad over this widget or one below it scrolls by `delta`. Returns whether it was used,
  // or else the parent gets it. A wheel does so in steps, only for the widget that CanScroll chose,
  // so one that overrides this overrides that too. So does a drag held at an edge of this widget,
  // see scrolls_at_edges, with the pointer maybe outside of it.
  virtual bool OnScroll(Point /*delta*/) { return false; }
  // Whether OnScroll would move the view of this widget by `delta` or a part of that. Both are
  // asked about one axis at a time: the other part of `delta` is 0.
  virtual bool CanScroll(Point /*delta*/) const { return false; }
  // A key event for the focused widget or one below this one. Returns whether it was handled, or
  // else the parent gets it.
  virtual bool OnKey(const KeyEvent& /*event*/) { return false; }
  // What keys do before OnKey gets them. Good until the next event.
  virtual std::span<const WindowShortcut> shortcuts() const { return {}; }
  // Whether Tab and Shift+Tab go to OnKey, while this has the focus. Ctrl+Tab and Ctrl+Shift+Tab
  // then move the focus instead.
  virtual bool takes_tab() const { return false; }
  // Whether what the user types goes into this widget now, while it has the focus, so that it
  // should stay in sight. Also without a text_input(), as for digits.
  virtual bool takes_typing() const { return false; }
  // Whether the keys that ask for a context menu go to OnKey instead, while this has the focus.
  virtual bool takes_menu_keys() const { return false; }
  // A request for a context menu, from this widget or one below it. Returns whether a menu was
  // opened, or else the parent gets it, with what this one changed in the request.
  virtual bool OnContextMenu(ContextRequest& /*request*/) { return false; }
  // Whether OnContextMenu may open a menu for a request from this widget or one below it, unless it
  // is disabled. For assistive technology.
  virtual bool has_context_menu() const { return false; }
  // `handle`, a DragHandle below this widget, was used. Returns whether this widget is the one it
  // moves something in, or else the parent gets it.
  virtual bool OnHandle(const Widget& /*handle*/, const HandleEvent& /*event*/) { return false; }
  // Whether the views around this widget scroll while the pointer is held at their top or bottom
  // edge, or for scrolls_only_past_edges also at a side, until they show the end of this widget
  // there: something in it is dragged. With scrolls_only_past_edges, the views in this widget
  // around the pressed one do so first. The Root asks in Paint, during a press on this widget or
  // one below it.
  virtual bool scrolls_at_edges() const { return false; }
  // For such a widget, whether the views scroll only while the pointer is past their edge, faster
  // the further, rather than near it too: for a selection, whose drag goes along the lines at the
  // edges.
  virtual bool scrolls_only_past_edges() const { return false; }
  // Whether a press on this widget is for dragging something in it, as on a text or a scrollbar, so
  // that no widget around it is swiped. Asked during the press.
  virtual bool drags() const { return false; }
  // Whether a swipe to the right, or to the left for a `distance` below 0, would move this widget:
  // one by `fingers` on a touchpad, or else by the pointer.
  // One that starts on it or below it then goes to OnSwipe, until it ends.
  virtual bool CanSwipe(float /*distance*/, bool /*fingers*/) const { return false; }
  // A swipe moves this widget or ends. As a handler of input.
  virtual void OnSwipe(const SwipeEvent& /*event*/) {}
  // Whether a swipe has left this widget open: moved aside, to show something beside it. Also while
  // it is still closing.
  virtual bool swiped_open() const { return false; }
  // How far a swipe has moved what is in this widget at `now`, more than 0 to the right, for what
  // is painted behind it to go along.
  virtual float SwipedBy(std::chrono::steady_clock::time_point /*now*/) const { return 0; }
  // The pointer came over this widget or left it; children do not count. During a press only the
  // pressed widget is hovered. May ask for a repaint, but not for a layout.
  virtual void OnHover(bool /*hovered*/) {}
  // The pointer is at `point`, in the coordinates of bounds(), over this widget or one below it, or
  // no longer over any of them: null. As for OnHover during a press. Called after each pointer
  // event and layout, so only ask for a repaint if something changes, and never for a layout.
  virtual void OnPointerWithin(std::optional<Point> /*point*/) {}
  // `focused` says whether the widget has the focus of a window that has it too, `ring` whether
  // to show that. Also called when neither changed.
  virtual void OnFocusChange(bool /*focused*/, bool /*ring*/) {}
  // The release of a key that is down may not come here, though this widget keeps the focus: the
  // keys go to a popup from now on, or the app quits.
  virtual void OnKeysLost() {}
  // The pointer, a press or the focus came to this widget or one below it, or left one: IsInUse may
  // have changed. May ask for a repaint, but not for a layout.
  virtual void OnUseChange() {}
  // Tab, Shift+Tab (`backwards`) or TakeFocus moved the focus here, after OnFocusChange. Not called
  // when the focus of the window comes back.
  virtual void OnTabFocus(bool /*backwards*/) {}
  // Tab, or with `backwards` Shift+Tab, was pressed while this tab stop has the focus. Returns
  // whether it went on to another place in this widget, such as the next link of a text, which
  // FocusArea() is then around. Else the focus goes on to the next widget.
  virtual bool MoveFocusWithin(bool /*backwards*/) { return false; }

  // Selecting over several texts, see SelectionAreaWidget.

  // Whether something belongs between the child at `child` and the one before it that is no child
  // now, as the rows of a ListView that are out of view.
  virtual bool LeavesOutBefore(std::size_t /*child*/) const { return false; }
  // This widget as a text that can be selected; null for any other.
  virtual AreaText* area_text() { return nullptr; }
  // This widget as a SelectionArea; null for any other.
  virtual SelectionAreaWidget* selection_area() { return nullptr; }

  // Text input, for a focused widget that takes text.

  // What input methods read, for as long as the widget has the focus. Null for other widgets.
  virtual TextInputClient* text_input() { return nullptr; }
  // An input method changes the text.
  virtual void OnTextInput(const TextInputEdit& /*edit*/) {}
  // The input method went away: what is being composed stays as text.
  virtual void OnTextInputLost() {}
  // The app is about to act on a key: what is being composed becomes text, and what the app then
  // changes is no answer to an edit.
  virtual void FinishEdit() {}
  // The answer to RequestPaste, unless the focus moved meanwhile.
  virtual void OnPaste(std::string_view /*text*/) {}

  // The popup of this widget is gone, but not because of ClosePopup.
  virtual void OnPopupClosed() {}

  // Assistive technology. The Root asks for this while something reads its AccessibleTree.

  // Says what this widget is: `node` has its role and bounds(), which this may change, and whether
  // it is focusable. The Root finds the place in the window and the focus. If the name stays empty,
  // the texts in a control name it, or else its tooltip.
  virtual void Describe(AccessibleNode& /*node*/) const {}
  // For a widget whose children are items, such as the rows of a list, or are in ones, such as the
  // labels of a Segmented: says what the item with the child at `child` is, in a node of its own
  // around that of the child. `node` has the bounds() of the child, whose texts will name it.
  // Returns whether there is one.
  virtual bool DescribeItem(std::size_t /*child*/, AccessibleNode& /*node*/) const { return false; }
  // Returns a node for each thing in this widget that is no widget but can be used on its own, such
  // as a link, with bounds in the coordinates of bounds() and without an id. `focused` says which
  // one the keys are for while this widget has the focus.
  virtual std::vector<AccessibleNode> DescribeParts() const { return {}; }
  // The text that can be read letter by letter. Null without one, and for a password.
  virtual const WidgetText* accessible_text() const { return nullptr; }
  // Does what assistive technology asks of this widget, or of the item with the child at `child`:
  // what is not about the focus or scrolling. As a handler of input. Not called while Describe says
  // that the node is disabled, nor for kClick unless it says clickable, for kMoveUp and kMoveDown
  // unless it says movable, for kSetSelection without an accessible_text(), or for the others about
  // text unless that is editable. Offsets may be past the end or inside a code point. Returns
  // whether it was done.
  virtual bool OnAction(const AccessibleAction& /*action*/) { return false; }
  virtual bool OnItemAction(std::size_t /*child*/, const AccessibleAction& /*action*/) {
    return false;
  }
  // Likewise for one of DescribeParts. With kFocus, makes it the one that the keys are for: the
  // Root has given this widget the focus, or opens its menu next.
  virtual bool OnPartAction(std::size_t /*part*/, const AccessibleAction& /*action*/) {
    return false;
  }

  // Whether this widget or one below it is the focused one of its window.
  bool HasFocusWithin() const;

  // Whether the pointer is over this widget or one below it, or pressed one of them, or the focus
  // of a window that has it too is there. What is in a dialog is not below the widget that opens
  // it.
  bool IsInUse() const;

  // Forgets the measurements of this widget and of those above it, and asks for a new frame.
  void RequestLayout();
  // Asks for a new frame. While the widget is painted, for the one after it: an animation does so
  // until it ends. The window system says when that comes, which is never for a hidden window.
  void RequestPaint();
  // For a change of what Describe tells that does not show: has the platform look again, without a
  // new frame. Costs nothing while nobody reads it.
  void AccessibleChanged();
  // Asks for a new frame at `when`, without one until then.
  void RequestPaintAt(std::chrono::steady_clock::time_point when);

 protected:
  explicit Widget(Role role);

  // Has a change in `child`, the top of a tree that this widget keeps out of its own, ask for a
  // layout of this widget too, which measures it. Until the child is added to a tree.
  void Hold(Widget& child);
  // Returns the children that a Column, Row or Stack places: its own, and those of transparent ones
  // in place of these.
  std::vector<Widget*> PlacedChildren() const;
  // Paints `child`, one of the children, unless neither it nor anything below it is where the
  // painter draws.
  static void PaintChild(Painter& painter, Widget& child);
  // Paints `child`, which is a child or one that this widget holds, see Hold, all of it translucent
  // by `opacity`. Costs more than PaintChild unless that is 1.
  static void PaintFaded(Painter& painter, Widget& child, float opacity);
  // Adds a child after the others.
  void Append(std::unique_ptr<Widget> child);
  // Takes out `child`, which must be one of the children, and returns it. The only way for a widget
  // to leave a tree that stays, so that the Root forgets what was in it.
  std::unique_ptr<Widget> Remove(const Widget& child);
  // Makes the children those that `order` names, by their places in the children followed by
  // `added`, none twice. A child that stays, moved or not, keeps the focus, hover and press.
  // Returns the old children that are left out, detached. Does nothing if the order is the same.
  std::vector<std::unique_ptr<Widget>> SetChildren(std::vector<std::unique_ptr<Widget>> added,
                                                   std::span<const std::size_t> order);
  // The same for a widget that chooses its children while it is arranged, which asks for no layout.
  std::vector<std::unique_ptr<Widget>> SetChildrenInArrange(
    std::vector<std::unique_ptr<Widget>> added, std::span<const std::size_t> order);
  // The tree of this widget is now shown by `root`: it became the top of one, or was added to one,
  // alone or with a widget above it. Leaving is told to the Root, not to the widget.
  virtual void OnAttach(Root& /*root*/) {}
  // Returns the Root that shows the tree of this widget, or null.
  Root* FindRoot() const;

  // Ends a press on this widget or one below it, closes its popup and takes the focus from it. For
  // a widget that stops taking input. What had the focus gets it back once it is focusable, also at
  // once if it still is.
  void DropInput();

  // For a widget with a text_input(): its text, selection or cursor may have changed. Every change
  // must be told, whatever caused it, but only counts while the widget has the focus.
  void TextInputChanged(TextChangeCause cause);
  // Moves the focus here as Tab does, for the app. Does nothing if the widget is not focusable, no
  // Root shows it, or a layer is above it.
  void TakeFocus();
  // Has the next Paint scroll to this widget, if it has the focus.
  void RevealFocus();
  void SetClipboard(ClipboardKind kind, std::string text);
  // Hands `job` to the workers, whose end runs on the UI thread, also if the widget is gone by
  // then. Only while a Root shows the widget: else the job is dropped.
  void RunJob(std::unique_ptr<detail::Job> job);
  // Asks for the text of the clipboard, for OnPaste.
  void RequestPaste(ClipboardKind kind);
  // Shows `content` in a popup of `size` below `anchor` or, without room there, above it. `anchor`
  // is relative to the top left corner of bounds(), and without one it is all of them. Only in
  // response to input. The popup follows this widget when it moves or is scrolled. It is closed
  // when this widget leaves the tree or calls DropInput, when nothing of the anchor is seen any
  // more, and when it moves and the window system cannot move the popup. `content` may outlive the
  // widget for a moment, so it must not refer to it. Returns whether it is about to be shown: not
  // while there is another one, and then OnPopupClosed is not called.
  bool OpenPopup(Size size, Element content, std::optional<Rect> anchor = std::nullopt);
  void ClosePopup();
  // The text of tooltip() changed.
  void TooltipChanged();
  // The time, for a handler; Painter::now is that of a frame. The epoch while no Root shows the
  // widget.
  std::chrono::steady_clock::time_point Now() const;
  // Has `way` head for `target` from now on, or be there at once if the user wants less motion.
  // For `overshoot` see Transition::MoveTo.
  void Slide(Transition& way, float target, float overshoot = 0) const;
  // What shapes the text of the window; null while no Root shows the widget.
  Shaper* shaper() const;

  // Where the widget itself may be painted, after Arrange: its bounds. One that must be painted
  // while they are empty returns more.
  virtual Rect DrawnArea() const { return bounds_; }

  // Returns the size the widget would like. Measure limits it to the constraints.
  virtual Size OnMeasure(const Constraints& constraints, LayoutContext& context) = 0;
  // Returns the narrowest width the widget can do with. Without an override, that is the width it
  // would like, so it does not shrink.
  virtual float OnMinWidth(LayoutContext& context);
  // Arranges the children within bounds().
  virtual void OnArrange(LayoutContext& /*context*/) {}

 private:
  struct Measurement {
    Constraints constraints{};
    Size size{};
  };

  // Sets extent_ from bounds_ and the children.
  void UpdateExtent();
  // Calls OnAttach for this widget and all below it.
  void Attach(Root& root);

  const uint64_t id_;
  const Role role_;
  Widget* parent_ = nullptr;
  Root* root_ = nullptr;      // Only set on the top of a tree.
  Widget* holder_ = nullptr;  // See Hold.
  float grow_ = 0;
  std::optional<float> part_;
  Rect bounds_{};
  Rect extent_{};  // Covers bounds_ and all that is shown below the widget, after Arrange.
  bool needs_layout_ = true;
  std::vector<Measurement> measurements_;  // The latest ones, the oldest first.
  std::optional<float> min_width_;
  std::vector<std::unique_ptr<Widget>> children_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_WIDGET_HPP_
