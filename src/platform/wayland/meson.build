mimikit_deps += [dependency('wayland-client'), dependency('xkbcommon')]

wayland_protocols_dir = dependency('wayland-protocols').get_variable('pkgdatadir')
wayland_scanner = find_program(
  dependency('wayland-scanner', native: true).get_variable('wayland_scanner'),
  native: true,
)
# The tests generate the server side of the same protocols.
wayland_protocol_xml = [
  wayland_protocols_dir / 'stable/xdg-shell/xdg-shell.xml',
  wayland_protocols_dir / 'stable/viewporter/viewporter.xml',
  wayland_protocols_dir / 'staging/fractional-scale/fractional-scale-v1.xml',
  wayland_protocols_dir / 'unstable/xdg-decoration/xdg-decoration-unstable-v1.xml',
  wayland_protocols_dir / 'unstable/xdg-foreign/xdg-foreign-unstable-v2.xml',
  wayland_protocols_dir / 'unstable/text-input/text-input-unstable-v3.xml',
  wayland_protocols_dir / 'unstable/primary-selection/primary-selection-unstable-v1.xml',
  wayland_protocols_dir / 'staging/xdg-activation/xdg-activation-v1.xml',
  wayland_protocols_dir / 'staging/cursor-shape/cursor-shape-v1.xml',
  # cursor-shape refers to its tools.
  wayland_protocols_dir / 'stable/tablet/tablet-v2.xml',
]
foreach xml : wayland_protocol_xml
  foreach output : [['client-header', '-client-protocol.h'], ['private-code', '-protocol.c']]
    mimikit_sources += custom_target(
      input: xml,
      output: '@BASENAME@' + output[1],
      command: [wayland_scanner, output[0], '@INPUT@', '@OUTPUT@'],
    )
  endforeach
endforeach

mimikit_sources += files(
  'scale.cpp',
  'task_queue.cpp',
  'text_input_state.cpp',
  'wayland_activation.cpp',
  'wayland_clipboard.cpp',
  'wayland_platform.cpp',
  'wayland_seat.cpp',
  'wayland_text_input.cpp',
  'wayland_window.cpp',
  'xkb_keyboard.cpp',
)
