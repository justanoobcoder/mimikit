#ifndef MIMIKIT_WIDGETS_HPP_
#define MIMIKIT_WIDGETS_HPP_

// The widgets of mimikit. Each function returns an Element, which goes into a container or is the
// content of a window. Lengths are logical pixels.

#include <algorithm>
#include <cassert>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "mimikit/color.hpp"
#include "mimikit/element.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/image.hpp"
#include "mimikit/prop.hpp"
#include "mimikit/shortcut.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/text_style.hpp"
#include "mimikit/video.hpp"

namespace mimikit {

// Where the lines of a text are in the width that it has.
enum class TextAlign : uint8_t {
  kStart,  // At the left, or at the right for a paragraph from right to left, such as Arabic.
  kCenter,
  kEnd,
};

struct TextOptions {
  // Pixels per em. Without it, the size of the style.
  std::optional<float> size{};
  // 100 (thin) to 900 (black), as in OpenType and CSS.
  int weight = 400;
  // Uses the italic of the family, or its oblique, in the closest weight that it has as such. A
  // family that has neither stays upright. The letters may lean a little past the edges of the
  // text, so give it some padding in a Scroll or a list, which would cut them off.
  bool italic = false;
  // The name of an installed font family, or "monospace", "serif" or "sans-serif" for that of the
  // system. Empty for its default. Or several with commas between them, such as "Georgia, serif",
  // of which the first installed one is taken. If none is, that is the default. Characters that
  // the family lacks come from the next ones, and then from any font that has them.
  std::string family{};
  // A Color or a ThemeColor, or a signal, computed or function that gives one. Without it, the
  // color of the style.
  std::optional<Prop<ThemedColor>> color{};
  // How many lines are shown at most; 0 for no limit. Text that needs more ends the last one with
  // an ellipsis (U+2026).
  int max_lines = 0;
  // Where the lines break. What runs over the edge is drawn, but takes no clicks. With `max_lines`,
  // each line that is too wide ends with an ellipsis instead, if there is room for one.
  TextWrap wrap = TextWrap::kAnywhere;
  // How far the first line of the whole text starts from the edge, such as beside a small picture
  // that the text flows around. Below 0 it starts outside of the text, where it is drawn, but takes
  // no clicks.
  float indent = 0;
  // How high each line is, such as LineHeight::Times(1.5F). A selection and the backgrounds of a
  // RichText fill it. Without it, a line is as high as its fonts ask for.
  std::optional<LineHeight> line_height{};
  // Only shows where the text is wider than its longest line, as in a Column that stretches it, a
  // Grow or a Box with a width. In a Row or a Column that centers its children, it only moves the
  // shorter lines.
  TextAlign align = TextAlign::kStart;
  // For all paragraphs, such as from the `dir` of an HTML element.
  TextDirection direction = TextDirection::kAuto;
  // Lets the user select the text with the pointer: by dragging, by words with a double click and
  // by paragraphs with a triple one, also with Shift to extend. The selection goes to the primary
  // selection, so that the middle button pastes it. A drag held outside of a Scroll
  // around the text scrolls that, faster the further out. A press gives the text the focus,
  // which Tab passes over, but for the links of a RichText. Ctrl+C copies, Ctrl+A selects all,
  // Shift and Left or Right extend the selection, by words with Ctrl; all other keys go on to what
  // is around the text and to the shortcuts. A context menu has Copy and Select all, with the
  // labels of AppOptions::text_menu, and comes instead of that of a ContextMenu around the text.
  // Tabs show as spaces and control characters are left out. What `max_lines` cuts off is not
  // reached by the pointer, but Ctrl+A and Select all take it too. Not inside what takes the
  // pointer as a whole, such as a Button or a Clickable.
  bool selectable = false;
};

// Shows text, broken into lines at the width it gets, see TextOptions::wrap. Every newline starts a
// new line. `text` is a string, or a signal, computed or function that the widget follows.
Element Text(Prop<std::string> text, TextOptions options = {});

// A part of a RichText. What it leaves open is as in the TextOptions of the whole.
struct TextPart {
  // A newline starts a new line, as in a Text.
  std::string text{};
  std::optional<float> size{};
  std::optional<int> weight{};
  std::optional<bool> italic{};
  std::optional<std::string> family{};
  // A Color stays the same in the light and the dark theme, so prefer a ThemeColor.
  std::optional<ThemedColor> color{};
  // Behind the letters, as high as the line.
  std::optional<ThemedColor> background{};
  // Without it, only a link has one.
  std::optional<bool> underline{};
  bool strikethrough = false;
  // Makes the part a link to this, which RichTextOptions::on_link gets. Parts beside each other
  // with the same one are a single link. Without a color, it has ThemeColor::kLink.
  std::string link{};

  bool operator==(const TextPart&) const = default;
};

// What the user is told of `link` while the pointer rests on it, as a text whose parts may look
// different; nothing if it is empty. It is called once for each time the pointer comes to a link.
using LinkTooltip = std::function<std::vector<TextPart>(const std::string& link)>;

struct RichTextOptions {
  // For the text as a whole, and for what its parts leave open.
  TextOptions text{};
  // Told the `link` of a part that was clicked, or that has the focus when Enter is pressed. It
  // opens nothing by itself: see App::OpenUrl, and check first a link that is from somebody else.
  // Tab stops at each link, and a context menu copies it, with TextMenuLabels::copy_link. Without
  // this, a link is shown as any other part. Not inside what takes the pointer as a whole, such as
  // a Button or a Clickable.
  std::function<void(const std::string& link)> on_link{};
  // Shown as a Tooltip on a link that can be clicked, in place of one around the text. Without
  // this, it is the start of the link, with escapes such as %0A for characters that do not show or
  // could make it look like another link. An app that shows links from somebody else may put the
  // host first and make it bold, as a long address can hide it, and has to escape those characters
  // too. The tooltip reads from left to right, and is cut after 8 lines.
  LinkTooltip link_tooltip{};
};

// Shows a text whose parts differ in font, size or color. It is one text: its lines break as if
// it had a single style, and its letters join wherever the font and the size stay the same. `parts`
// is a vector, or a signal, computed or function that the widget follows. A change of nothing but
// colors and lines only repaints.
//
//   ui::RichText(std::vector<ui::TextPart>{
//     {.text = "Delete "}, {.text = name, .weight = 700}, {.text = "?"}})
Element RichText(Prop<std::vector<TextPart>> parts, RichTextOptions options = {});

struct SelectionAreaOptions {
  // Behind the letters that are selected, on every background: a Color or a ThemeColor, or a
  // signal, computed or function that gives one. With an alpha below 1, what the text lies on shows
  // through. Letters whose color is hard to read on it get another one while they are selected,
  // with the same alpha. Without it, a tint of the accent that shows on what the text lies on, also
  // in a SelectionArea inside of one that has a color.
  std::optional<Prop<ThemedColor>> color{};
};

// Gives all Text and RichText in `child` that are `selectable` a single selection, which a drag,
// Shift with a click or with Left and Right, and Ctrl+A take from one text into the next. They are
// in the order of the containers. A copy has each text on a line of its own. Nothing is selected
// any more once a text of the selection changes, or the one goes where it starts or ends. A
// ListView only has the rows in view, so there a selection ends when it would need another one. A
// drag has to start on a text.
//
//   ui::SelectionArea(ui::Column({.gap = 8}, ui::Text("Title", {.selectable = true}),
//                                ui::Text("Content", {.selectable = true})))
Element SelectionArea(Element child);
Element SelectionArea(SelectionAreaOptions options, Element child);

enum class ButtonKind : uint8_t {
  kNormal,
  kPrimary,  // In the accent color, for the one button of a window or dialog that matters most.
  kFlat,     // Without a background until the pointer is on it, for a toolbar.
};

// How something was clicked.
struct Click {
  // The keys that were held. With the keyboard only Shift, as Ctrl+Enter is no click but a
  // shortcut.
  bool shift = false;
  bool control = false;
};

// What a click does: a function that takes nothing or a Click, or nothing at all.
//
//   ui::Clickable({.on_click = [=](const ui::Click& click) { Choose(mail, click.shift); }}, row)
class ClickHandler {
 public:
  ClickHandler() = default;
  // The constructors are implicit, so that a function can stand in the options.
  template <typename F>
    requires std::constructible_from<std::function<void()>, F>
  ClickHandler(F function) {  // NOLINT(google-explicit-constructor): see above.
    if (std::function<void()> plain(std::move(function)); plain) {
      function_ = [plain = std::move(plain)](const Click& /*click*/) { plain(); };
    }
  }
  template <typename F>
    requires(!std::same_as<F, ClickHandler> && !std::constructible_from<std::function<void()>, F> &&
             std::constructible_from<std::function<void(const Click&)>, F>)
  ClickHandler(F function)  // NOLINT(google-explicit-constructor): see above.
      : function_(std::move(function)) {}

  explicit operator bool() const { return static_cast<bool>(function_); }
  void operator()(const Click& click = {}) const { function_(click); }

 private:
  std::function<void(const Click&)> function_;
};

struct ButtonOptions {
  // The text on the button: a string, or a signal, computed or function that gives one.
  Prop<std::string> label{};
  // Shown before the label like an Icon, in the color of the label, or alone without a label. The
  // default is none. A signal, computed or function always gets the room of an icon, also while it
  // gives an empty source.
  Prop<ImageSource> icon{};
  // Called for each click, on the UI thread.
  ClickHandler on_click{};
  // A disabled button is greyed out, ignores input and cannot have the focus. As any control that
  // had it, it gets the focus back when it is enabled, unless that has moved meanwhile.
  Prop<bool> disabled{};
  // Marks the button as the chosen one of several, such as those that switch between views: it
  // then looks like a primary button, whatever its `color`. A primary button and one with a `fill`
  // do not show it. A click does not change it: that is up to `on_click`.
  Prop<bool> selected{};
  ButtonKind kind = ButtonKind::kNormal;
  // The background, in place of that of `kind`: a Color or a ThemeColor, or what gives one, as for
  // a Text. It gets a little lighter or darker under the pointer and when pressed. A flat button
  // still has it only then, and a disabled one never. ThemeColor::kAccent looks as on a primary
  // button.
  std::optional<Prop<ThemedColor>> fill{};
  // Of the label and the icon, unless the button is disabled. Without it, they are black or white
  // on a `fill`, whichever is easier to read, and otherwise have the color of `kind`. A translucent
  // fill is judged as if it lay on the background of the window: give a color if it does not.
  std::optional<Prop<ThemedColor>> color{};
  // What assistive technology, such as a screen reader, calls the button; not shown. Without it,
  // that is the label, or else the text of a Tooltip on the button. Give one to a button that only
  // has an icon, unless its tooltip is as good.
  Prop<std::string> accessible_name{};
  // Is made true while the button is held, and false once it no longer is, for something that lasts
  // as long as that: follow it with an Effect. Held is the primary pointer button that went down on
  // the button, while the pointer is over it, or Space. So it is false again after the release,
  // while the pointer is dragged off the button, and in all the cases in which a press is given up;
  // see Button. It also is if the window or the button goes, or a dialog, a menu or another popup
  // opens. Enter, which clicks at once, and a click by assistive technology hold nothing.
  // `on_click` is called as without this.
  std::optional<Signal<bool>> pressed{};
};

// A button with its icon and label in the middle. It is clicked by a press and release of the
// primary pointer button on it, by Enter when the key goes down, or by Space when the key comes up,
// as in web browsers and most desktops. A press is given up, without a click, if the button is
// disabled or removed, or the window or (for Space) the button loses the focus, or the pointer
// leaves the window.
Element Button(ButtonOptions options);

struct ClickableOptions {
  // As for a Button.
  ClickHandler on_click{};
  Prop<bool> disabled{};
  // Marks it as chosen, by `selected_fill` behind the child. A click does not change that: it is up
  // to `on_click`.
  Prop<bool> selected{};
  // Without it, that of a selected row in a sidebar. It gets a little lighter or darker under the
  // pointer and when pressed.
  std::optional<Prop<ThemedColor>> selected_fill{};
  // The background under the pointer and when pressed, while it is not selected. Without it, that
  // of a flat Button. Color{.alpha = 0} for none.
  std::optional<Prop<ThemedColor>> hover_fill{};
  // Of the corners of the background and the focus ring.
  float radius = 6;
  // As for a Button. Without it, all text in the child and the names of the pictures there.
  Prop<std::string> accessible_name{};
};

// Makes all of `child` one thing to click, for what a Button cannot show, such as a heading that
// folds what is below it. It is clicked like a Button, and has a background only while the pointer
// is on it or it is selected. It adds no space around the child: use a Box for that. What is in the
// child gets no clicks of its own, so it must have no buttons or other controls.
//
//   ui::Clickable({.on_click = [open] { open.set(!open.Peek()); }},
//                 ui::Text("Folders", {.size = 11}))
Element Clickable(ClickableOptions options, Element child);

// Sets `hovered` to whether the pointer is over `child`, also while it is over a button in it, such
// as to show what can be done with a row. During a press it only counts for what was pressed.
// `hovered` changes soon after the pointer has moved, not at once. In a Clickable or a Link it does
// not work, so put it around those. It is false once `child` or the window is gone, and in a Stack
// it does not count where `child` lets the pointer through. Layout cannot tell it from `child`.
Element HoverArea(const Signal<bool>& hovered, Element child);

struct HoverAreaOptions {
  // Set as `hovered` above.
  Signal<bool> hovered{false};
  // Makes it false also once the pointer has not moved for this long, until it moves again, such as
  // for controls that hide. As long as something in the child is held or has a menu, a dialog or
  // another popup open, it stays true, also if the pointer is elsewhere, and the time starts anew
  // when that ends. The focus of the keyboard does not count: have a key show the controls too.
  // WindowOptions::hide_idle_pointer hides the pointer after 3 seconds.
  std::optional<std::chrono::milliseconds> idle_after{};
};

// The same with options.
//
//   ui::HoverArea({.hovered = shown, .idle_after = std::chrono::seconds(3)},
//                 ui::Stack({}, ui::Video(feed), ui::Fade(shown, Controls())))
Element HoverArea(const HoverAreaOptions& options, Element child);

struct DropAreaOptions {
  // Gets the absolute paths of the files that were dropped, at least one and in the order that the
  // other app gives them. One can be a directory. Read them in a job of App::Spawn.
  std::function<void(const std::vector<std::string>& paths)> on_drop{};
  Prop<bool> disabled{false};
  float radius = 6;  // Of the corners of the frame, for a child that has round ones.
};

// Takes files that the user drags from another app and drops on `child`, such as to attach them.
// While they are over it, it has a frame in the accent color. Of nested ones the innermost counts.
// Only copies: the other app keeps its files. Offer a button that does the same with
// App::OpenFiles, as a drag cannot be done with the keyboard. In a Stack it takes nothing where
// `child` lets the pointer through. Layout cannot tell it from `child`.
//
//   ui::DropArea({.on_drop = [attach](const std::vector<std::string>& paths) { attach(paths); }},
//                Message())
Element DropArea(DropAreaOptions options, Element child);

struct LinkOptions {
  // What the link leads to. While it is empty, `child` is shown as it is.
  Prop<std::string> link{};
  // As in RichTextOptions, so that both can have the same functions. Without `on_link`, `child` is
  // shown as it is.
  std::function<void(const std::string& link)> on_link{};
  LinkTooltip link_tooltip{};
  // As for a Clickable.
  Prop<std::string> accessible_name{};
};

// Makes all of `child` a link, such as a picture or a Box in a mail or on a page. For words in a
// text, use a RichText. It is clicked, or reached with Tab and opened with Enter, shows where it
// leads in a tooltip, and a context menu copies it. It looks like `child` alone, but for the focus
// ring. What is in it gets no clicks and has no tooltips of its own, so it must have no controls,
// and a selection cannot start there.
//
//   ui::Link({.link = "https://example.org", .on_link = Open},
//            ui::Image(banner, {.alt = "Example"}))
Element Link(LinkOptions options, Element child);

// When a Scroll, a ListView or a TextArea whose content does not fit shows the indicator of its
// position.
enum class ScrollbarMode : uint8_t {
  kAlways,
  // While the keyboard focus of the window is in it, the pointer is over it, or it scrolls. A
  // second after the last of these it fades away. It is also shown for a second at first.
  kAuto,
  kHidden,
};

// Reads and sets how far a Scroll is scrolled. Like a Signal it is a cheap handle whose copies are
// the same one. Give it to one Scroll. For a ListView see ListHandle.
//
//   const ui::ScrollHandle page;
//   ui::Scroll(std::move(text), {.handle = page});
//   ui::Button({.label = "To the top", .on_click = [page] { page.ScrollTo({}); }})
class ScrollHandle {
 public:
  // How far the content is moved to the left and up, as last shown. Not followed as a signal is.
  Point position() const { return state_->position; }
  // Shows the content from `position` on, or as near to that as it can be scrolled. At once,
  // without gliding, together with what else the same handler changes. If the Scroll is not there
  // yet, once it is.
  void ScrollTo(Point position) const {
    state_->wanted = position;
    state_->requests.Update([](uint64_t& count) { ++count; });
  }

