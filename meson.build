project(
  'mimikit',
  'c',
  'cpp',
  version: '0.3.0',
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

# Only the dev shell has Doxygen: the library is built without it.
doxygen = find_program('doxygen', required: false)
if doxygen.found()
  run_target(
    'api-docs',
    command: [doxygen, files('docs/Doxyfile')],
    env: {
      'MIMIKIT_API_DOCS_DIR': meson.current_build_dir() / 'api-docs',
      'MIMIKIT_SOURCE_DIR': meson.current_source_dir(),
    },
  )
endif

install_subdir('include/mimikit', install_dir: get_option('includedir'))
import('pkgconfig').generate(
  mimikit_lib,
  description: 'GUI library for native desktop apps',
)
import('pkgconfig').generate(
  mimikit_testing_lib,
  name: 'mimikit-testing',
  description: 'Runs the windows of a mimikit app in its tests',
  requires: mimikit_lib,
)
