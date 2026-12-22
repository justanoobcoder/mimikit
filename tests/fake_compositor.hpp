#ifndef MIMIKIT_TESTS_FAKE_COMPOSITOR_HPP_
#define MIMIKIT_TESTS_FAKE_COMPOSITOR_HPP_

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <wayland-server.h>

namespace mimikit::testing {

struct FakeOptions {
  bool compositor = true;
  bool wm_base = true;
  bool viewporter = true;
  bool fractional_scale = true;
  bool decoration = true;
  bool cursor_shape = true;
  uint32_t text_input_version = 1;  // 0 leaves the manager out.
  uint32_t seat_version = 8;        // 0 leaves the wl_seat out.
  // Sent to every new wl_keyboard; empty sends the no_keymap format.
  std::string keymap;
  // wl_keyboard.repeat_info, from version 4. Off by default, so that a slow test sees no repeats.
  int32_t repeat_rate = 0;   // Per second.
  int32_t repeat_delay = 0;  // Milliseconds.
};

// What the client asked for so far.
struct FakeState {
  int commits = 0;
  int buffer_attaches = 0;
  std::string app_id;
  std::string title;
  uint32_t decoration_mode = 0;  // 0 if none was requested.
  std::pair<int32_t, int32_t> viewport_destination = {0, 0};
  std::vector<uint32_t> acked_serials;
  int frame_requests = 0;
  std::vector<uint32_t> pongs;
  std::vector<std::string> destroyed;  // Interface names, in the order destroyed.
  int pointers = 0;                    // wl_pointer objects asked for.
  int keyboards = 0;
  // The requests of zwp_text_input_v3 in order, such as "text abc 1 2", with "commit" as the last
  // of each group.
  std::vector<std::string> text_input;
  uint32_t text_input_commits = 0;
  std::vector<std::pair<uint32_t, uint32_t>> cursor_shapes;  // Serial and shape of each.
};

// A Wayland server with just enough of a compositor for one window, running on its own thread.
// Creating it points $WAYLAND_SOCKET at it, so the next `wl_display_connect` reaches this server
// and never the user's compositor. All methods are for the test's thread.
class FakeCompositor {
 public:
  explicit FakeCompositor(const FakeOptions& options = {});
  FakeCompositor(const FakeCompositor&) = delete;
  FakeCompositor& operator=(const FakeCompositor&) = delete;
  ~FakeCompositor();

  FakeState state();

  // Waits until `done` accepts the state. Returns false after a few seconds without that.
  bool WaitFor(const std::function<bool(const FakeState&)>& done);

  // Each sends events to the window the client made, which the server must have seen already.
  // Returns the serial of the xdg_surface.configure.
  uint32_t Configure(int32_t width, int32_t height);
  void PreferredScale(uint32_t scale);
  void Close();
  void Ping(uint32_t serial);
  // Answers every frame request made so far.
  void FinishFrames();
  // Raises a protocol error on the xdg_surface.
  void PostSurfaceError(uint32_t code);
  // Drops the client's connection.
  void Disconnect();

  // The seat. What needs a wl_pointer or a wl_keyboard does nothing while the client has none.
  void SetCapabilities(uint32_t capabilities);

  // Positions are surface coordinates. Returns the serial of the enter.
  uint32_t PointerEnter(double x, double y);
  void PointerLeave();
  void PointerMotion(double x, double y);
  void PointerButton(uint32_t button, bool pressed, uint32_t time = 0);
  void PointerAxis(uint32_t axis, double value);
  void PointerAxisDiscrete(uint32_t axis, int32_t steps);
  void PointerAxisValue120(uint32_t axis, int32_t value);
  // Ends a group of pointer events. Sends nothing to a wl_pointer too old for frames.
  void PointerFrame();

  // `held` are evdev key codes, as for `Key`.
  void KeyboardEnter(const std::vector<uint32_t>& held = {});
  void KeyboardLeave();
  void Key(uint32_t key, bool pressed);
  // The text input, for the window. Events other than these only take effect with a done.
  void TextInputEnter();
  void TextInputLeave();
  void Preedit(const char* text, int32_t cursor_begin, int32_t cursor_end);
  void CommitString(const char* text);
  void DeleteSurrounding(uint32_t before, uint32_t after);
  // With the number of commits seen as the serial, less `behind`.
  void TextInputDone(uint32_t behind = 0);
  void Modifiers(uint32_t depressed, uint32_t group = 0);

 private:
  // The request handlers, defined with the server's protocol headers.
  struct Handlers;

  // Runs `task` on the server thread, sends what it queued and waits for it.
  void Invoke(const std::function<void()>& task);
  void Update(const std::function<void(FakeState&)>& change);
  void Serve();

  wl_display* display_ = nullptr;
  int wake_fd_ = -1;
  wl_event_source* wake_source_ = nullptr;
  std::thread thread_;

  // Sends to `resource` with `send`, on the server thread, if the client has that resource.
  void Send(wl_resource* const& resource, const std::function<void()>& send);

  const FakeOptions options_;

  // Server thread only.
  wl_client* client_ = nullptr;
  wl_resource* seat_ = nullptr;
  wl_resource* surface_ = nullptr;  // The newest one.
  wl_resource* pointer_ = nullptr;
  wl_resource* keyboard_ = nullptr;
  wl_resource* text_input_ = nullptr;
  wl_resource* wm_base_ = nullptr;
  wl_resource* xdg_surface_ = nullptr;
  wl_resource* toplevel_ = nullptr;
  wl_resource* fractional_scale_ = nullptr;
  std::vector<wl_resource*> frames_;
  bool in_task_ = false;
  bool stop_ = false;

  std::mutex mutex_;
  std::condition_variable changed_;
  FakeState state_;                              // Guarded by `mutex_`.
  const std::function<void()>* task_ = nullptr;  // Guarded by `mutex_`.
};

}  // namespace mimikit::testing

#endif  // MIMIKIT_TESTS_FAKE_COMPOSITOR_HPP_
