# Changelog

## Unreleased

### Added

- OpenGL ES 3.0 as a second renderer and the new default. Vulkan is used where OpenGL does not run on the GPU, and
  `AppOptions::renderer` or the environment variable `MIMIKIT_RENDERER` (`vulkan` or `opengl`) chooses one. Building
  mimikit now needs `egl`, `glesv2` and `wayland-egl`
- `ListView` highlights the row under the pointer, if the user can select it

### Improved

- A selected `Button` and the selected rows of a `ListView`, a `Select` and a menu have the accent color, with readable
  text and icons on it. `RowStyle::kSidebar` stays pale
- Placeholders, labels on the accent color, and secondary text on a selected row are easier to read
- The frames of fields, checkboxes and switches, and the scrollbars, stand out more
- The indicator of a scrollbar is easier to grab: 24 pixels wide for the pointer. A `TextArea` keeps its text beside it

## 0.1.0

First release.
