#include "mocktail/graphics/gles_dma_buf_webview_compositor.h"

#include <GLES3/gl3.h>
#include <SDL3/SDL.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <poll.h>
#include <optional>
#include <utility>
#include <vector>

namespace mocktail::graphics {
namespace {

using EGLint = int;
using EGLenum = unsigned int;
using EGLBoolean = unsigned int;
using EGLDisplay = void*;
using EGLContext = void*;
using EGLImageKHR = void*;
using CreateEglImageFn = EGLImageKHR (*)(EGLDisplay, EGLContext, EGLenum,
                                         void*, const EGLint*);
using DestroyEglImageFn = EGLBoolean (*)(EGLDisplay, EGLImageKHR);
using ImageTargetTextureFn = void (*)(GLenum, void*);

constexpr std::uint32_t FourCC(char a, char b, char c, char d) {
  return static_cast<std::uint32_t>(a) |
         (static_cast<std::uint32_t>(b) << 8U) |
         (static_cast<std::uint32_t>(c) << 16U) |
         (static_cast<std::uint32_t>(d) << 24U);
}
constexpr std::uint32_t kDrmArgb8888 = FourCC('A', 'R', '2', '4');
constexpr std::uint32_t kDrmXrgb8888 = FourCC('X', 'R', '2', '4');
constexpr std::uint32_t kDrmAbgr8888 = FourCC('A', 'B', '2', '4');
constexpr std::uint32_t kDrmXbgr8888 = FourCC('X', 'B', '2', '4');
constexpr std::uint64_t kDrmFormatModifierInvalid = 0x00ffffffffffffffULL;

constexpr EGLint kEglNone = 0x3038;
constexpr EGLint kEglLinuxDmaBufExt = 0x3270;
constexpr EGLint kEglLinuxDrmFourccExt = 0x3271;
constexpr EGLint kEglDmaBufPlane0FdExt = 0x3272;
constexpr EGLint kEglDmaBufPlane0OffsetExt = 0x3273;
constexpr EGLint kEglDmaBufPlane0PitchExt = 0x3274;
constexpr EGLint kEglDmaBufPlane0ModifierLoExt = 0x3443;
constexpr EGLint kEglDmaBufPlane0ModifierHiExt = 0x3444;

#define WEBVIEW_GL_FUNCTIONS(F)                                                \
  F(PFNGLACTIVETEXTUREPROC, ActiveTexture)                                     \
  F(PFNGLATTACHSHADERPROC, AttachShader)                                       \
  F(PFNGLBLENDEQUATIONSEPARATEPROC, BlendEquationSeparate)                     \
  F(PFNGLBLENDFUNCSEPARATEPROC, BlendFuncSeparate)                             \
  F(PFNGLBINDBUFFERPROC, BindBuffer)                                           \
  F(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer)                                 \
  F(PFNGLBINDSAMPLERPROC, BindSampler)                                         \
  F(PFNGLBINDTEXTUREPROC, BindTexture)                                         \
  F(PFNGLBINDVERTEXARRAYPROC, BindVertexArray)                                 \
  F(PFNGLCOLORMASKPROC, ColorMask)                                             \
  F(PFNGLCOMPILESHADERPROC, CompileShader)                                     \
  F(PFNGLCREATEPROGRAMPROC, CreateProgram)                                     \
  F(PFNGLCREATESHADERPROC, CreateShader)                                       \
  F(PFNGLDELETEPROGRAMPROC, DeleteProgram)                                     \
  F(PFNGLDELETESHADERPROC, DeleteShader)                                       \
  F(PFNGLDELETESYNCPROC, DeleteSync)                                           \
  F(PFNGLDELETETEXTURESPROC, DeleteTextures)                                   \
  F(PFNGLDELETEVERTEXARRAYSPROC, DeleteVertexArrays)                           \
  F(PFNGLDISABLEPROC, Disable)                                                 \
  F(PFNGLDRAWARRAYSPROC, DrawArrays)                                           \
  F(PFNGLDRAWBUFFERSPROC, DrawBuffers)                                         \
  F(PFNGLENABLEPROC, Enable)                                                   \
  F(PFNGLFENCESYNCPROC, FenceSync)                                             \
  F(PFNGLFINISHPROC, Finish)                                                   \
  F(PFNGLFLUSHPROC, Flush)                                                     \
  F(PFNGLGENTEXTURESPROC, GenTextures)                                         \
  F(PFNGLGENVERTEXARRAYSPROC, GenVertexArrays)                                 \
  F(PFNGLGETBOOLEANVPROC, GetBooleanv)                                         \
  F(PFNGLGETERRORPROC, GetError)                                               \
  F(PFNGLGETINTEGERVPROC, GetIntegerv)                                         \
  F(PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog)                             \
  F(PFNGLGETPROGRAMIVPROC, GetProgramiv)                                       \
  F(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog)                               \
  F(PFNGLGETSHADERIVPROC, GetShaderiv)                                         \
  F(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation)                           \
  F(PFNGLISENABLEDPROC, IsEnabled)                                             \
  F(PFNGLCLIENTWAITSYNCPROC, ClientWaitSync)                                   \
  F(PFNGLLINKPROGRAMPROC, LinkProgram)                                         \
  F(PFNGLSHADERSOURCEPROC, ShaderSource)                                       \
  F(PFNGLTEXPARAMETERIPROC, TexParameteri)                                     \
  F(PFNGLUSEPROGRAMPROC, UseProgram)                                           \
  F(PFNGLVIEWPORTPROC, Viewport)

struct Gl final {
#define DECLARE_GL(type, name) type name = nullptr;
  WEBVIEW_GL_FUNCTIONS(DECLARE_GL)
#undef DECLARE_GL
  CreateEglImageFn create_egl_image = nullptr;
  DestroyEglImageFn destroy_egl_image = nullptr;
  ImageTargetTextureFn image_target_texture = nullptr;

