#version 450

layout(location = 0) in vec2 in_position;
layout(location = 1) flat in vec2 in_half_size;
layout(location = 2) flat in vec4 in_fill;
layout(location = 3) flat in vec4 in_border;
layout(location = 4) flat in vec4 in_radii;  // top left, top right, bottom right, bottom left
layout(location = 5) flat in vec4 in_fill_end;  // at the bottom or the right
layout(location = 6) flat in float in_border_width;
layout(location = 7) flat in float in_fill_across;  // 1 to the right, 0 down
layout(location = 8) flat in float in_blur;  // 0 for a sharp edge

layout(location = 0) out vec4 out_color;

// Signed distance to the outline of a box with round corners, negative inside. Each quarter of the
// box only knows its own corner; no radius reaches past the quarter, so they agree where they meet.
float RoundedBox(vec2 position, vec2 half_size, vec4 radii) {
  vec2 side = position.x < 0.0 ? radii.xw : radii.yz;
  float radius = position.y < 0.0 ? side.x : side.y;
  vec2 q = abs(position) - half_size + radius;
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

void main() {
  float outer = RoundedBox(in_position, in_half_size, in_radii);
  if (in_blur > 0.0) {
    out_color = in_fill * smoothstep(-in_blur, in_blur, -outer);
    return;
  }
  // The inner outline of the border runs border_width further in.
  float inner = outer + in_border_width;
  // A box thinner than a pixel covers no more of it than its own width.
  float widest = min(2.0 * min(in_half_size.x, in_half_size.y), 1.0);
  float outer_coverage = clamp(0.5 - outer, 0.0, widest);
  float inner_coverage = min(clamp(0.5 - inner, 0.0, 1.0), outer_coverage);
  vec2 part = clamp(in_position / (2.0 * in_half_size) + 0.5, 0.0, 1.0);
  float way = in_fill_across > 0.5 ? part.x : part.y;
  // Not mix(), so that two equal colors give exactly that color.
  vec4 fill = in_fill + (in_fill_end - in_fill) * way;
  vec4 border_over_fill = in_border + fill * (1.0 - in_border.a);
  out_color = fill * inner_coverage + border_over_fill * (outer_coverage - inner_coverage);
}
