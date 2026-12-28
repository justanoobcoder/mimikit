#ifndef MIMIKIT_UI_ROOT_HPP_
#define MIMIKIT_UI_ROOT_HPP_

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "core/window_frame.hpp"
#include "mimikit/app.hpp"
#include "mimikit/element.hpp"
#include "mimikit/geometry.hpp"
#include "scene/frame.hpp"
#include "text/shaper.hpp"
#include "ui/picture_memory.hpp"
#include "ui/root_host.hpp"
#include "ui/theme.hpp"
#include "ui/title_bar.hpp"
#include "ui/transition.hpp"
#include "ui/widget.hpp"
#include "ui/widget_text.hpp"

namespace mimikit {

// The widgets of one window. UI thread only.
class Root final : public AccessibleSource {
 public:
  // `shaper` and `host` must outlive the root. The host is not called while the root is made.
  Root(Shaper& shaper, RootHost& host, Element content);

  // Input of the window, after which the host may have been asked to invalidate. Each runs in a
  // Batch, so that effects run once the widgets have handled it.

  void OnPointer(const PointerEvent& event);
  // Where the pointer is while a popup is open. Nothing is told about it, and nothing is hovered.
  void TrackPointer(Point position) { pointer_ = position; }
  // Everything is about to be shown in pixels of another size: the places that the pointer was at
  // are `factor` times as far from the corner of the window as they were.
  void ScalePointer(float factor);
  // Goes to the widget under the pointer, and up until one uses it. A wheel has its view glide, and
  // so do fingers that leave the touchpad while they move.
  void OnScroll(ScrollEvent event);
  // Tab and Shift+Tab move the focus, or with control from a widget that takes them itself; other
  // keys go to the focused widget.
  void OnKey(const KeyEvent& event);
  // Files that are dragged over the window; see WindowDelegate.
  bool OnFilesOver(std::optional<Point> position);
  void OnFilesDropped(Point position, const std::vector<std::string>& paths);
  // Whether the window has the keyboard focus; it does not until this says so.
  void OnFocusChange(bool focused);
  // These go to the focused widget.
  void OnTextInput(const TextInputEdit& edit);
  void OnTextInputLost();
  // Only if it still is the one that asked.
  void OnPaste(std::string_view text);
  // The popup was closed, or could not be opened.
  void OnPopupClosed();

