#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

#include "clip.glsl"

// Premultiplied. A coverage atlas reads as (c, c, c, c), so that the tint is the text's color; for
// color glyphs the tint is (a, a, a, a), which only fades them.
layout(set = 0, binding = 0) uniform texture2D atlas;

layout(location = 0) in vec2 in_texel;
layout(location = 1) flat in vec4 in_tint;

layout(location = 0) out vec4 out_color;

void main() {
  out_color = texelFetch(atlas, ivec2(in_texel), 0) * in_tint * ClipCoverage();
}
