#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/widgets.hpp"
#include "text/document_layout.hpp"
#include "text/text_editor.hpp"
#include "text/text_layout.hpp"
#include "ui/display_text.hpp"
#include "ui/follow.hpp"
#include "ui/root.hpp"
#include "ui/scrolling.hpp"
#include "ui/style.hpp"
#include "ui/text_edit_base.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

constexpr TextStyle kStyle{.size = style::kTextSize};

class TextAreaWidget : public TextEditBase {
 public:
  explicit TextAreaWidget(TextAreaOptions options)
      : TextEditBase(options.value, LineMode::kSeveral, options.frame),
        rows_(std::max(options.rows, 1)),
        tab_indents_(options.tab_indents),
        bar_(*this, {.scrollbar = std::move(options.scrollbar)}) {
    Follow(placeholder_effect_, std::move(options.placeholder),
           [this](std::string text) { placeholder_.Set(*this, std::move(text)); });
    Start(std::move(options.disabled), std::move(options.invalid), options.focus,
          std::move(options.accessible_name));
  }

  bool password() const override { return false; }
  bool multiline() const override { return true; }
  bool digits_only() const override { return false; }

  Rect GetCaretRect() const override {
    Rect rect = ContentBox();
    if (!IsEmpty(bounds())) {
      Update();
      if (layout_) {
        rect = KeptInArea(CaretRect());
      }
    }
    return PlaceInWindow(rect);
  }

  Rect FocusArea() const override {
    if (IsEmpty(bounds())) {
      return bounds();
    }
    Update();
    return layout_ ? KeptInArea(CaretRect()) : bounds();
  }

  bool takes_tab() const override { return tab_indents_; }

  bool PressMovesFocus(Point point) const override { return !bar_.Contains(point); }

  CursorShape cursor(Point point) const override {
    return !dragging() && (bar_.held() || bar_.Contains(point)) ? CursorShape::kDefault
                                                                : TextEditBase::cursor(point);
  }

  void OnPointer(const PointerEvent& event) override {
    // A selection that is dragged over the scrollbar goes on.
    if (!dragging()) {
      if (const auto request = bar_.OnPointer(event)) {
        OnScrollbar(*request);
        return;
      }
    }
    if (OnMiddleButton(event)) {
      return;
    }
    const bool primary = event.button == PointerButton::kPrimary;
    if (event.action == PointerAction::kPress && primary && !disabled()) {
      drag_point_ = event.position;
      goal_x_.reset();
      ApplyInView([this, &event] { StartDrag(event); });
    } else if (event.action == PointerAction::kMove && dragging()) {
      drag_point_ = event.position;
      DragOn();
      if (DragScrollSpeed() != 0) {
        RequestPaint();
      }
    } else if ((event.action == PointerAction::kRelease && primary) ||
               event.action == PointerAction::kLeave) {
      EndDrag();
    }
  }

  void OnHover(bool hovered) override { bar_.OnHover(hovered); }

  void OnUseChange() override { bar_.OnUseChange(); }

  bool OnScroll(Point delta) override {
    Update();
    return ScrollTo(offset_ + delta.y);
  }

  bool CanScroll(Point delta) const override {
    Update();
    return std::abs(std::clamp(offset_ + delta.y, 0.0F, MaxOffset()) - offset_) > kLeastScroll;
  }

