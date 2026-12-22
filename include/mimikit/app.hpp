#ifndef MIMIKIT_APP_HPP_
#define MIMIKIT_APP_HPP_

// The application: the connection to the window system, its windows and the event loop.

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <string>

#include "mimikit/element.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/prop.hpp"
#include "mimikit/signal.hpp"

namespace mimikit {

// The library's side of an App. Apps only see App.
class AppCore;

// Whether the widgets are drawn light or dark.
enum class ColorScheme : uint8_t {
  kSystem,  // What the user prefers; light while the system has not said.
  kLight,
  kDark,
};

struct AppOptions {
  // Names the application to the window system, such as "dev.example.hello": the Wayland app id,
  // and the name of its .desktop file.
  std::string id{};
  // Told what goes wrong once the App exists, on the UI thread. Without it, errors are printed to
  // stderr. Either way, Run then returns EXIT_FAILURE.
  std::function<void(const Error&)> on_error{};
  // Of all windows. A signal, computed or function is followed.
  Prop<ColorScheme> color_scheme{ColorScheme::kSystem};
};

struct WindowOptions {
  std::string title{};
  // Used when the window system lets the window choose. A tiling compositor does not.
  Size size{.width = 640, .height = 480};
};

// An application and its windows. The thread that creates it is the UI thread: it must be the main
// thread, and apart from Post only it may use the App, its signals and its Elements. A moved-from
// App may only be assigned to or destroyed.
//
// Handlers, tasks given to Post and effects run on the UI thread, inside a Batch: what they change
// takes effect together, before the next event is handled.
class App {
 public:
  // Connects to the window system and loads the list of fonts, while the GPU driver starts on the
  // render thread. A renderer that cannot start is reported later, by each window.
  static std::expected<App, Error> Create(AppOptions options);

  App(App&& other) noexcept;
  App& operator=(App&& other) noexcept;
  App(const App&) = delete;
  App& operator=(const App&) = delete;
  // Closes the windows that are still open. Tasks still waiting are dropped. Must not be called
  // from a handler, task or effect that the App runs.
  ~App();

  // Opens a window with the content that `build` returns. `build` is called before this returns,
  // inside a Batch; what it reads subscribes nothing, not even the effect that opens the window. A
  // window that cannot be opened is reported to on_error.
  void OpenWindow(WindowOptions options, const std::function<Element()>& build);

  // Handles events until no window is open or Quit is called, and returns the exit code
  // for main: EXIT_FAILURE if anything was reported to on_error. Returns at once if no window is
  // open, without running the tasks that wait. Losing the connection to the window system is an
  // error. Must not be called from a handler, task or effect that the App runs.
  int Run();

  // Whether the windows are dark now, by AppOptions::color_scheme: for an app that chooses colors
  // of its own, which follow it as they follow any Computed, such as
  // `{.color = [dark = app.dark()] { return dark.get() ? kPale : kDeep; }}`. Stays usable after the
  // App, but then no longer changes.
  Computed<bool> dark() const;

  // Makes Run return, leaving the windows open. Called before Run, the next Run returns at once.
  void Quit();

  // Runs `task` on the UI thread, in the order posted, while Run runs. Callable from any thread,
  // also before Run; the App must outlive the call, and must not be moved meanwhile. A task that
  // never runs is destroyed with the App. A task posted by another thread must not hold the last
  // copy of a signal, which belongs to the UI thread.
  void Post(std::move_only_function<void()> task);

 private:
  explicit App(std::unique_ptr<AppCore> core);

  std::unique_ptr<AppCore> core_;
};

}  // namespace mimikit

#endif  // MIMIKIT_APP_HPP_
