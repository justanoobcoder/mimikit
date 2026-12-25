#ifndef MIMIKIT_TEXT_TEXT_EDITOR_HPP_
#define MIMIKIT_TEXT_TEXT_EDITOR_HPP_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

#include "core/text_input.hpp"

namespace mimikit {

// Where a key moves the caret, in the order of the text rather than on the screen.
enum class CaretMotion : uint8_t {
  kPrevious,  // By grapheme clusters.
  kNext,
  kPreviousWord,  // To the start of a word.
  kNextWord,      // To the end of a word.
  kStart,
  kEnd,
};

// How many lines a document may have.
enum class LineMode : uint8_t {
  kOne,
  kSeveral,  // Paragraphs separated by '\n'.
};

// Text being edited: the document, its selection, the preedit of an input method and the undo
// history. Knows nothing about fonts, widgets or the platform.
//
// The document is always valid UTF-8 without control characters, except that with several lines it
// has '\n' as its only line break. Whatever goes in has its tabs turned into spaces, other control
// characters left out, and invalid bytes replaced by U+FFFD. A line break, "\r\n" counting as one,
// becomes '\n', or a space in a document of one line. A preedit is always one line.
//
// A document of digits only has '0' to '9' and leaves out all else. Text of which nothing is left
// does not even replace what is selected.
//
// Every function but ApplyEdit, SetText and AmendText first ends a composition by making the
// preedit part of the document, where the user sees it. ReplaceRange and ReplaceAll may drop it
// instead.
class TextEditor {
 public:
  TextEditor() = default;
  explicit TextEditor(LineMode lines) : lines_(lines) {}
  // Starts with `text`, cleaned, the caret at its end and nothing to undo.
  explicit TextEditor(std::string_view text, LineMode lines = LineMode::kOne,
                      bool digits_only = false);

  const std::string& text() const { return text_; }
  bool digits_only() const { return digits_only_; }
  TextSelection selection() const { return selection_; }
  // The selected bytes, with begin <= end.
  TextRange selected_range() const;
  std::string_view selected_text() const;
  // Whether something is selected and `offset` is in it or at one of its ends.
  bool SelectionHolds(size_t offset) const;

  // What an input method is composing, shown at the cursor. While there is one, nothing is
  // selected.
  const std::string& preedit() const { return preedit_; }
  const std::optional<TextRange>& preedit_cursor() const { return preedit_cursor_; }

  // Replaces the document, as an undo step, and drops the preedit. Then selects `selection`, cut to
  // the document and to grapheme boundaries; without one, a caret at the end stays there. Does
  // nothing, and returns false, if the document is `text` already.
  bool SetText(std::string_view text, const std::optional<TextSelection>& selection = {});
  // Like SetText, for an app that rewrites what the last edit, undo or redo has made: no undo step
  // of its own, but part of the steps on both sides, so that undo goes past it.
  bool AmendText(std::string_view text, const std::optional<TextSelection>& selection = {});
  // Makes everything up to now impossible to undo or redo.
  void ForgetHistory();

  // Types `text` over the selection. What is typed without a break in between is undone word by
  // word.
  void Insert(std::string_view text);
  // Puts `text` over the selection as an undo step of its own.
  void Paste(std::string_view text);
  // Puts `text` in the place of `range` as an undo step of its own, for a tool that has read the
  // document. The range is one of the document before a composition ends. A preedit inside it goes
  // too, as one beside a range that covers the whole document does. What is selected stays
  // selected, but a cursor in the range or at its end goes to the end of `text`. The range is cut
  // to the document and to code points.
  void ReplaceRange(TextRange range, std::string_view text);
  // The same for the whole document, with the preedit.
  void ReplaceAll(std::string_view text);
  // Deletes the selection or, without one, up to where `motion` leads.
  void Delete(CaretMotion motion);

  // For text of several lines. Indents by 4 spaces: every line of a selection that has a line
  // break, except empty ones, and else from the caret or over the selection to the next multiple
  // of 4. Outdent takes up to as many away at the start of the lines that the caret or the
  // selection is on. A line that only has the end of the selection at its start is not among them.
  // Each is an undo step of its own.
  void Indent();
  void Outdent() { ShiftLines(true); }

