// An app written with the public headers only: signals, layout, buttons and a list that changes.

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

struct Task {
  int id = 0;
  std::string title{};
  bool done = false;

  bool operator==(const Task&) const = default;
};

using Tasks = ui::Signal<std::vector<Task>>;

void Toggle(const Tasks& tasks, int id) {
  tasks.Update([id](std::vector<Task>& list) {
    for (Task& task : list) {
      if (task.id == id) {
        task.done = !task.done;
      }
    }
  });
}

ui::Element TaskRow(const Tasks& tasks, const ui::Signal<Task>& task) {
  const int id = task.Peek().id;
  return ui::Row(
    {.gap = 8, .align = ui::Align::kCenter},
    ui::Grow(ui::Text([task] { return (task.get().done ? "✓ " : "") + task.get().title; })),
    ui::Button({.label = [task] { return std::string(task.get().done ? "Mở lại" : "Xong"); },
                .on_click = [tasks, id] { Toggle(tasks, id); }}),
    ui::Button({.label = "Xoá", .on_click = [tasks, id] {
                  tasks.Update([id](std::vector<Task>& list) {
                    std::erase_if(list, [id](const Task& one) { return one.id == id; });
                  });
                }}));
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.hello"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }

  const Tasks tasks({{.id = 1, .title = "Uống cà phê"}, {.id = 2, .title = "Viết thư viện GUI"}});
  const ui::Signal<int> next_id(3);

  app->OpenWindow({.title = "Xin chào", .size = {.width = 480, .height = 360}}, [tasks, next_id] {
    return ui::Column(
      {.gap = 12, .padding = 16}, ui::Text("Việc cần làm", {.size = 24, .weight = 700}),
      ui::Text([tasks] { return std::to_string(tasks.get().size()) + " việc"; }),
      ui::If([tasks] { return tasks.get().empty(); }, [] { return ui::Text("Hết việc rồi."); }),
      ui::Grow(ui::Scroll(ui::Column(
        {.gap = 8}, ui::For(
                      tasks, [](const Task& task) { return task.id; },
                      [tasks](const ui::Signal<Task>& task) { return TaskRow(tasks, task); })))),
      ui::Row({.gap = 8, .justify = ui::Justify::kEnd},
              ui::Button({.label = "Thêm",
                          .on_click =
                            [tasks, next_id] {
                              const int id = next_id.Peek();
                              next_id.set(id + 1);
                              tasks.Update([id](std::vector<Task>& list) {
                                list.push_back(
                                  {.id = id, .title = "Việc số " + std::to_string(id)});
                              });
                            }}),
              ui::Button({.label = "Xoá hết",
                          .on_click = [tasks] { tasks.set({}); },
                          .disabled = [tasks] { return tasks.get().empty(); }})));
  });
  return app->Run();
}
