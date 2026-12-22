#ifndef MIMIKIT_ELEMENT_HPP_
#define MIMIKIT_ELEMENT_HPP_

#include <memory>

namespace mimikit {

// A widget inside the library. Apps only see Element.
class Widget;

// A part of the UI that is not placed yet: what the functions of widgets.hpp return, and what
// containers take. It owns its widget, so it can be moved but not copied, and a widget is in one
// place only. Moving from an Element leaves it empty: it must not be used again, except to be
// assigned to or destroyed.
//
// Elements and the widgets in them belong to the UI thread.
class Element {
 public:
  // For the library, which makes the widgets.
  explicit Element(std::unique_ptr<Widget> widget);
  Element(Element&& other) noexcept;
  Element& operator=(Element&& other) noexcept;
  Element(const Element&) = delete;
  Element& operator=(const Element&) = delete;
  // Destroys the widget, if the Element still has one, and unsubscribes it from what it followed.
  ~Element();

  // For the library: hands over the widget.
  std::unique_ptr<Widget> Take() &&;

 private:
  std::unique_ptr<Widget> widget_;
};

}  // namespace mimikit

#endif  // MIMIKIT_ELEMENT_HPP_
