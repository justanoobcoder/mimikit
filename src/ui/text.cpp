#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "core/input.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_editor.hpp"
#include "text/text_layout.hpp"
#include "ui/context_menu.hpp"
#include "ui/follow.hpp"
#include "ui/follow_color.hpp"
#include "ui/root.hpp"
#include "ui/selection_area.hpp"
#include "ui/style.hpp"
#include "ui/styled_text.hpp"
#include "ui/theme.hpp"
#include "ui/tooltip.hpp"
#include "ui/widget.hpp"
#include "ui/widget_text.hpp"

namespace mimikit {
namespace {

// Returns the part of the free width of a line that goes before its start.
constexpr float PartBefore(TextAlign align) {
  switch (align) {
    case TextAlign::kCenter:
      return 0.5F;
    case TextAlign::kEnd:
      return 1;
    default:
      return 0;
  }
}

// What all kinds of Text share: shaping, wrapping and painting a text. The kind follows what
// the app gives and hands it to Show. `Base` is Widget, or MenuOwner for the kind with a menu.
template <typename Base>
class TextBase : public Base, public WidgetText {
 public:
  float line_height() const override {
    if (!layout_) {
      return 0;
    }
    const TextLine& line = layout_->lines().front();
    return line.ascent + line.descent;
  }

  void Paint(Painter& painter) override {
    if (!layout_) {
      return;
    }
    PaintBackgrounds(painter);
    const TextRange selected = ShownSelection();
    std::optional<Color> selection;
    if (selected.begin < selected.end) {
      selection = SelectionColor(painter);
      PaintSelection(painter, selected, *selection);
    }
    const Color color = color_ ? ResolveMark(painter.theme(), *color_) : painter.text_color();
    const Point origin{.x = this->bounds().x, .y = this->bounds().y};
    if (shown_.decorations.empty() && (!selection || ReadableOn(*selection, color) == color)) {
      painter.DrawText(*layout_, origin, color);
      return;
    }
    std::vector<TextColorRun> runs = ColorRuns(painter.theme(), color);
    if (selection) {
      runs = WithSelection(runs, selected, *selection);
    }
    PaintLines(painter, runs, false);
    painter.DrawText(*layout_, origin, runs);
    PaintLines(painter, runs, true);
  }

  void Describe(AccessibleNode& node) const override { node.name = shown_.text; }

  const WidgetText* accessible_text() const override { return this; }
  const std::string& text() const override { return shown_.text; }
  TextSelection selection() const override { return {}; }
  uint64_t text_revision() const override { return revision_; }

  Rect GetTextBounds(TextRange range) const override {
    Rect all;
    if (!layout_ || outdated_) {
      return all;
    }
    const std::span<const TextLine> lines = layout_->lines();
    for (size_t i = 0; i < lines.size(); ++i) {
      if (range.begin >= lines[i].end || range.end <= lines[i].begin) {
        continue;
      }
      for (const TextSpan& span : layout_->SelectionSpans(range.begin, range.end, i)) {
        all = Unite(all, OnLine(lines[i], span));
      }
    }
    return all;
  }

  // None for an offset that an ellipsis hides.
  TextRange GetLine(size_t offset) const override {
    if (!layout_ || outdated_) {
      return {};
    }
    const std::span<const TextLine> lines = layout_->lines();
    const auto next = std::ranges::upper_bound(lines, offset, {}, &TextLine::begin);
    const TextLine& line = *std::prev(next);
    if (line.cut && offset >= line.end) {
      return {};
    }
    return {.begin = line.begin, .end = line.cut || next == lines.end() ? line.end : next->begin};
  }

  std::optional<size_t> FindLetter(Point point) const override {
    if (!layout_ || outdated_) {
      return std::nullopt;
    }
    const std::span<const TextLine> lines = layout_->lines();
    for (size_t i = 0; i < lines.size(); ++i) {
      for (const TextSpan& span : layout_->SelectionSpans(lines[i].begin, lines[i].end, i)) {
        if (Contains(OnLine(lines[i], span), point)) {
          return layout_->ClusterAt(point.x - this->bounds().x, i);
        }
      }
    }
    return std::nullopt;
  }

 protected:
  explicit TextBase(TextOptions options)
      : Base(Role::kText),
        style_{.font = {.family = std::move(options.family),
                        .weight = options.weight,
                        .italic = options.italic},
               .size = options.size.value_or(style::kTextSize)},
        lines_{.max_lines = options.max_lines,
               .before = PartBefore(options.align),
               .wrap = options.wrap,
               .indent = options.indent,
               .height = options.line_height},
        direction_(options.direction) {
    FollowColor(*this, color_effect_, std::move(options.color), color_);
  }

  // Shows `text` from the next layout on. Shapes nothing: that is done when it is laid out.
  void Show(StyledText text) {
    const bool same_text = text.text == shown_.text;
    if (same_text && text.styles == shown_.styles) {
      if (text.decorations != shown_.decorations || text.links != shown_.links) {
        shown_ = std::move(text);
        if (!outdated_) {
          laid_links_ = shown_.links;
        }
        this->RequestPaint();
      }
      return;
    }
    if (!same_text) {
      ++revision_;
    }
    shown_ = std::move(text);
    outdated_ = true;
    this->RequestLayout();
  }

