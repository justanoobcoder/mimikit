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
    'b_ndebug=if-release',
    'warning_level=3',
  ],
)

include_dirs = include_directories('include', 'src')

subdir('src')
subdir('demo')
subdir('tests')

install_subdir('include/mimikit', install_dir: get_option('includedir'))
import('pkgconfig').generate(
  mimikit_lib,
  description: 'GUI library for native desktop apps',
)
