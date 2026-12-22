foreach name : ['boxes', 'text']
  executable(name, name + '.cpp', 'demo.cpp', dependencies: [mimikit_dep, dependency('fontconfig')])
endforeach
# As an app outside of this repository: the public headers and the library only.
executable(
  'hello',
  'hello.cpp',
  link_with: mimikit_lib,
  include_directories: include_directories('../include'),
)
