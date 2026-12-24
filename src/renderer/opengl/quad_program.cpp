#include "renderer/opengl/quad_program.hpp"

#include <array>
#include <string>
#include <utility>

#include "renderer/opengl/context.hpp"
#include "renderer/opengl/shaders.hpp"

namespace mimikit {
namespace {

std::expected<UniqueShader, Error> Compile(GLenum type, const char* header, const char* source) {
  UniqueShader shader(glCreateShader(type));
  const std::array<const char*, 2> parts = {header, source};
  glShaderSource(shader.get(), parts.size(), parts.data(), nullptr);
  glCompileShader(shader.get());
  GLint compiled = GL_FALSE;
  glGetShaderiv(shader.get(), GL_COMPILE_STATUS, &compiled);
  if (compiled != GL_TRUE) {
    std::array<GLchar, 1024> log{};
    glGetShaderInfoLog(shader.get(), log.size(), nullptr, log.data());
    return std::unexpected(Error{"cannot compile a shader: " + std::string(log.data())});
  }
  return shader;
}

}  // namespace

std::expected<QuadProgram, Error> QuadProgram::Create(const QuadSource& shaders) {
  auto vertex = Compile(GL_VERTEX_SHADER, kVertexHeader, shaders.vertex);
  if (!vertex) {
    return std::unexpected(vertex.error());
  }
  auto fragment = Compile(GL_FRAGMENT_SHADER, kFragmentHeader, shaders.fragment);
  if (!fragment) {
    return std::unexpected(fragment.error());
  }
  QuadProgram self;
  self.program_ = UniqueProgram(glCreateProgram());
  const GLuint program = self.program_.get();
  glAttachShader(program, vertex->get());
  glAttachShader(program, fragment->get());
  glLinkProgram(program);
  GLint linked = GL_FALSE;
  glGetProgramiv(program, GL_LINK_STATUS, &linked);
  if (linked != GL_TRUE) {
    std::array<GLchar, 1024> log{};
    glGetProgramInfoLog(program, log.size(), nullptr, log.data());
    return std::unexpected(Error{"cannot link a shader: " + std::string(log.data())});
  }
  // The sampler reads texture unit 0, the default.
  self.viewport_ = glGetUniformLocation(program, "viewport");
  self.flip_ = glGetUniformLocation(program, "flip");
  self.stride_ = shaders.stride;
  self.attributes_ = shaders.attributes;
  self.instances_ = MakeGl<UniqueBuffer>(glGenBuffers);
  self.vertex_array_ = MakeGl<UniqueVertexArray>(glGenVertexArrays);
  glBindVertexArray(self.vertex_array_.get());
  for (GLuint location = 0; location < self.attributes_.size(); ++location) {
    glEnableVertexAttribArray(location);
    glVertexAttribDivisor(location, 1);
  }
  if (auto made = CheckGl("creating a shader program"); !made) {
    return std::unexpected(made.error());
  }
  return self;
}

void QuadProgram::Upload(std::span<const std::byte> instances) const {
  glBindBuffer(GL_ARRAY_BUFFER, instances_.get());
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(instances.size()), instances.data(),
               GL_STREAM_DRAW);
}

void QuadProgram::Bind(PixelSize viewport, bool window) const {
  glUseProgram(program_.get());
  glUniform2f(viewport_, static_cast<float>(viewport.width), static_cast<float>(viewport.height));
  glUniform1f(flip_, window ? -1.0F : 1.0F);
  glBindVertexArray(vertex_array_.get());
  glBindBuffer(GL_ARRAY_BUFFER, instances_.get());
}

void QuadProgram::Draw(uint32_t first, uint32_t count, GLuint texture) const {
  // OpenGL ES cannot start at an instance, so the inputs do.
  const std::size_t start = first * stride_;
  for (GLuint location = 0; location < attributes_.size(); ++location) {
    const QuadAttribute& attribute = attributes_[location];
    glVertexAttribPointer(
      location, attribute.floats, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(stride_),
      // NOLINTNEXTLINE(performance-no-int-to-ptr): OpenGL takes an offset as a pointer.
      reinterpret_cast<const void*>(start + attribute.offset));
  }
  if (texture != 0) {
    glBindTexture(GL_TEXTURE_2D, texture);
  }
  glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(count));
}

}  // namespace mimikit