  // For the library.
  void SetPosition(Point position) const { state_->position = position; }
  // For the library: returns what ScrollTo asked for last, once.
  std::optional<Point> TakeRequest() const { return std::exchange(state_->wanted, std::nullopt); }
  // For the library: changes with each request.
  const Signal<uint64_t>& requests() const { return state_->requests; }

 private:
  struct State {
    Point position{};
    std::optional<Point> wanted{};
    Signal<uint64_t> requests{0};
  };

  std::shared_ptr<State> state_ = std::make_shared<State>();
};

// Moves the keyboard focus to the widget it was given to, such as from a shortcut or a menu. Like a
// Signal it is a cheap handle whose copies are the same one.
//
//   const ui::FocusHandle search;
//   ui::TextField({.value = query, .focus = search});
//   ui::Button({.label = "Find", .on_click = [search] { search.Focus(); }})
class FocusHandle {
 public:
  // Gives the widget the focus as Tab does: scrolled into view, and in a TextField with its text
  // selected, while a TextArea keeps its caret and selection. Does nothing while the widget is
  // disabled or behind a dialog, unless the same handler closes that.
  //
  // A widget that is not there yet, as in a row or a dialog that the same handler adds, gets the
  // focus once it is shown, unless the user presses a key or a button before it is made.
  void Focus() const;
  // Whether the widget has the focus of a window that has it too. Followed like a signal. Once the
  // window is gone, it stays as it was until another widget gets the handle.
  bool focused() const { return focused_.get(); }

  // For the library.
  void SetFocused(bool focused) const { focused_.set(focused); }
  // For the library: which press of the user the last call of Focus came after, or 0 once a widget
  // has answered it.
  const Signal<uint64_t>& request() const { return request_; }