  bool OnKey(const KeyEvent& event) override {
    const KeyModifiers& held = event.modifiers;
    if (!event.pressed || disabled() || held.alt || held.super) {
      return false;
    }
    switch (event.key) {
      case Key::kUp:
      case Key::kDown:
      case Key::kPageUp:
      case Key::kPageDown:
        if (held.control) {
          return false;
        }
        MoveVertically(event.key, held.shift);
        return true;
      case Key::kEnter:
        if (held.control) {
          return false;
        }
        goal_x_.reset();
        Insert("\n");
        break;
      case Key::kTab:
        // Only comes here for an area that takes it.
        goal_x_.reset();
        Apply(TextChangeCause::kOther,
              [this, &held] { held.shift ? editor().Outdent() : editor().Indent(); });
        break;
      case Key::kHome:
      case Key::kEnd:
        goal_x_.reset();
        if (held.control) {
          Move(event.key == Key::kHome ? CaretMotion::kStart : CaretMotion::kEnd, held.shift);
        } else {
          MoveToLineEnd(event.key == Key::kEnd, held.shift);
        }
        break;
      case Key::kLeft:
      case Key::kRight:
      case Key::kBackspace:
      case Key::kDelete:
        goal_x_.reset();
        OnEditingKey(event);
        break;
      default:
        // What types scrolls by the change that it makes, and copying does not.
        return OnEditingKey(event);
    }
    // Also back to a caret that was scrolled away, where the key had nothing to move.
    ShowCaret();
    return true;
  }

  // The caret and the selection stay as they were.
  void OnTabFocus() override {
    goal_x_.reset();
    ShowCaret();
  }

  const std::string& placeholder() const override { return placeholder_.text(); }

  Rect GetTextBounds(TextRange range) const override {
    if (!Update()) {
      return {};
    }
    const TextRange shown = display_->ShownRange(range);
    Rect all;
    for (const Rect& rect : layout_->SelectionRects(shown.begin, shown.end)) {
      all = Unite(all, rect);
    }
    all.x += ContentBox().x;
    all.y += ContentBox().y - offset_;
    return all;
  }

  TextRange GetLine(size_t offset) const override {
    if (!Update()) {
      return {};
    }
    const size_t line = layout_->Caret(display_->FromDocument(offset)).line;
    const size_t end =
      line + 1 < layout_->line_count() ? layout_->Line(line + 1).begin : display_->text().size();
    return {.begin = display_->ToDocument(layout_->Line(line).begin),
            .end = display_->ToDocument(end)};
  }

  std::optional<size_t> FindLetter(Point point) const override {
    const Rect box = ContentBox();
    if (!Contains(box, point) || !Update()) {
      return std::nullopt;
    }
    const Point inside{.x = point.x - box.x, .y = point.y - box.y + offset_};
    const DocumentLine line = layout_->Line(layout_->LineAt(inside.y));
    const std::vector<Rect> letters =
      layout_->SelectionRects(line.begin, line.end, line.top, line.top + line.height);
    const size_t shown = layout_->ClusterAt(inside);
    if (display_->InPreedit(shown) ||
        std::ranges::none_of(letters, [&](const Rect& rect) { return Contains(rect, inside); })) {
      return std::nullopt;
    }
    return display_->ToDocument(shown);
  }

