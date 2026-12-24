#include "renderer/opengl/frame_painter.hpp"

#include <cstddef>
#include <span>
#include <utility>

#include <GLES3/gl3.h>

#include "renderer/opengl/shaders.hpp"

namespace mimikit {
namespace {

constexpr std::array<QuadAttribute, 8> kRectAttributes = {{
  {4, offsetof(RectInstance, rect)},
  {4, offsetof(RectInstance, fill)},
  {4, offsetof(RectInstance, border_color)},
  {4, offsetof(RectInstance, radii)},
  {4, offsetof(RectInstance, fill_end)},
  {1, offsetof(RectInstance, border_width)},
  {1, offsetof(RectInstance, fill_across)},
  {1, offsetof(RectInstance, blur)},
}};
constexpr std::array<QuadAttribute, 3> kStrokeAttributes = {{
  {4, offsetof(StrokeInstance, ends)},
  {4, offsetof(StrokeInstance, color)},
  {1, offsetof(StrokeInstance, radius)},
}};
constexpr std::array<QuadAttribute, 4> kGlyphAttributes = {{
  {2, offsetof(GlyphInstance, position)},
  {2, offsetof(GlyphInstance, size)},
  {2, offsetof(GlyphInstance, texel)},
  {4, offsetof(GlyphInstance, tint)},
}};
constexpr std::array<QuadAttribute, 5> kPictureAttributes = {{
  {2, offsetof(PictureInstance, position)},
  {2, offsetof(PictureInstance, size)},
  {4, offsetof(PictureInstance, tint)},
  {4, offsetof(PictureInstance, clip)},
  {1, offsetof(PictureInstance, radius)},
}};

// In the order of `ProgramIndex`.
constexpr std::array<QuadSource, 4> kShaders = {{
  {kRectVertex, kRectFragment, sizeof(RectInstance), kRectAttributes},
  {kStrokeVertex, kStrokeFragment, sizeof(StrokeInstance), kStrokeAttributes},
  {kGlyphVertex, kGlyphFragment, sizeof(GlyphInstance), kGlyphAttributes},
  {kPictureVertex, kPictureFragment, sizeof(PictureInstance), kPictureAttributes},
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

std::expected<void, Error> FramePainter::Paint(const Frame& frame, bool window) {
  pictures_.Collect();
  if (auto built = BuildDrawList(frame, atlas_, pictures_, list_); !built) {
    return built;
  }
  atlas_.Upload();
  if (auto uploaded = UploadInstances(); !uploaded) {
    return uploaded;
  }
  const auto width = static_cast<GLsizei>(frame.pixel_size.width);
  const auto height = static_cast<GLsizei>(frame.pixel_size.height);
  glViewport(0, 0, width, height);
  glScissor(0, 0, width, height);
  const std::array<float, 4> background = Premultiply(frame.background);
  glClearColor(background[0], background[1], background[2], background[3]);
  glClear(GL_COLOR_BUFFER_BIT);
  const QuadProgram* bound = nullptr;
  for (const DrawBatch& batch : list_.batches) {
    const QuadProgram* program = &*programs_[ProgramIndex(batch.kind)];
    if (program != bound) {
      program->Bind(frame.pixel_size, window);
      bound = program;
    }
    const PixelArea& area = batch.scissor;
    const uint32_t bottom = frame.pixel_size.height - area.y - area.height;
    glScissor(static_cast<GLint>(area.x), static_cast<GLint>(window ? bottom : area.y),
              static_cast<GLsizei>(area.width), static_cast<GLsizei>(area.height));
    GLuint texture = 0;
    if (batch.kind == DrawBatchKind::kPicture) {
      texture = pictures_.texture(batch.picture);
    } else if (batch.kind == DrawBatchKind::kCoverageGlyph ||
               batch.kind == DrawBatchKind::kColorGlyph) {
      texture = atlas_.texture(batch.kind == DrawBatchKind::kColorGlyph);
    }
    program->Draw(batch.first, batch.count, texture);
  }
  return CheckGl("drawing a frame");
}

}  // namespace mimikit
