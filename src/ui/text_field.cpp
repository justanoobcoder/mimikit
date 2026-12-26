#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/shortcut.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_editor.hpp"
#include "text/text_layout.hpp"
#include "ui/display_text.hpp"
#include "ui/follow.hpp"
#include "ui/style.hpp"
#include "ui/text_edit_base.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

constexpr TextStyle kHintStyle{.size = style::kFieldHintSize};

class TextFieldWidget : public TextEditBase {
 public:
  explicit TextFieldWidget(TextFieldOptions options)
      : TextEditBase(options, LineMode::kOne, options.digits_only),
        password_(options.password),
        on_submit_(std::move(options.on_submit)),
        shortcuts_(std::move(options.shortcuts)),
        on_paste_(std::move(options.on_paste)) {
    if (IsGiven(options.icon)) {
      Append(Icon(std::move(options.icon), {.size = style::kIconSize}).Take());
    }
    Follow(placeholder_effect_, std::move(options.placeholder),
           [this](std::string text) { placeholder_.Set(*this, std::move(text)); });
    Follow(hint_effect_, std::move(options.hint),
           [this](std::string text) { hint_.Set(*this, std::move(text)); });
    Start(std::move(options.disabled), std::move(options.invalid), options.focus,
          std::move(options.accessible_name));
  }

  bool password() const override { return password_; }
  bool multiline() const override { return false; }

  Rect GetCaretRect() const override { return PlaceInWindow(FocusArea()); }

  // The caret, also where a menu that a key asks for belongs.
  Rect FocusArea() const override {
    Rect rect = ContentBox();
    if (!IsEmpty(bounds())) {
      Update();
      if (layout_) {
        rect.x += caret_x_ - scroll_;
        rect.width = style::kCaretWidth;
      }
    }
    return rect;
  }

  void OnPointer(const PointerEvent& event) override {
    if (OnMiddleButton(event)) {
      return;
    }
    const bool primary = event.button == PointerButton::kPrimary;
    if (event.action == PointerAction::kPress && primary && !disabled()) {
      ApplyInView([this, &event] { StartDrag(event); });
    } else if (event.action == PointerAction::kMove && dragging()) {
      Apply(TextChangeCause::kOther, [this, &event] { DragTo(event.position); });
    } else if ((event.action == PointerAction::kRelease && primary) ||
               event.action == PointerAction::kLeave) {
      EndDrag();
    }
  }

  bool OnKey(const KeyEvent& event) override {
    const KeyModifiers& held = event.modifiers;
    if (!event.pressed || disabled() || held.alt || held.super) {
      return false;
    }
    if (held.control) {
      return OnEditingKey(event);
    }
    switch (event.key) {
      case Key::kHome:
        Move(CaretMotion::kStart, held.shift);
        return true;
      case Key::kEnd:
        Move(CaretMotion::kEnd, held.shift);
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
        return OnEditingKey(event);
    }
  }

  // Those keys are for the input method while it composes, should it leave them to the field.
  std::span<const WindowShortcut> shortcuts() const override {
    return editor().preedit().empty() ? std::span<const WindowShortcut>(shortcuts_)
                                      : std::span<const WindowShortcut>();
  }

  void OnPaste(std::string_view text) override {
    if (!on_paste_) {
      TextEditBase::OnPaste(text);
      return;
    }
    // The text may come while the user types on, and the app may read or change the value.
    FinishEdit();
    if (const std::string changed = on_paste_(std::string(text)); !changed.empty()) {
      TextEditBase::OnPaste(changed);
    }
  }

  void OnTabFocus(bool /*backwards*/) override { SelectAll(); }

  const std::string& placeholder() const override { return placeholder_.text(); }

  Rect GetTextBounds(TextRange range) const override {
    if (!UpToDate()) {
      return {};
    }
    const TextRange shown = display_->ShownRange(range);
    const Rect box = ContentBox();
    Rect all;
    for (const TextSpan& span : layout_->SelectionSpans(shown.begin, shown.end)) {
      all = Unite(all, {.x = TextLeft() + span.left,
                        .y = box.y,
                        .width = span.right - span.left,
                        .height = box.height});
    }
    return all;
  }

  TextRange GetLine(size_t /*offset*/) const override { return {.end = text().size()}; }

  std::optional<size_t> FindLetter(Point point) const override {
    if (!Contains(ContentBox(), point) || !UpToDate()) {
      return std::nullopt;
    }
    const float x = point.x - TextLeft();
    const TextLine& line = layout_->lines().front();
    if (x < line.runs_x || x >= line.runs_x + line.advance) {
      return std::nullopt;
    }
    const size_t shown = layout_->ClusterAt(x);
    return display_->InPreedit(shown) ? std::nullopt : std::optional(display_->ToDocument(shown));
  }

