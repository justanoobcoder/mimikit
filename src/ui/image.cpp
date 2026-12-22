// Image: a picture from an ImageSource.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "core/pixel_size.hpp"
#include "image/image_state.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_layout.hpp"
#include "ui/follow.hpp"
#include "ui/style.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// How long a new size stays the same before the image is asked for it, so that a resize does not
// decode one for each of its frames.
constexpr std::chrono::milliseconds kSettle{150};

// Returns the physical pixels of a `rect` that is on whole ones.
PixelSize Pixels(const Rect& rect, float scale) {
  return {.width = static_cast<uint32_t>(std::lround(rect.width * scale)),
          .height = static_cast<uint32_t>(std::lround(rect.height * scale))};
}

// Returns a rectangle of `size` in the middle of `around`.
Rect Centered(const Rect& around, Size size) {
  return {.x = around.x + ((around.width - size.width) / 2),
          .y = around.y + ((around.height - size.height) / 2),
          .width = size.width,
          .height = size.height};
}

class ImageWidget final : public Widget {
 public:
  ImageWidget(Prop<ImageSource> source, ImageOptions options)
      : Widget(Role::kImage), size_(options.size), fit_(options.fit) {
    Follow(source_effect_, std::move(source), [this](const ImageSource& value) {
      if (value != source_.Peek()) {
        // The old picture goes at once.
        bitmap_.reset();
        asked_.reset();
        source_.set(value);
      }
    });
    Follow(alt_effect_, std::move(options.alt), [this](std::string value) {
      if (value != alt_) {
        alt_ = std::move(value);
        prepared_.reset();
        if (failed_) {
          RequestLayout();
        }
      }
    });
    // Apart from the one above: the source changes whenever it has decoded something, and what
    // gives it must not be called for that, as it may make a new one.
    state_effect_.emplace([this] { Update(source_.get().state()); });
  }

  void Paint(Painter& painter) override {
    detail::ImageState* const state = source_.Peek().state();
    if (state == nullptr) {
      return;
    }
    Load(*state, painter);
    if (bitmap_ && natural_) {
      painter.PushClip(bounds(), {});
      painter.DrawPicture(bitmap_, Place());
      painter.PopClip();
    } else if (failed_ && layout_) {
      const Rect place = Centered(bounds(), layout_->size());
      painter.PushClip(bounds(), {});
      painter.DrawText(*layout_, {.x = place.x, .y = place.y}, painter.theme().placeholder);
      painter.PopClip();
    }
  }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    if (size_) {
      return *size_;
    }
    if (natural_) {
      const Size natural{.width = static_cast<float>(natural_->width),
                         .height = static_cast<float>(natural_->height)};
      const float width = std::min(natural.width, constraints.max.width);
      return {.width = width, .height = natural.height * (width / natural.width)};
    }
    // Without a picture there is only the alt text to make room for.
    std::optional<float> width;
    if (std::isfinite(constraints.max.width)) {
      width = constraints.max.width;
    }
    Wrap(width, context);
    return layout_ ? layout_->size() : Size{};
  }

  float OnMinWidth(LayoutContext& /*context*/) override { return 0; }

  void OnArrange(LayoutContext& context) override { Wrap(bounds().width, context); }

  // Without a size the image learns it by being painted, so until then it counts as a pixel.
  Rect DrawnArea() const override {
    Rect area = bounds();
    if (!natural_) {
      area.width = std::max(area.width, 1.0F);
      area.height = std::max(area.height, 1.0F);
    }
    return area;
  }

 private:
  // Takes what the layout depends on from the source, which subscribes the effect to it.
  void Update(const detail::ImageState* state) {
    const std::optional<PixelSize> natural =
      state != nullptr ? state->natural_size() : std::nullopt;
    const bool failed = state != nullptr && state->failed();
    if ((natural != natural_ && !size_) || failed != failed_) {
      RequestLayout();
    } else {
      RequestPaint();
    }
    natural_ = natural;
    failed_ = failed;
  }

  // Asks for the bitmap of the size that is shown, and takes it once it is there.
  void Load(detail::ImageState& state, const Painter& painter) {
    // Without one the image is wanted in its own size, to learn it.
    std::optional<PixelSize> wanted;
    if (size_ || natural_) {
      wanted = Pixels(painter.Snapped(bounds()), painter.scale());
      if (wanted->width == 0 || wanted->height == 0) {
        return;
      }
    }
    if (wanted != wanted_) {
      wanted_ = wanted;
      changed_at_ = painter.now();
      if (asked_ && wanted != asked_) {
        RequestPaintAt(changed_at_ + kSettle);
      }
    }
    // Until the new size is still, the old bitmap is stretched.
    if (!asked_ || painter.now() - changed_at_ >= kSettle) {
      asked_ = wanted;
    }
    const detail::UntrackedScope untracked;
    std::shared_ptr<const Bitmap> bitmap =
      state.Request({.size = asked_, .cover = fit_ != Fit::kContain},
                    [this](std::unique_ptr<detail::Job> job) { RunJob(std::move(job)); });
    if (bitmap) {
      bitmap_ = std::move(bitmap);
    }
  }

  // Where the picture goes, which for Cover reaches past the bounds.
  Rect Place() const {
    if (fit_ == Fit::kFill) {
      return bounds();
    }
    const float across = bounds().width / static_cast<float>(natural_->width);
    const float down = bounds().height / static_cast<float>(natural_->height);
    const float factor = fit_ == Fit::kContain ? std::min(across, down) : std::max(across, down);
    return Centered(bounds(), {.width = static_cast<float>(natural_->width) * factor,
                               .height = static_cast<float>(natural_->height) * factor});
  }

  // Makes `layout_` the alt text on one line of `width`, if it is to be shown.
  void Wrap(std::optional<float> width, LayoutContext& context) {
    layout_.reset();
    if (!failed_ || alt_.empty()) {
      return;
    }
    if (!prepared_) {
      auto prepared = PreparedText::Create(context.shaper, alt_, {.size = style::kTextSize});
      if (!prepared) {
        context.error = std::move(prepared).error();
        return;
      }
      prepared_.emplace(*std::move(prepared));
    }
    layout_ = prepared_->Wrap(width, 1);
  }

  const std::optional<Size> size_;
  const Fit fit_;
  Signal<ImageSource> source_{ImageSource()};
  std::string alt_;
  std::optional<PixelSize> natural_;  // Of the source, once it is known.
  bool failed_ = false;
  std::shared_ptr<const Bitmap> bitmap_;              // Kept while it is shown.
  std::optional<PixelSize> wanted_;                   // The size in the last Paint.
  std::optional<PixelSize> asked_;                    // What the source was last asked for.
  std::chrono::steady_clock::time_point changed_at_;  // When wanted_ last changed.
  std::optional<PreparedText> prepared_;              // Of alt_.
  std::optional<TextLayout> layout_;
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> source_effect_;
  std::optional<Effect> alt_effect_;
  std::optional<Effect> state_effect_;
};

}  // namespace

Element Image(Prop<ImageSource> source, ImageOptions options) {
  return Element(std::make_unique<ImageWidget>(std::move(source), std::move(options)));
}

}  // namespace mimikit
