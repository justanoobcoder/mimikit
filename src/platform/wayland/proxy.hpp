#ifndef MIMIKIT_PLATFORM_WAYLAND_PROXY_HPP_
#define MIMIKIT_PLATFORM_WAYLAND_PROXY_HPP_

#include <memory>

#include <wayland-client.h>

#include "cursor-shape-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "primary-selection-unstable-v1-client-protocol.h"
#include "text-input-unstable-v3-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-foreign-unstable-v2-client-protocol.h"
#include "xdg-shell-client-protocol.h"

namespace mimikit {

// Destroys each kind of Wayland object with its own function, which sends the destructor request
// where the protocol has one.
struct ProxyDeleter {
  void operator()(wl_display* object) const { wl_display_disconnect(object); }
  void operator()(wl_registry* object) const { wl_registry_destroy(object); }
  void operator()(wl_compositor* object) const { wl_compositor_destroy(object); }
  void operator()(wl_surface* object) const { wl_surface_destroy(object); }
  void operator()(wl_callback* object) const { wl_callback_destroy(object); }
  // The requests that release a seat and its devices are newer than the objects.
  void operator()(wl_seat* object) const {
    if (wl_seat_get_version(object) >= WL_SEAT_RELEASE_SINCE_VERSION) {
      wl_seat_release(object);
    } else {
      wl_seat_destroy(object);
    }
  }
  void operator()(wl_pointer* object) const {
    if (wl_pointer_get_version(object) >= WL_POINTER_RELEASE_SINCE_VERSION) {
      wl_pointer_release(object);
    } else {
      wl_pointer_destroy(object);
    }
  }
  void operator()(wl_keyboard* object) const {
    if (wl_keyboard_get_version(object) >= WL_KEYBOARD_RELEASE_SINCE_VERSION) {
      wl_keyboard_release(object);
    } else {
      wl_keyboard_destroy(object);
    }
  }
  void operator()(wl_data_device_manager* object) const { wl_data_device_manager_destroy(object); }
  void operator()(wl_data_device* object) const {
    if (wl_data_device_get_version(object) >= WL_DATA_DEVICE_RELEASE_SINCE_VERSION) {
      wl_data_device_release(object);
    } else {
      wl_data_device_destroy(object);
    }
  }
  void operator()(wl_data_source* object) const { wl_data_source_destroy(object); }
  void operator()(wl_data_offer* object) const { wl_data_offer_destroy(object); }
  void operator()(zwp_primary_selection_device_manager_v1* object) const {
    zwp_primary_selection_device_manager_v1_destroy(object);
  }
  void operator()(zwp_primary_selection_device_v1* object) const {
    zwp_primary_selection_device_v1_destroy(object);
  }
  void operator()(zwp_primary_selection_source_v1* object) const {
    zwp_primary_selection_source_v1_destroy(object);
  }
  void operator()(zwp_primary_selection_offer_v1* object) const {
    zwp_primary_selection_offer_v1_destroy(object);
  }
  void operator()(xdg_wm_base* object) const { xdg_wm_base_destroy(object); }
  void operator()(xdg_surface* object) const { xdg_surface_destroy(object); }
  void operator()(xdg_toplevel* object) const { xdg_toplevel_destroy(object); }
  void operator()(xdg_positioner* object) const { xdg_positioner_destroy(object); }
  void operator()(xdg_popup* object) const { xdg_popup_destroy(object); }
  void operator()(wp_viewporter* object) const { wp_viewporter_destroy(object); }
  void operator()(wp_viewport* object) const { wp_viewport_destroy(object); }
  void operator()(wp_fractional_scale_manager_v1* object) const {
    wp_fractional_scale_manager_v1_destroy(object);
  }
  void operator()(wp_fractional_scale_v1* object) const { wp_fractional_scale_v1_destroy(object); }
  void operator()(zxdg_decoration_manager_v1* object) const {
    zxdg_decoration_manager_v1_destroy(object);
  }
  void operator()(zxdg_toplevel_decoration_v1* object) const {
    zxdg_toplevel_decoration_v1_destroy(object);
  }
  void operator()(zxdg_exporter_v2* object) const { zxdg_exporter_v2_destroy(object); }
  void operator()(zxdg_exported_v2* object) const { zxdg_exported_v2_destroy(object); }
  void operator()(xdg_activation_v1* object) const { xdg_activation_v1_destroy(object); }
  void operator()(xdg_activation_token_v1* object) const {
    xdg_activation_token_v1_destroy(object);
  }
  void operator()(wp_cursor_shape_manager_v1* object) const {
    wp_cursor_shape_manager_v1_destroy(object);
  }
  void operator()(wp_cursor_shape_device_v1* object) const {
    wp_cursor_shape_device_v1_destroy(object);
  }
  void operator()(zwp_text_input_manager_v3* object) const {
    zwp_text_input_manager_v3_destroy(object);
  }
  void operator()(zwp_text_input_v3* object) const { zwp_text_input_v3_destroy(object); }
};

// Sole owner of a Wayland object.
template <class T>
using Proxy = std::unique_ptr<T, ProxyDeleter>;

}  // namespace mimikit

#endif  // MIMIKIT_PLATFORM_WAYLAND_PROXY_HPP_
