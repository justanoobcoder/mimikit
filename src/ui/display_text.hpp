#ifndef MIMIKIT_UI_DISPLAY_TEXT_HPP_
#define MIMIKIT_UI_DISPLAY_TEXT_HPP_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace mimikit {

// What a text field shows: its document with the preedit at the cursor, or a dot for each grapheme
// cluster of both for a password. Turns byte offsets of the document and of the preedit into ones
// of the shown text, and back.
class DisplayText {
 public:
  // `document` and `preedit` are valid UTF-8, and `cursor` is an offset in `document`.
  DisplayText(std::string_view document, size_t cursor, std::string_view preedit, bool password);

  const std::string& text() const { return text_; }
  // Where an offset of the document is shown. This and ToDocument are for a text without a preedit.
  size_t FromDocument(size_t offset) const;
  // Where an offset of the preedit is shown.
  size_t FromPreedit(size_t offset) const;
  // The offset of the document that is shown at `offset`.
  size_t ToDocument(size_t offset) const;

 private:
  const bool password_;
  // For a password: the grapheme boundaries, each shown as the start of a dot.
  std::vector<size_t> document_boundaries_;
  std::vector<size_t> preedit_boundaries_;
  size_t preedit_begin_ = 0;  // Where the preedit is shown.
  std::string text_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_DISPLAY_TEXT_HPP_
