#ifndef MIMIKIT_IMAGE_HPP_
#define MIMIKIT_IMAGE_HPP_

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace mimikit {

namespace detail {
class ImageState;
}  // namespace detail

// Where an image comes from: a PNG, JPEG, GIF, WebP or SVG, told apart by its content. Of an
// animated GIF or WebP an Image plays the frames, an Icon shows the first one. In an SVG, text,
// images, patterns, markers, filters and blend modes are not drawn.
//
// A cheap handle like Signal, of the UI thread only: copies share what has been decoded. Making one
// reads nothing; the file or the bytes are decoded on a worker when a widget first shows them, and
// a failure is not tried again. == compares which source it is, not what it holds, so that it
// works in a Signal or a Prop: two calls of File with one path are different sources.
class ImageSource {
 public:
  // An empty source, which shows nothing.
  ImageSource() = default;
  // The regular file at `path`, of at most 64 MiB.
  static ImageSource File(std::string path);
  // The content of an image file, taken over.
  static ImageSource Bytes(std::vector<std::byte> data);
  // The same, copied from characters, as for an SVG in a string literal.
  static ImageSource Bytes(std::string_view data);

  bool operator==(const ImageSource&) const = default;

  // For the widgets of the library; null for an empty source.
  detail::ImageState* state() const { return state_.get(); }

 private:
  explicit ImageSource(std::shared_ptr<detail::ImageState> state);

  std::shared_ptr<detail::ImageState> state_;
};

}  // namespace mimikit

#endif  // MIMIKIT_IMAGE_HPP_