  // What the app gives as a StyledText. For `clean` and `links` see JoinParts.
  StyledText Styled(const std::string& text, bool clean, bool /*links*/) const {
    return {.text = clean ? TextEditor(text, LineMode::kSeveral).text() : text,
            .styles = {{.style = style_}}};
  }
  StyledText Styled(const std::vector<TextPart>& parts, bool clean, bool links) const {
    return JoinParts(parts, style_, clean, links);
  }

  // Returns what is selected, if that is to be seen now.
  virtual TextRange ShownSelection() const { return {}; }
  // Returns the opaque color to show it with.
  virtual Color SelectionColor(const Painter& painter) const {
    return SelectionOn(painter.theme(), painter.fill());
  }
  // Fills what is `selected` with `fill`, over the backgrounds and below the letters.
  virtual void PaintSelection(Painter& /*painter*/, TextRange /*selected*/, Color /*fill*/) const {}

  // Where `line` is, over the whole width and what runs over it, in the coordinates of bounds().
  Rect Strip(const TextLine& line) const {
    const float left = std::min(line.x, 0.0F);
    const float right = std::max(line.x + line.width, this->bounds().width);
    return {.x = this->bounds().x + left,
            .y = this->bounds().y + line.baseline - line.ascent,
            .width = right - left,
            .height = line.ascent + line.descent};
  }

  const std::vector<TextLink>& links() const { return shown_.links; }
  // Those of the text that layout() is of, which may be an older one until the next layout.
  const std::vector<TextLink>& laid_links() const { return laid_links_; }

  // Whether a part of `link`, one of links(), is not hidden by an ellipsis. True before the layout.
  bool Shows(const TextLink& link) const {
    if (!layout_ || outdated_) {
      return true;
    }
    const auto line = std::ranges::upper_bound(layout_->lines(), link.begin, {}, &TextLine::end);
    return line != layout_->lines().end() && line->begin < link.end;
  }

  // As of the last layout; null if the text cannot be shaped.
  const TextLayout* layout() const { return layout_ ? &*layout_ : nullptr; }

  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    std::optional<float> width;
    if (std::isfinite(constraints.max.width)) {
      width = constraints.max.width;
    }
    Wrap(width, context);
    return layout_ ? layout_->size() : Size{};
  }

  float OnMinWidth(LayoutContext& context) override {
    Prepare(context);
    return prepared_ ? prepared_->MinWidth(lines_) : 0;
  }

  // Lines may run over the edges, and low ones have letters that reach out of them.
  Rect DrawnArea() const override {
    Rect area = this->bounds();
    if (!layout_) {
      return area;
    }
    const std::span<const TextLine> lines = layout_->lines();
    float left = lines.front().x;
    float right = left;
    for (const TextLine& line : lines) {
      left = std::min(left, line.x);
      right = std::max(right, line.x + line.width);
    }
    const Rect first = InkStrip(lines.front());
    const Rect last = InkStrip(lines.back());
    return Unite(area, {.x = area.x + left,
                        .y = first.y,
                        .width = right - left,
                        .height = last.y + last.height - first.y});
  }

  // The width may differ from the one that was measured with.
  void OnArrange(LayoutContext& context) override { Wrap(this->bounds().width, context); }

 private:
  // The strip of `line`, as high as its letters may be if they do not decide how high the line is.
  Rect InkStrip(const TextLine& line) const {
    Rect strip = Strip(line);
    if (lines_.height) {
      const float baseline = this->bounds().y + line.baseline;
      const float top = std::min(strip.y, baseline - layout_->overhang());
      const float bottom = std::max(strip.y + strip.height, baseline + layout_->overhang());
      strip.y = top;
      strip.height = bottom - top;
    }
    return strip;
  }

  // Calls `draw(decoration, line, range)` for each stretch of a line in view that has a decoration
  // for which `wanted` is true, without the spaces that end the line. `line` is its index.
  template <typename Wanted, typename Draw>
  void ForStretches(const Painter& painter, Wanted wanted, Draw draw) const {
    if (std::ranges::none_of(shown_.decorations, wanted)) {
      return;
    }
    const std::span<const TextLine> lines = layout_->lines();
    for (size_t i = 0; i < lines.size(); ++i) {
      const TextLine& line = lines[i];
      if (!painter.Visible(InkStrip(line))) {
        continue;
      }
      size_t end = line.end;
      while (end > line.begin && shown_.text[end - 1] == ' ') {
        --end;
      }
      auto decoration =
        std::ranges::upper_bound(shown_.decorations, line.begin, {}, &TextDecoration::end);
      for (; decoration != shown_.decorations.end() && decoration->begin < end; ++decoration) {
        if (!wanted(*decoration)) {
          continue;
        }
        draw(*decoration, i,
             TextRange{.begin = std::max(decoration->begin, line.begin),
                       .end = std::min(decoration->end, end)});
      }
    }
  }

