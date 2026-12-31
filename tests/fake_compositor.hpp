#ifndef MIMIKIT_TESTS_FAKE_COMPOSITOR_HPP_
#define MIMIKIT_TESTS_FAKE_COMPOSITOR_HPP_

#include <array>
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
  uint32_t wm_base_version = 3;  // 0 leaves the xdg_wm_base out.
  bool viewporter = true;
  bool fractional_scale = true;
  bool decoration = true;
  bool cursor_shape = true;
  bool exporter = true;  // Of xdg-foreign.
  bool activation = true;
  uint32_t text_input_version = 1;   // 0 leaves the manager out.
  uint32_t seat_version = 8;         // 0 leaves the wl_seat out.
  uint32_t data_device_version = 3;  // Of wl_data_device_manager; 0 leaves it out.
  bool data_device_first = false;    // Announces it before the wl_seat.
  uint32_t source_actions = 3;       // Of what is dragged: copying is 1, moving 2.
  bool refuse_drag_action = false;   // Chooses none, whatever the client asks for.
  bool primary_selection = true;
  bool refuse_primary = false;  // Ignores a primary selection of the client.
  // Sent to every new wl_keyboard; empty sends the no_keymap format.
  std::string keymap;
  // wl_keyboard.repeat_info, from version 4. Off by default, so that a slow test sees no repeats.
  int32_t repeat_rate = 0;   // Per second.
  int32_t repeat_delay = 0;  // Milliseconds.
};

// An xdg_popup the client made or moved, with what its xdg_positioner said.
struct FakePopup {
  int parent = -1;  // The surface it belongs to, counted as for `Target`.
  std::pair<int32_t, int32_t> size = {0, 0};
  std::array<int32_t, 4> anchor_rect = {0, 0, 0, 0};  // x, y, width, height.
  uint32_t anchor = 0;
  uint32_t gravity = 0;
  uint32_t constraint_adjustment = 0;
  std::pair<int32_t, int32_t> parent_size = {0, 0};  // 0 if not said.
  uint32_t grab_serial = 0;                          // 0 without a grab of the wl_seat.
};

// What the client asked for so far.
struct FakeState {
  int commits = 0;
  int buffer_attaches = 0;
  std::string app_id;
  std::pair<int32_t, int32_t> min_size;  // Of the newest xdg_toplevel that asked.
  std::pair<int32_t, int32_t> max_size;  // Likewise.
  std::string title;
  uint32_t decoration_mode = 0;  // 0 if none was requested.
  // The requests of xdg_toplevel that a title bar makes, in order, such as "resize 7 1".
  std::vector<std::string> window_requests;
  std::vector<int> parents;  // The surface of each xdg_toplevel.set_parent; -1 for none.
  std::pair<int32_t, int32_t> viewport_destination = {0, 0};
  std::vector<uint32_t> acked_serials;
  int frame_requests = 0;
  std::vector<uint32_t> pongs;
  std::vector<std::string> destroyed;  // Interface names, in the order destroyed.
  std::vector<int> seat_binds;         // The wl_seat of each bind, counted as for `RemoveSeat`.
  int pointers = 0;                    // wl_pointer objects asked for.
  int keyboards = 0;
  // The requests of zwp_text_input_v3 in order, such as "text abc 1 2", with "commit" as the last
  // of each group.
  std::vector<std::string> text_input;
  uint32_t text_input_commits = 0;
  // Serial and shape of each; the shape is 0 when the pointer was hidden.
  std::vector<std::pair<uint32_t, uint32_t>> cursor_shapes;
  int data_devices = 0;
  std::vector<std::string> source_types;    // Offered by the newest wl_data_source.
  std::vector<uint32_t> selection_serials;  // Of each wl_data_device.set_selection.
  std::vector<uint32_t> primary_serials;    // Of each primary selection.
  std::vector<std::string> received_types;  // Of each offer's receive, also a primary one.
  // Of xdg-activation, such as "token 7 0" with the serial and the surface of a request, which is
  // answered with "token0" and so on, and "activate token0 1" with that of an activation.
  std::vector<std::string> activations;
  int tokens = 0;            // Asked for so far.
  std::vector<int> exports;  // The surface of each export_toplevel.
  // What the client says of a drag, such as "accept text/uri-list", "actions 1 1" and "finish".
  std::vector<std::string> drags;
  int accepts = 0;                     // wl_data_offer.accept requests.
  std::vector<FakePopup> popups;       // In the order made.
  std::vector<FakePopup> repositions;  // Of each xdg_popup.reposition.
};

