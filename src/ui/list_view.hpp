#ifndef MIMIKIT_UI_LIST_VIEW_HPP_
#define MIMIKIT_UI_LIST_VIEW_HPP_

#include <memory>

#include "mimikit/element.hpp"
#include "mimikit/widgets.hpp"

namespace mimikit {

// A ListView for the inside of a popup: the row under the pointer becomes the selected one, and a
// release of the button over it activates it.
Element MakeMenu(std::unique_ptr<detail::ListRows> rows);

}  // namespace mimikit

#endif  // MIMIKIT_UI_LIST_VIEW_HPP_
