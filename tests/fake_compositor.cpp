#include "fake_compositor.hpp"

#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <wayland-server.h>

#include "cursor-shape-v1-server-protocol.h"
#include "fractional-scale-v1-server-protocol.h"
#include "text-input-unstable-v3-server-protocol.h"
#include "viewporter-server-protocol.h"
#include "xdg-decoration-unstable-v1-server-protocol.h"
#include "xdg-shell-server-protocol.h"

namespace mimikit::testing {

struct FakeCompositor::Handlers {
  static FakeCompositor* Self(wl_resource* resource) {
    return static_cast<FakeCompositor*>(wl_resource_get_user_data(resource));
  }

  static void Destroy(wl_client* /*client*/, wl_resource* resource) {
    wl_resource_destroy(resource);
  }

  // Forgets the pointers to a resource that is going away.
  static void OnDestroyed(wl_resource* resource) {
    FakeCompositor* self = Self(resource);
    for (wl_resource** held :
         {&self->wm_base_, &self->xdg_surface_, &self->toplevel_, &self->fractional_scale_,
          &self->seat_, &self->surface_, &self->pointer_, &self->keyboard_, &self->text_input_}) {
      if (*held == resource) {
        *held = nullptr;
      }
    }
    std::erase(self->frames_, resource);
    self->Update([resource](FakeState& state) {
      state.destroyed.emplace_back(wl_resource_get_class(resource));
    });
  }

  static wl_resource* Make(wl_client* client, const wl_interface* interface, int version,
                           uint32_t id, const void* implementation, FakeCompositor* self) {
    wl_resource* resource = wl_resource_create(client, interface, version, id);
    if (resource == nullptr) {
      std::abort();
    }
    wl_resource_set_implementation(resource, implementation, self, &OnDestroyed);
    return resource;
  }

  // wl_surface

  static void Attach(wl_client* /*client*/, wl_resource* resource, wl_resource* /*buffer*/,
                     int32_t /*x*/, int32_t /*y*/) {
    Self(resource)->Update([](FakeState& state) { ++state.buffer_attaches; });
  }

  static void Frame(wl_client* client, wl_resource* resource, uint32_t id) {
    FakeCompositor* self = Self(resource);
    self->frames_.push_back(Make(client, &wl_callback_interface, 1, id, nullptr, self));
    self->Update([](FakeState& state) { ++state.frame_requests; });
  }

  static void Commit(wl_client* /*client*/, wl_resource* resource) {
    Self(resource)->Update([](FakeState& state) { ++state.commits; });
  }

  static constexpr struct wl_surface_interface kSurface = {
    .destroy = &Destroy, .attach = &Attach, .frame = &Frame, .commit = &Commit};

  static void CreateSurface(wl_client* client, wl_resource* resource, uint32_t id) {
    FakeCompositor* self = Self(resource);
    self->surface_ =
      Make(client, &wl_surface_interface, wl_resource_get_version(resource), id, &kSurface, self);
  }

  static constexpr struct wl_compositor_interface kCompositor = {.create_surface = &CreateSurface};

  // xdg-shell

  static void SetTitle(wl_client* /*client*/, wl_resource* resource, const char* title) {
    Self(resource)->Update([title](FakeState& state) { state.title = title; });
  }

  static void SetAppId(wl_client* /*client*/, wl_resource* resource, const char* app_id) {
    Self(resource)->Update([app_id](FakeState& state) { state.app_id = app_id; });
  }

  static constexpr struct xdg_toplevel_interface kToplevel = {
    .destroy = &Destroy, .set_title = &SetTitle, .set_app_id = &SetAppId};

  static void GetToplevel(wl_client* client, wl_resource* resource, uint32_t id) {
    FakeCompositor* self = Self(resource);
    self->toplevel_ = Make(client, &xdg_toplevel_interface, 1, id, &kToplevel, self);
  }

  static void AckConfigure(wl_client* /*client*/, wl_resource* resource, uint32_t serial) {
    Self(resource)->Update([serial](FakeState& state) { state.acked_serials.push_back(serial); });
  }

