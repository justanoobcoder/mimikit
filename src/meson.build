mimikit_sources = files(
  'core/geometry.cpp',
)

mimikit_lib = shared_library(
  'mimikit',
  mimikit_sources,
  include_directories: include_dirs,
  version: meson.project_version(),
  install: true,
)

mimikit_dep = declare_dependency(
  link_with: mimikit_lib,
  include_directories: include_dirs,
)