  // Lays the content out in a window of `size`, if something changed, and adds it to `frame`, which
  // must have its scale.
  void Paint(Size size, Frame& frame);
  // The colors of the next Paint; light until told otherwise. Lays nothing out.
  void set_themes(const Themes& themes);
  void set_theme(const Theme& theme) { set_themes({.window = theme}); }
  // Whether what the user or the app moves is at its new place at once; off until told otherwise.
  // Fading stays, and so does what the fingers push on.
  void set_reduced_motion(bool reduced) { reduced_motion_ = reduced; }
  // For the images of the window.
  PictureMemory& pictures() { return pictures_; }
  bool reduced_motion() const { return reduced_motion_; }
  // Of the menus of text fields that open from now on.
  void set_text_menu(TextMenuLabels labels) { text_menu_ = std::move(labels); }
  const TextMenuLabels& text_menu() const { return text_menu_; }
  // What the keys do that no widget uses.
  void set_shortcuts(std::vector<WindowShortcut> shortcuts) { shortcuts_ = std::move(shortcuts); }
  // What the window system says of the window. With `title_bar`, the Root draws one over the top
  // of the window, puts the content and the layers below it, and resizes the window by its edges.
  // There is none until told otherwise. Belongs to the size of a Paint, which must follow: it asks
  // for no frame. Not from a handler, which may be one of the bar that goes.
  void set_frame(const WindowFrameState& frame);
  // What the title bar shows, and what its buttons are called.
  void set_title(std::string title);
  void set_title_bar_labels(TitleBarLabels labels);
  // Makes this the inside of a popup: what is behind shows where nothing is drawn, the first widget
  // gets the focus, and without one the keys go to the top widget.
  void set_popup() { popup_ = true; }
  // The content no longer matches the last Paint. For the widgets, also while they are painted, and
  // for the host.
  void Invalidate();
  // For the widgets: see Widget::RequestPaintAt.
  void InvalidateAt(std::chrono::steady_clock::time_point when) { host_.InvalidateAt(when); }
  std::chrono::steady_clock::time_point Now() const { return host_.Now(); }
  Shaper& shaper() { return shaper_; }
  // The size of the last Paint.
  Size window_size() const { return size_; }
  // For the title bar: see RootHost. The first two end the press, as its release may never come.
  void StartMove();
  void ShowWindowMenu(Point position);
  void MinimizeWindow() { host_.MinimizeWindow(); }
  void ToggleMaximized() { host_.ToggleMaximized(); }
  void CloseWindow() { host_.CloseWindow(); }
  // For the widgets: see Widget. `widget` is the one that calls.
  void TextInputChanged(const Widget& widget, TextChangeCause cause);
  // For the widgets: see Widget::TakeFocus.
  void TakeFocus(Widget& widget);
  // For a widget that has just come into the tree and is not arranged: the next Paint gives it the
  // focus as TakeFocus does, unless a layer is above it.
  void FocusWhenShown(const Widget& widget);
  // See WindowHandle::ClearFocus.
  void ClearFocus();
  // For the widgets: the next Paint scrolls to `widget`, if it has the focus.
  void RevealFocus(const Widget& widget);
  // For the widgets: `view` goes somewhere else than the wheel said.
  void StopGlide(const Widget& view);
  void SetClipboard(ClipboardKind kind, std::string text);
  void RunJob(std::unique_ptr<detail::Job> job) { host_.RunJob(std::move(job)); }
  // For the widgets: see RootHost::Post.
  void Post(std::move_only_function<void()> task) { host_.Post(std::move(task)); }
  void RequestPaste(const Widget& widget, ClipboardKind kind);
  bool OpenPopup(Widget& owner, Size size, Element content, const std::optional<Rect>& anchor);
  void ClosePopup(const Widget& owner);
  // Ends what the pointer or a key holds, as their release will not come here.
  void GiveUpHolds();
  // For the widgets: see Widget::AccessibleChanged.
  void AccessibleChanged() { host_.AccessibleChanged(); }
  // For the widgets: the text of the tooltip of `widget` changed.
  void TooltipChanged(const Widget& widget);
  // For the widgets: whether the focused widget is `top` or below it.
  bool HasFocusWithin(const Widget& top) const;
  // The same, or whether a layer of a widget there has taken the focus.
  bool HoldsFocus(const Widget& top) const;
  // For the widgets: ends a composition, as the app is about to read or change the text.
  void FinishEdit() const;
  // For the widgets: see Widget::IsInUse.
  bool IsInUse(const Widget& top) const;
  // For the widgets: ends a press on `top` or below, closes a popup of a widget there, and clears
  // the focus if it is there.
  void DropInput(const Widget& top);
  // For a SidePanel. Whether `top` must come in sight: for a popup of a widget there, or the focus
  // on one, but not on what was only clicked, unless it takes text.
  bool MustShow(const Widget& top) const;
  // Whether something on `top` or below is held, or has a popup, a dialog or a popover open.
  bool IsBusy(const Widget& top) const;
  // The same as MustShow, or whether a press on `top` or below, a layer of a widget there, or a
  // layer that gives such a focus back once it is closed, keeps it in sight.
  bool HoldsOpen(const Widget& top) const;
  // As DropInput, but what had the focus does not get it back, also not once a layer above is
  // closed. The layers of widgets in `top` keep their input.
  void ReleaseInput(const Widget& top);
  // Whether the pointer is outside of the window, or on an edge that resizes it.
  bool PointerIsAway() const { return !pointer_ || EdgeUnderPointer().has_value(); }
  // Asks for a frame once the pointer is no longer away, wherever it then is.
  void InvalidateOnReturn() { awaits_pointer_ = true; }
  // Whether the primary button is held on a widget.
  bool pressing() const { return pressed_ != nullptr; }
  // For the widgets: all of `tops`, with all below them, are about to leave the tree. The layers
  // that are in them, or belong to a widget in them, are closed. Nothing gives the input back to a
  // widget in one of them, so what leaves together comes in one call.
  void Detach(std::span<const Widget* const> tops);
  void Detach(const Widget& top) { Detach(std::array{&top}); }
  // For a Dialog: shows the tree at `top` over everything else, until it is detached. Until then,
  // input goes to it alone. `owner` is the widget in a tree of this root that `top` belongs to.
  void OpenLayer(Widget& top, const Widget& owner);
  // For a Popover that leaves the focus where it is: shows the tree at `top` over that of `owner`,
  // below the layers above that, until it is detached. It takes the pointer where it is, and
  // nothing else.
  void OpenCard(Widget& top, const Widget& owner);

