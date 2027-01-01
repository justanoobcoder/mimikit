// App::Spawn: a long computation on another thread, with a LoadingLine while it runs.

#include <cstdlib>
#include <iostream>
#include <string>

#include <mimikit/mimikit.hpp>

namespace ui = mimikit;

namespace {

int CountPrimes(int end) {
  int count = 0;
  for (int number = 2; number < end; ++number) {
    bool prime = true;
    for (int factor = 2; prime && factor <= number / factor; ++factor) {
      prime = number % factor != 0;
    }
    count += prime ? 1 : 0;
  }
  return count;
}

}  // namespace

int main() {
  auto app = ui::App::Create({.id = "dev.mimikit.background"});
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  const ui::Signal<bool> running{false};
  const ui::Signal<std::string> result{std::string("Not counted yet")};
  const auto count = [&app, running, result] {
    running.set(true);
    // The first function runs on another thread, so it must not touch signals. The second one runs
    // on this thread again.
    app->Spawn([] { return CountPrimes(3'000'000); },
               [running, result](int primes) {
                 running.set(false);
                 result.set(std::to_string(primes) + " primes below 3,000,000");
               });
  };

  app->OpenWindow({.title = "Background work", .size = {.width = 420, .height = 200}}, [=] {
    return ui::Column(
      {},
      ui::Row({.gap = 12, .padding = 16, .align = ui::Align::kCenter},
              ui::Button({.label = "Count", .on_click = count, .disabled = running}),
              ui::Grow(ui::Text(result))),
      ui::LoadingLine({.active = running, .thickness = 2, .accessible_name = "Counting"}));
  });
  return app->Run();
}