  void PaintBackgrounds(Painter& painter) const {
    ForStretches(
      painter, [](const TextDecoration& decoration) { return decoration.background.has_value(); },
      [&](const TextDecoration& decoration, size_t line, TextRange range) {
        for (const TextSpan& span : layout_->SelectionSpans(range.begin, range.end, line)) {
          painter.DrawRect({.rect = OnLine(layout_->lines()[line], span),
                            .fill = Resolve(painter.theme(), *decoration.background)});
        }
      });
  }

  // Draws the lines below the letters, or with `through` those across them, in the colors that
  // `runs` gives the letters.
  void PaintLines(Painter& painter, std::span<const TextColorRun> runs, bool through) const {
    ForStretches(
      painter,
      [through](const TextDecoration& decoration) {
        return through ? decoration.strikethrough : decoration.underline;
      },
      [&](const TextDecoration& decoration, size_t line, TextRange range) {
        const float baseline = this->bounds().y + layout_->lines()[line].baseline;
        const float place = through ? -style::kStrikethroughRise : style::kUnderlineDrop;
        // The last run that begins at the range or before it.
        auto run = std::prev(std::ranges::upper_bound(runs, range.begin, {}, &TextColorRun::begin));
        while (range.begin < range.end) {
          const Color color = run->color;
          const size_t end = ++run == runs.end() ? range.end : std::min(run->begin, range.end);
          for (const TextSpan& span : layout_->SelectionSpans(range.begin, end, line)) {
            painter.DrawRect(
              {.rect = {.x = this->bounds().x + span.left,
                        .y = baseline + (place * decoration.size),
                        .width = span.right - span.left,
                        .height = painter.Thickness(style::kTextLineWidth * decoration.size)},
               .fill = color});
          }
          range.begin = end;
        }
      });
  }

  // Returns the colors of the letters, which have `color` where nothing else is said.
  std::vector<TextColorRun> ColorRuns(const Theme& theme, Color color) const {
    std::vector<TextColorRun> runs{{.color = color}};
    for (const TextDecoration& decoration : shown_.decorations) {
      if (decoration.color) {
        // It may begin where the one before has ended.
        if (runs.back().begin == decoration.begin) {
          runs.pop_back();
        }
        runs.push_back({.begin = decoration.begin, .color = ResolveMark(theme, *decoration.color)});
        runs.push_back({.begin = decoration.end, .color = color});
      }
    }
    return runs;
  }

  // Returns `runs` with colors that can be read on `fill` where the text is `selected`.
  static std::vector<TextColorRun> WithSelection(const std::vector<TextColorRun>& runs,
                                                 TextRange selected, Color fill) {
    std::vector<TextColorRun> result;
    const auto add = [&result](size_t begin, Color color) {
      if (result.empty() || result.back().color != color) {
        result.push_back({.begin = begin, .color = color});
      }
    };
    for (size_t i = 0; i < runs.size(); ++i) {
      const auto [begin, color] = runs[i];
      const size_t end =
        i + 1 < runs.size() ? runs[i + 1].begin : std::numeric_limits<size_t>::max();
      if (begin < selected.begin || begin >= selected.end) {
        add(begin, color);
      }
      if (begin < selected.end && end > selected.begin) {
        add(std::max(begin, selected.begin), ReadableOn(fill, color));
        if (end > selected.end) {
          add(selected.end, color);
        }
      }
    }
    return result;
  }

  // Where `span` of `line` is, in the coordinates of bounds().
  Rect OnLine(const TextLine& line, const TextSpan& span) const {
    return {.x = this->bounds().x + span.left,
            .y = this->bounds().y + line.baseline - line.ascent,
            .width = span.right - span.left,
            .height = line.ascent + line.descent};
  }

  // Makes `prepared_` show `shown_`. Leaves it empty if the text cannot be shaped.
  void Prepare(LayoutContext& context) {
    if (outdated_) {
      outdated_ = false;
      laid_links_ = shown_.links;
      prepared_.reset();
      layout_.reset();
      auto prepared = PreparedText::Create(context.shaper, shown_.text, shown_.styles, direction_);
      if (prepared) {
        prepared_.emplace(*std::move(prepared));
      } else {
        context.error = std::move(prepared).error();
      }
    }
  }

  // Makes `layout_` the text wrapped at `width`. Leaves it empty if the text cannot be shaped.
  void Wrap(std::optional<float> width, LayoutContext& context) {
    Prepare(context);
    if (prepared_ && (!layout_ || width != wrapped_at_)) {
      layout_ = prepared_->Wrap(width, lines_);
      wrapped_at_ = width;
    }
  }

  const TextStyle style_;  // Where the app gives a part no other.
  const LineOptions lines_;
  const TextDirection direction_;
  StyledText shown_;
  std::vector<TextLink> laid_links_;
  uint64_t revision_ = 0;             // Counts the texts.
  std::optional<ThemedColor> color_;  // The one of the app; without it, that of the theme.
  bool outdated_ = true;              // `prepared_` does not show `shown_`.
  std::optional<PreparedText> prepared_;
  std::optional<TextLayout> layout_;
  std::optional<float> wrapped_at_;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> color_effect_;
};

class TextWidget final : public TextBase<Widget> {
 public:
  // `T` is a string or the parts of a RichText.
  template <typename T>
  TextWidget(Prop<T> text, TextOptions options) : TextBase(std::move(options)) {
    Follow(text_effect_, std::move(text),
           [this](const T& value) { Show(Styled(value, false, false)); });
  }

