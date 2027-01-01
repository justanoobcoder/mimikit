#include "todo_view.hpp"

#include <string>
#include <vector>

#include <mimikit/mimikit.hpp>

#include "todo_model.hpp"

namespace ui = mimikit;

namespace {

// A task that is done is grey and struck out.
ui::Element TaskRow(const ui::Signal<Task>& row) {
  const ui::Signal<bool> done = row.Peek().done;
  return ui::Checkbox({.checked = done}, ui::RichText([row, done] {
                        ui::TextPart title{.text = row.get().title};
                        if (done.get()) {
                          title.color = ui::ThemeColor::kSecondaryText;
                          title.strikethrough = true;
                        }
                        return std::vector<ui::TextPart>{title};
                      }));
}

ui::Element TodoView(const TodoModel& model) {
  const auto add = [model] { model.Add(); };
  return ui::Column(
    {.gap = 12, .padding = 16},
    ui::Row(
      {.gap = 8},
      ui::Grow(ui::TextField({.value = model.draft,
                              .placeholder = "What is to be done?",
                              .on_submit = add,
                              .accessible_name = "New task"})),
      ui::Button(
        {.label = "Add", .on_click = add, .disabled = [model] { return !model.can_add.get(); }})),
    ui::Grow(ui::Scroll(
      ui::Column({.gap = 8}, ui::For(
                               model.tasks, [](const Task& task) { return task.id; }, TaskRow)))),
    ui::Row({.gap = 8},
            ui::Grow(ui::Text([model] { return std::to_string(model.left.get()) + " left"; })),
            ui::Button({.label = "Clear done", .on_click = [model] { model.ClearDone(); }})));
}

}  // namespace

void OpenTodo(ui::App& app, const TodoModel& model) {
  app.OpenWindow({.title = "To do", .size = {.width = 420, .height = 480}},
                 [model] { return TodoView(model); });
}
