#ifndef MIMIKIT_TESTING_HPP_
#define MIMIKIT_TESTING_HPP_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/role.hpp"
#include "mimikit/shortcut.hpp"

// Runs the windows of an app in a test, without a window system and without drawing them. In a
// library of its own, for the tests only: the `mimikit-testing` pkg-config module.

namespace mimikit::testing {

// Why a test could not go on.
struct Failure {
  std::string message{};
  std::source_location where{};  // The call in the test. Not known for an error of the App.
};

struct TestOptions {
  // As for App::Create. Without its on_error, an error is a Failure.
  AppOptions app{};
  // Told when a widget is not found, cannot be used the way the test wants, and the like. The call
  // that failed then does nothing and returns something empty. Usually passes the message on to the
  // framework of the tests, and must not throw, as mimikit is built without exceptions: FAIL_CHECK
  // of doctest and Catch2 or ADD_FAILURE of GoogleTest, but not FAIL. Without it, the message is
  // printed and the process ends.
  //
  //   {.on_failure = [](const Failure& failure) { FAIL_CHECK(failure.message); }}
  std::function<void(const Failure&)> on_failure{};
};

// What to look for, as a screen reader would tell the user. What is not set does not matter.
struct Query {
  std::optional<Role> role{};
  // The whole name: the label of a button, the text of a Text, what `accessible_name` says.
  std::string name{};
  std::string name_contains{};
  // Which one of several that match, from 0, in reading order. Without it, a call that needs one
  // fails if there are more.
  std::optional<size_t> nth{};
};

// A widget, or a part of one such as a link, as it was when it was looked up.
struct Node {
  Role role = Role::kGroup;
  std::string name{};
  std::string description{};  // Such as a tooltip.
  // What is written in a text field, or a text that can be selected. Empty for a password.
  std::string text{};
  std::optional<double> value{};  // Of a slider or a progress bar.
  bool disabled = false;
  bool focused = false;  // Also while the window is not in use.
  bool checked = false;
  bool mixed = false;  // Neither checked nor not.
  bool selected = false;
  bool expanded = false;  // Its menu or list is open.
  bool invalid = false;   // A text field that shows an error.
  bool visible = false;   // Not scrolled out of view. It may be behind a dialog.
  Rect bounds{};          // In the window, or in the menu that it is in.
};

enum class MouseButton : uint8_t { kLeft, kRight, kMiddle };

struct ClickOptions {
  MouseButton button = MouseButton::kLeft;
  int count = 1;  // 2 for a double click.
  // Held meanwhile.
  bool control = false;
  bool shift = false;
};

class Harness;

// An open window, or with Within a part of it. Only names it: copies are the same window, and it
// may be closed meanwhile, after which most calls fail. Must not be used after the TestApp is
// gone.
//
// A menu, or the list of a Select, belongs to the window that opened it, and is looked through
// after it. Rows of a ListView that are far out of view do not exist, and are not found.
//
// Every action goes through the window as the input of a user does. So it fails for what a user
// could not reach: what is disabled, or behind a dialog or an open menu. It returns once all that
// follows from it is done, see TestApp::Settle, but no time passes.
class TestWindow {
 public:
  bool is_open() const;
  std::string title() const;
  bool active() const;  // It has the keyboard focus, itself or by its menu.
  Size size() const;
  bool fullscreen() const;
  bool maximized() const;

  // Whether there is anything like this, also out of view or behind a dialog.
  bool Has(const Query& query) const;
  // Returns the one that matches; fails if there is none, or more.
  Node Get(const Query& query,
           const std::source_location& where = std::source_location::current()) const;
  std::vector<Node> All(const Query& query) const;
  // Looks only in what matches, such as a dialog or a row: for each call again, so that it may
  // change meanwhile. A Dialog is a node of its own, but its menus are not in it.
  TestWindow Within(const Query& query,
                    const std::source_location& where = std::source_location::current()) const;
  // Returns all there is, a line for each node, to look at while writing a test. Each Failure has
  // it too.
  std::string Tree() const;

