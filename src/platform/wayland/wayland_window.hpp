#ifndef MIMIKIT_PLATFORM_WAYLAND_WAYLAND_WINDOW_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_WAYLAND_WINDOW_HPP_

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <wayland-client.h>

#include "core/accessibility.hpp"
#include "core/input.hpp"
#include "core/text_input.hpp"
#include "mimikit/error.hpp"
#include "platform/platform.hpp"
#include "platform/wayland/proxy.hpp"
#include "platform/wayland/scale.hpp"
#include "renderer/renderer.hpp"

namespace mimikit {

class ActivationRequest;
class AtspiBridge;
class WaylandActivation;
class WaylandClipboard;
class WaylandSeat;
class WaylandWindow;

// Holds back the first `OnConfigure` of windows while the colors of the first frame are unknown.
struct ConfigureGate {
  // Lets the waiting windows, and all later ones, through.
  void Open();

  bool closed = false;
  std::vector<WaylandWindow*> waiting;
};

// What a window is made from. Not owned; the optional globals may be null.
struct WindowGlobals {
  wl_display* display = nullptr;
  wl_compositor* compositor = nullptr;
  xdg_wm_base* wm_base = nullptr;
  wp_viewporter* viewporter = nullptr;
  wp_fractional_scale_manager_v1* fractional_scale_manager = nullptr;
  zxdg_decoration_manager_v1* decoration_manager = nullptr;
  WaylandSeat* seat = nullptr;                    // Never null.
  WaylandClipboard* clipboard = nullptr;          // Never null.
  AtspiBridge* accessibility = nullptr;           // Never null.
  const WaylandActivation* activation = nullptr;  // Never null.
  ConfigureGate* gate = nullptr;                  // Never null.
};

// An xdg_toplevel window, or an xdg_popup of another window. Belongs to the UI thread; only the
// closures from `PrepareCommit` run on the render thread. Must be destroyed before its platform.
//
// A delegate may destroy the window from a task given to `Platform::Post`, but not from inside a
// call to the delegate: the window is still handling the event that caused it.
class WaylandWindow final : public PlatformWindow {
 public:
  // Creates the surface and makes the initial commit, without a buffer.
  static std::expected<std::unique_ptr<WaylandWindow>, Error> Create(
    const WindowGlobals& globals, const PlatformWindowOptions& options, WindowDelegate* delegate);
  // Likewise for a popup, as `Platform::CreatePopup` says. Fails if `parent` was not configured
  // yet, or is a popup that the compositor has closed.
  static std::expected<std::unique_ptr<WaylandWindow>, Error> CreatePopup(
    const WindowGlobals& globals, const WaylandWindow& parent, const PopupOptions& options,
    WindowDelegate* delegate);

  ~WaylandWindow() override;

  bool is_popup() const { return popup_ != nullptr; }

  // Where the seat sends input: null before the first configure and once detached.
  WindowDelegate* input_delegate() const { return configured_ ? delegate_ : nullptr; }

  // Tells the delegate the metrics, unless the gate holds them back.
  void Configure();

  // What the pointer is to look like over this window.
  CursorShape cursor() const { return cursor_; }

  // The focused text field, or null.
  TextInputClient* text_input() const { return text_input_; }

  NativeSurface native_surface() const override;
  void SetTitle(std::string title) override;
  void SetLimits(const WindowLimits& limits) override;
  void SetCursor(CursorShape shape) override;
  void StartMove() override;
  void StartResize(WindowEdge edge) override;
  void Minimize() override;
  void ToggleMaximized() override;
  void SetFullscreen(bool fullscreen) override;
  void SetMaximized(bool maximized) override;
  void Activate(std::string token) override;
  void ShowMenu(Point position) override;
  bool Reposition(const Rect& anchor) override;
  void SetTextInput(TextInputClient* client) override;
  void TextInputChanged(TextChangeCause cause) override;
  void SetAccessibleSource(AccessibleSource* source) override;
  void AccessibleChanged() override;
  void SetClipboard(ClipboardKind kind, std::string text) override;
  void RequestPaste(ClipboardKind kind) override;
  void DetachDelegate() override;
  std::move_only_function<void()> PrepareCommit() override;

