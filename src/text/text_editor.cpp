#include "text/text_editor.hpp"

#include <algorithm>
#include <utility>
#include <vector>

#include "text/unicode.hpp"

namespace mimikit {
namespace {

// How many steps can be undone.
constexpr size_t kMaxSteps = 200;

// Returns `text` as the document may have it; see the class comment.
std::string Clean(std::string_view text) {
  const DecodedText decoded = DecodeUtf8(text);
  std::string clean;
  clean.reserve(text.size());
  for (size_t i = 0; i < decoded.code_points.size(); ++i) {
    const char32_t c = decoded.code_points[i];
    const size_t begin = decoded.offsets[i];
    if (c == '\n' && i > 0 && decoded.code_points[i - 1] == '\r') {
      continue;  // One line break with the character before it.
    }
    if (c == '\t' || IsNewline(c)) {
      clean += ' ';
    } else if (c == 0xFFFD) {
      clean += "\uFFFD";
    } else if (!IsControl(c)) {
      clean += text.substr(begin, decoded.offsets[i + 1] - begin);
    }
  }
  return clean;
}

// The nearest grapheme boundary of `text` at or before `offset`.
size_t FloorGrapheme(std::string_view text, size_t offset) {
  const std::vector<size_t> boundaries = GraphemeBoundaries(text);
  return *std::prev(std::ranges::upper_bound(boundaries, offset));
}

// The bytes between two offsets in either order.
TextRange Between(size_t a, size_t b) { return {.begin = std::min(a, b), .end = std::max(a, b)}; }

}  // namespace

TextEditor::TextEditor(std::string_view text)
    : text_(Clean(text)), selection_{.cursor = text_.size(), .anchor = text_.size()} {}

TextRange TextEditor::selected_range() const {
  return Between(selection_.cursor, selection_.anchor);
}

std::string_view TextEditor::selected_text() const {
  const TextRange range = selected_range();
  return std::string_view(text_).substr(range.begin, range.end - range.begin);
}

bool TextEditor::SetText(std::string_view text) {
  // The document is clean, so what equals it is too. That is how every edit comes back.
  if (text == text_) {
    return false;
  }
  const std::string clean = Clean(text);
  if (clean == text_) {
    return false;
  }
  const TextSelection after = PrepareSetText(clean);
  const Step step = MakeStep(text_, clean, selection_, after);
  Replace({.begin = step.begin, .end = step.begin + step.removed.size()}, step.inserted, after,
          Kind::kAlone);
  return true;
}

bool TextEditor::AmendText(std::string_view text) {
  if (text == text_) {
    return false;
  }
  std::string clean = Clean(text);
  if (clean == text_) {
    return false;
  }
  const TextSelection after = PrepareSetText(clean);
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

TextSelection TextEditor::PrepareSetText(std::string_view text) {
  preedit_.clear();
  preedit_cursor_.reset();
  size_t caret = text.size();
  if (selection_.cursor < text_.size()) {
    caret = FloorGrapheme(text, selection_.cursor);
  }
  return {.cursor = caret, .anchor = caret};
}

void TextEditor::Insert(std::string_view text) {
  FinishPreedit();
  const std::string clean = Clean(text);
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
  const std::string clean = Clean(text);
  if (clean.empty()) {
    return;
  }
  const TextRange range = selected_range();
  const size_t caret = range.begin + clean.size();
  Replace(range, clean, {.cursor = caret, .anchor = caret}, Kind::kAlone);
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

size_t TextEditor::Destination(CaretMotion motion) const {
  const size_t caret = selection_.cursor;
  switch (motion) {
    case CaretMotion::kPrevious: {
      const std::vector<size_t> boundaries = GraphemeBoundaries(text_);
      const auto at = std::ranges::lower_bound(boundaries, caret);
      return at == boundaries.begin() ? 0 : *std::prev(at);
    }
    case CaretMotion::kNext: {
      const std::vector<size_t> boundaries = GraphemeBoundaries(text_);
      const auto after = std::ranges::upper_bound(boundaries, caret);
      return after == boundaries.end() ? text_.size() : *after;
    }
    case CaretMotion::kPreviousWord: {
      size_t start = 0;
      for (const WordSegment& segment : WordSegments(text_)) {
        if (segment.begin >= caret) {
          break;
        }
        if (segment.is_word) {
          start = segment.begin;
        }
      }
      return start;
    }
    case CaretMotion::kNextWord:
      for (const WordSegment& segment : WordSegments(text_)) {
        if (segment.is_word && segment.end > caret) {
          return segment.end;
        }
      }
      return text_.size();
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

void TextEditor::SelectWord(size_t offset) {
  FinishPreedit();
  joinable_ = false;
  // Past the end, the last segment.
  for (const WordSegment& segment : WordSegments(text_)) {
    selection_ = {.cursor = segment.end, .anchor = segment.begin};
    if (offset < segment.end) {
      break;
    }
  }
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
  const std::string commit = Clean(edit.commit);
  std::string preedit = Clean(edit.preedit);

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
  // A word after a space starts a step. Text never has another kind of white space that is typed.
  if (range.begin == step_end && step.inserted.ends_with(' ') && !inserted.starts_with(' ')) {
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
