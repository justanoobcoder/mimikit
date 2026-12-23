#version 450

// One quad per rectangle, all in physical pixels.

layout(push_constant) uniform Constants {
  vec2 viewport;
}
constants;

layout(location = 0) in vec4 in_rect;  // x, y, width, height
layout(location = 1) in vec4 in_fill;  // premultiplied
layout(location = 2) in vec4 in_border;  // premultiplied
layout(location = 3) in vec4 in_radii;  // top left, top right, bottom right, bottom left
layout(location = 4) in vec4 in_fill_end;  // premultiplied
layout(location = 5) in float in_border_width;
layout(location = 6) in float in_fill_across;
layout(location = 7) in float in_blur;

layout(location = 0) out vec2 out_position;  // relative to the center of the rectangle
layout(location = 1) flat out vec2 out_half_size;
layout(location = 2) flat out vec4 out_fill;
layout(location = 3) flat out vec4 out_border;
layout(location = 4) flat out vec4 out_radii;
layout(location = 5) flat out vec4 out_fill_end;
layout(location = 6) flat out float out_border_width;
layout(location = 7) flat out float out_fill_across;
layout(location = 8) flat out float out_blur;

void main() {
  // The corners of a triangle strip: (0,0), (1,0), (0,1), (1,1).
  vec2 corner = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);
  out_half_size = in_rect.zw * 0.5;
  // Antialiasing covers half a pixel outside the edge, so the quad is a pixel larger.
  out_position = (corner * 2.0 - 1.0) * (out_half_size + in_blur + 1.0);
  out_fill = in_fill;
  out_border = in_border;
  out_radii = in_radii;
  out_border_width = in_border_width;
  out_fill_end = in_fill_end;
  out_fill_across = in_fill_across;
  out_blur = in_blur;
  vec2 pixel = in_rect.xy + out_half_size + out_position;
  gl_Position = vec4(pixel / constants.viewport * 2.0 - 1.0, 0.0, 1.0);
}
