#ifndef MIMIKIT_SIGNAL_HPP_
#define MIMIKIT_SIGNAL_HPP_

// Values that the UI follows: signals hold state, computeds derive from it, effects act on it.
// Reading a signal or a computed inside an effect or a computed subscribes it to what it read.
//
// Signals, computeds and effects belong to the thread that made them; only that thread may use and
// destroy them, which debug builds assert. Other threads use App::Post.

#include <concepts>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace mimikit {
namespace detail {

// One signal, computed or effect in the dependency graph.
struct Node;

// The place of a signal or a computed in the graph. The templates keep the value.
class Source {
 public:
  // A signal.
  Source();
  // A computed. `compute` stores a new value and returns whether it differs from the old one.
  explicit Source(std::move_only_function<bool()> compute);
  Source(const Source&) = delete;
  Source& operator=(const Source&) = delete;
  ~Source();

  // Brings the value up to date.
  void Refresh() const;
  // Brings the value up to date and subscribes the running effect or computed to it.
  void Read() const;
  // Tells the subscribers that the value changed. The caller holds a Batch, whose end runs their
  // effects.
  void Changed() const;

 private:
  Node* node_;
};

// Stops reads from subscribing while it lives.
class UntrackedScope {
 public:
  UntrackedScope();
  UntrackedScope(const UntrackedScope&) = delete;
  UntrackedScope& operator=(const UntrackedScope&) = delete;
  ~UntrackedScope();

 private:
  Node* previous_;
};

// Whether T has ==. A container declares it even if its elements have none, so they are asked too.
template <typename T>
inline constexpr bool kHasEqual = std::equality_comparable<T>;

template <typename T>
  requires requires { typename T::value_type; } && (!std::same_as<typename T::value_type, T>)
inline constexpr bool kHasEqual<T> =
  std::equality_comparable<T> && kHasEqual<typename T::value_type>;

// Reads a signal without the copy, for a value that may be large. The reference is good until the
// signal changes or dies.
struct SignalView {
  template <typename Signal>
  static const auto& Get(const Signal& signal) {
    signal.state_->source.Read();
    return signal.state_->value;
  }
  template <typename Signal>
  static const auto& Peek(const Signal& signal) {
    signal.state_->source.Refresh();
    return signal.state_->value;
  }
};

}  // namespace detail

// Holds the effects back while it lives, so that several changes become one update: they run when
// the outermost Batch of the thread ends.
class Batch {
 public:
  Batch();
  Batch(const Batch&) = delete;
  Batch& operator=(const Batch&) = delete;
  ~Batch();
};

// A value that effects and computeds follow. A Signal is a cheap handle: copies share the value,
// which lives as long as any of them, so lambdas capture it by value. A signal whose value holds
// its own handle is a reference cycle and leaks.
//
// Reading returns a copy, so that nothing can dangle when the value changes or the signal dies.
template <typename T>
class Signal {
 public:
  explicit Signal(T initial) : state_(std::make_shared<State>(std::move(initial))) {}
  // No move operations, so that no handle is ever empty.
  Signal(const Signal&) = default;
  Signal& operator=(const Signal&) = default;
  ~Signal() = default;

  // Returns the value and subscribes the running effect or computed.
  T get() const {
    state_->source.Read();
    return state_->value;
  }

  // Returns the value without subscribing.
  T Peek() const {
    state_->source.Refresh();
    return state_->value;
  }

  // Replaces the value. Does nothing if T has == and the values are equal. Effects that follow the
  // signal run before this returns, unless a Batch is open or an effect is running.
  void set(T value) const {
    // An effect may destroy this handle.
    const std::shared_ptr<State> state = state_;
    if constexpr (detail::kHasEqual<T>) {
      if (state->value == value) {
        return;
      }
    }
    const Batch batch;
    // Destroyed after the new value is in place, because its destructor may use signals.
    [[maybe_unused]] const T old = std::exchange(state->value, std::move(value));
    state->source.Changed();
  }

  // Changes the value in place with `change(T&)`. Always counts as a change.
  template <typename F>
  void Update(F&& change) const {
    const std::shared_ptr<State> state = state_;
    const Batch batch;
    std::forward<F>(change)(state->value);
    state->source.Changed();
  }

 private:
  friend struct detail::SignalView;

  struct State {
    explicit State(T initial) : value(std::move(initial)) {}

    T value;
    // Destroyed first, so that the destructor of the value finds no signal left.
    detail::Source source;
  };

  std::shared_ptr<State> state_;
};

// A value derived from signals and other computeds. It is computed when first read, kept, and
// computed again only when read after something it read has changed. If T has == and the result is
// equal to the old one, what follows the computed does not run. A Computed is a cheap handle like
// Signal. Its function must not set signals or read the computed itself.
template <typename T>
class Computed {
 public:
  explicit Computed(std::function<T()> compute) : state_(std::make_shared<State>()) {
    state_->source.emplace([weak = std::weak_ptr(state_), compute = std::move(compute)] {
      // Keeps the value alive if `compute` drops the last handle.
      const std::shared_ptr<State> state = weak.lock();
      T next = compute();
      if constexpr (detail::kHasEqual<T>) {
        if (state->value && *state->value == next) {
          return false;
        }
      }
      // Destroyed after the new value is in place, because its destructor may use signals.
      [[maybe_unused]] const std::optional<T> old = std::move(state->value);
      state->value.emplace(std::move(next));
      return true;
    });
  }
  Computed(const Computed&) = default;
  Computed& operator=(const Computed&) = default;
  ~Computed() = default;

  // Returns the value and subscribes the running effect or computed.
  T get() const {
    // `compute` may destroy this handle.
    const std::shared_ptr<State> state = state_;
    state->source->Read();
    return *state->value;
  }

  // Returns the value without subscribing.
  T Peek() const {
    const std::shared_ptr<State> state = state_;
    state->source->Refresh();
    return *state->value;
  }

 private:
  struct State {
    std::optional<T> value;
    // Holds the function, which needs the State first. Destroyed first, like that of a signal.
    std::optional<detail::Source> source;
  };

  std::shared_ptr<State> state_;
};

// Runs a function at once, and again whenever something it read has changed, until the Effect is
// destroyed. Effects that are due run in the order they were made, so one made inside another runs
// after it. Destroying an Effect is allowed at any time, also from inside its own function.
//
// An effect that reads what many younger effects write runs again after each of them, also if it
// reads through a Computed. It runs once if what it reads are Computeds that derive those values
// from the signals, without effects that write them.
//
// An effect that keeps triggering itself is stopped: once it has run more than 100 times in one
// update, and the update as a whole has made more than 100 runs for each of its effects, it is left
// out of the rest of that update, and debug builds assert.
class Effect {
 public:
  explicit Effect(std::move_only_function<void()> run);
  Effect(Effect&& other) noexcept;
  Effect& operator=(Effect&& other) noexcept;
  Effect(const Effect&) = delete;
  Effect& operator=(const Effect&) = delete;
  ~Effect();

 private:
  detail::Node* node_;
};

// Calls `fn` and returns its result. What it reads subscribes nothing.
template <typename F>
decltype(auto) Untracked(F&& fn) {
  const detail::UntrackedScope scope;
  return std::forward<F>(fn)();
}

}  // namespace mimikit

#endif  // MIMIKIT_SIGNAL_HPP_
