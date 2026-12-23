#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/app.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_editor.hpp"
#include "text/text_layout.hpp"
#include "ui/context_menu.hpp"
#include "ui/display_text.hpp"
#include "ui/follow.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

constexpr TextStyle kStyle{.size = style::kTextSize};
constexpr TextStyle kHintStyle{.size = style::kFieldHintSize};

class TextFieldWidget : public MenuOwner, public TextInputClient {
 public:
  explicit TextFieldWidget(TextFieldOptions options)
      : MenuOwner(Role::kTextField),
        value_(std::move(options.value)),
        password_(options.password),
        on_submit_(std::move(options.on_submit)),
        editor_(value_.Peek()) {
    if (IsGiven(options.icon)) {
      Append(Icon(std::move(options.icon), {.size = style::kIconSize}).Take());
    }
    Follow(placeholder_effect_, std::move(options.placeholder),
           [this](std::string text) { placeholder_.Set(*this, std::move(text)); });
    Follow(hint_effect_, std::move(options.hint),
           [this](std::string text) { hint_.Set(*this, std::move(text)); });
    Follow(disabled_effect_, std::move(options.disabled),
           [this](bool disabled) { SetDisabled(disabled); });
    value_effect_.emplace([this] { FollowValue(value_.get()); });
    if (options.focus) {
      focus_requests_ = options.focus->requests().Peek();
      focus_effect_.emplace(
        [this, requests = options.focus->requests()] { FollowFocus(requests.get()); });
    }
  }

  const std::string& text() const override { return editor_.text(); }
  TextSelection selection() const override { return editor_.selection(); }
  bool password() const override { return password_; }

  Rect GetCaretRect() const override {
    Rect rect = ContentBox();
    if (!IsEmpty(bounds())) {
      Update();
      if (layout_) {
        rect.x += caret_x_ - scroll_;
        rect.width = style::kCaretWidth;
      }
    }
    return PlaceInWindow(rect);
  }

  TextInputClient* text_input() override { return this; }
  bool focusable() const override { return !disabled_; }
  // The icon does not take the pointer.
  Widget* HitTest(Point point) override { return Contains(bounds(), point) ? this : nullptr; }
  CursorShape cursor(Point /*point*/) const override {
    return disabled_ ? CursorShape::kDefault : CursorShape::kText;
  }

  void OnPointer(const PointerEvent& event) override {
    const bool primary = event.button == PointerButton::kPrimary;
    if (event.action == PointerAction::kPress && primary && !disabled_) {
      // After a double or triple click, a drag would only shrink what they selected.
      dragging_ = event.clicks <= 1;
      Apply(TextChangeCause::kOther, [this, &event] { Click(event); });
    } else if (event.action == PointerAction::kMove && dragging_) {
      Apply(TextChangeCause::kOther,
            [this, &event] { editor_.MoveTo(OffsetAt(event.position.x), true); });
    } else if ((event.action == PointerAction::kRelease && primary) ||
               event.action == PointerAction::kLeave) {
      dragging_ = false;
    }
  }

  bool OnContextMenu(ContextRequest& request) override {
    if (disabled_) {
      return false;
    }
    // The composition ends now, and not only when the popup takes the focus of the window.
    Apply(TextChangeCause::kOther, [this, &request] {
      if (request.by_pointer) {
        const size_t offset =
          OffsetAt(FromWindow({.x = request.anchor.x, .y = request.anchor.y}).x);
        const TextRange selected = editor_.selected_range();
        if (selected.begin == selected.end || offset < selected.begin || offset > selected.end) {
          editor_.MoveTo(offset, false);
        }
      }
      editor_.FinishPreedit();
    });
    OpenMenu(MenuItems(), request.anchor);
    return true;
  }

