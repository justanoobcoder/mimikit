// A form: text fields, a password, a checkbox, a switch, a value that follows another, and a submit
// with Enter.

#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

ui::Element Labeled(std::string label, ui::Element field) {
  return ui::Column({.gap = 4}, ui::Text(std::move(label)), std::move(field));
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.form"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }

  const ui::Signal<std::string> name("");
  const ui::Signal<std::string> password("");
  const ui::Signal<std::string> note("");
  const ui::Signal<std::string> greeting("");
  const ui::Signal<bool> agreed(false);
  const ui::Signal<bool> newsletter(true);
  const ui::Computed<bool> incomplete([name, password, agreed] {
    return name.get().empty() || password.get().empty() || !agreed.get();
  });
  const auto submit = [name, incomplete, greeting] {
    if (!incomplete.Peek()) {
      greeting.set("Xin chào, " + name.Peek() + "!");
    }
  };

  app->OpenWindow({.title = "Biểu mẫu", .size = {.width = 420, .height = 480}}, [=] {
    return ui::Column(
      {.gap = 12, .padding = 16}, ui::Text("Đăng ký", {.size = 24, .weight = 700}),
      Labeled("Tên", ui::TextField({.value = name,
                                    .placeholder = "Nguyễn Văn A",
                                    .on_submit = submit,
                                    .accessible_name = "Tên"})),
      Labeled("Mật khẩu", ui::TextField({.value = password,
                                         .password = true,
                                         .on_submit = submit,
                                         .accessible_name = "Mật khẩu"})),
      Labeled("Ghi chú", ui::TextField({.value = note,
                                        .placeholder = "Nhập tên trước",
                                        .disabled = [name] { return name.get().empty(); },
                                        .accessible_name = "Ghi chú"})),
      ui::Switch({.on = newsletter, .label = "Nhận bản tin qua thư"}),
      ui::Checkbox({.checked = agreed, .label = "Tôi đồng ý với điều khoản sử dụng"}),
      ui::Text(greeting),
      ui::Row({.gap = 8, .justify = ui::Justify::kEnd},
              ui::Button({.label = "Xoá",
                          .on_click =
                            [=] {
                              for (const auto& field : {name, password, note, greeting}) {
                                field.set("");
                              }
                              agreed.set(false);
                            }}),
              ui::Button({.label = "Gửi", .on_click = submit, .disabled = incomplete})));
  });
  return app->Run();
}
