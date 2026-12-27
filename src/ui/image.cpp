// Image and Icon: pictures from an ImageSource.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "core/pixel_size.hpp"
#include "image/animation_player.hpp"
#include "image/decoder.hpp"
#include "image/image_state.hpp"
#include "mimikit/signal.hpp"
#include "mimikit/widgets.hpp"
#include "text/text_layout.hpp"
#include "ui/accessible_name.hpp"
#include "ui/align.hpp"
#include "ui/follow.hpp"
#include "ui/follow_color.hpp"
#include "ui/picture_memory.hpp"
#include "ui/root.hpp"
#include "ui/style.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace mimikit {
namespace {

// How long a new size stays the same before the image is asked for it, so that a resize does not
// decode one for each of its frames.
constexpr std::chrono::milliseconds kSettle{150};

// How many pixels a picture at its own size is decoded for at most: 32 MiB for an SVG, and up to 4
// times that for others, which are only ever halved. Its place does not limit it, so a small one
// could else hold a huge picture. One that is larger loses sharpness.
constexpr double kMaxOwnPixels = 8.0 * 1024 * 1024;

// Returns the physical pixels of a `rect` that is on whole ones.
PixelSize Pixels(const Rect& rect, float scale) {
  return {.width = static_cast<uint32_t>(std::lround(rect.width * scale)),
          .height = static_cast<uint32_t>(std::lround(rect.height * scale))};
}

// Returns `size`, or a smaller one of its shape that has no more than kMaxOwnPixels.
PixelSize AtMostOwn(PixelSize size) {
  const double excess = std::sqrt(static_cast<double>(size.width) * size.height / kMaxOwnPixels);
  if (excess <= 1) {
    return size;
  }
  const auto side = [excess](uint32_t length) {
    return std::max(static_cast<uint32_t>(length / excess), uint32_t{1});
  };
  return {.width = side(size.width), .height = side(size.height)};
}

// Returns a rectangle of `size` in the middle of `around`.
Rect Centered(const Rect& around, Size size) {
  return {.x = around.x + ((around.width - size.width) / 2),
          .y = around.y + ((around.height - size.height) / 2),
          .width = size.width,
          .height = size.height};
}

// What Image and Icon share: the source they show, and the bitmap they have of it.
class SourceWidget : public Widget {
 protected:
  SourceWidget() : Widget(Role::kImage) {}

  // Follows `source`, and calls OnState now and whenever it, or what it knows, changes. Call it
  // once, at the end of the constructor.
  //
  // Not inlined, as GCC 16 at -O3 then takes an IconWidget for an ImageWidget in a branch that
  // never runs, and warns about array bounds.
  [[gnu::noinline]] void Show(Prop<ImageSource> source) {
    Follow(source_effect_, std::move(source), [this](const ImageSource& value) {
      if (value != source_.Peek()) {
        // The old picture goes at once.
        shown_->bitmap.reset();
        shown_->ticket.reset();
        OnOtherSource();
        source_.set(value);
      }
    });
    // Apart from the one above: the source changes whenever it has decoded something, and what
    // gives it must not be called for that, as it may make a new one.
    state_effect_.emplace([this] { OnState(source_.get().state()); });
  }

  // Null for an empty source.
  detail::ImageState* state() const { return source_.Peek().state(); }
  const std::shared_ptr<const Bitmap>& bitmap() const { return shown_->bitmap; }

  // Takes the bitmap that `request` asks `state` for, if it is there. Until it is, keeps the one
  // before, or takes what there is of the image.
  void Request(detail::ImageState& state, const DecodeRequest& request) {
    const detail::UntrackedScope untracked;
    detail::ImageState::Answer answer =
      state.Request(request, [this](std::unique_ptr<detail::Job> job) { RunJob(std::move(job)); });
    if (answer.bitmap && (!answer.ticket || !shown_->bitmap)) {
      shown_->bitmap = std::move(answer.bitmap);
    }
    shown_->ticket = std::move(answer.ticket);
  }

