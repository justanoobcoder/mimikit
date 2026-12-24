#ifndef MIMIKIT_UI_DISPLAY_TEXT_HPP_
#define MIMIKIT_UI_DISPLAY_TEXT_HPP_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "core/text_input.hpp"
#include "text/text_editor.hpp"

namespace mimikit {

// What a text field shows: its document with the preedit at the cursor, or a dot for each grapheme
// cluster of both for a password. Turns byte offsets of the document and of the preedit into ones
// of the shown text, and back.
class DisplayText {
 public:
  // `document` and `preedit` are valid UTF-8, and `cursor` is an offset in `document`.
  DisplayText(std::string_view document, size_t cursor, std::string_view preedit, bool password);

  const std::string& text() const { return text_; }
  // Where an offset of the document is shown; that of the cursor is after the preedit. With a
  // preedit, this and ToDocument are not for a password.
  size_t FromDocument(size_t offset) const;
  // Where an offset of the preedit is shown.
  size_t FromPreedit(size_t offset) const;
  // Where the caret is shown, for the `editor` whose document and preedit this shows. A preedit
  // without a cursor has it at its end, which so stays in view.
  size_t Caret(const TextEditor& editor) const;
  // The offset of the document that is shown at `offset`, or that of the cursor in the preedit.
  size_t ToDocument(size_t offset) const;
  // Where the letters of a range of the document, which is not empty, are shown, with the preedit
  // if that is between them. Not for a password.
  TextRange ShownRange(TextRange range) const;
  // Whether the letter that is shown at `offset` is one of the preedit. Not for a password.
  bool InPreedit(size_t offset) const {
    return offset >= preedit_begin_ && offset < preedit_begin_ + preedit_size_;
  }

 private:
  const bool password_;
  // For a password: the grapheme boundaries, each shown as the start of a dot.
  std::vector<size_t> document_boundaries_;
  std::vector<size_t> preedit_boundaries_;
  size_t preedit_begin_ = 0;  // Where the preedit is shown.
  size_t preedit_size_ = 0;   // How much it takes there; 0 for a password.
  std::string text_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_DISPLAY_TEXT_HPP_
