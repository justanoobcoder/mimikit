#version 450

// One quad per glyph, all in physical pixels. The quad has the size of the glyph's bitmap, so each
// fragment reads exactly one texel.

layout(push_constant) uniform Constants {
  vec2 viewport;
}
constants;

layout(location = 0) in vec2 in_position;  // top left
layout(location = 1) in vec2 in_size;
layout(location = 2) in vec2 in_texel;  // top left in the atlas
layout(location = 3) in vec4 in_tint;

layout(location = 0) out vec2 out_texel;
layout(location = 1) flat out vec4 out_tint;

void main() {
  // The corners of a triangle strip: (0,0), (1,0), (0,1), (1,1).
  vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
  out_texel = in_texel + corner * in_size;
  out_tint = in_tint;
  vec2 pixel = in_position + corner * in_size;
  gl_Position = vec4(pixel / constants.viewport * 2.0 - 1.0, 0.0, 1.0);
}
