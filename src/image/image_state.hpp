#ifndef MIMIKIT_IMAGE_IMAGE_STATE_HPP_
#define MIMIKIT_IMAGE_IMAGE_STATE_HPP_

#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "core/pixel_size.hpp"
#include "image/decoder.hpp"
#include "mimikit/app.hpp"
#include "mimikit/error.hpp"
#include "mimikit/signal.hpp"
#include "scene/bitmap.hpp"

namespace mimikit::detail {

// What the copies of an ImageSource share, for the widgets that show it. UI thread only.
//
// Reading natural_size or failed, or calling Request, subscribes the running effect to the source,
// which changes whenever a job is finished.
class ImageState : public std::enable_shared_from_this<ImageState> {
 public:
  // The path of a file, or its content.
  using Input = std::variant<std::string, std::shared_ptr<const std::vector<std::byte>>>;

  explicit ImageState(Input input) : input_(std::move(input)) {}
  ImageState(const ImageState&) = delete;
  ImageState& operator=(const ImageState&) = delete;

  // None until something has been decoded.
  std::optional<PixelSize> natural_size() const {
    changes_.get();
    return natural_;
  }
  // Whether decoding failed, after which nothing more is tried.
  bool failed() const {
    changes_.get();
    return failed_;
  }

  // Returns the image for `size` physical pixels, or in its natural size, if it is there. If not,
  // returns null and, unless one is on its way or it has failed, hands `run` a job that decodes it,
  // such as for WorkerPool::Queue.
  //
  // The caller keeps the bitmap for as long as it shows it: the source only remembers a color
  // image while someone does, apart from the time until it is first asked for. A mask is small and
  // stays.
  template <typename Run>
  std::shared_ptr<const Bitmap> Request(std::optional<PixelSize> size, bool mask, Run&& run) {
    changes_.get();
    if (std::shared_ptr<const Bitmap> bitmap = Find(size, mask)) {
      return bitmap;
    }
    if (std::unique_ptr<Job> job = Start({.size = size, .mask = mask})) {
      std::forward<Run>(run)(std::move(job));
    }
    return nullptr;
  }

 private:
  class DecodeJob;

  // A decoded bitmap.
  struct Cached {
    std::weak_ptr<const Bitmap> bitmap{};
    // A mask, or a color image that nobody has asked for yet.
    std::shared_ptr<const Bitmap> kept{};
    PixelSize size{};
    bool mask = false;
  };

  // The size of the bitmap that answers a request for `wanted`, once the natural size is known;
  // until then `wanted` itself, which only tells requests apart.
  std::optional<PixelSize> SizeFor(std::optional<PixelSize> wanted) const;
  std::shared_ptr<const Bitmap> Find(std::optional<PixelSize> wanted, bool mask);
  std::unique_ptr<Job> Start(const DecodeRequest& request);
  void Complete(const DecodeRequest& request, std::expected<DecodedImage, Error> decoded);

  Input input_;
  std::optional<PixelSize> natural_;
  bool scalable_ = false;
  bool failed_ = false;
  std::vector<Cached> cached_;
  std::vector<DecodeRequest> pending_;  // Those with a job that is not finished.
  Signal<int> changes_{0};
};

}  // namespace mimikit::detail

#endif  // MIMIKIT_IMAGE_IMAGE_STATE_HPP_
