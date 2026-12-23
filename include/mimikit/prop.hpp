#ifndef MIMIKIT_PROP_HPP_
#define MIMIKIT_PROP_HPP_

#include <concepts>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>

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
  template <typename U = T>
    requires std::default_initializable<U>
  Prop() : Prop(Constant(), U()) {}
  Prop(const Prop& other);
  Prop(Prop&& other) noexcept;
  Prop& operator=(const Prop& other);
  Prop& operator=(Prop&& other) noexcept;
  ~Prop();

  // A constant: anything that converts to T.
  template <typename U = T>
    requires(!std::same_as<std::remove_cvref_t<U>, Prop> && std::convertible_to<U, T> &&
             !detail::Getter<std::remove_cvref_t<U>, T>)
  Prop(U&& value)  // NOLINT(google-explicit-constructor): see the class comment.
      : Prop(Constant(), static_cast<T>(std::forward<U>(value))) {}

  Prop(const Signal<T>& signal)  // NOLINT(google-explicit-constructor): see the class comment.
      : Prop(Function(), [signal] { return signal.get(); }) {}

  Prop(const Computed<T>& computed)  // NOLINT(google-explicit-constructor): see the class comment.
      : Prop(Function(), [computed] { return computed.get(); }) {}

  // A signal or a computed of another type that converts to T, such as a Color for a ThemedColor.
  template <typename U>
    requires(!std::same_as<U, T> && std::convertible_to<U, T>)
  Prop(const Signal<U>& signal)  // NOLINT(google-explicit-constructor): see the class comment.
      : Prop(Function(), [signal] -> T { return signal.get(); }) {}
  template <typename U>
    requires(!std::same_as<U, T> && std::convertible_to<U, T>)
  Prop(const Computed<U>& computed)  // NOLINT(google-explicit-constructor): see the class comment.
      : Prop(Function(), [computed] -> T { return computed.get(); }) {}

  // A function, called on every get().
  template <typename F>
    requires detail::Getter<F, T>
  Prop(F function)  // NOLINT(google-explicit-constructor): see the class comment.
      : Prop(Function(), std::move(function)) {}

  // Returns the current value. Inside an effect or computed, subscribes it to what that reads.
  T get() const;

  // Whether get() always returns the same value, so that no effect is needed to follow it.
  bool is_constant() const;

 private:
  // The members without a body here are defined below the class, so that the library can hold them
  // for the usual types: see the end of widgets.hpp. The default constructor is a template to be
  // left out of that: GCC and clang give a constructor with a constraint different names, so an app
  // built with one would not find it in a library built with the other.
  struct Constant {};
  struct Function {};
  Prop(Constant tag, T value);
  Prop(Function tag, std::function<T()> function);

  // Not a std::variant, which takes several times as long to compile for each T.
  std::optional<T> value_;       // A constant.
  std::function<T()> function_;  // Used without a constant.
};

template <typename T>
Prop<T>::Prop(const Prop& other) = default;
template <typename T>
Prop<T>::Prop(Prop&& other) noexcept = default;
template <typename T>
Prop<T>& Prop<T>::operator=(const Prop& other) = default;
template <typename T>
Prop<T>& Prop<T>::operator=(Prop&& other) noexcept = default;
template <typename T>
Prop<T>::~Prop() = default;

template <typename T>
Prop<T>::Prop(Constant /*tag*/, T value) : value_(std::move(value)) {}
template <typename T>
Prop<T>::Prop(Function /*tag*/, std::function<T()> function) : function_(std::move(function)) {}

template <typename T>
T Prop<T>::get() const {
  return value_ ? *value_ : function_();
}

template <typename T>
bool Prop<T>::is_constant() const {
  return value_.has_value();
}

}  // namespace mimikit

#endif  // MIMIKIT_PROP_HPP_
