#include "fake_compositor.hpp"

#include <sys/eventfd.h>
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

#include "fractional-scale-v1-server-protocol.h"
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
         {&self->wm_base_, &self->xdg_surface_, &self->toplevel_, &self->fractional_scale_}) {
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
    Make(client, &wl_surface_interface, wl_resource_get_version(resource), id, &kSurface,
         Self(resource));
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

  // Globals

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
    : display_(wl_display_create()), wake_fd_(eventfd(0, EFD_CLOEXEC)) {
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

}  // namespace mimikit::testing
