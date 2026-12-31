#include "fake_compositor.hpp"

#include <fcntl.h>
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
#include "primary-selection-unstable-v1-server-protocol.h"
#include "text-input-unstable-v3-server-protocol.h"
#include "viewporter-server-protocol.h"
#include "xdg-activation-v1-server-protocol.h"
#include "xdg-decoration-unstable-v1-server-protocol.h"
#include "xdg-foreign-unstable-v2-server-protocol.h"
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
         {&self->wm_base_, &self->seat_, &self->pointer_, &self->keyboard_, &self->text_input_,
          &self->data_device_, &self->source_, &self->primary_device_, &self->primary_source_}) {
      if (*held == resource) {
        *held = nullptr;
      }
    }
    for (Window& window : self->windows_) {
      for (wl_resource** held : {&window.surface, &window.xdg_surface, &window.toplevel,
                                 &window.popup, &window.fractional_scale, &window.decoration}) {
        if (*held == resource) {
          *held = nullptr;
        }
      }
    }
    std::erase_if(self->positioners_,
                  [resource](const auto& entry) { return entry.first == resource; });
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
    FakeCompositor* self = Self(resource);
    if (const int index = self->Find(&Window::surface, resource); index >= 0) {
      self->windows_[index].committed = true;
    }
    self->Update([](FakeState& state) { ++state.commits; });
  }

  static constexpr struct wl_surface_interface kSurface = {
    .destroy = &Destroy, .attach = &Attach, .frame = &Frame, .commit = &Commit};

  static void CreateSurface(wl_client* client, wl_resource* resource, uint32_t id) {
    FakeCompositor* self = Self(resource);
    self->target_ = static_cast<int>(self->windows_.size());
    self->windows_.push_back(
      {.surface = Make(client, &wl_surface_interface, wl_resource_get_version(resource), id,
                       &kSurface, self)});
  }

  static constexpr struct wl_compositor_interface kCompositor = {.create_surface = &CreateSurface};

  // xdg-shell

  static void SetTitle(wl_client* /*client*/, wl_resource* resource, const char* title) {
    Self(resource)->Update([title](FakeState& state) { state.title = title; });
  }

  static void SetAppId(wl_client* /*client*/, wl_resource* resource, const char* app_id) {
    Self(resource)->Update([app_id](FakeState& state) { state.app_id = app_id; });
  }

  // Raises the error of destroying a window before its popups.
  static void CheckNoPopups(FakeCompositor* self, int parent) {
    for (const Window& window : self->windows_) {
      if (window.popup != nullptr && window.parent == parent) {
        wl_resource_post_error(self->wm_base_, XDG_WM_BASE_ERROR_NOT_THE_TOPMOST_POPUP,
                               "destroyed a window that has a popup");
      }
    }
  }

  static void SetMinSize(wl_client* /*client*/, wl_resource* resource, int32_t width,
                         int32_t height) {
    FakeCompositor* self = Self(resource);
    self->windows_[self->Find(&Window::toplevel, resource)].min_size = {width, height};
    CheckSizes(self, resource);
    self->Update([&](FakeState& state) { state.min_size = {width, height}; });
  }

  static void SetMaxSize(wl_client* /*client*/, wl_resource* resource, int32_t width,
                         int32_t height) {
    FakeCompositor* self = Self(resource);
    self->windows_[self->Find(&Window::toplevel, resource)].max_size = {width, height};
    CheckSizes(self, resource);
    self->Update([&](FakeState& state) { state.max_size = {width, height}; });
  }

  // As strict as a compositor may be, which does not wait for the commit.
  static void CheckSizes(FakeCompositor* self, wl_resource* toplevel) {
    const Window& window = self->windows_[self->Find(&Window::toplevel, toplevel)];
    const auto below = [](int32_t max, int32_t min) { return max != 0 && max < min; };
    if (below(window.max_size.first, window.min_size.first) ||
        below(window.max_size.second, window.min_size.second)) {
      wl_resource_post_error(toplevel, XDG_TOPLEVEL_ERROR_INVALID_SIZE,
                             "the largest size is below the least one");
    }
  }

  static void DestroyToplevel(wl_client* /*client*/, wl_resource* resource) {
    FakeCompositor* self = Self(resource);
    CheckNoPopups(self, self->Find(&Window::toplevel, resource));
    wl_resource_destroy(resource);
  }

  static void Request(wl_resource* resource, const std::string& request) {
    Self(resource)->Update([&](FakeState& state) { state.window_requests.push_back(request); });
  }
  static void ShowMenu(wl_client* /*client*/, wl_resource* resource, wl_resource* /*seat*/,
                       uint32_t serial, int32_t x, int32_t y) {
    Request(resource,
            "menu " + std::to_string(serial) + " " + std::to_string(x) + " " + std::to_string(y));
  }
  static void Move(wl_client* /*client*/, wl_resource* resource, wl_resource* /*seat*/,
                   uint32_t serial) {
    Request(resource, "move " + std::to_string(serial));
  }
  static void Resize(wl_client* /*client*/, wl_resource* resource, wl_resource* /*seat*/,
                     uint32_t serial, uint32_t edges) {
    Request(resource, "resize " + std::to_string(serial) + " " + std::to_string(edges));
  }
  static void SetMaximized(wl_client* /*client*/, wl_resource* resource) {
    Request(resource, "maximize");
  }
  static void UnsetMaximized(wl_client* /*client*/, wl_resource* resource) {
    Request(resource, "unmaximize");
  }
  static void SetMinimized(wl_client* /*client*/, wl_resource* resource) {
    Request(resource, "minimize");
  }

  static void SetFullscreen(wl_client* /*client*/, wl_resource* resource, wl_resource* output) {
    Request(resource, output == nullptr ? "fullscreen" : "fullscreen on an output");
  }
  static void UnsetFullscreen(wl_client* /*client*/, wl_resource* resource) {
    Request(resource, "unfullscreen");
  }

  static void SetParent(wl_client* /*client*/, wl_resource* resource, wl_resource* parent) {
    FakeCompositor* self = Self(resource);
    const int window = parent != nullptr ? self->Find(&Window::toplevel, parent) : -1;
    self->Update([window](FakeState& state) { state.parents.push_back(window); });
  }

  static constexpr struct xdg_toplevel_interface kToplevel = {.destroy = &DestroyToplevel,
                                                              .set_parent = &SetParent,
                                                              .set_title = &SetTitle,
                                                              .set_app_id = &SetAppId,
                                                              .show_window_menu = &ShowMenu,
                                                              .move = &Move,
                                                              .resize = &Resize,
                                                              .set_max_size = &SetMaxSize,
                                                              .set_min_size = &SetMinSize,
                                                              .set_maximized = &SetMaximized,
                                                              .unset_maximized = &UnsetMaximized,
                                                              .set_fullscreen = &SetFullscreen,
                                                              .unset_fullscreen = &UnsetFullscreen,
                                                              .set_minimized = &SetMinimized};

  static void GetToplevel(wl_client* client, wl_resource* resource, uint32_t id) {
    FakeCompositor* self = Self(resource);
    self->windows_[self->Find(&Window::xdg_surface, resource)].toplevel = Make(
      client, &xdg_toplevel_interface, wl_resource_get_version(resource), id, &kToplevel, self);
  }

  // xdg_positioner

  static FakePopup* Positioner(wl_resource* resource) {
    for (auto& [positioner, popup] : Self(resource)->positioners_) {
      if (positioner == resource) {
        return &popup;
      }
    }
    std::abort();
  }

  static void SetSize(wl_client* /*client*/, wl_resource* resource, int32_t width, int32_t height) {
    if (width <= 0 || height <= 0) {
      wl_resource_post_error(resource, XDG_POSITIONER_ERROR_INVALID_INPUT, "empty size");
    }
    Positioner(resource)->size = {width, height};
  }

  static void SetAnchorRect(wl_client* /*client*/, wl_resource* resource, int32_t x, int32_t y,
                            int32_t width, int32_t height) {
    if (width <= 0 || height <= 0) {
      wl_resource_post_error(resource, XDG_POSITIONER_ERROR_INVALID_INPUT, "empty anchor");
    }
    Positioner(resource)->anchor_rect = {x, y, width, height};
  }

  static void SetAnchor(wl_client* /*client*/, wl_resource* resource, uint32_t anchor) {
    Positioner(resource)->anchor = anchor;
  }

  static void SetGravity(wl_client* /*client*/, wl_resource* resource, uint32_t gravity) {
    Positioner(resource)->gravity = gravity;
  }

  static void SetAdjustment(wl_client* /*client*/, wl_resource* resource, uint32_t adjustment) {
    Positioner(resource)->constraint_adjustment = adjustment;
  }

  static void SetParentSize(wl_client* /*client*/, wl_resource* resource, int32_t width,
                            int32_t height) {
    Positioner(resource)->parent_size = {width, height};
  }

  static constexpr struct xdg_positioner_interface kPositioner = {
    .destroy = &Destroy,
    .set_size = &SetSize,
    .set_anchor_rect = &SetAnchorRect,
    .set_anchor = &SetAnchor,
    .set_gravity = &SetGravity,
    .set_constraint_adjustment = &SetAdjustment,
    .set_parent_size = &SetParentSize};

  static void CreatePositioner(wl_client* client, wl_resource* resource, uint32_t id) {
    FakeCompositor* self = Self(resource);
    self->positioners_.emplace_back(Make(client, &xdg_positioner_interface,
                                         wl_resource_get_version(resource), id, &kPositioner, self),
                                    FakePopup{});
  }

  // xdg_popup

  // Its index in `FakeState::popups` is its place among the popups' surfaces.
  static size_t PopupIndex(FakeCompositor* self, int window) {
    return static_cast<size_t>(
      std::ranges::count_if(self->windows_.begin(), self->windows_.begin() + window,
                            [](const Window& made) { return made.parent >= 0; }));
  }

  static void DestroyPopup(wl_client* /*client*/, wl_resource* resource) {
    FakeCompositor* self = Self(resource);
    const int index = self->Find(&Window::popup, resource);
    CheckNoPopups(self, index);
    if (std::ranges::contains(self->grabs_, index)) {
      if (self->grabs_.back() != index) {
        wl_resource_post_error(self->wm_base_, XDG_WM_BASE_ERROR_NOT_THE_TOPMOST_POPUP,
                               "destroyed a popup under the topmost one");
      }
      std::erase(self->grabs_, index);
    }
    wl_resource_destroy(resource);
  }

  static void Grab(wl_client* /*client*/, wl_resource* resource, wl_resource* seat,
                   uint32_t serial) {
    FakeCompositor* self = Self(resource);
    const int index = self->Find(&Window::popup, resource);
    const Window& window = self->windows_[index];
    if (window.committed) {
      wl_resource_post_error(resource, XDG_POPUP_ERROR_INVALID_GRAB, "grab after the commit");
    }
    const bool parent_is_popup = self->windows_[window.parent].parent >= 0;
    if (self->grabs_.empty() ? parent_is_popup : self->grabs_.back() != window.parent) {
      wl_resource_post_error(self->wm_base_, XDG_WM_BASE_ERROR_NOT_THE_TOPMOST_POPUP,
                             "grab under the topmost popup");
    }
    self->grabs_.push_back(index);
    if (seat == self->seat_) {
      const size_t popup = PopupIndex(self, index);
      self->Update([popup, serial](FakeState& state) { state.popups[popup].grab_serial = serial; });
    }
  }

  static void Reposition(wl_client* /*client*/, wl_resource* resource, wl_resource* positioner,
                         uint32_t token) {
    FakeCompositor* self = Self(resource);
    FakePopup popup = *Positioner(positioner);
    popup.parent = self->windows_[self->Find(&Window::popup, resource)].parent;
    self->reposition_token_ = token;
    self->Update([&popup](FakeState& state) { state.repositions.push_back(popup); });
  }

  static constexpr struct xdg_popup_interface kPopup = {
    .destroy = &DestroyPopup, .grab = &Grab, .reposition = &Reposition};

  static void GetPopup(wl_client* client, wl_resource* resource, uint32_t id, wl_resource* parent,
                       wl_resource* positioner) {
    FakeCompositor* self = Self(resource);
    FakePopup popup = *Positioner(positioner);
    if (popup.size.first == 0 || popup.anchor_rect[2] == 0) {
      wl_resource_post_error(self->wm_base_, XDG_WM_BASE_ERROR_INVALID_POSITIONER, "incomplete");
    }
    popup.parent = self->Find(&Window::xdg_surface, parent);
    Window& window = self->windows_[self->Find(&Window::xdg_surface, resource)];
    window.parent = popup.parent;
    window.popup =
      Make(client, &xdg_popup_interface, wl_resource_get_version(resource), id, &kPopup, self);
    self->Update([&popup](FakeState& state) { state.popups.push_back(popup); });
  }

  static void AckConfigure(wl_client* /*client*/, wl_resource* resource, uint32_t serial) {
    Self(resource)->Update([serial](FakeState& state) { state.acked_serials.push_back(serial); });
  }

  static void DestroyXdgSurface(wl_client* /*client*/, wl_resource* resource) {
    FakeCompositor* self = Self(resource);
    const Window& window = self->windows_[self->Find(&Window::xdg_surface, resource)];
    if (window.toplevel != nullptr || window.popup != nullptr) {
      wl_resource_post_error(resource, XDG_SURFACE_ERROR_DEFUNCT_ROLE_OBJECT,
                             "destroyed before its role object");
    }
    wl_resource_destroy(resource);
  }

  static constexpr struct xdg_surface_interface kXdgSurface = {.destroy = &DestroyXdgSurface,
                                                               .get_toplevel = &GetToplevel,
                                                               .get_popup = &GetPopup,
                                                               .ack_configure = &AckConfigure};

  static void GetXdgSurface(wl_client* client, wl_resource* resource, uint32_t id,
                            wl_resource* surface) {
    FakeCompositor* self = Self(resource);
    self->windows_[self->Find(&Window::surface, surface)].xdg_surface = Make(
      client, &xdg_surface_interface, wl_resource_get_version(resource), id, &kXdgSurface, self);
  }

  static void Pong(wl_client* /*client*/, wl_resource* resource, uint32_t serial) {
    Self(resource)->Update([serial](FakeState& state) { state.pongs.push_back(serial); });
  }

  static constexpr struct xdg_wm_base_interface kWmBase = {.destroy = &Destroy,
                                                           .create_positioner = &CreatePositioner,
                                                           .get_xdg_surface = &GetXdgSurface,
                                                           .pong = &Pong};

  // xdg-decoration

  static void SetMode(wl_client* /*client*/, wl_resource* resource, uint32_t mode) {
    Self(resource)->Update([mode](FakeState& state) { state.decoration_mode = mode; });
  }

  static constexpr struct zxdg_toplevel_decoration_v1_interface kDecoration = {
    .destroy = &Destroy, .set_mode = &SetMode};

  static void GetDecoration(wl_client* client, wl_resource* resource, uint32_t id,
                            wl_resource* toplevel) {
    FakeCompositor* self = Self(resource);
    self->windows_[self->Find(&Window::toplevel, toplevel)].decoration =
      Make(client, &zxdg_toplevel_decoration_v1_interface, 1, id, &kDecoration, self);
  }

  static constexpr struct zxdg_decoration_manager_v1_interface kDecorationManager = {
    .destroy = &Destroy, .get_toplevel_decoration = &GetDecoration};

  // xdg-foreign. The handle is "window" and the number of the surface.
  static constexpr struct zxdg_exported_v2_interface kExported = {.destroy = &Destroy};

  static void ExportToplevel(wl_client* client, wl_resource* resource, uint32_t id,
                             wl_resource* surface) {
    FakeCompositor* self = Self(resource);
    const int window = self->Find(&Window::surface, surface);
    self->Update([window](FakeState& state) { state.exports.push_back(window); });
    wl_resource* exported = Make(client, &zxdg_exported_v2_interface, 1, id, &kExported, self);
    zxdg_exported_v2_send_handle(exported, ("window" + std::to_string(window)).c_str());
  }

  static constexpr struct zxdg_exporter_v2_interface kExporter = {
    .destroy = &Destroy, .export_toplevel = &ExportToplevel};

  // xdg-activation

  static void SetTokenSerial(wl_client* /*client*/, wl_resource* resource, uint32_t serial,
                             wl_resource* /*seat*/) {
    Self(resource)->activation_request_ += " " + std::to_string(serial);
  }
  static void SetTokenSurface(wl_client* /*client*/, wl_resource* resource, wl_resource* surface) {
    FakeCompositor* self = Self(resource);
    self->activation_request_ += " " + std::to_string(self->Find(&Window::surface, surface));
  }
  static void CommitToken(wl_client* /*client*/, wl_resource* resource) {
    FakeCompositor* self = Self(resource);
    int number = 0;
    self->Update([self, &number](FakeState& state) {
      number = state.tokens++;
      state.activations.push_back("token" + self->activation_request_);
    });
    xdg_activation_token_v1_send_done(resource, ("token" + std::to_string(number)).c_str());
  }

  static constexpr struct xdg_activation_token_v1_interface kToken = {
    .set_serial = &SetTokenSerial,
    .set_surface = &SetTokenSurface,
    .commit = &CommitToken,
    .destroy = &Destroy};

  static void GetToken(wl_client* client, wl_resource* resource, uint32_t id) {
    FakeCompositor* self = Self(resource);
    self->activation_request_.clear();
    Make(client, &xdg_activation_token_v1_interface, 1, id, &kToken, self);
  }

  static void Activate(wl_client* /*client*/, wl_resource* resource, const char* token,
                       wl_resource* surface) {
    FakeCompositor* self = Self(resource);
    const int window = self->Find(&Window::surface, surface);
    self->Update([token, window](FakeState& state) {
      state.activations.push_back(std::string("activate ") + token + " " + std::to_string(window));
    });
  }

  static constexpr struct xdg_activation_v1_interface kActivation = {
    .destroy = &Destroy, .get_activation_token = &GetToken, .activate = &Activate};

  static void BindActivation(wl_client* client, void* data, uint32_t /*version*/, uint32_t id) {
    Make(client, &xdg_activation_v1_interface, 1, id, &kActivation,
         static_cast<FakeCompositor*>(data));
  }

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
                       wl_resource* surface) {
    FakeCompositor* self = Self(resource);
    self->windows_[self->Find(&Window::surface, surface)].fractional_scale =
      Make(client, &wp_fractional_scale_v1_interface, 1, id, &kScale, self);
  }

  static constexpr struct wp_fractional_scale_manager_v1_interface kScaleManager = {
    .destroy = &Destroy, .get_fractional_scale = &GetScale};

  // wl_seat

  static void SetCursor(wl_client* /*client*/, wl_resource* resource, uint32_t serial,
                        wl_resource* surface, int32_t /*x*/, int32_t /*y*/) {
    if (surface == nullptr) {
      Self(resource)->Update(
        [serial](FakeState& state) { state.cursor_shapes.emplace_back(serial, 0); });
    }
  }

  static constexpr struct wl_pointer_interface kPointer = {.set_cursor = &SetCursor,
                                                           .release = &Destroy};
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
    // The serial of done counts the commits of each object from the start.
    self->Update([](FakeState& state) { state.text_input_commits = 0; });
  }

  static constexpr struct zwp_text_input_manager_v3_interface kTextInputManager = {
    .destroy = &Destroy, .get_text_input = &GetTextInput};

  static void BindTextInputManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    Make(client, &zwp_text_input_manager_v3_interface, static_cast<int>(version), id,
         &kTextInputManager, static_cast<FakeCompositor*>(data));
  }

  // wl_data_device_manager

  static void OfferType(wl_client* /*client*/, wl_resource* resource, const char* type) {
    Self(resource)->Update([type](FakeState& state) { state.source_types.emplace_back(type); });
  }

  static constexpr struct wl_data_source_interface kSource = {.offer = &OfferType,
                                                              .destroy = &Destroy};

  static void SetSelection(wl_client* /*client*/, wl_resource* resource, wl_resource* source,
                           uint32_t serial) {
    FakeCompositor* self = Self(resource);
    self->source_ = source;
    self->Update([serial](FakeState& state) { state.selection_serials.push_back(serial); });
  }

  static constexpr struct wl_data_device_interface kDataDevice = {.set_selection = &SetSelection,
                                                                  .release = &Destroy};

  static void Accept(wl_client* /*client*/, wl_resource* resource, uint32_t /*serial*/,
                     const char* type) {
    Self(resource)->Update([type](FakeState& state) {
      ++state.accepts;
      state.drags.push_back(std::string("accept ") + (type != nullptr ? type : "none"));
    });
  }

  static void SetActions(wl_client* /*client*/, wl_resource* resource, uint32_t actions,
                         uint32_t preferred) {
    Self(resource)->Update([&](FakeState& state) {
      state.drags.push_back("actions " + std::to_string(actions) + " " + std::to_string(preferred));
    });
    wl_data_offer_send_action(resource,
                              Self(resource)->options_.refuse_drag_action ? 0 : preferred);
  }

  static void FinishDrag(wl_client* /*client*/, wl_resource* resource) {
    Self(resource)->Update([](FakeState& state) { state.drags.emplace_back("finish"); });
  }

  static void Receive(wl_client* /*client*/, wl_resource* resource, const char* type, int32_t fd) {
    FakeCompositor* self = Self(resource);
    self->Update([self, type, fd](FakeState& state) {
      state.received_types.emplace_back(type);
      self->receive_fds_.push_back(fd);
    });
  }

  static constexpr struct wl_data_offer_interface kOffer = {.accept = &Accept,
                                                            .receive = &Receive,
                                                            .destroy = &Destroy,
                                                            .finish = &FinishDrag,
                                                            .set_actions = &SetActions};

  static void CreateDataSource(wl_client* client, wl_resource* resource, uint32_t id) {
    FakeCompositor* self = Self(resource);
    self->Update([](FakeState& state) { state.source_types.clear(); });
    Make(client, &wl_data_source_interface, wl_resource_get_version(resource), id, &kSource, self);
  }

  static void GetDataDevice(wl_client* client, wl_resource* resource, uint32_t id,
                            wl_resource* /*seat*/) {
    FakeCompositor* self = Self(resource);
    self->data_device_ = Make(client, &wl_data_device_interface, wl_resource_get_version(resource),
                              id, &kDataDevice, self);
    self->Update([](FakeState& state) { ++state.data_devices; });
  }

  static constexpr struct wl_data_device_manager_interface kDataDeviceManager = {
    .create_data_source = &CreateDataSource, .get_data_device = &GetDataDevice};

  // zwp_primary_selection_device_manager_v1

  static void OfferPrimaryType(wl_client* /*client*/, wl_resource* /*resource*/,
                               const char* /*type*/) {}

  static constexpr struct zwp_primary_selection_source_v1_interface kPrimarySource = {
    .offer = &OfferPrimaryType, .destroy = &Destroy};

  static void SetPrimary(wl_client* /*client*/, wl_resource* resource, wl_resource* source,
                         uint32_t serial) {
    FakeCompositor* self = Self(resource);
    if (!self->options_.refuse_primary) {
      self->primary_source_ = source;
      // The client that has the focus is told of its own selection too.
      self->SendPrimary({"text/plain"});
    }
    self->Update([serial](FakeState& state) { state.primary_serials.push_back(serial); });
  }

  static constexpr struct zwp_primary_selection_device_v1_interface kPrimaryDevice = {
    .set_selection = &SetPrimary, .destroy = &Destroy};

  static constexpr struct zwp_primary_selection_offer_v1_interface kPrimaryOffer = {
    .receive = &Receive, .destroy = &Destroy};

  static void CreatePrimarySource(wl_client* client, wl_resource* resource, uint32_t id) {
    Make(client, &zwp_primary_selection_source_v1_interface, 1, id, &kPrimarySource,
         Self(resource));
  }

  static void GetPrimaryDevice(wl_client* client, wl_resource* resource, uint32_t id,
                               wl_resource* /*seat*/) {
    FakeCompositor* self = Self(resource);
    self->primary_device_ =
      Make(client, &zwp_primary_selection_device_v1_interface, 1, id, &kPrimaryDevice, self);
  }

  static constexpr struct zwp_primary_selection_device_manager_v1_interface kPrimaryManager = {
    .create_source = &CreatePrimarySource, .get_device = &GetPrimaryDevice, .destroy = &Destroy};

  // Globals

  static void BindPrimaryManager(wl_client* client, void* data, uint32_t /*version*/, uint32_t id) {
    Make(client, &zwp_primary_selection_device_manager_v1_interface, 1, id, &kPrimaryManager,
         static_cast<FakeCompositor*>(data));
  }

  static void BindDataDeviceManager(wl_client* client, void* data, uint32_t version, uint32_t id) {
    Make(client, &wl_data_device_manager_interface, static_cast<int>(version), id,
         &kDataDeviceManager, static_cast<FakeCompositor*>(data));
  }

  static void BindSeat(wl_client* client, void* data, uint32_t version, uint32_t id) {
    const auto* seat = static_cast<const Seat*>(data);
    FakeCompositor* self = seat->compositor;
    self->seat_ = Make(client, &wl_seat_interface, static_cast<int>(version), id, &kSeat, self);
    self->Update([seat](FakeState& state) { state.seat_binds.push_back(seat->index); });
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

  static void BindExporter(wl_client* client, void* data, uint32_t version, uint32_t id) {
    Make(client, &zxdg_exporter_v2_interface, static_cast<int>(version), id, &kExporter,
         static_cast<FakeCompositor*>(data));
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
  add(options.wm_base_version > 0, &xdg_wm_base_interface,
      static_cast<int>(options.wm_base_version), &Handlers::BindWmBase);
  add(options.decoration, &zxdg_decoration_manager_v1_interface, 1,
      &Handlers::BindDecorationManager);
  add(options.exporter, &zxdg_exporter_v2_interface, 1, &Handlers::BindExporter);
  add(options.activation, &xdg_activation_v1_interface, 1, &Handlers::BindActivation);
  add(options.viewporter, &wp_viewporter_interface, 1, &Handlers::BindViewporter);
  add(options.fractional_scale, &wp_fractional_scale_manager_v1_interface, 1,
      &Handlers::BindScaleManager);
  add(options.cursor_shape, &wp_cursor_shape_manager_v1_interface, 1, &Handlers::BindShapeManager);
  add(options.text_input_version > 0, &zwp_text_input_manager_v3_interface,
      static_cast<int>(options.text_input_version), &Handlers::BindTextInputManager);

  const auto add_data_device = [&] {
    add(options.data_device_version > 0, &wl_data_device_manager_interface,
        static_cast<int>(options.data_device_version), &Handlers::BindDataDeviceManager);
  };
  add(options.primary_selection, &zwp_primary_selection_device_manager_v1_interface, 1,
      &Handlers::BindPrimaryManager);
  if (options.data_device_first) {
    add_data_device();
  }
  if (options.seat_version > 0) {
    AnnounceSeat();
  }
  if (!options.data_device_first) {
    add_data_device();
  }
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
  for (const int fd : receive_fds_) {
    close(fd);
  }
}

void FakeCompositor::AnnounceSeat() {
  seats_.push_back(
    std::make_unique<Seat>(Seat{.compositor = this, .index = static_cast<int>(seats_.size())}));
  Seat& seat = *seats_.back();
  seat.global =
    wl_global_create(display_, &wl_seat_interface, static_cast<int>(options_.seat_version), &seat,
                     &Handlers::BindSeat);
  if (seat.global == nullptr) {
    std::abort();
  }
}

void FakeCompositor::AddSeat() {
  Invoke([this] { AnnounceSeat(); });
}

void FakeCompositor::RemoveSeat(int index) {
  Invoke([&] {
    // The global stays until the display goes, for a bind that is on its way.
    wl_global_remove(seats_.at(static_cast<size_t>(index))->global);
    grabs_.clear();
  });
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

int FakeCompositor::Find(wl_resource* Window::* member, const wl_resource* resource) const {
  for (size_t i = 0; i < windows_.size(); ++i) {
    if (windows_[i].*member == resource) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

wl_resource* FakeCompositor::TargetSurface() const {
  return target_ < 0 ? nullptr : windows_[target_].surface;
}

void FakeCompositor::Target(int index) {
  Invoke([&] { target_ = index; });
}

namespace {

// Calls `send` with `values` as an array of the protocol.
void WithArray(const std::vector<uint32_t>& values, const std::function<void(wl_array*)>& send) {
  wl_array array;
  wl_array_init(&array);
  for (const uint32_t value : values) {
    auto* added = static_cast<uint32_t*>(wl_array_add(&array, sizeof(value)));
    if (added == nullptr) {
      std::abort();
    }
    *added = value;
  }
  send(&array);
  wl_array_release(&array);
}

}  // namespace

uint32_t FakeCompositor::Configure(int32_t width, int32_t height,
                                   const std::vector<uint32_t>& states) {
  uint32_t serial = 0;
  Invoke([&] {
    serial = wl_display_next_serial(display_);
    const Window& window = windows_[target_];
    if (window.popup != nullptr) {
      xdg_popup_send_configure(window.popup, 0, 0, width, height);
    } else {
      if (wl_resource_get_version(window.toplevel) >= XDG_TOPLEVEL_CONFIGURE_BOUNDS_SINCE_VERSION) {
        xdg_toplevel_send_configure_bounds(window.toplevel, 1920, 1080);
      }
      WithArray(states, [&](wl_array* array) {
        xdg_toplevel_send_configure(window.toplevel, width, height, array);
      });
    }
    xdg_surface_send_configure(window.xdg_surface, serial);
  });
  return serial;
}

void FakeCompositor::DecorationMode(uint32_t mode) {
  Invoke([&] { zxdg_toplevel_decoration_v1_send_configure(windows_[target_].decoration, mode); });
}

void FakeCompositor::Capabilities(const std::vector<uint32_t>& capabilities) {
  Invoke([&] {
    WithArray(capabilities, [&](wl_array* array) {
      xdg_toplevel_send_wm_capabilities(windows_[target_].toplevel, array);
    });
  });
}

void FakeCompositor::PreferredScale(uint32_t scale) {
  Invoke([&] {
    wp_fractional_scale_v1_send_preferred_scale(windows_[target_].fractional_scale, scale);
  });
}

void FakeCompositor::Close() {
  Invoke([this] { xdg_toplevel_send_close(windows_[target_].toplevel); });
}

void FakeCompositor::Repositioned() {
  Invoke([this] { xdg_popup_send_repositioned(windows_[target_].popup, reposition_token_); });
}

void FakeCompositor::PopupDone() {
  Invoke([this] {
    std::erase(grabs_, target_);
    xdg_popup_send_popup_done(windows_[target_].popup);
  });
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
  Invoke(
    [&] { wl_resource_post_error(windows_[target_].xdg_surface, code, "raised by the test"); });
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
    wl_pointer_send_enter(pointer_, serial, TargetSurface(), wl_fixed_from_double(x),
                          wl_fixed_from_double(y));
  });
  return serial;
}

void FakeCompositor::PointerLeave() {
  Send(pointer_,
       [&] { wl_pointer_send_leave(pointer_, wl_display_next_serial(display_), TargetSurface()); });
}

void FakeCompositor::PointerMotion(double x, double y) {
  Send(pointer_, [&] {
    wl_pointer_send_motion(pointer_, 0, wl_fixed_from_double(x), wl_fixed_from_double(y));
  });
}

uint32_t FakeCompositor::PointerButton(uint32_t button, bool pressed, uint32_t time) {
  uint32_t serial = 0;
  Send(pointer_, [&] {
    serial = wl_display_next_serial(display_);
    wl_pointer_send_button(
      pointer_, serial, time, button,
      pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
  });
  return serial;
}

void FakeCompositor::PointerAxis(uint32_t axis, double value, uint32_t time) {
  Send(pointer_, [&] { wl_pointer_send_axis(pointer_, time, axis, wl_fixed_from_double(value)); });
}

void FakeCompositor::PointerAxisSource(uint32_t source) {
  Send(pointer_, [&] { wl_pointer_send_axis_source(pointer_, source); });
}

void FakeCompositor::PointerAxisStop(uint32_t axis, uint32_t time) {
  Send(pointer_, [&] { wl_pointer_send_axis_stop(pointer_, time, axis); });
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

uint32_t FakeCompositor::KeyboardEnter(const std::vector<uint32_t>& held) {
  uint32_t serial = 0;
  Send(keyboard_, [&] {
    serial = wl_display_next_serial(display_);
    WithArray(held, [&](wl_array* keys) {
      wl_keyboard_send_enter(keyboard_, serial, TargetSurface(), keys);
    });
  });
  return serial;
}

void FakeCompositor::KeyboardLeave() {
  Send(keyboard_, [&] {
    wl_keyboard_send_leave(keyboard_, wl_display_next_serial(display_), TargetSurface());
  });
}

uint32_t FakeCompositor::Key(uint32_t key, bool pressed) {
  uint32_t serial = 0;
  Send(keyboard_, [&] {
    serial = wl_display_next_serial(display_);
    wl_keyboard_send_key(keyboard_, serial, 0, key,
                         pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
  });
  return serial;
}

void FakeCompositor::TextInputEnter() {
  Send(text_input_, [&] { zwp_text_input_v3_send_enter(text_input_, TargetSurface()); });
}

void FakeCompositor::TextInputLeave() {
  Send(text_input_, [&] { zwp_text_input_v3_send_leave(text_input_, TargetSurface()); });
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

wl_resource* FakeCompositor::MakeOffer(const std::vector<std::string>& types) {
  wl_resource* offer =
    Handlers::Make(client_, &wl_data_offer_interface, wl_resource_get_version(data_device_), 0,
                   &Handlers::kOffer, this);
  wl_data_device_send_data_offer(data_device_, offer);
  for (const std::string& type : types) {
    wl_data_offer_send_offer(offer, type.c_str());
  }
  return offer;
}

void FakeCompositor::OfferSelection(const std::vector<std::string>& types) {
  Send(data_device_, [&] { wl_data_device_send_selection(data_device_, MakeOffer(types)); });
}

void FakeCompositor::DragEnter(const std::vector<std::string>& types, double x, double y) {
  Send(data_device_, [&] {
    wl_resource* offer = MakeOffer(types);
    if (wl_resource_get_version(offer) >= WL_DATA_OFFER_SOURCE_ACTIONS_SINCE_VERSION) {
      wl_data_offer_send_source_actions(offer, options_.source_actions);
    }
    wl_data_device_send_enter(data_device_, wl_display_next_serial(display_), TargetSurface(),
                              wl_fixed_from_double(x), wl_fixed_from_double(y), offer);
  });
}

void FakeCompositor::DragMotion(double x, double y) {
  Send(data_device_, [&] {
    wl_data_device_send_motion(data_device_, 0, wl_fixed_from_double(x), wl_fixed_from_double(y));
  });
}

void FakeCompositor::Drop() {
  Send(data_device_, [&] { wl_data_device_send_drop(data_device_); });
}

void FakeCompositor::DragLeave() {
  Send(data_device_, [&] { wl_data_device_send_leave(data_device_); });
}

void FakeCompositor::CancelSelection() {
  Send(source_, [&] { wl_data_source_send_cancelled(source_); });
}

int FakeCompositor::ReadSelection() {
  std::array<int, 2> ends = {-1, -1};
  if (pipe2(ends.data(), O_CLOEXEC) != 0) {
    std::abort();
  }
  Send(source_, [&] { wl_data_source_send_send(source_, "text/plain;charset=utf-8", ends[1]); });
  close(ends[1]);  // libwayland sends a duplicate.
  return ends[0];
}

void FakeCompositor::SendPrimary(const std::vector<std::string>& types) {
  wl_resource* offer = Handlers::Make(client_, &zwp_primary_selection_offer_v1_interface, 1, 0,
                                      &Handlers::kPrimaryOffer, this);
  zwp_primary_selection_device_v1_send_data_offer(primary_device_, offer);
  for (const std::string& type : types) {
    zwp_primary_selection_offer_v1_send_offer(offer, type.c_str());
  }
  zwp_primary_selection_device_v1_send_selection(primary_device_, offer);
}

void FakeCompositor::OfferPrimary(const std::vector<std::string>& types) {
  Send(primary_device_, [&] { SendPrimary(types); });
}

void FakeCompositor::CancelPrimary() {
  Send(primary_source_, [&] { zwp_primary_selection_source_v1_send_cancelled(primary_source_); });
}

int FakeCompositor::ReadPrimary() {
  std::array<int, 2> ends = {-1, -1};
  if (pipe2(ends.data(), O_CLOEXEC) != 0) {
    std::abort();
  }
  SendPrimaryTo(ends[1]);
  return ends[0];
}

void FakeCompositor::SendPrimaryTo(int fd) {
  Send(primary_source_,
       [&] { zwp_primary_selection_source_v1_send_send(primary_source_, "text/plain", fd); });
  close(fd);  // libwayland sends a duplicate.
}

int FakeCompositor::TakeReceiveFd() {
  std::unique_lock lock(mutex_);
  if (!changed_.wait_for(lock, std::chrono::seconds(5), [this] { return !receive_fds_.empty(); })) {
    return -1;
  }
  const int fd = receive_fds_.front();
  receive_fds_.erase(receive_fds_.begin());
  return fd;
}

}  // namespace mimikit::testing
