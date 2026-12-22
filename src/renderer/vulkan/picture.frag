#version 450

// Premultiplied. A mask reads as (c, c, c, c), so that the tint is its color; for a color image the
// tint is (a, a, a, a), which only fades it.
layout(set = 0, binding = 0) uniform sampler2D picture;

layout(location = 0) in vec2 in_uv;
layout(location = 1) flat in vec4 in_tint;

layout(location = 0) out vec4 out_color;

void main() {
  out_color = texture(picture, in_uv) * in_tint;
}
