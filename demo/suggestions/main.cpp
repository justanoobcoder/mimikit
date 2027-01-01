// A TextField that completes what is typed, from a Popover that leaves it the focus.

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

// Returns the cities that `text` is a part of, in any case, but for one that is already written
// out.
std::vector<std::string> Find(const std::string& text) {
  const auto lower = [](unsigned char letter) { return std::tolower(letter); };
  std::vector<std::string> found;
  // "Hà Nội" is for trying the suggestions with an input method.
  for (const std::string city : {"Amsterdam", "Berlin", "Hà Nội", "London", "Madrid", "Milan"}) {
    // Empty for an empty `text` too.
    const auto match = std::ranges::search(city, text, {}, lower, lower);
    if (!match.empty() && text != city) {
      found.push_back(city);
    }
  }
  return found;
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.suggestions"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<std::string> city{std::string()};
  const ui::Signal<bool> open{false};
  const ui::Signal<std::size_t> marked{0};
  const ui::Computed<std::vector<std::string>> found([city] { return Find(city.get()); });
  // Other suggestions open the list again after Escape has closed it.
  const ui::Effect suggest([=] {
    open.set(!found.get().empty());
    marked.set(0);
  });

  const auto choose = [city](const std::string& name) { city.set(name); };
  const auto mark = [found, marked](std::size_t step) {
    marked.set((marked.Peek() + step) % found.Peek().size());
  };
  const auto take = [=] { choose(found.Peek()[marked.Peek()]); };
  const auto closed = [open] { return !open.get(); };

  app->OpenWindow({.title = "Suggestions", .size = {.width = 360, .height = 320}}, [=] {
    return ui::Column(
      {.padding = 16},
      ui::Popover(
        {.open = open,
         .align = ui::Align::kStretch,
         .takes_focus = false,
         .padding = 4,
         .accessible_name = "Suggestions"},
        ui::TextField(
          {.value = city,
           .placeholder = "A city, such as Milan",
           .shortcuts = {{.keys = {.key = "Down"},
                          .on_press = [mark] { mark(1); },
                          .disabled = closed,
                          .repeats = true},
                         {.keys = {.key = "Up"},
                          .on_press = [mark, found] { mark(found.Peek().size() - 1); },
                          .disabled = closed,
                          .repeats = true},
                         {.keys = {.key = "Enter"}, .on_press = take, .disabled = closed},
                         {.keys = {.key = "Tab"}, .on_press = take, .disabled = closed}}}),
        [=] {
          return ui::Column({}, ui::For(
                                  found, [](const std::string& name) { return name; },
                                  [=](const ui::Signal<std::string>& name) {
                                    return ui::Clickable(
                                      {.on_click = [choose, name] { choose(name.Peek()); },
                                       .selected =
                                         [=] {
                                           const std::vector<std::string> names = found.get();
                                           return marked.get() < names.size() &&
                                                  names[marked.get()] == name.get();
                                         }},
                                      ui::Box({.padding = ui::Insets::All(6)}, ui::Text(name)));
                                  }));
        }));
  });
  return app->Run();
}
