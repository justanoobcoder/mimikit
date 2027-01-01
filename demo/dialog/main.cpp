// Dialog: a name is changed in a draft, which only OK takes over.

#include <cstdlib>
#include <iostream>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

ui::Element RenameForm(const ui::Signal<std::string>& name, const ui::Signal<std::string>& draft,
                       const ui::Signal<bool>& open) {
  const ui::Computed<bool> empty([draft] { return draft.get().empty(); });
  const auto accept = [=] {
    if (!empty.Peek()) {
      name.set(draft.Peek());
      open.set(false);
    }
  };
  return ui::Column(
    {.gap = 12}, ui::TextField({.value = draft, .on_submit = accept, .accessible_name = "Name"}),
    ui::Row(
      {.gap = 8, .justify = ui::Justify::kEnd},
      ui::Button({.label = "Cancel", .on_click = [open] { open.set(false); }}),
      ui::Button(
        {.label = "OK", .on_click = accept, .disabled = empty, .kind = ui::ButtonKind::kPrimary})));
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.dialog"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<std::string> name{std::string("Untitled")};
  const ui::Signal<std::string> draft{std::string()};
  const ui::Signal<bool> open{false};

  app->OpenWindow({.title = "Dialog", .size = {.width = 480, .height = 320}}, [=] {
    return ui::Column(
      {.gap = 12, .padding = 16, .align = ui::Align::kStart}, ui::Text(name),
      ui::Button({.label = "Rename...",
                  .on_click =
                    [=] {
                      draft.set(name.Peek());
                      open.set(true);
                    }}),
      ui::Dialog({.open = open, .title = "Rename"}, [=] { return RenameForm(name, draft, open); }));
  });
  return app->Run();
}
