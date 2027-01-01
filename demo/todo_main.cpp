// A list of tasks whose logic is apart from its widgets: todo_model has the state and the rules,
// todo_view shows them. tests/todo_test.cpp tests both.

#include <cstdlib>
#include <iostream>

#include <mimikit/mimikit.hpp>

#include "todo_model.hpp"
#include "todo_view.hpp"

int main() {
  auto app = mimikit::App::Create({.id = "dev.mimikit.todo"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  OpenTodo(*app, TodoModel());
  return app->Run();
}