 private:
  Signal<uint64_t> request_{0};
  Signal<bool> focused_{false};
};

// What is drawn around the text of a TextField or a TextArea.
enum class FieldFrame : uint8_t {
  // A background and a border, which the focus ring replaces.
  kAlways,
  // As kAlways while the field has the focus or its menu is open. Else only a background, which
  // stands out from what is around it and changes under the pointer, or the border of `invalid`.
  // For fields that repeat, as in the rows of a table, where many borders are too much. The size is
  // the same.
  kOnFocus,
  // No background, border, focus ring or padding, so that the text lines up with a label beside it
  // and the app may put the field in a Box of its own. The caret then shows the focus.
  kNone,
};

struct TextFieldOptions {
  // The text, shown and written: every edit of the user sets it, and setting it changes the text.
  // Line breaks, tabs and control characters are not shown, and the signal keeps them until the
  // user edits.
  Signal<std::string> value{std::string()};
  // Shown while the field is empty.
  Prop<std::string> placeholder{};
  // Shown before the text like an Icon, in the color of the placeholder, such as a magnifier. As
  // for a Button.
  Prop<ImageSource> icon{};
  // Shown in a small frame at the right while the field is empty and has no focus, such as the key
  // that leads to it.
  Prop<std::string> hint{};
  // Shows a dot for each letter. The text cannot be copied, and input methods are not told it.
  bool password = false;
  // Takes only the digits 0 to 9, for a whole number: all else that is typed, pasted or composed is
  // left out, and text without any digit does nothing. A `value` with other characters shows only
  // its digits, and keeps the rest until the user edits. The app still checks the range. Input
  // methods are off in the field, as digits need none.
  bool digits_only = false;
  // Gives the frame the color ThemeColor::kError and tells assistive technology that the text is
  // wrong. Say beside the field what is wrong. A disabled field does not show it, nor does one with
  // FieldFrame::kNone.
  Prop<bool> invalid{};
  // A disabled field is greyed out, ignores input and cannot have the focus. It still follows
  // `value`.
  Prop<bool> disabled{};
  // Called for Enter, once for each press, on the UI thread.
  std::function<void()> on_submit{};
  // What keys do in place of what the field does with them, such as to go through a list below it.
  // They rest while an input method composes, as the keys are then for that. Only here "Tab" is a
  // key too: without a shortcut for it, or while that is disabled, it moves the focus.
  //
  //   {.keys = {.key = "Down"}, .on_press = Next, .disabled = no_list, .repeats = true}
  std::vector<WindowShortcut> shortcuts{};
  // Where the caret is and what is selected, shown and written like `value`, in the text as the
  // field has it. It starts there. While an input method composes, that is where the new text goes,
  // which `value` does not have yet.
  //
  // With it, a `value` that the app sets does not move the caret, but for one past the end of the
  // text. To change both, set them in one Batch.
  std::optional<Signal<TextSelection>> selection{};
  // Called with what is pasted, on the UI thread. `value` has all that was typed by then. What it
  // returns goes into the field in its place, or nothing if that is empty.
  std::function<std::string(const std::string& text)> on_paste{};
  // Of the text and the placeholder, as in TextOptions.
  float size = 14;
  int weight = 400;
  std::string family{};
  // Lets the app give the field the focus.
  std::optional<FocusHandle> focus{};
  // What is drawn around the text.
  FieldFrame frame = FieldFrame::kAlways;
  // As for a Button. Without it, the placeholder. A Text beside the field does not name it.
  Prop<std::string> accessible_name{};
};

// A field for one line of text, that input methods can compose in. It is edited with the usual keys
// (Left, Right, Home, End, with Shift to select and Ctrl to go by word; Backspace, Delete; Ctrl+A,
// C, X, V, Z, and Ctrl+Y or Ctrl+Shift+Z to redo) and with the pointer (a click, a drag, a double
// click for a word, which a drag then selects by, a triple one for everything). Tab moves the focus
// to it and selects all.
//
// A press of the secondary button, the Menu key or Shift+F10 open a menu with Undo, Redo, Cut,
// Copy, Paste and Select all, whose labels AppOptions::text_menu has. A press outside of the
// selection moves the caret there first. A password field has neither Cut nor Copy, and a disabled
// field has no menu.
//
//   const ui::Signal<std::string> name{std::string()};
//   ui::TextField({.value = name, .placeholder = "Your name"})
Element TextField(TextFieldOptions options);

struct TextAreaOptions {
  // The text, shown and written: every edit of the user sets it, and setting it changes the text.
  // Every line break is shown as one, "\r\n" too, a tab as a space and control characters not at
  // all, and the signal keeps them until the user edits.
  Signal<std::string> value{std::string()};
  // Shown while the area is empty, wrapped like the text.
  Prop<std::string> placeholder{};
  // As for a TextField.
  Prop<bool> invalid{};
  // A disabled area is greyed out, takes no input and cannot have the focus. It still follows
  // `value` and can be scrolled.
  Prop<bool> disabled{};
  // As for a TextField.
  std::optional<Signal<TextSelection>> selection{};
  // Of the text and the placeholder, as in TextOptions.
  float size = 14;
  int weight = 400;
  std::string family{};
  // Lets the app give the area the focus.
  std::optional<FocusHandle> focus{};
  // How many lines of text the area is high, unless the layout says otherwise, as Grow or a Box do.
  // At least 1.
  int rows = 4;
  // When the indicator of the position is shown, while the text does not fit. As for a Scroll.
  Prop<ScrollbarMode> scrollbar{ScrollbarMode::kAuto};
  // As for a TextField. With or without a frame, the scrollbar has a strip of its own at the
  // right, unless `scrollbar` is kHidden.
  FieldFrame frame = FieldFrame::kAlways;
  // Has Tab indent the text instead of moving the focus, for notes or code: by spaces up to the
  // next multiple of 4 letters, or all lines of a selection of several. Shift+Tab takes that back.
  // Ctrl+Tab and Ctrl+Shift+Tab then move the focus.
  bool tab_indents = false;
  // As for a TextField.
  Prop<std::string> accessible_name{};
};

// A field for text of several lines, that input methods can compose in. Lines that are too long are
// wrapped, and what does not fit its height is scrolled, by the wheel, the touchpad, its scrollbar,
// or a selection dragged past its top or bottom. It stretches in a Column.
//
// Enter, also with Shift, starts a new line; with Ctrl or another command modifier it goes to what
// is around the area, such as a shortcut. Tab moves the focus, unless `tab_indents` is set. It is
// edited with the keys of a TextField, but Home and End go to the ends of the line as it is
// wrapped, with Ctrl to those of the text, and Up, Down, Page Up and Page Down move by such lines.
// A double click selects a word, a triple one a paragraph, up to the next line break, and a drag
// that starts with it goes on by words or paragraphs.
//
// Edits and moves by keys bring the caret into view. A click, a context menu and Ctrl+A scroll
// nothing, neither the area nor what is around it, and a value that the app sets does not either.
//
// It has the context menu of a TextField.
//
// A dialog that opens with the focus on it shows the start of the text, although the caret is at
// the end: a key brings the view to the caret. Only a Scroll around the area that is lower than it
// scrolls to its end.
//
//   const ui::Signal<std::string> notes{std::string()};
//   ui::TextArea({.value = notes, .placeholder = "Notes", .rows = 6})
Element TextArea(TextAreaOptions options);

struct CheckboxOptions {
  // Whether there is a tick: every click of the user sets it, and setting it moves the tick.
  Signal<bool> checked{false};
  // Shows a dash in place of the tick or its absence, for a box that stands for several others of
  // which only some are checked. A click still changes `checked` alone: what follows from it, and
  // when this ends, is up to the app.
  Prop<bool> mixed{false};
  // Beside the box; without one only the box is shown.
  Prop<std::string> label{};
  // A disabled checkbox is greyed out, ignores input and cannot have the focus. It still follows
  // `checked`.
  Prop<bool> disabled{false};
  // As for a Button. Without it, the label, or else the text of a Tooltip.
  Prop<std::string> accessible_name{};
};

// A box with a tick, a dash or nothing, and a label that wraps. A click on the box or the label, or
// Space, changes `checked`, as for a Button; Enter does not, and goes to the widgets around it.
//
//   const ui::Signal<bool> agreed(false);
//   ui::Checkbox({.checked = agreed, .label = "I agree"})
Element Checkbox(CheckboxOptions options);

// The same with any content as the label, in place of `label` in the options, such as a RichText
// for a task that is struck out once it is done. A click on it changes `checked` too, so it must
// have no links, buttons or other controls. The box is beside the first line of a Text or RichText,
// and in the middle of the height of anything else, such as a Column of texts. While it is
// disabled, text without a color of its own is greyed out.
//
//   ui::Checkbox({.checked = done}, ui::RichText([done] {
//     return std::vector<ui::TextPart>{{.text = "Buy milk", .strikethrough = done.get()}};
//   }))
Element Checkbox(CheckboxOptions options, Element label);

struct SwitchOptions {
  // Whether the knob is at the right: every click of the user sets it, and setting it moves the
  // knob. The knob slides there, however it was set.
  Signal<bool> on{false};
  // Beside the switch; without one only the switch is shown.
  Prop<std::string> label{};
  // As for a Checkbox.
  Prop<bool> disabled{false};
  // As for a Checkbox.
  Prop<std::string> accessible_name{};
};

// A switch for a setting that applies at once. It is used like a Checkbox.
//
//   ui::Switch({.on = wifi, .label = "Wi-Fi"})
Element Switch(SwitchOptions options);

struct ShortcutFieldOptions {
  // The shortcut, shown and written; std::nullopt for none.
  Signal<std::optional<Shortcut>> value{std::nullopt};
  // Asked about each shortcut before it is written to `value`, on the UI thread. Returns false to
  // refuse one, such as one that is taken; the field then waits on for another. Without it, all are
  // taken.
  std::function<bool(const Shortcut&)> accept{};
  // Called on the UI thread while the field records, once for each press that is no shortcut as it
  // lacks Ctrl, Alt or Super, such as K alone, however long it is held. The field waits on. Not
  // called for a modifier alone, nor for a key that cannot be recorded at all.
  std::function<void()> on_missing_modifier{};
  // Shown while it waits for the keys.
  Prop<std::string> prompt{std::string("Press a shortcut")};
  // Shown while there is no shortcut.
  Prop<std::string> placeholder{};
  // As for a Button.
  Prop<bool> disabled{};
  // As for a Button. What the field shows is then the description, and without it the name.
  Prop<std::string> accessible_name{};
};

// A field that shows a shortcut, such as "Ctrl + Alt + K", and records another one: after a click,
// Space or Enter, it takes the next key pressed with Ctrl, Alt or Super, or F1 to F12. It waits on
// after other keys. Escape, Tab, a click that moves the focus or a window that loses it end that
// and change nothing. ShortcutLabel gives what it shows. It only records: acting on the shortcut is
// up to the app. Keys that the window system uses itself never arrive.
//
//   const ui::Signal<std::optional<ui::Shortcut>> open{ui::Shortcut{.control = true, .key = "k"}};
//   ui::ShortcutField({.value = open})
Element ShortcutField(ShortcutFieldOptions options);

struct SliderOptions {
  // Where the knob is. Every move by the user sets it, and setting it moves the knob. A value
  // outside of the range is shown at the nearer end and left as it is.
  Signal<double> value{0.0};
  // The range. With `min` not below `max`, or an end that is not a finite number, the knob stays at
  // the left and nothing is written.
  double min = 0;
  double max = 1;
  // The values to choose from are `min` plus whole steps, and `max`. 0 means any value.
  double step = 0;
  // Shows a dot on the track at each value to choose from, for a slider with a few steps. There are
  // none without a `step` or where the steps are too close to tell apart, and the last step has
  // none where it is too close to `max`.
  bool marks = false;
  // As for a Checkbox.
  Prop<bool> disabled{false};
  // As for a Button. Without it, the text of a Tooltip on the slider.
  Prop<std::string> accessible_name{};
  // Set to the value that a press would choose where the pointer is, and to none when it leaves or
  // the slider is gone, such as to show the time there. During a drag it goes on outside of the
  // slider. As with a HoverArea, that is soon after the pointer has moved, not at once.
  std::optional<Signal<std::optional<double>>> hovered{};
};

// A knob on a track, to choose a number. A press anywhere on it moves the knob there, and a drag
// moves it along, also outside of the slider. Left and Down, and Right and Up, move by a step (a
// hundredth of the range without one), Page Down and Page Up by ten, Home and End go to the ends.
// The wheel is left to the Scroll around it. It takes the width it is given.
//
//   const ui::Signal<double> volume{50.0};
//   ui::Slider({.value = volume, .max = 100, .step = 1})
Element Slider(SliderOptions options);

// The same on a track that the app draws, such as a day with a mark for each thing that happened:
// `min` is at the left edge of `track` and `max` at the right one. The track is as high as it wants
// to be, and what is in it gets no input. In place of the knob there is a line over all of its
// height, which shows on any color. There are no `marks`.
//
//   ui::Slider({.value = hour, .max = 24, .hovered = over}, ui::Box({.height = 24}, Day()))
Element Slider(SliderOptions options, Element track);

struct ProgressBarOptions {
  // How much is done, from 0 to 1; values outside are shown at the nearer end. std::nullopt, the
  // default, means that it is unknown.
  Prop<std::optional<double>> value{};
  // As for a Slider.
  Prop<std::string> accessible_name{};
};

// A bar that fills up as something goes on. While the value is unknown, a part of it moves back and
// forth, which draws a frame after another for as long as the bar is in view. It takes the width it
// is given, and no input.
//
//   const ui::Signal<std::optional<double>> done{std::nullopt};
//   ui::ProgressBar({.value = done})
Element ProgressBar(ProgressBarOptions options);

// Where the children of a Column or a Row go across it: horizontally in a Column, vertically in a
// Row.
enum class Align : uint8_t {
  kStart,  // Left or top.
  kCenter,
  kEnd,      // Right or bottom.
  kStretch,  // As wide as the Column, or as high as the Row.
};

// How an Image puts its picture into its bounds.
enum class Fit : uint8_t {
  kContain,  // As large as fits, in its shape.
  kCover,    // As small as covers them, in its shape; what reaches past is cut off.
  kFill,     // Stretched to them.
  kOwnSize,  // At its own size, times `zoom`; what reaches past them is cut off.
};

struct ImageOptions {
  // What the image takes in the layout, whatever it holds, so that nothing moves when it arrives.
  // Without it, the size of the image, its pixels counting as logical ones, which is 0 until
  // the file has been read. With less width than that it keeps its shape.
  std::optional<Size> size{};
  // Without `size`: how wide or high the image is, unless its place is narrower, where it gets
  // smaller in the same shape. With only one of them, the other side is by the shape of the image,
  // which is not known until the file has been read, so give both where they are known.
  std::optional<float> width{};
  std::optional<float> height{};
  Fit fit = Fit::kContain;
  // With kOwnSize, how many logical pixels one of the picture is wide. The others do not use it. A
  // very large picture is then less sharp, as what is cut off costs memory too.
  float zoom = 1;
  // Where the picture is in the bounds of the image, if they have another shape or size. With
  // kCover and kOwnSize it is also the part of a larger picture that is seen. kStretch is as
  // kStart; to stretch it, use Fit::kFill.
  Align horizontal = Align::kCenter;
  Align vertical = Align::kCenter;
  // Shown instead of an image that cannot be decoded, on one line; nothing if it is empty. It is
  // also what assistive technology calls the image, which without it or a Tooltip is not told of
  // the image at all.
  Prop<std::string> alt{};
  // Of the corners of the image's bounds, at which the picture is cut off; at most half of the
  // shorter side. A picture that does not fill the bounds, as with kContain, gets the corners
  // itself. The alt text is not cut.
  float radius = 0;
  // Whether an animated image plays. While this is false it shows its first frame, and keeps no
  // others in memory; it then begins anew.
  Prop<bool> animated{true};
};

// Shows the image of `source`: an ImageSource, or a signal, computed or function that gives one.
// It is decoded on a worker when it is first painted, at the size it is shown at, so an image that
// has not been scrolled into view yet costs nothing. A failure is not an error of the app. When
// `source` gives another image, the old one goes at once. An empty one shows nothing. In a Row that
// is short of room, it shrinks down to nothing.
//
// An animated GIF or WebP plays on its own, as often as the file says, and then stays on its last
// frame; if a frame cannot be decoded, on the one before, and if decoding has fallen a second
// behind what is shown, on the latest. It only moves while it is painted: out of view or in a
// hidden window it costs nothing, and goes on from where it was. Each Image plays for itself, also
// of one source.
//
// For a picture behind other widgets, make it the first child of a Stack, with a `size` of 0 by 0:
// it then fills the Stack without making it larger.
//
// Keep the ImageSource: each one is decoded for itself, so a function that makes a new one does so
// every time it is called.
//
//   const ui::ImageSource photo = ui::ImageSource::File("/usr/share/backgrounds/a.jpg");
//   ui::Image(photo, {.size = ui::Size{160, 90}, .fit = ui::Fit::kCover, .alt = "A lake"})
Element Image(Prop<ImageSource> source, ImageOptions options = {});

struct IconOptions {
  // The width and the height.
  float size = 16;
  // As for a Text. Without it, that of the text around the icon.
  std::optional<Prop<ThemedColor>> color{};
  // What assistive technology calls the icon, for one that tells something the text around it does
  // not. Without it or a Tooltip, it is not told of the icon.
  Prop<std::string> accessible_name{};
};

// A square that shows the shape of an image in one color: only its alpha counts, so the colors in
// the file do not matter. It is decoded to the exact physical pixels, which keeps an SVG sharp. An
// image that is not square is centred. `source` is as for an Image; while it is decoded, and if
// that fails, the square is empty. It does not shrink, and of an animation it shows the first
// frame.
//
//   const ui::ImageSource plus = ui::ImageSource::Bytes(
//     R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16">
//          <path d="M7 2h2v5h5v2H9v5H7V9H2V7h5z"/>
//        </svg>)");
//   ui::Icon(plus, {.size = 20})
Element Icon(Prop<ImageSource> source, IconOptions options = {});

struct VideoOptions {
  // What the video takes in the layout, whatever its frames are. Without it, all of the room there
  // is, or nothing in a direction without a limit, such as the height in a Column: use Grow there.
  std::optional<Size> size{};
  // Without `size`: one side, in place of the room there is.
  std::optional<float> width{};
  std::optional<float> height{};
  // As for an Image. With kOwnSize a pixel of the frame is as large as a logical one.
  Fit fit = Fit::kContain;
  Align horizontal = Align::kCenter;
  Align vertical = Align::kCenter;
  // Of the corners of the bounds, at which the frame is cut off; at most half of the shorter side.
  // A frame that does not fill the bounds, as with kContain, gets the corners itself.
  float radius = 0;
  // Behind the frame, in all of the bounds. Without it, what is below is seen until the first frame
  // and beside one that does not fill the bounds.
  std::optional<Prop<ThemedColor>> background{};
  // What assistive technology calls the video, which without it or a Tooltip is not told of it.
  Prop<std::string> accessible_name{};
  // The width divided by the height, such as 16.0F / 9 for the shape of the frames. The video then
  // takes the largest size of that shape in the room there is, of which `width` or `height`
  // replaces one side. In a direction without a limit, the other side decides. It does nothing with
  // `size`, with `width` and `height` both, or if it is not a finite number above 0.
  //
  // A container that stretches the video, or a Grow, still gives it more: have a Box center it.
  std::optional<float> aspect_ratio{};
};

// Shows the latest frame that the app has pushed into `stream`, such as from a camera. The library
// decodes no video and plays no sound. A new frame only repaints, and out of view it does not keep
// the window drawing. In a Row that is short of room, it shrinks down to nothing.
//
//   ui::Grow(ui::Video(camera, {.fit = ui::Fit::kCover, .accessible_name = "Front door"}))
//
// A Stack is as large as its largest child, so on a video with an `aspect_ratio` a caption lies on
// the picture. It must not be wider than that: a Row with a Grow takes all the room there is.
//
//   ui::Box({.horizontal = ui::Align::kCenter, .vertical = ui::Align::kCenter},
//           ui::Stack({.vertical = ui::Align::kEnd},
//                     ui::Video(camera, {.aspect_ratio = 16.0F / 9}), ui::Text("Front door")))
Element Video(VideoStream stream, VideoOptions options = {});

struct SegmentedOptions {
  // What there is to choose from, from left to right.
  std::vector<std::string> items{};
  // The place of the chosen item in `items`, shown and written; -1, or any place that is not in the
  // list, for none.
  Signal<int> selected{-1};
  // As for a Checkbox.
  Prop<bool> disabled{false};
  // Of all of it, as for a Slider. The items have their own.
  Prop<std::string> accessible_name{};
};

// A few choices side by side in a frame, with the chosen one marked. A click chooses one, and Left,
// Right, Home and End do while it has the focus, at once. For more than a handful of items, or
// where they may be too wide, use a Select: a Segmented takes the width it needs on one line and
// does not shrink. In a Column that stretches its children, the frame is as wide as the Column, so
// put it in a Row to keep it around the items.
//
//   const ui::Signal<int> size{0};
//   ui::Segmented({.items = {"Small", "Medium", "Large"}, .selected = size})
Element Segmented(SegmentedOptions options);

// One of the things to choose from in a ChoiceGrid.
struct ChoiceItem {
  // What it is, for assistive technology, and shown below it if `show_names` says so.
  std::string name{};
  // Builds what it shows, once. It gets no clicks of its own, so it must have no buttons or other
  // controls. Without one, the item shows nothing.
  std::function<Element()> content{};
};

struct ChoiceGridOptions {
  std::vector<ChoiceItem> items{};
  // As for a Segmented.
  Signal<int> selected{-1};
  // How many are in a row, all as wide, which together fill the width there is. Without it, each
  // one is as wide as its content, and a row has as many as fit.
  std::optional<int> columns{};
  // The space between two items, to the side and down. Each item also has 4 pixels around its
  // content, for the line that marks it.
  float gap = 0;
  // Of the corners of the contents, which that line follows.
  float radius = 0;
  // Whether the names are shown, each centered below its content and that of the chosen one in
  // bold.
  bool show_names = true;
  // As for a Checkbox. The contents keep the colors that the app gave them.
  Prop<bool> disabled{false};
  // As for a Segmented.
  Prop<std::string> accessible_name{};
};

// Things to look at of which one is chosen, such as pictures of themes or dots of colors. The
// chosen one has a line in the accent color around it. A click chooses one, and so do the arrow
// keys, Home and End while it has the focus, at once. For plain texts, use a Segmented or a Select.
//
//   const ui::Signal<int> color{0};
//   const std::vector<ui::ChoiceItem> dots{{"Red", [] { return Dot(kRed); }},
//                                          {"Blue", [] { return Dot(kBlue); }}};
//   ui::ChoiceGrid({.items = dots, .selected = color, .radius = 10, .show_names = false})
Element ChoiceGrid(ChoiceGridOptions options);

struct SelectOptions {
  // What there is to choose from: a std::vector<std::string>, or what gives one. It can change
  // while the list is open. Without items no list opens.
  Prop<std::vector<std::string>> items{};
  // The place of the chosen item in `items`, shown and written; -1, or any place that is not in the
  // list, for none. It stays the same number when the items change.
  Signal<int> selected{-1};
  // Shown while there is none.
  Prop<std::string> placeholder{};
  // A disabled Select is greyed out, ignores input and cannot have the focus.
  Prop<bool> disabled{};
  // As for a Button. The chosen item, or the placeholder, is then the description, and without it
  // the name.
  Prop<std::string> accessible_name{};
};

// Shows one of several texts, and lets the user choose another one from a list in a popup, which
// may be larger than the window. A click, Space or Enter opens it; in it, the arrow keys and Enter
// or a click choose, and Escape or a click elsewhere closes it. The wheel still scrolls the window
// around it, and the popup follows until the Select is out of view. Up and Down choose the next one
// without opening it. Tab moves the focus to it.
//
// Typing goes to the item that starts with what was typed, ignoring case and the diacritics of
// Latin letters: "d" finds "Đà Nẵng", and so does a letter with another diacritic. The same
// letter again goes to the next item that starts with it, and what was typed is forgotten a second
// after the last letter. With the list open the item is marked for Enter, and else it is chosen at
// once. Within that second Space is typed too, and does not open the list.
//
//   const ui::Signal<int> size{0};
//   ui::Select({.items = std::vector<std::string>{"Small", "Large"}, .selected = size})
Element Select(SelectOptions options);

// Where the children of a Column or a Row go along it, when they do not fill it: top to bottom in a
// Column, left to right in a Row.
enum class Justify : uint8_t { kStart, kCenter, kEnd };

struct FlexOptions {
  // The space between two children.
  float gap = 0;
  // The space around all children, on each side.
  float padding = 0;
  // Stretching is the default, as in CSS: the text of a Column then wraps at its width, and the
  // controls of a form line up on both sides.
  Align align = Align::kStretch;
  Justify justify = Justify::kStart;
};

struct StackOptions {
  // Where the children go that are smaller than the Stack, from the left to the right and from the
  // top to the bottom. Stretched ones are as large as the Stack.
  Align horizontal = Align::kStretch;
  Align vertical = Align::kStretch;
};

struct ScrollOptions {
  // When the indicator is shown. While it is not, its strip belongs to the content, and all other
  // ways to scroll still work.
  Prop<ScrollbarMode> scrollbar{ScrollbarMode::kAlways};
  // Of the indicator, as for a Text. It lies over the content, so one with an alpha below 1 leaves
  // that readable. Without it, a translucent gray of the theme.
  std::optional<Prop<ThemedColor>> scrollbar_color{};
  // Whether it scrolls to the side too. The child then gets the width it wants, but at least that
  // of the Scroll, so its text does not wrap, unless a Percent or a Table gives it a part of that
  // width only.
  bool horizontal = false;
  // To read and set how far it is scrolled.
  std::optional<ScrollHandle> handle{};
};

// How a ListView marks the selected row and the one under the pointer.
enum class RowStyle : uint8_t {
  kPlain,    // Fills it from side to side. As for kRounded, the selected one gets the accent color,
             // and what is in it the colors that are readable there, unless the app gave a Color.
  kRounded,  // Fills it with round corners, a little apart from the rows beside it.
  kSidebar,  // As kRounded, but the selected one is pale, with a bar in the accent color at its
             // left. Give the rows 16 pixels or more of padding there.
  kPale,     // As kSidebar, without the bar: for rows that show in some other way too which one is
             // selected, such as by what is beside the list.
};

namespace detail {

template <typename... Children>
std::vector<Element> Collect(Children&&... children) {
  std::vector<Element> list;
  list.reserve(sizeof...(children));
  (list.push_back(std::forward<Children>(children)), ...);
  return list;
}

// Stands for the place of an item that was not in the list before.
inline constexpr std::size_t kNewRow = static_cast<std::size_t>(-1);

template <typename T, typename KeyFunction>
using KeyOf = std::remove_cvref_t<std::invoke_result_t<KeyFunction&, const T&>>;

// Finds places in a list by the hashes of the keys there. Not a std::unordered_map, which takes
// long to compile for each type of key.
class PlaceIndex {
 public:
  // Makes room for `count` places.
  explicit PlaceIndex(std::size_t count = 0);

