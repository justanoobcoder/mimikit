#include "ui/text_edit_base.hpp"

#include <utility>

#include "ui/focus_request.hpp"
#include "ui/follow.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {

void TextEditBase::Note::Set(Widget& widget, std::string text) {
  if (text != text_) {
    text_ = std::move(text);
    layout_.reset();
    widget.RequestPaint();
  }
}

const TextLayout* TextEditBase::Note::Layout(Shaper& shaper, std::optional<float> max_width) {
  if (!layout_ || max_width != width_) {
    width_ = max_width;
    layout_.reset();
    if (auto layout = TextLayout::Create(shaper, text_, style_, max_width)) {
      layout_ = *std::move(layout);
    }
  }
  return layout_ ? &*layout_ : nullptr;
}

TextEditBase::TextEditBase(const Signal<std::string>& value,
                           const std::optional<Signal<TextSelection>>& selection, LineMode lines,
                           FieldFrame frame, bool digits_only, TextStyle style)
    : MenuOwner(Role::kTextField),
      value_(value),
      selection_(selection),
      editor_(value_.Peek(), lines, digits_only),
      frame_(frame),
      style_(std::move(style)) {}

float TextEditBase::PaddingX() const { return framed() ? style::kFieldPaddingX : 0; }

float TextEditBase::PaddingY() const { return framed() ? style::kFieldPaddingY : 0; }

void TextEditBase::Start(Prop<bool> disabled, Prop<bool> invalid,
                         const std::optional<FocusHandle>& focus,
                         Prop<std::string> accessible_name) {
  name_.Start(*this, std::move(accessible_name));
  Follow(disabled_effect_, std::move(disabled), [this](bool is) { SetDisabled(is); });
  Follow(invalid_effect_, std::move(invalid), [this](bool is) { SetInvalid(is); });
  value_effect_.emplace([this] {
    const std::string value = value_.get();
    const auto selection =
      selection_.transform([](const Signal<TextSelection>& signal) { return signal.get(); });
    const detail::UntrackedScope untracked;
    FollowApp(value, selection);
  });
  if (focus) {
    focus_ = focus;
    focus_->SetFocused(false);  // It may come from a window that is gone.
    focus_effect_.emplace([this, handle = *focus] { FollowFocus(handle); });
  }
}

bool TextEditBase::OnContextMenu(ContextRequest& request) {
  if (disabled_) {
    return false;
  }
  // The composition ends now, and not only when the popup takes the focus of the window.
  const auto move = [this, &request] {
    if (request.by_pointer) {
      const Point point = FromWindow({.x = request.anchor.x, .y = request.anchor.y});
      const size_t offset = OffsetAt(point);
      if (!editor_.SelectionHolds(offset)) {
        MoveToPoint(point, false);
      }
    }
    editor_.FinishPreedit();
  };
  if (request.by_pointer) {
    ApplyInView(move);
  } else {
    Apply(TextChangeCause::kOther, move);
  }
  OpenMenu(MenuItems(), request.anchor);
  return true;
}

void TextEditBase::OnHover(bool hovered) {
  hovered_ = hovered;
  if (bare() && !disabled_) {
    RequestPaint();
  }
}

void TextEditBase::OnFocusChange(bool focused, bool /*ring*/) {
  const bool changed = focused != focused_;
  if (changed) {
    focused_ = focused;
    // What the app sets from now on is no correction of the text. Before FinishPreedit, whose
    // edit the app may still correct.
    if (answering_) {
      // An effect that corrected the last edit may have moved the focus too, before the effect of
      // this widget has run.
      FollowApp(value_.Peek(), selection_.transform([](const Signal<TextSelection>& signal) {
        return signal.Peek();
      }));
      answering_ = false;
    }
    RequestPaint();
  }
  if (!focused) {
    FinishPreedit();
  }
  if (changed && focus_) {
    focus_->SetFocused(focused);
  }
}

void TextEditBase::OnTextInput(const TextInputEdit& edit) {
  Apply(TextChangeCause::kInputMethod, [this, &edit] { editor_.ApplyEdit(edit); });
}

