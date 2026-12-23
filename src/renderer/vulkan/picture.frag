#version 450

// Premultiplied. A mask reads as (c, c, c, c), so that the tint is its color; for a color image the
// tint is (a, a, a, a), which only fades it.
layout(set = 0, binding = 0) uniform sampler2D picture;

layout(location = 0) in vec2 in_uv;
layout(location = 1) flat in vec4 in_tint;
layout(location = 2) in vec2 in_position;  // relative to the center of the clip
layout(location = 3) flat in vec2 in_half_size;
layout(location = 4) flat in float in_radius;  // 0 without a clip

layout(location = 0) out vec4 out_color;

// As in rect.frag.
float RoundedBox(vec2 position, vec2 half_size, float radius) {
  vec2 q = abs(position) - half_size + radius;
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

void main() {
  out_color = texture(picture, in_uv) * in_tint;
  if (in_radius > 0.0) {
    out_color *= clamp(0.5 - RoundedBox(in_position, in_half_size, in_radius), 0.0, 1.0);
  }
}
