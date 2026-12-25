#include "inbox.hpp"

#include <cstdlib>
#include <iostream>

#include <mimikit/mimikit.hpp>

int main() {
  const mimikit::Signal<float> zoom{1};
  auto app = mimikit::App::Create(InboxOptions(zoom));
  if (!app) {
    std::cerr << app.error().message << '\n';
    return EXIT_FAILURE;
  }
  OpenInbox(*app, zoom);
  return app->Run();
}
