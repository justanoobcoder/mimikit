#include "core/font_face.hpp"

#include <atomic>
#include <utility>

namespace mimikit {
namespace {

// The id of the next face; faces may be created on any thread.
constinit std::atomic<uint64_t> next_id = 1;

}  // namespace

std::shared_ptr<const FontFace> FontFace::Create(std::span<const std::byte> data,
                                                 std::move_only_function<void()> release,
                                                 FontFaceOptions options) {
  // Not make_shared: the constructor is private.
  return std::shared_ptr<const FontFace>(
    new FontFace(data, std::move(release), std::move(options)));
}

FontFace::FontFace(std::span<const std::byte> data, std::move_only_function<void()> release,
                   FontFaceOptions options)
    : id_(next_id.fetch_add(1, std::memory_order_relaxed)),
      data_(data),
      release_(std::move(release)),
      options_(std::move(options)) {}

FontFace::~FontFace() {
  if (release_) {
    release_();
  }
}

}  // namespace mimikit
