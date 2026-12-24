# Changelog

## Unreleased

### Breaking

- A selected `Button` and the selected rows of a `ListView`, a `Select` and a menu have the accent color, and text without
  a color of its own changes along. In such a row, give the text on a `Box` with a `Color` a `Color` too.
  `RowStyle::kSidebar` stays pale

### Added

- OpenGL ES 3.0 as a second renderer and the new default. Vulkan is used where OpenGL does not run on the GPU, and
  `AppOptions::renderer` or the environment variable `MIMIKIT_RENDERER` (`vulkan` or `opengl`) chooses one. Building
  mimikit now needs `egl`, `glesv2` and `wayland-egl`
- `ListView` highlights the row under the pointer, if the user can select it
- mimikit draws a title bar where the compositor does not, such as on GNOME, and `AppOptions::title_bar` names its
  buttons

### Fixed

- A window stayed large after being maximized or fullscreen, if the compositor left the size to it
- The fill of a selected row showed between the actions of a `Swipeable` in it

### Improved

- Placeholders, labels on the accent color, and secondary text on a selected row are easier to read
- The frames of fields, checkboxes and switches, and the scrollbars, stand out more
- The indicator of a scrollbar is easier to grab: 24 pixels wide for the pointer. A `TextArea` keeps its text beside it

## 0.1.0

First release.
