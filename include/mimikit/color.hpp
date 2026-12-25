#ifndef MIMIKIT_COLOR_HPP_
#define MIMIKIT_COLOR_HPP_

#include <cstdint>
#include <variant>

namespace mimikit {

// An sRGB color with straight (not premultiplied) alpha; each channel is 0 to 1.
struct Color {
  float red = 0;
  float green = 0;
  float blue = 0;
  float alpha = 1;

  bool operator==(const Color&) const = default;
};

// A color of the theme, which is another one in the light theme than in the dark one.
enum class ThemeColor : uint8_t {
  kText,
  kSecondaryText,  // For what matters less, such as the description of a setting.
  kDisabledText,   // For the text beside a disabled widget.
  kError,          // For text that says what is wrong.
  kAccent,         // For marks and large text: small text needs more contrast. As the color of
                   // text, an icon or a scrollbar it is a little lighter in the dark theme.
  kLink,           // For the text of a link. Close to kAccent, and easy to read.
  kOnAccent,       // For what is drawn on kAccent.
  kBackground,     // Of a window.
  kSidebar,        // The background of a list of pages beside the content.
  kCard,           // The background of a group of settings.
  kBorder,         // Around a card, and of the lines between its parts.
};

// A color of the app, or one of the theme, which follows the theme without a signal. The
// constructors are implicit, so that both can be given to an option.
//
//   ui::Text("Off", {.color = ui::ThemeColor::kSecondaryText})
class ThemedColor {
 public:
  ThemedColor() = default;  // ThemeColor::kText.
  ThemedColor(Color color)  // NOLINT(google-explicit-constructor): see the class comment.
      : value_(color) {}
  ThemedColor(ThemeColor color)  // NOLINT(google-explicit-constructor): see the class comment.
      : value_(color) {}

  bool operator==(const ThemedColor&) const = default;

  const std::variant<ThemeColor, Color>& value() const { return value_; }

 private:
  std::variant<ThemeColor, Color> value_;
};

}  // namespace mimikit

#endif  // MIMIKIT_COLOR_HPP_
