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
// Reading natural_size, failed or animated, or calling Request, subscribes the running effect to
// the source, which changes whenever a job is finished.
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

  // Whether it is to be played by an AnimationPlayer, see DecodedImage::animated. False until
  // something has been decoded.
  bool animated() const {
    changes_.get();
    return animated_;
  }
  const Input& input() const { return input_; }

  // Says that somebody wants an image that is being decoded, and then holds that image.
  struct Ticket {
    std::shared_ptr<const Bitmap> bitmap{};
  };

  struct Answer {
    // The image, or, while there is a ticket, another size of a color image to show meanwhile. May
    // be null.
    std::shared_ptr<const Bitmap> bitmap{};
    // Set while the image is on its way.
    std::shared_ptr<const Ticket> ticket{};
  };

  // Returns the image that `request` asks for, in its size in physical pixels or in the natural
  // one. If it is not there, hands `run` a job that decodes it, such as for WorkerPool::Queue,
  // unless one is on its way or decoding has failed.
  //
  // A request to measure is answered once natural_size is there, and gets no bitmap.
  //
  // The caller keeps the bitmap for as long as it shows it, as the source does not keep a color
  // image; a mask is small and stays. It keeps the ticket until its next request: a job whose
  // ticket nobody holds any more is not run.
  template <typename Run>
  Answer Request(const DecodeRequest& request, Run&& run) {
    changes_.get();
    if (request.measure && natural_) {
      return {};
    }
    if (std::shared_ptr<const Bitmap> bitmap = Find(request)) {
      return {.bitmap = std::move(bitmap)};
    }
    Answer answer{.bitmap = request.mask ? nullptr : StandIn()};
    if (failed_) {
      return answer;
    }
    answer.ticket = FindPending(request);
    if (!answer.ticket) {
      auto [ticket, job] = Start(request);
      answer.ticket = std::move(ticket);
      std::forward<Run>(run)(std::move(job));
    }
    return answer;
  }

 private:
  class DecodeJob;

  struct Pending {
    DecodeRequest request{};
    std::weak_ptr<Ticket> ticket{};
  };

  // A decoded bitmap.
  struct Cached {
    std::weak_ptr<const Bitmap> bitmap{};
    std::shared_ptr<const Bitmap> kept{};  // Only a mask.
    PixelSize size{};
    bool mask = false;
  };

  // The size of the bitmap that answers `request`, once the natural size is known; until then the
  // size wanted, which only tells requests apart.
  std::optional<PixelSize> SizeFor(const DecodeRequest& request) const;
  std::shared_ptr<const Bitmap> Find(const DecodeRequest& request) const;
  // Returns the largest color image that somebody still holds, or null.
  std::shared_ptr<const Bitmap> StandIn() const;
  // Returns the ticket of the job on its way that answers `request`, or null.
  std::shared_ptr<const Ticket> FindPending(const DecodeRequest& request) const;
  std::pair<std::shared_ptr<const Ticket>, std::unique_ptr<Job>> Start(
    const DecodeRequest& request);
  void Complete(bool mask, const std::weak_ptr<Ticket>& ticket,
                std::expected<DecodedImage, Error> decoded);
  void Remember(const std::shared_ptr<const Bitmap>& bitmap, bool mask);

  Input input_;
  std::optional<PixelSize> natural_;
  bool scalable_ = false;
  bool animated_ = false;
  bool failed_ = false;
  std::vector<Cached> cached_;
  std::vector<Pending> pending_;  // Those with a job that is not finished.
  Signal<int> changes_{0};
};

// Returns the bytes of `input`, reading the file if it is one. Waits for the disk, so for a worker.
std::expected<std::shared_ptr<const std::vector<std::byte>>, Error> ReadInput(
  const ImageState::Input& input);

}  // namespace mimikit::detail

#endif  // MIMIKIT_IMAGE_IMAGE_STATE_HPP_