  static constexpr struct xdg_surface_interface kXdgSurface = {
    .destroy = &Destroy, .get_toplevel = &GetToplevel, .ack_configure = &AckConfigure};

  static void GetXdgSurface(wl_client* client, wl_resource* resource, uint32_t id,
                            wl_resource* /*surface*/) {
    FakeCompositor* self = Self(resource);
    self->xdg_surface_ = Make(client, &xdg_surface_interface, 1, id, &kXdgSurface, self);
  }

  static void Pong(wl_client* /*client*/, wl_resource* resource, uint32_t serial) {
    Self(resource)->Update([serial](FakeState& state) { state.pongs.push_back(serial); });
  }

  static constexpr struct xdg_wm_base_interface kWmBase = {
    .destroy = &Destroy, .get_xdg_surface = &GetXdgSurface, .pong = &Pong};

  // xdg-decoration

  static void SetMode(wl_client* /*client*/, wl_resource* resource, uint32_t mode) {
    Self(resource)->Update([mode](FakeState& state) { state.decoration_mode = mode; });
  }

  static constexpr struct zxdg_toplevel_decoration_v1_interface kDecoration = {
    .destroy = &Destroy, .set_mode = &SetMode};

  static void GetDecoration(wl_client* client, wl_resource* resource, uint32_t id,
                            wl_resource* /*toplevel*/) {
    Make(client, &zxdg_toplevel_decoration_v1_interface, 1, id, &kDecoration, Self(resource));
  }

  static constexpr struct zxdg_decoration_manager_v1_interface kDecorationManager = {
    .destroy = &Destroy, .get_toplevel_decoration = &GetDecoration};

  // viewporter

  static void SetDestination(wl_client* /*client*/, wl_resource* resource, int32_t width,
                             int32_t height) {
    Self(resource)->Update(
      [width, height](FakeState& state) { state.viewport_destination = {width, height}; });
  }

  static constexpr struct wp_viewport_interface kViewport = {.destroy = &Destroy,
                                                             .set_destination = &SetDestination};

  static void GetViewport(wl_client* client, wl_resource* resource, uint32_t id,
                          wl_resource* /*surface*/) {
    Make(client, &wp_viewport_interface, 1, id, &kViewport, Self(resource));
  }

  static constexpr struct wp_viewporter_interface kViewporter = {.destroy = &Destroy,
                                                                 .get_viewport = &GetViewport};

  // fractional-scale

  static constexpr struct wp_fractional_scale_v1_interface kScale = {.destroy = &Destroy};

  static void GetScale(wl_client* client, wl_resource* resource, uint32_t id,
                       wl_resource* /*surface*/) {
    FakeCompositor* self = Self(resource);
    self->fractional_scale_ = Make(client, &wp_fractional_scale_v1_interface, 1, id, &kScale, self);
  }

  static constexpr struct wp_fractional_scale_manager_v1_interface kScaleManager = {
    .destroy = &Destroy, .get_fractional_scale = &GetScale};

  // wl_seat

  static constexpr struct wl_pointer_interface kPointer = {.release = &Destroy};
  static constexpr struct wl_keyboard_interface kKeyboard = {.release = &Destroy};

  static void GetPointer(wl_client* client, wl_resource* resource, uint32_t id) {
    FakeCompositor* self = Self(resource);
    self->pointer_ =
      Make(client, &wl_pointer_interface, wl_resource_get_version(resource), id, &kPointer, self);
    self->Update([](FakeState& state) { ++state.pointers; });
  }

  static void GetKeyboard(wl_client* client, wl_resource* resource, uint32_t id) {
    FakeCompositor* self = Self(resource);
    self->keyboard_ =
      Make(client, &wl_keyboard_interface, wl_resource_get_version(resource), id, &kKeyboard, self);
    SendKeymap(self);
    if (wl_resource_get_version(resource) >= WL_KEYBOARD_REPEAT_INFO_SINCE_VERSION) {
      wl_keyboard_send_repeat_info(self->keyboard_, self->options_.repeat_rate,
                                   self->options_.repeat_delay);
    }
    self->Update([](FakeState& state) { ++state.keyboards; });
  }

