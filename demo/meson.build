foreach name : ['boxes', 'text']
  executable(name, name + '.cpp', 'demo.cpp', dependencies: [mimikit_dep, dependency('fontconfig')])
endforeach
# As apps outside of this repository: the public headers and the library only.
foreach name : ['compose', 'files', 'form', 'gallery', 'hello', 'mail_settings', 'player', 'preferences', 'settings', 'themes', 'video']
  executable(
    name,
    name + '.cpp',
    link_with: mimikit_lib,
    include_directories: include_directories('../include'),
  )
endforeach
executable(
  'inbox',
  'inbox.cpp',
  'inbox_main.cpp',
  link_with: mimikit_lib,
  include_directories: include_directories('../include'),
)
executable(
  'todo',
  'todo_main.cpp',
  'todo_model.cpp',
  'todo_view.cpp',
  link_with: mimikit_lib,
  include_directories: include_directories('../include'),
)
