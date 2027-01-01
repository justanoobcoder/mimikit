#ifndef MIMIKIT_UI_LATE_SIGNAL_HPP_
#define MIMIKIT_UI_LATE_SIGNAL_HPP_

#include <memory>
#include <utility>

#include "mimikit/signal.hpp"
#include "ui/root.hpp"

namespace mimikit {

// A signal of the app that a widget sets to what it finds, such as whether the pointer is over it.
// The app hears of it in a later task: a widget may find it in its Paint, which effects of the app
// must not run into. It starts at `rest`, and is back there once the widget is gone, such as with
// its window, whatever was still to be told. UI thread only.
template <typename T>
class LateSignal {
 public:
  LateSignal(Signal<T> signal, T rest)
      : rest_(rest), state_(std::make_shared<State>(std::move(signal), std::move(rest))) {}
  LateSignal(const LateSignal&) = delete;
  LateSignal& operator=(const LateSignal&) = delete;
  ~LateSignal() {
    if (state_->due || state_->value != rest_) {
      state_->signal.set(rest_);
    }
  }

  void Tell(Root& root, T value) {
    if (value == state_->value) {
      return;
    }
    state_->value = std::move(value);
    if (!std::exchange(state_->due, true)) {
      root.Post([weak = std::weak_ptr<State>(state_)] {
        if (const std::shared_ptr<State> state = weak.lock()) {
          state->due = false;
          state->signal.set(state->value);
        }
      });
    }
  }

 private:
  struct State {
    const Signal<T> signal;
    T value;
    bool due = false;  // A task will tell the value.
  };

  const T rest_;
  const std::shared_ptr<State> state_;  // The tasks end with it.
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_LATE_SIGNAL_HPP_