  void Paint(Painter& painter) override {
    PaintFrame(painter);
    if (!Update()) {
      return;
    }
    ScrollByDrag(painter.now());
    const Rect box = ContentBox();
    painter.PushClip(ClipBox(), {});
    if (display_->text().empty()) {
      if (const TextLayout* layout = placeholder_.Layout(*shaper(), box.width)) {
        painter.DrawText(*layout, {.x = box.x, .y = box.y}, painter.theme().placeholder);
      }
    } else {
      PaintText(painter, box);
    }
    if (focused() && (editor().preedit().empty() || PreeditCaretShown())) {
      Rect caret = CaretRect();
      caret.width = std::max(style::kCaretWidth, 1 / painter.scale());
      painter.DrawRect({.rect = caret, .fill = painter.theme().text});
    }
    painter.PopClip();
    bar_.Paint(painter, layout_->size().height + (bounds().height - box.height), offset_);
  }

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& context) override {
    MeasureRows(context);
    return {.width = style::kFieldWidth, .height = rows_height_ + (2 * PaddingY())};
  }

  float OnMinWidth(LayoutContext& /*context*/) override { return style::kFieldMinWidth; }

  // The content of a window is arranged without being measured.
  void OnArrange(LayoutContext& context) override {
    MeasureRows(context);
    Update();
  }

 private:
  // Takes the height of `rows` lines from the font of the style.
  void MeasureRows(LayoutContext& context) {
    if (rows_height_ > 0) {
      return;
    }
    const std::string lines(static_cast<size_t>(rows_) - 1, '\n');
    const auto layout = TextLayout::Create(context.shaper, lines, kStyle);
    if (!layout) {
      context.error = layout.error();
      return;
    }
    rows_height_ = layout->size().height;
  }

  // The room that the scrollbar takes from the text, beside the padding, so that a press on any
  // letter goes to the text.
  float ScrollbarRoom() const {
    return bar_.mode() == ScrollbarMode::kHidden
             ? 0
             : std::max(style::kScrollbarGrabWidth - PaddingX(), 0.0F);
  }

  // Where the text is seen: inside the padding.
  Rect ContentBox() const {
    return {.x = bounds().x + PaddingX(),
            .y = bounds().y + PaddingY(),
            .width = std::max(bounds().width - (2 * PaddingX()) - ScrollbarRoom(), 0.0F),
            .height = std::max(bounds().height - (2 * PaddingY()), 0.0F)};
  }

  // Where text is drawn: inside the border and the focus ring, past the padding, as marks may
  // reach above the first line. Without a frame, they reach out of the area, at the ends of the
  // text only, where no line that is scrolled away would show too.
  Rect ClipBox() const {
    Rect clip = bounds();
    if (framed()) {
      clip.x += style::kRingWidth;
      clip.y += style::kRingWidth;
      clip.width = std::max(clip.width - (2 * style::kRingWidth), 0.0F);
      clip.height = std::max(clip.height - (2 * style::kRingWidth), 0.0F);
      return clip;
    }
    if (offset_ <= 0) {
      clip.y -= style::kFieldPaddingY;
      clip.height += style::kFieldPaddingY;
    }
    if (offset_ >= MaxOffset()) {
      clip.height += style::kFieldPaddingY;
    }
    return clip;
  }

  float MaxOffset() const {
    return layout_ ? std::max(layout_->size().height - ContentBox().height, 0.0F) : 0;
  }

  // The offset of the shown text that the caret is at.
  size_t ShownCaret() const {
    if (editor().preedit().empty()) {
      return display_->FromDocument(editor().selection().cursor);
    }
    // Without a cursor, the end of what is being composed stays in view.
    const auto& cursor = editor().preedit_cursor();
    return display_->FromPreedit(cursor ? cursor->begin : editor().preedit().size());
  }

  // Where the caret is, in the coordinates of bounds(), also if that is out of view. Needs a
  // layout.
  Rect CaretRect() const {
    const Rect box = ContentBox();
    const DocumentCaret caret = layout_->Caret(ShownCaret(), affinity_);
    const DocumentLine line = layout_->Line(caret.line);
    // Spaces that hang past a wrapped line would take it out of the area. Without padding, it
    // stays inside the text too.
    const float right = framed() ? box.width : std::max(box.width - style::kCaretWidth, 0.0F);
    return {.x = box.x + std::clamp(caret.x, 0.0F, right),
            .y = box.y + line.top - offset_,
            .width = style::kCaretWidth,
            .height = line.height};
  }

  // Returns `rect` moved into the height of the area, also while the caret is scrolled out of
  // view. Never without a size, which would be no place for a popup, nor one to scroll to.
  Rect KeptInArea(Rect rect) const {
    const float bottom = bounds().y + bounds().height;
    // Not std::clamp, as the area may be less than a pixel high.
    const float top = std::max(std::min(rect.y, bottom - 1), bounds().y);
    rect.height = std::max(std::min(rect.y + rect.height, bottom) - top, 1.0F);
    rect.y = top;
    return rect;
  }

  // Scrolls as little as needed to show the line of the caret. Needs a layout.
  void ScrollToCaret() const {
    const DocumentLine line = layout_->Line(layout_->Caret(ShownCaret(), affinity_).line);
    offset_ += RevealDistance({.y = line.top, .height = line.height}, offset_, ContentBox().height);
  }

  // Lays the text out if it or the size changed, and scrolls to the caret if that was asked for.
  // Needs no Paint, as the caret is asked for before one. Returns whether `layout_` is of the
  // current text: not without one, nor while an area without room to lay out has a changed text.
  bool Update() const {
    Shaper* const shaping = shaper();
    if (shaping == nullptr || IsEmpty(bounds())) {
      return layout_ && !stale_;
    }
    const Rect box = ContentBox();
    const bool resized = box.width != width_ || box.height != height_;
    if (!stale_ && !resized && !reveal_) {
      return layout_.has_value();
    }
    const float before = offset_;
    // After another size, the first line in view stays first, and a caret in view stays there.
    std::optional<size_t> first;
    float into = 0;  // How much of that line is above the view.
    bool caret_seen = false;
    if (resized && layout_) {
      const DocumentLine top = layout_->Line(layout_->LineAt(offset_));
      first = top.begin;
      into = offset_ - top.top;
      const DocumentLine caret = layout_->Line(layout_->Caret(ShownCaret(), affinity_).line);
      caret_seen =
        HasFocusWithin() && caret.top + caret.height > offset_ && caret.top < offset_ + height_;
    }
    if (stale_ || box.width != width_ || !layout_) {
      Lay(*shaping, box.width);
    }
    stale_ = false;
    width_ = box.width;
    height_ = box.height;
    if (!layout_) {
      return false;
    }
    if (first) {
      const DocumentLine top = layout_->Line(layout_->Caret(*first).line);
      offset_ = top.top + std::min(into, top.height);
    }
    offset_ = std::clamp(offset_, 0.0F, MaxOffset());
    if (std::exchange(reveal_, false) || caret_seen) {
      ScrollToCaret();
      offset_ = std::clamp(offset_, 0.0F, MaxOffset());
    }
    if (offset_ != before) {
      bar_.OnMove();
    }
    return true;
  }

  void Lay(Shaper& shaper, float width) const {
    display_.emplace(editor().text(), editor().selection().cursor, editor().preedit(), false);
    if (layout_) {
      // A font that cannot be matched was reported by the layout.
      if (!layout_->Update(display_->text(), kStyle, width)) {
        layout_.reset();
      }
    } else if (auto layout = DocumentLayout::Create(shaper, display_->text(), kStyle, width)) {
      layout_ = *std::move(layout);
    }
  }

  // Has the caret scrolled into view, here and around the area.
  void ShowCaret() {
    reveal_ = true;
    RevealFocus();
    RequestPaint();
  }

  // Returns whether there was anywhere to go.
  bool ScrollTo(float offset) {
    offset = std::clamp(offset, 0.0F, MaxOffset());
    if (offset == offset_) {
      return false;
    }
    offset_ = offset;
    bar_.OnMove();
    RequestPaint();
    return true;
  }

  void OnScrollbar(const Scrollbar::Request& request) {
    Update();
    if (request.way) {
      if (Root* root = FindRoot()) {
        root->StopGlide(*this);
      }
      ScrollTo(*request.way * MaxOffset());
    }
    ScrollTo(offset_ + request.scroll);
  }

  // Returns `point` moved into the lines in view.
  Point InView(Point point) const {
    const Rect box = ContentBox();
    point.y = std::clamp(point.y, box.y, box.y + std::max(box.height - 1, 0.0F));
    return point;
  }

  // Ends a composition, so that positions are those of the document, which looks the same.
  // Returns what Update does.
  bool Settle() {
    if (editor().FinishPreedit()) {
      stale_ = true;
    }
    return Update();
  }

  DocumentPosition PositionAt(Point point) {
    if (!Settle()) {
      return {.offset = editor().selection().cursor, .affinity = affinity_};
    }
    const Rect box = ContentBox();
    return layout_->HitTest({.x = point.x - box.x, .y = point.y - box.y + offset_});
  }

  size_t OffsetAt(Point point) override { return PositionAt(point).offset; }

  size_t LetterAt(Point point) override {
    if (!Settle()) {
      return editor().selection().cursor;
    }
    const Rect box = ContentBox();
    return layout_->ClusterAt({.x = point.x - box.x, .y = point.y - box.y + offset_});
  }

  void MoveToPoint(Point point, bool extend) override {
    const DocumentPosition position = PositionAt(point);
    editor().MoveTo(position.offset, extend);
    placed_ = position.affinity;
    goal_x_.reset();
  }

  void MarkStale() override { stale_ = true; }

  // What the app sets does not scroll, unless it is part of an edit.
  void OnValueSet(bool answer) override {
    affinity_ = Affinity::kDownstream;
    goal_x_.reset();
    reveal_ = reveal_ || answer;
  }

  // The affinity is downstream after every change that does not say otherwise.
  bool SettleCaret(bool changed) override {
    const Affinity next =
      std::exchange(placed_, std::nullopt).value_or(changed ? Affinity::kDownstream : affinity_);
    const bool moved = std::exchange(affinity_, next) != next;
    if (changed) {
      goal_x_.reset();
    }
    if ((changed || moved) && !keeps_view()) {
      reveal_ = true;
    }
    return moved;
  }

  // Home and End, by the lines as they are wrapped.
  void MoveToLineEnd(bool end, bool extend) {
    Apply(TextChangeCause::kOther, [this, end, extend] {
      if (!Settle()) {
        return;
      }
      const size_t index = layout_->Caret(editor().selection().cursor, affinity_).line;
      const DocumentLine line = layout_->Line(index);
      size_t offset = end ? line.end : line.begin;
      placed_ = Affinity::kDownstream;
      if (end && index + 1 < layout_->line_count() && layout_->Line(index + 1).begin == line.end) {
        // Before the space that the line wraps at, which hangs past it.
        if (offset > line.begin && editor().text()[offset - 1] == ' ') {
          --offset;
        } else {
          placed_ = Affinity::kUpstream;
        }
      }
      editor().MoveTo(offset, extend);
    });
    if (extend) {
      OfferSelection();
    }
  }

  // Up, Down, Page Up and Page Down.
  void MoveVertically(Key key, bool extend) {
    const bool up = key == Key::kUp || key == Key::kPageUp;
    const bool page = key == Key::kPageUp || key == Key::kPageDown;
    std::optional<float> x = goal_x_;
    Apply(TextChangeCause::kOther, [this, up, page, extend, &x] {
      if (!Settle()) {
        return;
      }
      const DocumentCaret caret = layout_->Caret(editor().selection().cursor, affinity_);
      x = x.value_or(caret.x);
      const size_t last = layout_->line_count() - 1;
      if (caret.line == (up ? 0 : last)) {
        editor().MoveTo(up ? 0 : editor().text().size(), extend);
        return;
      }
      size_t target = up ? caret.line - 1 : caret.line + 1;
      if (page) {
        const DocumentLine from = layout_->Line(caret.line);
        const float distance = up ? -height_ : height_;
        const size_t far = layout_->LineAt(from.top + (from.height / 2) + distance);
        target = up ? std::min(far, target) : std::max(far, target);
        // The view goes along, so that the caret stays where it was in it.
        ScrollTo(offset_ + layout_->Line(target).top - from.top);
      }
      const DocumentPosition position = layout_->PositionOnLine(*x, target);
      editor().MoveTo(position.offset, extend);
      placed_ = position.affinity;
    });
    goal_x_ = x;
    ShowCaret();
    if (extend) {
      OfferSelection();
    }
  }

  // Selects on to the pointer of a drag. The view of the area stays, as only time scrolls it
  // further, but what is around the area follows the caret.
  void DragOn() {
    const TextSelection before = editor().selection();
    ApplyInView([this] { DragTo(InView(drag_point_)); });
    if (editor().selection() != before) {
      RevealFocus();
    }
  }

  // How fast a drag past an edge scrolls, in pixels per second, negative upwards. 0 inside, and at
  // the end of the text.
  float DragScrollSpeed() const {
    if (!dragging()) {
      return 0;
    }
    // In the window, for its edges.
    const float pointer = ToWindow(drag_point_).y;
    const Rect box = PlaceInWindow(bounds());
    const float above = PastEdge(-pointer, -box.y, 0);
    const float below = PastEdge(pointer, box.y + box.height, FindRoot()->window_size().height);
    const float past = std::max(above, below);
    if (past <= 0 || (above > 0 ? offset_ <= 0 : offset_ >= MaxOffset())) {
      return 0;
    }
    const float speed = PastEdgeSpeed(past);
    return above > 0 ? -speed : speed;
  }

  // Scrolls by the time since the last frame, and selects on to what came into view.
  void ScrollByDrag(std::chrono::steady_clock::time_point now) {
    const float speed = DragScrollSpeed();
    if (speed == 0) {
      drag_time_.reset();
      return;
    }
    if (ScrollTo(offset_ + (speed * DragStep(drag_time_, now)))) {
      DragOn();
    }
    RequestPaint();
  }

  // Draws what covers the shown text from `begin` to `end`.
  void PaintRange(Painter& painter, const Rect& box, size_t begin, size_t end, Color color) const {
    const Rect clip = ClipBox();
    const float top = clip.y - box.y + offset_;
    for (Rect rect : layout_->SelectionRects(begin, end, top, top + clip.height)) {
      rect.x += box.x;
      rect.y += box.y - offset_;
      painter.DrawRect({.rect = rect, .fill = color});
    }
  }

  void PaintUnderline(Painter& painter, const Rect& box, Color color) const {
    const Rect clip = ClipBox();
    const float top = clip.y - box.y + offset_;
    for (const Rect& rect : layout_->SelectionRects(
           display_->FromPreedit(0), display_->FromPreedit(editor().preedit().size()), top,
           top + clip.height)) {
      const DocumentLine line = layout_->Line(layout_->LineAt(rect.y + (rect.height / 2)));
      painter.DrawRect({.rect = {.x = box.x + rect.x,
                                 .y = box.y + line.baseline + 1 - offset_,
                                 .width = rect.width,
                                 .height = style::kUnderlineWidth},
                        .fill = color});
    }
  }

  void PaintText(Painter& painter, const Rect& box) const {
    const TextRange selected = editor().selected_range();
    // The open menu has the focus of the window, and acts on the selection.
    if ((focused() || menu_open()) && selected.begin != selected.end) {
      PaintRange(painter, box, display_->FromDocument(selected.begin),
                 display_->FromDocument(selected.end), painter.theme().selection);
    }
    const auto& cursor = editor().preedit_cursor();
    if (cursor && cursor->begin != cursor->end) {
      PaintRange(painter, box, display_->FromPreedit(cursor->begin),
                 display_->FromPreedit(cursor->end), painter.theme().selection);
    }
    const Color color = TextColor(painter.theme());
    painter.DrawText(*layout_, {.x = box.x, .y = box.y - offset_}, color);
    if (!editor().preedit().empty()) {
      PaintUnderline(painter, box, color);
    }
  }

  const int rows_;
  const bool tab_indents_;
  Note placeholder_{kStyle};
  float rows_height_ = 0;  // Of `rows_` lines.
  Point drag_point_{};     // Where the pointer of a drag last was.
  std::optional<std::chrono::steady_clock::time_point> drag_time_;  // Of its last frame.
  std::optional<float> goal_x_;  // Where Up and Down started from.
  // What the edit of an Apply chose for `affinity_`.
  std::optional<Affinity> placed_;
  // Which of its two places the caret is at where a line wraps.
  Affinity affinity_ = Affinity::kDownstream;
  // What Update keeps, for the members of TextInputClient too, which are const.
  mutable bool stale_ = true;
  mutable bool reveal_ = false;  // The next Update scrolls to the caret.
  mutable float width_ = 0;      // Of the content box that the text was laid out for.
  mutable float height_ = 0;
  mutable float offset_ = 0;                      // How far the text is scrolled.
  mutable std::optional<DisplayText> display_;    // With a value once `layout_` was asked for.
  mutable std::optional<DocumentLayout> layout_;  // Of `display_`.
  mutable Scrollbar bar_;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> placeholder_effect_;
};

}  // namespace

Element TextArea(TextAreaOptions options) {
  return Element(std::make_unique<TextAreaWidget>(std::move(options)));
}

}  // namespace mimikit
