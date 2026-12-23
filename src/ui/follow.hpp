#ifndef MIMIKIT_UI_FOLLOW_HPP_
#define MIMIKIT_UI_FOLLOW_HPP_

#include <optional>
#include <utility>

#include "mimikit/prop.hpp"
#include "mimikit/signal.hpp"

namespace mimikit {

// Whether `prop` has or may get another value than the default one.
template <typename T>
bool IsGiven(const Prop<T>& prop) {
  return !prop.is_constant() || prop.get() != T();
}

// Gives `apply` the value of `prop` now and, unless it is constant, again whenever it changes, for
// as long as `effect` lives.
template <typename T, typename Apply>
void Follow(std::optional<Effect>& effect, Prop<T> prop, Apply apply) {
  if (prop.is_constant()) {
    apply(prop.get());
    return;
  }
  effect.emplace([prop = std::move(prop), apply = std::move(apply)] { apply(prop.get()); });
}

}  // namespace mimikit

#endif  // MIMIKIT_UI_FOLLOW_HPP_
