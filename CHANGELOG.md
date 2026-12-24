# Changelog

## Unreleased

### Added

- OpenGL ES 3.0 as a second renderer, used where Vulkan does not run on the GPU. `AppOptions::renderer` or the
  environment variable `MIMIKIT_RENDERER` (`vulkan` or `opengl`) chooses one. Building mimikit now
  needs `egl`, `glesv2` and `wayland-egl`

## 0.1.0

First release.
