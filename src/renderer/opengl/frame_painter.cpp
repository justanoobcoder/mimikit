#include "renderer/opengl/frame_painter.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

#include <GLES3/gl3.h>

#include "renderer/opengl/shaders.hpp"

namespace mimikit {
namespace {

// Layers are kept for this many frames without them, as another window may draw between those of a
// fade, and for this many sizes: one that is resized during a fade has a new one each frame.
constexpr int kKeepLayers = 30;
constexpr std::size_t kLayerSizes = 2;

// In the order of `ProgramIndex`.
constexpr std::array<QuadSource, 4> kShaders = {{
  {kRectVertex, kRectFragment, sizeof(RectInstance), kRectFields},
  {kStrokeVertex, kStrokeFragment, sizeof(StrokeInstance), kStrokeFields},
  {kGlyphVertex, kGlyphFragment, sizeof(GlyphInstance), kGlyphFields},
  {kPictureVertex, kPictureFragment, sizeof(PictureInstance), kPictureFields},
}};

std::size_t ProgramIndex(DrawBatchKind kind) {
  switch (kind) {
    case DrawBatchKind::kRect:
      return 0;
    case DrawBatchKind::kStroke:
      return 1;
    case DrawBatchKind::kCoverageGlyph:
    case DrawBatchKind::kColorGlyph:
      return 2;
    case DrawBatchKind::kPicture:
    case DrawBatchKind::kGroupStart:
    case DrawBatchKind::kGroupEnd:  // Draws its layer.
      return 3;
  }
  std::unreachable();
}

}  // namespace

std::expected<const QuadProgram*, Error> FramePainter::Program(DrawBatchKind kind) {
  const std::size_t index = ProgramIndex(kind);
  std::optional<QuadProgram>& program = programs_[index];
  if (!program) {
    auto created = QuadProgram::Create(kShaders[index]);
    if (!created) {
      return std::unexpected(created.error());
    }
    program = std::move(*created);
  }
  return &*program;
}

std::expected<void, Error> FramePainter::UploadInstances() {
  const std::pair<DrawBatchKind, std::span<const std::byte>> instances[] = {
    {DrawBatchKind::kRect, std::as_bytes(std::span(list_.rects))},
    {DrawBatchKind::kStroke, std::as_bytes(std::span(list_.strokes))},
    {DrawBatchKind::kCoverageGlyph, std::as_bytes(std::span(list_.glyphs))},
    {DrawBatchKind::kPicture, std::as_bytes(std::span(list_.pictures))},
  };
  for (const auto& [kind, bytes] : instances) {
    if (bytes.empty()) {
      continue;
    }
    auto program = Program(kind);
    if (!program) {
      return std::unexpected(program.error());
    }
    (*program)->Upload(bytes);
  }
  return {};
}

auto FramePainter::PrepareLayers(PixelSize size)
  -> std::expected<const std::vector<Layer>*, Error> {
  for (LayerSet& set : layers_) {
    ++set.unused;
  }
  if (std::erase_if(layers_, [](const LayerSet& set) { return set.unused > kKeepLayers; }) > 0) {
    layers_destroyed_ = true;
  }
  if (list_.layers == 0) {
    return nullptr;
  }
  auto set = std::ranges::find(layers_, size, &LayerSet::size);
  if (set == layers_.end()) {
    if (layers_.size() == kLayerSizes) {
      layers_.erase(std::ranges::max_element(layers_, {}, &LayerSet::unused));
      layers_destroyed_ = true;
    }
    set = layers_.insert(layers_.end(), {.size = size});
  }
  set->unused = 0;
  while (set->layers.size() < list_.layers) {
    auto texture = CreateTexture(size, true, GL_LINEAR);
    if (!texture) {
      return std::unexpected(texture.error());
    }
    auto framebuffer = MakeGl<UniqueFramebuffer>(glGenFramebuffers);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer.get());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture->get(), 0);
    set->layers.push_back({.texture = std::move(*texture), .framebuffer = std::move(framebuffer)});
  }
  return &set->layers;
}

void FramePainter::ReleaseUnused() {
  const bool had_layers = !layers_.empty();
  layers_.clear();
  const bool layers = std::exchange(layers_destroyed_, false) || had_layers;
  if (const bool pictures = pictures_.ReleaseUnused(); pictures || layers) {
    glFinish();
  }
}

std::expected<void, Error> FramePainter::Paint(const Frame& frame, bool window) {
  pictures_.Collect();
  if (auto built = BuildDrawList(frame, atlas_, pictures_, list_); !built) {
    return built;
  }
  atlas_.Upload();
  if (auto uploaded = UploadInstances(); !uploaded) {
    return uploaded;
  }
  GLint target = 0;
  if (list_.layers > 0) {
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &target);
  }
  const auto prepared = PrepareLayers(frame.pixel_size);
  if (list_.layers > 0) {
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(target));
  }
  if (!prepared) {
    return std::unexpected(prepared.error());
  }
  const std::vector<Layer>* const layers = *prepared;
  const auto width = static_cast<GLsizei>(frame.pixel_size.width);
  const auto height = static_cast<GLsizei>(frame.pixel_size.height);
  glViewport(0, 0, width, height);
  glScissor(0, 0, width, height);
  const std::array<float, 4> background = Premultiply(frame.background);
  glClearColor(background[0], background[1], background[2], background[3]);
  glClear(GL_COLOR_BUFFER_BIT);
  const QuadProgram* bound = nullptr;
  bool upside_down = window;  // A layer is as an image.
  for (const DrawBatch& batch : list_.batches) {
    const bool starts = batch.kind == DrawBatchKind::kGroupStart;
    if (starts || batch.kind == DrawBatchKind::kGroupEnd) {
      // The layer, or what the group is in: the target or the layer of another.
      const bool to_target = !starts && batch.layer == 0;
      glBindFramebuffer(GL_FRAMEBUFFER,
                        to_target
                          ? static_cast<GLuint>(target)
                          : (*layers)[starts ? batch.layer : batch.layer - 1].framebuffer.get());
      upside_down = to_target && window;
      bound = nullptr;
    }
    const PixelArea& area = batch.clip.scissor;
    const uint32_t bottom = frame.pixel_size.height - area.y - area.height;
    glScissor(static_cast<GLint>(area.x), static_cast<GLint>(upside_down ? bottom : area.y),
              static_cast<GLsizei>(area.width), static_cast<GLsizei>(area.height));
    if (starts) {
      glClearColor(0, 0, 0, 0);
      glClear(GL_COLOR_BUFFER_BIT);
      continue;
    }
    const QuadProgram* program = &*programs_[ProgramIndex(batch.kind)];
    if (program != bound) {
      program->Bind(frame.pixel_size, upside_down);
      bound = program;
    }
    program->SetRoundClip(batch.clip);
    GLuint texture = 0;
    if (batch.kind == DrawBatchKind::kPicture) {
      texture = pictures_.texture(batch.picture);
    } else if (batch.kind == DrawBatchKind::kGroupEnd) {
      texture = (*layers)[batch.layer].texture.get();
    } else if (batch.kind == DrawBatchKind::kCoverageGlyph ||
               batch.kind == DrawBatchKind::kColorGlyph) {
      texture = atlas_.texture(batch.kind == DrawBatchKind::kColorGlyph);
    }
    program->Draw(batch.first, batch.count, texture);
  }
  return CheckGl("drawing a frame");
}

}  // namespace mimikit