  bool OnKey(const KeyEvent& event) override {
    const KeyModifiers& held = event.modifiers;
    if (!event.pressed || disabled_ || held.alt || held.super) {
      return false;
    }
    if (held.control) {
      return OnShortcut(event);
    }
    switch (event.key) {
      case Key::kLeft:
        Move(CaretMotion::kPrevious, held.shift);
        return true;
      case Key::kRight:
        Move(CaretMotion::kNext, held.shift);
        return true;
      case Key::kHome:
        Move(CaretMotion::kStart, held.shift);
        return true;
      case Key::kEnd:
        Move(CaretMotion::kEnd, held.shift);
        return true;
      case Key::kBackspace:
        Delete(CaretMotion::kPrevious);
        return true;
      case Key::kDelete:
        Delete(CaretMotion::kNext);
        return true;
      case Key::kEnter:
        if (!on_submit_) {
          return false;
        }
        if (!event.repeated) {
          FinishEdit();
          // May destroy the field through signals, though only after the handler returned.
          on_submit_();
        }
        return true;
      default:
        if (event.text.empty()) {
          return false;
        }
        Apply(TextChangeCause::kOther, [this, &event] { editor_.Insert(event.text); });
        return true;
    }
  }

  void OnFocusChange(bool focused, bool /*ring*/) override {
    if (focused != focused_) {
      focused_ = focused;
      RequestPaint();
    }
    if (!focused) {
      FinishPreedit();
    }
  }

  void OnTabFocus() override { SelectAll(); }

  void OnTextInput(const TextInputEdit& edit) override {
    Apply(TextChangeCause::kInputMethod, [this, &edit] { editor_.ApplyEdit(edit); });
  }

  void OnTextInputLost() override { FinishPreedit(); }

  void FinishEdit() override {
    FinishPreedit();     // So that `value` has all that is seen.
    answering_ = false;  // What the app sets now is no correction of the text.
  }

  void OnPaste(std::string_view text) override {
    Apply(TextChangeCause::kOther, [this, text] { editor_.Paste(text); });
  }

