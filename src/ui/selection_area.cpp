#include "ui/selection_area.hpp"

#include <algorithm>
#include <memory>
#include <tuple>
#include <utility>

#include "mimikit/widgets.hpp"

namespace mimikit {
namespace {

// The texts in an area, but not in one inside of it.
struct AreaContent {
  std::vector<AreaText*> texts;
  std::vector<size_t> gaps;  // The places in `texts` of those before which others are missing.
  bool gap = false;          // Some are missing before the next text.
};

void Collect(const Widget& widget, AreaContent& content) {
  for (size_t i = 0; i < widget.children().size(); ++i) {
    Widget& child = *widget.children()[i];
    content.gap = content.gap || widget.LeavesOutBefore(i);
    if (AreaText* const text = child.area_text()) {
      if (std::exchange(content.gap, false)) {
        content.gaps.push_back(content.texts.size());
      }
      content.texts.push_back(text);
    }
    if (child.selection_area() == nullptr) {
      Collect(child, content);
    }
  }
}

// Returns the place of the text with this id, or the number of texts.
size_t IndexOf(const std::vector<AreaText*>& texts, uint64_t id) {
  return static_cast<size_t>(
    std::ranges::find(texts, id, [](const AreaText* text) { return text->widget().id(); }) -
    texts.begin());
}

// Selects in `editor` from `anchor` to `cursor`, which are offsets of it.
void SelectBetween(TextEditor& editor, size_t anchor, size_t cursor, SelectionUnit unit) {
  const TextSelection selection{.cursor = cursor, .anchor = anchor};
  if (unit == SelectionUnit::kLetters && editor.selection() == selection) {
    return;  // As most texts of a long selection at each move. Finding the letters costs.
  }
  switch (unit) {
    case SelectionUnit::kWords:
      editor.SelectWords(anchor, cursor);
      break;
    case SelectionUnit::kParagraphs:
      editor.SelectParagraphs(anchor, cursor);
      break;
    default:
      editor.Select(selection);
      break;
  }
}

void SelectNothing(TextEditor& editor) {
  const TextSelection selection = editor.selection();
  if (selection.cursor != selection.anchor) {
    editor.MoveTo(selection.cursor, false);
  }
}

// How far `at` is outside of the range from `begin` on.
float Outside(float at, float begin, float length) {
  return std::max({begin - at, at - (begin + length), 0.0F});
}

}  // namespace

std::vector<AreaText*> SelectionAreaWidget::Texts() {
  AreaContent content;
  Collect(*this, content);
  return std::move(content.texts);
}

void SelectionAreaWidget::Start(AreaText& text, size_t offset, SelectionUnit unit) {
  drag_.reset();
  anchor_ = cursor_ = Spot{.text = text.widget().id(), .offset = offset};
  unit_ = unit;
  Apply();
  RequestPaint();
}

void SelectionAreaWidget::Extend(AreaText& text, size_t offset) {
  drag_.reset();
  if (anchor_) {
    GoOnByLetters(Texts());
  } else {
    anchor_ = Spot{.text = text.widget().id()};
    unit_ = SelectionUnit::kLetters;
  }
  cursor_ = Spot{.text = text.widget().id(), .offset = offset};
  Apply();
  RequestPaint();
}

void SelectionAreaWidget::GoOnByLetters(const std::vector<AreaText*>& texts) {
  if (const size_t from = IndexOf(texts, anchor_->text); from < texts.size()) {
    anchor_->offset = texts[from]->editor().selection().anchor;
  }
  unit_ = SelectionUnit::kLetters;
}

void SelectionAreaWidget::Drag(const AreaText& pressed, Point point) {
  if (!anchor_) {
    return;
  }
  drag_ = PointerDrag{.pressed = pressed.widget().id(), .point = point};
  FollowDrag();
  RequestPaint();
}

void SelectionAreaWidget::FollowDrag() {
  const std::vector<AreaText*> texts = Texts();
  const Point point = drag_->point;
  // The line decides before the place along it, as for a point beside a short paragraph.
  const auto seen = [](const AreaText* text) {
    const Widget& widget = text->widget();
    return widget.ClipInWindow(widget.PlaceInWindow(widget.bounds()));
  };
  const auto distance = [point, seen](const AreaText* text) {
    // One that is scrolled out of its view may be at the place of another in the window.
    const Rect place = seen(text);
    // One that only touches the point is as near as the one that has it.
    return std::tuple(IsEmpty(place), !Contains(place, point),
                      Outside(point.y, place.y, place.height),
                      Outside(point.x, place.x, place.width));
  };
  const auto nearest = std::ranges::min_element(texts, {}, distance);
  if (nearest == texts.end() || !anchor_ || IsEmpty(seen(*nearest))) {
    return;
  }
  cursor_ = Spot{.text = (*nearest)->widget().id(), .offset = (*nearest)->OffsetAtWindow(point)};
  Apply();
}

void SelectionAreaWidget::Move(AreaText& focused, CaretMotion motion) {
  if (!anchor_) {
    Start(focused, focused.editor().selection().cursor, SelectionUnit::kLetters);
  }
  const std::vector<AreaText*> texts = Texts();
  const size_t from = IndexOf(texts, anchor_->text);
  size_t at = IndexOf(texts, cursor_->text);
  if (from == texts.size() || at == texts.size()) {
    Clear();
    return;
  }
  GoOnByLetters(texts);
  TextEditor& editor = texts[at]->editor();
  const size_t before = editor.selection().cursor;
  editor.Move(motion, true);
  size_t offset = editor.selection().cursor;
  if (offset == before) {
    const bool back = motion == CaretMotion::kPrevious || motion == CaretMotion::kPreviousWord;
    if (back && at > 0) {
      --at;
      offset = texts[at]->editor().text().size();
    } else if (!back && at + 1 < texts.size()) {
      ++at;
      offset = 0;
    }
  }
  cursor_ = Spot{.text = texts[at]->widget().id(), .offset = offset};
  Apply();
  RequestPaint();
}

void SelectionAreaWidget::SelectAll() {
  const std::vector<AreaText*> texts = Texts();
  if (texts.empty()) {
    return;
  }
  anchor_ = Spot{.text = texts.front()->widget().id()};
  cursor_ =
    Spot{.text = texts.back()->widget().id(), .offset = texts.back()->editor().text().size()};
  unit_ = SelectionUnit::kLetters;
  Apply();
  RequestPaint();
}

void SelectionAreaWidget::Select(AreaText& text, TextSelection selection) {
  Clear();
  text.editor().Select(selection);  // Keeps it within the text.
  selection = text.editor().selection();
  anchor_ = Spot{.text = text.widget().id(), .offset = selection.anchor};
  cursor_ = Spot{.text = text.widget().id(), .offset = selection.cursor};
  unit_ = SelectionUnit::kLetters;
}

void SelectionAreaWidget::Clear() {
  anchor_.reset();
  cursor_.reset();
  drag_.reset();
  for (AreaText* text : Texts()) {
    SelectNothing(text->editor());
  }
  RequestPaint();
}

bool SelectionAreaWidget::Holds(AreaText& text) const {
  const uint64_t id = text.widget().id();
  return anchor_ &&
         (anchor_->text == id || cursor_->text == id || !text.editor().selected_text().empty());
}

std::string SelectionAreaWidget::SelectedText() {
  if (!anchor_) {
    return {};
  }
  const std::vector<AreaText*> texts = Texts();
  const auto [first, last] =
    std::minmax({IndexOf(texts, anchor_->text), IndexOf(texts, cursor_->text)});
  std::string selected;
  for (size_t i = first; i <= last && i < texts.size(); ++i) {
    if (i > first) {
      selected += '\n';
    }
    selected += texts[i]->editor().selected_text();
  }
  return selected;
}

void SelectionAreaWidget::set_shows(bool shows) {
  if (shows != shows_) {
    shows_ = shows;
    RequestPaint();
  }
}

void SelectionAreaWidget::Apply() {
  AreaContent content;
  Collect(*this, content);
  const std::vector<AreaText*>& texts = content.texts;
  const size_t from = IndexOf(texts, anchor_->text);
  const size_t to = IndexOf(texts, cursor_->text);
  const bool gap = std::ranges::any_of(content.gaps, [from, to](size_t after) {
    return after > std::min(from, to) && after <= std::max(from, to);
  });
  if (from == texts.size() || to == texts.size() || gap) {
    Clear();
    return;
  }
  for (size_t i = 0; i < texts.size(); ++i) {
    TextEditor& editor = texts[i]->editor();
    if (i < std::min(from, to) || i > std::max(from, to)) {
      SelectNothing(editor);
      continue;
    }
    // A text between the two is selected from the end that is nearer to the anchor to the other.
    const size_t size = editor.text().size();
    size_t anchor = 0;
    size_t cursor = size;
    if (to < from) {
      std::swap(anchor, cursor);
    }
    if (i == from) {
      anchor = anchor_->offset;
    }
    if (i == to) {
      cursor = cursor_->offset;
    }
    const bool ends = i == from || i == to;
    SelectBetween(editor, anchor, cursor, ends ? unit_ : SelectionUnit::kLetters);
  }
}

void SelectionAreaWidget::OnArrange(LayoutContext& context) {
  OneChild::OnArrange(context);
  if (!anchor_) {
    return;
  }
  // Texts may have come, gone or moved.
  if (drag_) {
    const std::vector<AreaText*> texts = Texts();
    if (IndexOf(texts, drag_->pressed) == texts.size()) {
      drag_.reset();
    }
  }
  Apply();
}

void SelectionAreaWidget::Paint(Painter& painter) {
  // The views around the texts may have scrolled them.
  if (drag_) {
    FollowDrag();
  }
  OneChild::Paint(painter);
}

Element SelectionArea(Element child) { return SelectionArea({}, std::move(child)); }

Element SelectionArea(SelectionAreaOptions options, Element child) {
  return Element(std::make_unique<SelectionAreaWidget>(std::move(options), std::move(child)));
}

}  // namespace mimikit