 private:
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> text_effect_;
};

// A Text whose letters can be selected, or that has links, or both. For the selection, a
// TextEditor, of which nothing is edited, has the document; what is shown is its text, so that
// offsets are the same in both. Without `selectable` it stays empty. In a SelectionArea, that has
// the say over what the editor selects.
class InteractiveText final : public TextBase<MenuOwner>, public AreaText {
 public:
  // `T` is a string or the parts of a RichText.
  template <typename T>
  InteractiveText(Prop<T> text, const TextOptions& options,
                  std::function<void(const std::string&)> on_link = {},
                  LinkTooltip link_tooltip = {})
      : TextBase(options),
        selectable_(options.selectable),
        on_link_(std::move(on_link)),
        link_tooltip_(std::move(link_tooltip)) {
    Follow(text_effect_, std::move(text),
           [this](const T& value) { SetText(Styled(value, selectable_, on_link_ != nullptr)); });
  }

  // For the keys that act on the selection, after a press. Tab would be of no use for these, and a
  // new dialog is not to start on its message, so it only stops at links.
  bool focusable() const override { return selectable_ || !links().empty(); }
  bool tab_stop() const override { return FindLink(0, false).has_value(); }
  bool drags() const override { return selectable_; }
  CursorShape cursor(Point point) const override {
    if (!(dragging_ && moved_) && LinkAt(point)) {
      return CursorShape::kPointer;
    }
    return selectable_ ? CursorShape::kText : CursorShape::kDefault;
  }

  // Beside its links, a text that cannot be selected leaves the pointer to what is around it, as
  // the row of a list, like one without links.
  Widget* HitTest(Point point) override {
    return selectable_ || LinkAt(point) ? TextBase::HitTest(point) : nullptr;
  }

  std::optional<LinkSpot> LinkSpotAt(Point point) const override {
    const std::optional<size_t> link = LinkAt(point);
    if (!link) {
      return std::nullopt;
    }
    LinkSpot spot{.link = *link, .target = links()[*link].target, .area = bounds()};
    // Only of the line under the pointer: a link may go over all of a long text.
    std::vector<Rect> areas;
    AddLinkAreas(laid_links()[*link], LineAt(point), areas);
    for (const Rect& area : areas) {
      if (Contains(area, point)) {
        spot.area = area;
      }
    }
    return spot;
  }
  std::unique_ptr<Widget> TooltipOfLink(const std::string& target) const override {
    return MakeLinkTooltip(link_tooltip_, target);
  }

  TextSelection selection() const override { return editor_.selection(); }
  // Compares with the selection when it was last asked for, as much here moves that.
  uint64_t text_revision() const override {
    if (editor_.selection() != counted_) {
      counted_ = editor_.selection();
      ++selections_;
    }
    return TextBase::text_revision() + selections_;
  }

  // The start of the link with the focus, or else where the cursor of the selection is, as high as
  // its line. The text may be far higher than the view it is in.
  Rect FocusArea() const override {
    if (layout() == nullptr) {
      return bounds();
    }
    if (link_) {
      const std::vector<Rect> areas = LinkAreas(links()[*link_]);
      return areas.empty() ? bounds() : areas.front();
    }
    const std::span<const TextLine> lines = layout()->lines();
    const size_t cursor = editor_.selection().cursor;
    size_t at = 0;
    while (at + 1 < lines.size() && lines[at].end < cursor) {
      ++at;
    }
    const TextLine& line = lines[at];
    const float x = std::clamp(layout()->CaretX(cursor, at), 0.0F, bounds().width);
    return {.x = bounds().x + x,
            .y = bounds().y + line.baseline - line.ascent,
            .width = 1,
            .height = line.ascent + line.descent};
  }

  void OnPointer(const PointerEvent& event) override {
    const bool primary = event.button == PointerButton::kPrimary;
    if (event.action == PointerAction::kPress && primary) {
      FocusLink(LinkAt(event.position));
      // The second click of a double click selects a word, and Shift extends the selection.
      pressed_link_ = event.clicks <= 1 && !event.modifiers.shift ? link_ : std::nullopt;
    } else if (event.action == PointerAction::kLeave) {
      pressed_link_.reset();
    }
    if (selectable_) {
      Drag(event);
    }
    if (event.action == PointerAction::kRelease && primary) {
      const std::optional<size_t> pressed = std::exchange(pressed_link_, std::nullopt);
      if (pressed && !moved_ && LinkAt(event.position) == pressed) {
        OpenLink(*pressed);
      }
    }
  }

  void OnTabFocus(bool backwards) override {
    link_ = FindLink(backwards ? links().size() : 0, backwards);
  }

  // Goes on from the link with the focus, or else from the cursor that a press has left.
  bool MoveFocusWithin(bool backwards) override {
    const size_t cursor = editor_.selection().cursor;
    const auto after = static_cast<size_t>(
      std::ranges::lower_bound(links(), cursor, {}, &TextLink::begin) - links().begin());
    const size_t next = link_ ? *link_ + 1 : after;
    const std::optional<size_t> found =
      FindLink(backwards ? link_.value_or(after) : next, backwards);
    if (!found) {
      return false;
    }
    link_ = found;
    return true;
  }

