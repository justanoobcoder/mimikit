// Video: a widget that shows the live frames an app pushes into a VideoStream.

#include "mimikit/video.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "core/pixel_size.hpp"
#include "mimikit/app.hpp"
#include "mimikit/color.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "scene/bitmap.hpp"
#include "ui/accessible_name.hpp"
#include "ui/align.hpp"
#include "ui/follow.hpp"
#include "ui/follow_color.hpp"
#include "ui/painter.hpp"
#include "ui/theme.hpp"
#include "ui/video_state.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace detail {
namespace {

// The most pixels a side of a frame may have, as for an image. It keeps the sizes below within an
// int. A GPU may take less, which the renderer then tells on_warning.
constexpr int kMaxSide = 16384;

// Returns `c` multiplied by the straight alpha `a`, rounded, as the premultiplied form needs. The
// identity for an opaque pixel, so an opaque frame keeps its colors.
uint8_t Premultiply(uint8_t c, uint8_t a) {
  return static_cast<uint8_t>(((uint32_t{c} * a) + 127) / 255);
}

}  // namespace

std::expected<std::shared_ptr<const Bitmap>, Error> MakeVideoBitmap(
  std::span<const std::byte> pixels, int width, int height, int stride, VideoFormat format) {
  if (width <= 0 || height <= 0) {
    return std::unexpected(Error{"a video frame has no size"});
  }
  if (width > kMaxSide || height > kMaxSide) {
    return std::unexpected(Error{"a video frame is larger than 16384 pixels on a side"});
  }
  const int row_bytes = width * 4;
  if (stride < row_bytes) {
    return std::unexpected(Error{"the stride of a video frame is below one row"});
  }
  const std::size_t needed =
    (std::size_t{static_cast<uint32_t>(stride)} * (height - 1)) + row_bytes;
  if (pixels.size() < needed) {
    return std::unexpected(Error{"a video frame has fewer pixels than its size needs"});
  }
  const bool swap = format == VideoFormat::kBgra8;
  std::vector<uint8_t> out(std::size_t{static_cast<uint32_t>(width)} * height * 4);
  for (int y = 0; y < height; ++y) {
    const std::size_t from = std::size_t{static_cast<uint32_t>(stride)} * y;
    const std::size_t to = std::size_t{static_cast<uint32_t>(row_bytes)} * y;
    for (int x = 0; x < width; ++x) {
      const std::size_t in = from + (std::size_t{static_cast<uint32_t>(x)} * 4);
      const auto c0 = std::to_integer<uint8_t>(pixels[in]);
      const auto c1 = std::to_integer<uint8_t>(pixels[in + 1]);
      const auto c2 = std::to_integer<uint8_t>(pixels[in + 2]);
      const auto alpha = std::to_integer<uint8_t>(pixels[in + 3]);
      uint8_t red = swap ? c2 : c0;
      uint8_t green = c1;
      uint8_t blue = swap ? c0 : c2;
      if (alpha != 255) {
        red = Premultiply(red, alpha);
        green = Premultiply(green, alpha);
        blue = Premultiply(blue, alpha);
      }
      const std::size_t at = to + (std::size_t{static_cast<uint32_t>(x)} * 4);
      out[at] = red;
      out[at + 1] = green;
      out[at + 2] = blue;
      out[at + 3] = alpha;
    }
  }
  return std::make_shared<const Bitmap>(
    PixelSize{static_cast<uint32_t>(width), static_cast<uint32_t>(height)}, BitmapFormat::kRgba,
    std::move(out));
}

}  // namespace detail

