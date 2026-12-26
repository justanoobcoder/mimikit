#include "platform/wayland/wayland_activation.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include <wayland-client.h>

#include "platform/wayland/proxy.hpp"
#include "platform/wayland/wayland_seat.hpp"
#include "platform/wayland/wayland_window.hpp"

namespace mimikit {
namespace {

// In bytes. A compositor may close the connection over a message of more than 4096.
constexpr size_t kMaxToken = 4000;

}  // namespace

ActivationRequest::ActivationRequest(Proxy<xdg_activation_token_v1> token, Done done)
    : token_(std::move(token)), done_(std::move(done)) {
  static constexpr xdg_activation_token_v1_listener kListener = {.done = &HandleDone};
  xdg_activation_token_v1_add_listener(token_.get(), &kListener, this);
}

void ActivationRequest::HandleDone(void* data, xdg_activation_token_v1* /*token*/,
                                   const char* text) {
  static_cast<ActivationRequest*>(data)->done_(text);
}

void WaylandActivation::Bind(wl_registry* registry, uint32_t name) {
  if (!manager_) {
    manager_.reset(static_cast<xdg_activation_v1*>(
      wl_registry_bind(registry, name, &xdg_activation_v1_interface, 1)));
  }
}

std::unique_ptr<ActivationRequest> WaylandActivation::Request(ActivationRequest::Done done) const {
  Proxy<xdg_activation_token_v1> token(
    manager_ ? xdg_activation_v1_get_activation_token(manager_.get()) : nullptr);
  if (!token) {
    return nullptr;
  }
  // Compositors only believe a token of the window that has the focus.
  if (const WaylandWindow* window = seat_.focused()) {
    xdg_activation_token_v1_set_serial(token.get(), seat_.input_serial(), seat_.proxy());
    xdg_activation_token_v1_set_surface(token.get(),
                                        static_cast<wl_surface*>(window->native_surface().surface));
  }
  xdg_activation_token_v1_commit(token.get());
  return std::make_unique<ActivationRequest>(std::move(token), std::move(done));
}

void WaylandActivation::Activate(wl_surface* surface, const std::string& token) const {
  // The token may come from another program. No compositor made one that long.
  if (manager_ && token.size() <= kMaxToken) {
    xdg_activation_v1_activate(manager_.get(), token.c_str(), surface);
  }
}

}  // namespace mimikit
