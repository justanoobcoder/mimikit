#include "renderer/opengl/context.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>
#include <vector>

#include <EGL/eglext.h>

namespace mimikit {
namespace {

bool HasWord(std::string_view words, std::string_view word) {
  for (std::size_t start = 0; start < words.size();) {
    const std::size_t end = std::min(words.find(' ', start), words.size());
    if (words.substr(start, end - start) == word) {
      return true;
    }
    start = end + 1;
  }
  return false;
}

std::string_view GlString(GLenum name) {
  const GLubyte* text = glGetString(name);
  return text != nullptr ? reinterpret_cast<const char*>(text) : "";
}

// Mesa's renderers for the CPU. One that runs on top of Vulkan names its device too.
bool IsSoftware(std::string_view renderer) {
  constexpr std::array<std::string_view, 2> kNames = {"llvmpipe", "softpipe"};
  return std::ranges::any_of(kNames,
                             [renderer](std::string_view name) { return renderer.contains(name); });
}

void GL_APIENTRY HandleMessage(GLenum /*source*/, GLenum type, GLuint /*id*/, GLenum /*severity*/,
                               GLsizei length, const GLchar* message, const void* data) {
  // The others are hints on speed and notes of the driver.
  if (type != GL_DEBUG_TYPE_ERROR_KHR && type != GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR_KHR) {
    return;
  }
  const auto& options = *static_cast<const OpenGlRendererOptions*>(data);
  if (options.on_validation_message) {
    options.on_validation_message(length < 0 ? std::string_view(message)
                                             : std::string_view(message, length));
  }
}

}  // namespace

std::unexpected<Error> FailEgl(std::string_view function) {
  return std::unexpected(Error{std::format("{} failed: EGL error {:#x}", function, eglGetError())});
}

std::expected<void, Error> CheckGl(std::string_view what) {
  const GLenum first = glGetError();
  if (first == GL_NO_ERROR) {
    return {};
  }
  // There may be one for each part of the driver, and a lost context may report them without an
  // end.
  for (int i = 0; i < 8 && glGetError() != GL_NO_ERROR; ++i) {
  }
  return std::unexpected(Error{std::format("{} failed: OpenGL error {:#x}", what, first)});
}

std::expected<std::unique_ptr<OpenGlContext>, Error> OpenGlContext::Create(
  OpenGlRendererOptions options) {
  std::unique_ptr<OpenGlContext> self(new OpenGlContext(std::move(options)));
  if (auto connected = self->Connect(); !connected) {
    return std::unexpected(connected.error());
  }
  if (auto chosen = self->ChooseConfig(); !chosen) {
    return std::unexpected(chosen.error());
  }
  if (auto created = self->CreateContext(); !created) {
    return std::unexpected(created.error());
  }
  return self;
}

OpenGlContext::~OpenGlContext() {
  if (display_ == EGL_NO_DISPLAY) {
    return;
  }
  // Failures are dropped, as nothing is left to do about them.
  static_cast<void>(eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT));
  if (context_ != EGL_NO_CONTEXT) {
    static_cast<void>(eglDestroyContext(display_, context_));
  }
  static_cast<void>(eglTerminate(display_));
  static_cast<void>(eglReleaseThread());
}

std::expected<void, Error> OpenGlContext::Connect() {
  const EGLenum platform =
    options_.display != nullptr ? EGL_PLATFORM_WAYLAND_KHR : EGL_PLATFORM_SURFACELESS_MESA;
  void* native = options_.display != nullptr ? options_.display : EGL_DEFAULT_DISPLAY;
  EGLDisplay display = eglGetPlatformDisplay(platform, native, nullptr);
  if (display == EGL_NO_DISPLAY) {
    return FailEgl("eglGetPlatformDisplay");
  }
  if (eglInitialize(display, nullptr, nullptr) != EGL_TRUE) {
    return FailEgl("eglInitialize");
  }
  display_ = display;
  const char* extensions = eglQueryString(display_, EGL_EXTENSIONS);
  if (extensions == nullptr || !HasWord(extensions, "EGL_KHR_surfaceless_context")) {
    return std::unexpected(Error{"EGL has no contexts without a surface"});
  }
  if (eglBindAPI(EGL_OPENGL_ES_API) != EGL_TRUE) {
    return FailEgl("eglBindAPI");
  }
  return {};
}

