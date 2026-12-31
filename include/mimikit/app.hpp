#ifndef MIMIKIT_APP_HPP_
#define MIMIKIT_APP_HPP_

// The application: the connection to the window system, its windows and the event loop.

#include <chrono>
#include <concepts>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "mimikit/color.hpp"
#include "mimikit/element.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/prop.hpp"
#include "mimikit/shortcut.hpp"
#include "mimikit/signal.hpp"

namespace mimikit {

namespace testing {
class Harness;
}  // namespace testing

// The library's side of an App. Apps only see App.
class AppCore;

namespace detail {

// What App::Spawn hands to the library. Run is called on a worker thread, then Finish on the UI
// thread, where the job is also destroyed, whether or not they were called.
class Job {
 public:
  Job() = default;
  Job(const Job&) = delete;
  Job& operator=(const Job&) = delete;
  virtual ~Job() = default;

  virtual void Run() = 0;
  virtual void Finish() = 0;
};

// Whether `Done` can be called with what a work function returned, which is nothing for void.
template <typename Done, typename Result>
concept TakesResult =
  (std::is_void_v<Result> && std::invocable<Done>) ||
  (std::move_constructible<std::decay_t<Result>> && std::invocable<Done, std::decay_t<Result>>);

template <typename Work, typename Done>
class FunctionJob final : public Job {
 public:
  template <typename W, typename D>
  FunctionJob(W&& work, D&& done) : work_(std::forward<W>(work)), done_(std::forward<D>(done)) {}

  void Run() override {
    if constexpr (std::is_void_v<Result>) {
      std::invoke(std::move(work_));
    } else {
      result_.emplace(std::invoke(std::move(work_)));
    }
  }

  void Finish() override {
    if constexpr (std::is_void_v<Result>) {
      std::invoke(std::move(done_));
    } else {
      std::invoke(std::move(done_), std::move(*result_));
    }
  }

 private:
  using Result = std::invoke_result_t<Work>;
  struct Nothing {};

