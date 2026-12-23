#ifndef MIMIKIT_PROP_HPP_
#define MIMIKIT_PROP_HPP_

#include <concepts>
#include <functional>
#include <type_traits>
#include <utility>
#include <variant>

#include "mimikit/signal.hpp"

namespace mimikit {
namespace detail {

template <typename F, typename T>
concept Getter = std::invocable<F&> && std::convertible_to<std::invoke_result_t<F&>, T>;

}  // namespace detail

// A property of a widget: a constant, or a value that follows a signal, a computed or a function.
// The constructors are implicit, so that options read as `{.label = "Clear"}`.
template <typename T>
class Prop {
 public:
  Prop()
    requires std::default_initializable<T>
  = default;

  // A constant: anything that converts to T.
  template <typename U = T>
    requires(!std::same_as<std::remove_cvref_t<U>, Prop> && std::convertible_to<U, T> &&
             !detail::Getter<std::remove_cvref_t<U>, T>)
  Prop(U&& value)  // NOLINT(google-explicit-constructor): see the class comment.
      : source_(std::in_place_index<0>, std::forward<U>(value)) {}

  Prop(const Signal<T>& signal)  // NOLINT(google-explicit-constructor): see the class comment.
      : source_(std::in_place_index<1>, [signal] { return signal.get(); }) {}

  Prop(const Computed<T>& computed)  // NOLINT(google-explicit-constructor): see the class comment.
      : source_(std::in_place_index<1>, [computed] { return computed.get(); }) {}

  // A signal or a computed of another type that converts to T, such as a Color for a ThemedColor.
  template <typename U>
    requires(!std::same_as<U, T> && std::convertible_to<U, T>)
  Prop(const Signal<U>& signal)  // NOLINT(google-explicit-constructor): see the class comment.
      : source_(std::in_place_index<1>, [signal] -> T { return signal.get(); }) {}
  template <typename U>
    requires(!std::same_as<U, T> && std::convertible_to<U, T>)
  Prop(const Computed<U>& computed)  // NOLINT(google-explicit-constructor): see the class comment.
      : source_(std::in_place_index<1>, [computed] -> T { return computed.get(); }) {}

  // A function, called on every get().
  template <typename F>
    requires detail::Getter<F, T>
  Prop(F function)  // NOLINT(google-explicit-constructor): see the class comment.
      : source_(std::in_place_index<1>, std::move(function)) {}

  // Returns the current value. Inside an effect or computed, subscribes it to what that reads.
  T get() const {
    if (const T* value = std::get_if<0>(&source_)) {
      return *value;
    }
    return (*std::get_if<1>(&source_))();
  }

  // Whether get() always returns the same value, so that no effect is needed to follow it.
  bool is_constant() const { return source_.index() == 0; }

 private:
  std::variant<T, std::function<T()>> source_;
};

}  // namespace mimikit

#endif  // MIMIKIT_PROP_HPP_