  // Adds the next place, counted from 0. At most as many as there is room for.
  void Add(std::size_t hash);
  // Return the places with `hash`, one after another, and then kNewRow.
  std::size_t First(std::size_t hash) const;
  std::size_t Next(std::size_t place) const;

 private:
  struct Entry {
    std::size_t hash;
    std::size_t next;  // In the same bucket, or kNewRow.
  };

  std::size_t Match(std::size_t place, std::size_t hash) const;

  std::vector<std::size_t> buckets_;  // The first place of each, or kNewRow. A power of two.
  std::vector<Entry> entries_;
};

// The items of a For or a ListView, and which place each key has.
template <typename T, typename KeyFunction>
class KeyedItems {
 public:
  using Key = KeyOf<T, KeyFunction>;

  struct Change {
    std::vector<T> items{};           // Without those whose key an earlier one has.
    std::vector<std::size_t> from{};  // Where each of them was after the last Read, or kNewRow.
  };

  KeyedItems(Prop<std::vector<T>> items, KeyFunction key)
      : items_(std::move(items)), key_(std::move(key)) {}

  bool is_constant() const { return items_.is_constant(); }

  // Reads the items, which subscribes the running effect to them.
  Change Read() {
    Change change{.items = items_.get()};
    if (items_.is_constant()) {
      items_ = std::vector<T>();  // Nobody reads them again.
    }
    std::vector<T>& items = change.items;
    const UntrackedScope untracked;
    Places places{.keys = {}, .index = PlaceIndex(items.size())};
    places.keys.reserve(items.size());
    change.from.reserve(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
      Key key = KeyFor(items[i]);
      const std::size_t hash = std::hash<Key>()(key);
      if (places.Find(key, hash) != kNewRow) {
        continue;
      }
      change.from.push_back(places_.Find(key, hash));
      const std::size_t count = places.keys.size();
      if (count != i) {
        items[count] = std::move(items[i]);
      }
      places.keys.push_back(std::move(key));
      places.index.Add(hash);
    }
    items.erase(items.begin() + static_cast<std::ptrdiff_t>(places.keys.size()), items.end());
    places_ = std::move(places);
    return change;
  }

  Key KeyFor(const T& item) { return std::invoke(key_, item); }

  // Returns where the item with `key` is, or kNewRow.
  std::size_t Find(const Key& key) const { return places_.Find(key, std::hash<Key>()(key)); }
  // Likewise, looking at `guess` first, which spares the hash if it is there.
  std::size_t Find(const Key& key, std::size_t guess) const {
    return guess < places_.keys.size() && places_.keys[guess] == key ? guess : Find(key);
  }

 private:
  struct Places {
    std::vector<Key> keys{};
    PlaceIndex index{};

    std::size_t Find(const Key& key, std::size_t hash) const {
      std::size_t place = index.First(hash);
      while (place != kNewRow && !(keys[place] == key)) {
        place = index.Next(place);
      }
      return place;
    }
  };

  Prop<std::vector<T>> items_;
  KeyFunction key_;
  Places places_;
};

// The items of a For and their rows, whatever the types.
class KeyedRows {
 public:
  KeyedRows() = default;
  KeyedRows(const KeyedRows&) = delete;
  KeyedRows& operator=(const KeyedRows&) = delete;
  virtual ~KeyedRows() = default;

  virtual bool is_constant() const = 0;
  // Reads the items, which subscribes the running effect to them, and matches them by key with the
  // rows of the last call. A row that stays gets its new item. Returns for each row of the new list
  // where it was in the old one, or kNewRow.
  virtual std::vector<std::size_t> Update() = 0;
  // Returns the element of the new row at `index`.
  virtual Element Build(std::size_t index) = 0;
};

Element MakeFor(std::unique_ptr<KeyedRows> rows);

template <typename T, typename KeyFunction, typename Builder>
class Rows final : public KeyedRows {
 public:
  Rows(Prop<std::vector<T>> items, KeyFunction key, Builder builder)
      : items_(std::move(items), std::move(key)), builder_(std::move(builder)) {}

  bool is_constant() const override { return items_.is_constant(); }

  std::vector<std::size_t> Update() override {
    auto change = items_.Read();
    std::vector<Signal<T>> next;
    next.reserve(change.items.size());
    for (std::size_t i = 0; i < change.items.size(); ++i) {
      if (change.from[i] == kNewRow) {
        next.emplace_back(std::move(change.items[i]));
      } else {
        next.push_back(rows_[change.from[i]]);
        next.back().set(std::move(change.items[i]));
      }
    }
    rows_ = std::move(next);
    return std::move(change.from);
  }

  Element Build(std::size_t index) override { return std::invoke(builder_, rows_[index]); }

 private:
  KeyedItems<T, KeyFunction> items_;
  Builder builder_;
  std::vector<Signal<T>> rows_;
};

// The items of a ListView, whatever the types. Only some of them have a row.
class ListRows {
 public:
  ListRows() = default;
  ListRows(const ListRows&) = delete;
  ListRows& operator=(const ListRows&) = delete;
  virtual ~ListRows() = default;

  virtual bool is_constant() const = 0;
  // As for KeyedRows. Forgets the rows whose items are gone.
  virtual std::vector<std::size_t> Update() = 0;
  virtual std::size_t count() const = 0;
  // Returns the element of a row for the item at `index`, which must have none.
  virtual Element Build(std::size_t index) = 0;
  // The row of the item at `index` is gone.
  virtual void Forget(std::size_t index) = 0;

  // Whether rows can be selected.
  virtual bool selectable() const = 0;
  // Returns the place of the selected item, if it is in the list, and subscribes the running effect
  // to the selection.
  virtual std::optional<std::size_t> Selected() const = 0;
  virtual void Select(std::size_t index) = 0;
  // Whether several rows can be selected at once. Selection and SetSelection are then used, and
  // not Selected and Select.
  virtual bool multiple() const { return false; }
  // Returns the places of the selected items that are in the list, ascending, and subscribes the
  // running effect to the selection.
  virtual std::vector<std::size_t> Selection() const { return {}; }
  // Selects the items at `places`, which are ascending. With `keep_missing`, what is selected of
  // the items that are not in the list stays selected.
  virtual void SetSelection(std::span<const std::size_t> /*places*/, bool /*keep_missing*/) {}
  virtual void Activate(std::size_t index) = 0;
  // Whether the item at `index` can be selected and activated: not every row of a menu can, nor a
  // heading in a list.
  virtual bool enabled(std::size_t /*index*/) const { return true; }
  // For the items of a menu that can be checked: whether the one at `index` is.
  virtual std::optional<bool> checked(std::size_t /*index*/) const { return std::nullopt; }

  // Where the app asks the list to go.
  struct Request {
    std::optional<std::size_t> row{};  // Without one, to the start.
    float offset = 0;                  // How much of the row is above the view.
    bool least = false;                // As little as needed to show the row; the offset is 0.
  };
  // Subscribes the running effect to the requests of the app.
  virtual void FollowRequests() const {}
  // Returns the latest one, once. Not while the list is empty.
  virtual std::optional<Request> TakeRequest() { return std::nullopt; }
  // Tells the app that the view starts `offset` below the top of the row at `index`: 0 and 0 for an
  // empty list.
  virtual void TellPosition(std::size_t /*index*/, float /*offset*/) {}

