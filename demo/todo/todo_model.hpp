#ifndef MIMIKIT_DEMO_TODO_MODEL_HPP_
#define MIMIKIT_DEMO_TODO_MODEL_HPP_

#include <string>
#include <vector>

#include <mimikit/signal.hpp>

// The state and the rules of the demo `todo`. It knows no widgets, so that a test needs no window.

struct Task {
  int id = 0;
  std::string title{};
  mimikit::Signal<bool> done{false};
};

// Copies share the state, so handlers capture the model by value.
struct TodoModel {
  mimikit::Signal<std::vector<Task>> tasks{std::vector<Task>{}};
  mimikit::Signal<std::string> draft{std::string()};  // The title of the next task.
  mimikit::Signal<int> next_id{0};  // Only for Add: two tasks must not have the same id.

  // The functions capture signals, not `this`, which copies would not share.
  mimikit::Computed<bool> can_add{
    [draft = draft] { return draft.get().find_first_not_of(' ') != std::string::npos; }};
  mimikit::Computed<int> left{[tasks = tasks] {
    int count = 0;
    for (const Task& task : tasks.get()) {
      count += task.done.get() ? 0 : 1;
    }
    return count;
  }};

  // Makes a task of the draft and empties it. Does nothing while the draft is blank.
  void Add() const;
  // Removes the tasks that are done.
  void ClearDone() const;
};

#endif  // MIMIKIT_DEMO_TODO_MODEL_HPP_
