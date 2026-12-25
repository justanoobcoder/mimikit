// For the fragment shaders: round corners, and the clip that a whole draw call has.

layout(push_constant) uniform Constants {
  layout(offset = 16) vec4 clip_rect;  // x, y, width, height, in physical pixels
  vec4 clip_radii;  // top left, top right, bottom right, bottom left; all 0 without a clip
}
constants;

// Signed distance to the outline of a box with round corners, negative inside. Each quarter of the
// box only knows its own corner; no radius reaches past the quarter, so they agree where they meet.
float RoundedBox(vec2 position, vec2 half_size, vec4 radii) {
  vec2 side = position.x < 0.0 ? radii.xw : radii.yz;
  float radius = position.y < 0.0 ? side.x : side.y;
  vec2 q = abs(position) - half_size + radius;
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

// How much of this pixel the clip lets through. The straight edges are left to the scissor.
float ClipCoverage() {
  if (constants.clip_radii == vec4(0.0)) {
    return 1.0;
  }
  vec2 half_size = constants.clip_rect.zw * 0.5;
  vec2 position = gl_FragCoord.xy - constants.clip_rect.xy - half_size;
  return clamp(0.5 - RoundedBox(position, half_size, constants.clip_radii), 0.0, 1.0);
}