 private:
  // A state of the toplevel that the app asks for and the compositor decides on.
  struct AskedState {
    WaylandWindow* window;
    uint32_t state;       // Of xdg_toplevel.state.
    uint32_t capability;  // Of xdg_toplevel.wm_capabilities.
    void (WindowDelegate::*tell)(bool);
    Proxy<wl_callback> sync{};  // Of `Sync`. Null once it was called.
  };

  WaylandWindow(const WindowGlobals& globals, LogicalSize size, WindowDelegate* delegate);

  static void HandleSurfaceConfigure(void* data, xdg_surface* surface, uint32_t serial);
  static void HandleToplevelConfigure(void* data, xdg_toplevel* toplevel, int32_t width,
                                      int32_t height, wl_array* states);
  static void HandleConfigureBounds(void* /*data*/, xdg_toplevel* /*toplevel*/, int32_t /*width*/,
                                    int32_t /*height*/) {}
  static void HandleCapabilities(void* data, xdg_toplevel* toplevel, wl_array* capabilities);
  static void HandleDecorationMode(void* data, zxdg_toplevel_decoration_v1* decoration,
                                   uint32_t mode);
  static void HandleClose(void* data, xdg_toplevel* toplevel);
  static void HandlePopupConfigure(void* data, xdg_popup* popup, int32_t x, int32_t y,
                                   int32_t width, int32_t height);
  static void HandlePopupDone(void* data, xdg_popup* popup);
  static void HandlePreferredScale(void* data, wp_fractional_scale_v1* object, uint32_t scale);
  static void HandleRequestSync(void* data, wl_callback* callback, uint32_t serial);
  static void HandleShownSync(void* data, wl_callback* callback, uint32_t serial);
  static void HandleFrameDone(void* data, wl_callback* callback, uint32_t time);

  // What both kinds of window have, then the role of one of them, then `Commit`.
  bool InitSurface(const WindowGlobals& globals);
  bool InitToplevel(const WindowGlobals& globals, const PlatformWindowOptions& options);
  bool InitPopup(const WindowGlobals& globals, const WaylandWindow& parent,
                 const PopupOptions& options);
  // For a popup: says where to put it next to `anchor`, a part of the parent. Null without memory.
  Proxy<xdg_positioner> MakePositioner(const Rect& anchor) const;
  void Commit();
  WindowMetrics metrics() const;
  // Takes over what the events before an xdg_surface.configure said.
  void ApplyConfigure();
  // What `pending_states_` and the other pending values make of a toplevel.
  WindowFrameState ToplevelFrame() const;
  // How much of the height is the title bar that the app draws.
  int32_t bar_height() const { return frame_.title_bar ? title_bar_height_ : 0; }
  // The least size of the surface to ask of the compositor, and the largest if that is `fixed_`. 0
  // for no limit.
  LogicalSize MinSize() const;
  void TakeLimits(const WindowLimits& limits);
  // Whether the size of the toplevel is its own choice, as of the latest configure.
  bool ChoosesSize() const;
  // Makes the size no smaller than MinSize, or the same if it is fixed, and remembers it as the
  // floating one.
  void FitToLimits();
  // Returns the serial of the latest button press for a request that takes over the pointer, which
  // ends a row of clicks. 0 if no request can be made.
  uint32_t TakeButtonPress();
  // Tells the delegate whether the latest configure has the window in this state, unless that may
  // be from before the answer to a request.
  void Tell(const AskedState& asked);
  // Goes right before a request for the state: a compositor may answer that at once or later, but
  // in either case after this. The answer to an earlier request does not matter any more.
  void ExpectAnswer(AskedState& asked);
  // Has `listener` called once all that the compositor has sent until it hears of this is here.
  // Until then nothing is an answer to a request for the state. Replaces the one before.
  void Sync(AskedState& asked, const wl_callback_listener& listener);
  // Runs on the render thread.
  void ApplySurfaceState(uint32_t serial, LogicalSize size, LogicalSize min_size);