  Work work_;
  Done done_;
  std::conditional_t<std::is_void_v<Result>, Nothing, std::optional<std::decay_t<Result>>> result_;
};

}  // namespace detail

// Whether the widgets are drawn light or dark.
enum class ColorScheme : uint8_t {
  kSystem,  // What the user prefers; light while the system has not said.
  kLight,
  kDark,
};

// What draws the windows. The user has the last word: the environment variable MIMIKIT_RENDERER,
// set to "vulkan" or "opengl", overrides the choice of the app.
enum class RendererKind : uint8_t {
  kAuto,    // OpenGL, or Vulkan where only that runs on the GPU.
  kVulkan,  // Vulkan 1.3.
  kOpenGl,  // OpenGL ES 3.0.
};

// The labels of the menu of a TextField, for an app in another language.
struct TextMenuLabels {
  std::string undo{"Undo"};
  std::string redo{"Redo"};
  std::string cut{"Cut"};
  std::string copy{"Copy"};
  std::string paste{"Paste"};
  std::string select_all{"Select all"};
  std::string copy_link{"Copy link"};
};

// The names of the buttons of a title bar that mimikit draws, for an app in another language.
struct TitleBarLabels {
  std::string minimize{"Minimize"};
  std::string maximize{"Maximize"};
  std::string restore{"Restore"};  // In place of `maximize` while the window is maximized.
  std::string close{"Close"};
};

struct AppOptions {
  // Names the application to the window system, such as "dev.example.hello": the Wayland app id,
  // and the name of its .desktop file.
  std::string id{};
  // Told what goes wrong once the App exists, on the UI thread. Without it, errors are printed to
  // stderr. Either way, Run then returns EXIT_FAILURE.
  std::function<void(const Error&)> on_error{};
  // Told what is missing from a window that is otherwise drawn, such as the glyphs of a broken font
  // or a picture too large for the GPU, on the UI thread. The same message comes only once. Also
  // told each link or file that App::OpenUrl or App::OpenPath could not open, if that was given no
  // function to tell. Without it, warnings are printed to stderr. They do not change what Run
  // returns.
  std::function<void(const Error&)> on_warning{};
  // Of all windows. A signal, computed or function is followed.
  Prop<ColorScheme> color_scheme{ColorScheme::kSystem};
  // The color of what is on, selected, focused or most important, in both schemes: ThemeColor::
  // kAccent. What is drawn on it becomes black or white. Its alpha is ignored. It should stand
  // out from the light and the dark background; for one of each, give a signal that an Effect sets
  // by App::dark. Without it, the accent is blue.
  Prop<std::optional<Color>> accent{};
  // The background of all windows, ThemeColor::kBackground, in both schemes. The colors that lie on
  // it, such as those of buttons, fields, cards and lines, keep their distance to it, up to white
  // and black, and the text stays as it is: so choose a dark one for the dark scheme and a pale one
  // for the light one, by a signal as for `accent`, or force the scheme. Its alpha is ignored.
  // Without it, the background is that of the scheme.
  Prop<std::optional<Color>> background{};
  // The background of a list of pages beside the content, ThemeColor::kSidebar, as for
  // `background`. Without it, it keeps its distance to that. The text does not follow it: give
  // `sidebar_text` with one far from the background.
  Prop<std::optional<Color>> sidebar{};
  // The color of the text, ThemeColor::kText, as for `background`. Text that matters less, that of
  // disabled widgets and placeholders lie between it and the background. All of them are only as
  // easy to read as this one, which is taken as it is. Without it, the text is that of the scheme.
  Prop<std::optional<Color>> text{};
  // The color of the text in a Box or a SidePanel whose fill is ThemeColor::kSidebar, as for
  // `text`. All that lies there then takes colors that go with this text and the sidebar, such as a
  // dark one beside light content; of those below only `selected_row` is used there as it is, and
  // `error` as far as it can be read. Without it, a sidebar has the colors of the window.
  Prop<std::optional<Color>> sidebar_text{};
  // These replace single colors that otherwise follow the ones above, as for `background`. They are
  // taken as they are, so they must suit what they are drawn on, or what is drawn on them.
  //
  // ThemeColor::kSecondaryText, ThemeColor::kError and ThemeColor::kCard. Their alpha is ignored.
  Prop<std::optional<Color>> secondary_text{};
  Prop<std::optional<Color>> error{};
  Prop<std::optional<Color>> card{};
  // ThemeColor::kBorder, also of the lines that widgets draw. May be translucent, as may the next
  // two.
  Prop<std::optional<Color>> border{};
  // Behind the row of a ListView under the pointer.
  Prop<std::optional<Color>> hovered_row{};
  // Behind the selected row of a ListView with RowStyle::kSidebar or kPale, and a selected
  // Clickable. In the other row styles that has the color of `accent`.
  Prop<std::optional<Color>> selected_row{};
  // How large everything in the windows is shown, as a factor from 0.5 to 3: for a setting of the
  // app, as the scale of the screen comes on top by itself. Everything is laid out again at that
  // size and stays sharp. The sizes in WindowOptions are multiplied by it too, so a window that is
  // smaller than its `min_size` after a change grows, where the window system allows that. All
  // other lengths that the app gives or gets stay as they are at 1.
  Prop<float> zoom{1};
  // Of the text fields of all windows.
  TextMenuLabels text_menu{};
  // Of the title bars that mimikit draws. It only draws one where the window system leaves that to
  // the app, such as on GNOME; elsewhere these are not shown.
  TitleBarLabels title_bar{};
  // One that does not start is replaced by the other one, which on_warning is told.
  RendererKind renderer{RendererKind::kAuto};
  // Whether Run returns once no window is open. With false it goes on, also from the start, until
  // Quit: for an app that has work to finish after its window closed, or opens windows on demand.
  bool quit_with_last_window{true};
};

// Names a window, such as for a click on a notification. Like a Signal it is a cheap handle whose
// copies are the same one. Give each window one of its own, by WindowOptions::handle. UI thread
// only: another thread may only pass a copy on to App::Post, while the UI thread keeps one.
class WindowHandle {
 public:
  // Whether the window is the one that the user uses, also while one of its menus is open. Followed
  // like a signal. False while the window is not open; once the App is gone, it stays as it was.
  bool active() const { return link_->active.get(); }