  // Only the keys that act on the selection are taken, so that shortcuts, Escape and scrolling
  // still work.
  bool OnKey(const KeyEvent& event) override {
    const KeyModifiers& held = event.modifiers;
    if (!event.pressed || held.alt || held.super) {
      return false;
    }
    if (event.key == Key::kEnter && link_ && !held.control && !held.shift) {
      if (!event.repeated) {
        OpenLink(*link_);
      }
      return true;
    }
    if (!selectable_) {
      return false;
    }
    if (event.key == Key::kLeft || event.key == Key::kRight) {
      if (!held.shift) {
        return false;
      }
      const bool left = event.key == Key::kLeft;
      const CaretMotion by_letter = left ? CaretMotion::kPrevious : CaretMotion::kNext;
      const CaretMotion by_word = left ? CaretMotion::kPreviousWord : CaretMotion::kNextWord;
      const CaretMotion motion = held.control ? by_word : by_letter;
      FocusLink(std::nullopt);  // The keys are for the selection now.
      if (SelectionAreaWidget* const area = FindArea()) {
        area->Move(*this, motion);
      } else {
        editor_.Move(motion, true);
      }
      OfferSelection();
      RevealFocus();
      RequestPaint();
      return true;
    }
    if (!held.control || held.shift) {
      return false;
    }
    if (event.key == Key::kA) {
      SelectAll();
      return true;
    }
    return event.key == Key::kC && Copy();
  }

  // The menu of the text comes before that of a ContextMenu around it, as for a TextField.
  bool OnContextMenu(ContextRequest& request) override {
    if (request.by_pointer) {
      FocusLink(LinkAt(FromWindow({.x = request.anchor.x, .y = request.anchor.y})));
    }
    if (!selectable_ && !link_) {
      return false;
    }
    if (request.by_pointer && selectable_) {
      const size_t offset = OffsetAt(FromWindow({.x = request.anchor.x, .y = request.anchor.y}));
      if (!editor_.SelectionHolds(offset)) {
        StartAt(offset, SelectionUnit::kLetters);
        RequestPaint();
      }
    }
    OpenMenu(MenuItems(), request.anchor);
    return true;
  }
  bool has_context_menu() const override { return selectable_ || !links().empty(); }

  bool OnAction(const AccessibleAction& action) override {
    if (!selectable_ || action.kind != AccessibleAction::Kind::kSetSelection) {
      return false;
    }
    if (SelectionAreaWidget* const area = FindArea()) {
      area->Select(*this, action.selection);
    } else {
      editor_.Select(action.selection);
    }
    RequestPaint();
    return true;
  }

  std::vector<AccessibleNode> DescribeParts() const override {
    std::vector<AccessibleNode> parts;
    parts.reserve(links().size());
    for (size_t i = 0; i < links().size(); ++i) {
      const TextRange range{.begin = links()[i].begin, .end = links()[i].end};
      parts.push_back({.role = Role::kLink,
                       .name = text().substr(range.begin, range.end - range.begin),
                       .states = {.focusable = true, .focused = link_ == i},
                       .bounds = GetTextBounds(range),
                       .clickable = true,
                       .link = AccessibleLink{.range = range, .target = links()[i].target}});
    }
    return parts;
  }

  bool OnPartAction(size_t part, const AccessibleAction& action) override {
    if (action.kind == AccessibleAction::Kind::kFocus) {
      FocusLink(part);
      return true;
    }
    if (action.kind != AccessibleAction::Kind::kClick) {
      return false;
    }
    OpenLink(part);
    return true;
  }

  void OnFocusChange(bool focused, bool ring) override {
    // In a new dialog, which nothing but this tells. Not when the window gets the focus back.
    if (ring && !std::exchange(had_ring_, true) && !link_) {
      link_ = FindLink(0, false);
    }
    if (focused != focused_ || ring != ring_) {
      focused_ = focused;
      ring_ = ring;
      RequestPaint();
    }
    TellArea();
  }

  void OnPopupClosed() override {
    TextBase::OnPopupClosed();
    TellArea();
  }

  AreaText* area_text() override { return selectable_ ? this : nullptr; }
  const Widget& widget() const override { return *this; }
  TextEditor& editor() override { return editor_; }
  size_t OffsetAtWindow(Point point) const override { return OffsetAt(FromWindow(point)); }

  // Not for a press that stays where it was, which may be at the edge of a view by chance. In a
  // SelectionArea, the views scroll up to the end of that.
  bool scrolls_at_edges() const override { return dragging_ && moved_ && FindArea() == nullptr; }
  bool scrolls_only_past_edges() const override { return true; }

  void Paint(Painter& painter) override {
    // A view around the text may have scrolled it.
    if (scrolls_at_edges()) {
      DragTo(FromWindow(pointer_));
    }
    TextBase::Paint(painter);
    if (ring_ && link_ && layout() != nullptr) {
      for (const Rect& area : LinkAreas(links()[*link_])) {
        if (painter.Visible(area)) {
          painter.DrawRingAround(area, style::kLinkRingRadius);
        }
      }
    }
  }

