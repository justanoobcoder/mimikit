#include "ui/focus_request.hpp"

#include <cstdint>

#include "mimikit/widgets.hpp"

namespace mimikit {
namespace {

// Counts what the user pressed in all windows, which belong to this thread. Starts above the 0 of a
// request that was answered.
constinit thread_local uint64_t presses = 1;

}  // namespace

void FocusHandle::Focus() const { request_.set(presses); }

void ExpireFocusRequests() { ++presses; }

bool TakeFocusRequest(const FocusHandle& handle) {
  const uint64_t request = handle.request().get();
  if (request != 0) {
    handle.request().set(0);
  }
  return request == presses;
}

}  // namespace mimikit
