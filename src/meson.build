mimikit_sources = files(
  'app/app.cpp',
  'app/app_core.cpp',
  'app/render_thread.cpp',
  'app/window.cpp',
  'app/worker_pool.cpp',
  'core/font_face.cpp',
  'core/geometry.cpp',
  'image/decoder.cpp',
  'image/image_state.cpp',
  'image/svg_decoder.cpp',
  'image/svg_guard.cpp',
  'platform/linux/fontconfig_provider.cpp',
  'platform/linux/portal_file_chooser.cpp',
  'platform/linux/portal_settings.cpp',
  'platform/linux/session_bus.cpp',
  'reactive/signal.cpp',
  'renderer/shelf_packer.cpp',
  'text/glyph_rasterizer.cpp',
  'text/shaper.cpp',
  'text/text_editor.cpp',
  'text/text_layout.cpp',
  'text/unicode.cpp',
  'ui/box.cpp',
  'ui/button.cpp',
  'ui/clickable.cpp',
  'ui/context_menu.cpp',
  'ui/dialog.cpp',
  'ui/display_text.cpp',
  'ui/element.cpp',
  'ui/flex.cpp',
  'ui/image.cpp',
  'ui/list_view.cpp',
  'ui/menu_button.cpp',
  'ui/painter.cpp',
  'ui/popup_panel.cpp',
  'ui/pressable.cpp',
  'ui/progress_bar.cpp',
  'ui/root.cpp',
  'ui/scroll.cpp',
  'ui/scrolling.cpp',
  'ui/select.cpp',
  'ui/shortcut_field.cpp',
  'ui/slider.cpp',
  'ui/text.cpp',
  'ui/text_field.cpp',
  'ui/theme.cpp',
  'ui/toggle.cpp',
  'ui/tooltip.cpp',
  'ui/type_ahead.cpp',
  'ui/widget.cpp',
)
mimikit_deps = [
  dependency('fontconfig'),
  dependency('freetype2'),
  dependency('fribidi'),
  dependency('harfbuzz'),
  dependency('libpng'),
  dependency('libsystemd'),  # Only for sd-bus.
  dependency('libturbojpeg'),
  dependency('libunibreak'),
  dependency('lunasvg'),
  dependency('threads'),
]

# Each adds to the two lists above.
subdir('platform/wayland')
subdir('renderer/vulkan')

mimikit_lib = shared_library(
  'mimikit',
  mimikit_sources,
  # Vulkan structs are filled with designated initializers, which zero the rest on purpose.
  cpp_args: '-Wno-missing-field-initializers',
  dependencies: mimikit_deps,
  include_directories: include_dirs,
  version: meson.project_version(),
  install: true,
)

mimikit_dep = declare_dependency(
  link_with: mimikit_lib,
  include_directories: include_dirs,
)
