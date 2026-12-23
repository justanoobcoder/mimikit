#version 450

// One quad per picture, all in physical pixels. The texture is stretched over it.

layout(push_constant) uniform Constants {
  vec2 viewport;
}
constants;

layout(location = 0) in vec2 in_position;  // top left
layout(location = 1) in vec2 in_size;
layout(location = 2) in vec4 in_tint;
layout(location = 3) in vec4 in_clip;  // x, y, width, height
layout(location = 4) in float in_radius;

layout(location = 0) out vec2 out_uv;
layout(location = 1) flat out vec4 out_tint;
layout(location = 2) out vec2 out_position;  // relative to the center of the clip
layout(location = 3) flat out vec2 out_half_size;
layout(location = 4) flat out float out_radius;

void main() {
  // The corners of a triangle strip: (0,0), (1,0), (0,1), (1,1).
  vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
  out_uv = corner;
  out_tint = in_tint;
  vec2 pixel = in_position + corner * in_size;
  out_half_size = in_clip.zw * 0.5;
  out_position = pixel - in_clip.xy - out_half_size;
  out_radius = in_radius;
  gl_Position = vec4(pixel / constants.viewport * 2.0 - 1.0, 0.0, 1.0);
}
