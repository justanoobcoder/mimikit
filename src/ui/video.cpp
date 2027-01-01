// Video: a widget that shows the live frames an app pushes into a VideoStream.

#include "mimikit/video.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <utility>

#include "core/pixel_size.hpp"
#include "image/decoder.hpp"
#include "image/raster.hpp"
#include "mimikit/app.hpp"
#include "mimikit/color.hpp"
#include "mimikit/error.hpp"
#include "mimikit/geometry.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "ui/accessible_name.hpp"
#include "ui/follow_color.hpp"
#include "ui/painter.hpp"
#include "ui/picture_place.hpp"
#include "ui/theme.hpp"
#include "ui/video_state.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace detail {

std::expected<VideoFrame, Error> MakeVideoFrame(std::span<const std::byte> pixels, int width,
                                                int height, int stride, VideoFormat format,
                                                std::optional<PixelSize> wanted) {
  if (width <= 0 || height <= 0) {
    return std::unexpected(Error{"a video frame has no size"});
  }
  const PixelSize natural{.width = static_cast<uint32_t>(width),
                          .height = static_cast<uint32_t>(height)};
  if (auto fits = CheckSize(natural.width, natural.height); !fits) {
    return std::unexpected(std::move(fits).error());
  }
  const std::size_t row = std::size_t{natural.width} * 4;
  if (std::cmp_less(stride, row)) {
    return std::unexpected(Error{"the stride of a video frame is shorter than a row"});
  }
  const auto step = static_cast<std::size_t>(stride);
  if (pixels.size() < (step * (natural.height - 1)) + row) {
    return std::unexpected(Error{"a video frame has fewer bytes than its size needs"});
  }
  const auto take = [&](std::size_t y, std::span<uint8_t> to) {
    const std::byte* const from = &pixels[y * step];
    if (format == VideoFormat::kBgra8) {
      // Not swapped in place, and with locals that `out` cannot alias, for the compiler to
      // vectorize.
      uint8_t* const out = to.data();
      const std::size_t size = to.size();
      for (std::size_t at = 0; at < size; at += 4) {
        out[at] = std::to_integer<uint8_t>(from[at + 2]);
        out[at + 1] = std::to_integer<uint8_t>(from[at + 1]);
        out[at + 2] = std::to_integer<uint8_t>(from[at]);
        out[at + 3] = std::to_integer<uint8_t>(from[at + 3]);
      }
    } else {
      std::memcpy(to.data(), from, row);
    }
    Premultiply(to);
  };
  const PixelSize target = ReducedSize(natural, wanted);
  Raster raster = target != natural ? HalveRows(natural, take) : Raster{.size = natural};
  if (target == natural) {
    raster.pixels.resize(row * natural.height);
    for (std::size_t y = 0; y < natural.height; ++y) {
      take(y, std::span(raster.pixels).subspan(y * row, row));
    }
  }
  return VideoFrame{.bitmap = ToBitmap(Reduce(std::move(raster), target, false), false),
                    .natural = natural};
}

bool VideoState::Offer(VideoFrame frame) {
  // The frame that is replaced goes with `frame`, after the lock.
  const std::scoped_lock lock(mutex_);
  std::swap(waiting_, frame);
  return !viewers_.empty() && !std::exchange(due_, true);
}

std::optional<PixelSize> VideoState::wanted() const {
  const std::scoped_lock lock(mutex_);
  std::optional<PixelSize> largest;
  for (const Viewer& viewer : viewers_) {
    if (viewer.wanted) {
      const PixelSize before = largest.value_or(PixelSize{});
      largest = PixelSize{.width = std::max(before.width, viewer.wanted->width),
                          .height = std::max(before.height, viewer.wanted->height)};
    }
  }
  return largest;
}

void VideoState::ShowWaiting() {
  VideoFrame frame;
  {
    const std::scoped_lock lock(mutex_);
    due_ = false;
    if (viewers_.empty()) {
      return;  // All are gone since; the next one takes it.
    }
    frame = std::exchange(waiting_, {});
  }
  if (frame.bitmap) {  // Else a new viewer has taken it.
    shown_ = std::move(frame);
  }
  for (const Viewer& viewer : viewers_) {
    viewer.widget->OnFrame();
  }
}

