#ifndef MIMIKIT_RENDERER_OPENGL_HANDLE_HPP_
#define MIMIKIT_RENDERER_OPENGL_HANDLE_HPP_

#include <utility>

#include <GLES3/gl3.h>

namespace mimikit {

// Owns an OpenGL object, which `Delete` takes; 0 is none. The context must be current when it is
// destroyed. The driver keeps what a frame in flight still uses.
template <auto Delete>
class GlHandle {
 public:
  GlHandle() = default;
  explicit GlHandle(GLuint name) : name_(name) {}
  GlHandle(GlHandle&& other) noexcept : name_(std::exchange(other.name_, 0)) {}
  GlHandle& operator=(GlHandle&& other) noexcept {
    std::swap(name_, other.name_);
    return *this;
  }
  GlHandle(const GlHandle&) = delete;
  GlHandle& operator=(const GlHandle&) = delete;
  ~GlHandle() {
    if (name_ != 0) {
      Delete(name_);
    }
  }

  GLuint get() const { return name_; }

 private:
  GLuint name_ = 0;
};

// Those that OpenGL deletes in arrays.
inline void DeleteTexture(GLuint name) { glDeleteTextures(1, &name); }
inline void DeleteBuffer(GLuint name) { glDeleteBuffers(1, &name); }
inline void DeleteVertexArray(GLuint name) { glDeleteVertexArrays(1, &name); }
inline void DeleteFramebuffer(GLuint name) { glDeleteFramebuffers(1, &name); }
inline void DeleteRenderbuffer(GLuint name) { glDeleteRenderbuffers(1, &name); }

using UniqueTexture = GlHandle<&DeleteTexture>;
using UniqueBuffer = GlHandle<&DeleteBuffer>;
using UniqueVertexArray = GlHandle<&DeleteVertexArray>;
using UniqueFramebuffer = GlHandle<&DeleteFramebuffer>;
using UniqueRenderbuffer = GlHandle<&DeleteRenderbuffer>;
using UniqueShader = GlHandle<&glDeleteShader>;
using UniqueProgram = GlHandle<&glDeleteProgram>;

// Makes one object with a function such as `glGenTextures`.
template <typename Handle, typename Generate>
Handle MakeGl(Generate generate) {
  GLuint name = 0;
  generate(1, &name);
  return Handle(name);
}

}  // namespace mimikit

#endif  // MIMIKIT_RENDERER_OPENGL_HANDLE_HPP_