  wl_display* const display_;
  WaylandSeat* const seat_;                    // UI thread only.
  WaylandClipboard* const clipboard_;          // UI thread only.
  std::string title_;                          // As the compositor was told. Empty for a popup.
  AtspiBridge* const accessibility_;           // UI thread only.
  ConfigureGate* const gate_;                  // UI thread only.
  const WaylandActivation* const activation_;  // UI thread only.
  // Set while the window is made and constant afterwards, so both threads may use them. A window
  // has a toplevel or a popup. The protocols require destruction from the last to the first.
  Proxy<wl_surface> surface_;
  Proxy<xdg_surface> xdg_surface_;
  Proxy<xdg_toplevel> toplevel_;
  Proxy<xdg_popup> popup_;
  Proxy<zxdg_toplevel_decoration_v1> decoration_;
  Proxy<wp_viewport> viewport_;
  Proxy<wp_fractional_scale_v1> fractional_scale_;
  bool fixed_ = false;  // As `WindowLimits` says it.
  // Of a popup, for MakePositioner. The parent outlives it.
  const WaylandWindow* parent_ = nullptr;
  xdg_wm_base* wm_base_ = nullptr;
  LogicalSize wanted_size_{};  // What it asked for, which the compositor may not give.

  // UI thread only.
  WindowDelegate* delegate_;  // Null once detached.
  LogicalSize size_;          // Of the surface.
  // Of the content, as it was last while neither maximized, fullscreen nor tiled.
  LogicalSize floating_size_;
  Size min_size_{};  // Of the content, as `WindowLimits` says it.
  int32_t title_bar_height_ = 0;
  int32_t title_bar_min_width_ = 0;
  WindowFrameState frame_{};  // As of the latest configure.
  uint32_t states_ = 0;       // Likewise, see `pending_states_`.
  // What waits for the next xdg_surface.configure. The sets have the bit of each value of
  // xdg_toplevel.state and of xdg_toplevel.wm_capabilities; all are capable until told.
  uint32_t pending_states_ = 0;
  uint32_t pending_capabilities_ = ~uint32_t{0};
  bool pending_server_side_ = false;  // The compositor draws the title bar.
  CursorShape cursor_ = CursorShape::kDefault;
  TextInputClient* text_input_ = nullptr;
  uint32_t scale_ = kScaleDenominator;
  AskedState fullscreen_{.window = this,
                         .state = XDG_TOPLEVEL_STATE_FULLSCREEN,
                         .capability = XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN,
                         .tell = &WindowDelegate::OnFullscreen};
  AskedState maximized_{.window = this,
                        .state = XDG_TOPLEVEL_STATE_MAXIMIZED,
                        .capability = XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE,
                        .tell = &WindowDelegate::OnMaximized};
  bool shown_ = false;                             // The first frame was.
  std::unique_ptr<ActivationRequest> activating_;  // The latest one of `Activate`, or null.
  bool dismissed_ = false;                         // The compositor has closed the popup.
  int32_t pending_width_ = 0;  // From the role's configure; 0 leaves the choice to the window.
  int32_t pending_height_ = 0;
  std::optional<uint32_t> serial_;  // Of the newest xdg_surface.configure; empty before the first.
  bool configured_ = false;         // The delegate has had `OnConfigure`.

  // Render thread only. Frames may be dropped before they are presented, so every closure carries
  // the newest serial and the one that runs first acks it.
  std::optional<uint32_t> acked_serial_;
  LogicalSize sent_min_size_{};  // Set by the UI thread for the first commit.

  std::mutex frame_mutex_;
  std::vector<Proxy<wl_callback>> frame_callbacks_;  // Guarded by `frame_mutex_`.
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_WAYLAND_WINDOW_HPP_
