project(
  'mimikit',
  'c',
  'cpp',
  version: '0.1.0',
  license: 'MIT',
  meson_version: '>=1.3',
  default_options: [
    'cpp_std=c++23',
    'cpp_eh=none',
    'cpp_rtti=false',
    'warning_level=3',
  ],
)

# Vulkan and other C structs are filled with designated initializers, which zero the rest on purpose.
add_project_arguments('-Wno-missing-field-initializers', language: 'cpp')

include_dirs = include_directories('include', 'src')

subdir('src')
subdir('tests')

install_subdir('include/mimikit', install_dir: get_option('includedir'))
import('pkgconfig').generate(
  mimikit_lib,
  description: 'GUI library for native desktop apps',
)