  // For assistive technology. Of the last Paint, but for what has changed since.
  AccessibleTree GetAccessibleTree() const override;
  std::optional<AccessibleText> GetAccessibleText(AccessibleId id) const override;
  Rect GetAccessibleTextBounds(AccessibleId id, TextRange range) const override;
  TextRange GetAccessibleLine(AccessibleId id, size_t offset) const override;
  std::optional<size_t> GetAccessibleOffsetAt(AccessibleId id, Point point) const override;
  bool IsUnder(AccessibleId id, Point point) const override;
  bool Perform(AccessibleId id, const AccessibleAction& action) override;

 private:
  // A view on its way to where the wheel or fingers that left the touchpad scroll it.
  struct Glide {
    Widget* view = nullptr;
    float target = 0;  // From where it started, as `way` and `done` are.
    Transition way;
    float done = 0;
    bool fling = false;  // Of the fingers.
  };

  // What under the pointer has a tooltip: a widget, or a link in one.
  struct TooltipSpot {
    Widget* owner = nullptr;
    std::optional<LinkSpot> link{};

    // Whether both have the same tooltip.
    bool IsAt(const TooltipSpot& other) const;
  };

  // The tooltip under the pointer. It waits while `since` is set, else it is shown or was
  // dismissed, and stays so until the pointer is over another one or none.
  struct TooltipState {
    TooltipSpot spot{};
    std::optional<std::chrono::steady_clock::time_point> since{};  // When the pointer last moved.
    bool shown = false;
    // What it shows, from when that is known; null for an empty one.
    std::unique_ptr<Widget> content{};
  };

  // Where in the tree order a widget was that lost the focus. Ids, as it and the widgets around it
  // may be destroyed.
  struct Place {
    uint64_t id = 0;
    std::vector<uint64_t> before{};  // All that came before it in the tree, sorted.
  };

  // Where the focus was below a layer when it was opened.
  struct Below {
    std::optional<Place> place{};  // Of the focused widget, or where the focus was lost.
    bool focused = false;          // `place` is that of the focused widget.
    bool by_press = false;         // See SetFocus.
    bool must_show = false;        // The focused widget had to be in sight, see MustShow.
  };
  struct Layer {
    Widget* top = nullptr;
    const Widget* owner = nullptr;
    Below below{};
    bool focus_pending = true;  // The next Paint that has it on top focuses its first widget.
  };

  struct Card {
    Widget* top = nullptr;
    const Widget* owner = nullptr;
  };