  // Whether typing goes to the items, whose texts Text then returns.
  virtual bool has_text() const = 0;
  virtual std::string Text(std::size_t index) const = 0;
};

Element MakeListView(std::unique_ptr<ListRows> rows, RowStyle row_style, ScrollOptions scroll,
                     Prop<std::string> accessible_name, std::function<void()> on_near_end);

// The std::vector that `items` of a For or a ListView gives: that of a signal, a computed, a Prop
// or a function, or the vector itself.
template <typename Items>
auto ListOf(const Items& items) {
  if constexpr (requires { items.get(); }) {
    return std::type_identity<std::remove_cvref_t<decltype(items.get())>>{};
  } else if constexpr (std::invocable<const Items&>) {
    return std::type_identity<std::remove_cvref_t<std::invoke_result_t<const Items&>>>{};
  } else {
    return std::type_identity<Items>{};
  }
}

}  // namespace detail

// Shows what `builder` returns while `condition` is true: the content is built each time it becomes
// true, and destroyed, with its state, when it becomes false. `condition` is a bool, or a signal,
// computed or function that the widget follows. What `builder` reads is not followed.
//
// A Column, Row or Stack places the content as its own child, so a hidden If leaves no gap, and
// Grow works on the content; Grow on the If itself does nothing there. Elsewhere it is a Column
// without a gap.
//
//   ui::If([name] { return name.get().empty(); }, [] { return ui::Text("Type a name"); })
Element If(Prop<bool> condition, std::function<Element()> builder);

// Shows a row for each item of a list. `items` is a std::vector<T>, or a signal, computed, Prop or
// function that gives one and that the widget follows. `key(const T&)` returns what tells an item
// apart from the others: a value, not a reference into the item, that has == and std::hash.
// `builder(Signal<T>)` returns the Element of one row, whose lambdas capture the signal by value.
//
// A row lives as long as its key is in the list. It moves with its key, keeping its state and the
// focus, and when its item changes its signal is set, without building it again. (If T has no ==,
// the signal of every row is set whenever the list is read.) Of items with the same key only the
// first has a row. What `key` and `builder` read is not followed.
//
// Like those of an If, the rows are placed by the Column, Row or Stack around the For.
//
//   ui::For(files, [](const File& file) { return file.path; },
//           [](ui::Signal<File> file) {
//             return ui::Text([file] { return file.get().name; });
//           })
template <typename Items, typename KeyFunction, typename Builder,
          typename T = decltype(detail::ListOf(
            std::declval<const std::remove_cvref_t<Items>&>()))::type::value_type>
  requires std::constructible_from<Prop<std::vector<T>>, Items> &&
           std::invocable<KeyFunction&, const T&> &&
           std::is_invocable_r_v<Element, Builder&, Signal<T>>
Element For(Items&& items, KeyFunction key, Builder builder) {
  return detail::MakeFor(std::make_unique<detail::Rows<T, KeyFunction, Builder>>(
    std::forward<Items>(items), std::move(key), std::move(builder)));
}

// Takes the item at `from` out of `list` and puts it in again so that it is at `to`, as for
// ReorderOptions::on_move. Both must be places in the list.
template <typename T>
void MoveItem(std::vector<T>& list, std::size_t from, std::size_t to) {
  T moved = std::move(list[from]);
  list.erase(list.begin() + static_cast<std::ptrdiff_t>(from));
  list.insert(list.begin() + static_cast<std::ptrdiff_t>(to), std::move(moved));
}

struct ReorderOptions {
  // Called when the user moved a row: takes the item out at `from` and puts it in again at `to`,
  // the place it then has, in the list that the rows come from: see MoveItem. A row that was moved
  // in vain goes back.
  std::function<void(std::size_t from, std::size_t to)> on_move{};
  // The space between two rows.
  float gap = 0;
  // A thin line between two rows, in the middle of the gap.
  bool separators = false;
  // What a screen reader calls the list.
  Prop<std::string> accessible_name{};
};

namespace detail {
Element MakeReorderable(std::unique_ptr<KeyedRows> rows, ReorderOptions options);
}  // namespace detail

// Rows below each other, as For makes them, whose order the user can change with the DragHandle in
// each. `items`, `key` and `builder` are those of a For, but no two items may have the same key, as
// the places given to `on_move` would then be wrong.
//
// A dragged row follows the pointer over everything else in the window, while the others slide to
// make room for it. At the top or bottom edge of a Scroll around the list it scrolls that, up to
// the end of the list. When it is dropped `on_move` is called, and the row slides to its place.
// Escape puts it back, and so do rows that come, go or change places during the drag. The rows also
// slide when the app changes their order.
//
//   ui::Reorderable(names, [](const std::string& name) { return name; }, NameRow,
//                   {.on_move = [names](std::size_t from, std::size_t to) {
//                      std::vector<std::string> list = names.Peek();
//                      ui::MoveItem(list, from, to);
//                      names.set(std::move(list));
//                    }})
template <typename Items, typename KeyFunction, typename Builder,
          typename T = decltype(detail::ListOf(
            std::declval<const std::remove_cvref_t<Items>&>()))::type::value_type>
  requires std::constructible_from<Prop<std::vector<T>>, Items> &&
           std::invocable<KeyFunction&, const T&> &&
           std::is_invocable_r_v<Element, Builder&, Signal<T>>
Element Reorderable(Items&& items, KeyFunction key, Builder builder, ReorderOptions options) {
  return detail::MakeReorderable(std::make_unique<detail::Rows<T, KeyFunction, Builder>>(
                                   std::forward<Items>(items), std::move(key), std::move(builder)),
                                 std::move(options));
}

// What the user drags to move the row of a Reorderable that it is in, usually around an Icon. With
// the focus, Alt+Up and Alt+Down move the row by one place. Like a Clickable it adds no space
// around the child, and what is in the child gets no clicks. Outside of a Reorderable it does
// nothing.
//
//   ui::DragHandle(ui::Box({.padding = ui::Insets::All(6)}, ui::Icon(grip)))
Element DragHandle(Element child);

// Shows `child` while `shown` is true. Unlike an If it keeps the child while that is hidden: a text
// has its cursor and a list its place when it comes back. Its effects go on, but it is not laid out
// or drawn, cannot be used, and closes its dialogs until then. It loses the focus. `shown` and
// where the child is placed are as for If; a hidden one leaves no gap.
//
// Prefer If for what is rarely shown, as that costs nothing meanwhile.
//
//   ui::Show([open] { return !open.get(); }, ui::Grow(MailList()))
Element Show(Prop<bool> shown, Element child);

// Shows `child` while `shown` is true, and has it fade in and out as that changes; at once if the
// user wants less motion. Unlike with a Show, the child keeps its place while it is hidden. What
// covers something in the child does so also while it fades: it is translucent as one.
//
// The child can be used as soon as it starts to appear, and no longer once it starts to vanish: it
// then loses the focus, ends its presses and closes its dialogs and popups, and in a Stack the
// pointer gets to what lies below. It keeps its state as with a Show. For controls over a Video:
//
//   ui::Stack({.vertical = ui::Align::kEnd}, ui::Video(feed),
//             ui::Fade([hovered] { return hovered.get(); }, Controls()))
Element Fade(Prop<bool> shown, Element child);

// What a Swipeable offers beside its child.
struct SwipeAction {
  // The text on the action: a string, or a signal, computed or function that gives one. A row that
  // is too low for both shows only the icon.
  Prop<std::string> label{};
  // Shown above the label like an Icon. Labels and icons are black or white, whichever is easier to
  // read on `color`.
  Prop<ImageSource> icon{};
  ThemedColor color{ThemeColor::kAccent};
  // Called for each click on the action, and when a swipe over the whole width runs it, on the UI
  // thread.
  std::function<void()> on_action{};
  // For the outermost action: whether a swipe over the whole width runs it. With false, the child
  // does not go that far, such as for an action that cannot be undone.
  bool full_swipe = true;
};

struct SwipeOptions {
  // From left to right. The outermost one, which a swipe over the whole width runs, is the first of
  // `leading` and the last of `trailing`. A side without actions cannot be swiped to.
  std::vector<SwipeAction> leading{};   // At the left, for a swipe to the right.
  std::vector<SwipeAction> trailing{};  // At the right, for a swipe to the left.
  // Whether dragging with the pointer swipes too, and not only two fingers on a touchpad.
  Prop<bool> by_pointer{true};
};

// Shows `child` as it is, usually a row of a list. The user drags it to the side with the pointer,
// or with two fingers on a touchpad, and the actions of that side grow beside it. Let go there, it
// stays open for a click on one of them, or goes back if it was not moved far. Dragged over most of
// its width, the outermost action takes all the space, and letting go runs it; dragging back first
// gives that up.
//
// One is open at a time in a window. It closes after an action, on Escape, on scrolling with the
// wheel or a touchpad, when the keyboard moves the focus into the child, and on a press elsewhere,
// also on the child, which gets no click then.
//
// A drag that starts on what uses drags itself, such as a TextField, a Slider, a DragHandle or a
// selectable Text, does not swipe. In a ListView the press that starts a drag selects the row, as
// any press does; a touchpad selects nothing.
//
// A swipe cannot be seen or done with the keyboard, so offer the same actions elsewhere too, such
// as in a ContextMenu around this. Give the user a way to undo what a swipe does.
//
//   ui::Swipeable({.trailing = {{.label = "Trash", .icon = trash, .color = red,
//                                .on_action = [id] { MoveToTrash(id); }}}},
//                 MailRow(mail))
Element Swipeable(SwipeOptions options, Element child);

// Where a SidePanel has its panel.
enum class PanelSide : uint8_t { kLeft, kRight, kTop, kBottom };

// How the user resizes the panel of a SidePanel, as with a Split, see SplitOptions.
struct PanelResize {
  Signal<float> size;
  float min = 0;
  std::optional<float> max{};
  float min_content = 0;
  std::optional<float> initial{};
  Prop<std::string> accessible_name{};
};

// Hides a SidePanel that floats over its content. Like a Signal it is a cheap handle whose copies
// are the same one. Give it to one SidePanel.
//
//   const ui::SidePanelHandle sidebar;
//   ui::SidePanel({.pinned = pinned, .handle = sidebar}, std::move(folders), std::move(messages));
//   ui::TextField({.value = query, .on_submit = [sidebar] { sidebar.Hide(); }})  // In the panel.
class SidePanelHandle {
 public:
  // Slides the panel out of sight, also while the pointer is on it, and takes the focus out of it,
  // as Escape does. It comes back once the pointer goes to the edge anew, or the focus into the
  // panel. Does nothing while the panel is docked or hidden.
  void Hide() const {
    requests_.Update([](uint64_t& count) { ++count; });
  }

  // For the library: changes with each request.
  const Signal<uint64_t>& requests() const { return requests_; }