  // Moves the mouse to the widget and clicks. Scrolls there first if it is out of view, and
  // brings the window to the front.
  void Click(const Query& query, const ClickOptions& options = {},
             const std::source_location& where = std::source_location::current()) const;
  // Moves the mouse there. A tooltip needs TestApp::Advance to show.
  void Hover(const Query& query,
             const std::source_location& where = std::source_location::current()) const;
  // Presses the left button on `from` and lets go of it on `to`, which must be in view, or `by`
  // further right and down.
  void Drag(const Query& from, const Query& to,
            const std::source_location& where = std::source_location::current()) const;
  void DragBy(const Query& from, Point by,
              const std::source_location& where = std::source_location::current()) const;
  // Scrolls what is under the mouse at `over`, as fingers on a touchpad do: positive shows what is
  // further right or down. It also swipes a Swipeable.
  void Scroll(const Query& over, Point by,
              const std::source_location& where = std::source_location::current()) const;
  // Moves the mouse there and presses the left button, which ReleaseMouse lets go of where the
  // mouse is then, for what happens in between.
  void HoldMouse(const Query& query,
                 const std::source_location& where = std::source_location::current()) const;
  void ReleaseMouse(const std::source_location& where = std::source_location::current()) const;
  // Moves the mouse further right and down from where it is, which must be in the window. Past the
  // edge it leaves the window, unless the button is held.
  void MoveMouse(Point by,
                 const std::source_location& where = std::source_location::current()) const;
  // Takes the mouse out of the window, also while the button is held, as a desktop does that locks
  // the screen.
  void LeaveMouse(const std::source_location& where = std::source_location::current()) const;
  // Drops files of another app on a DropArea.
  void DropFiles(const Query& on, const std::vector<std::string>& paths,
                 const std::source_location& where = std::source_location::current()) const;

  // The keyboard goes to what has the focus. These fail while another window is active.

  // Types each character by a key of its own. '\n' is Enter and '\t' is Tab. Fails if one of them
  // makes another window active and there is more to type.
  void Type(std::string_view text,
            const std::source_location& where = std::source_location::current()) const;
  // Presses a key: {.key = "Enter"}, {.control = true, .key = "k"}. Its name is as in Shortcut,
  // and also "Tab" and "Menu".
  void Press(const Shortcut& keys, int times = 1,
             const std::source_location& where = std::source_location::current()) const;
  // Presses a key as Press does, which ReleaseKey lets go of. It does not repeat meanwhile.
  void HoldKey(const Shortcut& keys,
               const std::source_location& where = std::source_location::current()) const;
  void ReleaseKey(const std::source_location& where = std::source_location::current()) const;
  // As an input method, such as one for Vietnamese or Chinese: shows `text` as being written in the
  // text field, in place of what it showed before, and `Commit` writes `text` instead of it. Not
  // with `digits_only`, which takes no input method.
  void Compose(const std::string& text,
               const std::source_location& where = std::source_location::current()) const;
  void Commit(const std::string& text,
              const std::source_location& where = std::source_location::current()) const;

  // While the window is fullscreen or maximized, it gets this size afterwards. One that is not
  // WindowOptions::resizable keeps its own.
  void Resize(Size size, const std::source_location& where = std::source_location::current()) const;
  // Brings the window to the front, or has the user go to another app.
  void SetActive(bool active,
                 const std::source_location& where = std::source_location::current()) const;
  // Makes the window fullscreen or ends that, as the desktop does for a key binding of its own.
  // With false after the app has asked for it, as a desktop that refuses. A fullscreen window has
  // 1920 x 1080 pixels.
  void SetFullscreen(bool fullscreen,
                     const std::source_location& where = std::source_location::current()) const;
  // The same for a maximized window, which has that size too.
  void SetMaximized(bool maximized,
                    const std::source_location& where = std::source_location::current()) const;
  // Closes the window as the user does, so WindowOptions::on_close may keep it open.
  void Close(const std::source_location& where = std::source_location::current()) const;

