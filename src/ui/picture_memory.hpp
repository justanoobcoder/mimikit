#ifndef MIMIKIT_UI_PICTURE_MEMORY_HPP_
#define MIMIKIT_UI_PICTURE_MEMORY_HPP_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "image/image_state.hpp"
#include "scene/bitmap.hpp"

namespace mimikit {

// What an Image shows. The widget owns it, and the PictureMemory of its window may empty it.
struct ShownPicture {
  // Returns how much memory its bitmaps need.
  size_t Bytes() const;

  std::shared_ptr<const Bitmap> bitmap{};
  // Of the bitmap that is on its way; without it, the job is not run. It holds that bitmap from
  // when the job is done until the widget is painted, which out of view is not soon.
  std::shared_ptr<const detail::ImageState::Ticket> ticket{};
  uint64_t frame = 0;  // The last one that it was in. 0 while the PictureMemory does not know it.
};

// Lets go of pictures that are out of view, those that were seen the longest ago first, once they
// need more than kUnseenBytes. An Image that comes back into view then decodes its picture again.
// Without this, a Scroll with many large images would hold the pixels of all that were ever in
// view, and the renderer a texture of each.
class PictureMemory {
 public:
  // Enough to scroll back over a few pages without a gap.
  static constexpr size_t kUnseenBytes = size_t{64} << 20;

  // To be called around the painting of each frame.
  void StartFrame() { ++frame_; }
  void EndFrame();
  // `picture` is in this frame.
  void Shown(const std::shared_ptr<ShownPicture>& picture);

 private:
  uint64_t frame_ = 0;
  std::vector<std::weak_ptr<ShownPicture>> pictures_;
};

}  // namespace mimikit

#endif  // MIMIKIT_UI_PICTURE_MEMORY_HPP_