 private:
  Signal<uint64_t> requests_{0};
};

struct SidePanelOptions {
  // Whether the panel is docked beside the content. The app changes it, such as by a button in the
  // panel.
  Signal<bool> pinned;
  PanelSide side = PanelSide::kLeft;
  // The color behind the panel, as for a Box. A translucent one lets the content show through.
  Prop<ThemedColor> fill{ThemeColor::kSidebar};
  // Whether the panel goes a little past its place and back as it slides in over the content.
  bool bounce = true;
  // With it, the user can drag the line beside the docked panel. The panel then has this size, also
  // while it floats, instead of the one it needs, so do not give it one of its own.
  std::optional<PanelResize> resize{};
  std::optional<SidePanelHandle> handle{};  // To hide the panel while it floats.
};

// Shows `panel` at a side of `content`, such as a sidebar, with a line between them. Without
// `pinned` the content has all the space, and the panel is hidden. It then slides in over the
// content while the pointer is at that edge, and floats there until the pointer leaves it. If the
// pointer goes on past the edge, out of the window, the panel stays until that comes back
// elsewhere. Setting `pinned` docks it again. Nothing in the panel or the content is built anew by
// any of this.
//
// The panel also floats while Tab or a FocusHandle has the focus in it, until the focus leaves or
// Escape is pressed. It stays while a menu or a dialog of it is open, and while the user types in
// it. SidePanelHandle::Hide hides it all the same.
//
// At the left and the right the panel is as wide as it needs and fills the height, at the top and
// the bottom the other way around: give it its size with a Box, or let the user do so with
// `resize`. It has round corners while it floats, at which it is not cut off, so give it some
// padding and no `fill` of its own.
//
// For panels at several sides, make one SidePanel the content of another. In a Column or a Row,
// wrap it in Grow.
//
//   const ui::Signal<bool> pinned{true};
//   ui::SidePanel({.pinned = pinned},
//                 ui::Box({.padding = ui::Insets::All(12), .width = 220},
//                         ui::Column({}, ui::Button({.icon = sidebar, .on_click = [pinned] {
//                                                      pinned.set(!pinned.Peek());
//                                                    }}),
//                                    ui::Grow(std::move(folders)))),
//                 std::move(messages))
Element SidePanel(SidePanelOptions options, Element panel, Element content);

struct SplitOptions {
  PanelSide side = PanelSide::kLeft;  // Of the panel.
  // The width of the panel, or its height at the top or the bottom: what the user chose. The app
  // can set it, and keep it for the next start. In a window that is too small, the panel is shorter
  // than this says, until there is room again.
  Signal<float> size;
  float min = 0;
  std::optional<float> max{};
  // What the content keeps. The panel gives way to it down to `min`.
  float min_content = 0;
  // What a double click on the line, or Enter, sets.
  std::optional<float> initial{};
  // Of the line, for assistive technology, such as "Width of the list".
  Prop<std::string> accessible_name{};
};

// Shows `panel` at a side of `content`, with a line between them that the user can drag. Tab stops
// at the line, which the arrow keys, Home and End then move. If one of them is an If or a Show that
// hides what is in it, the other one has all the room, without the line.
//
// For three parts, make one Split the content of another. The inner panel then gives way first if
// the window is too small, if `min_content` of the outer one counts both parts beside it. It is as
// large as it is offered, so wrap it in Grow in a Column or a Row. For a panel that hides at the
// edge of the window, see SidePanel, which can be resized likewise.
//
//   ui::Split({.size = list_width, .min = 300, .max = 720, .min_content = 420, .initial = 450},
//             MailList(), Reader())
Element Split(SplitOptions options, Element panel, Element content);

struct ShortcutsOptions {
  // What keys do while the focus is in the child, unless the widget that has it uses them itself.
  // Of two with the same keys the first one counts.
  std::vector<WindowShortcut> shortcuts{};
  // Whether keys without Ctrl, Alt and Super go no further than here, so that a letter does nothing
  // behind a card that lies over the window. Tab still moves the focus. In a dialog, Escape then
  // needs a shortcut to close it.
  bool keep_plain_keys = false;
};

// Gives keys a meaning in a part of a window: in `child`, but not in a dialog that is opened from
// there. A key goes from the widget with the focus outwards, so that of two Shortcuts the inner one
// comes first, and those of the dialog or the window last. Layout cannot tell it from `child`.
//
//   ui::Shortcuts({.shortcuts = {{.keys = {.key = "Escape"}, .on_press = Close},
//                                {.keys = {.key = "j"}, .on_press = Next, .repeats = true}}},
//                 card)
Element Shortcuts(ShortcutsOptions options, Element child);

struct DialogOptions {
  // Whether the dialog is shown. Escape sets it to false, unless `on_close` keeps it open.
  Signal<bool> open;
  // Shown above the content; none if empty.
  Prop<std::string> title{};
  // The space between the edge of the panel and what is in it. The panel has round corners with a
  // radius of 10 and a line of 1 around it, which is drawn below the content: with a padding of 1,
  // the content reaches that line, and a Box in a corner needs a radius of 9 there.
  float padding = 16;
  // What keys do while the dialog is the one on top: as WindowOptions::shortcuts does without a
  // dialog, also while nothing in it has the focus. Those of the window and of a dialog below rest
  // meanwhile. A handler may close the dialog. One for "Escape" comes before the dialog, which it
  // then does not close.
  //
  //   {.keys = {.control = true, .key = "Enter"}, .on_press = Send}
  std::vector<WindowShortcut> shortcuts{};
  // What assistive technology calls the dialog; not shown. Without it, the title. Give one to a
  // dialog without a title.
  Prop<std::string> accessible_name{};
  // Asked when the user closes the dialog, by Escape or a press beside it: returns whether it
  // closes. One that returns false may open another dialog, to ask about what would be lost. Not
  // asked when the app sets `open`, as a button in the dialog does.
  std::function<bool()> on_close{};
  // Whether a press beside the panel closes the dialog, as Escape does. It does nothing else.
  bool close_on_press_outside = false;
};

// A modal dialog: while `open` is true, what `builder` returns is shown on a panel in the middle of
// the window, above everything, with what is below dimmed. It may stand anywhere in the tree, for
// example next to the button that opens it, and takes no room there. As with an If, the content is
// built each time the dialog opens and destroyed when it closes, and what `builder` reads is not
// followed.
//
// Pointer, wheel and keys only reach the dialog. Opening it focuses its first widget that Tab stops
// at, and closing it gives the focus back. Escape closes it, unless a widget in it uses that
// key; a click beside it does nothing, unless DialogOptions says so. A dialog in the content of
// another is shown above it and closes with it, and of two others the one opened last is above.
//
// The panel is as wide as the content needs, but not narrower than a minimum, and never larger than
// the window less a margin. Content that is higher than that reaches past it: wrap it in a Scroll,
// with Grow if the buttons below are to stay.
//
//   const ui::Signal<bool> open{false};
//   ui::Column({}, ui::Button({.label = "Delete", .on_click = [open] { open.set(true); }}),
//              ui::Dialog({.open = open, .title = "Delete the file?"}, [open] {
//                return ui::Row({.gap = 8, .justify = ui::Justify::kEnd},
//                               ui::Button({.label = "Cancel",
//                                           .on_click = [open] { open.set(false); }}));
//              }));
Element Dialog(DialogOptions options, std::function<Element()> builder);

struct ToastOptions {
  // What happened, in a few words. Screen readers say it, without moving the focus.
  std::string text;
  // The label of the button beside the text, such as "Undo". Without one there is none.
  std::string action{};
  // Called for a click on that button, once the toast is gone. It may show the next one.
  std::function<void()> on_action{};
  // How long the toast is shown. While the pointer or the focus is on it, it stays, and has all of
  // this time again after that.
  std::chrono::milliseconds duration{5000};
};

// Shows a toast in the Toaster it was given to. Like a Signal it is a cheap handle whose copies are
// the same one.
class ToastHandle {
 public:
  // Shows `toast` in place of the one that is there, if any. Without a Toaster yet, once there is
  // one.
  void Show(ToastOptions toast) const {
    shown_.set(std::make_shared<const ToastOptions>(std::move(toast)));
  }

  // Does what a click on the button of the toast that is there does, such as for a key that undoes.
  // Also of one that still waits for its Toaster. Returns false, and does nothing, without a toast
  // or if it has no button.
  bool Act() const;

  // For the library: what is shown, or null.
  const Signal<std::shared_ptr<const ToastOptions>>& shown() const { return shown_; }

 private:
  Signal<std::shared_ptr<const ToastOptions>> shown_{nullptr};
};

// Shows `child` as it is, and a toast over the lower edge of it: a short message that goes away by
// itself, such as after something was done, with a way to undo it. For the whole window, put it
// around all of its content. A click on the toast leaves the focus where it is, and Tab reaches its
// button after `child`. A dialog covers it.
//
// The user may miss a toast, so what must be read or decided belongs in a Dialog, and what the
// button does should be possible in another way too.
//
//   const ui::ToastHandle toasts;
//   ui::Toaster(toasts, Inbox());
//   toasts.Show({.text = "Message deleted", .action = "Undo", .on_action = Restore});
Element Toaster(const ToastHandle& toasts, Element child);

// Where a Popover is shown, seen from its anchor.
enum class PopoverSide : uint8_t { kAbove, kBelow, kLeft, kRight };

struct PopoverOptions {
  // Whether the popover is shown. Escape and a press beside it set it to false.
  Signal<bool> open;
  // The other side is taken if there is only room for the popover there, or more than here.
  PopoverSide side = PopoverSide::kBelow;
  // How it lines up with the anchor along that side. A stretched one is at least as wide as the
  // anchor, or as high at its left or right.
  Align align = Align::kStart;
  // Whether the popover takes all input, as a Dialog does. Without it, the focus stays where it is,
  // such as in a TextField whose text the popover completes; see Popover.
  bool takes_focus = true;
  // The space between the edge of the panel and what is in it.
  float padding = 8;
  // What keys do while the popover is open, as for a Dialog. Without `takes_focus`, those that come
  // to the anchor, after what the widget with the focus does with them.
  std::vector<WindowShortcut> shortcuts{};
  // What assistive technology calls the popover; not shown.
  Prop<std::string> accessible_name{};
};

// Shows `anchor` as it is, and while `open` is true, what `builder` returns on a panel beside it,
// over everything around it. For more than a menu can hold, such as a date to pick or a small form.
// As in a Dialog, the content is built each time the popover opens and destroyed when it closes,
// and what `builder` reads is not followed.
//
// The popover follows its anchor, and stays inside the window. It is as large as its content, but
// no larger than the room beside the anchor: wrap what may be higher in a Scroll.
//
// With `takes_focus`, input goes to the popover alone, as to a Dialog: its first widget gets the
// focus, and closing it gives the focus back. A press beside it closes it and does nothing else.
//
//   ui::Popover({.open = later, .align = ui::Align::kEnd},
//               ui::Button({.label = "Send later", .on_click = [later] { later.set(true); }}),
//               [] { return ui::Column({.gap = 8}, ui::Text("When?"), Times()); })
//
// Without it, the popover only takes the pointer: Tab passes over what is in it, and a press leaves
// the focus where it is. A press beside it and its anchor closes it, and does what it does without
// a popover, but does not close a Dialog around it. It also closes when the focus leaves the
// anchor, and is hidden while the anchor is out of sight. For the keys that choose something in it,
// give the TextField `shortcuts`.
Element Popover(PopoverOptions options, Element anchor, std::function<Element()> builder);

struct WrapOptions {
  // The space between two children beside each other.
  float gap = 0;
  // The space between two lines. Without it, that of `gap`.
  std::optional<float> line_gap{};
  // The space around all children, on each side.
  float padding = 0;
  // Where a child goes in its line, which is as high as its highest child.
  Align align = Align::kCenter;
  // Where the children of a line go that they do not fill.
  Justify justify = Justify::kStart;
};

// The same as below, for children that are only known when the app runs. For a list that changes,
// use a For.
Element Column(FlexOptions options, std::vector<Element> children);
Element Row(FlexOptions options, std::vector<Element> children);
Element Stack(StackOptions options, std::vector<Element> children);
Element Wrap(WrapOptions options, std::vector<Element> children);

// Places its children below each other. A child gets the height it needs, unless it was made to
// grow, see Grow. Children that do not fit reach past the bottom edge.
template <std::same_as<Element>... Children>
Element Column(FlexOptions options, Children... children) {
  return Column(options, detail::Collect(std::move(children)...));
}

// Places its children beside each other, from left to right. A child gets the width it needs,
// unless it was made to grow, see Grow. If they are too wide together, those that can be narrower
// shrink, each by its share of what they can give up: text to its longest word, or with max_lines
// to the ellipsis; a TextField, Select, Slider or ProgressBar to a small width; a ListView or Image
// to nothing; a Column, Row, Stack or ChoiceGrid to what its content needs. Others, such as
// buttons, keep their width. What still does not fit reaches past the right edge.
template <std::same_as<Element>... Children>
Element Row(FlexOptions options, Children... children) {
  return Row(options, detail::Collect(std::move(children)...));
}

// Places its children on top of each other, the last one uppermost, and is as large as the largest
// one. For a child in another place than the others, put it into a Box with a padding, or a Column
// or a Row that aligns it. Grow does nothing on a child.
//
// The pointer gets to the uppermost child that has something at its place. Where a child only
// places others, as a Column, Row, Wrap, Table, Stack, Split, FirstThatFits or a Box without a
// `fill` does, that is what is in it, and the rest lets the pointer through to what lies below. So
// it is with a Shortcuts, HoverArea, Fade, DropArea, Popover, Toaster or a Link without a target
// around it. All else takes the pointer everywhere, such as a Text or a Scroll, but a Box never
// beyond a fixed width or height of its own. Tab goes through the children in their order.
//
//   ui::Stack({.horizontal = ui::Align::kEnd, .vertical = ui::Align::kStart},
//             ui::Image(photo), ui::Button({.label = "Remove"}))
template <std::same_as<Element>... Children>
Element Stack(StackOptions options, Children... children) {
  return Stack(options, detail::Collect(std::move(children)...));
}

// Places its children beside each other, and goes on in a new line below where the next one does
// not fit, as words do in a text: for tags, or a row of pictures. A child that is wider than a line
// is shrunk to it, as far as a Row could. Grow does nothing on a child.
//
//   ui::Wrap({.gap = 6}, Tag("Work"), Tag("Travel"), Tag("Invoices"))
template <std::same_as<Element>... Children>
Element Wrap(WrapOptions options, Children... children) {
  return Wrap(options, detail::Collect(std::move(children)...));
}

// Shows the first of `children` that is no wider than the room there is, with its text on one line,
// or else the last one. For what looks different in a narrow window, such as buttons with labels
// and the same ones without. All of them exist, but those that are not shown cannot be used, as in
// a hidden Show. If another one takes the place of the one that has the focus, that is lost. For a
// child that grows, such as a Row with something at its right end, wrap the whole in Grow in a Row.
//
//   ui::FirstThatFits(Toolbar({.labels = true}), Toolbar({.labels = false}))
Element FirstThatFits(std::vector<Element> children);
template <std::same_as<Element>... Children>
Element FirstThatFits(Children... children) {
  return FirstThatFits(detail::Collect(std::move(children)...));
}

// A column of a Table. By default it is as wide as its content needs. Only one of these counts, the
// first that is given.
struct TableColumn {
  std::optional<float> width{};
  // A part of the width of the table, without the gaps: 50 for half.
  std::optional<float> percent{};
  // Above 0, the column shares what the others leave with those that grow too, as in Grow.
  float grow = 0;
  // The column is as wide as its content needs, and shares what is then left with those that expand
  // too: one with twice the content gets twice as much. Beside a column that grows, nothing is
  // left.
  bool expand = false;
};

// What a Table has at one place.
struct TableCell {
  // Implicit, so that an Element can be given for a cell of one column.
  TableCell(Element content, int columns = 1)  // NOLINT(google-explicit-constructor)
      : content(std::move(content)), columns(columns) {}