  // The top of the tree that takes the input: that of the last layer, or else the content.
  Widget& TopTree() const { return layers_.empty() ? *content_ : *layers_.back().top; }
  // Whether `widget`, which may be null, is `top` or below it, or in a layer or a card that belongs
  // to such a widget.
  bool IsWithin(const Widget* widget, const Widget& top) const;
  // As IsWithin, for any of `tops`.
  bool IsWithinAny(const Widget* widget, std::span<const Widget* const> tops) const;
  // Returns the content or the top of the layer that `widget` is in, itself or through cards.
  const Widget* TreeOf(const Widget& widget) const;
  // Whether `card` belongs to the tree that takes the input.
  bool TakesInput(const Card& card) const { return TreeOf(*card.owner) == &TopTree(); }
  // Returns the widget at `point` of the window in the top tree or a card over it, or null.
  Widget* HitTree(Point point) const;
  void Arrange(Size size, LayoutContext& context);
  // Arranges the tree at `top` in `area`, and the cards over it.
  void ArrangeTree(Widget& top, const Rect& area, LayoutContext& context);
  void PaintTree(Widget& top, Painter& painter);
  // The same, or in the title bar.
  Widget* HitTest(Point point) const;
  // Does FinishEdit and runs the effects of that, before an event that may close a layer: the app
  // may ask what an effect has noted, such as that there is something to save. Not in a Batch, and
  // only with a layer. Returns false if the effects have closed the top one or opened another: the
  // event was for the old one, and must not reach what is there now.
  bool SettleEdit() const;
  // Returns the edge of the window that a press where the pointer is would resize.
  std::optional<WindowEdge> EdgeUnderPointer() const;
  // Has the title bar, if there is one, show what the Root was last told.
  void UpdateTitleBar();
  // Has the view under the pointer that can go there scroll by `delta` along one axis.
  void ScrollAlong(Axis axis, float delta, const ScrollEvent& event);
  // Has the view under `position` that can go there glide on at the `velocity` of the fingers that
  // left the touchpad.
  void Fling(Axis axis, float velocity, Point position);
  // Whether `view` glides along `axis`, and `delta` goes the other way.
  bool TurnsGlide(const Widget& view, Axis axis, float delta) const;
  // Has `view` glide on by `delta`, or turn around at once.
  void GlideBy(Widget& view, Axis axis, float delta);
  // Scrolls the views that glide to where they are by now.
  void AdvanceGlides();
  void StopGlides() { glides_ = {}; }
  // A view to scroll because something is dragged to an edge of it.
  struct EdgeScroll {
    Widget* view = nullptr;
    float speed = 0;   // In pixels per second.
    float hidden = 0;  // How far there is to go. Less than 0 to scroll back.
  };
  // Returns the innermost view around `dragged` that scrolls along `axis` now, if any.
  std::optional<EdgeScroll> FindEdgeScroll(const Widget& dragged, Axis axis) const;
  // Scrolls the innermost view that can, while something is dragged to an edge of it: see
  // Widget::scrolls_at_edges.
  void ScrollAtEdge();
  Place PlaceOf(const Widget& widget) const;
  // Closes the layers that `removed`, which are about to leave, take with them.
  void CloseLayers(std::span<const Widget* const> removed);
  // Returns the widget with this id in the top tree or a card over it, or null.
  Widget* Find(uint64_t id) const;
  // A widget and its text, which is null if it has none that can be told.
  struct TextNode {
    const Widget* widget = nullptr;
    const WidgetText* text = nullptr;
  };
  // Finds them in all trees, as what a dialog covers can still be read.
  TextNode FindText(AccessibleId id) const;
  // Gives the focus back after the top layer has gone.
  void Restore(const Below& below, std::span<const Widget* const> removed);
  // Focuses the first widget of a popup or a layer that is new. Without one, tries again the next
  // time, unless it is `arranged`.
  void FocusFirst(bool arranged);
  // Closes the popup because of what happened here, and tells its owner.
  void DismissPopup();
  // Finds the widget under the pointer again, and tells the host if the pointer's shape changes.
  void UpdateHover();
  // Asks the target and those above it for a context menu. Returns whether one of them opened one.
  static bool RequestContextMenu(Widget& target, ContextRequest request);
  void SetHover(Widget* widget);
  // The same with what `over_` is then.
  void SetHover(Widget* widget, Widget* over);
  // Returns the innermost widget that takes files at `point` of the window, or null.
  Widget* FindFileTarget(Point point) const;
  // Finds the one at `files_` again, and tells it and the one before.
  void UpdateFileTarget();
  // Sets `over_`, and tells those that the pointer left.
  void SetOver(Widget* widget);
  // Tells `widget`, which may be null, and those above it that the pointer, a press or the
  // focus came or left.
  static void TellUseChange(Widget* widget);
  // `by_press` says whether the user only clicked it, see MustShow.
  void SetFocus(Widget* widget, bool ring, bool by_press = false);
  // Tells the host which text field input methods write to: the focused one, but none while there
  // is a popup. The popup gets the keys, but some compositors leave the window its input method,
  // which would then take them for the field.
  void UpdateTextInput();
  // Whether there is a focus that must be in sight, see MustShow.
  bool FocusMustShow() const;
  // Takes the focus from the focused widget, which must be one, because it cannot keep it, and
  // remembers where it was.
  void LoseFocus();
  // Gives the focus back to the widget that lost it, if that can have it again, as a button that
  // was disabled while it worked. Not once the user has moved on, which clears `lost_`.
  void RegainFocus();
  // Focuses the next widget in tree order, or the one before, shows the ring, and has the next
  // Paint scroll to it. Without a focus, goes on from where it was lost, or starts at an end.
  void MoveFocus(bool backwards);
  // Returns the widget that gets the keys first, or null.
  Widget* KeyTarget() const;
  // Runs the first of `shortcuts` that a key press is for, if there is one, and returns whether
  // there was. They are those of the widget with the id `owner`, or of the window for 0.
  bool RunShortcut(const KeyEvent& event, std::span<const WindowShortcut> shortcuts,
                   uint64_t owner);
  // The key of the shortcut that ran last is held: runs it again, if it repeats and is still there.
  void RepeatShortcut(const KeyEvent& event);
  // Gives `widget` the focus as Tab does.
  void FocusByTab(Widget& widget, bool ring, bool backwards = false);
  // Ends a press without a click, and a swipe without an action.
  void CancelPress();

