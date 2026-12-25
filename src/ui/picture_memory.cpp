#include "ui/picture_memory.hpp"

#include <algorithm>
#include <functional>

namespace mimikit {

size_t ShownPicture::Bytes() const {
  const auto bytes_of = [](const std::shared_ptr<const Bitmap>& held) {
    return held ? held->pixels().size() : 0;
  };
  return bytes_of(bitmap) + (ticket ? bytes_of(ticket->bitmap) : 0);
}

void PictureMemory::Shown(const std::shared_ptr<ShownPicture>& picture) {
  if (picture->frame == 0) {
    pictures_.push_back(picture);
  }
  picture->frame = frame_;
}

void PictureMemory::EndFrame() {
  std::erase_if(pictures_, [](const auto& picture) { return picture.expired(); });
  std::vector<std::shared_ptr<ShownPicture>> unseen;
  size_t bytes = 0;
  for (const std::weak_ptr<ShownPicture>& known : pictures_) {
    std::shared_ptr<ShownPicture> picture = known.lock();
    if (const size_t held = picture->Bytes(); picture->frame != frame_ && held > 0) {
      bytes += held;
      unseen.push_back(std::move(picture));
    }
  }
  if (bytes <= kUnseenBytes) {
    return;
  }
  std::ranges::sort(unseen, std::less(), [](const auto& picture) { return picture->frame; });
  for (const std::shared_ptr<ShownPicture>& picture : unseen) {
    bytes -= picture->Bytes();
    picture->bitmap.reset();
    picture->ticket.reset();
    if (bytes <= kUnseenBytes) {
      return;
    }
  }
}

}  // namespace mimikit