  // Moves the caret. Without `extend`, nothing is selected afterwards, and a move by one cluster
  // from a selection only goes to its end on that side.
  void Move(CaretMotion motion, bool extend);
  // Moves the caret to the grapheme boundary at or before `offset`.
  void MoveTo(size_t offset, bool extend);
  // Selects what was at `selection` before this ended a composition, cut to the document and to
  // grapheme boundaries.
  void Select(TextSelection selection);
  // Select from the word, or what is between two words, or from the paragraph without the '\n'
  // that ends it, that contains `from`, all of it, to the caret position `to`, before or after it,
  // and up to the end of what is there. The caret goes to that side. With both the same, that is
  // one word or paragraph.
  void SelectWords(size_t from, size_t to);
  void SelectParagraphs(size_t from, size_t to);
  void SelectAll();

  bool CanUndo() const { return !undo_.empty(); }
  bool CanRedo() const { return !redo_.empty(); }
  // Both return whether there was anything to do.
  bool Undo();
  bool Redo();

  // Does what an input method asks for, in the order of the text-input-v3 protocol: removes the old
  // preedit, deletes around the cursor, inserts the commit string, sets the new preedit. Lengths
  // that reach past the document or into a code point are cut short.
  void ApplyEdit(const TextInputEdit& edit);

  // Ends a composition: the preedit becomes part of the document. Returns whether there was one.
  bool FinishPreedit();

 private:
  static constexpr size_t kIndent = 4;  // What indenting goes to multiples of, in letters.

  // How a change goes into the history.
  enum class Kind : uint8_t {
    kTyping,  // Joins the typing before it, until a new word starts.
    kErase,   // Joins the typing it takes back, or the erasing before it.
    kAlone,
  };

  // A change that undo takes back: `inserted` stands where `removed` was.
  struct Step {
    size_t begin = 0;
    std::string removed{};
    std::string inserted{};
    TextSelection before{};
    TextSelection after{};
  };

  // Returns the step that turns `from` into `to`, without what they have in common at both ends.
  static Step MakeStep(std::string_view from, std::string_view to, TextSelection before,
                       TextSelection after);
  // Drops the preedit and returns the selection for when the document becomes `text`: what is
  // `wanted`, if given.
  TextSelection PrepareSetText(std::string_view text, const std::optional<TextSelection>& wanted);

  // Selects all from `first` to `last`, which is before or after it, with the caret there.
  void SelectAcross(TextRange first, TextRange last);
  // Indents the lines of the selection, or takes that back.
  void ShiftLines(bool back);
  size_t Destination(CaretMotion motion) const;
  // Replaces `range` by `inserted`, which is clean, sets the selection and records the change.
  void Replace(TextRange range, std::string_view inserted, TextSelection after, Kind kind);
  // Adds the change to the last step, if it belongs there.
  bool Join(TextRange range, std::string_view inserted, Kind kind);

  LineMode lines_ = LineMode::kOne;
  bool digits_only_ = false;
  std::string text_;
  TextSelection selection_{};
  std::string preedit_;
  std::optional<TextRange> preedit_cursor_;

  std::deque<Step> undo_;  // The newest last.
  std::deque<Step> redo_;
  bool joinable_ = false;  // Whether the next change may join the last undo step.
};

// What a drag that started with several clicks selects by, words or paragraphs, and where it
// started. A drag by letters needs none of this: it extends the selection of the editor.
class UnitDrag {
 public:
  // Selects the word or the paragraph at `offset`, and has ExtendTo go on by that unit.
  void Start(TextEditor& editor, bool paragraphs, size_t offset) {
    paragraphs_ = paragraphs;
    start_ = offset;
    ExtendTo(editor, offset);
  }
  // Selects from where it started to `offset`, by whole units.
  void ExtendTo(TextEditor& editor, size_t offset) const {
    paragraphs_ ? editor.SelectParagraphs(start_, offset) : editor.SelectWords(start_, offset);
  }

 private:
  bool paragraphs_ = false;
  size_t start_ = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_TEXT_EDITOR_HPP_