namespace {

// Where the frame of `natural` physical pixels goes in `bounds`, by the fit and the alignment. For
// kCover and kOwnSize it may reach past the bounds, which the clip cuts off.
Rect Place(const Rect& bounds, PixelSize natural, Fit fit, Align horizontal, Align vertical) {
  const auto width = static_cast<float>(natural.width);
  const auto height = static_cast<float>(natural.height);
  if (fit == Fit::kFill || width == 0 || height == 0) {
    return bounds;
  }
  float factor = 1;  // kOwnSize: one logical pixel for one of the frame.
  if (fit == Fit::kContain) {
    factor = std::min(bounds.width / width, bounds.height / height);
  } else if (fit == Fit::kCover) {
    factor = std::max(bounds.width / width, bounds.height / height);
  }
  const Size size{.width = width * factor, .height = height * factor};
  return {.x = bounds.x + OffsetOf(horizontal, bounds.width - size.width),
          .y = bounds.y + OffsetOf(vertical, bounds.height - size.height),
          .width = size.width,
          .height = size.height};
}

// Shows the frames of a VideoStream. See the Video factory in widgets.hpp.
class VideoWidget final : public Widget {
 public:
  VideoWidget(VideoStream stream, VideoOptions options)
      : Widget(Role::kImage),
        stream_(std::move(stream)),
        size_(options.size),
        width_(options.width),
        height_(options.height),
        fit_(options.fit),
        horizontal_(options.horizontal),
        vertical_(options.vertical),
        radius_(options.radius) {
    name_.Start(*this, std::move(options.accessible_name));
    FollowColor(*this, background_effect_, std::move(options.background), background_);
    if (const detail::VideoState* const state = stream_.state()) {
      FollowShown(*this, frame_effect_, Prop<std::shared_ptr<const Bitmap>>(state->frame()),
                  shown_);
    }
  }

  void Paint(Painter& painter) override {
    if (!background_ && !shown_) {
      return;
    }
    painter.PushClip(bounds(), {});
    if (background_) {
      painter.DrawRect(
        {.rect = bounds(), .radius = radius_, .fill = Resolve(painter.theme(), *background_)});
    }
    if (shown_) {
      const Rect place = Place(bounds(), shown_->size(), fit_, horizontal_, vertical_);
      painter.DrawPicture(shown_, place, {},
                          {.rect = Intersect(place, bounds()), .radius = radius_});
    }
    painter.PopClip();
  }

  void Describe(AccessibleNode& node) const override { node.name = name_.text(); }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& /*context*/) override {
    if (size_) {
      return *size_;
    }
    const auto side = [](std::optional<float> fixed, float offered) {
      if (fixed) {
        return *fixed;
      }
      return std::isfinite(offered) ? offered : 0.0F;
    };
    return {.width = side(width_, constraints.max.width),
            .height = side(height_, constraints.max.height)};
  }

  // Lets the widget shrink to nothing in a Row that is short of room, as an Image does.
  float OnMinWidth(LayoutContext& /*context*/) override { return 0; }

 private:
  const VideoStream stream_;
  const std::optional<Size> size_;
  const std::optional<float> width_;
  const std::optional<float> height_;
  const Fit fit_;
  const Align horizontal_;
  const Align vertical_;
  const float radius_;
  AccessibleName name_;
  std::optional<ThemedColor> background_;  // The fill behind the frame, if the app gave one.
  std::shared_ptr<const Bitmap> shown_;    // The latest frame, null until the first arrives.
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> background_effect_;
  std::optional<Effect> frame_effect_;
};

}  // namespace

VideoStream VideoStream::Create(App& app) {
  return detail::VideoState::Wrap(std::make_shared<detail::VideoState>(&app));
}

std::expected<void, Error> VideoStream::PushFrame(std::span<const std::byte> pixels, int width,
                                                  int height, int stride,
                                                  VideoFormat format) const {
  if (!state_) {
    return std::unexpected(Error{"the video stream is empty"});
  }
  auto bitmap = detail::MakeVideoBitmap(pixels, width, height, stride, format);
  if (!bitmap) {
    return std::unexpected(std::move(bitmap).error());
  }
  if (!state_->Offer(*std::move(bitmap))) {
    return {};
  }
  if (App* const app = state_->app()) {
    app->Post([state = state_] { state->ShowWaiting(); });
  } else {
    state_->ShowWaiting();
  }
  return {};
}

Element Video(VideoStream stream, VideoOptions options) {
  return Element(std::make_unique<VideoWidget>(std::move(stream), std::move(options)));
}

}  // namespace mimikit
