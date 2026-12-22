#include "mimikit/element.hpp"

#include <utility>

#include "ui/widget.hpp"

namespace mimikit {

Element::Element(std::unique_ptr<Widget> widget) : widget_(std::move(widget)) {}

Element::Element(Element&& other) noexcept = default;

Element& Element::operator=(Element&& other) noexcept = default;

Element::~Element() = default;

std::unique_ptr<Widget> Element::Take() && { return std::move(widget_); }

}  // namespace mimikit
