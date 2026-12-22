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

  // Server thread only.
  wl_client* client_ = nullptr;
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
