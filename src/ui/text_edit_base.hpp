#ifndef MIMIKIT_UI_TEXT_EDIT_BASE_HPP_
#define MIMIKIT_UI_TEXT_EDIT_BASE_HPP_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/color.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/shaper.hpp"
#include "text/text_editor.hpp"
#include "text/text_layout.hpp"
#include "ui/accessible_name.hpp"
#include "ui/context_menu.hpp"
#include "ui/painter.hpp"
#include "ui/theme.hpp"
#include "ui/widget_text.hpp"

namespace mimikit {

// What a TextField and a TextArea share: the editing of the text in a TextEditor, the `value` of
// the app, input methods, the clipboard, the common keys and the context menu. The widget itself
// lays the text out, paints it and turns points into places in it.
class TextEditBase : public MenuOwner, public TextInputClient, public WidgetText {
 public:
  const std::string& text() const override { return editor_.text(); }
  TextSelection selection() const override { return editor_.selection(); }
  uint64_t text_revision() const override { return revision_; }

  // Digits need no input method. One that corrects what it has committed, by a deletion or by
  // Backspace, would take digits in place of the letters that were refused.
  TextInputClient* text_input() override { return editor_.digits_only() ? nullptr : this; }
  bool focusable() const override { return !disabled_; }
  bool takes_typing() const override { return true; }
  bool drags() const override { return true; }
  // What is in it does not take the pointer.
  Widget* HitTest(Point point) override { return Contains(bounds(), point) ? this : nullptr; }
  CursorShape cursor(Point /*point*/) const override {
    return disabled_ ? CursorShape::kDefault : CursorShape::kText;
  }

  bool OnContextMenu(ContextRequest& request) override;
  bool has_context_menu() const override { return true; }
  void OnHover(bool hovered) override;
  void OnFocusChange(bool focused, bool ring) override;
  void OnTextInput(const TextInputEdit& edit) override;
  void OnTextInputLost() override { FinishPreedit(); }
  void FinishEdit() override;
  void OnPaste(std::string_view text) override;
  // Names a field without a name of its own.
  virtual const std::string& placeholder() const = 0;
  void Describe(AccessibleNode& node) const override;
  const WidgetText* accessible_text() const override { return password() ? nullptr : this; }
  bool OnAction(const AccessibleAction& action) override;

 protected:
  void OnAttach(Root& root) override;

  // A text that the app gives, such as a placeholder, shaped when it is painted.
  class Note {
   public:
    explicit Note(TextStyle style) : style_(std::move(style)) {}

    void Set(Widget& widget, std::string text);
    const std::string& text() const { return text_; }
    bool empty() const { return text_.empty(); }
    // Wrapped to `max_width`, if one is given. Null if the text cannot be shaped.
    const TextLayout* Layout(Shaper& shaper, std::optional<float> max_width = std::nullopt);

   private:
    const TextStyle style_;
    std::string text_;
    std::optional<float> width_;
    std::optional<TextLayout> layout_;
  };

  // `Options` are those of the TextField or the TextArea.
  template <typename Options>
  TextEditBase(const Options& options, LineMode lines, bool digits_only = false)
      : TextEditBase(
          options.value, options.selection, lines, options.frame, digits_only,
          {.font = {.family = options.family, .weight = options.weight}, .size = options.size}) {}

  // Starts to follow the app. Not for the constructor of this class, as it calls what the subclass
  // overrides.
  void Start(Prop<bool> disabled, Prop<bool> invalid, const std::optional<FocusHandle>& focus,
             Prop<std::string> accessible_name);

  TextEditor& editor() { return editor_; }
  const TextEditor& editor() const { return editor_; }
  const TextStyle& style() const { return style_; }
  // Whether there is padding, for a frame that is always there or comes with the focus.
  bool framed() const { return frame_ != FieldFrame::kNone; }
  // The space around the text.
  float PaddingX() const;
  float PaddingY() const;
  bool disabled() const { return disabled_; }
  bool focused() const { return focused_; }  // With the window.
  // Whether a press on the text selects on while the pointer moves.
  bool dragging() const { return dragging_; }
  // Selects as a press of the primary button does, inside an Apply: moves the caret there, or
  // selects a word after two clicks or a paragraph after three. Starts a drag.
  void StartDrag(const PointerEvent& press);
  // Selects on to `point`, inside an Apply: by letters, words or paragraphs, as the press did.
  void DragTo(Point point);
  void EndDrag();
  // The middle button pastes the text selected last at the pointer. Returns whether `event` is
  // that.
  bool OnMiddleButton(const PointerEvent& event);
  // Lets the middle button paste what is selected, if anything is. For what the user selects, but
  // not for Tab, which selects only to have what is typed replace the text.
  void OfferSelection();

