#ifndef MIMIKIT_DEMO_TODO_VIEW_HPP_
#define MIMIKIT_DEMO_TODO_VIEW_HPP_

#include <mimikit/mimikit.hpp>

#include "todo_model.hpp"

// Opens the window of the demo `todo`. Apart from main, so that a test can open it too.
void OpenTodo(mimikit::App& app, const TodoModel& model);

#endif  // MIMIKIT_DEMO_TODO_VIEW_HPP_
