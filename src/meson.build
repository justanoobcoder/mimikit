mimikit_sources = files(
  'app/render_thread.cpp',
  'app/window.cpp',
  'core/geometry.cpp',
)
mimikit_deps = [dependency('threads')]

# Each adds to the two lists above.
subdir('platform/wayland')
subdir('renderer/vulkan')

mimikit_lib = shared_library(
  'mimikit',
  mimikit_sources,
  dependencies: mimikit_deps,
  include_directories: include_dirs,
  version: meson.project_version(),
  install: true,
)

mimikit_dep = declare_dependency(
  link_with: mimikit_lib,
  include_directories: include_dirs,
)
