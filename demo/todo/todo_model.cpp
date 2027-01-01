#include "todo_model.hpp"

#include <vector>

#include <mimikit/signal.hpp>

void TodoModel::Add() const {
  if (!can_add.Peek()) {
    return;
  }
  const mimikit::Batch batch;
  const int id = next_id.Peek();
  next_id.set(id + 1);
  tasks.Update([&](std::vector<Task>& list) { list.push_back({.id = id, .title = draft.Peek()}); });
  draft.set("");
}

void TodoModel::ClearDone() const {
  tasks.Update([](std::vector<Task>& list) {
    std::erase_if(list, [](const Task& task) { return task.done.Peek(); });
  });
}
