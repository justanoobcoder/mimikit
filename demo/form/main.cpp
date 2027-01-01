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
      greeting.set("Hello, " + name.Peek() + "!");
    }
  };

  app->OpenWindow({.title = "Form", .size = {.width = 420, .height = 480}}, [=] {
    return ui::Column(
      {.gap = 12, .padding = 16}, ui::Text("Sign up", {.size = 24, .weight = 700}),
      Labeled("Name", ui::TextField({.value = name,
                                     .placeholder = "Jane Doe",
                                     .on_submit = submit,
                                     .accessible_name = "Name"})),
      Labeled("Password", ui::TextField({.value = password,
                                         .password = true,
                                         .on_submit = submit,
                                         .accessible_name = "Password"})),
      Labeled("Note", ui::TextField({.value = note,
                                     .placeholder = "Enter a name first",
                                     .disabled = [name] { return name.get().empty(); },
                                     .accessible_name = "Note"})),
      ui::Switch({.on = newsletter, .label = "Send me the newsletter"}),
      ui::Checkbox({.checked = agreed, .label = "I agree to the terms of use"}), ui::Text(greeting),
      ui::Row({.gap = 8, .justify = ui::Justify::kEnd},
              ui::Button({.label = "Clear",
                          .on_click =
                            [=] {
                              for (const auto& field : {name, password, note, greeting}) {
                                field.set("");
                              }
                              agreed.set(false);
                            }}),
              ui::Button({.label = "Send", .on_click = submit, .disabled = incomplete})));
  });
  return app->Run();
}