 protected:
  void OnArrange(LayoutContext& context) override {
    TextBase::OnArrange(context);
    if (link_ && !Shows(links()[*link_])) {
      link_.reset();  // Less room has hidden it.
    }
  }

  TextRange ShownSelection() const override {
    // The open menu has the focus of the window, and acts on the selection.
    const SelectionAreaWidget* const area = FindArea();
    const bool shows = area != nullptr ? area->shows() : focused_ || menu_open();
    return shows ? editor_.selected_range() : TextRange{};
  }

  Color SelectionColor(const Painter& painter) const override {
    const SelectionAreaWidget* const area = FindArea();
    if (area == nullptr || !area->color()) {
      return TextBase::SelectionColor(painter);
    }
    const Theme& theme = painter.theme();
    Color color = Resolve(theme, *area->color());
    const float part = std::exchange(color.alpha, 1.0F);
    return Mix(painter.fill().value_or(theme.background), color, part);
  }

  void PaintSelection(Painter& painter, TextRange selected, Color fill) const override {
    const std::span<const TextLine> lines = layout()->lines();
    for (size_t i = 0; i < lines.size(); ++i) {
      const TextLine& line = lines[i];
      const Rect strip = Strip(line);
      // Finding the letters of a line costs, so not for one that is scrolled away.
      if (selected.end <= line.begin || selected.begin > line.end || !painter.Visible(strip)) {
        continue;
      }
      if (selected.begin < line.end) {
        for (const TextSpan& span : layout()->SelectionSpans(selected.begin, selected.end, i)) {
          Highlight(painter, strip, span, fill);
        }
        // The ellipsis has the color of the letter before it, so also what lies behind that.
        if (line.cut && line.end > line.begin && selected.end >= line.end) {
          Highlight(painter, strip, EllipsisSpan(line), fill);
        }
      }
      // Not after the last line in view, also where `max_lines` cut the text there.
      if (i + 1 < lines.size() && selected.end > line.end && editor_.text()[line.end] == '\n') {
        // Moved inside: the widest line has no room beside it.
        TextSpan stub = BreakSpan(line);
        const float left = strip.x - bounds().x;
        const float shift =
          std::max(std::min(left + strip.width - stub.right, 0.0F), left - stub.left);
        stub.left += shift;
        stub.right += shift;
        Highlight(painter, strip, stub, fill);
      }
    }
  }

 private:
  // Shows `value`, whose text is clean. A new text has nothing selected, and a drag on the old one
  // is over. New styles alone keep the selection.
  void SetText(StyledText value) {
    // A link keeps the focus and the press only as long as it is the same one. It may move, as
    // behind a number that counts.
    for (std::optional<size_t>* const link : {&link_, &pressed_link_}) {
      if (*link && !IsSameLink(**link, links(), value.links)) {
        link->reset();
      }
    }
    if (selectable_ && value.text != editor_.text()) {
      if (SelectionAreaWidget* const area = FindArea()) {
        if (area->Holds(*this)) {
          area->Clear();
        }
        if (dragging_) {
          area->EndDrag();
        }
      }
      editor_ = TextEditor(value.text, LineMode::kSeveral);
      editor_.Move(CaretMotion::kStart, false);  // Where Shift and a first press select from.
      dragging_ = false;
    }
    Show(std::move(value));
  }

  // Whether the link at `index` is there in both, with the same target.
  static bool IsSameLink(size_t index, const std::vector<TextLink>& before,
                         const std::vector<TextLink>& after) {
    return index < before.size() && index < after.size() &&
           before[index].target == after[index].target;
  }

  // Returns the first link from index `from` on that the user can see, or with `backwards` the last
  // one before it.
  std::optional<size_t> FindLink(size_t from, bool backwards) const {
    while (backwards ? from > 0 : from < links().size()) {
      const size_t at = backwards ? --from : from++;
      if (Shows(links()[at])) {
        return at;
      }
    }
    return std::nullopt;
  }

  // Makes `link` the one that the keys are for.
  void FocusLink(std::optional<size_t> link) {
    if (link == link_) {
      return;
    }
    link_ = link;
    if (ring_) {
      RequestPaint();
    } else {
      AccessibleChanged();
    }
  }

  // Returns the SelectionArea that this text is in, or null.
  SelectionAreaWidget* FindArea() const {
    for (Widget* widget = selectable_ ? parent() : nullptr; widget != nullptr;
         widget = widget->parent()) {
      if (SelectionAreaWidget* const area = widget->selection_area()) {
        return area;
      }
    }
    return nullptr;
  }

  // Tells it whether to show the selection.
  void TellArea() const {
    if (SelectionAreaWidget* const area = FindArea()) {
      area->set_shows(focused_ || menu_open());
    }
  }

  // Selects what `unit` says at `offset`, and for a drag on from there.
  void StartAt(size_t offset, SelectionUnit unit) {
    unit_drag_.reset();
    if (SelectionAreaWidget* const area = FindArea()) {
      area->Start(*this, offset, unit);
    } else if (unit == SelectionUnit::kLetters) {
      editor_.MoveTo(offset, false);
    } else {
      unit_drag_.emplace().Start(editor_, unit == SelectionUnit::kParagraphs, offset);
    }
  }