// A Wayland server with just enough of a compositor for a window and its popups, running on its
// own thread. It raises the protocol errors of xdg_popup that a compositor would.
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

  // Events go to the window of one wl_surface, the newest one until told otherwise. This picks the
  // `index`th made, from 0; a destroyed one is named as null.
  void Target(int index);

  // Each sends events to that window, which the server must have seen already.
  // Returns the serial of the xdg_surface.configure. `states` are of a toplevel.
  uint32_t Configure(int32_t width, int32_t height, const std::vector<uint32_t>& states = {});
  // Each takes effect with the next Configure. The second needs version 5 of the xdg_wm_base.
  void DecorationMode(uint32_t mode);
  void Capabilities(const std::vector<uint32_t>& capabilities);
  void PreferredScale(uint32_t scale);
  void Close();
  // Says that the popup was moved as last asked; a Configure completes it.
  void Repositioned();
  // Closes the popup, which gives up its grab.
  void PopupDone();
  void Ping(uint32_t serial);
  // Answers every frame request made so far.
  void FinishFrames();
  // Raises a protocol error on the xdg_surface.
  void PostSurfaceError(uint32_t code);
  // Drops the client's connection.
  void Disconnect();

  // The seat. What needs a wl_pointer or a wl_keyboard does nothing while the client has none.
  // Announces one more wl_seat, of the version in the options.
  void AddSeat();
  // Removes the `index`th wl_seat announced, from 0, which ends the grabs of its popups.
  void RemoveSeat(int index);
  void SetCapabilities(uint32_t capabilities);

  // Positions are surface coordinates. Returns the serial of the enter.
  uint32_t PointerEnter(double x, double y);
  void PointerLeave();
  void PointerMotion(double x, double y);
  uint32_t PointerButton(uint32_t button, bool pressed, uint32_t time = 0);
  void PointerAxis(uint32_t axis, double value, uint32_t time = 0);
  void PointerAxisSource(uint32_t source);
  void PointerAxisStop(uint32_t axis, uint32_t time);
  void PointerAxisDiscrete(uint32_t axis, int32_t steps);
  void PointerAxisValue120(uint32_t axis, int32_t value);
  // Ends a group of pointer events. Sends nothing to a wl_pointer too old for frames.
  void PointerFrame();

  // `held` are evdev key codes, as for `Key`. This and `Key` return the event's serial.
  uint32_t KeyboardEnter(const std::vector<uint32_t>& held = {});
  void KeyboardLeave();
  uint32_t Key(uint32_t key, bool pressed);
  void Modifiers(uint32_t depressed, uint32_t group = 0);

  // The text input, for the window. Events other than these only take effect with a done.
  void TextInputEnter();
  void TextInputLeave();
  void Preedit(const char* text, int32_t cursor_begin, int32_t cursor_end);
  void CommitString(const char* text);
  void DeleteSurrounding(uint32_t before, uint32_t after);
  // With the number of commits seen as the serial, less `behind`.
  void TextInputDone(uint32_t behind = 0);

  // The clipboard. The first four do nothing while the client has no wl_data_device.

  // Makes a selection of another client with these types.
  void OfferSelection(const std::vector<std::string>& types);
  // A drag with these types comes over the window, and leaves it.
  void DragEnter(const std::vector<std::string>& types, double x = 0, double y = 0);
  void DragMotion(double x, double y);
  void DragLeave();
  void Drop();
  // Takes the selection from the client's source.
  void CancelSelection();
  // Asks the client's selection for its text. Returns the end to read, which the caller owns.
  int ReadSelection();
  // The same for the primary selection.
  void OfferPrimary(const std::vector<std::string>& types);
  void CancelPrimary();
  int ReadPrimary();
  // Has the client write its primary selection to `fd`, which this closes.
  void SendPrimaryTo(int fd);
  // Waits for the next receive of an offer and returns its descriptor, which the caller owns,
  // or -1 if none comes.
  int TakeReceiveFd();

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

  // What was announced for one wl_seat, which its bind gets.
  struct Seat {
    FakeCompositor* compositor = nullptr;
    int index = 0;
    wl_global* global = nullptr;
  };

  // Server thread only, or before it starts.
  void AnnounceSeat();

  // Introduces a wl_data_offer with `types` to the client. Server thread only.
  wl_resource* MakeOffer(const std::vector<std::string>& types);
  // Tells the client of a primary selection with `types`. Server thread only.
  void SendPrimary(const std::vector<std::string>& types);
  // Sends to `resource` with `send`, on the server thread, if the client has that resource.
  void Send(wl_resource* const& resource, const std::function<void()>& send);

  const FakeOptions options_;

  // What was made for one wl_surface; null once destroyed.
  struct Window {
    wl_resource* surface = nullptr;
    wl_resource* xdg_surface = nullptr;
    wl_resource* toplevel = nullptr;
    wl_resource* popup = nullptr;
    wl_resource* fractional_scale = nullptr;
    wl_resource* decoration = nullptr;
    int parent = -1;                         // Of a popup.
    std::pair<int32_t, int32_t> min_size{};  // Of a toplevel.
    std::pair<int32_t, int32_t> max_size{};  // Likewise. 0 for no limit.
    bool committed = false;
  };

  // The index of the window that has `resource` as its `member`, or -1.
  int Find(wl_resource* Window::* member, const wl_resource* resource) const;
  // Null if that window's is destroyed. Server thread only.
  wl_resource* TargetSurface() const;

  // Server thread only.
  wl_client* client_ = nullptr;
  wl_resource* seat_ = nullptr;
  std::vector<std::unique_ptr<Seat>> seats_;  // In the order announced.
  std::vector<Window> windows_;               // In the order their surfaces were made.
  int target_ = -1;                           // The window that events go to.
  std::vector<int> grabs_;                    // The popups that grabbed, the latest last.
  // By the resource of each, until it is used.
  std::vector<std::pair<wl_resource*, FakePopup>> positioners_;
  wl_resource* pointer_ = nullptr;
  wl_resource* keyboard_ = nullptr;
  wl_resource* text_input_ = nullptr;
  wl_resource* wm_base_ = nullptr;
  std::string activation_request_;  // What the next commit of a token asks for.
  uint32_t reposition_token_ = 0;   // Of the latest xdg_popup.reposition.
  std::vector<wl_resource*> frames_;
  wl_resource* data_device_ = nullptr;
  wl_resource* source_ = nullptr;  // The selection.
  wl_resource* primary_device_ = nullptr;
  wl_resource* primary_source_ = nullptr;
  bool in_task_ = false;
  bool stop_ = false;

  std::mutex mutex_;
  std::condition_variable changed_;
  FakeState state_;                              // Guarded by `mutex_`.
  std::vector<int> receive_fds_;                 // Guarded by `mutex_`.
  const std::function<void()>* task_ = nullptr;  // Guarded by `mutex_`.
};

}  // namespace mimikit::testing

#endif  // MIMIKIT_TESTS_FAKE_COMPOSITOR_HPP_