  // Brings the window to the front and gives it the focus. `token` says what the user did for it,
  // in the form of xdg-activation: a notification, a tray and a launcher send one with a click.
  // Without one, the latest input in a window of this app counts, which is enough to go from one
  // window to another. If the desktop does not accept that, as for something that the user did not
  // ask for, it may only mark the window; nothing tells the app. Does nothing while the window is
  // not open.
  //
  //   app.Post([main, token] { main.Activate(token); });  // From the thread that heard of a click.
  void Activate(std::string token = {}) const;

  // Takes the keyboard focus from the widget that has it, as a click beside all widgets does. All
  // keys then go to WindowOptions::shortcuts, or while a dialog is open, to its own. For a key that
  // moves something which has no focus itself: a button that was clicked before would otherwise use
  // the Enter that comes next. Tab starts at the first widget then. Behind a dialog, the widget
  // gets the focus back once that closes. A FocusHandle::Focus in the same handler wins, whichever
  // comes first. Does nothing while the window is not open.
  //
  //   {.keys = {.key = "j"}, .on_press = [main, next] { main.ClearFocus(); next(); }}
  void ClearFocus() const;

 private:
  friend AppCore;
  struct Link {
    AppCore* app = nullptr;  // Null while the window is not open.
    uint64_t window = 0;
    Signal<bool> active{false};
  };

