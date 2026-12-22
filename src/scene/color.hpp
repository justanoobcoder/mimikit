#ifndef MIMIKIT_SCENE_COLOR_HPP_
#define MIMIKIT_SCENE_COLOR_HPP_

namespace mimikit {

// An sRGB color with straight (not premultiplied) alpha; each channel is 0 to 1.
struct Color {
  float red = 0;
  float green = 0;
  float blue = 0;
  float alpha = 1;

  bool operator==(const Color&) const = default;
};

}  // namespace mimikit

#endif  // MIMIKIT_SCENE_COLOR_HPP_