  // Takes a bitmap that was asked for and has arrived, without asking for another one.
  void TakeArrived() {
    if (shown_->ticket && shown_->ticket->bitmap) {
      Take(shown_->ticket->bitmap);
    }
  }

  // Shows `bitmap` from now on, and waits for none of the source.
  void Take(std::shared_ptr<const Bitmap> bitmap) {
    shown_->bitmap = std::move(bitmap);
    shown_->ticket.reset();
  }

  // The picture is in this frame, or will be. Once it is out of view, the window may let go of it.
  void MayLetGo() const {
    if (Root* const root = FindRoot()) {
      root->pictures().Shown(shown_);
    }
  }

  // The source is about to be replaced.
  virtual void OnOtherSource() {}
  // Reads what the widget shows of `state`, which subscribes the effect to it.
  virtual void OnState(const detail::ImageState* state) = 0;

 private:
  Signal<ImageSource> source_{ImageSource()};
  const std::shared_ptr<ShownPicture> shown_ = std::make_shared<ShownPicture>();
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> source_effect_;
  std::optional<Effect> state_effect_;
};

class ImageWidget final : public SourceWidget {
 public:
  ImageWidget(Prop<ImageSource> source, ImageOptions options)
      : size_(options.size),
        width_(options.width),
        height_(options.height),
        fit_(options.fit),
        zoom_(std::max(options.zoom, 0.0F)),
        horizontal_(options.horizontal),
        vertical_(options.vertical),
        radius_(options.radius) {
    Follow(alt_effect_, std::move(options.alt), [this](std::string value) {
      if (value != alt_) {
        alt_ = std::move(value);
        prepared_.reset();
        if (failed_) {
          RequestLayout();
        }
        AccessibleChanged();
      }
    });
    Follow(animated_effect_, std::move(options.animated), [this](bool value) {
      if (value != animated_) {
        animated_ = value;
        player_.reset();
        RequestPaint();
      }
    });
    Show(std::move(source));
  }

  void Paint(Painter& painter) override {
    detail::ImageState* const source = state();
    if (source == nullptr) {
      return;
    }
    Load(*source, painter);
    MayLetGo();
    if (bitmap() && natural_) {
      painter.PushClip(bounds(), {});
      // At its own size the pixels of the picture are those of the screen, if it is on whole ones.
      const Rect place = fit_ == Fit::kOwnSize ? painter.Snapped(Place()) : Place();
      // What is seen of the picture gets the corners: the bounds, unless it is smaller.
      painter.DrawPicture(bitmap(), place, {},
                          {.rect = Intersect(place, bounds()), .radius = radius_});
      painter.PopClip();
    } else if (failed_ && layout_) {
      const Rect place = Centered(bounds(), layout_->size());
      painter.PushClip(bounds(), {});
      painter.DrawText(*layout_, {.x = place.x, .y = place.y}, painter.theme().placeholder);
      painter.PopClip();
    }
  }

  void Describe(AccessibleNode& node) const override { node.name = alt_; }