  bool Load() {
#define LOAD_GL(type, name)                                                    \
  name = reinterpret_cast<type>(SDL_GL_GetProcAddress("gl" #name));            \
  if (name == nullptr) return false;
    WEBVIEW_GL_FUNCTIONS(LOAD_GL)
#undef LOAD_GL
    create_egl_image = reinterpret_cast<CreateEglImageFn>(
        SDL_GL_GetProcAddress("eglCreateImageKHR"));
    destroy_egl_image = reinterpret_cast<DestroyEglImageFn>(
        SDL_GL_GetProcAddress("eglDestroyImageKHR"));
    image_target_texture = reinterpret_cast<ImageTargetTextureFn>(
        SDL_GL_GetProcAddress("glEGLImageTargetTexture2DOES"));
    return create_egl_image != nullptr && destroy_egl_image != nullptr &&
           image_target_texture != nullptr;
  }
};
#undef WEBVIEW_GL_FUNCTIONS

constexpr GLenum kCapabilities[] = {
    GL_BLEND, GL_CULL_FACE, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_SCISSOR_TEST,
    GL_RASTERIZER_DISCARD, GL_SAMPLE_ALPHA_TO_COVERAGE, GL_SAMPLE_COVERAGE};

struct SavedGlState final {
  explicit SavedGlState(Gl& api) : gl(api) {
    gl.GetIntegerv(GL_CURRENT_PROGRAM, &program);
    gl.GetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertex_array);
    gl.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &framebuffer);
    gl.GetIntegerv(GL_VIEWPORT, viewport.data());
    gl.GetIntegerv(GL_ACTIVE_TEXTURE, &active_texture);
    gl.ActiveTexture(GL_TEXTURE0);
    gl.GetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    gl.GetIntegerv(GL_SAMPLER_BINDING, &sampler);
    gl.GetIntegerv(GL_BLEND_SRC_RGB, &blend_src_rgb);
    gl.GetIntegerv(GL_BLEND_DST_RGB, &blend_dst_rgb);
    gl.GetIntegerv(GL_BLEND_SRC_ALPHA, &blend_src_alpha);
    gl.GetIntegerv(GL_BLEND_DST_ALPHA, &blend_dst_alpha);
    gl.GetIntegerv(GL_BLEND_EQUATION_RGB, &blend_equation_rgb);
    gl.GetIntegerv(GL_BLEND_EQUATION_ALPHA, &blend_equation_alpha);
    gl.GetBooleanv(GL_COLOR_WRITEMASK, color_mask.data());
    for (std::size_t i = 0; i < enabled.size(); ++i) {
      enabled[i] = gl.IsEnabled(kCapabilities[i]);
    }
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    gl.GetIntegerv(GL_DRAW_BUFFER0, &draw_buffer);
  }

