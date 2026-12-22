#include "platform/wayland/wayland_window.hpp"

#include <algorithm>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include <wayland-client.h>

#include "core/input.hpp"
#include "fractional-scale-v1-client-protocol.h"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "platform/platform.hpp"
#include "platform/wayland/proxy.hpp"
#include "platform/wayland/scale.hpp"
#include "platform/wayland/wayland_clipboard.hpp"
#include "platform/wayland/wayland_seat.hpp"
#include "renderer/renderer.hpp"
#include "viewporter-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

namespace mimikit {

std::expected<std::unique_ptr<WaylandWindow>, Error> WaylandWindow::Create(
  const WindowGlobals& globals, const PlatformWindowOptions& options, WindowDelegate* delegate) {
  std::unique_ptr<WaylandWindow> window(
    new WaylandWindow(globals, ToLogicalSize(options.size), delegate));
  if (!window->Init(globals, options)) {
    return std::unexpected(Error{"cannot create a Wayland window"});
  }
  return window;
}

WaylandWindow::~WaylandWindow() {
  clipboard_->CancelPaste(this);
  seat_->RemoveWindow(this);
  std::erase(gate_->waiting, this);
}

void ConfigureGate::Open() {
  closed = false;
  // A delegate cannot destroy a window from here, so the pointers stay good.
  for (WaylandWindow* window : std::exchange(waiting, {})) {
    window->Configure();
  }
}

void WaylandWindow::Configure() {
  if (gate_->closed && !configured_) {
    if (std::ranges::find(gate_->waiting, this) == gate_->waiting.end()) {
      gate_->waiting.push_back(this);
    }
    return;
  }
  if (delegate_ != nullptr) {
    configured_ = true;
    delegate_->OnConfigure(metrics());
  }
}

// Object creation only fails when memory runs out or a message cannot be built.
bool WaylandWindow::Init(const WindowGlobals& globals, const PlatformWindowOptions& options) {
  static constexpr xdg_surface_listener kSurfaceListener = {.configure = &HandleSurfaceConfigure};
  // Only the events of version 1, which is what the platform binds.
  static constexpr xdg_toplevel_listener kToplevelListener = {
    .configure = &HandleToplevelConfigure,
    .close = &HandleClose,
    .configure_bounds = nullptr,
    .wm_capabilities = nullptr,
  };
  static constexpr wp_fractional_scale_v1_listener kScaleListener = {.preferred_scale =
                                                                       &HandlePreferredScale};

  surface_.reset(wl_compositor_create_surface(globals.compositor));
  if (!surface_) {
    return false;
  }
  globals.seat->AddWindow(surface_.get(), this);
  xdg_surface_.reset(xdg_wm_base_get_xdg_surface(globals.wm_base, surface_.get()));
  if (!xdg_surface_) {
    return false;
  }
  xdg_surface_add_listener(xdg_surface_.get(), &kSurfaceListener, this);
  toplevel_.reset(xdg_surface_get_toplevel(xdg_surface_.get()));
  if (!toplevel_) {
    return false;
  }
  xdg_toplevel_add_listener(toplevel_.get(), &kToplevelListener, this);
  xdg_toplevel_set_app_id(toplevel_.get(), options.app_id.c_str());
  xdg_toplevel_set_title(toplevel_.get(), options.title.c_str());

  // The compositor's answer needs no listener: mimikit draws no decorations of its own yet.
  if (globals.decoration_manager != nullptr) {
    decoration_.reset(zxdg_decoration_manager_v1_get_toplevel_decoration(globals.decoration_manager,
                                                                         toplevel_.get()));
    if (!decoration_) {
      return false;
    }
    zxdg_toplevel_decoration_v1_set_mode(decoration_.get(),
                                         ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
  }

  // A fractional scale is only usable if the viewport can map the buffer back to logical pixels.
  if (globals.viewporter != nullptr && globals.fractional_scale_manager != nullptr) {
    viewport_.reset(wp_viewporter_get_viewport(globals.viewporter, surface_.get()));
    fractional_scale_.reset(wp_fractional_scale_manager_v1_get_fractional_scale(
      globals.fractional_scale_manager, surface_.get()));
    if (!viewport_ || !fractional_scale_) {
      return false;
    }
    wp_fractional_scale_v1_add_listener(fractional_scale_.get(), &kScaleListener, this);
  }

  // The last commit from this thread: from here on presenting commits the surface.
  wl_surface_commit(surface_.get());
  return true;
}

NativeSurface WaylandWindow::native_surface() const {
  return {.display = display_, .surface = surface_.get()};
}

void WaylandWindow::SetCursor(CursorShape shape) {
  cursor_ = shape;
  seat_->UpdateCursor(this);
}

void WaylandWindow::SetTextInput(TextInputClient* client) {
  text_input_ = client;
  seat_->text_input().UpdateClient(this);
}

void WaylandWindow::TextInputChanged(TextChangeCause cause) {
  seat_->text_input().Changed(this, cause);
}

void WaylandWindow::SetClipboard(std::string text) { clipboard_->Copy(std::move(text)); }

void WaylandWindow::RequestPaste() { clipboard_->Paste(this); }

void WaylandWindow::DetachDelegate() {
  delegate_ = nullptr;
  clipboard_->CancelPaste(this);
  SetTextInput(nullptr);
}

std::move_only_function<void()> WaylandWindow::PrepareCommit() {
  // Painting may have moved the cursor. Before the frame is committed, as version 2 of text-input
  // applies the cursor rectangle with that commit.
  seat_->text_input().Flush();
  return [this, serial = *serial_, size = size_] { ApplySurfaceState(serial, size); };
}

void WaylandWindow::ApplySurfaceState(uint32_t serial, LogicalSize size) {
  static constexpr wl_callback_listener kFrameListener = {.done = &HandleFrameDone};

  if (acked_serial_ != serial) {
    acked_serial_ = serial;
    xdg_surface_ack_configure(xdg_surface_.get(), serial);
  }
  if (viewport_) {
    wp_viewport_set_destination(viewport_.get(), size.width, size.height);
  }
  Proxy<wl_callback> callback(wl_surface_frame(surface_.get()));
  if (!callback) {
    return;
  }
  // `done` cannot arrive before the commit that follows this closure, so the UI thread does not
  // dispatch the callback while it is set up here.
  wl_callback_add_listener(callback.get(), &kFrameListener, this);
  const std::scoped_lock lock(frame_mutex_);
  frame_callbacks_.push_back(std::move(callback));
}

WindowMetrics WaylandWindow::metrics() const {
  return {
    .size = {static_cast<float>(size_.width), static_cast<float>(size_.height)},
    .pixel_size = ToPixelSize(size_, scale_),
    .scale = static_cast<float>(scale_) / static_cast<float>(kScaleDenominator),
  };
}

void WaylandWindow::HandleSurfaceConfigure(void* data, xdg_surface* /*surface*/, uint32_t serial) {
  auto* window = static_cast<WaylandWindow*>(data);
  if (window->pending_width_ > 0) {
    window->size_.width = window->pending_width_;
  }
  if (window->pending_height_ > 0) {
    window->size_.height = window->pending_height_;
  }
  window->serial_ = serial;
  window->Configure();
}

void WaylandWindow::HandleToplevelConfigure(void* data, xdg_toplevel* /*toplevel*/, int32_t width,
                                            int32_t height, wl_array* /*states*/) {
  auto* window = static_cast<WaylandWindow*>(data);
  window->pending_width_ = width;
  window->pending_height_ = height;
}

void WaylandWindow::HandleClose(void* data, xdg_toplevel* /*toplevel*/) {
  auto* window = static_cast<WaylandWindow*>(data);
  if (window->delegate_ != nullptr) {
    window->delegate_->OnCloseRequested();
  }
}

void WaylandWindow::HandlePreferredScale(void* data, wp_fractional_scale_v1* /*object*/,
                                         uint32_t scale) {
  auto* window = static_cast<WaylandWindow*>(data);
  if (scale == 0 || scale == window->scale_) {
    return;
  }
  window->scale_ = scale;
  // Before the first configure the window may not draw, so the scale waits for it.
  if (window->serial_) {
    window->Configure();
  }
}

void WaylandWindow::HandleFrameDone(void* data, wl_callback* callback, uint32_t /*time*/) {
  auto* window = static_cast<WaylandWindow*>(data);
  {
    const std::scoped_lock lock(window->frame_mutex_);
    std::erase_if(window->frame_callbacks_,
                  [callback](const Proxy<wl_callback>& owned) { return owned.get() == callback; });
  }
  if (window->delegate_ != nullptr) {
    window->delegate_->OnFrameDone();
  }
}

}  // namespace mimikit
