#include "text/text_editor.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "text/unicode.hpp"

namespace mimikit {
namespace {

// How many steps can be undone.
constexpr size_t kMaxSteps = 200;

// Returns `text` as a document with these lines may have it; see the class comment.
std::string Clean(std::string_view text, LineMode lines, bool digits_only) {
  const DecodedText decoded = DecodeUtf8(text);
  std::string clean;
  clean.reserve(text.size());
  for (size_t i = 0; i < decoded.code_points.size(); ++i) {
    const char32_t c = decoded.code_points[i];
    const size_t begin = decoded.offsets[i];
    if (digits_only) {
      if (c >= '0' && c <= '9') {
        clean += static_cast<char>(c);
      }
      continue;
    }
    if (c == '\n' && i > 0 && decoded.code_points[i - 1] == '\r') {
      continue;  // One line break with the character before it.
    }
    if (IsNewline(c)) {
      clean += lines == LineMode::kSeveral ? '\n' : ' ';
    } else if (c == '\t') {
      clean += ' ';
    } else if (c == 0xFFFD) {
      clean += "\uFFFD";
    } else if (!IsControl(c)) {
      clean += text.substr(begin, decoded.offsets[i + 1] - begin);
    }
  }
  return clean;
}

// The bytes of the paragraph that contains `offset`, without the '\n' that ends it. A '\n' always
// is a boundary of graphemes and words, so only the paragraph concerned needs to be analysed.
TextRange ParagraphAt(std::string_view text, size_t offset) {
  offset = std::min(offset, text.size());
  const size_t before = offset == 0 ? std::string_view::npos : text.rfind('\n', offset - 1);
  return {.begin = before == std::string_view::npos ? 0 : before + 1,
          .end = std::min(text.find('\n', offset), text.size())};
}

std::string_view Part(std::string_view text, TextRange range) {
  return text.substr(range.begin, range.end - range.begin);
}

// The nearest grapheme boundary of `text` at or before `offset`.
size_t FloorGrapheme(std::string_view text, size_t offset) {
  const TextRange paragraph = ParagraphAt(text, offset);
  const std::vector<size_t> boundaries = GraphemeBoundaries(Part(text, paragraph));
  return paragraph.begin +
         *std::prev(std::ranges::upper_bound(boundaries, offset - paragraph.begin));
}

// The word, or what is between two words, that contains `offset`: the last one of the paragraph
// past its end, and nothing in an empty paragraph.
TextRange WordAt(std::string_view text, size_t offset) {
  const TextRange paragraph = ParagraphAt(text, offset);
  TextRange word{.begin = paragraph.begin, .end = paragraph.begin};
  for (const WordSegment& segment : WordSegments(Part(text, paragraph))) {
    word = {.begin = paragraph.begin + segment.begin, .end = paragraph.begin + segment.end};
    if (offset < word.end) {
      break;
    }
  }
  return word;
}

// The start of the last word of `text` that starts before `caret`, or 0.
size_t PreviousWordStart(std::string_view text, size_t caret) {
  for (;;) {
    const TextRange paragraph = ParagraphAt(text, caret);
    std::optional<size_t> start;
    for (const WordSegment& segment : WordSegments(Part(text, paragraph))) {
      if (paragraph.begin + segment.begin >= caret) {
        break;
      }
      if (segment.is_word) {
        start = paragraph.begin + segment.begin;
      }
    }
    if (start || paragraph.begin == 0) {
      return start.value_or(0);
    }
    caret = paragraph.begin - 1;  // The end of the paragraph before.
  }
}

// The end of the first word of `text` that ends after `caret`, or the size of the text.
size_t NextWordEnd(std::string_view text, size_t caret) {
  for (;;) {
    const TextRange paragraph = ParagraphAt(text, caret);
    for (const WordSegment& segment : WordSegments(Part(text, paragraph))) {
      if (segment.is_word && paragraph.begin + segment.end > caret) {
        return paragraph.begin + segment.end;
      }
    }
    if (paragraph.end == text.size()) {
      return text.size();
    }
    caret = paragraph.end + 1;
  }
}

// The bytes between two offsets in either order.
TextRange Between(size_t a, size_t b) { return {.begin = std::min(a, b), .end = std::max(a, b)}; }

}  // namespace

TextEditor::TextEditor(std::string_view text, LineMode lines, bool digits_only)
    : lines_(lines),
      digits_only_(digits_only),
      text_(Clean(text, lines, digits_only)),
      selection_{.cursor = text_.size(), .anchor = text_.size()} {}

TextRange TextEditor::selected_range() const {
  return Between(selection_.cursor, selection_.anchor);
}

std::string_view TextEditor::selected_text() const {
  const TextRange range = selected_range();
  return std::string_view(text_).substr(range.begin, range.end - range.begin);
}

bool TextEditor::SelectionHolds(size_t offset) const {
  const TextRange range = selected_range();
  return range.begin != range.end && offset >= range.begin && offset <= range.end;
}

bool TextEditor::SetText(std::string_view text, const std::optional<TextSelection>& selection) {
  // The document is clean, so what equals it is too. That is how every edit comes back.
  if (text == text_) {
    return false;
  }
  const std::string clean = Clean(text, lines_, digits_only_);
  if (clean == text_) {
    return false;
  }
  const TextSelection after = PrepareSetText(clean, selection);
  const Step step = MakeStep(text_, clean, selection_, after);
  Replace({.begin = step.begin, .end = step.begin + step.removed.size()}, step.inserted, after,
          Kind::kAlone);
  return true;
}

bool TextEditor::AmendText(std::string_view text, const std::optional<TextSelection>& selection) {
  if (text == text_) {
    return false;
  }
  std::string clean = Clean(text, lines_, digits_only_);
  if (clean == text_) {
    return false;
  }
  const TextSelection after = PrepareSetText(clean, selection);
  if (!undo_.empty()) {
    Step& last = undo_.back();
    std::string from = text_;
    from.replace(last.begin, last.inserted.size(), last.removed);
    last = MakeStep(from, clean, last.before, after);
    if (from == clean) {
      undo_.pop_back();
      joinable_ = false;
    }
  }
  if (!redo_.empty()) {
    Step& next = redo_.back();
    std::string to = text_;
    to.replace(next.begin, next.removed.size(), next.inserted);
    next = MakeStep(clean, to, after, next.after);
    if (to == clean) {
      redo_.pop_back();
    }
  }
  text_ = std::move(clean);
  selection_ = after;
  return true;
}

void TextEditor::ForgetHistory() {
  undo_.clear();
  redo_.clear();
  joinable_ = false;
}

TextEditor::Step TextEditor::MakeStep(std::string_view from, std::string_view to,
                                      TextSelection before, TextSelection after) {
  const size_t shorter = std::min(from.size(), to.size());
  size_t begin = 0;
  while (begin < shorter && from[begin] == to[begin]) {
    ++begin;
  }
  begin = FloorCodePoint(from.size() < to.size() ? to : from, begin);
  size_t end = 0;
  while (end < shorter - begin && from[from.size() - end - 1] == to[to.size() - end - 1]) {
    ++end;
  }
  while (!IsCodePointBoundary(from, from.size() - end)) {
    --end;
  }
  return {.begin = begin,
          .removed = std::string(from.substr(begin, from.size() - end - begin)),
          .inserted = std::string(to.substr(begin, to.size() - end - begin)),
          .before = before,
          .after = after};
}

TextSelection TextEditor::PrepareSetText(std::string_view text,
                                         const std::optional<TextSelection>& wanted) {
  preedit_.clear();
  preedit_cursor_.reset();
  if (wanted) {
    return {.cursor = FloorGrapheme(text, wanted->cursor),
            .anchor = FloorGrapheme(text, wanted->anchor)};
  }
  size_t caret = text.size();
  if (selection_.cursor < text_.size()) {
    caret = FloorGrapheme(text, selection_.cursor);
  }
  return {.cursor = caret, .anchor = caret};
}

void TextEditor::Insert(std::string_view text) {
  FinishPreedit();
  const std::string clean = Clean(text, lines_, digits_only_);
  const TextRange range = selected_range();
  if (clean.empty()) {
    return;
  }
  // Typing over a selection starts a step.
  joinable_ = joinable_ && range.begin == range.end;
  const size_t caret = range.begin + clean.size();
  Replace(range, clean, {.cursor = caret, .anchor = caret}, Kind::kTyping);
}

void TextEditor::Paste(std::string_view text) {
  FinishPreedit();
  const std::string clean = Clean(text, lines_, digits_only_);
  if (clean.empty()) {
    return;
  }
  const TextRange range = selected_range();
  const size_t caret = range.begin + clean.size();
  Replace(range, clean, {.cursor = caret, .anchor = caret}, Kind::kAlone);
}

void TextEditor::ReplaceRange(TextRange range, std::string_view text) {
  const std::string clean = Clean(text, lines_, digits_only_);
  if (digits_only_ && clean.empty() && !text.empty()) {
    FinishPreedit();
    return;
  }
  const size_t cursor = selection_.cursor;
  const size_t composed = preedit_.size();
  range = {.begin = FloorCodePoint(text_, std::min(range.begin, range.end)),
           .end = FloorCodePoint(text_, std::max(range.begin, range.end))};
  const bool whole = range.begin == 0 && range.end == text_.size() && !text_.empty();
  if (whole || (range.begin < cursor && cursor < range.end)) {
    preedit_.clear();
    preedit_cursor_.reset();
  } else if (FinishPreedit() && range.begin >= cursor) {
    range = {.begin = range.begin + composed, .end = range.end + composed};
  }
  if (clean == Part(text_, range)) {
    return;
  }
  const auto moved = [&](size_t offset) {
    if (offset >= range.end) {
      return offset - range.end + range.begin + clean.size();
    }
    return offset > range.begin ? range.begin + clean.size() : offset;
  };
  Replace(range, clean, {.cursor = moved(selection_.cursor), .anchor = moved(selection_.anchor)},
          Kind::kAlone);
}

void TextEditor::ReplaceAll(std::string_view text) {
  preedit_.clear();
  preedit_cursor_.reset();
  ReplaceRange({.begin = 0, .end = text_.size()}, text);
}

void TextEditor::Delete(CaretMotion motion) {
  FinishPreedit();
  TextRange range = selected_range();
  Kind kind = Kind::kAlone;
  if (range.begin == range.end) {
    range = Between(selection_.cursor, Destination(motion));
    kind = Kind::kErase;
  }
  if (range.begin != range.end) {
    Replace(range, {}, {.cursor = range.begin, .anchor = range.begin}, kind);
  }
}

void TextEditor::Indent() {
  FinishPreedit();
  if (selected_text().contains('\n')) {
    ShiftLines(false);
    return;
  }
  const TextRange range = selected_range();
  const size_t line = ParagraphAt(text_, range.begin).begin;
  const size_t column =
    GraphemeBoundaries(Part(text_, {.begin = line, .end = range.begin})).size() - 1;
  Paste(std::string(kIndent - (column % kIndent), ' '));
}

void TextEditor::ShiftLines(bool back) {
  FinishPreedit();
  const TextRange range = selected_range();
  const size_t begin = ParagraphAt(text_, range.begin).begin;
  const bool ends_at_start = range.begin < range.end && text_[range.end - 1] == '\n';
  const size_t end = ParagraphAt(text_, ends_at_start ? range.end - 1 : range.end).end;
  std::string shifted;
  TextSelection after = selection_;
  for (size_t line = begin;; ++line) {
    const size_t line_end = std::min(text_.find('\n', line), end);
    const size_t text = std::min(text_.find_first_not_of(' ', line), line_end);
    const size_t old = text - line;
    size_t indent = old;
    if (back) {
      indent = old == 0 ? 0 : (old - 1) / kIndent * kIndent;
    } else if (line < line_end) {
      indent = ((old / kIndent) + 1) * kIndent;
    }
    // What is at the start of a line stays there, and nothing goes to the line before.
    const auto move = [&](size_t from, size_t& to) {
      if (from > line) {
        to = back ? to - std::min(old - indent, from - line) : to + indent - old;
      }
    };
    move(selection_.cursor, after.cursor);
    move(selection_.anchor, after.anchor);
    shifted.append(indent, ' ').append(text_, text, line_end - text);
    if (line_end == end) {
      break;
    }
    shifted += '\n';
    line = line_end;
  }
  if (shifted != Part(text_, {.begin = begin, .end = end})) {
    Replace({.begin = begin, .end = end}, shifted, after, Kind::kAlone);
  }
}

size_t TextEditor::Destination(CaretMotion motion) const {
  const size_t caret = selection_.cursor;
  const TextRange paragraph = ParagraphAt(text_, caret);
  switch (motion) {
    case CaretMotion::kPrevious: {
      if (caret == paragraph.begin) {
        return caret == 0 ? 0 : caret - 1;  // Over the '\n'.
      }
      return FloorGrapheme(text_, caret - 1);
    }
    case CaretMotion::kNext: {
      if (caret == paragraph.end) {
        return std::min(caret + 1, text_.size());
      }
      const std::vector<size_t> boundaries = GraphemeBoundaries(Part(text_, paragraph));
      return paragraph.begin + *std::ranges::upper_bound(boundaries, caret - paragraph.begin);
    }
    case CaretMotion::kPreviousWord:
      return PreviousWordStart(text_, caret);
    case CaretMotion::kNextWord:
      return NextWordEnd(text_, caret);
    case CaretMotion::kStart:
      return 0;
    case CaretMotion::kEnd:
      return text_.size();
  }
  std::unreachable();
}

void TextEditor::Move(CaretMotion motion, bool extend) {
  FinishPreedit();
  const TextRange range = selected_range();
  size_t caret = Destination(motion);
  if (!extend && range.begin != range.end) {
    if (motion == CaretMotion::kPrevious) {
      caret = range.begin;
    } else if (motion == CaretMotion::kNext) {
      caret = range.end;
    }
  }
  selection_ = {.cursor = caret, .anchor = extend ? selection_.anchor : caret};
  joinable_ = false;
}

void TextEditor::MoveTo(size_t offset, bool extend) {
  FinishPreedit();
  const size_t caret = FloorGrapheme(text_, offset);
  selection_ = {.cursor = caret, .anchor = extend ? selection_.anchor : caret};
  joinable_ = false;
}

void TextEditor::Select(TextSelection selection) {
  const size_t cursor = selection_.cursor;
  const size_t composed = preedit_.size();
  const size_t size = text_.size();
  FinishPreedit();
  // The place of the cursor is after the preedit, where the user sees it.
  const auto place = [&](size_t offset) {
    offset = std::min(offset, size);
    return offset >= cursor ? offset + composed : offset;
  };
  MoveTo(place(selection.anchor), false);
  MoveTo(place(selection.cursor), true);
}

void TextEditor::SelectWords(size_t from, size_t to) {
  FinishPreedit();
  const TextRange first = WordAt(text_, from);
  to = std::min(to, text_.size());
  // After the first word, `to` is the end of what is covered, not the start of what follows.
  const bool inside = to >= first.begin && to <= first.end;
  SelectAcross(first, inside ? first : WordAt(text_, to > first.end ? to - 1 : to));
}

void TextEditor::SelectParagraphs(size_t from, size_t to) {
  FinishPreedit();
  SelectAcross(ParagraphAt(text_, from), ParagraphAt(text_, to));
}

void TextEditor::SelectAcross(TextRange first, TextRange last) {
  if (last.begin < first.begin) {
    selection_ = {.cursor = last.begin, .anchor = first.end};
  } else {
    selection_ = {.cursor = std::max(first.end, last.end), .anchor = first.begin};
  }
  joinable_ = false;
}

void TextEditor::SelectAll() {
  FinishPreedit();
  selection_ = {.cursor = text_.size(), .anchor = 0};
  joinable_ = false;
}

bool TextEditor::Undo() {
  FinishPreedit();
  if (undo_.empty()) {
    return false;
  }
  Step step = std::move(undo_.back());
  undo_.pop_back();
  text_.replace(step.begin, step.inserted.size(), step.removed);
  selection_ = step.before;
  redo_.push_back(std::move(step));
  joinable_ = false;
  return true;
}

bool TextEditor::Redo() {
  // A preedit that becomes text is a new change, after which there is nothing to redo.
  FinishPreedit();
  if (redo_.empty()) {
    return false;
  }
  Step step = std::move(redo_.back());
  redo_.pop_back();
  text_.replace(step.begin, step.removed.size(), step.inserted);
  selection_ = step.after;
  undo_.push_back(std::move(step));
  joinable_ = false;
  return true;
}

void TextEditor::ApplyEdit(const TextInputEdit& edit) {
  preedit_.clear();
  preedit_cursor_.reset();
  const std::string commit = Clean(edit.commit, lines_, digits_only_);
  std::string preedit = Clean(edit.preedit, LineMode::kOne, digits_only_);

  const TextRange selected = selected_range();
  const bool replaces = !commit.empty() || !preedit.empty();
  // Shortened to whole code points: the start moves up to the next one, the end down.
  size_t begin = selected.begin - std::min(edit.delete_before, selected.begin);
  while (!IsCodePointBoundary(text_, begin)) {
    ++begin;
  }
  const size_t end =
    FloorCodePoint(text_, selected.end + std::min(edit.delete_after, text_.size() - selected.end));

  if (replaces) {
    if (begin != end || !commit.empty()) {
      joinable_ = joinable_ && selected.begin == selected.end;
      const size_t caret = begin + commit.size();
      Replace({.begin = begin, .end = end}, commit, {.cursor = caret, .anchor = caret},
              Kind::kTyping);
    }
  } else if (begin != selected.begin || end != selected.end) {
    // The selection stays, so it is put back between what goes on both sides of it.
    const std::string kept(selected_text());
    const size_t moved = selected.begin - begin;
    Replace({.begin = begin, .end = end}, kept,
            {.cursor = selection_.cursor - moved, .anchor = selection_.anchor - moved},
            Kind::kTyping);
  }

  // Offsets into a preedit that had to be cleaned mean nothing.
  if (edit.preedit_cursor && preedit == edit.preedit) {
    preedit_cursor_ = Between(FloorCodePoint(preedit, edit.preedit_cursor->begin),
                              FloorCodePoint(preedit, edit.preedit_cursor->end));
  }
  preedit_ = std::move(preedit);
  if (preedit_.empty()) {
    preedit_cursor_.reset();
  }
}

bool TextEditor::FinishPreedit() {
  if (preedit_.empty()) {
    return false;
  }
  const std::string preedit = std::exchange(preedit_, {});
  preedit_cursor_.reset();
  const size_t caret = selection_.cursor + preedit.size();
  Replace({.begin = selection_.cursor, .end = selection_.cursor}, preedit,
          {.cursor = caret, .anchor = caret}, Kind::kTyping);
  return true;
}

void TextEditor::Replace(TextRange range, std::string_view inserted, TextSelection after,
                         Kind kind) {
  if (!joinable_ || !Join(range, inserted, kind)) {
    undo_.push_back({.begin = range.begin,
                     .removed = text_.substr(range.begin, range.end - range.begin),
                     .inserted = std::string(inserted),
                     .before = selection_});
    if (undo_.size() > kMaxSteps) {
      undo_.pop_front();
    }
  }
  undo_.back().after = after;
  redo_.clear();
  text_.replace(range.begin, range.end - range.begin, inserted);
  selection_ = after;
  joinable_ = kind != Kind::kAlone;
  // Typing that was taken back leaves nothing to undo.
  if (undo_.back().removed == undo_.back().inserted) {
    undo_.pop_back();
    joinable_ = false;
  }
}

bool TextEditor::Join(TextRange range, std::string_view inserted, Kind kind) {
  if (undo_.empty() || kind == Kind::kAlone) {
    return false;
  }
  Step& step = undo_.back();
  const size_t step_end = step.begin + step.inserted.size();
  if (range.end < step.begin || range.begin > step_end) {
    return false;
  }
  const bool within = range.begin >= step.begin && range.end <= step_end;
  if (kind == Kind::kErase && !within && !step.inserted.empty()) {
    return false;
  }
  // A word after a space, and anything after a line break, starts a step. Text never has another
  // kind of white space that is typed.
  if (range.begin == step_end && ((step.inserted.ends_with(' ') && !inserted.starts_with(' ')) ||
                                  (step.inserted.ends_with('\n') && !inserted.starts_with('\n')))) {
    return false;
  }
  // What the change removes on either side of the step was there before it.
  const size_t left = step.begin - std::min(range.begin, step.begin);
  const size_t right = std::max(range.end, step_end) - step_end;
  step.removed.insert(0, text_, range.begin, left);
  step.removed.append(text_, step_end, right);
  const size_t from = range.begin + left - step.begin;
  const size_t to = range.end - right - step.begin;
  step.inserted.replace(from, to - from, inserted);
  step.begin -= left;
  return true;
}

}  // namespace mimikit