  ~SavedGlState() {
    const GLenum draw = static_cast<GLenum>(draw_buffer);
    gl.DrawBuffers(1, &draw);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer);
    gl.Viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    gl.UseProgram(program);
    gl.BindVertexArray(vertex_array);
    gl.BindTexture(GL_TEXTURE_2D, texture);
    gl.BindSampler(0, sampler);
    gl.ActiveTexture(active_texture);
    gl.BlendFuncSeparate(blend_src_rgb, blend_dst_rgb, blend_src_alpha,
                         blend_dst_alpha);
    gl.BlendEquationSeparate(blend_equation_rgb, blend_equation_alpha);
    gl.ColorMask(color_mask[0], color_mask[1], color_mask[2], color_mask[3]);
    for (std::size_t i = 0; i < enabled.size(); ++i) {
      (enabled[i] ? gl.Enable : gl.Disable)(kCapabilities[i]);
    }
  }

  Gl& gl;
  GLint program = 0;
  GLint vertex_array = 0;
  GLint framebuffer = 0;
  GLint draw_buffer = GL_BACK;
  GLint active_texture = GL_TEXTURE0;
  GLint texture = 0;
  GLint sampler = 0;
  GLint blend_src_rgb = GL_ONE;
  GLint blend_dst_rgb = GL_ZERO;
  GLint blend_src_alpha = GL_ONE;
  GLint blend_dst_alpha = GL_ZERO;
  GLint blend_equation_rgb = GL_FUNC_ADD;
  GLint blend_equation_alpha = GL_FUNC_ADD;
  std::array<GLint, 4> viewport{};
  std::array<GLboolean, 4> color_mask{};
  std::array<GLboolean, sizeof(kCapabilities) / sizeof(kCapabilities[0])>
      enabled{};
};

bool IsSupportedFormat(std::uint32_t format) {
  return format == kDrmArgb8888 || format == kDrmXrgb8888 ||
         format == kDrmAbgr8888 || format == kDrmXbgr8888;
}

bool AcquireFenceReady(int fd) {
  if (fd < 0) return true;
  struct pollfd descriptor {};
  descriptor.fd = fd;
  descriptor.events = POLLIN;
  int result = -1;
  do {
    result = poll(&descriptor, 1, 0);
  } while (result < 0 && errno == EINTR);
  if (result <= 0) return false;
  return (descriptor.revents & (POLLIN | POLLERR | POLLHUP)) != 0;
}

}  // namespace

struct GlesDmaBufWebViewCompositor::Impl final {
  struct Frame final {
    runtime::WebViewDmaBufFrame info{};
    EGLImageKHR image = nullptr;
    GLuint texture = 0;
    GLsync last_use = nullptr;
    bool rendered = false;
  };

  struct RetiredFrame final {
    Frame frame;
  };

  explicit Impl(GlesDmaBufWebViewSource input) : source(input) {}

