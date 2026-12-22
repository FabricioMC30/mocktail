#ifndef MOCKTAIL_GRAPHICS_GLES_DMABUF_WEBVIEW_COMPOSITOR_H_
#define MOCKTAIL_GRAPHICS_GLES_DMABUF_WEBVIEW_COMPOSITOR_H_

#include "runtime/webview_frame_bridge.h"

#include <memory>

struct SDL_Window;

namespace mocktail::graphics {

struct GlesDmaBufWebViewSource final {
  bool (*visible)() = nullptr;
  bool (*acquire)(runtime::WebViewDmaBufFrame*) = nullptr;
  bool (*rendered)(std::uint64_t, std::uint64_t) = nullptr;
  bool (*released)(std::uint64_t, std::uint64_t) = nullptr;
  bool (*error)(std::uint64_t, std::uint64_t, std::uint32_t) = nullptr;
};

// Imports single-plane RGB DMA-BUFs into the current SDL GLES context and
// composites the newest WebView frame immediately before SDL swaps the game
// surface. Buffers are released only after a GLES fence signals completion.
class GlesDmaBufWebViewCompositor final {
 public:
  explicit GlesDmaBufWebViewCompositor(GlesDmaBufWebViewSource source);
  ~GlesDmaBufWebViewCompositor();

  bool Draw(SDL_Window* window, void* egl_display);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace mocktail::graphics

#endif  // MOCKTAIL_GRAPHICS_GLES_DMABUF_WEBVIEW_COMPOSITOR_H_