void TextEditBase::FinishEdit() {
  FinishPreedit();     // So that `value` has all that is seen.
  answering_ = false;  // What the app sets now is no correction of the text.
}

void TextEditBase::OnPaste(std::string_view text) {
  Apply(TextChangeCause::kOther, [this, text] { editor_.Paste(text); });
}

void TextEditBase::Describe(AccessibleNode& node) const {
  node.name = name_.text().empty() ? placeholder() : name_.text();
  node.states.disabled = disabled_;
  node.states.editable = true;
  node.states.invalid = invalid_;
  node.states.multiline = multiline();
  node.states.password = password();
}

bool TextEditBase::OnAction(const AccessibleAction& action) {
  using Kind = AccessibleAction::Kind;
  if (action.kind == Kind::kCopyText || action.kind == Kind::kCutText) {
    const size_t begin = FloorCodePoint(text(), action.range.begin);
    const size_t end = FloorCodePoint(text(), action.range.end);
    if (begin >= end) {
      return false;
    }
    SetClipboard(ClipboardKind::kClipboard, text().substr(begin, end - begin));
  } else if (action.kind == Kind::kPasteText && !HasFocusWithin()) {
    // Only what has the focus gets the answer. Not for a field that has it, which would select all
    // and end its composition, before the offset is corrected for that.
    TakeFocus();
  }
  // The editor ends a composition itself, as it knows where the offsets are then.
  const auto edit = [this, &action] {
    switch (action.kind) {
      case Kind::kCopyText:
        return true;
      case Kind::kSetSelection:
        editor_.Select(action.selection);
        return true;
      case Kind::kPasteText:
        editor_.Select({.cursor = action.range.begin, .anchor = action.range.begin});
        return true;
      case Kind::kReplaceText:
      case Kind::kCutText:
        editor_.ReplaceRange(action.range, action.text);
        return true;
      case Kind::kSetText:
        editor_.ReplaceAll(action.text);
        return true;
      default:
        return false;
    }
  };
  bool done = false;
  Apply(TextChangeCause::kOther, [&done, &edit] { done = edit(); });
  if (action.kind == Kind::kPasteText) {
    RequestPaste(ClipboardKind::kClipboard);
  }
  return done;
}

void TextEditBase::StartDrag(const PointerEvent& press) {
  dragging_ = true;
  unit_drag_.reset();
  if (press.clicks <= 1) {
    MoveToPoint(press.position, press.modifiers.shift);
    return;
  }
  // The words of a password are not to be found out.
  const bool whole = press.clicks >= 3 || password();
  const size_t offset = whole ? OffsetAt(press.position) : LetterAt(press.position);
  unit_drag_.emplace().Start(editor_, whole, offset);
}

void TextEditBase::DragTo(Point point) {
  if (unit_drag_) {
    unit_drag_->ExtendTo(editor_, OffsetAt(point));
  } else {
    MoveToPoint(point, true);
  }
}

void TextEditBase::EndDrag() {
  if (std::exchange(dragging_, false)) {
    OfferSelection();
  }
}

bool TextEditBase::OnMiddleButton(const PointerEvent& event) {
  if (event.action != PointerAction::kPress || event.button != PointerButton::kMiddle ||
      disabled_ || dragging_) {
    return false;
  }
  ApplyInView([this, &event] { MoveToPoint(event.position, false); });
  RequestPaste(ClipboardKind::kPrimary);
  return true;
}

void TextEditBase::OfferSelection() {
  if (!password()) {
    CopySelection(editor_, ClipboardKind::kPrimary);
  }
}

void TextEditBase::Move(CaretMotion motion, bool extend) {
  Apply(TextChangeCause::kOther, [this, motion, extend] { editor_.Move(motion, extend); });
  if (extend) {
    OfferSelection();
  }
}

void TextEditBase::Delete(CaretMotion motion) {
  Apply(TextChangeCause::kOther, [this, motion] { editor_.Delete(motion); });
}

