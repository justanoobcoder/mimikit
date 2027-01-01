// Tests of the demo `todo`, as an example of an app whose logic is tested without a window.

#include <string>

#include <doctest/doctest.h>

#include "mimikit/testing.hpp"
#include "todo_model.hpp"
#include "todo_view.hpp"

namespace {

using mimikit::Role;
using mimikit::testing::Failure;
using mimikit::testing::TestApp;
using mimikit::testing::TestWindow;

TEST_CASE("the model adds the draft as a task") {
  const TodoModel model;
  model.draft.set("Milk");
  model.Add();
  REQUIRE(model.tasks.Peek().size() == 1);
  CHECK(model.tasks.Peek()[0].title == "Milk");
  CHECK(model.draft.Peek().empty());
  CHECK(model.left.Peek() == 1);
}

TEST_CASE("the model does not add a blank draft") {
  const TodoModel model;
  model.draft.set("  ");
  CHECK_FALSE(model.can_add.Peek());
  model.Add();
  CHECK(model.tasks.Peek().empty());
}

TEST_CASE("the model removes only the tasks that are done") {
  const TodoModel model;
  for (const char* title : {"Milk", "Bread"}) {
    model.draft.set(title);
    model.Add();
  }
  REQUIRE(model.tasks.Peek().size() == 2);
  CHECK(model.tasks.Peek()[0].id != model.tasks.Peek()[1].id);
  model.tasks.Peek()[0].done.set(true);
  CHECK(model.left.Peek() == 1);
  model.ClearDone();
  REQUIRE(model.tasks.Peek().size() == 1);
  CHECK(model.tasks.Peek()[0].title == "Bread");
}

TEST_CASE("a handler that holds a copy of the model shares its state") {
  const TodoModel model;
  const auto add = [model](const std::string& title) {
    model.draft.set(title);
    model.Add();
  };
  add("Milk");
  CHECK(model.left.Peek() == 1);
  CHECK_FALSE(model.can_add.Peek());
  model.draft.set("Bread");
  CHECK(model.can_add.Peek());
}

TEST_CASE("the window shows the model and calls it") {
  TestApp test =
    *TestApp::Create({.on_failure = [](const Failure& failure) { FAIL_CHECK(failure.message); }});
  OpenTodo(test.app(), TodoModel());
  const TestWindow window = test.window();
  CHECK(window.Get({.role = Role::kButton, .name = "Add"}).disabled);

  window.Click({.role = Role::kTextField, .name = "New task"});
  window.Type("Milk\n");
  window.Type("Bread");
  window.Click({.role = Role::kButton, .name = "Add"});
  CHECK(window.Has({.name = "2 left"}));

  window.Click({.role = Role::kCheckbox, .name = "Milk"});
  CHECK(window.Has({.name = "1 left"}));
  window.Click({.role = Role::kButton, .name = "Clear done"});
  CHECK_FALSE(window.Has({.role = Role::kCheckbox, .name = "Milk"}));
  CHECK(window.Has({.role = Role::kCheckbox, .name = "Bread"}));
}

}  // namespace
