# Known issues

What is missing or imperfect on purpose, with the reason. Remove an entry when it is fixed.

## Wayland

- **No title bar without server-side decorations** (GNOME). mimikit only asks for server-side decorations; Umbriel
  draws them.
- **Scale is 1 without fractional-scale-v1 and viewporter.** Integer `wl_output` scales are not read. The compositor then
  scales the window up, which is blurry.
- **Unmaximizing keeps the maximized size** if the compositor leaves the size to the window. Most compositors, Umbriel
  included, send the size to restore.

## Vulkan

- **The GPU is chosen before the window exists**, so `CreateTarget` can fail on a machine where the first choice cannot
  present to the compositor, even if another GPU could.
- **A lost device is not recovered.** The window reports an error.
- **Out-of-date and suboptimal swapchains are handled but not tested**, because nothing in the tests can cause them.

## Tests

- The window target has no automated test. `demo/boxes --validate` checks it by hand: resize it, hide it, and change the
  scale.
- LeakSanitizer and ThreadSanitizer do not see inside lavapipe; `tests/meson.build` and `tests/tsan.supp` explain what is
  left out.