  static void SendKeymap(FakeCompositor* self) {
    const std::string& keymap = self->options_.keymap;
    const size_t size = keymap.size() + 1;  // With the terminating zero.
    const int fd = memfd_create("keymap", MFD_CLOEXEC);
    if (fd < 0 || write(fd, keymap.c_str(), size) != static_cast<ssize_t>(size)) {
      std::abort();
    }
    wl_keyboard_send_keymap(
      self->keyboard_,
      keymap.empty() ? WL_KEYBOARD_KEYMAP_FORMAT_NO_KEYMAP : WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd,
      static_cast<uint32_t>(size));
    close(fd);  // libwayland sends a duplicate.
  }

  static constexpr struct wl_seat_interface kSeat = {
    .get_pointer = &GetPointer, .get_keyboard = &GetKeyboard, .release = &Destroy};

  // cursor-shape

  static void SetShape(wl_client* /*client*/, wl_resource* resource, uint32_t serial,
                       uint32_t shape) {
    Self(resource)->Update(
      [serial, shape](FakeState& state) { state.cursor_shapes.emplace_back(serial, shape); });
  }

  static constexpr struct wp_cursor_shape_device_v1_interface kShapeDevice = {
    .destroy = &Destroy, .set_shape = &SetShape};

  static void GetShapeDevice(wl_client* client, wl_resource* resource, uint32_t id,
                             wl_resource* /*pointer*/) {
    Make(client, &wp_cursor_shape_device_v1_interface, 1, id, &kShapeDevice, Self(resource));
  }

  static constexpr struct wp_cursor_shape_manager_v1_interface kShapeManager = {
    .destroy = &Destroy, .get_pointer = &GetShapeDevice};

  // text-input

  static void Note(wl_resource* resource, const std::string& request) {
    Self(resource)->Update([&](FakeState& state) { state.text_input.push_back(request); });
  }
  static void Enable(wl_client* /*client*/, wl_resource* resource) { Note(resource, "enable"); }
  static void Disable(wl_client* /*client*/, wl_resource* resource) { Note(resource, "disable"); }
  static void SetSurrounding(wl_client* /*client*/, wl_resource* resource, const char* text,
                             int32_t cursor, int32_t anchor) {
    Note(resource,
         std::string("text ") + text + " " + std::to_string(cursor) + " " + std::to_string(anchor));
  }
  static void SetCause(wl_client* /*client*/, wl_resource* resource, uint32_t cause) {
    Note(resource, "cause " + std::to_string(cause));
  }
  static void SetContentType(wl_client* /*client*/, wl_resource* resource, uint32_t hint,
                             uint32_t purpose) {
    Note(resource, "type " + std::to_string(hint) + " " + std::to_string(purpose));
  }
  static void SetCursorRectangle(wl_client* /*client*/, wl_resource* resource, int32_t x, int32_t y,
                                 int32_t width, int32_t height) {
    Note(resource, "rect " + std::to_string(x) + " " + std::to_string(y) + " " +
                     std::to_string(width) + " " + std::to_string(height));
  }
  static void CommitTextInput(wl_client* /*client*/, wl_resource* resource) {
    Self(resource)->Update([](FakeState& state) {
      ++state.text_input_commits;
      state.text_input.emplace_back("commit");
    });
  }

  static constexpr struct zwp_text_input_v3_interface kTextInput = {
    .destroy = &Destroy,
    .enable = &Enable,
    .disable = &Disable,
    .set_surrounding_text = &SetSurrounding,
    .set_text_change_cause = &SetCause,
    .set_content_type = &SetContentType,
    .set_cursor_rectangle = &SetCursorRectangle,
    .commit = &CommitTextInput};

  static void GetTextInput(wl_client* client, wl_resource* resource, uint32_t id,
                           wl_resource* /*seat*/) {
    FakeCompositor* self = Self(resource);
    self->text_input_ = Make(client, &zwp_text_input_v3_interface,
                             wl_resource_get_version(resource), id, &kTextInput, self);
  }

  static constexpr struct zwp_text_input_manager_v3_interface kTextInputManager = {
    .destroy = &Destroy, .get_text_input = &GetTextInput};