  // Selects by a drag, whose events these are.
  void Drag(const PointerEvent& event) {
    const bool primary = event.button == PointerButton::kPrimary;
    if (event.action == PointerAction::kPress && primary) {
      StartDrag(event);
    } else if (event.action == PointerAction::kMove && dragging_) {
      const TextSelection before = editor_.selection();
      DragOn(event.position);
      // A frame also has the views around scroll, if the pointer is at their edge.
      if (moved_ || editor_.selection() != before) {
        RequestPaint();
      }
    } else if (event.action == PointerAction::kRelease && primary && dragging_) {
      // The pointer may have gone on since its last move.
      const TextSelection before = editor_.selection();
      DragOn(event.position);
      if (editor_.selection() != before) {
        RequestPaint();
      }
      EndDrag();
    } else if (event.action == PointerAction::kLeave) {
      EndDrag();
    }
  }

  // Returns the index of the link whose letters `point` is on, in the coordinates of bounds(). None
  // if the user sees a link there that is gone by now.
  std::optional<size_t> LinkAt(Point point) const {
    if (laid_links().empty() || layout() == nullptr) {
      return std::nullopt;
    }
    const size_t at = LineAt(point);
    const TextLine& line = layout()->lines()[at];
    Rect letters = Strip(line);
    letters.x = bounds().x + line.x;
    letters.width = line.width;
    if (!Contains(letters, point)) {
      return std::nullopt;
    }
    const size_t offset = layout()->ClusterAt(point.x - bounds().x, at);
    const auto link = std::ranges::upper_bound(laid_links(), offset, {}, &TextLink::end);
    if (link == laid_links().end() || link->begin > offset) {
      return std::nullopt;
    }
    const auto index = static_cast<size_t>(link - laid_links().begin());
    return IsSameLink(index, laid_links(), links()) ? std::optional(index) : std::nullopt;
  }

  // Returns where the letters of `link` are, a rect for each stretch of a line. Needs a layout.
  std::vector<Rect> LinkAreas(const TextLink& link) const {
    std::vector<Rect> areas;
    for (size_t i = 0; i < layout()->lines().size(); ++i) {
      AddLinkAreas(link, i, areas);
    }
    return areas;
  }

  // Adds those on the line at index `at`.
  void AddLinkAreas(const TextLink& link, size_t at, std::vector<Rect>& areas) const {
    const TextLine& line = layout()->lines()[at];
    if (link.begin >= line.end || link.end <= line.begin) {
      return;
    }
    for (const TextSpan& span : layout()->SelectionSpans(link.begin, link.end, at)) {
      Rect area = Strip(line);
      area.x = bounds().x + span.left;
      area.width = span.right - span.left;
      areas.push_back(area);
    }
  }

  void OpenLink(size_t link) const {
    // The handler may change the text.
    const std::string target = links()[link].target;
    on_link_(target);
  }

  // Returns the index of the line at the height of `point`, in the coordinates of bounds(), or of
  // the first or last one. Needs a layout.
  size_t LineAt(Point point) const {
    const std::span<const TextLine> lines = layout()->lines();
    size_t at = 0;
    while (at + 1 < lines.size() &&
           point.y - bounds().y >= lines[at].baseline + lines[at].descent) {
      ++at;
    }
    return at;
  }

  // Returns the caret offset nearest to `point` on that line.
  size_t OffsetAt(Point point) const {
    return layout() == nullptr ? editor_.selection().cursor
                               : layout()->OffsetAt(point.x - bounds().x, LineAt(point));
  }

  // Returns the offset where the letter at `point` starts.
  size_t LetterAt(Point point) const {
    return layout() == nullptr ? editor_.selection().cursor
                               : layout()->ClusterAt(point.x - bounds().x, LineAt(point));
  }

  void StartDrag(const PointerEvent& press) {
    dragging_ = true;
    moved_ = false;
    press_ = ToWindow(press.position);
    by_unit_ = press.clicks > 1;
    if (press.clicks == 2) {
      StartAt(LetterAt(press.position), SelectionUnit::kWords);
    } else if (press.clicks >= 3) {
      StartAt(OffsetAt(press.position), SelectionUnit::kParagraphs);
    } else if (!press.modifiers.shift) {
      StartAt(OffsetAt(press.position), SelectionUnit::kLetters);
    } else if (SelectionAreaWidget* const area = FindArea()) {
      area->Extend(*this, OffsetAt(press.position));
    } else {
      unit_drag_.reset();
      editor_.MoveTo(OffsetAt(press.position), true);
    }
    RequestPaint();
  }

  // Takes a new place of the pointer in a drag, and selects on to it. Without words or paragraphs
  // to hold on to, only once it has moved enough to be a drag: a click may shake.
  void DragOn(Point point) {
    // In the window, as the text may scroll below a resting pointer.
    pointer_ = ToWindow(point);
    moved_ =
      moved_ || std::hypot(pointer_.x - press_.x, pointer_.y - press_.y) >= style::kDragThreshold;
    if (moved_) {
      FocusLink(std::nullopt);  // This selects, so Enter is not to open a link that it began on.
    }
    if (moved_ || by_unit_) {
      DragTo(point);
    }
  }

