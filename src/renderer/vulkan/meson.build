glslang = find_program('glslang')

# Each shader becomes a list of SPIR-V words that pipeline.cpp includes into an array.
foreach shader : ['rect.vert', 'rect.frag', 'stroke.vert', 'stroke.frag', 'glyph.vert', 'glyph.frag',
    'picture.vert', 'picture.frag']
  mimikit_sources += custom_target(
    shader + '.inc',
    input: shader,
    depend_files: 'clip.glsl',
    output: shader + '.inc',
    command: [glslang, '--quiet', '-V', '--target-env', 'vulkan1.3', '-x', '-o', '@OUTPUT@', '@INPUT@'],
  )
endforeach

# VulkanMemoryAllocator is header-only and ships no pkg-config file.
meson.get_compiler('cpp').has_header('vk_mem_alloc.h', required: true)

mimikit_sources += files(
  'check.cpp',
  'device.cpp',
  'frame_slot.cpp',
  'instance.cpp',
  'memory.cpp',
  'offscreen.cpp',
  'pipeline.cpp',
  'swapchain.cpp',
  'swapchain_target.cpp',
  'texture_cache.cpp',
  'vma.cpp',
  'vulkan_atlas.cpp',
  'vulkan_renderer.cpp',
)
mimikit_deps += dependency('vulkan')