  std::shared_ptr<Link> link_ = std::make_shared<Link>();
};

struct WindowOptions {
  // Whether the window is open: false closes it, and closing it in any other way sets false, except
  // for destroying the App. Give each window a signal of its own, that is true.
  Signal<bool> open{true};
  // Called on the UI thread when the user closes the window, by its title bar or through the
  // window system. Returns whether it closes, so that the app can ask about unsaved changes first
  // and then set `open`. Without it, the window closes. Not called for `open`, App::Quit or an
  // error.
  //
  //   {.open = open, .on_close = [dirty, asking] {
  //      asking.set(dirty.Peek());
  //      return !dirty.Peek();
  //    }}
  std::function<bool()> on_close{};
  // In UTF-8. A signal, a computed or a function changes it while the window is open:
  //
  //   {.title = [name, dirty] { return (dirty.get() ? "*" : "") + name.get(); }}
  Prop<std::string> title{};
  // Used when the window system lets the window choose. A tiling compositor does not. Of the
  // content, without a title bar that mimikit draws.
  Size size{.width = 640, .height = 480};
  // The window does not open smaller, and the user cannot make it so, as far as the window system
  // allows. 0 for no limit. A tiling compositor may still do so. Of the content, like `size`.
  Size min_size{};
  // Whether the size may change. If not, the window keeps `size`, times AppOptions::zoom, and
  // cannot be maximized by its title bar. A tiling compositor then usually lets it float. For a
  // small window whose content does not need more room, such as a calculator. The window system
  // still decides, and `fullscreen` works as ever.
  bool resizable = true;
  // Only for keys that nothing in the window uses itself: a character without Ctrl, Alt or Super
  // goes into a focused text field, and in a focused list or Select to the item that starts with
  // it, if there is one. Not while a dialog, a menu or the list of a Select is open; a dialog has
  // its own, see DialogOptions::shortcuts. Of two with the same keys the first one counts. For an
  // ASCII digit or sign, `shift` is ignored, as it depends on the keyboard layout which of them
  // need it.
  //
  //   {.keys = {.key = "/"}, .on_press = [search] { search.Focus(); }}
  std::vector<WindowShortcut> shortcuts{};
  // Names this window from now on, as long as it is open.
  WindowHandle handle{};
  // The window that this one belongs to, such as that of a message being written to the main one:
  // this one stays above it, and a tiling compositor lets it float. Both can be used. It must be on
  // the screen already, and has no effect otherwise. If it closes, this one stays open.
  std::optional<WindowHandle> parent{};
  // Whether the window covers the whole screen, without a title bar: true asks the window system
  // for it, also when the window opens, and false gives the window its former size back. The window
  // system decides. When it refuses, or does either by itself, such as for a key binding of the
  // desktop, this follows, so that the app can show what goes with it. A key such as Escape does
  // nothing by itself. Give each window a signal of its own.
  //
  //   {.shortcuts = {{.keys = {.key = "F11"}, .on_press = [full] { full.set(!full.Peek()); }}},
  //    .fullscreen = full}
  Signal<bool> fullscreen{false};
  // Whether the window is maximized, in the same way: true asks for it, also when the window opens,
  // and this follows what the window system or the user does, such as with the title bar. Some
  // compositors ignore it while the window opens. Keeps its value while the window is fullscreen,
  // unless the window system says that it is maximized too. Save it, to open the window in the same
  // way next time. Give each window a signal of its own.
  Signal<bool> maximized{false};
  // Hides the pointer after it has rested for 3 seconds over the window, but only while that is
  // fullscreen, such as for a video. It comes back when it moves, clicks or scrolls.
  bool hide_idle_pointer = false;
};

// What the user chose in a file dialog: the absolute path of a file or directory, std::nullopt if
// the dialog was cancelled, or why there was none.
using FileResult = std::expected<std::optional<std::string>, Error>;

// As FileResult, for a dialog that takes several files. Empty if it was cancelled.
using FilesResult = std::expected<std::vector<std::string>, Error>;

// A kind of file that the user can pick in a file dialog, which then shows only such files:
//
//   {.name = "Pictures", .patterns = {"*.png", "*.jpg"}}
struct FileFilter {
  // Shown to the user. Must not be empty.
  std::string name{};
  // A file is shown if its name matches one of them. `*` stands for any text, `?` for any character
  // and `[jJ]` for one of those listed. Upper and lower case differ. Must not be empty; `*` shows
  // all files.
  std::vector<std::string> patterns{};
};

struct OpenFileOptions {
  // Of the dialog. Without it, the system chooses one.
  std::string title{};
  // The absolute path of the directory to start in. The system may start elsewhere, and does so
  // without it.
  std::string directory{};
  // The user picks one of them; the first one is set at the start. Without any, all files are
  // shown. They only help to find a file: the user may still choose another one, so check it.
  std::vector<FileFilter> filters{};
  // The place in `filters` of the one that is set, shown and written: the one at the start, or the
  // first for a place that is not in there, and the one the user left it at, set just before `done`
  // is called. Unchanged if the dialog was cancelled or the system does not tell.
  std::optional<Signal<int>> filter{};
};

struct OpenDirectoryOptions {
  // As for OpenFileOptions.
  std::string title{};
  // As for OpenFileOptions: where to start, not what is chosen.
  std::string directory{};
};

struct SaveFileOptions {
  // As for OpenFileOptions.
  std::string title{};
  // Suggested to the user as the name of the file, without a directory.
  std::string name{};
  // As for OpenFileOptions.
  std::string directory{};
  // As for OpenFileOptions. They do not add an extension to the name that the user types: `filter`
  // tells the app which one would be right.
  std::vector<FileFilter> filters{};
  // As for OpenFileOptions.
  std::optional<Signal<int>> filter{};
};

// A task that App::PostAfter runs later. Dropping the Timer does not cancel it, and copies are the
// same task. UI thread only.
class Timer {
 public:
  // Of no task.
  Timer() = default;