  void DragTo(Point point) {
    if (SelectionAreaWidget* const area = FindArea()) {
      area->Drag(*this, ToWindow(point));
    } else if (unit_drag_) {
      unit_drag_->ExtendTo(editor_, OffsetAt(point));
    } else {
      editor_.MoveTo(OffsetAt(point), true);
    }
  }

  void EndDrag() {
    if (std::exchange(dragging_, false)) {
      if (SelectionAreaWidget* const area = FindArea()) {
        area->EndDrag();
      }
      OfferSelection();
    }
  }

  // Lets the middle button paste what is selected, if anything is.
  void OfferSelection() { CopyTo(ClipboardKind::kPrimary); }

  // All of the text or of those in the SelectionArea, also what `max_lines` hides.
  void SelectAll() {
    if (SelectionAreaWidget* const area = FindArea()) {
      area->SelectAll();
    } else {
      editor_.SelectAll();
    }
    OfferSelection();
    RequestPaint();
  }

  // Returns whether there was a selection, which is now in the clipboard.
  bool Copy() { return CopyTo(ClipboardKind::kClipboard); }

  bool CopyTo(ClipboardKind kind) {
    SelectionAreaWidget* const area = FindArea();
    if (area == nullptr) {
      return CopySelection(editor_, kind);
    }
    std::string selected = area->SelectedText();
    if (selected.empty()) {
      return false;
    }
    SetClipboard(kind, std::move(selected));
    return true;
  }

  std::vector<MenuItem> MenuItems() {
    const TextMenuLabels& labels = FindRoot()->text_menu();  // The request came through it.
    std::vector<MenuItem> items;
    if (link_) {
      items.push_back(
        {.label = labels.copy_link, .on_click = [this, link = links()[*link_].target] {
           SetClipboard(ClipboardKind::kClipboard, link);
         }});
    }
    if (selectable_) {
      SelectionAreaWidget* const area = FindArea();
      const bool nothing =
        area != nullptr ? area->SelectedText().empty() : editor_.selected_text().empty();
      items.push_back({.label = labels.copy, .on_click = [this] { Copy(); }, .disabled = nothing});
      items.push_back(
        {.label = labels.select_all,
         .on_click = [this] { SelectAll(); },
         .disabled = area == nullptr && editor_.selected_text().size() == editor_.text().size(),
         .separator_before = true});
    }
    return items;
  }

  // Returns where the ellipsis of `line` is, a cut one. Its run stands for no byte.
  static TextSpan EllipsisSpan(const TextLine& line) {
    float left = line.runs_x;
    for (const ShapedRun& run : line.runs) {
      if (run.begin == run.end) {
        return {.left = left, .right = left + run.advance};
      }
      left += run.advance;
    }
    return {};
  }

  // Fills the part of `span`, relative to the left of the text, that is within `strip`, a line of
  // bounds(): spaces that hang at the end of a line reach past it.
  void Highlight(Painter& painter, const Rect& strip, const TextSpan& span, Color fill) const {
    const float left = std::max(bounds().x + span.left, strip.x);
    const float right = std::min(bounds().x + span.right, strip.x + strip.width);
    if (left < right) {
      painter.DrawRect(
        {.rect = {.x = left, .y = strip.y, .width = right - left, .height = strip.height},
         .fill = fill});
    }
  }

  const bool selectable_;
  const std::function<void(const std::string&)> on_link_;  // Null for a text without links.
  const LinkTooltip link_tooltip_;
  std::optional<size_t> link_;          // The one of links() that Enter opens.
  std::optional<size_t> pressed_link_;  // The one that the button went down on.
  bool ring_ = false;                   // Shows which one `link_` is.
  bool had_ring_ = false;
  TextEditor editor_{LineMode::kSeveral};
  std::optional<UnitDrag> unit_drag_;  // None for a drag by letters, and in a SelectionArea.
  bool by_unit_ = false;               // The drag is by words or paragraphs.
  bool dragging_ = false;
  bool moved_ = false;    // The pointer has moved far enough for the press to be a drag.
  Point press_{};         // Where the button went down, in the window.
  Point pointer_{};       // Where the pointer was last in a drag, in the window.
  bool focused_ = false;  // With the window.
  mutable TextSelection counted_{};
  mutable uint64_t selections_ = 0;  // How often that was another one.
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> text_effect_;
};

}  // namespace

Element Text(Prop<std::string> text, TextOptions options) {
  if (options.selectable) {
    return Element(std::make_unique<InteractiveText>(std::move(text), options));
  }
  return Element(std::make_unique<TextWidget>(std::move(text), std::move(options)));
}

Element RichText(Prop<std::vector<TextPart>> parts, RichTextOptions options) {
  if (options.text.selectable || options.on_link) {
    return Element(std::make_unique<InteractiveText>(
      std::move(parts), options.text, std::move(options.on_link), std::move(options.link_tooltip)));
  }
  return Element(std::make_unique<TextWidget>(std::move(parts), std::move(options.text)));
}

}  // namespace mimikit
