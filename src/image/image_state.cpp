#include "image/image_state.hpp"

#include <algorithm>
#include <span>

#include "mimikit/image.hpp"

namespace mimikit {
namespace detail {

// Holds all it needs, so that the source may go while it waits or runs.
class ImageState::DecodeJob final : public Job {
 public:
  DecodeJob(std::weak_ptr<ImageState> state, Input input, DecodeRequest request)
      : state_(std::move(state)), input_(std::move(input)), request_(request) {}

  void Run() override {
    if (const auto* data = std::get_if<1>(&input_)) {
      decoded_ = DecodeImage(**data, request_);
      return;
    }
    const auto data = ReadImageFile(*std::get_if<0>(&input_));
    decoded_ = data ? DecodeImage(*data, request_) : std::unexpected(data.error());
  }

  void Finish() override {
    if (const std::shared_ptr<ImageState> state = state_.lock()) {
      state->Complete(request_, std::move(decoded_));
    }
  }

 private:
  std::weak_ptr<ImageState> state_;
  Input input_;
  DecodeRequest request_;
  std::expected<DecodedImage, Error> decoded_;
};

std::optional<PixelSize> ImageState::SizeFor(const DecodeRequest& request) const {
  if (!natural_) {
    return request.size;
  }
  return DecodedSize(*natural_, request, scalable_);
}

std::shared_ptr<const Bitmap> ImageState::Find(const DecodeRequest& request) {
  const std::optional<PixelSize> size = SizeFor(request);
  for (Cached& cached : cached_) {
    if (cached.mask != request.mask || cached.size != size) {
      continue;
    }
    std::shared_ptr<const Bitmap> bitmap = cached.bitmap.lock();
    // A color image is now kept by whoever shows it.
    if (!request.mask) {
      cached.kept.reset();
    }
    return bitmap;
  }
  return nullptr;
}

std::unique_ptr<Job> ImageState::Start(const DecodeRequest& request) {
  const bool on_its_way = std::ranges::any_of(pending_, [&](const DecodeRequest& pending) {
    // Without the natural size, to fit and to cover a box are not the same yet.
    return pending.mask == request.mask && (natural_ || pending.cover == request.cover) &&
           SizeFor(pending) == SizeFor(request);
  });
  if (failed_ || on_its_way) {
    return nullptr;
  }
  pending_.push_back(request);
  return std::make_unique<DecodeJob>(weak_from_this(), input_, request);
}

void ImageState::Complete(const DecodeRequest& request,
                          std::expected<DecodedImage, Error> decoded) {
  std::erase_if(pending_, [&](const DecodeRequest& pending) {
    return pending.mask == request.mask && pending.size == request.size &&
           pending.cover == request.cover;
  });
  if (decoded) {
    natural_ = decoded->natural_size;
    scalable_ = decoded->scalable;
    const PixelSize size = decoded->bitmap->size();
    // Also drops those that nobody shows any more.
    std::erase_if(cached_, [&](const Cached& cached) {
      return cached.bitmap.expired() || (cached.size == size && cached.mask == request.mask);
    });
    cached_.push_back(
      {.bitmap = decoded->bitmap, .kept = decoded->bitmap, .size = size, .mask = request.mask});
  } else {
    failed_ = true;
  }
  // Last, as effects may run at once.
  changes_.Update([](int& changes) { ++changes; });
}

}  // namespace detail

ImageSource::ImageSource(std::shared_ptr<detail::ImageState> state) : state_(std::move(state)) {}

ImageSource ImageSource::File(std::string path) {
  return ImageSource(std::make_shared<detail::ImageState>(std::move(path)));
}

ImageSource ImageSource::Bytes(std::vector<std::byte> data) {
  return ImageSource(std::make_shared<detail::ImageState>(
    std::make_shared<const std::vector<std::byte>>(std::move(data))));
}

ImageSource ImageSource::Bytes(std::string_view data) {
  const auto bytes = std::as_bytes(std::span(data));
  return Bytes(std::vector<std::byte>(bytes.begin(), bytes.end()));
}

}  // namespace mimikit
