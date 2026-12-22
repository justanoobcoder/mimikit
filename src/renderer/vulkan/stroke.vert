#version 450

// One quad per stroke, turned along its line, all in physical pixels.

layout(push_constant) uniform Constants {
  vec2 viewport;
}
constants;

layout(location = 0) in vec4 in_ends;  // from x, y, to x, y
layout(location = 1) in vec4 in_color;  // premultiplied
layout(location = 2) in float in_radius;

layout(location = 0) out vec2 out_position;  // from the middle, x along the line
layout(location = 1) flat out float out_half_length;
layout(location = 2) flat out float out_radius;
layout(location = 3) flat out vec4 out_color;

void main() {
  // The corners of a triangle strip: (0,0), (1,0), (0,1), (1,1).
  vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
  vec2 line = in_ends.zw - in_ends.xy;
  float line_length = length(line);
  // A dot has no direction, so any one does.
  vec2 along = line_length > 0.0 ? line / line_length : vec2(1.0, 0.0);
  out_half_length = line_length * 0.5;
  // Antialiasing covers half a pixel outside the edge, so the quad is a pixel larger.
  out_position = (corner * 2.0 - 1.0) * (vec2(out_half_length, 0.0) + in_radius + 1.0);
  out_radius = in_radius;
  out_color = in_color;
  vec2 pixel = (in_ends.xy + in_ends.zw) * 0.5 + along * out_position.x +
               vec2(-along.y, along.x) * out_position.y;
  gl_Position = vec4(pixel / constants.viewport * 2.0 - 1.0, 0.0, 1.0);
}
