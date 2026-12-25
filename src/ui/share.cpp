#include "ui/share.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace mimikit {

std::vector<float> Share(std::span<const Growing> list, float free) {
  std::vector<float> shares(list.size());
  std::vector<std::size_t> open;  // Those whose share is not settled yet.
  for (std::size_t i = 0; i < list.size(); ++i) {
    if (list[i].factor > 0) {
      open.push_back(i);
    }
  }
  // One that is held at a limit leaves less or more to the others, which may hold another one. Only
  // those are settled in a round that the sum of all changes speaks for, as what these take or
  // leave can free the others from their limits.
  while (!open.empty()) {
    // Added up anew, as a small factor would be lost beside a large one that is taken off again.
    float factors = 0;
    for (const std::size_t i : open) {
      factors += list[i].factor;
    }
    const float unit = std::max(free, 0.0F) / factors;
    float change = 0;
    for (const std::size_t i : open) {
      const float share = unit * list[i].factor;
      shares[i] = std::max(std::min(share, list[i].max), list[i].min);
      change += shares[i] - share;
    }
    std::erase_if(open, [&](std::size_t i) {
      const float held = shares[i] - (unit * list[i].factor);
      if (change > 0 ? held <= 0 : change < 0 && held >= 0) {
        return false;
      }
      free -= shares[i];
      return true;
    });
  }
  return shares;
}

}  // namespace mimikit