  ~Impl() {
    if (context != nullptr && SDL_GL_GetCurrentContext() == context) {
      gl.Finish();
      if (current.has_value()) ReleaseFrame(*current, true);
      for (auto& retired : retired_frames) {
        ReleaseFrame(retired.frame, true);
      }
    }
  }

  bool Fail(const char* message) {
    if (!failure_logged) {
      std::fprintf(stderr, "  [gles-webview] %s\n", message);
      failure_logged = true;
    }
    return false;
  }

  GLuint Compile(GLenum type, const char* source_code) {
    const GLuint shader = gl.CreateShader(type);
    if (shader == 0) return 0;
    gl.ShaderSource(shader, 1, &source_code, nullptr);
    gl.CompileShader(shader);
    GLint compiled = GL_FALSE;
    gl.GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled == GL_TRUE) return shader;
    char log[1024]{};
    gl.GetShaderInfoLog(shader, sizeof(log), nullptr, log);
    std::fprintf(stderr, "  [gles-webview] shader: %s\n", log);
    gl.DeleteShader(shader);
    return 0;
  }

  bool CreateResources() {
    constexpr const char* vertex_source = R"(#version 300 es
precision highp float;
out vec2 uv;
void main() {
  vec2 corners[4] = vec2[4](vec2(0, 0), vec2(1, 0),
                            vec2(0, 1), vec2(1, 1));
  uv = corners[gl_VertexID];
  gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
)";
    constexpr const char* fragment_source = R"(#version 300 es
precision mediump float;
uniform sampler2D image;
in vec2 uv;
out vec4 color;
void main() { color = texture(image, vec2(uv.x, 1.0 - uv.y)); }
)";
    const GLuint vertex = Compile(GL_VERTEX_SHADER, vertex_source);
    const GLuint fragment = Compile(GL_FRAGMENT_SHADER, fragment_source);
    if (vertex == 0 || fragment == 0) {
      if (vertex != 0) gl.DeleteShader(vertex);
      if (fragment != 0) gl.DeleteShader(fragment);
      return false;
    }
    program = gl.CreateProgram();
    if (program != 0) {
      gl.AttachShader(program, vertex);
      gl.AttachShader(program, fragment);
      gl.LinkProgram(program);
    }
    gl.DeleteShader(vertex);
    gl.DeleteShader(fragment);
    GLint linked = GL_FALSE;
    if (program != 0) gl.GetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
      char log[1024] = "unable to link the WebView compositor shader";
      if (program != 0) gl.GetProgramInfoLog(program, sizeof(log), nullptr, log);
      return Fail(log);
    }
    image_location = gl.GetUniformLocation(program, "image");
    gl.GenVertexArrays(1, &vertex_array);
    gl.GetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size);
    return vertex_array != 0 && image_location >= 0;
  }

  bool ImportFrame(Frame* frame, void* egl_display) {
    const auto& info = frame->info;
    if (info.width == 0 || info.height == 0 ||
        info.width > 8192 || info.height > 8192 ||
        info.plane_count != 1 || info.plane_fds[0] < 0 ||
        info.planes[0].stride < info.width * 4U ||
        !IsSupportedFormat(info.pixel_format)) {
      return Fail("unsupported DMA-BUF metadata (requires single-plane 32-bit RGB)");
    }
    if (info.width > static_cast<std::uint32_t>(max_texture_size) ||
        info.height > static_cast<std::uint32_t>(max_texture_size)) {
      return Fail("WebView frame exceeds GL_MAX_TEXTURE_SIZE");
    }

    std::vector<EGLint> attributes{
        0x3057, static_cast<EGLint>(info.width),   // EGL_WIDTH
        0x3056, static_cast<EGLint>(info.height),  // EGL_HEIGHT
        kEglLinuxDrmFourccExt, static_cast<EGLint>(info.pixel_format),
        kEglDmaBufPlane0FdExt, info.plane_fds[0],
        kEglDmaBufPlane0OffsetExt,
        static_cast<EGLint>(info.planes[0].offset),
        kEglDmaBufPlane0PitchExt,
        static_cast<EGLint>(info.planes[0].stride)};
    if (info.modifier != kDrmFormatModifierInvalid) {
      attributes.push_back(kEglDmaBufPlane0ModifierLoExt);
      attributes.push_back(static_cast<EGLint>(info.modifier & 0xffffffffULL));
      attributes.push_back(kEglDmaBufPlane0ModifierHiExt);
      attributes.push_back(static_cast<EGLint>(info.modifier >> 32U));
    }
    attributes.push_back(kEglNone);

    frame->image = gl.create_egl_image(
        egl_display, nullptr, kEglLinuxDmaBufExt, nullptr, attributes.data());
    if (frame->image == nullptr) {
      return Fail("eglCreateImageKHR could not import the WebView DMA-BUF");
    }

    gl.GenTextures(1, &frame->texture);
    if (frame->texture == 0) {
      gl.destroy_egl_image(egl_display, frame->image);
      frame->image = nullptr;
      return Fail("could not allocate a GLES texture for WebView");
    }
    gl.BindTexture(GL_TEXTURE_2D, frame->texture);
    gl.image_target_texture(GL_TEXTURE_2D, frame->image);
    const GLenum error = gl.GetError();
    if (error != GL_NO_ERROR) {
      gl.DeleteTextures(1, &frame->texture);
      frame->texture = 0;
      gl.destroy_egl_image(egl_display, frame->image);
      frame->image = nullptr;
      return Fail("glEGLImageTargetTexture2DOES rejected the imported DMA-BUF");
    }
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return true;
  }

  void ReleaseFrame(Frame& frame, bool wait_for_gpu) {
    if (wait_for_gpu && frame.last_use != nullptr) {
      gl.ClientWaitSync(frame.last_use, GL_SYNC_FLUSH_COMMANDS_BIT,
                        GL_TIMEOUT_IGNORED);
    }
    if (frame.last_use != nullptr) {
      gl.DeleteSync(frame.last_use);
      frame.last_use = nullptr;
    }
    if (frame.texture != 0) {
      gl.DeleteTextures(1, &frame.texture);
      frame.texture = 0;
    }
    if (frame.image != nullptr && egl_display != nullptr) {
      gl.destroy_egl_image(egl_display, frame.image);
      frame.image = nullptr;
    }
    if (source.released != nullptr && frame.info.frame_id != 0) {
      source.released(frame.info.frame_id, frame.info.surface_generation);
    }
    frame.info = {};
  }

  void RetireCurrent() {
    if (!current.has_value()) return;
    if (current->last_use == nullptr) {
      ReleaseFrame(*current, false);
    } else {
      retired_frames.push_back(RetiredFrame{std::move(*current)});
    }
    current.reset();
  }

  void PollRetiredFrames() {
    for (auto it = retired_frames.begin(); it != retired_frames.end();) {
      Frame& frame = it->frame;
      const GLenum status = gl.ClientWaitSync(frame.last_use, 0, 0);
      if (status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED) {
        ReleaseFrame(frame, false);
        it = retired_frames.erase(it);
      } else if (status == GL_WAIT_FAILED) {
        gl.Finish();
        ReleaseFrame(frame, false);
        it = retired_frames.erase(it);
      } else {
        ++it;
      }
    }
  }

  void PollPendingFrame() {
    if (!pending.has_value() || !AcquireFenceReady(pending->rendering_fence_fd)) {
      return;
    }
    Frame frame;
    frame.info = *pending;
    if (!ImportFrame(&frame, egl_display)) {
      if (source.error != nullptr) {
        source.error(frame.info.frame_id, frame.info.surface_generation, 2);
      }
      pending.reset();
      return;
    }
    RetireCurrent();
    current = std::move(frame);
    pending.reset();
  }

  bool DrawFrame(int width, int height) {
    if (!current.has_value()) return true;
    Frame& frame = *current;
    gl.BindTexture(GL_TEXTURE_2D, frame.texture);
    gl.BindSampler(0, 0);
    for (GLenum capability : kCapabilities) gl.Disable(capability);
    gl.ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    const GLenum back = GL_BACK;
    gl.DrawBuffers(1, &back);
    gl.Viewport(0, 0, width, height);
    gl.UseProgram(program);
    gl.BindVertexArray(vertex_array);
    gl.Uniform1i(image_location, 0);
    gl.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    if (frame.last_use != nullptr) {
      gl.DeleteSync(frame.last_use);
    }
    frame.last_use = gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    gl.Flush();
    if (frame.last_use == nullptr) {
      gl.Finish();
      if (!frame.rendered && source.rendered != nullptr) {
        source.rendered(frame.info.frame_id, frame.info.surface_generation);
        frame.rendered = true;
      }
      ReleaseFrame(frame, false);
      current.reset();
      return true;
    }
    if (!frame.rendered && source.rendered != nullptr) {
      if (source.rendered(frame.info.frame_id,
                          frame.info.surface_generation)) {
        frame.rendered = true;
      }
    }
    return true;
  }

  GlesDmaBufWebViewSource source;
  Gl gl;
  SDL_GLContext context = nullptr;
  EGLDisplay egl_display = nullptr;
  GLuint program = 0;
  GLuint vertex_array = 0;
  GLint image_location = -1;
  GLint max_texture_size = 0;
  bool initialized = false;
  bool failure_logged = false;
  std::optional<runtime::WebViewDmaBufFrame> pending;
  std::optional<Frame> current;
  std::vector<RetiredFrame> retired_frames;
};