  static void BindTextInputManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    Make(client, &zwp_text_input_manager_v3_interface, static_cast<int>(version), id,
         &kTextInputManager, static_cast<FakeCompositor*>(data));
  }

  // Globals

  static void BindSeat(wl_client* client, void* data, uint32_t version, uint32_t id) {
    auto* self = static_cast<FakeCompositor*>(data);
    self->seat_ = Make(client, &wl_seat_interface, static_cast<int>(version), id, &kSeat, self);
    if (version >= WL_SEAT_NAME_SINCE_VERSION) {
      wl_seat_send_name(self->seat_, "seat0");
    }
    wl_seat_send_capabilities(self->seat_,
                              WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD);
  }

  static void BindShapeManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    Make(client, &wp_cursor_shape_manager_v1_interface, static_cast<int>(version), id,
         &kShapeManager, static_cast<FakeCompositor*>(data));
  }

  static void BindCompositor(wl_client* client, void* data, uint32_t version, uint32_t id) {
    Make(client, &wl_compositor_interface, static_cast<int>(version), id, &kCompositor,
         static_cast<FakeCompositor*>(data));
  }

  static void BindWmBase(wl_client* client, void* data, uint32_t version, uint32_t id) {
    auto* self = static_cast<FakeCompositor*>(data);
    self->wm_base_ =
      Make(client, &xdg_wm_base_interface, static_cast<int>(version), id, &kWmBase, self);
  }

  static void BindDecorationManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    Make(client, &zxdg_decoration_manager_v1_interface, static_cast<int>(version), id,
         &kDecorationManager, static_cast<FakeCompositor*>(data));
  }

  static void BindViewporter(wl_client* client, void* data, uint32_t version, uint32_t id) {
    Make(client, &wp_viewporter_interface, static_cast<int>(version), id, &kViewporter,
         static_cast<FakeCompositor*>(data));
  }

  static void BindScaleManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    Make(client, &wp_fractional_scale_manager_v1_interface, static_cast<int>(version), id,
         &kScaleManager, static_cast<FakeCompositor*>(data));
  }

  static int Wake(int fd, uint32_t /*mask*/, void* data) {
    auto* self = static_cast<FakeCompositor*>(data);
    uint64_t count = 0;
    if (read(fd, &count, sizeof(count)) != sizeof(count)) {
      std::abort();
    }
    const std::scoped_lock lock(self->mutex_);
    // The task runs under the lock, so it changes `state_` without `Update`.
    if (self->task_ != nullptr) {
      self->in_task_ = true;
      (*self->task_)();
      self->in_task_ = false;
      wl_display_flush_clients(self->display_);
      self->task_ = nullptr;
      self->changed_.notify_all();
    }
    return 0;
  }
};

FakeCompositor::FakeCompositor(const FakeOptions& options)
    : display_(wl_display_create()), wake_fd_(eventfd(0, EFD_CLOEXEC)), options_(options) {
  std::array<int, 2> sockets = {-1, -1};
  if (display_ == nullptr || wake_fd_ < 0 ||
      socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets.data()) != 0) {
    std::abort();
  }
  const auto add = [this](bool wanted, const wl_interface* interface, int version,
                          wl_global_bind_func_t bind) {
    if (wanted && wl_global_create(display_, interface, version, this, bind) == nullptr) {
      std::abort();
    }
  };
  add(options.compositor, &wl_compositor_interface, 6, &Handlers::BindCompositor);
  add(options.wm_base, &xdg_wm_base_interface, 1, &Handlers::BindWmBase);
  add(options.decoration, &zxdg_decoration_manager_v1_interface, 1,
      &Handlers::BindDecorationManager);
  add(options.viewporter, &wp_viewporter_interface, 1, &Handlers::BindViewporter);
  add(options.fractional_scale, &wp_fractional_scale_manager_v1_interface, 1,
      &Handlers::BindScaleManager);
  add(options.cursor_shape, &wp_cursor_shape_manager_v1_interface, 1, &Handlers::BindShapeManager);
  add(options.text_input_version > 0, &zwp_text_input_manager_v3_interface,
      static_cast<int>(options.text_input_version), &Handlers::BindTextInputManager);
  add(options.seat_version > 0, &wl_seat_interface, static_cast<int>(options.seat_version),
      &Handlers::BindSeat);
  client_ = wl_client_create(display_, sockets[0]);
  wake_source_ = wl_event_loop_add_fd(wl_display_get_event_loop(display_), wake_fd_,
                                      WL_EVENT_READABLE, &Handlers::Wake, this);
  if (client_ == nullptr || wake_source_ == nullptr ||
      setenv("WAYLAND_SOCKET", std::to_string(sockets[1]).c_str(), 1) != 0) {
    std::abort();
  }
  thread_ = std::thread([this] { Serve(); });
}

