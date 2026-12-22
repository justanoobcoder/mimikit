#ifndef MIMIKIT_WIDGETS_HPP_
#define MIMIKIT_WIDGETS_HPP_

// The widgets of mimikit. Each function returns an Element, which goes into a container or is the
// content of a window. Lengths are logical pixels.

#include <concepts>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mimikit/color.hpp"
#include "mimikit/element.hpp"
#include "mimikit/prop.hpp"

namespace mimikit {

struct TextOptions {
  // Pixels per em. Without it, the size of the style.
  std::optional<float> size{};
  // 100 (thin) to 900 (black), as in OpenType and CSS.
  int weight = 400;
  // A color, or a signal, computed or function that gives one. Without it, the color of the style.
  std::optional<Prop<Color>> color{};
};

// Shows text, broken into lines at the width it gets. Every newline starts a new line. `text` is a
// string, or a signal, computed or function that the widget follows.
Element Text(Prop<std::string> text, TextOptions options = {});

struct ButtonOptions {
  // The text on the button: a string, or a signal, computed or function that gives one.
  Prop<std::string> label{};
  // Called for each click, on the UI thread.
  std::function<void()> on_click{};
  // A disabled button is greyed out, ignores input and cannot have the focus.
  Prop<bool> disabled{};
};

// A button with its label in the middle. It is clicked by a press and release of the primary
// pointer button on it, by Enter when the key goes down, or by Space when the key comes up, as
// in web browsers and most desktops. A press is given up, without a click, if the button is
// disabled or removed, or the window or (for Space) the button loses the focus, or the pointer
// leaves the window.
Element Button(ButtonOptions options);

// Where the children of a Column or a Row go across it: horizontally in a Column, vertically in a
// Row.
enum class Align : uint8_t {
  kStart,  // Left or top.
  kCenter,
  kEnd,      // Right or bottom.
  kStretch,  // As wide as the Column, or as high as the Row.
};

// Where the children of a Column or a Row go along it, when they do not fill it: top to bottom in a
// Column, left to right in a Row.
enum class Justify : uint8_t { kStart, kCenter, kEnd };

struct FlexOptions {
  // The space between two children.
  float gap = 0;
  // The space around all children, on each side.
  float padding = 0;
  // Stretching is the default, as in CSS: the text of a Column then wraps at its width, and the
  // controls of a form line up on both sides.
  Align align = Align::kStretch;
  Justify justify = Justify::kStart;
};

namespace detail {

Element MakeColumn(FlexOptions options, std::vector<Element> children);
Element MakeRow(FlexOptions options, std::vector<Element> children);

template <typename... Children>
std::vector<Element> Collect(Children&&... children) {
  std::vector<Element> list;
  list.reserve(sizeof...(children));
  (list.push_back(std::forward<Children>(children)), ...);
  return list;
}

}  // namespace detail

// Places its children below each other. A child gets the height it needs, unless it was made to
// grow, see Grow. Children that do not fit reach past the bottom edge.
template <std::same_as<Element>... Children>
Element Column(FlexOptions options, Children... children) {
  return detail::MakeColumn(options, detail::Collect(std::move(children)...));
}

// Places its children beside each other, from left to right. A child gets the width it needs, but
// at most what the children before it left, unless it was made to grow, see Grow.
template <std::same_as<Element>... Children>
Element Row(FlexOptions options, Children... children) {
  return detail::MakeRow(options, detail::Collect(std::move(children)...));
}

// Lets `element` take the space that its siblings in a Column or a Row leave. Several growing
// children share it in proportion to their factors, whatever their contents need. A factor of 0 or
// less does not grow. Returns the same element.
Element Grow(Element element, float factor = 1);

}  // namespace mimikit

#endif  // MIMIKIT_WIDGETS_HPP_