GlesDmaBufWebViewCompositor::GlesDmaBufWebViewCompositor(
    GlesDmaBufWebViewSource source)
    : impl_(std::make_unique<Impl>(source)) {}

GlesDmaBufWebViewCompositor::~GlesDmaBufWebViewCompositor() = default;

bool GlesDmaBufWebViewCompositor::Draw(SDL_Window* window,
                                        void* egl_display) {
  Impl& state = *impl_;
  if (window == nullptr || egl_display == nullptr ||
      state.source.visible == nullptr ||
      state.source.acquire == nullptr ||
      state.source.released == nullptr ||
      !state.source.visible()) {
    if (state.context != nullptr &&
        SDL_GL_GetCurrentContext() == state.context) {
      if (state.pending.has_value()) {
        if (state.source.error != nullptr) {
          state.source.error(state.pending->frame_id,
                             state.pending->surface_generation, 3);
        }
        state.pending.reset();
      }
      state.RetireCurrent();
      state.PollRetiredFrames();
    }
    return true;
  }

  int width = 0;
  int height = 0;
  if (!SDL_GetWindowSizeInPixels(window, &width, &height) ||
      width <= 0 || height <= 0) {
    return false;
  }

  if (!state.initialized) {
    state.context = SDL_GL_GetCurrentContext();
    if (state.context == nullptr || !state.gl.Load()) {
      return state.Fail("GLES or EGL DMA-BUF import extensions are unavailable");
    }
    state.egl_display = egl_display;
  } else if (SDL_GL_GetCurrentContext() != state.context ||
             state.egl_display != egl_display) {
    return state.Fail("WebView compositor called with a different EGL context");
  }

  SavedGlState saved(state.gl);
  if (!state.initialized) {
    if (!state.CreateResources()) {
      return state.Fail("unable to initialize the WebView GLES compositor");
    }
    state.initialized = true;
  }

  if (!state.pending.has_value()) {
    runtime::WebViewDmaBufFrame frame;
    if (state.source.acquire(&frame)) {
      state.pending = frame;
    }
  }
  state.PollPendingFrame();
  state.DrawFrame(width, height);
  state.PollRetiredFrames();
  return true;
}

}  // namespace mocktail::graphics
