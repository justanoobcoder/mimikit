#include "platform/wayland/wayland_window.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <wayland-client.h>

#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "fractional-scale-v1-client-protocol.h"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "platform/linux/atspi_bridge.hpp"
#include "platform/platform.hpp"
#include "platform/wayland/proxy.hpp"
#include "platform/wayland/scale.hpp"
#include "platform/wayland/wayland_activation.hpp"
#include "platform/wayland/wayland_clipboard.hpp"
#include "platform/wayland/wayland_seat.hpp"
#include "renderer/renderer.hpp"
#include "text/unicode.hpp"
#include "viewporter-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

namespace mimikit {
namespace {

// In bytes. A compositor may close the connection over a message of more than 4096.
constexpr size_t kMaxTitle = 4000;

std::string CutTitle(std::string title) {
  if (title.size() > kMaxTitle) {
    title.resize(FloorCodePoint(title, kMaxTitle));
  }
  return title;
}

struct Span {
  int32_t start = 0;
  int32_t length = 1;
};

// The whole pixels that cover `length` from `start`, within a side of `limit` pixels and at least
// one of them, as xdg_positioner demands of an anchor rectangle.
Span AnchorSpan(float start, float length, int32_t limit) {
  const auto max = static_cast<float>(limit);
  const auto first = static_cast<int32_t>(std::clamp(std::floor(start), 0.0F, max - 1));
  const auto end =
    static_cast<int32_t>(std::clamp(std::ceil(start + length), static_cast<float>(first) + 1, max));
  return {.start = first, .length = end - first};
}

// The bit of an enum value of the protocol in a set of them. Values too new to have one are left
// out.
constexpr uint32_t Bit(uint32_t value) { return value < 32 ? uint32_t{1} << value : 0; }

uint32_t ToBits(const wl_array& values) {
  uint32_t bits = 0;
  for (const uint32_t value :
       std::span(static_cast<const uint32_t*>(values.data), values.size / sizeof(uint32_t))) {
    bits |= Bit(value);
  }
  return bits;
}

constexpr uint32_t kTiledStates =
  Bit(XDG_TOPLEVEL_STATE_TILED_LEFT) | Bit(XDG_TOPLEVEL_STATE_TILED_RIGHT) |
  Bit(XDG_TOPLEVEL_STATE_TILED_TOP) | Bit(XDG_TOPLEVEL_STATE_TILED_BOTTOM);
// The states in which the compositor says how large the window is.
constexpr uint32_t kFixedStates =
  kTiledStates | Bit(XDG_TOPLEVEL_STATE_MAXIMIZED) | Bit(XDG_TOPLEVEL_STATE_FULLSCREEN);

uint32_t ToResizeEdge(WindowEdge edge) {
  switch (edge) {
    case WindowEdge::kTop:
      return XDG_TOPLEVEL_RESIZE_EDGE_TOP;
    case WindowEdge::kBottom:
      return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
    case WindowEdge::kLeft:
      return XDG_TOPLEVEL_RESIZE_EDGE_LEFT;
    case WindowEdge::kRight:
      return XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
    case WindowEdge::kTopLeft:
      return XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT;
    case WindowEdge::kTopRight:
      return XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT;
    case WindowEdge::kBottomLeft:
      return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT;
    case WindowEdge::kBottomRight:
      return XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT;
  }
  return XDG_TOPLEVEL_RESIZE_EDGE_NONE;
}

}  // namespace

std::expected<std::unique_ptr<WaylandWindow>, Error> WaylandWindow::Create(
  const WindowGlobals& globals, const PlatformWindowOptions& options, WindowDelegate* delegate) {
  std::unique_ptr<WaylandWindow> window(
    new WaylandWindow(globals, ToLogicalSize(options.size), delegate));
  if (!window->InitSurface(globals) || !window->InitToplevel(globals, options)) {
    return std::unexpected(Error{"cannot create a Wayland window"});
  }
  window->Commit();
  return window;
}

std::expected<std::unique_ptr<WaylandWindow>, Error> WaylandWindow::CreatePopup(
  const WindowGlobals& globals, const WaylandWindow& parent, const PopupOptions& options,
  WindowDelegate* delegate) {
  if (!parent.configured_ || parent.dismissed_) {
    return std::unexpected(Error{"cannot open a popup of a window that is not shown"});
  }
  std::unique_ptr<WaylandWindow> window(
    new WaylandWindow(globals, ToLogicalSize(options.size), delegate));
  // A good guess until the popup has its own, so that the first frame is likely to be right.
  window->scale_ = parent.scale_;
  if (!window->InitSurface(globals) || !window->InitPopup(globals, parent, options)) {
    return std::unexpected(Error{"cannot create a Wayland popup"});
  }
  window->Commit();
  return window;
}

WaylandWindow::WaylandWindow(const WindowGlobals& globals, LogicalSize size,
                             WindowDelegate* delegate)
    : display_(globals.display),
      seat_(globals.seat),
      clipboard_(globals.clipboard),
      accessibility_(globals.accessibility),
      gate_(globals.gate),
      activation_(globals.activation),
      delegate_(delegate),
      size_(size),
      floating_size_(size) {}

WaylandWindow::~WaylandWindow() {
  accessibility_->SetSource(this, nullptr, is_popup(), {});
  clipboard_->RemoveWindow(this);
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
bool WaylandWindow::InitSurface(const WindowGlobals& globals) {
  static constexpr xdg_surface_listener kSurfaceListener = {.configure = &HandleSurfaceConfigure};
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
  return true;
}

bool WaylandWindow::InitToplevel(const WindowGlobals& globals,
                                 const PlatformWindowOptions& options) {
  static constexpr xdg_toplevel_listener kToplevelListener = {
    .configure = &HandleToplevelConfigure,
    .close = &HandleClose,
    .configure_bounds = &HandleConfigureBounds,
    .wm_capabilities = &HandleCapabilities,
  };
  static constexpr zxdg_toplevel_decoration_v1_listener kDecorationListener = {
    .configure = &HandleDecorationMode};
  toplevel_.reset(xdg_surface_get_toplevel(xdg_surface_.get()));
  if (!toplevel_) {
    return false;
  }
  xdg_toplevel_add_listener(toplevel_.get(), &kToplevelListener, this);
  xdg_toplevel_set_app_id(toplevel_.get(), options.app_id.c_str());
  title_ = CutTitle(options.title);
  xdg_toplevel_set_title(toplevel_.get(), title_.c_str());
  if (options.parent != nullptr) {
    // Every window of this platform is one of its own.
    const auto& parent = static_cast<const WaylandWindow&>(*options.parent);
    xdg_toplevel_set_parent(toplevel_.get(), parent.toplevel_.get());
  }
  if (globals.decoration_manager != nullptr) {
    decoration_.reset(zxdg_decoration_manager_v1_get_toplevel_decoration(globals.decoration_manager,
                                                                         toplevel_.get()));
    if (!decoration_) {
      return false;
    }
    zxdg_toplevel_decoration_v1_add_listener(decoration_.get(), &kDecorationListener, this);
    zxdg_toplevel_decoration_v1_set_mode(decoration_.get(),
                                         ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
  }

  // Without the protocol the app draws the title bar; with it, the compositor is taken to until it
  // says otherwise.
  pending_server_side_ = decoration_ != nullptr;
  frame_.title_bar = !pending_server_side_;
  TakeLimits(options.limits);
  sent_min_size_ = MinSize();
  if (sent_min_size_ != LogicalSize{.width = 0, .height = 0}) {
    xdg_toplevel_set_min_size(toplevel_.get(), sent_min_size_.width, sent_min_size_.height);
  }
  if (fixed_) {
    xdg_toplevel_set_max_size(toplevel_.get(), sent_min_size_.width, sent_min_size_.height);
  }
  if (options.fullscreen) {
    xdg_toplevel_set_fullscreen(toplevel_.get(), nullptr);
  }
  if (options.maximized) {
    xdg_toplevel_set_maximized(toplevel_.get());
  }
  return true;
}

bool WaylandWindow::InitPopup(const WindowGlobals& globals, const WaylandWindow& parent,
                              const PopupOptions& options) {
  // Which request a repositioning answers does not matter: the next configure says the size.
  static constexpr xdg_popup_listener kPopupListener = {
    .configure = &HandlePopupConfigure,
    .popup_done = &HandlePopupDone,
    .repositioned = [](void*, xdg_popup*, uint32_t) {},
  };

  parent_ = &parent;
  wm_base_ = globals.wm_base;
  wanted_size_ = size_;
  const Proxy<xdg_positioner> positioner = MakePositioner(options.anchor);
  if (!positioner) {
    return false;
  }
  popup_.reset(
    xdg_surface_get_popup(xdg_surface_.get(), parent.xdg_surface_.get(), positioner.get()));
  if (!popup_) {
    return false;
  }
  xdg_popup_add_listener(popup_.get(), &kPopupListener, this);
  // Before the first commit, as the protocol demands.
  seat_->GrabPopup(popup_.get(), this, &parent);
  return true;
}

Proxy<xdg_positioner> WaylandWindow::MakePositioner(const Rect& anchor) const {
  Proxy<xdg_positioner> positioner(xdg_wm_base_create_positioner(wm_base_));
  if (!positioner) {
    return positioner;
  }
  // The window geometry is never set, so it is the whole surface, as large as the window.
  const Span x = AnchorSpan(anchor.x, anchor.width, parent_->size_.width);
  const Span y = AnchorSpan(anchor.y, anchor.height, parent_->size_.height);
  xdg_positioner_set_size(positioner.get(), wanted_size_.width, wanted_size_.height);
  xdg_positioner_set_anchor_rect(positioner.get(), x.start, y.start, x.length, y.length);
  xdg_positioner_set_anchor(positioner.get(), XDG_POSITIONER_ANCHOR_BOTTOM_LEFT);
  xdg_positioner_set_gravity(positioner.get(), XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
  xdg_positioner_set_constraint_adjustment(positioner.get(),
                                           XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y |
                                             XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
                                             XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y);
  return positioner;
}

bool WaylandWindow::Reposition(const Rect& anchor) {
  if (!popup_ || dismissed_ ||
      xdg_popup_get_version(popup_.get()) < XDG_POPUP_REPOSITION_SINCE_VERSION) {
    return false;
  }
  const Proxy<xdg_positioner> positioner = MakePositioner(anchor);
  if (!positioner) {
    return false;
  }
  // The anchor is of the frame that the parent is about to draw, which may have another size than
  // the one the compositor has.
  xdg_positioner_set_parent_size(positioner.get(), parent_->size_.width, parent_->size_.height);
  xdg_popup_reposition(popup_.get(), positioner.get(), 0);
  return true;
}

void WaylandWindow::Commit() {
  // The last commit from this thread: from here on presenting commits the surface.
  wl_surface_commit(surface_.get());
}

NativeSurface WaylandWindow::native_surface() const {
  return {.display = display_, .surface = surface_.get()};
}

void WaylandWindow::SetTitle(std::string title) {
  title = CutTitle(std::move(title));
  if (title == title_) {
    return;
  }
  title_ = std::move(title);
  xdg_toplevel_set_title(toplevel_.get(), title_.c_str());
  accessibility_->SetTitle(this, title_);
}

void WaylandWindow::TakeLimits(const WindowLimits& limits) {
  title_bar_height_ = std::max(static_cast<int32_t>(std::lround(limits.title_bar_height)), 0);
  title_bar_min_width_ = static_cast<int32_t>(std::ceil(limits.title_bar_min_width));
  min_size_ = limits.min_size;
  fixed_ = limits.fixed;
}

void WaylandWindow::SetLimits(const WindowLimits& limits) {
  if (!toplevel_) {
    return;
  }
  TakeLimits(limits);
  // Before the first configure nothing was drawn, and it finds the new limits.
  if (!serial_) {
    return;
  }
  const LogicalSize before = size_;
  if (ChoosesSize()) {
    FitToLimits();
  }
  if (size_ != before) {
    Configure();
  }
}

bool WaylandWindow::ChoosesSize() const {
  // While the user resizes the window, the compositor says how large it is at most.
  return (states_ & (kFixedStates | Bit(XDG_TOPLEVEL_STATE_RESIZING))) == 0;
}

void WaylandWindow::FitToLimits() {
  const LogicalSize least = MinSize();
  size_ = fixed_ ? least
                 : LogicalSize{.width = std::max(size_.width, least.width),
                               .height = std::max(size_.height, least.height)};
  floating_size_ = {.width = size_.width, .height = std::max(size_.height - bar_height(), 1)};
}

void WaylandWindow::SetCursor(CursorShape shape) {
  cursor_ = shape;
  seat_->UpdateCursor(this);
}

void WaylandWindow::StartMove() {
  if (const uint32_t serial = TakeButtonPress(); serial != 0) {
    xdg_toplevel_move(toplevel_.get(), seat_->proxy(), serial);
  }
}

void WaylandWindow::StartResize(WindowEdge edge) {
  if (const uint32_t serial = TakeButtonPress(); serial != 0) {
    xdg_toplevel_resize(toplevel_.get(), seat_->proxy(), serial, ToResizeEdge(edge));
  }
}

void WaylandWindow::Minimize() {
  if (toplevel_) {
    xdg_toplevel_set_minimized(toplevel_.get());
  }
}

void WaylandWindow::ToggleMaximized() {
  if (!toplevel_) {
    return;
  }
  if (frame_.maximized) {
    xdg_toplevel_unset_maximized(toplevel_.get());
  } else {
    xdg_toplevel_set_maximized(toplevel_.get());
  }
}

void WaylandWindow::SetFullscreen(bool fullscreen) {
  if (!toplevel_) {
    return;
  }
  ExpectAnswer(fullscreen_);
  if (fullscreen) {
    xdg_toplevel_set_fullscreen(toplevel_.get(), nullptr);
  } else {
    xdg_toplevel_unset_fullscreen(toplevel_.get());
  }
}

void WaylandWindow::SetMaximized(bool maximized) {
  if (!toplevel_) {
    return;
  }
  ExpectAnswer(maximized_);
  if (maximized) {
    xdg_toplevel_set_maximized(toplevel_.get());
  } else {
    xdg_toplevel_unset_maximized(toplevel_.get());
  }
}

void WaylandWindow::ExpectAnswer(AskedState& asked) {
  static constexpr wl_callback_listener kSyncListener = {.done = &HandleRequestSync};
  Sync(asked, kSyncListener);
}

void WaylandWindow::Sync(AskedState& asked, const wl_callback_listener& listener) {
  asked.sync.reset(wl_display_sync(display_));
  if (asked.sync) {
    wl_callback_add_listener(asked.sync.get(), &listener, &asked);
  }
}

void WaylandWindow::Tell(const AskedState& asked) {
  const bool now = (states_ & Bit(asked.state)) != 0;
  // Some compositors, such as sway, only make a window fullscreen once it is on the screen, and
  // send another configure before. So "no" is no answer until then.
  const bool answered = !asked.sync && (shown_ || now);
  // Some take a fullscreen window for maximized as well, if it was, and others do not.
  const bool unclear =
    &asked == &maximized_ && !now && (states_ & Bit(XDG_TOPLEVEL_STATE_FULLSCREEN)) != 0;
  if (toplevel_ && answered && !unclear && delegate_ != nullptr) {
    (delegate_->*asked.tell)(now);
  }
}

void WaylandWindow::Activate(std::string token) {
  if (!token.empty()) {
    activation_->Activate(surface_.get(), token);
    return;
  }
  activating_ = activation_->Request(
    [this](const std::string& own) { activation_->Activate(surface_.get(), own); });
}

void WaylandWindow::ShowMenu(Point position) {
  if (const uint32_t serial = TakeButtonPress(); serial != 0) {
    xdg_toplevel_show_window_menu(toplevel_.get(), seat_->proxy(), serial,
                                  static_cast<int32_t>(std::lround(position.x)),
                                  static_cast<int32_t>(std::lround(position.y)));
  }
}

uint32_t WaylandWindow::TakeButtonPress() {
  if (!toplevel_ || seat_->proxy() == nullptr) {
    return 0;
  }
  seat_->EndClicks();
  return seat_->button_serial();
}

LogicalSize WaylandWindow::MinSize() const {
  LogicalSize least =
    min_size_ != Size{} ? ToLogicalSize(min_size_) : LogicalSize{.width = 0, .height = 0};
  if (frame_.title_bar) {
    least.width = std::max(least.width, title_bar_min_width_);
    least.height = (min_size_.height > 0 ? least.height : 0) + title_bar_height_;
  }
  return least;
}

void WaylandWindow::SetTextInput(TextInputClient* client) {
  text_input_ = client;
  seat_->text_input().UpdateClient(this);
}

void WaylandWindow::TextInputChanged(TextChangeCause cause) {
  seat_->text_input().Changed(this, cause);
}

void WaylandWindow::SetAccessibleSource(AccessibleSource* source) {
  accessibility_->SetSource(this, source, is_popup(), title_);
}

void WaylandWindow::AccessibleChanged() { accessibility_->Changed(this); }

void WaylandWindow::SetClipboard(ClipboardKind kind, std::string text) {
  clipboard_->Copy(kind, std::move(text));
}

void WaylandWindow::RequestPaste(ClipboardKind kind) { clipboard_->Paste(kind, this); }

void WaylandWindow::DetachDelegate() {
  delegate_ = nullptr;
  clipboard_->RemoveWindow(this);
  SetTextInput(nullptr);
  SetAccessibleSource(nullptr);
}

std::move_only_function<void()> WaylandWindow::PrepareCommit() {
  // Painting may have moved the cursor. Before the frame is committed, as version 2 of text-input
  // applies the cursor rectangle with that commit.
  seat_->text_input().Flush();
  return [this, serial = *serial_, size = size_, min_size = MinSize()] {
    ApplySurfaceState(serial, size, min_size);
  };
}

void WaylandWindow::ApplySurfaceState(uint32_t serial, LogicalSize size, LogicalSize min_size) {
  static constexpr wl_callback_listener kFrameListener = {.done = &HandleFrameDone};

  if (acked_serial_ != serial) {
    acked_serial_ = serial;
    xdg_surface_ack_configure(xdg_surface_.get(), serial);
  }
  if (toplevel_ && sent_min_size_ != min_size) {
    sent_min_size_ = min_size;
    if (fixed_) {
      // No limit meanwhile: a largest size below the least one is a protocol error.
      xdg_toplevel_set_max_size(toplevel_.get(), 0, 0);
    }
    xdg_toplevel_set_min_size(toplevel_.get(), min_size.width, min_size.height);
    if (fixed_) {
      xdg_toplevel_set_max_size(toplevel_.get(), min_size.width, min_size.height);
    }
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
    .frame = frame_,
  };
}

void WaylandWindow::HandleSurfaceConfigure(void* data, xdg_surface* /*surface*/, uint32_t serial) {
  auto* window = static_cast<WaylandWindow*>(data);
  window->ApplyConfigure();
  window->serial_ = serial;
  // First, so that the app has changed the content when it is painted in the new size.
  window->Tell(window->fullscreen_);
  window->Tell(window->maximized_);
  window->Configure();
}

WindowFrameState WaylandWindow::ToplevelFrame() const {
  const auto in = [](uint32_t set, uint32_t value) { return (set & Bit(value)) != 0; };
  const uint32_t states = pending_states_;
  const uint32_t capabilities = pending_capabilities_;
  WindowFrameState frame = {
    .active = in(states, XDG_TOPLEVEL_STATE_ACTIVATED),
    .maximized = in(states, XDG_TOPLEVEL_STATE_MAXIMIZED),
    .can_minimize = in(capabilities, XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE),
    .can_maximize = in(capabilities, XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE),
    .has_menu = in(capabilities, XDG_TOPLEVEL_WM_CAPABILITIES_WINDOW_MENU),
  };
  // A window that is maximized all the same can be restored.
  frame.can_maximize = frame.can_maximize && (!fixed_ || frame.maximized);
  frame.title_bar = !pending_server_side_ && !in(states, XDG_TOPLEVEL_STATE_FULLSCREEN);
  if (frame.title_bar && !frame.maximized && !fixed_) {
    frame.resizable = {.top = !in(states, XDG_TOPLEVEL_STATE_TILED_TOP),
                       .bottom = !in(states, XDG_TOPLEVEL_STATE_TILED_BOTTOM),
                       .left = !in(states, XDG_TOPLEVEL_STATE_TILED_LEFT),
                       .right = !in(states, XDG_TOPLEVEL_STATE_TILED_RIGHT)};
  }
  return frame;
}

void WaylandWindow::ApplyConfigure() {
  if (toplevel_) {
    frame_ = ToplevelFrame();
    states_ = pending_states_;
  }
  const int32_t bar = bar_height();
  // The title bar may be wider than the content that the app asked for.
  size_.width =
    pending_width_ > 0 ? pending_width_ : std::max(floating_size_.width, MinSize().width);
  size_.height = pending_height_ > 0 ? pending_height_ : floating_size_.height + bar;
  if (toplevel_ && ChoosesSize()) {
    // The compositor may repeat the size it knows, from before the window grew.
    FitToLimits();
  } else if ((states_ & kFixedStates) == 0) {
    floating_size_ = {.width = size_.width, .height = std::max(size_.height - bar, 1)};
  }
}

void WaylandWindow::HandleToplevelConfigure(void* data, xdg_toplevel* /*toplevel*/, int32_t width,
                                            int32_t height, wl_array* states) {
  auto* window = static_cast<WaylandWindow*>(data);
  window->pending_width_ = width;
  window->pending_height_ = height;
  window->pending_states_ = ToBits(*states);
}

void WaylandWindow::HandleCapabilities(void* data, xdg_toplevel* /*toplevel*/,
                                       wl_array* capabilities) {
  static_cast<WaylandWindow*>(data)->pending_capabilities_ = ToBits(*capabilities);
}

void WaylandWindow::HandleDecorationMode(void* data, zxdg_toplevel_decoration_v1* /*decoration*/,
                                         uint32_t mode) {
  static_cast<WaylandWindow*>(data)->pending_server_side_ =
    mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
}

void WaylandWindow::HandleClose(void* data, xdg_toplevel* /*toplevel*/) {
  auto* window = static_cast<WaylandWindow*>(data);
  if (window->delegate_ != nullptr) {
    window->delegate_->OnCloseRequested();
    // The app may have changed a text field, which the input method is told at once.
    window->seat_->text_input().Flush();
  }
}

// Where the popup is does not matter to it, only how large.
void WaylandWindow::HandlePopupConfigure(void* data, xdg_popup* /*popup*/, int32_t /*x*/,
                                         int32_t /*y*/, int32_t width, int32_t height) {
  auto* window = static_cast<WaylandWindow*>(data);
  window->pending_width_ = width;
  window->pending_height_ = height;
}

void WaylandWindow::HandlePopupDone(void* data, xdg_popup* /*popup*/) {
  auto* window = static_cast<WaylandWindow*>(data);
  if (std::exchange(window->dismissed_, true)) {
    return;
  }
  window->seat_->EndGrab(window);
  if (window->delegate_ != nullptr) {
    window->delegate_->OnCloseRequested();
    window->seat_->text_input().Flush();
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

void WaylandWindow::HandleRequestSync(void* data, wl_callback* /*callback*/, uint32_t /*serial*/) {
  auto& asked = *static_cast<AskedState*>(data);
  asked.sync.reset();
  // The next configure is the answer, but a compositor that cannot do it ignores the request.
  if ((asked.window->pending_capabilities_ & Bit(asked.capability)) == 0) {
    asked.window->Tell(asked);
  }
}

void WaylandWindow::HandleShownSync(void* data, wl_callback* /*callback*/, uint32_t /*serial*/) {
  auto& asked = *static_cast<AskedState*>(data);
  asked.sync.reset();
  asked.window->Tell(asked);
}

void WaylandWindow::HandleFrameDone(void* data, wl_callback* callback, uint32_t /*time*/) {
  static constexpr wl_callback_listener kShownListener = {.done = &HandleShownSync};

  auto* window = static_cast<WaylandWindow*>(data);
  {
    const std::scoped_lock lock(window->frame_mutex_);
    std::erase_if(window->frame_callbacks_,
                  [callback](const Proxy<wl_callback>& owned) { return owned.get() == callback; });
  }
  // The configure that makes a new window fullscreen may come right behind this. A request that
  // waits is answered after it anyway.
  if (!std::exchange(window->shown_, true) && window->toplevel_) {
    for (AskedState* const asked : {&window->fullscreen_, &window->maximized_}) {
      if (!asked->sync) {
        window->Sync(*asked, kShownListener);
      }
    }
  }
  if (window->delegate_ != nullptr) {
    window->delegate_->OnFrameDone();
  }
}

}  // namespace mimikit