void VideoState::Add(VideoViewer& viewer) {
  const std::scoped_lock lock(mutex_);
  viewers_.push_back({.widget = &viewer});
  if (!shown_.bitmap) {
    shown_ = std::exchange(waiting_, {});
  }
}

void VideoState::Remove(const VideoViewer& viewer) {
  const std::scoped_lock lock(mutex_);
  std::erase_if(viewers_, [&viewer](const Viewer& one) { return one.widget == &viewer; });
  if (viewers_.empty()) {
    // Where a newer frame replaces it, so that no two are kept.
    VideoFrame last = std::exchange(shown_, {});
    if (!waiting_.bitmap) {
      waiting_ = std::move(last);
    }
  }
}

void VideoState::SetWanted(const VideoViewer& viewer, PixelSize size) {
  const std::scoped_lock lock(mutex_);
  const auto it = std::ranges::find(viewers_, &viewer, &Viewer::widget);
  if (it != viewers_.end()) {
    it->wanted = size;
  }
}

}  // namespace detail

namespace {

class VideoWidget final : public Widget, private detail::VideoViewer {
 public:
  VideoWidget(VideoStream stream, VideoOptions options)
      : Widget(Role::kImage),
        stream_(std::move(stream)),
        size_(options.size),
        width_(options.width),
        height_(options.height),
        ratio_(options.aspect_ratio && std::isfinite(*options.aspect_ratio) &&
                   *options.aspect_ratio > 0
                 ? options.aspect_ratio
                 : std::nullopt),
        fit_(options.fit),
        horizontal_(options.horizontal),
        vertical_(options.vertical),
        radius_(options.radius) {
    name_.Start(*this, std::move(options.accessible_name));
    FollowColor(*this, background_effect_, std::move(options.background), background_);
    if (detail::VideoState* const state = stream_.state()) {
      state->Add(*this);
    }
  }
  VideoWidget(const VideoWidget&) = delete;
  VideoWidget& operator=(const VideoWidget&) = delete;
  ~VideoWidget() override {
    if (detail::VideoState* const state = stream_.state()) {
      state->Remove(*this);
    }
  }

  void Paint(Painter& painter) override {
    asked_ = false;
    painter.PushClip(bounds(), {});
    if (background_) {
      painter.DrawRect(
        {.rect = bounds(), .radius = radius_, .fill = Resolve(painter.theme(), *background_)});
    }
    if (detail::VideoState* const state = stream_.state();
        state != nullptr && state->shown().bitmap) {
      const Rect place =
        PlacePicture(bounds(), state->shown().natural, fit_, 1, horizontal_, vertical_);
      const PixelSize pixels = PhysicalSize(painter.Snapped(place), painter.scale());
      if (pixels.width > 0 && pixels.height > 0) {
        state->SetWanted(*this, pixels);
      }
      painter.DrawPicture(state->shown().bitmap, place, {},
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
    // Measure limits a side to the room anyway, but the other one must follow that.
    Size size{.width = std::min(width_.value_or(kUnbounded), constraints.max.width),
              .height = std::min(height_.value_or(kUnbounded), constraints.max.height)};
    if (ratio_ && !(width_ && height_)) {
      if (size.width <= size.height * *ratio_) {
        size.height = size.width / *ratio_;
      } else {
        size.width = size.height * *ratio_;
      }
    }
    const auto finite = [](float side) { return std::isfinite(side) ? side : 0; };
    return {.width = finite(size.width), .height = finite(size.height)};
  }

  float OnMinWidth(LayoutContext& /*context*/) override { return 0; }

 private:
  // Out of view there is no Paint, so that it asks only once and the window rests.
  void OnFrame() override {
    if (!std::exchange(asked_, true)) {
      RequestPaint();
    }
  }

  const VideoStream stream_;
  const std::optional<Size> size_;
  const std::optional<float> width_;
  const std::optional<float> height_;
  const std::optional<float> ratio_;  // Of the width to the height, above 0.
  const Fit fit_;
  const Align horizontal_;
  const Align vertical_;
  const float radius_;
  AccessibleName name_;
  std::optional<ThemedColor> background_;
  bool asked_ = false;  // For a repaint, since the last one.
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> background_effect_;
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
  auto frame = detail::MakeVideoFrame(pixels, width, height, stride, format, state_->wanted());
  if (!frame) {
    return std::unexpected(std::move(frame).error());
  }
  if (!state_->Offer(*std::move(frame))) {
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