std::expected<void, Error> OpenGlContext::ChooseConfig() {
  const std::array<EGLint, 13> wanted = {
    EGL_SURFACE_TYPE,
    options_.display != nullptr ? EGL_WINDOW_BIT : 0,
    EGL_RENDERABLE_TYPE,
    EGL_OPENGL_ES3_BIT,
    EGL_RED_SIZE,
    8,
    EGL_GREEN_SIZE,
    8,
    EGL_BLUE_SIZE,
    8,
    EGL_ALPHA_SIZE,
    8,
    EGL_NONE,
  };
  EGLint count = 0;
  if (eglChooseConfig(display_, wanted.data(), nullptr, 0, &count) != EGL_TRUE) {
    return FailEgl("eglChooseConfig");
  }
  std::vector<EGLConfig> configs(count);
  if (eglChooseConfig(display_, wanted.data(), configs.data(), count, &count) != EGL_TRUE) {
    return FailEgl("eglChooseConfig");
  }
  configs.resize(count);
  // The sizes are lower limits, and deeper formats come first.
  const auto found = std::ranges::find_if(configs, [this](EGLConfig config) {
    return std::ranges::all_of(
      std::array{EGL_RED_SIZE, EGL_GREEN_SIZE, EGL_BLUE_SIZE, EGL_ALPHA_SIZE},
      [this, config](EGLint channel) {
        EGLint bits = 0;
        return eglGetConfigAttrib(display_, config, channel, &bits) == EGL_TRUE && bits == 8;
      });
  });
  if (found == configs.end()) {
    return std::unexpected(Error{"no device supports OpenGL ES 3.0 with 8 bits a channel"});
  }
  config_ = *found;
  return {};
}

std::expected<void, Error> OpenGlContext::CreateContext() {
  std::vector<EGLint> wanted = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0};
  if (options_.validation) {
    wanted.insert(wanted.end(), {EGL_CONTEXT_OPENGL_DEBUG, EGL_TRUE});
  }
  // Without it, a driver may end the whole process when the GPU is reset.
  const char* extensions = eglQueryString(display_, EGL_EXTENSIONS);
  const bool robust =
    extensions != nullptr && HasWord(extensions, "EGL_EXT_create_context_robustness");
  if (robust) {
    wanted.insert(wanted.end(), {EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY_EXT,
                                 EGL_LOSE_CONTEXT_ON_RESET_EXT});
  }
  wanted.push_back(EGL_NONE);
  context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, wanted.data());
  if (context_ == EGL_NO_CONTEXT) {
    return FailEgl("eglCreateContext");
  }
  if (eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, context_) != EGL_TRUE) {
    return FailEgl("eglMakeCurrent");
  }
  if (!options_.allow_software && IsSoftware(GlString(GL_RENDERER))) {
    return std::unexpected(Error{"OpenGL runs only on the CPU"});
  }
  if (robust && HasWord(GlString(GL_EXTENSIONS), "GL_EXT_robustness")) {
    reset_status_ = reinterpret_cast<PFNGLGETGRAPHICSRESETSTATUSEXTPROC>(
      eglGetProcAddress("glGetGraphicsResetStatusEXT"));
  }
  if (options_.validation) {
    if (auto watched = WatchErrors(); !watched) {
      return watched;
    }
  }
  GLint texture = 0;
  GLint renderbuffer = 0;
  std::array<GLint, 2> viewport{};
  glGetIntegerv(GL_MAX_TEXTURE_SIZE, &texture);
  glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &renderbuffer);
  glGetIntegerv(GL_MAX_VIEWPORT_DIMS, viewport.data());
  max_image_size_ = std::min({texture, renderbuffer, viewport[0], viewport[1]});

  // This state never changes. Premultiplied "source over", as exact as eight bits allow.
  glDisable(GL_DITHER);
  glEnable(GL_SCISSOR_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  return CheckGl("setting up OpenGL");
}

std::expected<void, Error> OpenGlContext::WatchErrors() {
  const auto set_callback = reinterpret_cast<PFNGLDEBUGMESSAGECALLBACKKHRPROC>(
    eglGetProcAddress("glDebugMessageCallbackKHR"));
  if (!HasWord(GlString(GL_EXTENSIONS), "GL_KHR_debug") || set_callback == nullptr) {
    return std::unexpected(Error{"the OpenGL driver has no debug output"});
  }
  glEnable(GL_DEBUG_OUTPUT_KHR);
  // During the call, and so on this thread.
  glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS_KHR);
  set_callback(&HandleMessage, &options_);
  return {};
}

std::expected<void, Error> OpenGlContext::MakeCurrent(EGLSurface surface) {
  if (surface == current_) {
    return {};
  }
  if (eglMakeCurrent(display_, surface, surface, context_) != EGL_TRUE) {
    return FailEgl("eglMakeCurrent");
  }
  current_ = surface;
  return {};
}

std::expected<void, Error> OpenGlContext::CheckReset() const {
  if (reset_status_ != nullptr && reset_status_() != GL_NO_ERROR) {
    return std::unexpected(Error{"the GPU was reset"});
  }
  return {};
}

}  // namespace mimikit
