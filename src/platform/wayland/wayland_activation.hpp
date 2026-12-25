#ifndef MIMIKIT_PLATFORM_WAYLAND_WAYLAND_ACTIVATION_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_WAYLAND_ACTIVATION_HPP_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include <wayland-client.h>

#include "platform/wayland/proxy.hpp"

namespace mimikit {

class WaylandSeat;

// A token of xdg-activation that the compositor was asked for. Destroying this gives it up.
class ActivationRequest {
 public:
  using Done = std::function<void(const std::string& token)>;

  ActivationRequest(Proxy<xdg_activation_token_v1> token, Done done);
  ActivationRequest(const ActivationRequest&) = delete;
  ActivationRequest& operator=(const ActivationRequest&) = delete;
  ~ActivationRequest() = default;

 private:
  static void HandleDone(void* data, xdg_activation_token_v1* token, const char* text);

  Proxy<xdg_activation_token_v1> token_;
  Done done_;
};

// Brings windows to the front through xdg-activation: with a token that says what the user did for
// it, given to this app by another one or by the compositor. Without the global, nothing happens.
// Belongs to the UI thread.
class WaylandActivation {
 public:
  // `seat` is kept and must outlive this.
  explicit WaylandActivation(const WaylandSeat& seat) : seat_(seat) {}

  // Binds the xdg_activation_v1 global, unless one is bound already.
  void Bind(wl_registry* registry, uint32_t name);

  // Asks for a token for the latest input, which `done` gets in a later event, unless the result is
  // destroyed first. It must not be destroyed by `done`. Null if there are no tokens. The token may
  // be worthless, such as without the focus; nothing tells.
  std::unique_ptr<ActivationRequest> Request(ActivationRequest::Done done) const;

  void Activate(wl_surface* surface, const std::string& token) const;

 private:
  const WaylandSeat& seat_;
  Proxy<xdg_activation_v1> manager_;
};

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_WAYLAND_ACTIVATION_HPP_