  // Destroys the task without running it. Does nothing once it has run, also from inside it, or
  // once the App is gone.
  void Cancel() const;

 private:
  friend AppCore;
  using Task = std::move_only_function<void()>;
  explicit Timer(const std::shared_ptr<Task>& task) : task_(task) {}

  std::weak_ptr<Task> task_;  // Owned by the App until it runs. Empty once cancelled.
};

// An application and its windows. The thread that creates it is the UI thread: it must be the main
// thread, and apart from Post only it may use the App, its signals and its Elements. A moved-from
// App may only be assigned to or destroyed.
//
// Handlers, tasks given to Post, the `done` of Spawn and effects run on the UI thread, inside a
// Batch: what they change takes effect together, before the next event is handled.
class App {
 public:
  // Connects to the window system and loads the list of fonts, while the GPU driver starts on the
  // render thread. A renderer that cannot start is reported later, by each window.
  //
  // Takes XDG_ACTIVATION_TOKEN out of the environment, with which the program that started this one
  // lets its first window come to the front. So call it before there are threads that use the
  // environment.
  static std::expected<App, Error> Create(AppOptions options);

  App(App&& other) noexcept;
  App& operator=(App&& other) noexcept;
  App(const App&) = delete;
  App& operator=(const App&) = delete;
  // Closes the windows that are still open. Tasks and jobs still waiting are dropped, and jobs that
  // are running are waited for. Must not be called from a handler, task or effect that the App
  // runs.
  ~App();

  // Opens a window with the content that `build` returns. `build` is called before this returns,
  // inside a Batch; what it reads subscribes nothing, not even the effect that opens the window. A
  // window that cannot be opened is reported to on_error.
  void OpenWindow(WindowOptions options, const std::function<Element()>& build);

  // Handles events until no window is open or Quit is called, and returns the exit code
  // for main: EXIT_FAILURE if anything was reported to on_error. Returns at once if no window is
  // open, without running the tasks that wait; for both see AppOptions::quit_with_last_window.
  // Losing the connection to the window system is an error. Must not be called from a handler, task
  // or effect that the App runs.
  int Run();

  // Whether the windows are dark now, by AppOptions::color_scheme: for an app that chooses colors
  // of its own, which follow it as they follow any Computed. Stays usable after the App, but then
  // no longer changes.
  //
  //   {.color = [dark = app.dark()] { return dark.get() ? kPale : kDeep; }}
  Computed<bool> dark() const;

  // Whether the user asked the system for less motion, for an app that moves things of its own.
  // The widgets follow it by themselves. Otherwise as `dark`.
  Computed<bool> reduced_motion() const;

  // Puts `text` on the clipboard, in place of what is there. For a handler of the user's input: the
  // window system may refuse it at other times, and without a window that was used nothing happens.
  // Neither is reported.
  //
  //   ui::Button({.label = "Copy all", .on_click = [&app, text] { app.SetClipboard(text.Peek());
  //   }})
  void SetClipboard(std::string text);

  // Makes Run return, leaving the windows open. Called before Run, the next Run returns at once.
  void Quit();

  // Runs `task` on the UI thread, in the order posted, while Run runs. Callable from any thread,
  // also before Run; the App must outlive the call, and must not be moved meanwhile. A task that
  // never runs is destroyed with the App. A task posted by another thread must not hold the last
  // copy of a signal, which belongs to the UI thread.
  void Post(std::move_only_function<void()> task);

  // As Post, but runs `task` once `delay` has passed, or soon after. UI thread only, also before
  // Run. Time that the computer sleeps may not count. It does not keep Run from returning.
  //
  //   copied.set(true);
  //   timer.Cancel();  // Of the copy before this one.
  //   timer = app.PostAfter(std::chrono::seconds(2), [copied] { copied.set(false); });
  Timer PostAfter(std::chrono::milliseconds delay, std::move_only_function<void()> task);

