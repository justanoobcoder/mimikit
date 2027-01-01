# Without exceptions doctest leaves out REQUIRE, unless told that it may end the process.
doctest_dep = declare_dependency(
  dependencies: dependency('doctest'),
  compile_args: '-DDOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS',
)

unit_tests = executable(
  'unit_tests',
  'accessibility_test.cpp',
  'animated_image_test.cpp',
  'animation_test.cpp',
  'app_test.cpp',
  'atspi_text_test.cpp',
  'atspi_tree_test.cpp',
  'box_test.cpp',
  'choice_grid_test.cpp',
  'clickable_test.cpp',
  'context_menu_test.cpp',
  'cursor_test.cpp',
  'dialog_adapters_test.cpp',
  'dialog_test.cpp',
  'document_layout_test.cpp',
  'draw_list_test.cpp',
  'drop_area_test.cpp',
  'fade_test.cpp',
  'focus_test.cpp',
  'font_face_test.cpp',
  'font_provider_test.cpp',
  'geometry_test.cpp',
  'gif_builder.cpp',
  'gif_test.cpp',
  'glyph_rasterizer_test.cpp',
  'held_button_test.cpp',
  'hiding_test.cpp',
  'image_test.cpp',
  'image_widget_test.cpp',
  'layout_test.cpp',
  'menu_button_test.cpp',
  'renderer_choice_test.cpp',
  'reorder_test.cpp',
  'rich_text_test.cpp',
  'scale_test.cpp',
  'link_test.cpp',
  'list_view_test.cpp',
  'loading_line_test.cpp',
  'popover_test.cpp',
  'progress_bar_test.cpp',
  'scroll_test.cpp',
  'scrollbar_test.cpp',
  'segmented_test.cpp',
  'select_test.cpp',
  'selectable_text_test.cpp',
  'selection_area_test.cpp',
  'shaper_test.cpp',
  'shelf_packer_test.cpp',
  'signal_test.cpp',
  'shortcut_field_test.cpp',
  'shortcut_test.cpp',
  'side_panel_test.cpp',
  'slider_test.cpp',
  'split_test.cpp',
  'stack_test.cpp',
  'structure_test.cpp',
  'svg_document_test.cpp',
  'svg_path_test.cpp',
  'svg_raster_test.cpp',
  'svg_renderer_test.cpp',
  'swipeable_test.cpp',
  'task_queue_test.cpp',
  'test_fonts.cpp',
  'test_main.cpp',
  'text_area_test.cpp',
  'text_editor_test.cpp',
  'text_field_test.cpp',
  'text_input_state_test.cpp',
  'text_layout_test.cpp',
  'theme_test.cpp',
  'title_bar_test.cpp',
  'toaster_test.cpp',
  'toggle_test.cpp',
  'tooltip_test.cpp',
  'type_ahead_test.cpp',
  'table_test.cpp',
  'unicode_test.cpp',
  'video_widget_test.cpp',
  'wrap_test.cpp',
  'webp_builder.cpp',
  'window_test.cpp',
  dependencies: [
    mimikit_dep,
    doctest_dep,
    dependency('fontconfig'),
    # To make a font that lacks some characters.
    dependency('harfbuzz-subset'),
    # The tests encode the images that they decode.
    dependency('libpng'),
    dependency('libturbojpeg'),
    dependency('libwebp'),
    dependency('libwebpmux'),
    dependency('threads'),
  ],
)
# The sanitizers make it several times slower.
# The sanitizers make it several times slower.
test('unit', unit_tests, timeout: 600)

testing_tests = executable(
  'testing_tests',
  'test_main.cpp',
  'testing_test.cpp',
  # As the tests of an app.
  link_with: [mimikit_lib, mimikit_testing_lib],
  include_directories: include_directories('../include'),
  dependencies: [doctest_dep, dependency('threads')],
)
test('testing', testing_tests, timeout: 60)

# An example for the tests of an app.
inbox_tests = executable(
  'inbox_tests',
  '../demo/inbox/inbox.cpp',
  'inbox_test.cpp',
  'test_main.cpp',
  link_with: [mimikit_lib, mimikit_testing_lib],
  include_directories: include_directories('../demo/inbox', '../include'),
  dependencies: doctest_dep,
)
test('inbox', inbox_tests)

# An example for the tests of an app whose logic is apart from its widgets.
todo_tests = executable(
  'todo_tests',
  '../demo/todo/todo_model.cpp',
  '../demo/todo/todo_view.cpp',
  'test_main.cpp',
  'todo_test.cpp',
  link_with: [mimikit_lib, mimikit_testing_lib],
  include_directories: include_directories('../demo/todo', '../include'),
  dependencies: doctest_dep,
)
test('todo', todo_tests)

# The fake compositor's side of the protocols.
wayland_server_sources = []
foreach xml : wayland_protocol_xml
  foreach output : [['server-header', '-server-protocol.h'], ['private-code', '-protocol.c']]
    wayland_server_sources += custom_target(
      input: xml,
      output: '@BASENAME@' + output[1],
      command: [wayland_scanner, output[0], '@INPUT@', '@OUTPUT@'],
    )
  endforeach
endforeach

wayland_tests = executable(
  'wayland_tests',
  'accessibility_status_test.cpp',
  'atspi_bridge_test.cpp',
  'color_scheme_test.cpp',
  'fake_compositor.cpp',
  'file_dialog_test.cpp',
  'test_main.cpp',
  'wayland_platform_test.cpp',
  wayland_server_sources,
  dependencies: [
    mimikit_dep,
    doctest_dep,
    dependency('wayland-client'),
    dependency('wayland-server'),
    # The fake portal.
    dependency('libsystemd'),
  ],
  # The fake compositor leaves out the handlers of requests the client never sends.
  cpp_args: '-Wno-missing-field-initializers',
)
test('wayland', wayland_tests, timeout: 60)

test(
  'includes',
  find_program('python3'),
  args: [files('check_includes.py'), meson.project_source_root()],
)

renderer_internal_tests = executable(
  'renderer_internal_tests',
  'opengl_renderer_test.cpp',
  'test_fonts.cpp',
  'test_main.cpp',
  'vulkan_renderer_test.cpp',
  # Some tests drive the renderer's parts by hand.
  dependencies: [
    mimikit_dep,
    doctest_dep,
    dependency('fontconfig'),
    dependency('egl'),
    dependency('glesv2'),
    dependency('vulkan'),
  ],
  # As for the library, whose headers it includes.
  cpp_args: '-Wno-missing-field-initializers',
)
renderer_tests = executable(
  'renderer_tests',
  'golden_test.cpp',
  'renderer_test.cpp',
  'test_fonts.cpp',
  'test_main.cpp',
  dependencies: [mimikit_dep, doctest_dep, dependency('fontconfig')],
)
renderer_test_env = {
  'MIMIKIT_GOLDEN_DIR': meson.current_source_dir() / 'golden',
  # Unloading the driver loses its global pointers, which LeakSanitizer then reports as leaks. The
  # loader reads this when the process starts, so the test cannot set it.
  'VK_LOADER_DISABLE_DYNAMIC_LIBRARY_UNLOADING': '1',
  'TSAN_OPTIONS': 'suppressions=' + meson.current_source_dir() / 'tsan.supp',
}
test('renderer_internals', renderer_internal_tests, env: renderer_test_env)
foreach renderer : ['vulkan', 'opengl']
  test(
    renderer + '_renderer',
    renderer_tests,
    env: renderer_test_env + {'MIMIKIT_TEST_RENDERER': renderer},
  )
endforeach