void TextEditBase::FinishPreedit() {
  Apply(TextChangeCause::kOther, [this] { editor_.FinishPreedit(); });
}

void TextEditBase::SelectAll() {
  ApplyInView([this] { editor_.SelectAll(); });
}

void TextEditBase::Insert(std::string_view text) {
  Apply(TextChangeCause::kOther, [this, text] { editor_.Insert(text); });
}

bool TextEditBase::OnEditingKey(const KeyEvent& event) {
  if (event.modifiers.control) {
    return OnShortcut(event);
  }
  switch (event.key) {
    case Key::kLeft:
      Move(CaretMotion::kPrevious, event.modifiers.shift);
      return true;
    case Key::kRight:
      Move(CaretMotion::kNext, event.modifiers.shift);
      return true;
    case Key::kBackspace:
      Delete(CaretMotion::kPrevious);
      return true;
    case Key::kDelete:
      Delete(CaretMotion::kNext);
      return true;
    default:
      if (event.text.empty()) {
        return false;
      }
      Insert(event.text);
      return true;
  }
}

bool TextEditBase::PreeditCaretShown() const {
  const auto& cursor = editor_.preedit_cursor();
  return cursor && cursor->begin == cursor->end;
}

void TextEditBase::PaintFrame(Painter& painter) {
  answering_ = false;
  if (!framed()) {
    return;
  }
  const Theme& theme = painter.theme();
  const bool wrong = invalid_ && !disabled_;
  if (bare()) {
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kFieldRadius,
                      .fill = hovered_ && !disabled_ ? theme.bare_field_hovered : theme.bare_field,
                      .border_width = wrong ? style::kFieldBorderWidth : 0,
                      .border_color = wrong ? theme.error : Color{}});
    return;
  }
  painter.DrawRect({.rect = bounds(),
                    .radius = style::kFieldRadius,
                    .fill = disabled_ ? theme.button_disabled : theme.field,
                    .border_width = focused_ ? style::kRingWidth : style::kFieldBorderWidth,
                    .border_color = wrong ? theme.error : FrameColor(theme, focused_, disabled_)});
}

TextEditBase::Snapshot TextEditBase::Observe() const {
  return {.text = editor_.text(),
          .selection = editor_.selection(),
          .preedit = editor_.preedit(),
          .preedit_cursor = editor_.preedit_cursor()};
}

void TextEditBase::Report(TextChangeCause cause, const Snapshot& before) {
  const bool typed = editor_.text() != before.text;
  const bool edited = typed || editor_.selection() != before.selection;
  const bool changed = edited || editor_.preedit() != before.preedit ||
                       editor_.preedit_cursor() != before.preedit_cursor;
  if (!SettleCaret(changed) && !changed) {
    return;
  }
  if (edited) {
    ++revision_;
  }
  Changed(cause);
  if (focused_ && !keep_view_) {
    RevealFocus();
  }
  answering_ = typed;
  // Last, as effects of the app may follow.
  const Batch batch;
  if (typed) {
    value_.set(editor_.text());
  }
  TellSelection();
}

void TextEditBase::TellSelection() {
  if (selection_) {
    selection_->set(editor_.selection());
  }
}

void TextEditBase::Changed(TextChangeCause cause) {
  MarkStale();
  TextInputChanged(cause);
  RequestPaint();
}

// The widget's own changes come back here as what it already has.
void TextEditBase::FollowApp(const std::string& value,
                             const std::optional<TextSelection>& selection) {
  FollowValue(value, selection);
  if (selection && *selection != editor_.selection()) {
    // The app may go on with its answer to the last edit.
    const bool answering = answering_;
    Apply(TextChangeCause::kOther, [&] { editor_.Select(*selection); });
    answering_ = answering_ || answering;
  }
  TellSelection();
}

