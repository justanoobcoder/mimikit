#ifndef MIMIKIT_UI_SHARE_HPP_
#define MIMIKIT_UI_SHARE_HPP_

#include <span>
#include <vector>

#include "ui/widget.hpp"

namespace mimikit {

// Something that takes a share of the space that is left.
struct Growing {
  float factor = 0;  // 0 or less if it takes none.
  float min = 0;     // What it gets at least, and at most, which is not less.
  float max = kUnbounded;
};

// Divides `free` among `list` by the factors, within the limits of each. Returns the length of
// each, 0 for those that take none.
std::vector<float> Share(std::span<const Growing> list, float free);

}  // namespace mimikit

#endif  // MIMIKIT_UI_SHARE_HPP_
