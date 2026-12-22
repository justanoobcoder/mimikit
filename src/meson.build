mimikit_sources = files(
  'core/geometry.cpp',
)
mimikit_deps = []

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