  // Runs `work` on a worker thread, and then `done` on the UI thread with what `work` returned, or
  // without arguments if it returned void. UI thread only, also before Run. There are a few
  // workers, so jobs start in the order spawned, and wait while all of them are busy. The same
  // workers decode images, so jobs that keep all of them busy also hold back the images that are
  // not shown yet.
  //
  // `work` must not use signals or the App, and what it shares with the UI thread needs a lock. It
  // is not run at all if the App is destroyed first. `done` runs while Run runs. Both functions and
  // the result are destroyed on the UI thread, so `done` may hold signals.
  //
  // A job cannot be cancelled and does not keep Run from returning, but ~App waits for it: a long
  // one needs a flag of the app that ends it.
  template <typename Work, typename Done>
    requires std::constructible_from<std::decay_t<Work>, Work> &&
             std::constructible_from<std::decay_t<Done>, Done> &&
             std::invocable<std::decay_t<Work>> &&
             detail::TakesResult<std::decay_t<Done>, std::invoke_result_t<std::decay_t<Work>>>
  void Spawn(Work&& work, Done&& done) {
    SpawnJob(std::make_unique<detail::FunctionJob<std::decay_t<Work>, std::decay_t<Done>>>(
      std::forward<Work>(work), std::forward<Done>(done)));
  }

  // Shows the file dialog of the system, to choose a file that exists, over the window that was
  // used last: that got the keyboard focus or a click. Returns at once: `done` is called with the
  // result later, once, on the UI thread and while Run runs. The windows can be used meanwhile, so
  // disable what must not open a second dialog. A failure, such as a system without file dialogs,
  // only goes to `done`. The dialog does not keep Run from returning, and closes with the App.
  //
  // Read the file in a job of Spawn, so that a slow disk does not hold up the windows:
  //
  //   app.OpenFile({.title = "Import"}, [&app](const ui::FileResult& file) {
  //     if (file && *file) {
  //       app.Spawn([path = **file] { return Read(path); }, [](Settings settings) { ... });
  //     }
  //   });
  void OpenFile(OpenFileOptions options, std::move_only_function<void(FileResult)> done);

  // As OpenFile, to choose one or more files.
  void OpenFiles(OpenFileOptions options, std::move_only_function<void(FilesResult)> done);

  // As OpenFile, to choose a directory that exists. Fails if the file dialog of the system can only
  // choose files, as that of old desktops.
  void OpenDirectory(OpenDirectoryOptions options, std::move_only_function<void(FileResult)> done);

  // As OpenFile, to choose where to save a file. It creates none. It may name a file that exists,
  // which the dialog usually has asked about: writing replaces it.
  void SaveFile(SaveFileOptions options, std::move_only_function<void(FileResult)> done);

  // Opens a link in the app that the user has for it, which may come to the front: "https://..." in
  // the browser, "mailto:..." in the mail app. Not for a file. The system may ask the user first
  // which app to take. Returns at once, and as for OpenFile, `done` is called later: with an error
  // if the system cannot open the link, else without, also if the user chose no app. Without
  // `done`, on_warning gets the error. The system may give up on it if the App is gone before that.
  //
  //   ui::Button({.label = "Website", .on_click = [&app] { app.OpenUrl("https://example.org"); }})
  void OpenUrl(const std::string& url,
               std::move_only_function<void(std::expected<void, Error>)> done = {});

  // As OpenUrl, for a file: shows it in the app that the user has for its kind, which gets it to
  // read. Not for a directory. Keep the file, as the other app may read it later.
  //
  //   {.on_click = [&app, saved] { app.OpenPath(saved); }}
  void OpenPath(const std::string& path,
                std::move_only_function<void(std::expected<void, Error>)> done = {});

 private:
  friend class testing::Harness;

  explicit App(std::unique_ptr<AppCore> core);

  void SpawnJob(std::unique_ptr<detail::Job> job);

  std::unique_ptr<AppCore> core_;
};

}  // namespace mimikit

#endif  // MIMIKIT_APP_HPP_