  // Runs `edit`, which may change the editor, and tells about what it changed.
  template <typename F>
  void Apply(TextChangeCause cause, F edit) {
    const Snapshot before = Observe();
    edit();
    Report(cause, before);
  }
  // As Apply, for what leaves the view where it is, such as a click, which has what it points at in
  // view: neither the widget nor what is around it scrolls to the caret. A field of one line still
  // scrolls its own text, as it always shows the caret.
  template <typename F>
  void ApplyInView(F edit) {
    keep_view_ = true;
    Apply(TextChangeCause::kOther, std::move(edit));
    keep_view_ = false;
  }
  bool keeps_view() const { return keep_view_; }  // During an ApplyInView.
  void Move(CaretMotion motion, bool extend);
  void Delete(CaretMotion motion);
  void FinishPreedit();
  void SelectAll();
  // Types `text` over the selection.
  void Insert(std::string_view text);

  // The keys that a field and an area have in common, without a command modifier but Ctrl:
  // moving by letters and words, deleting, typing and the shortcuts. Returns whether one was used.
  bool OnEditingKey(const KeyEvent& event);

  // Whether the input method has a caret in its preedit, rather than a selection or nothing.
  bool PreeditCaretShown() const;
  // Draws the background and the border or focus ring, as far as FieldFrame asks. Every Paint must
  // call it, also without a frame: it ends the time in which what the app sets is an answer to the
  // last edit. Without that, later values would not be undo steps of their own.
  void PaintFrame(Painter& painter);
  // Of the placeholder and what looks like it, on what PaintFrame draws.
  Color PlaceholderColor(const Theme& theme) const {
    return bare() ? theme.bare_placeholder : theme.placeholder;
  }
  Color TextColor(const Theme& theme) const { return disabled_ ? theme.disabled_text : theme.text; }

 private:
  TextEditBase(const Signal<std::string>& value,
               const std::optional<Signal<TextSelection>>& selection, LineMode lines,
               FieldFrame frame, bool digits_only, TextStyle style);

  // What an edit may change.
  struct Snapshot {
    std::string text{};
    TextSelection selection{};
    std::string preedit{};
    std::optional<TextRange> preedit_cursor{};
  };

  // Ends a composition, and returns the offset of the document that is nearest to `point`, in the
  // coordinates of bounds().
  virtual size_t OffsetAt(Point point) = 0;
  // Ends a composition, and returns the offset where the letter at `point` starts.
  virtual size_t LetterAt(Point point) = 0;
  // Moves the caret there, inside an Apply.
  virtual void MoveToPoint(Point point, bool extend) = 0;
  // The text, the selection or the preedit changed, so the layout is out of date.
  virtual void MarkStale() = 0;
  // Called after the edit of an Apply, which changed the editor or not, for what the subclass
  // keeps beside the caret. Returns whether that changed.
  virtual bool SettleCaret(bool /*changed*/) { return false; }
  // The app set the text, which may have moved the caret; `reveal` says that the caret is to be in
  // view, as the app rewrote what an edit had made or moved the caret itself.
  virtual void OnValueSet(bool /*reveal*/) {}

  // Whether the frame waits for the focus, which the open menu of the field only borrows.
  bool bare() const { return frame_ == FieldFrame::kOnFocus && !focused_ && !menu_open(); }
  Snapshot Observe() const;
  void Report(TextChangeCause cause, const Snapshot& before);
  void Changed(TextChangeCause cause);
  // Takes over what the app has set `value_` and `selection_` to.
  void FollowApp(const std::string& value, const std::optional<TextSelection>& selection);
  void FollowValue(const std::string& value, const std::optional<TextSelection>& selection);
  // Sets `selection_` to what is selected.
  void TellSelection();
  void FollowFocus(const FocusHandle& handle);
  void SetDisabled(bool disabled);
  void SetInvalid(bool invalid);
  // A key with Ctrl. Returns whether it is used.
  bool OnShortcut(const KeyEvent& event);
  // Returns whether there was a selection that may be copied, and is now.
  bool Copy();
  void Cut();
  void Undo();
  void Redo();
  // Those of the menu, which the effect of the widget runs.
  std::vector<MenuItem> MenuItems();

  const Signal<std::string> value_;
  const std::optional<Signal<TextSelection>> selection_;
  TextEditor editor_;
  const FieldFrame frame_;
  const TextStyle style_;
  std::optional<FocusHandle> focus_;
  bool wants_focus_ = false;  // Once a Root shows it.
  bool disabled_ = false;
  bool invalid_ = false;
  bool focused_ = false;
  bool hovered_ = false;
  bool dragging_ = false;
  std::optional<UnitDrag> unit_drag_;  // None for a drag by letters.
  bool keep_view_ = false;             // See keeps_view().
  // From an edit to the next frame, or until the focus comes or goes: a value set meanwhile, as by
  // an effect, is an answer to it.
  bool answering_ = false;
  uint64_t revision_ = 0;  // Counts the changes of the text and the selection.
  AccessibleName name_;
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> disabled_effect_;
  std::optional<Effect> invalid_effect_;
  std::optional<Effect> value_effect_;
  std::optional<Effect> focus_effect_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_TEXT_EDIT_BASE_HPP_
