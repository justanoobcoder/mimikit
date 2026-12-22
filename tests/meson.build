doctest_dep = dependency('doctest')

unit_tests = executable(
  'unit_tests',
  'geometry_test.cpp',
  'test_main.cpp',
  dependencies: [mimikit_dep, doctest_dep],
)
test('unit', unit_tests)

test(
  'includes',
  find_program('python3'),
  args: [files('check_includes.py'), meson.project_source_root()],
)
