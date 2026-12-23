#ifndef MIMIKIT_PLATFORM_LINUX_ATSPI_TEXT_HPP_
#define MIMIKIT_PLATFORM_LINUX_ATSPI_TEXT_HPP_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "core/text_input.hpp"

namespace mimikit {

// The text of a node in the terms of AT-SPI, which counts characters: code points. Here offsets
// are bytes of UTF-8 between code points, as everywhere else in mimikit, unless they are called
// characters. Knows no bus.

// Replaces what D-Bus refuses in a string: bytes that are not UTF-8, noncharacters and NUL. The
// number of characters stays the same if the text is UTF-8.
void MakeValid(std::string& text);

size_t CountCharacters(std::string_view text);
// Returns the offset of a character, or of the end of the text if there are just as many. Empty if
// there is no such character.
std::optional<size_t> OffsetOfCharacter(std::string_view text, int32_t character);

// The values of AtspiTextGranularity.
enum class AtspiGranularity : uint8_t { kCharacter, kWord, kSentence, kLine, kParagraph };

// Returns the piece of `text` around `offset`, up to the start of the next one, so a word has the
// spaces after it and a paragraph its newline. A character is a grapheme cluster. At the end
// of the text, a character and what follows a newline are empty, and else it is the last piece. Not
// for lines, which only a layout knows. In a long line, characters
// and words cost no more than in a short one.
TextRange PieceAt(std::string_view text, size_t offset, AtspiGranularity granularity);

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_LINUX_ATSPI_TEXT_HPP_