  Element content;
  // How many columns it covers, from the next one that is free in its row.
  int columns;
};

// The cells of a row of a Table, from the left to the right: Elements or TableCells. For cells that
// are only known when the app runs, add to `cells`.
struct TableRow {
  TableRow() = default;
  template <typename... Cells>
    requires(sizeof...(Cells) > 0 && (std::convertible_to<Cells, TableCell> && ...))
  explicit TableRow(Cells... list) {
    cells.reserve(sizeof...(list));
    (cells.push_back(std::move(list)), ...);
  }

  std::vector<TableCell> cells{};
};

struct TableOptions {
  // From the left to the right. Columns that a row has beyond these are as wide as they need.
  std::vector<TableColumn> columns{};
  // The space between two columns, and between two rows.
  float column_gap = 0;
  float row_gap = 0;
};

// The same as below, for rows that are only known when the app runs.
Element Table(TableOptions options, std::vector<TableRow> rows);

// Places its cells in rows and in columns that are as wide in each row, for what is read across and
// down, or a form whose labels line up. For many items that are all alike, use a ListView. The rows
// stay as they are made; what is in a cell can change.
//
// A cell fills its columns and the height of its row, which is that of the highest cell. So a Box
// as a cell can color all of it, and place what is in it, such as in the middle of the height.
//
// A table that is short of room first shrinks the columns without a width or a percentage, and then
// the others, each no narrower than its content can be, see Row. With a column that grows, expands
// or has a percentage, it takes all the width that it is offered.
//
//   ui::Table({.columns = {{}, {.grow = 1}}, .column_gap = 12, .row_gap = 8},
//             ui::TableRow(ui::Text("Name"), ui::TextField({.value = name})),
//             ui::TableRow(ui::Text("City"), ui::TextField({.value = city})),
//             ui::TableRow(ui::TableCell(ui::Button({.label = "Save"}), 2)))
template <std::same_as<TableRow>... Rows>
Element Table(TableOptions options, Rows... rows) {
  std::vector<TableRow> list;
  list.reserve(sizeof...(rows));
  (list.push_back(std::move(rows)), ...);
  return Table(std::move(options), std::move(list));
}

// Lets `element` take the space that its siblings in a Column or a Row leave. Several growing
// children share it in proportion to their factors, whatever their contents need, but in a Row none
// is made narrower than it can be, see Row, and none larger than the sides of a Box say: what that
// leaves goes to the others, and then to where `justify` says. A factor of 0 or less does not grow.
// Returns the same element.
Element Grow(Element element, float factor = 1);

// Lets `element` be as wide as this part of the Column, Row, Wrap or Stack that it is in, padding
// left out: 50 for half. In a Row the gaps are left out too, so that two halves fit, and Grow, if
// it has that too, counts instead. It is not made narrower than it can be, see Row, nor wider than
// the `max_width` of a Box, and is then placed like any child. What it is in takes all the width
// that it is offered. Elsewhere this does nothing. Returns the same element.
//
//   // At most 720 wide, in the middle:
//   ui::Column({.align = ui::Align::kCenter},
//              ui::Percent(ui::Box({.max_width = 720}, std::move(page)), 100))
Element Percent(Element element, float percent);

enum class GradientDirection : uint8_t {
  kDown,   // From the top to the bottom.
  kRight,  // From the left to the right.
};

// A line at a side of a Box.
struct BorderLine {
  ThemedColor color{ThemeColor::kBorder};
  float width = 1;

  bool operator==(const BorderLine&) const = default;
};

// The lines at the sides of a Box that have one.
struct Borders {
  std::optional<BorderLine> left{};
  std::optional<BorderLine> top{};
  std::optional<BorderLine> right{};
  std::optional<BorderLine> bottom{};

  bool operator==(const Borders&) const = default;
};

struct BoxOptions {
  // The color behind the child, and that of a line around the box. A Color or a ThemeColor, or what
  // gives one, as for a Text. Without them, nothing is drawn.
  std::optional<Prop<ThemedColor>> fill{};
  std::optional<Prop<ThemedColor>> border{};
  // How wide the line of `border` is. It is drawn inside the box, below the child, and takes no
  // room of its own: give the box at least as much padding to keep the child off a wide one.
  float border_width = 1;
  // A line at some sides only, or another one at each, such as the bar beside a quote. As with
  // `border`, they lie inside the box and take no room. They are straight, so do not use them with
  // round corners.
  Prop<Borders> borders{};
  // With `fill`, the color goes evenly from `fill` at the top of the box to this one at the bottom,
  // or from the left to the right. Without `fill` it does nothing.
  std::optional<Prop<ThemedColor>> fill_end{};
  GradientDirection fill_direction = GradientDirection::kDown;
  // Of the corners. The child is only cut off at them with `clip`, so else give it some padding.
  float radius = 0;
  // A radius for each corner, in place of `radius`, such as for a sidebar that fills one side of a
  // Dialog.
  std::optional<Corners> corners{};
  // How far a soft shadow reaches out of the box, such as 16 for a card that floats over others. It
  // needs a `fill`, takes no room, and is cut off where a view around the box ends, such as a
  // Scroll.
  float shadow = 0;
  // Cuts the child off at the edges of the box and at its round corners, inside the line of
  // `border`, and with it all that reaches out of the child, such as the ring of a focused button.
  // Where one such box is in another, only the inner one cuts at round corners. What is cut off is
  // not clicked.
  bool clip = false;
  // The space around the child.
  Insets padding{};
  // Where the child goes in a box that is larger than it, from the left to the right and from the
  // top to the bottom. A stretched one fills the box.
  Align horizontal = Align::kStretch;
  Align vertical = Align::kStretch;
  // The size of the box, padding included: a number, or a signal, computed or function that gives
  // one or std::nullopt. Without them it is as large as the child needs.
  Prop<std::optional<float>> width{};
  Prop<std::optional<float>> height{};
  // The box is not smaller or larger than these, whatever its size would be. A smallest side counts
  // more than a largest one.
  Prop<std::optional<float>> min_width{};
  Prop<std::optional<float>> max_width{};
  Prop<std::optional<float>> min_height{};
  Prop<std::optional<float>> max_height{};
};

// One child with a background, a border, space around it or a fixed size; a Column or a Row in it
// holds more. The child fills the box, unless `horizontal` or `vertical` place it. A fixed side is
// kept: a Row that is short of room does not shrink it, and a Column or a Row that stretches the
// box leaves the rest of its place empty, as it does past a largest side.
//
//   ui::Box({.fill = ui::ThemeColor::kCard, .border = ui::ThemeColor::kBorder, .radius = 10,
//            .padding = ui::Insets::All(16)},
//           ui::Text("A card"))
//   ui::Box({.width = 90}, ui::TextField({.value = delay}))
Element Box(BoxOptions options, Element child);

// A thin line across a Column that stretches its children, which is the default.
Element Separator();

// A thin line down a Row that stretches its children, which is the default.
Element VerticalSeparator();

// Where the streak of a LoadingLine goes that is thicker than the line.
enum class StreakSide : uint8_t {
  kBelow,  // From the top of the line downwards.
  kAbove,  // From the bottom of the line upwards.
};

struct LoadingLineOptions {
  // Whether something is going on.
  Prop<bool> active = false;
  // Of the streak, at least 1. The line itself is always as thin as a Separator, and the rest is
  // left empty while there is no streak.
  float thickness = 1;
  StreakSide side = StreakSide::kBelow;
  // Of the head of the streak, which fades out towards its tail. As for a Text.
  Prop<ThemedColor> color{ThemeColor::kAccent};
  // What goes on, for assistive technology, such as "Checking for mail".
  Prop<std::string> accessible_name{};
};

// A Separator, for below a toolbar, over which a streak of color runs from the left to the right,
// again and again, while `active`. It takes the same room in both states, so nothing
// moves when a load starts or ends. The last run always goes on to its end, so that a short load is
// seen too. It draws a frame after another while it runs and is in view, and none at rest. For
// progress that is known, or in the middle of a page, use a ProgressBar.
//
//   ui::Column({}, std::move(toolbar), ui::LoadingLine({.active = loading, .thickness = 2}),
//              ui::Grow(std::move(content)))
Element LoadingLine(LoadingLineOptions options);

// Shows `child` through a window that scrolls vertically, with the wheel, a touchpad, and while the
// focus is in it with Up, Down, Page Up, Page Down, Home and End. `child` gets the width of the
// Scroll, unless that is `horizontal`, and the height it needs, but at least that of the Scroll:
// what grows in a Column there fills the rest of the view. Widgets that get the focus by Tab are
// scrolled into view. A thin indicator at the right shows the position when the child does not fit.
// It can be dragged, and a press beside it scrolls by a page, neither of which moves the focus; for
// this it takes the pointer up to 24 pixels from the edge, and the rest of the strip 12. A Scroll
// that does not fit and has nothing in it that Tab stops at can have the focus itself.
//
// A Scroll wants the size of its child. A Column lets its children be as high as they like, so
// there a Scroll must be wrapped in Grow to get only the height that is left.
//
// With `horizontal` it also scrolls to the side, with a touchpad, the wheel while Shift is held, a
// second indicator at the bottom, and Left and Right while the focus is in it.
//
//   ui::Scroll(ui::Text(license), {.scrollbar = ui::ScrollbarMode::kAuto})
//   ui::Scroll(ui::Text(log), {.horizontal = true})
Element Scroll(Element child, ScrollOptions options = {});

// What is at the top of the view of a ListView: a row by its key, and how much of it is above the
// view. Without a row, the start of the list, whatever comes to be there.
template <typename Key>
struct ListPosition {
  std::optional<Key> row{};
  float offset = 0;

  bool operator==(const ListPosition&) const = default;
};

// Reads and sets where a ListView is, such as to come back to a list where the user left it. Like a
// Signal it is a cheap handle whose copies are the same one. Give it to one ListView.
//
//   const ui::ListHandle<int> mails;
//   left[folder] = mails.position();
//   items.set(ItemsOf(next));
//   mails.Restore(left[next]);
template <typename Key>
class ListHandle {
 public:
  // As last shown. Not followed as a signal is.
  const ListPosition<Key>& position() const { return state_->position; }
  // Shows the list from `position` on, at once, together with what else the same handler changes.
  // If the row is not in the list, from the start. If the ListView is not there yet or empty, once
  // it is not. A selection that is set at the same time is not scrolled to.
  void Restore(ListPosition<Key> position) const {
    state_->wanted = {.position = std::move(position)};
    state_->requests.Update([](uint64_t& count) { ++count; });
  }
  // Scrolls as little as needed to show the row with `key`, as selecting it does. Otherwise as
  // Restore, but if the row is not in the list, nothing happens.
  void Show(Key key) const {
    state_->wanted = {.position = {.row = std::move(key)}, .least = true};
    state_->requests.Update([](uint64_t& count) { ++count; });
  }

  // For the library: what was asked for last.
  struct Request {
    ListPosition<Key> position{};
    bool least = false;  // Scrolls as little as needed.
  };
  // For the library.
  void SetPosition(ListPosition<Key> position) const { state_->position = std::move(position); }
  // For the library: returns the request, once.
  std::optional<Request> TakeRequest() const { return std::exchange(state_->wanted, std::nullopt); }
  // For the library: changes with each request.
  const Signal<uint64_t>& requests() const { return state_->requests; }

 private:
  struct State {
    ListPosition<Key> position{};
    std::optional<Request> wanted{};
    Signal<uint64_t> requests{0};
  };

  std::shared_ptr<State> state_ = std::make_shared<State>();
};

template <typename T, typename Key>
struct ListOptions {
  // The key of the selected row, if there is one. The user selects with a click, the arrow keys,
  // Page Up, Page Down, Home and End; the app by setting the signal, which also scrolls to the row.
  // The key may be of an item that is not in the list. Without this and `selection`, no row can be
  // selected and the keys only scroll.
  std::optional<Signal<std::optional<Key>>> selected{};
  // Instead of `selected`, never both: the keys of the selected rows, of which there may be any
  // number. A click selects one row, Ctrl+click adds or removes one, Shift+click selects all from
  // the last of those to it, and Ctrl+Shift+click adds them. A key that moves selects one row, with
  // Shift all up to it, with Ctrl none, so that only the place where the keys are moves; Ctrl+Space
  // then adds or removes its row. Ctrl+A selects all. What the user selects is in the order of the
  // list. The app selects by setting the signal, which also scrolls to the first selected row,
  // unless the row where the keys are stays selected. A key may be of an item that is not in the
  // list, such as one that a filter hides: it stays until the user selects anew, but Ctrl keeps it.
  // So before acting on all selected items, skip those that are not shown.
  std::optional<Signal<std::vector<Key>>> selection{};
  // Called with the key of a row after a double click on it, or Enter while it is selected. With
  // `selection`, Enter is for the row where the keys are, and a double click with Ctrl or Shift
  // does nothing.
  std::function<void(const Key&)> on_activate{};
  // Returns the text of an item, which typing goes by, as for a Select: the row that starts with
  // what is typed is selected. Without it, or without `selected` or `selection`, typing does
  // nothing. It is called for one item after another on each key, so keep it cheap.
  std::function<std::string(const T&)> text{};
  // Returns whether the row of an item can be selected and activated, by the user; without it, all
  // can. The keys pass over the others, such as the headings between groups of rows. It is called
  // often, so keep it cheap.
  std::function<bool(const T&)> selectable{};
  // Called when less than the height of the list is left below the view, to load more items before
  // the user gets there. Also for a list that is too short to scroll, or empty, so it can load the
  // first ones too. It is called again once another item is the last one and the end is still near,
  // or after the view was two heights of the list away from the end and came back: so ignore it
  // while items are loading and when there are no more. New items that leave the last one in its
  // place, or that a filter hides, do not count: then load more without waiting for a call. Not
  // called while the list is not seen.
  std::function<void()> on_near_end{};
  RowStyle row_style = RowStyle::kPlain;
  // To read and set where the list is.
  std::optional<ListHandle<Key>> handle{};
  // As for a Scroll.
  Prop<ScrollbarMode> scrollbar{ScrollbarMode::kAlways};
  std::optional<Prop<ThemedColor>> scrollbar_color{};
  // Of the list, as for a Slider. A row is named by the text in it.
  Prop<std::string> accessible_name{};
};

namespace detail {

template <typename T, typename KeyFunction, typename Builder>
class LazyRows final : public ListRows {
 public:
  using Key = KeyOf<T, KeyFunction>;

