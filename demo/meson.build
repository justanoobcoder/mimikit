# Each demo has a directory of its own. The programs are all in build/demo.

# The internals of the library, without widgets.
foreach name : ['boxes', 'text']
  executable(
    name,
    name / 'main.cpp',
    'common/demo.cpp',
    include_directories: include_directories('common'),
    dependencies: [mimikit_dep, dependency('fontconfig')],
  )
endforeach

# As apps outside of this repository: the public headers and the library only.
demos = {
  'background': ['main.cpp'],
  'buttons': ['main.cpp'],
  'choices': ['main.cpp'],
  'compose': ['main.cpp'],
  'dialog': ['main.cpp'],
  'fade': ['main.cpp'],
  'file_dialogs': ['main.cpp'],
  'files': ['main.cpp'],
  'form': ['main.cpp'],
  'gallery': ['main.cpp'],
  'hello': ['main.cpp'],
  'images': ['main.cpp'],
  'inbox': ['inbox.cpp', 'main.cpp'],
  'layout': ['main.cpp'],
  'list': ['main.cpp'],
  'mail_settings': ['main.cpp'],
  'menus': ['main.cpp'],
  'panels': ['main.cpp'],
  'player': ['main.cpp'],
  'popover': ['main.cpp'],
  'preferences': ['main.cpp'],
  'reorder': ['main.cpp'],
  'rich_text': ['main.cpp'],
  'settings': ['main.cpp'],
  'shortcuts': ['main.cpp'],
  'sliders': ['main.cpp'],
  'suggestions': ['main.cpp'],
  'swipe': ['main.cpp'],
  'text_fields': ['main.cpp'],
  'themes': ['main.cpp'],
  'todo': ['main.cpp', 'todo_model.cpp', 'todo_view.cpp'],
  'video': ['main.cpp'],
  'windows': ['main.cpp'],
}
foreach name, sources : demos
  paths = []
  foreach source : sources
    paths += name / source
  endforeach
  executable(
    name,
    paths,
    link_with: mimikit_lib,
    include_directories: include_directories('../include'),
  )
endforeach