 protected:
  Size OnMeasure(const Constraints& constraints, LayoutContext& context) override {
    if (size_) {
      return *size_;
    }
    if (const std::optional<Size> wanted = WantedSize()) {
      if (wanted->width <= constraints.max.width) {
        return *wanted;
      }
      return {.width = constraints.max.width,
              .height = wanted->height * (constraints.max.width / wanted->width)};
    }
    // Without a picture there is only the alt text to make room for.
    std::optional<float> width;
    const float room = std::min(width_.value_or(kUnbounded), constraints.max.width);
    if (std::isfinite(room)) {
      width = room;
    }
    Wrap(width, context);
    const Size text = layout_ ? layout_->size() : Size{};
    return {.width = width_ ? room : text.width, .height = height_.value_or(text.height)};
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

  void OnOtherSource() override {
    asked_.reset();
    player_.reset();
  }

  void OnState(const detail::ImageState* state) override {
    const std::optional<PixelSize> natural =
      state != nullptr ? state->natural_size() : std::nullopt;
    const bool failed = state != nullptr && state->failed();
    const bool by_picture = !size_ && !(width_ && height_);
    if ((natural != natural_ && by_picture) || failed != failed_) {
      RequestLayout();
    } else {
      RequestPaint();
    }
    natural_ = natural;
    failed_ = failed;
  }

 private:
  // Returns the size without a limit, or nothing if that is up to a picture that is not known.
  std::optional<Size> WantedSize() const {
    if (width_ && height_) {
      return Size{.width = *width_, .height = *height_};
    }
    // The size may be known of an image whose pixels are broken.
    if (!natural_ || (failed_ && !bitmap())) {
      return std::nullopt;
    }
    const Size natural{.width = static_cast<float>(natural_->width),
                       .height = static_cast<float>(natural_->height)};
    if (width_) {
      return Size{.width = *width_, .height = natural.height * (*width_ / natural.width)};
    }
    if (height_) {
      return Size{.width = natural.width * (*height_ / natural.height), .height = *height_};
    }
    return natural;
  }

  // Asks for the bitmap of the size that is shown, and takes it once it is there.
  void Load(detail::ImageState& state, const Painter& painter) {
    if (!natural_ && (fit_ == Fit::kOwnSize || (!size_ && !(width_ && height_)))) {
      // The layout, or the size to decode it at, needs to know first how large it is.
      Request(state, {.measure = true});
      return;
    }
    PixelSize wanted = Pixels(painter.Snapped(bounds()), painter.scale());
    if (wanted.width == 0 || wanted.height == 0) {
      return;
    }
    if (fit_ == Fit::kOwnSize) {
      wanted = AtMostOwn(Pixels(painter.Snapped(Place()), painter.scale()));
      if (wanted.width == 0 || wanted.height == 0) {
        return;
      }
    }
    if (wanted != wanted_) {
      wanted_ = wanted;
      changed_at_ = painter.now();
    }
    // Until the new size is still, the old bitmap is stretched.
    if (!asked_ || painter.now() - changed_at_ >= kSettle) {
      asked_ = wanted;
    } else if (wanted != asked_ && painter.now() >= wake_) {
      // A timer cannot be taken back, so there is one at a time.
      wake_ = changed_at_ + kSettle;
      RequestPaintAt(wake_);
    }
    const DecodeRequest request{.size = asked_, .cover = fit_ != Fit::kContain};
    if (!animated_ || !Play(state, request, painter)) {
      // Of an animated image, its first frame. The one that was played last stays until it is
      // there.
      Request(state, request);
    }
  }

  // Takes the frame of an animated image that is shown now. Returns false if the source is not
  // animated, or its player has no frame to give, so that the still image is to be asked for.
  bool Play(const detail::ImageState& state, const DecodeRequest& request, const Painter& painter) {
    const detail::UntrackedScope untracked;
    if (!player_) {
      if (!state.animated()) {
        return false;
      }
      player_ =
        std::make_shared<detail::AnimationPlayer>(state.input(), [this] { RequestPaint(); });
    }
    detail::AnimationPlayer::Step step = player_->Advance(
      painter.now(), request, [this](std::unique_ptr<detail::Job> job) { RunJob(std::move(job)); });
    if (step.wake) {
      RequestPaintAt(*step.wake);
    }
    if (step.bitmap) {
      Take(std::move(step.bitmap));
      return true;
    }
    if (player_->gave_up()) {
      return false;
    }
    // The first frame is on its way, and is what a still image would show, so none is asked for.
    // One that was asked for before is shown.
    TakeArrived();
    return true;
  }

  // Where the picture goes, which for kCover and kOwnSize may reach past the bounds.
  Rect Place() const {
    if (fit_ == Fit::kFill) {
      return bounds();
    }
    const float across = bounds().width / static_cast<float>(natural_->width);
    const float down = bounds().height / static_cast<float>(natural_->height);
    float factor = zoom_;
    if (fit_ != Fit::kOwnSize) {
      factor = fit_ == Fit::kContain ? std::min(across, down) : std::max(across, down);
    }
    const Size size{.width = static_cast<float>(natural_->width) * factor,
                    .height = static_cast<float>(natural_->height) * factor};
    return {.x = bounds().x + OffsetOf(horizontal_, bounds().width - size.width),
            .y = bounds().y + OffsetOf(vertical_, bounds().height - size.height),
            .width = size.width,
            .height = size.height};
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
    layout_ = prepared_->Wrap(width, {.max_lines = 1});
  }

  const std::optional<Size> size_;
  const std::optional<float> width_;
  const std::optional<float> height_;
  const Fit fit_;
  const float zoom_;
  const Align horizontal_;
  const Align vertical_;
  const float radius_;
  std::string alt_;
  std::optional<PixelSize> natural_;  // Of the source, once it is known.
  bool failed_ = false;
  std::optional<PixelSize> wanted_;                   // The size in the last Paint.
  std::optional<PixelSize> asked_;                    // What the source was last asked for.
  std::chrono::steady_clock::time_point changed_at_;  // When wanted_ last changed.
  std::chrono::steady_clock::time_point wake_{};      // Of the latest RequestPaintAt.
  std::optional<PreparedText> prepared_;              // Of alt_.
  std::optional<TextLayout> layout_;
  bool animated_ = true;  // As the app says, also of a source that is not.
  // Of an animated source, from when it is first painted.
  std::shared_ptr<detail::AnimationPlayer> player_;
  // Last, so that they stop before what they write to is destroyed.
  std::optional<Effect> alt_effect_;
  std::optional<Effect> animated_effect_;
};

class IconWidget final : public SourceWidget {
 public:
  IconWidget(Prop<ImageSource> source, IconOptions options) : size_(options.size) {
    name_.Start(*this, std::move(options.accessible_name));
    FollowColor(*this, color_effect_, std::move(options.color), color_);
    Show(std::move(source));
  }

