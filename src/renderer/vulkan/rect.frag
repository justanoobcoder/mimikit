#version 450

layout(location = 0) in vec2 in_position;
layout(location = 1) flat in vec2 in_half_size;
layout(location = 2) flat in vec4 in_fill;
layout(location = 3) flat in vec4 in_border;
layout(location = 4) flat in vec2 in_shape;  // radius, border width

layout(location = 0) out vec4 out_color;

// Signed distance to the outline of a box with round corners, negative inside.
float RoundedBox(vec2 position, vec2 half_size, float radius) {
  vec2 q = abs(position) - half_size + radius;
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

void main() {
  float outer = RoundedBox(in_position, in_half_size, in_shape.x);
  // The inner outline of the border runs border_width further in.
  float inner = outer + in_shape.y;
  // A box thinner than a pixel covers no more of it than its own width.
  float widest = min(2.0 * min(in_half_size.x, in_half_size.y), 1.0);
  float outer_coverage = clamp(0.5 - outer, 0.0, widest);
  float inner_coverage = min(clamp(0.5 - inner, 0.0, 1.0), outer_coverage);
  vec4 border_over_fill = in_border + in_fill * (1.0 - in_border.a);
  out_color = in_fill * inner_coverage + border_over_fill * (outer_coverage - inner_coverage);
}
