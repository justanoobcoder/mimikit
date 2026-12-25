#ifndef MIMIKIT_RENDERER_OPENGL_QUAD_PROGRAM_HPP_
#define MIMIKIT_RENDERER_OPENGL_QUAD_PROGRAM_HPP_

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

#include <GLES3/gl3.h>

#include "mimikit/error.hpp"
#include "renderer/draw_list.hpp"
#include "renderer/opengl/handle.hpp"
#include "scene/frame.hpp"

namespace mimikit {

// What differs between the programs that draw instanced quads.
struct QuadSource {
  const char* vertex = nullptr;  // Without the headers.
  const char* fragment = nullptr;
  std::size_t stride = 0;                   // Bytes per instance.
  std::span<const InstanceField> fields{};  // Must outlive the program.
};

// Draws quads, one per instance, into the current framebuffer.
class QuadProgram {
 public:
  static std::expected<QuadProgram, Error> Create(const QuadSource& shaders);

  // Replaces the instances. Frames in flight keep the old ones.
  void Upload(std::span<const std::byte> instances) const;

  // Has the next draws use this program, on a window or on an image that is read back.
  void Bind(PixelSize viewport, bool window) const;

  // Limits the next draws to the round corners of `clip`; the scissor is left to the caller. The
  // program must be bound.
  void SetRoundClip(const BatchClip& clip) const;

  // Draws some of the instances. The program must be bound, and `texture` be 0 if it reads none.
  void Draw(uint32_t first, uint32_t count, GLuint texture) const;

 private:
  QuadProgram() = default;

  std::size_t stride_ = 0;
  std::span<const InstanceField> fields_;
  UniqueProgram program_;
  UniqueVertexArray vertex_array_;
  UniqueBuffer instances_;
  GLint viewport_ = -1;
  GLint flip_ = -1;
  GLint clip_rect_ = -1;
  GLint clip_radii_ = -1;
};

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_OPENGL_QUAD_PROGRAM_HPP_
