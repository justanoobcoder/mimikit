#version 450
#extension GL_GOOGLE_include_directive : require

#include "clip.glsl"

// Premultiplied. A mask reads as (c, c, c, c), so that the tint is its color; for a color image the
// tint is (a, a, a, a), which only fades it.
layout(set = 0, binding = 0) uniform sampler2D picture;

layout(location = 0) in vec2 in_uv;
layout(location = 1) flat in vec4 in_tint;
layout(location = 2) in vec2 in_position;  // relative to the center of the clip
layout(location = 3) flat in vec2 in_half_size;
layout(location = 4) flat in float in_radius;  // 0 without a clip

layout(location = 0) out vec4 out_color;

void main() {
  out_color = texture(picture, in_uv) * in_tint * ClipCoverage();
  if (in_radius > 0.0) {
    float edge = RoundedBox(in_position, in_half_size, vec4(in_radius));
    out_color *= clamp(0.5 - edge, 0.0, 1.0);
  }
}