  void Paint(Painter& painter) override {
    answering_ = false;
    const Theme& theme = painter.theme();
    painter.DrawRect({.rect = bounds(),
                      .radius = style::kFieldRadius,
                      .fill = disabled_ ? theme.button_disabled : theme.field,
                      .border_width = focused_ ? style::kRingWidth : style::kFieldBorderWidth,
                      .border_color = focused_ ? theme.ring : theme.field_border});
    const Color outer = painter.text_color();
    painter.set_text_color(disabled_ ? theme.disabled_text : theme.placeholder);
    Widget::Paint(painter);  // The icon.
    painter.set_text_color(outer);
    Update();
    if (!layout_) {
      return;
    }
    Rect box = ContentBox();
    const bool empty = display_->text().empty();
    if (empty && !focused_ && !menu_open()) {
      box.width = std::max(box.width - PaintHint(painter, box), 0.0F);
    }
    // Not clipped above and below, where a fallback font may reach past the line.
    painter.PushClip({.x = box.x, .y = bounds().y, .width = box.width, .height = bounds().height},
                     {});
    if (empty) {
      PaintPlaceholder(painter, box);
    } else {
      PaintText(painter, box);
    }
    if (focused_ && (editor_.preedit().empty() || PreeditCaretShown())) {
      painter.DrawRect({.rect = {.x = box.x + caret_x_ - scroll_,
                                 .y = box.y,
                                 .width = std::max(style::kCaretWidth, 1 / painter.scale()),
                                 .height = box.height},
                        .fill = theme.text});
    }
    painter.PopClip();
  }

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& context) override {
    MeasureLine(context);
    return {.width = style::kFieldWidth,
            .height = ascent_ + descent_ + (2 * style::kFieldPaddingY)};
  }

  float OnMinWidth(LayoutContext& /*context*/) override {
    return style::kFieldMinWidth + IconRoom();
  }

  // The content of a window is arranged without being measured.
  void OnArrange(LayoutContext& context) override {
    MeasureLine(context);
    if (!children().empty()) {
      children()[0]->Arrange({.x = bounds().x + style::kFieldPaddingX,
                              .y = bounds().y + ((bounds().height - style::kIconSize) / 2),
                              .width = style::kIconSize,
                              .height = style::kIconSize},
                             context);
    }
  }

 private:
  // A line of text that the app gives, shaped when it is painted.
  class Line {
   public:
    explicit Line(TextStyle style) : style_(std::move(style)) {}

    void Set(TextFieldWidget& field, std::string text) {
      if (text != text_) {
        text_ = std::move(text);
        layout_.reset();
        field.RequestPaint();
      }
    }
    bool empty() const { return text_.empty(); }
    // Null if the text cannot be shaped.
    const TextLayout* Layout(Shaper& shaper) {
      if (!layout_) {
        if (auto layout = TextLayout::Create(shaper, text_, style_)) {
          layout_ = *std::move(layout);
        }
      }
      return layout_ ? &*layout_ : nullptr;
    }

   private:
    const TextStyle style_;
    std::string text_;
    std::optional<TextLayout> layout_;
  };

  // The width of the icon with the space after it.
  float IconRoom() const { return children().empty() ? 0 : style::kIconSize + style::kIconGap; }

  // Takes the height of the line from the font of the style, whatever the text needs.
  void MeasureLine(LayoutContext& context) {
    if (measured_) {
      return;
    }
    const auto empty = TextLayout::Create(context.shaper, "", kStyle);
    if (!empty) {
      context.error = empty.error();
      return;
    }
    ascent_ = empty->lines().front().ascent;
    descent_ = empty->lines().front().descent;
    measured_ = true;
  }

  // Where the line of text is: inside the padding, after the icon, in the middle of the height.
  Rect ContentBox() const {
    const float height = ascent_ + descent_;
    return {.x = bounds().x + style::kFieldPaddingX + IconRoom(),
            .y = bounds().y + ((bounds().height - height) / 2),
            .width = std::max(bounds().width - (2 * style::kFieldPaddingX) - IconRoom(), 0.0F),
            .height = height};
  }

  // Shapes the text if it changed, and scrolls as little as needed to keep the caret in view.
  // Needs no Paint, as the caret is asked for before one.
  void Update() const {
    Shaper* const shaping = shaper();
    const float width = ContentBox().width;
    if (shaping == nullptr || (!stale_ && width == width_)) {
      return;
    }
    stale_ = false;
    width_ = width;
    DisplayText display(editor_.text(), editor_.selection().cursor, editor_.preedit(), password_);
    if (!layout_ || display.text() != display_->text()) {
      layout_.reset();
      // A font that cannot be matched was reported by the layout.
      if (auto layout = TextLayout::Create(*shaping, display.text(), kStyle)) {
        layout_ = *std::move(layout);
      }
    }
    display_.emplace(std::move(display));
    if (!layout_) {
      return;
    }
    const TextLine& line = layout_->lines().front();
    size_t caret = 0;
    if (editor_.preedit().empty()) {
      caret = display_->FromDocument(editor_.selection().cursor);
    } else {
      // Without a cursor, the end of what is being composed stays in view.
      const auto& cursor = editor_.preedit_cursor();
      caret = display_->FromPreedit(cursor ? cursor->begin : editor_.preedit().size());
    }
    caret_x_ = layout_->CaretX(caret) - line.runs_x;
    scroll_ = std::max(std::min(scroll_, caret_x_), caret_x_ + style::kCaretWidth - width);
    // No room is left at the right while text is hidden at the left.
    scroll_ = std::clamp(scroll_, 0.0F, std::max(line.advance + style::kCaretWidth - width, 0.0F));
  }

  // Where the left edge of the layout of the text is.
  float TextLeft() const { return ContentBox().x - layout_->lines().front().runs_x - scroll_; }

  // Returns the offset of the document that is nearest to `x`. Ends a composition, which looks the
  // same as text.
  size_t OffsetAt(float x) {
    if (editor_.FinishPreedit()) {
      stale_ = true;
    }
    Update();
    if (!layout_) {
      return editor_.selection().cursor;
    }
    return display_->ToDocument(layout_->OffsetAt(x - TextLeft()));
  }

  void Click(const PointerEvent& event) {
    const size_t offset = OffsetAt(event.position.x);
    if (event.clicks >= 3 || (event.clicks == 2 && password_)) {
      editor_.SelectAll();
    } else if (event.clicks == 2) {
      editor_.SelectWord(offset);
    } else {
      editor_.MoveTo(offset, event.modifiers.shift);
    }
  }

  // A key with Ctrl. Returns whether the field uses it.
  bool OnShortcut(const KeyEvent& event) {
    const bool shift = event.modifiers.shift;
    // The words of a password are not to be found out.
    const CaretMotion previous = password_ ? CaretMotion::kStart : CaretMotion::kPreviousWord;
    const CaretMotion next = password_ ? CaretMotion::kEnd : CaretMotion::kNextWord;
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
        return true;
      case Key::kC:
        Copy();
        return true;
      case Key::kX:
        Cut();
        return true;
      case Key::kV:
        RequestPaste();
        return true;
      case Key::kY:
        Redo();
        return true;
      default:
        return false;
    }
  }

  // Returns whether there was a selection that may be copied, and is now.
  bool Copy() {
    if (password_ || editor_.selected_text().empty()) {
      return false;
    }
    SetClipboard(std::string(editor_.selected_text()));
    return true;
  }

  void Cut() {
    if (Copy()) {
      Delete(CaretMotion::kNext);
    }
  }

  void Undo() {
    Apply(TextChangeCause::kOther, [this] { editor_.Undo(); });
  }

  void Redo() {
    Apply(TextChangeCause::kOther, [this] { editor_.Redo(); });
  }

  void SelectAll() {
    Apply(TextChangeCause::kOther, [this] { editor_.SelectAll(); });
  }

  // Those of the menu, which the effect of the field runs.
  std::vector<MenuItem> MenuItems() {
    const TextMenuLabels& labels = FindRoot()->text_menu();  // The request came through it.
    const bool none = editor_.selected_text().empty();
    std::vector<MenuItem> items{
      {.label = labels.undo, .on_click = [this] { Undo(); }, .disabled = !editor_.CanUndo()},
      {.label = labels.redo, .on_click = [this] { Redo(); }, .disabled = !editor_.CanRedo()}};
    if (!password_) {
      items.push_back({.label = labels.cut,
                       .on_click = [this] { Cut(); },
                       .disabled = none,
                       .separator_before = true});
      items.push_back({.label = labels.copy, .on_click = [this] { Copy(); }, .disabled = none});
    }
    // Always enabled: whether there is text is not known.
    items.push_back({.label = labels.paste,
                     .on_click = [this] { RequestPaste(); },
                     .separator_before = password_});
    items.push_back({.label = labels.select_all,
                     .on_click = [this] { SelectAll(); },
                     .disabled = editor_.selected_text().size() == editor_.text().size(),
                     .separator_before = true});
    return items;
  }

  void Move(CaretMotion motion, bool extend) {
    Apply(TextChangeCause::kOther, [this, motion, extend] { editor_.Move(motion, extend); });
  }

  void Delete(CaretMotion motion) {
    Apply(TextChangeCause::kOther, [this, motion] { editor_.Delete(motion); });
  }

  void FinishPreedit() {
    Apply(TextChangeCause::kOther, [this] { editor_.FinishPreedit(); });
  }

  // Runs `edit`, which may change the editor, and tells about what it changed.
  template <typename F>
  void Apply(TextChangeCause cause, F edit) {
    const std::string text = editor_.text();
    const TextSelection selection = editor_.selection();
    const std::string preedit = editor_.preedit();
    const std::optional<TextRange> preedit_cursor = editor_.preedit_cursor();
    edit();
    const bool typed = editor_.text() != text;
    if (!typed && editor_.selection() == selection && editor_.preedit() == preedit &&
        editor_.preedit_cursor() == preedit_cursor) {
      return;
    }
    Changed(cause);
    if (focused_) {
      RevealFocus();
    }
    answering_ = typed;
    if (typed) {
      // Last, as effects of the app may follow.
      value_.set(editor_.text());
    }
  }

  // The field's own changes of the value come back here as the text it already has.
  void FollowValue(const std::string& value) {
    if (!(answering_ ? editor_.AmendText(value) : editor_.SetText(value))) {
      return;
    }
    if (password_) {
      // Undo must not bring back what the app has cleared.
      editor_.ForgetHistory();
    }
    Changed(TextChangeCause::kOther);
  }

  // Not for the requests made before the field was.
  void FollowFocus(int requests) {
    const detail::UntrackedScope untracked;
    if (std::exchange(focus_requests_, requests) != requests) {
      TakeFocus();
    }
  }

  void Changed(TextChangeCause cause) {
    stale_ = true;
    TextInputChanged(cause);
    RequestPaint();
  }

  bool PreeditCaretShown() const {
    const auto& cursor = editor_.preedit_cursor();
    return cursor && cursor->begin == cursor->end;
  }

  // Draws what covers the shown text from `begin` to `end`, `height` high with its top at `y`.
  void PaintSpans(Painter& painter, size_t begin, size_t end, float y, float height,
                  Color color) const {
    for (const TextSpan& span : layout_->SelectionSpans(begin, end)) {
      painter.DrawRect({.rect = {.x = TextLeft() + span.left,
                                 .y = y,
                                 .width = span.right - span.left,
                                 .height = height},
                        .fill = color});
    }
  }

  void PaintText(Painter& painter, const Rect& box) const {
    const TextRange selected = editor_.selected_range();
    // The open menu has the focus of the window, and acts on the selection.
    if ((focused_ || menu_open()) && selected.begin != selected.end) {
      PaintSpans(painter, display_->FromDocument(selected.begin),
                 display_->FromDocument(selected.end), box.y, box.height,
                 painter.theme().selection);
    }
    const auto& cursor = editor_.preedit_cursor();
    if (cursor && cursor->begin != cursor->end) {
      PaintSpans(painter, display_->FromPreedit(cursor->begin), display_->FromPreedit(cursor->end),
                 box.y, box.height, painter.theme().selection);
    }
    const Color color = disabled_ ? painter.theme().disabled_text : painter.theme().text;
    // The baseline stays where the font of the style has it, also below taller ones.
    painter.DrawText(
      *layout_, {.x = TextLeft(), .y = box.y + ascent_ - layout_->lines().front().baseline}, color);
    if (!editor_.preedit().empty()) {
      PaintSpans(painter, display_->FromPreedit(0), display_->FromPreedit(editor_.preedit().size()),
                 box.y + ascent_ + 1, style::kUnderlineWidth, color);
    }
  }

  void PaintPlaceholder(Painter& painter, const Rect& box) {
    if (const TextLayout* layout = placeholder_.Layout(*shaper())) {
      painter.DrawText(*layout,
                       {.x = box.x, .y = box.y + ascent_ - layout->lines().front().baseline},
                       painter.theme().placeholder);
    }
  }

  // Draws the hint at the right end of `box`. Returns how much of the width it takes, which is none
  // without a hint or without room for it.
  float PaintHint(Painter& painter, const Rect& box) {
    const TextLayout* layout = hint_.empty() ? nullptr : hint_.Layout(*shaper());
    if (layout == nullptr) {
      return 0;
    }
    const Size text = layout->size();
    const float height = text.height + (2 * style::kFieldHintPaddingY);
    // A single letter gets a square.
    const float width = std::max(text.width + (2 * style::kFieldHintPaddingX), height);
    if (width > box.width) {
      return 0;
    }
    const Rect frame{.x = box.x + box.width - width,
                     .y = bounds().y + ((bounds().height - height) / 2),
                     .width = width,
                     .height = height};
    painter.DrawRect({.rect = frame,
                      .radius = style::kFieldHintRadius,
                      .border_width = style::kFieldBorderWidth,
                      .border_color = painter.theme().field_border});
    painter.DrawText(
      *layout,
      {.x = frame.x + ((width - text.width) / 2), .y = frame.y + style::kFieldHintPaddingY},
      disabled_ ? painter.theme().disabled_text : painter.theme().placeholder);
    return width + style::kIconGap;
  }

  void SetDisabled(bool disabled) {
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

  const Signal<std::string> value_;
  const bool password_;
  const std::function<void()> on_submit_;
  TextEditor editor_;
  Line placeholder_{kStyle};
  Line hint_{kHintStyle};
  int focus_requests_ = 0;
  bool disabled_ = false;
  bool focused_ = false;  // With the window.
  bool dragging_ = false;
  // From an edit to the next frame: a value set meanwhile, as by an effect, is an answer to it.
  bool answering_ = false;
  bool measured_ = false;
  float ascent_ = 0;  // Of the font of the style.
  float descent_ = 0;
  // What Update keeps, for the members of TextInputClient too, which are const.
  mutable bool stale_ = true;
  mutable float width_ = 0;
  mutable std::optional<DisplayText> display_;  // With a value once `layout_` was asked for.
  mutable std::optional<TextLayout> layout_;    // Of `display_`.
  mutable float caret_x_ = 0;                   // From the start of the text.
  mutable float scroll_ = 0;
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> placeholder_effect_;
  std::optional<Effect> hint_effect_;
  std::optional<Effect> disabled_effect_;
  std::optional<Effect> value_effect_;
  std::optional<Effect> focus_effect_;
};

}  // namespace

Element TextField(TextFieldOptions options) {
  return Element(std::make_unique<TextFieldWidget>(std::move(options)));
}

}  // namespace mimikit
