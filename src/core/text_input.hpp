#ifndef MIMIKIT_CORE_TEXT_INPUT_HPP_
#define MIMIKIT_CORE_TEXT_INPUT_HPP_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "mimikit/geometry.hpp"

namespace mimikit {

// What a text field and an input method tell each other, on every platform. All offsets and lengths
// are bytes of UTF-8, and offsets lie between code points.

struct TextRange {
  size_t begin = 0;
  size_t end = 0;

  bool operator==(const TextRange&) const = default;
};

// The selected text is between the two, in either order; none is selected if they are equal.
struct TextSelection {
  size_t cursor = 0;  // Where text goes in, and what moves with shift held.
  size_t anchor = 0;

  bool operator==(const TextSelection&) const = default;
};

// What an input method wants done, all at once, in the order of the members.
struct TextInputEdit {
  // How much to delete before and after the cursor or, if there is one, the selection, which stays.
  size_t delete_before = 0;
  size_t delete_after = 0;
  // Goes in at the cursor and replaces the selection.
  std::string commit{};
  // The text being composed, which replaces the last one and, if it is not empty, the selection. It
  // is shown at the cursor but is not part of the document.
  std::string preedit{};
  // In `preedit`: a cursor if empty, a highlight otherwise. Not shown without a value.
  std::optional<TextRange> preedit_cursor{};
};

// Who changed the text, the cursor or the selection.
enum class TextChangeCause : uint8_t { kInputMethod, kOther };

// The document of a text field, as an input method reads it. What the input method changes comes as
// an event of the window instead, like all other input. UI thread only.
class TextInputClient {
 public:
  TextInputClient() = default;
  TextInputClient(const TextInputClient&) = delete;
  TextInputClient& operator=(const TextInputClient&) = delete;
  virtual ~TextInputClient() = default;

  // The document never contains the preedit.
  virtual const std::string& text() const = 0;
  virtual TextSelection selection() const = 0;
  // Where the cursor is shown, in window coordinates.
  virtual Rect GetCaretRect() const = 0;
  // Whether the text is secret: input methods are told so, and do not get the text.
  virtual bool password() const = 0;
  // Whether the text may have several lines, so that an on-screen keyboard offers a key for a new
  // one.
  virtual bool multiline() const = 0;
  // Whether the text only has the digits 0 to 9, so that an on-screen keyboard shows only those.
  virtual bool digits_only() const = 0;
};

}  // namespace mimikit

#endif  // MIMIKIT_CORE_TEXT_INPUT_HPP_