  void Paint(Painter& painter) override {
    PaintFrame(painter);
    const Theme& theme = painter.theme();
    const Color outer = painter.text_color();
    painter.set_text_color(disabled() ? theme.disabled_text : PlaceholderColor(theme));
    Widget::Paint(painter);  // The icon.
    painter.set_text_color(outer);
    Update();
    if (!layout_) {
      return;
    }
    Rect box = ContentBox();
    const bool empty = display_->text().empty();
    if (empty && !focused() && !menu_open()) {
      box.width = std::max(box.width - PaintHint(painter, box), 0.0F);
    }
    // Not clipped above and below, where a fallback font may reach past the line. Without a frame
    // the field is only as high as the line, so it draws as far out as the padding would reach.
    const float beyond = style::kFieldPaddingY - PaddingY();
    painter.PushClip({.x = box.x,
                      .y = bounds().y - beyond,
                      .width = box.width,
                      .height = bounds().height + (2 * beyond)},
                     {});
    if (empty) {
      PaintPlaceholder(painter, box);
    } else {
      PaintText(painter, box);
    }
    if (focused() && (editor().preedit().empty() || PreeditCaretShown())) {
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
    return {.width = style::kFieldWidth, .height = ascent_ + descent_ + (2 * PaddingY())};
  }

  float OnMinWidth(LayoutContext& /*context*/) override {
    return style::kFieldMinWidth + IconRoom();
  }

  // The content of a window is arranged without being measured.
  void OnArrange(LayoutContext& context) override {
    MeasureLine(context);
    if (!children().empty()) {
      children()[0]->Arrange({.x = bounds().x + PaddingX(),
                              .y = bounds().y + ((bounds().height - style::kIconSize) / 2),
                              .width = style::kIconSize,
                              .height = style::kIconSize},
                             context);
    }
  }

 private:
  // The width of the icon with the space after it.
  float IconRoom() const { return children().empty() ? 0 : style::kIconSize + style::kIconGap; }

  // Takes the height of the line from the font of the style, whatever the text needs.
  void MeasureLine(LayoutContext& context) {
    if (measured_) {
      return;
    }
    const auto empty = TextLayout::Create(context.shaper, "", style());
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
    return {.x = bounds().x + PaddingX() + IconRoom(),
            .y = bounds().y + ((bounds().height - height) / 2),
            .width = std::max(bounds().width - (2 * PaddingX()) - IconRoom(), 0.0F),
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
    DisplayText display(editor().text(), editor().selection().cursor, editor().preedit(),
                        password_);
    if (!layout_ || display.text() != display_->text()) {
      layout_.reset();
      // A font that cannot be matched was reported by the layout.
      if (auto layout = TextLayout::Create(*shaping, display.text(), style())) {
        layout_ = *std::move(layout);
      }
    }
    display_.emplace(std::move(display));
    if (!layout_) {
      return;
    }
    const TextLine& line = layout_->lines().front();
    caret_x_ = layout_->CaretX(display_->Caret(editor())) - line.runs_x;
    scroll_ = std::max(std::min(scroll_, caret_x_), caret_x_ + style::kCaretWidth - width);
    // No room is left at the right while text is hidden at the left.
    scroll_ = std::clamp(scroll_, 0.0F, std::max(line.advance + style::kCaretWidth - width, 0.0F));
  }

  // Returns whether there is a layout of the current text, for assistive technology.
  bool UpToDate() const {
    if (!IsEmpty(bounds())) {
      Update();
    }
    return layout_ && !stale_;
  }

  // Where the left edge of the layout of the text is.
  float TextLeft() const { return ContentBox().x - layout_->lines().front().runs_x - scroll_; }

  // Ends a composition, so that positions are those of the document, which looks the same.
  // Returns whether there is a layout.
  bool Settle() {
    if (editor().FinishPreedit()) {
      stale_ = true;
    }
    Update();
    return layout_.has_value();
  }

  size_t OffsetAt(Point point) override {
    if (!Settle()) {
      return editor().selection().cursor;
    }
    return display_->ToDocument(layout_->OffsetAt(point.x - TextLeft()));
  }

  size_t LetterAt(Point point) override {
    if (!Settle()) {
      return editor().selection().cursor;
    }
    return display_->ToDocument(layout_->ClusterAt(point.x - TextLeft()));
  }

  void MoveToPoint(Point point, bool extend) override { editor().MoveTo(OffsetAt(point), extend); }

  void MarkStale() override { stale_ = true; }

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
    const TextRange selected = editor().selected_range();
    // The open menu has the focus of the window, and acts on the selection.
    if ((focused() || menu_open()) && selected.begin != selected.end) {
      PaintSpans(painter, display_->FromDocument(selected.begin),
                 display_->FromDocument(selected.end), box.y, box.height,
                 painter.theme().selection);
    }
    const auto& cursor = editor().preedit_cursor();
    if (cursor && cursor->begin != cursor->end) {
      PaintSpans(painter, display_->FromPreedit(cursor->begin), display_->FromPreedit(cursor->end),
                 box.y, box.height, painter.theme().selection);
    }
    const Color color = TextColor(painter.theme());
    // The baseline stays where the font of the style has it, also below taller ones.
    painter.DrawText(
      *layout_, {.x = TextLeft(), .y = box.y + ascent_ - layout_->lines().front().baseline}, color);
    if (!editor().preedit().empty()) {
      PaintSpans(painter, display_->FromPreedit(0),
                 display_->FromPreedit(editor().preedit().size()), box.y + ascent_ + 1,
                 style::kUnderlineWidth, color);
    }
  }

  void PaintPlaceholder(Painter& painter, const Rect& box) {
    if (const TextLayout* layout = placeholder_.Layout(*shaper())) {
      painter.DrawText(*layout,
                       {.x = box.x, .y = box.y + ascent_ - layout->lines().front().baseline},
                       PlaceholderColor(painter.theme()));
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
                      .border_color = painter.theme().border});
    painter.DrawText(
      *layout,
      {.x = frame.x + ((width - text.width) / 2), .y = frame.y + style::kFieldHintPaddingY},
      disabled() ? painter.theme().disabled_text : PlaceholderColor(painter.theme()));
    return width + style::kIconGap;
  }

  const bool password_;
  const std::function<void()> on_submit_;
  const std::vector<WindowShortcut> shortcuts_;
  const std::function<std::string(const std::string&)> on_paste_;
  Note placeholder_{style()};
  Note hint_{kHintStyle};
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
};

}  // namespace

Element TextField(TextFieldOptions options) {
  return Element(std::make_unique<TextFieldWidget>(std::move(options)));
}

}  // namespace mimikit