  // Swipes, see Widget::CanSwipe.

  struct Swipe {
    Widget* widget = nullptr;
    bool fingers = false;  // On a touchpad, and not the pointer, which then has a press on it.
    float from = 0;        // Where the pointer started.
    float distance = 0;    // Of the fingers.
  };

  // Returns the innermost widget at `point` of the window that a swipe by `distance` would move, or
  // null. For `fingers`, also null if a view in it would scroll that way.
  Widget* FindSwipeable(Point point, float distance, bool fingers) const;
  void StartSwipe(const Swipe& swipe);
  // The pointer moved during a press: starts a swipe or goes on with it.
  void SwipeByPointer(Point position);
  // The same for fingers on the touchpad. Returns whether the event is used up. Over what can be
  // swiped, it holds the first bit of the way back, and adds it to `event` if they scroll after
  // all.
  bool SwipeByFingers(ScrollEvent& event);
  // Ends the swipe, if there is one, with kEnd or kCancel.
  void EndSwipe(SwipePhase phase, float velocity = 0);
  // Closes the widget that was left open, if any, but not during a swipe. Returns whether there was
  // one.
  bool CloseSwiped();
  // Returns the deepest widget at `point` of the window in `hit`, which HitTest found there.
  static Widget* Deepest(Widget* hit, Point point);
  // Returns whose tooltip is under the pointer: the nearest widget at or above what is there that
  // has one. Without an owner if there is none.
  TooltipSpot FindTooltip() const;
  void SetTooltip(TooltipState state);
  // The pointer moved: the delay of a tooltip that is not shown yet starts again.
  void RestTooltip();
  // Has a frame painted at `when`, unless one is already to come, which then asks again.
  void WakeForTooltip(std::chrono::steady_clock::time_point when);
  // Shows the tooltip if it is time, and draws it over everything else.
  void PaintTooltipLayer(Painter& painter, Size window);

