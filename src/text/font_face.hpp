#ifndef MIMIKIT_TEXT_FONT_FACE_HPP_
#define MIMIKIT_TEXT_FONT_FACE_HPP_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace mimikit {

// The value of one axis of a variable font. The tag is big-endian, as in the file: 'wght' is
// 0x77676874.
struct FontVariation {
  uint32_t tag = 0;
  float value = 0;

  bool operator==(const FontVariation&) const = default;
};

// Which face a font file provides.
struct FontFaceOptions {
  int collection_index = 0;  // The face inside a .ttc file.
  int named_instance = 0;    // A preset of a variable font, counted from 1; 0 for none.
  std::vector<FontVariation> variations{};  // Applied over the named instance.
  std::string name{};                       // For error messages, such as the file's path.
};

// A font file in memory and the face to use from it. Immutable, so any thread may read it without a
// lock: the UI thread shapes with it while the render thread rasterizes. Each of them keeps its own
// library objects (HarfBuzz, FreeType) for it.
//
// Shared, because frames and the caches of both threads use a face for as long as they need it.
class FontFace {
 public:
  // `data` must stay valid and unchanged until `release` runs, which happens on whichever thread
  // drops the last reference. The contents are not checked here.
  static std::shared_ptr<const FontFace> Create(std::span<const std::byte> data,
                                                std::move_only_function<void()> release,
                                                FontFaceOptions options);
  FontFace(const FontFace&) = delete;
  FontFace& operator=(const FontFace&) = delete;
  ~FontFace();

  // Unique within the process and never reused, so it can be a cache key.
  uint64_t id() const { return id_; }
  std::span<const std::byte> data() const { return data_; }
  const FontFaceOptions& options() const { return options_; }

 private:
  FontFace(std::span<const std::byte> data, std::move_only_function<void()> release,
           FontFaceOptions options);

  uint64_t id_;
  std::span<const std::byte> data_;
  std::move_only_function<void()> release_;
  FontFaceOptions options_;
};

}  // namespace mimikit

#endif  // MIMIKIT_TEXT_FONT_FACE_HPP_
