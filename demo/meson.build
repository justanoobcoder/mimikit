foreach name : ['boxes', 'text']
  executable(name, name + '.cpp', 'demo.cpp', dependencies: [mimikit_dep, dependency('fontconfig')])
endforeach
# As apps outside of this repository: the public headers and the library only.
foreach name : ['compose', 'files', 'form', 'gallery', 'hello', 'inbox', 'mail_settings', 'preferences', 'settings', 'themes']
  executable(
    name,
    name + '.cpp',
    link_with: mimikit_lib,
    include_directories: include_directories('../include'),
  )
endforeach