  Shaper& shaper_;
  RootHost& host_;
  PictureMemory pictures_;
  Themes themes_{.window = kLightTheme};
  bool reduced_motion_ = false;
  TextMenuLabels text_menu_;
  WindowFrameState frame_;
  std::string title_;
  TitleBarLabels title_bar_labels_;
  Size size_{};          // Of the window, as of the last Paint.
  bool popup_ = false;   // See set_popup.
  bool invalid_ = true;  // Until the first Paint.
  bool error_reported_ = false;
  std::optional<Point> pointer_;                // While it is in the window.
  CursorShape cursor_ = CursorShape::kDefault;  // What the host was last told.
  bool awaits_pointer_ = false;                 // See InvalidateOnReturn.
  std::optional<uint64_t> new_focus_;           // See FocusWhenShown.
  std::optional<uint64_t> focus_request_;       // By a widget behind a layer, until the next Paint.
  std::vector<WindowShortcut> shortcuts_;
  // The shortcut that the key pressed last ran: whose it is, see RunShortcut, and its place there.
  struct HeldShortcut {
    uint64_t owner = 0;
    size_t index = 0;
  };
  std::optional<HeldShortcut> shortcut_held_;
  bool tab_held_ = false;  // The key pressed last moved the focus.
  Widget* hovered_ = nullptr;
  // The deepest widget in `hovered_` under the pointer, see Beneath. When that goes away, what it
  // was in until the next layout.
  Widget* over_ = nullptr;
  std::optional<Point> files_;     // Where files are dragged over the window.
  Widget* file_target_ = nullptr;  // Takes them there.
  Widget* pressed_ = nullptr;      // Gets all pointer events until the primary button is released.
  Widget* focused_ = nullptr;
  TextInputClient* text_input_ = nullptr;       // As the host was last told, see UpdateTextInput.
  std::array<std::optional<Glide>, 2> glides_;  // By Axis.
  std::optional<Swipe> swipe_;
  Widget* swiped_ = nullptr;  // The last one that was swiped. It may be closed again.
  // Where the primary button went down, until the pointer has moved enough to tell a swipe.
  std::optional<Point> press_at_;
  // How far the fingers on the touchpad went, until it is enough to tell a swipe. None from then
  // on, until they are lifted.
  std::optional<Point> fingers_way_ = Point{};
  // When ScrollAtEdge last scrolled, or found that it is to start. None while it has nothing to do.
  std::optional<std::chrono::steady_clock::time_point> edge_scroll_;
  uint64_t paste_target_ = 0;       // The id of the widget that last asked for the clipboard.
  Widget* popup_owner_ = nullptr;   // While its popup is open.
  std::optional<Rect> popup_area_;  // Of the owner, see Widget::OpenPopup.
  Rect popup_anchor_{};             // What was last seen of that, where the popup is.
  std::optional<Place> lost_;       // Only while there is no focus because it was lost.
  bool focus_pending_ = true;       // As in a Layer, for the content of a popup.
  bool ring_ = false;               // The focus was last moved with the keyboard.
  bool focus_by_press_ = false;     // See SetFocus. Of the widget that lost it, while there is one.
  bool keyboard_ = false;           // The last key or button that went down was a key.
  bool reveal_focus_ = false;       // The next Paint scrolls to the focused widget.
  std::optional<uint64_t> reveal_;  // The next Paint scrolls to the widget with this id instead.
  bool window_focused_ = false;
  std::vector<Layer> layers_;  // Bottom to top. Their widgets are owned by those in the trees.
  std::vector<Card> cards_;    // Likewise.
  TooltipState tooltip_;
  std::chrono::steady_clock::time_point tooltip_wake_{};  // Of the latest InvalidateAt for it.
  // These two are destroyed first, so that no widget outlives what it may call.
  std::unique_ptr<Widget> content_;
  std::unique_ptr<TitleBar> bar_;  // While `frame_.title_bar`.
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_ROOT_HPP_