void TextEditBase::FollowValue(const std::string& value,
                               const std::optional<TextSelection>& selection) {
  const bool moved = selection && *selection != editor_.selection();
  if (!(answering_ ? editor_.AmendText(value, selection) : editor_.SetText(value, selection))) {
    return;
  }
  if (password()) {
    // Undo must not bring back what the app has cleared.
    editor_.ForgetHistory();
  }
  ++revision_;
  OnValueSet(answering_ || moved);
  Changed(TextChangeCause::kOther);
  if (moved && focused_) {
    RevealFocus();
  }
}

void TextEditBase::FollowFocus(const FocusHandle& handle) {
  if (!TakeFocusRequest(handle)) {
    return;
  }
  const detail::UntrackedScope untracked;
  if (FindRoot() != nullptr) {
    TakeFocus();
  } else {
    wants_focus_ = true;
  }
}

void TextEditBase::OnAttach(Root& root) {
  if (std::exchange(wants_focus_, false)) {
    root.FocusWhenShown(*this);
  }
}

void TextEditBase::SetDisabled(bool disabled) {
  if (disabled == disabled_) {
    return;
  }
  disabled_ = disabled;
  if (disabled_) {
    dragging_ = false;
    DropInput();
  }
  RequestPaint();
}

void TextEditBase::SetInvalid(bool invalid) {
  if (invalid != invalid_) {
    invalid_ = invalid;
    RequestPaint();
  }
}

bool TextEditBase::OnShortcut(const KeyEvent& event) {
  const bool shift = event.modifiers.shift;
  // The words of a password are not to be found out.
  const CaretMotion previous = password() ? CaretMotion::kStart : CaretMotion::kPreviousWord;
  const CaretMotion next = password() ? CaretMotion::kEnd : CaretMotion::kNextWord;
  switch (event.key) {
    case Key::kLeft:
      Move(previous, shift);
      return true;
    case Key::kRight:
      Move(next, shift);
      return true;
    case Key::kBackspace:
      Delete(previous);
      return true;
    case Key::kDelete:
      Delete(next);
      return true;
    case Key::kZ:
      shift ? Redo() : Undo();
      return true;
    default:
      break;
  }
  if (shift) {
    return false;
  }
  switch (event.key) {
    case Key::kA:
      SelectAll();
      OfferSelection();
      return true;
    case Key::kC:
      Copy();
      return true;
    case Key::kX:
      Cut();
      return true;
    case Key::kV:
      RequestPaste(ClipboardKind::kClipboard);
      return true;
    case Key::kY:
      Redo();
      return true;
    default:
      return false;
  }
}

bool TextEditBase::Copy() {
  return !password() && CopySelection(editor_, ClipboardKind::kClipboard);
}

void TextEditBase::Cut() {
  if (Copy()) {
    Delete(CaretMotion::kNext);
  }
}

void TextEditBase::Undo() {
  Apply(TextChangeCause::kOther, [this] { editor_.Undo(); });
}

void TextEditBase::Redo() {
  Apply(TextChangeCause::kOther, [this] { editor_.Redo(); });
}

std::vector<MenuItem> TextEditBase::MenuItems() {
  const TextMenuLabels& labels = FindRoot()->text_menu();  // The request came through it.
  const bool none = editor_.selected_text().empty();
  std::vector<MenuItem> items{
    {.label = labels.undo, .on_click = [this] { Undo(); }, .disabled = !editor_.CanUndo()},
    {.label = labels.redo, .on_click = [this] { Redo(); }, .disabled = !editor_.CanRedo()}};
  if (!password()) {
    items.push_back({.label = labels.cut,
                     .on_click = [this] { Cut(); },
                     .disabled = none,
                     .separator_before = true});
    items.push_back({.label = labels.copy, .on_click = [this] { Copy(); }, .disabled = none});
  }
  // Always enabled: whether there is text is not known.
  items.push_back({.label = labels.paste,
                   .on_click = [this] { RequestPaste(ClipboardKind::kClipboard); },
                   .separator_before = password()});
  items.push_back({.label = labels.select_all,
                   .on_click =
                     [this] {
                       SelectAll();
                       OfferSelection();
                     },
                   .disabled = editor_.selected_text().size() == editor_.text().size(),
                   .separator_before = true});
  return items;
}

}  // namespace mimikit