  LazyRows(Prop<std::vector<T>> items, KeyFunction key, Builder builder,
           ListOptions<T, Key> options)
      : items_(std::move(items), std::move(key)),
        builder_(std::move(builder)),
        options_(std::move(options)) {
    // Not a constant, though clang-tidy takes it for one.
    assert(!(options_.selected && options_.selection));  // NOLINT(misc-static-assert)
  }

  bool is_constant() const override { return items_.is_constant(); }
  std::size_t count() const override { return list_.size(); }

  std::vector<std::size_t> Update() override {
    auto change = items_.Read();
    list_ = std::move(change.items);
    std::vector<Row> rows;
    for (Row& row : rows_) {
      if (const std::size_t place = items_.Find(row.key); place != kNewRow) {
        row.item.set(list_[place]);
        rows.push_back(std::move(row));
      }
    }
    rows_ = std::move(rows);
    return std::move(change.from);
  }

  Element Build(std::size_t index) override {
    const Signal<T> item(list_[index]);
    rows_.push_back({.key = items_.KeyFor(list_[index]), .item = item});
    return std::invoke(builder_, item);
  }
  void Forget(std::size_t index) override {
    const Key key = items_.KeyFor(list_[index]);
    for (Row& row : rows_) {
      if (row.key == key) {
        std::swap(row, rows_.back());
        rows_.pop_back();
        return;
      }
    }
  }

  bool selectable() const override { return options_.selected || options_.selection; }
  std::optional<std::size_t> Selected() const override {
    const std::optional<Key> key = options_.selected ? options_.selected->get() : std::nullopt;
    const std::size_t place = key ? items_.Find(*key) : kNewRow;
    return place != kNewRow ? std::optional(place) : std::nullopt;
  }
  void Select(std::size_t index) override {
    if (options_.selected) {
      options_.selected->set(items_.KeyFor(list_[index]));
    }
  }
  bool multiple() const override { return options_.selection.has_value(); }
  std::vector<std::size_t> Selection() const override {
    std::vector<std::size_t> places;
    if (options_.selection) {
      // Mostly in the order of the list, so each is likely right after the one before.
      std::size_t next = 0;
      for (const Key& key : SignalView::Get(*options_.selection)) {
        if (const std::size_t place = items_.Find(key, next); place != kNewRow) {
          places.push_back(place);
          next = place + 1;
        }
      }
      if (!std::ranges::is_sorted(places)) {
        std::ranges::sort(places);
      }
      places.erase(std::ranges::unique(places).begin(), places.end());
    }
    return places;
  }
  void SetSelection(std::span<const std::size_t> places, bool keep_missing) override {
    if (!options_.selection) {
      return;
    }
    std::vector<Key> keys;
    keys.reserve(places.size());
    for (const std::size_t place : places) {
      keys.push_back(items_.KeyFor(list_[place]));
    }
    if (keep_missing) {
      std::size_t next = 0;
      for (const Key& key : SignalView::Peek(*options_.selection)) {
        if (const std::size_t place = items_.Find(key, next); place != kNewRow) {
          next = place + 1;
        } else {
          keys.push_back(key);
        }
      }
    }
    options_.selection->set(std::move(keys));
  }
  void Activate(std::size_t index) override {
    if (options_.on_activate) {
      options_.on_activate(items_.KeyFor(list_[index]));
    }
  }

  void FollowRequests() const override {
    if (options_.handle) {
      options_.handle->requests().get();
    }
  }
  std::optional<Request> TakeRequest() override {
    const auto wanted = options_.handle ? options_.handle->TakeRequest() : std::nullopt;
    if (!wanted) {
      return std::nullopt;
    }
    const std::optional<Key>& row = wanted->position.row;
    const std::size_t place = row ? items_.Find(*row) : kNewRow;
    if (place != kNewRow) {
      return Request{.row = place, .offset = wanted->position.offset, .least = wanted->least};
    }
    return wanted->least ? std::nullopt : std::optional(Request{});
  }
  void TellPosition(std::size_t index, float offset) override {
    if (!options_.handle) {
      return;
    }
    if (index == 0 && offset <= 0) {
      options_.handle->SetPosition({});
    } else {
      options_.handle->SetPosition({.row = items_.KeyFor(list_[index]), .offset = offset});
    }
  }

  bool enabled(std::size_t index) const override {
    return !options_.selectable || options_.selectable(list_[index]);
  }

  bool has_text() const override { return options_.text != nullptr; }
  std::string Text(std::size_t index) const override { return options_.text(list_[index]); }

 private:
  struct Row {
    Key key;
    Signal<T> item;
  };

  KeyedItems<T, KeyFunction> items_;
  Builder builder_;
  const ListOptions<T, Key> options_;
  std::vector<T> list_;
  std::vector<Row> rows_;  // Of the items that have a row, which are few.
};

}  // namespace detail

// Shows a list that scrolls and may be very long: only the rows in view exist. Rows may have
// different heights, of at least 1 pixel; each gets the width of the list. `items`, `key` and
// `builder` are as for For, but `builder` is called when a row comes into view, and the row is
// destroyed when it leaves it, with its state, unless it has the focus. So keep in signals of the
// app what must last.
//
// When the items change, the first row in view stays where it is. A click on something in a row
// that takes the focus, such as a Button, goes there and does not select the row. The row under the
// pointer is highlighted if the user can select it.
//
// The indicator of the position at the right edge can be dragged, and a press beside it scrolls by
// a page. Neither selects a row or moves the focus. With rows of different heights its place and
// length are estimates.
//
// A ListView takes all the space it is offered. In a Column, wrap it in Grow.
//
//   ui::ListView(files, [](const File& file) { return file.path; },
//                [](ui::Signal<File> file) {
//                  return ui::Text([file] { return file.get().name; });
//                },
//                {.selected = selected_path})
template <typename Items, typename KeyFunction, typename Builder,
          typename T = decltype(detail::ListOf(
            std::declval<const std::remove_cvref_t<Items>&>()))::type::value_type>
  requires std::constructible_from<Prop<std::vector<T>>, Items> &&
           std::invocable<KeyFunction&, const T&> &&
           std::is_invocable_r_v<Element, Builder&, Signal<T>>
Element ListView(Items&& items, KeyFunction key, Builder builder,
                 ListOptions<T, detail::KeyOf<T, KeyFunction>> options = {}) {
  const RowStyle row_style = options.row_style;
  Prop<std::string> accessible_name = options.accessible_name;
  ScrollOptions scroll{.scrollbar = options.scrollbar, .scrollbar_color = options.scrollbar_color};
  std::function<void()> on_near_end = std::move(options.on_near_end);
  return detail::MakeListView(
    std::make_unique<detail::LazyRows<T, KeyFunction, Builder>>(
      std::forward<Items>(items), std::move(key), std::move(builder), std::move(options)),
    row_style, std::move(scroll), std::move(accessible_name), std::move(on_near_end));
}

// One choice of a context menu.
struct MenuItem {
  std::string label{};
  // Shown before the label like an Icon, in the color of the label. As soon as one item of a menu
  // has an icon, the labels of all of them make room for one. Keep the source outside of the
  // function that gives the items, or it is decoded again each time the menu opens.
  ImageSource icon{};
  // Shown at the end of the item, to tell of it only: what the keys do is up to
  // WindowOptions::shortcuts or DialogOptions::shortcuts.
  std::optional<Shortcut> shortcut{};
  // Called once for each time the item is chosen, on the UI thread, after the menu has closed. Not
  // called if the widget that opened the menu is gone by then.
  std::function<void()> on_click{};
  // A disabled item is greyed out and cannot be chosen.
  bool disabled = false;
  // Draws a line above the item, unless it is the first one.
  bool separator_before = false;
  // Whether there is a check mark before the item, for one that turns something on and off or is
  // one of several to choose from. As soon as one item of a menu has a value here, the labels of
  // all of them make room for the mark. A click does not change it: that is up to `on_click`.
  std::optional<bool> checked{};
  // Shows the label and the icon in ThemeColor::kError, for what loses something, such as deleting.
  bool destructive = false;
};

// Shows `child` as it is, with a menu on it. A press of the secondary button on it opens the menu
// at the pointer, and the Menu key or Shift+F10, while the focus is in it, at the focused widget:
// at the caret of a text field, at the selected row of a ListView, and at the corner of a Scroll or
// of a ListView without a selected row. In the menu the arrow keys, Home, End, Page Up, Page
// Down, typing and Enter, or a click, choose, and Escape or a click elsewhere closes it.
// In a ListView that several rows can be selected in, the keys open it at the current row, selected
// or not.
//
// `items` is called each time the menu is about to open, on the UI thread, and what it reads is not
// followed. An empty list opens nothing, and then a ContextMenu around this one is asked, as if
// this one were not there. Of nested ones the innermost with items opens. A TextField and a
// TextArea have a menu of their own, which comes before this one, unless they are disabled.
//
// Around a ListView, the menu is that of rows without one of their own, and a press selects the row
// first. For a menu of each row, `builder` of the ListView returns a ContextMenu around the row:
// the keys then open that of the selected row.
//
//   ui::ContextMenu(ui::Text(file.name), [path] {
//     return std::vector<ui::MenuItem>{
//       {.label = "Open", .on_click = [path] { Open(path); }},
//       {.label = "Delete", .on_click = [path] { Delete(path); }, .separator_before = true}};
//   })
Element ContextMenu(Element child, std::function<std::vector<MenuItem>()> items);

struct MenuButtonOptions {
  // The text on the button: a string, or a signal, computed or function that gives one.
  Prop<std::string> label{};
  // As for a Button.
  Prop<ImageSource> icon{};
  // Gives the items of the menu. Called each time it is about to open, on the UI thread, and what
  // it reads is not followed. An empty list opens nothing.
  std::function<std::vector<MenuItem>()> items{};
  // A disabled button is greyed out, ignores input, cannot have the focus and closes its menu.
  Prop<bool> disabled{};
  ButtonKind kind = ButtonKind::kNormal;
  // As for a Button.
  Prop<std::string> accessible_name{};
  // Whether there is an arrow after the label. Without it and with nothing but an icon, such as
  // three dots, the button is as large as a Button with one.
  bool arrow = true;
};

// A button with a small arrow after its label, which opens a menu below itself. It looks and is
// clicked like a Button, and Down opens the menu too. It looks pressed while the menu is open. The
// menu is that of a ContextMenu, and a click on the button only closes it. An item may remove the
// button.
//
//   ui::MenuButton({.label = "File", .items = [] {
//     return std::vector<ui::MenuItem>{{.label = "Open", .on_click = Open}};
//   }})
Element MenuButton(MenuButtonOptions options);

// Shows `child` as it is, with a tooltip on it: once the pointer has rested on the child, or on
// anything in it, for half a second, `text` shows below the child, or above it without room there.
// It wraps at a maximum width and stays inside the window, past whose edges it cannot reach.
//
// It hides when the pointer leaves the child, on a press, a key or the wheel, when a popup or a
// dialog opens, and when the child goes away, and it comes back once the pointer has left the child
// and rests on it again. It takes no input: what is below it keeps the pointer. The keyboard focus
// shows none.
//
// `text` is a string, or a signal, computed or function that the widget follows. An empty one shows
// nothing. Of nested tooltips the innermost one is shown, even if it is empty.
//
//   ui::Tooltip(ui::Button({.label = "Save"}), "Write the file to disk")
Element Tooltip(Element child, Prop<std::string> text);

// The library holds what these need, so that apps do not compile it again in each file.
extern template class Prop<bool>;
extern template class Prop<std::string>;
extern template class Prop<ImageSource>;
extern template class Prop<ScrollbarMode>;
extern template class Prop<ThemedColor>;
extern template class Prop<std::optional<float>>;
extern template class Prop<Borders>;
extern template class Prop<std::vector<TextPart>>;

}  // namespace mimikit

#endif  // MIMIKIT_WIDGETS_HPP_
