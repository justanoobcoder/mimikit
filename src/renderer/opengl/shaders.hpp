#ifndef MIMIKIT_RENDERER_OPENGL_SHADERS_HPP_
#define MIMIKIT_RENDERER_OPENGL_SHADERS_HPP_

// The shaders of src/renderer/vulkan/*.vert and *.frag in GLSL ES 3.00. They must give the same
// pixels, which the tests of both backends check, so change them together. The comments are there.

namespace mimikit {

// Goes before each vertex shader. `Place` puts a point in physical pixels, from the top left
// corner, on the screen. The rows of a window go up in OpenGL and those of an image that is read
// back go down, so `flip` is -1 for a window and 1 for an image.
inline constexpr const char* kVertexHeader = R"(#version 300 es
uniform vec2 viewport;
uniform float flip;

vec2 Corner() {
  return vec2(gl_VertexID & 1, gl_VertexID >> 1);
}

vec4 Place(vec2 pixel) {
  return vec4((pixel / viewport * 2.0 - 1.0) * vec2(1.0, flip), 0.0, 1.0);
}
)";

// Goes before each fragment shader. The rows of a window count from the bottom, see above.
inline constexpr const char* kFragmentHeader = R"(#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;

uniform vec2 viewport;
uniform float flip;
uniform vec4 clip_rect;
uniform vec4 clip_radii;

out vec4 out_color;

float RoundedBox(vec2 position, vec2 half_size, vec4 radii) {
  vec2 side = position.x < 0.0 ? radii.xw : radii.yz;
  float radius = position.y < 0.0 ? side.x : side.y;
  vec2 q = abs(position) - half_size + radius;
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

float ClipCoverage() {
  if (clip_radii == vec4(0.0)) {
    return 1.0;
  }
  float y = flip < 0.0 ? viewport.y - gl_FragCoord.y : gl_FragCoord.y;
  vec2 half_box = clip_rect.zw * 0.5;
  vec2 from_middle = vec2(gl_FragCoord.x, y) - clip_rect.xy - half_box;
  return clamp(0.5 - RoundedBox(from_middle, half_box, clip_radii), 0.0, 1.0);
}
)";

inline constexpr const char* kRectVertex = R"(
layout(location = 0) in vec4 in_rect;
layout(location = 1) in vec4 in_fill;
layout(location = 2) in vec4 in_border;
layout(location = 3) in vec4 in_radii;
layout(location = 4) in vec4 in_fill_end;
layout(location = 5) in float in_border_width;
layout(location = 6) in float in_fill_across;
layout(location = 7) in float in_blur;

out vec2 position;
flat out vec2 half_size;
flat out vec4 fill_start;
flat out vec4 border;
flat out vec4 radii;
flat out vec4 fill_end;
flat out float border_width;
flat out float fill_across;
flat out float blur;

void main() {
  half_size = in_rect.zw * 0.5;
  position = (Corner() * 2.0 - 1.0) * (half_size + in_blur + 1.0);
  fill_start = in_fill;
  border = in_border;
  radii = in_radii;
  fill_end = in_fill_end;
  border_width = in_border_width;
  fill_across = in_fill_across;
  blur = in_blur;
  gl_Position = Place(in_rect.xy + half_size + position);
}
)";

inline constexpr const char* kRectFragment = R"(
in vec2 position;
flat in vec2 half_size;
flat in vec4 fill_start;
flat in vec4 border;
flat in vec4 radii;
flat in vec4 fill_end;
flat in float border_width;
flat in float fill_across;
flat in float blur;

void main() {
  float outer = RoundedBox(position, half_size, radii);
  if (blur > 0.0) {
    out_color = fill_start * smoothstep(-blur, blur, -outer) * ClipCoverage();
    return;
  }
  float inner = outer + border_width;
  float widest = min(2.0 * min(half_size.x, half_size.y), 1.0);
  float outer_coverage = clamp(0.5 - outer, 0.0, widest);
  float inner_coverage = min(clamp(0.5 - inner, 0.0, 1.0), outer_coverage);
  vec2 part = clamp(position / (2.0 * half_size) + 0.5, 0.0, 1.0);
  float way = fill_across > 0.5 ? part.x : part.y;
  vec4 fill = fill_start + (fill_end - fill_start) * way;
  vec4 border_over_fill = border + fill * (1.0 - border.a);
  out_color = fill * inner_coverage + border_over_fill * (outer_coverage - inner_coverage);
  out_color *= ClipCoverage();
}
)";

inline constexpr const char* kStrokeVertex = R"(
layout(location = 0) in vec4 in_ends;
layout(location = 1) in vec4 in_color;
layout(location = 2) in float in_radius;

out vec2 position;
flat out float half_length;
flat out float radius;
flat out vec4 color;

void main() {
  vec2 line = in_ends.zw - in_ends.xy;
  float line_length = length(line);
  vec2 along = line_length > 0.0 ? line / line_length : vec2(1.0, 0.0);
  half_length = line_length * 0.5;
  position = (Corner() * 2.0 - 1.0) * (vec2(half_length, 0.0) + in_radius + 1.0);
  radius = in_radius;
  color = in_color;
  gl_Position = Place((in_ends.xy + in_ends.zw) * 0.5 + along * position.x +
                      vec2(-along.y, along.x) * position.y);
}
)";

inline constexpr const char* kStrokeFragment = R"(
in vec2 position;
flat in float half_length;
flat in float radius;
flat in vec4 color;

void main() {
  vec2 beyond = vec2(max(abs(position.x) - half_length, 0.0), position.y);
  float distance_to_edge = length(beyond) - radius;
  out_color = color * clamp(0.5 - distance_to_edge, 0.0, min(2.0 * radius, 1.0));
  out_color *= ClipCoverage();
}
)";

inline constexpr const char* kGlyphVertex = R"(
layout(location = 0) in vec2 in_position;
layout(location = 1) in vec2 in_size;
layout(location = 2) in vec2 in_texel;
layout(location = 3) in vec4 in_tint;

out vec2 texel;
flat out vec4 tint;

void main() {
  vec2 offset = Corner() * in_size;
  texel = in_texel + offset;
  tint = in_tint;
  gl_Position = Place(in_position + offset);
}
)";

inline constexpr const char* kGlyphFragment = R"(
uniform sampler2D image;

in vec2 texel;
flat in vec4 tint;

void main() {
  out_color = texelFetch(image, ivec2(texel), 0) * tint * ClipCoverage();
}
)";

inline constexpr const char* kPictureVertex = R"(
layout(location = 0) in vec2 in_position;
layout(location = 1) in vec2 in_size;
layout(location = 2) in vec4 in_tint;
layout(location = 3) in vec4 in_clip;
layout(location = 4) in float in_radius;

out vec2 uv;
flat out vec4 tint;
out vec2 position;
flat out vec2 half_size;
flat out float radius;

void main() {
  uv = Corner();
  tint = in_tint;
  vec2 pixel = in_position + Corner() * in_size;
  half_size = in_clip.zw * 0.5;
  position = pixel - in_clip.xy - half_size;
  radius = in_radius;
  gl_Position = Place(pixel);
}
)";

inline constexpr const char* kPictureFragment = R"(
uniform sampler2D image;

in vec2 uv;
flat in vec4 tint;
in vec2 position;
flat in vec2 half_size;
flat in float radius;

void main() {
  out_color = texture(image, uv) * tint * ClipCoverage();
  if (radius > 0.0) {
    out_color *= clamp(0.5 - RoundedBox(position, half_size, vec4(radius)), 0.0, 1.0);
  }
}
)";

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_OPENGL_SHADERS_HPP_