 private:
  friend class Harness;
  friend class TestApp;

  // Names a node: see AccessibleId.
  struct Scope {
    uint64_t widget = 0;
    uint32_t part = 0;
  };

  TestWindow(Harness* harness, uint64_t id) : harness_(harness), id_(id) {}

  Harness* harness_;
  uint64_t id_;
  std::optional<Scope> scope_{};
};

// What an open file dialog asks the user for.
struct FileDialog {
  std::string title{};
  std::string name{};       // Suggested for a file to save.
  std::string directory{};  // Where it starts.
  bool save = false;
  bool multiple = false;
  bool choose_directory = false;
};

// An App whose windows are only in memory, on a clock that stands still but for Advance. The code
// of the app opens its windows with app() as it always does; do not call App::Run.
//
//   TEST_CASE("a new item is added by Enter") {
//     auto test = TestApp::Create({.on_failure = Report});
//     OpenMainWindow(test->app());
//     const TestWindow window = test->window();
//     window.Click({.role = Role::kTextField, .name = "New item"});
//     window.Type("Milk\n");
//     CHECK(window.Has({.role = Role::kListItem, .name = "Milk"}));
//   }
//
// Belongs to one thread, which is the UI thread of the App. Must not be used from code that the App
// runs. Texts have the fonts of the system, so sizes differ between computers.
class TestApp {
 public:
  // Fails without fonts.
  static std::expected<TestApp, Error> Create(TestOptions options = {});

  TestApp(TestApp&& other) noexcept;
  TestApp& operator=(TestApp&& other) noexcept;
  TestApp(const TestApp&) = delete;
  TestApp& operator=(const TestApp&) = delete;
  ~TestApp();

  // Stays where it is for as long as the TestApp, also if that is moved.
  App& app();

  // The open windows, in the order they were opened.
  std::vector<TestWindow> windows();
  // Returns the one with this title, or without a title the only one. Fails if there is none, or
  // more.
  TestWindow window(std::string_view title = {},
                    const std::source_location& where = std::source_location::current());

  // Does what waits: tasks of App::Post, jobs of App::Spawn, which run on this thread one after the
  // other, and what the windows have to show. Every action of a TestWindow ends with it. Call it
  // after the test has changed something itself, such as a signal.
  void Settle(const std::source_location& where = std::source_location::current());
  // Lets time pass at once, with all that happens on the way: App::PostAfter, toasts that go,
  // animations.
  void Advance(std::chrono::milliseconds time,
               const std::source_location& where = std::source_location::current());
  // Settles until `done` returns true, for what other threads of the app do, which come back by
  // App::Post. Returns false if that takes longer than `most`, of real time.
  bool WaitUntil(const std::function<bool()>& done,
                 std::chrono::milliseconds most = std::chrono::seconds(5),
                 const std::source_location& where = std::source_location::current());

  // The clipboard, which is not that of the system.
  const std::string& clipboard() const;
  void SetClipboard(std::string text);

  // What the user prefers in all apps. Light and with motion until told.
  void SetDark(bool dark);
  void SetReducedMotion(bool reduced);

  // Returns the links and files given to App::OpenUrl and App::OpenPath since the last call.
  // A file has its absolute path, without symbolic links. Nothing is opened, and they are told that
  // it worked.
  std::vector<std::string> TakeOpened();

  // The file dialog that is open, the oldest one if there are more. Nothing shows it: the test
  // answers for the user.
  std::optional<FileDialog> file_dialog() const;
  // Closes it with the paths that were chosen, none if it was cancelled, or an Error.
  void AnswerFileDialog(FilesResult result,
                        const std::source_location& where = std::source_location::current());

 private:
  explicit TestApp(std::unique_ptr<Harness> harness);

  std::unique_ptr<Harness> harness_;
};

}  // namespace mimikit::testing

#endif  // MIMIKIT_TESTING_HPP_
