#ifndef MIMIKIT_UI_FOCUS_REQUEST_HPP_
#define MIMIKIT_UI_FOCUS_REQUEST_HPP_

#include "mimikit/widgets.hpp"

namespace mimikit {

// Tells that the user pressed a key or a button. A FocusHandle that no widget has answered
// until then is not answered any more: a widget that appears much later must not take the focus.
void ExpireFocusRequests();

// Returns whether the widget of `handle` is to take the focus now, and marks that as answered. An
// effect that calls this runs again with the next request.
bool TakeFocusRequest(const FocusHandle& handle);

}  // namespace mimikit

#endif  // MIMIKIT_UI_FOCUS_REQUEST_HPP_
