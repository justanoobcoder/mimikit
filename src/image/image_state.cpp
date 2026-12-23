#include "image/image_state.hpp"

#include <algorithm>
#include <span>

#include "mimikit/image.hpp"

namespace mimikit {
namespace detail {

// Holds all it needs, so that the source may go while it waits or runs.
class ImageState::DecodeJob final : public Job {
 public:
  DecodeJob(std::weak_ptr<ImageState> state, Input input, DecodeRequest request,
            std::weak_ptr<Ticket> ticket)
      : state_(std::move(state)),
        input_(std::move(input)),
        request_(request),
        ticket_(std::move(ticket)) {}

  void Run() override {
    // All that a worker may do with a ticket, which belongs to the UI thread.
    if (ticket_.expired()) {
      return;
    }
    const auto data = ReadInput(input_);
    decoded_ = data ? DecodeImage(**data, request_) : std::unexpected(data.error());
  }

  void Finish() override {
    const std::shared_ptr<ImageState> state = state_.lock();
    if (state && decoded_) {
      state->Complete(request_.mask, ticket_, *std::move(decoded_));
    }
  }

 private:
  std::weak_ptr<ImageState> state_;
  Input input_;
  DecodeRequest request_;
  std::weak_ptr<Ticket> ticket_;
  std::optional<std::expected<DecodedImage, Error>> decoded_;  // None if nobody wanted it.
};

std::optional<PixelSize> ImageState::SizeFor(const DecodeRequest& request) const {
  if (!natural_) {
    return request.size;
  }
  return DecodedSize(*natural_, request, scalable_);
}

std::shared_ptr<const Bitmap> ImageState::Find(const DecodeRequest& request) const {
  const std::optional<PixelSize> size = SizeFor(request);
  const auto cached = std::ranges::find_if(
    cached_, [&](const Cached& it) { return it.mask == request.mask && it.size == size; });
  return cached == cached_.end() ? nullptr : cached->bitmap.lock();
}

std::shared_ptr<const Bitmap> ImageState::StandIn() const {
  std::shared_ptr<const Bitmap> largest;
  for (const Cached& cached : cached_) {
    if (cached.mask || (largest && cached.size.width <= largest->size().width)) {
      continue;
    }
    if (std::shared_ptr<const Bitmap> bitmap = cached.bitmap.lock()) {
      largest = std::move(bitmap);
    }
  }
  return largest;
}

std::shared_ptr<const ImageState::Ticket> ImageState::FindPending(
  const DecodeRequest& request) const {
  for (const Pending& pending : pending_) {
    // Without the natural size, to fit and to cover a box are not the same yet.
    if (pending.request.mask == request.mask && pending.request.measure == request.measure &&
        (natural_ || pending.request.cover == request.cover) &&
        SizeFor(pending.request) == SizeFor(request)) {
      if (std::shared_ptr<const Ticket> ticket = pending.ticket.lock()) {
        return ticket;
      }
    }
  }
  return nullptr;
}

std::pair<std::shared_ptr<const ImageState::Ticket>, std::unique_ptr<Job>> ImageState::Start(
  const DecodeRequest& request) {
  std::erase_if(pending_, [](const Pending& pending) { return pending.ticket.expired(); });
  const auto ticket = std::make_shared<Ticket>();
  pending_.push_back({.request = request, .ticket = ticket});
  return {ticket, std::make_unique<DecodeJob>(weak_from_this(), input_, request, ticket)};
}

void ImageState::Complete(bool mask, const std::weak_ptr<Ticket>& ticket,
                          std::expected<DecodedImage, Error> decoded) {
  const std::shared_ptr<Ticket> wanted = ticket.lock();
  std::erase_if(pending_, [&](const Pending& pending) {
    const std::shared_ptr<Ticket> other = pending.ticket.lock();
    return !other || other == wanted;
  });
  if (decoded) {
    natural_ = decoded->natural_size;
    scalable_ = decoded->scalable;
    animated_ = decoded->animated;
    // Not a color image that nobody waits for any more: it may be there again for somebody else.
    if (decoded->bitmap && (mask || wanted)) {
      Remember(decoded->bitmap, mask);
    }
    if (wanted) {
      wanted->bitmap = std::move(decoded->bitmap);
    }
  } else {
    failed_ = true;
  }
  // Last, as effects may run at once.
  changes_.Update([](int& changes) { ++changes; });
}

void ImageState::Remember(const std::shared_ptr<const Bitmap>& bitmap, bool mask) {
  const PixelSize size = bitmap->size();
  // Also drops those that nobody shows any more.
  std::erase_if(cached_, [&](const Cached& cached) {
    return cached.bitmap.expired() || (cached.size == size && cached.mask == mask);
  });
  cached_.push_back(
    {.bitmap = bitmap, .kept = mask ? bitmap : nullptr, .size = size, .mask = mask});
}

std::expected<std::shared_ptr<const std::vector<std::byte>>, Error> ReadInput(
  const ImageState::Input& input) {
  if (const auto* data = std::get_if<1>(&input)) {
    return *data;
  }
  auto data = ReadImageFile(*std::get_if<0>(&input));
  if (!data) {
    return std::unexpected(std::move(data).error());
  }
  return std::make_shared<const std::vector<std::byte>>(*std::move(data));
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
