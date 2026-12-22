#ifndef MIMIKIT_PLATFORM_WAYLAND_WAYLAND_PLATFORM_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_WAYLAND_PLATFORM_HPP_

#include <expected>
#include <memory>

#include "mimikit/error.hpp"
#include "platform/platform.hpp"

namespace mimikit {

// Connects to the compositor named by $WAYLAND_DISPLAY. Fails if there is none, or if it has no
// wl_compositor or xdg_wm_base. The platform's windows must be destroyed before it.
std::expected<std::unique_ptr<Platform>, Error> CreateWaylandPlatform();

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_WAYLAND_PLATFORM_HPP_
