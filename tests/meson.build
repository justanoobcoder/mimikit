# Without exceptions doctest leaves out REQUIRE, unless told that it may end the process.
doctest_dep = declare_dependency(
  dependencies: dependency('doctest'),
  compile_args: '-DDOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS',
)

unit_tests = executable(
  'unit_tests',
  'geometry_test.cpp',
  'scale_test.cpp',
  'task_queue_test.cpp',
  'test_main.cpp',
  'window_test.cpp',
  dependencies: [mimikit_dep, doctest_dep],
)
test('unit', unit_tests)

test(
  'includes',
  find_program('python3'),
  args: [files('check_includes.py'), meson.project_source_root()],
)