FakeCompositor::~FakeCompositor() {
  Invoke([this] { stop_ = true; });
  thread_.join();
  wl_display_destroy_clients(display_);
  wl_event_source_remove(wake_source_);
  wl_display_destroy(display_);
  close(wake_fd_);
}

void FakeCompositor::Serve() {
  while (!stop_) {
    wl_display_flush_clients(display_);
    wl_event_loop_dispatch(wl_display_get_event_loop(display_), -1);
  }
}

void FakeCompositor::Invoke(const std::function<void()>& task) {
  std::unique_lock lock(mutex_);
  task_ = &task;
  const uint64_t one = 1;
  if (write(wake_fd_, &one, sizeof(one)) != sizeof(one)) {
    std::abort();
  }
  changed_.wait(lock, [this] { return task_ == nullptr; });
}

void FakeCompositor::Update(const std::function<void(FakeState&)>& change) {
  // Requests are dispatched without the lock. A task that destroys resources already holds it.
  if (in_task_) {
    change(state_);
    return;
  }
  const std::scoped_lock lock(mutex_);
  change(state_);
  changed_.notify_all();
}

FakeState FakeCompositor::state() {
  const std::scoped_lock lock(mutex_);
  return state_;
}

bool FakeCompositor::WaitFor(const std::function<bool(const FakeState&)>& done) {
  std::unique_lock lock(mutex_);
  return changed_.wait_for(lock, std::chrono::seconds(5), [this, &done] { return done(state_); });
}

uint32_t FakeCompositor::Configure(int32_t width, int32_t height) {
  uint32_t serial = 0;
  Invoke([&] {
    serial = wl_display_next_serial(display_);
    wl_array states;
    wl_array_init(&states);
    xdg_toplevel_send_configure(toplevel_, width, height, &states);
    wl_array_release(&states);
    xdg_surface_send_configure(xdg_surface_, serial);
  });
  return serial;
}

void FakeCompositor::PreferredScale(uint32_t scale) {
  Invoke([&] { wp_fractional_scale_v1_send_preferred_scale(fractional_scale_, scale); });
}

void FakeCompositor::Close() {
  Invoke([this] { xdg_toplevel_send_close(toplevel_); });
}

void FakeCompositor::Ping(uint32_t serial) {
  Invoke([&] { xdg_wm_base_send_ping(wm_base_, serial); });
}

void FakeCompositor::FinishFrames() {
  Invoke([this] {
    // Destroying a callback removes it from `frames_`.
    while (!frames_.empty()) {
      wl_resource* frame = frames_.front();
      wl_callback_send_done(frame, 0);
      wl_resource_destroy(frame);
    }
  });
}

void FakeCompositor::PostSurfaceError(uint32_t code) {
  Invoke([&] { wl_resource_post_error(xdg_surface_, code, "raised by the test"); });
}

void FakeCompositor::Disconnect() {
  Invoke([this] { wl_client_destroy(client_); });
}

void FakeCompositor::Send(wl_resource* const& resource, const std::function<void()>& send) {
  Invoke([&] {
    if (resource != nullptr) {
      send();
    }
  });
}

void FakeCompositor::SetCapabilities(uint32_t capabilities) {
  Send(seat_, [&] { wl_seat_send_capabilities(seat_, capabilities); });
}