  void Paint(Painter& painter) override {
    detail::ImageState* const source = state();
    if (source == nullptr) {
      return;
    }
    const Rect square = painter.Snapped(Centered(bounds(), {.width = size_, .height = size_}));
    const PixelSize box = Pixels(square, painter.scale());
    if (box.width == 0 || box.height == 0) {
      return;
    }
    Request(*source, {.size = box, .mask = true});
    if (!bitmap()) {
      return;
    }
    // The size of the mask, unless that is a halved PNG or one for another scale.
    const PixelSize shown = FittedSize(bitmap()->size(), box);
    const auto middle = [&](uint32_t space, uint32_t side) {
      const uint32_t before = (space - std::min(side, space)) / 2;
      return static_cast<float>(before) / painter.scale();
    };
    painter.DrawPicture(bitmap(),
                        {.x = square.x + middle(box.width, shown.width),
                         .y = square.y + middle(box.height, shown.height),
                         .width = static_cast<float>(shown.width) / painter.scale(),
                         .height = static_cast<float>(shown.height) / painter.scale()},
                        color_ ? ResolveMark(painter.theme(), *color_) : painter.text_color());
  }

  void Describe(AccessibleNode& node) const override { node.name = name_.text(); }

 protected:
  Size OnMeasure(const Constraints& /*constraints*/, LayoutContext& /*context*/) override {
    return {.width = size_, .height = size_};
  }

  void OnState(const detail::ImageState* state) override {
    if (state != nullptr) {
      // Only to subscribe: any change of the source may bring the mask.
      static_cast<void>(state->failed());
    }
    RequestPaint();
  }

 private:
  const float size_;
  std::optional<ThemedColor> color_;  // The one of the app; without it, that of the text.
  AccessibleName name_;
  // Last, so that it stops before what it writes to is destroyed.
  std::optional<Effect> color_effect_;
};

}  // namespace

Element Image(Prop<ImageSource> source, ImageOptions options) {
  return Element(std::make_unique<ImageWidget>(std::move(source), std::move(options)));
}

Element Icon(Prop<ImageSource> source, IconOptions options) {
  return Element(std::make_unique<IconWidget>(std::move(source), std::move(options)));
}

}  // namespace mimikit
