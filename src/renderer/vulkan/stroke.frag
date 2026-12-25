#version 450
#extension GL_GOOGLE_include_directive : require

#include "clip.glsl"

layout(location = 0) in vec2 in_position;
layout(location = 1) flat in float in_half_length;
layout(location = 2) flat in float in_radius;
layout(location = 3) flat in vec4 in_color;

layout(location = 0) out vec4 out_color;

void main() {
  // Signed distance to the outline of the capsule around the line, negative inside.
  vec2 beyond = vec2(max(abs(in_position.x) - in_half_length, 0.0), in_position.y);
  float distance_to_edge = length(beyond) - in_radius;
  // A line thinner than a pixel covers no more of it than its own width.
  out_color = in_color * clamp(0.5 - distance_to_edge, 0.0, min(2.0 * in_radius, 1.0));
  out_color *= ClipCoverage();
}