uint32_t FakeCompositor::PointerEnter(double x, double y) {
  uint32_t serial = 0;
  Send(pointer_, [&] {
    serial = wl_display_next_serial(display_);
    wl_pointer_send_enter(pointer_, serial, surface_, wl_fixed_from_double(x),
                          wl_fixed_from_double(y));
  });
  return serial;
}

void FakeCompositor::PointerLeave() {
  Send(pointer_,
       [&] { wl_pointer_send_leave(pointer_, wl_display_next_serial(display_), surface_); });
}

void FakeCompositor::PointerMotion(double x, double y) {
  Send(pointer_, [&] {
    wl_pointer_send_motion(pointer_, 0, wl_fixed_from_double(x), wl_fixed_from_double(y));
  });
}

void FakeCompositor::PointerButton(uint32_t button, bool pressed, uint32_t time) {
  Send(pointer_, [&] {
    wl_pointer_send_button(
      pointer_, wl_display_next_serial(display_), time, button,
      pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
  });
}

void FakeCompositor::PointerAxis(uint32_t axis, double value) {
  Send(pointer_, [&] { wl_pointer_send_axis(pointer_, 0, axis, wl_fixed_from_double(value)); });
}

void FakeCompositor::PointerAxisDiscrete(uint32_t axis, int32_t steps) {
  Send(pointer_, [&] { wl_pointer_send_axis_discrete(pointer_, axis, steps); });
}

void FakeCompositor::PointerAxisValue120(uint32_t axis, int32_t value) {
  Send(pointer_, [&] { wl_pointer_send_axis_value120(pointer_, axis, value); });
}

void FakeCompositor::PointerFrame() {
  Send(pointer_, [&] {
    if (wl_resource_get_version(pointer_) >= WL_POINTER_FRAME_SINCE_VERSION) {
      wl_pointer_send_frame(pointer_);
    }
  });
}

void FakeCompositor::KeyboardEnter(const std::vector<uint32_t>& held) {
  Send(keyboard_, [&] {
    wl_array keys;
    wl_array_init(&keys);
    for (const uint32_t key : held) {
      auto* added = static_cast<uint32_t*>(wl_array_add(&keys, sizeof(key)));
      if (added == nullptr) {
        std::abort();
      }
      *added = key;
    }
    wl_keyboard_send_enter(keyboard_, wl_display_next_serial(display_), surface_, &keys);
    wl_array_release(&keys);
  });
}

void FakeCompositor::KeyboardLeave() {
  Send(keyboard_,
       [&] { wl_keyboard_send_leave(keyboard_, wl_display_next_serial(display_), surface_); });
}

void FakeCompositor::Key(uint32_t key, bool pressed) {
  Send(keyboard_, [&] {
    wl_keyboard_send_key(keyboard_, wl_display_next_serial(display_), 0, key,
                         pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
  });
}

void FakeCompositor::TextInputEnter() {
  Send(text_input_, [&] { zwp_text_input_v3_send_enter(text_input_, surface_); });
}

void FakeCompositor::TextInputLeave() {
  Send(text_input_, [&] { zwp_text_input_v3_send_leave(text_input_, surface_); });
}

void FakeCompositor::Preedit(const char* text, int32_t cursor_begin, int32_t cursor_end) {
  Send(text_input_,
       [&] { zwp_text_input_v3_send_preedit_string(text_input_, text, cursor_begin, cursor_end); });
}

void FakeCompositor::CommitString(const char* text) {
  Send(text_input_, [&] { zwp_text_input_v3_send_commit_string(text_input_, text); });
}

void FakeCompositor::DeleteSurrounding(uint32_t before, uint32_t after) {
  Send(text_input_,
       [&] { zwp_text_input_v3_send_delete_surrounding_text(text_input_, before, after); });
}

void FakeCompositor::TextInputDone(uint32_t behind) {
  Send(text_input_,
       [&] { zwp_text_input_v3_send_done(text_input_, state_.text_input_commits - behind); });
}

void FakeCompositor::Modifiers(uint32_t depressed, uint32_t group) {
  Send(keyboard_, [&] {
    wl_keyboard_send_modifiers(keyboard_, wl_display_next_serial(display_), depressed, 0, 0, group);
  });
}

}  // namespace mimikit::testing
