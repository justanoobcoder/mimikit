// A second window over the first one, which asks before it closes with unsaved text.

#include <cstdlib>
#include <iostream>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

ui::Element Note(const ui::Signal<std::string>& note, const ui::Signal<bool>& open,
                 const ui::Signal<bool>& asking) {
  const auto discard = [=] {
    note.set("");
    asking.set(false);
    open.set(false);
  };
  return ui::Column(
    {.padding = 16}, ui::Grow(ui::TextArea({.value = note, .placeholder = "Close me with text"})),
    ui::Dialog({.open = asking, .title = "Discard the note?"}, [=] {
      return ui::Row(
        {.gap = 8, .justify = ui::Justify::kEnd},
        ui::Button({.label = "Keep writing", .on_click = [asking] { asking.set(false); }}),
        ui::Button({.label = "Discard", .on_click = discard}));
    }));
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.windows"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::WindowHandle main_window;
  const ui::WindowHandle note_window;
  const ui::Signal<bool> open{false};
  const ui::Signal<bool> asking{false};
  const ui::Signal<std::string> note{std::string()};

  const auto open_note = [=, &app] {
    if (open.Peek()) {
      note_window.Activate();
      return;
    }
    open.set(true);
    app->OpenWindow(
      {.open = open,
       .on_close =
         [note, asking] {
           asking.set(!note.Peek().empty());
           return note.Peek().empty();
         },
       .title = [note] { return std::string(note.get().empty() ? "" : "*") + "Note"; },
       .size = {.width = 360, .height = 240},
       .handle = note_window,
       .parent = main_window},
      [=] { return Note(note, open, asking); });
  };

  app->OpenWindow(
    {.title = "Windows", .size = {.width = 420, .height = 200}, .handle = main_window}, [=] {
      return ui::Column({.gap = 12, .padding = 16, .align = ui::Align::kStart},
                        ui::Text([main_window] {
                          return std::string(main_window.active() ? "This window has the focus"
                                                                  : "Another window has the focus");
                        }),
                        ui::Button({.label = "Write a note", .on_click = open_note}));
    });
  return app->Run();
}
