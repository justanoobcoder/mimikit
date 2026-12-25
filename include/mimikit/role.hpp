#ifndef MIMIKIT_ROLE_HPP_
#define MIMIKIT_ROLE_HPP_

#include <cstdint>

namespace mimikit {

// What a widget is to assistive technology, such as a screen reader, and to a test: see
// testing.hpp.
enum class Role : uint8_t {
  kGroup,  // Only holds others. Not told about, unless it has a name.
  kText,
  kButton,
  kTextField,
  kList,
  kListItem,
  kDialog,
  kNotification,  // Told when it appears.
  kCheckbox,
  kSwitch,
  kSelect,
  kRadioGroup,
  kRadioButton,
  kSlider,
  kProgressBar,
  kImage,
  kMenu,
  kMenuItem,
  kSeparator,
  kScrollView,
  kLink,    // In a text, whose child it is, or a widget.
  kWindow,  // What all others are in.
};

}  // namespace mimikit

#endif  // MIMIKIT_ROLE_HPP_
