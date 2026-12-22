#ifndef MIMIKIT_SCENE_BITMAP_HPP_
#define MIMIKIT_SCENE_BITMAP_HPP_

#include <atomic>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "core/pixel_size.hpp"

namespace mimikit {

enum class BitmapFormat : uint8_t {
  kRgba,  // Four bytes a pixel: red, green, blue, alpha, with the colors premultiplied by alpha.
  kMask,  // One byte a pixel: how much of it is covered.
};

// A decoded picture. Immutable, so any thread may read it without a lock. Shared as
// `std::shared_ptr<const Bitmap>`, because frames and caches use one for as long as they need it.
class Bitmap {
 public:
  // `pixels` holds the rows from the top, without padding.
  Bitmap(PixelSize size, BitmapFormat format, std::vector<uint8_t> pixels)
      : id_(NextId()), size_(size), format_(format), pixels_(std::move(pixels)) {}
  Bitmap(const Bitmap&) = delete;
  Bitmap& operator=(const Bitmap&) = delete;

  // Unique within the process and never reused, so it can be a cache key.
  uint64_t id() const { return id_; }
  PixelSize size() const { return size_; }
  BitmapFormat format() const { return format_; }
  std::span<const uint8_t> pixels() const { return pixels_; }

 private:
  // Bitmaps are made on any thread.
  static uint64_t NextId() {
    static constinit std::atomic<uint64_t> next = 1;
    return next.fetch_add(1, std::memory_order_relaxed);
  }

  uint64_t id_;
  PixelSize size_;
  BitmapFormat format_;
  std::vector<uint8_t> pixels_;
};

}  // namespace mimikit

#endif  // MIMIKIT_SCENE_BITMAP_HPP_
