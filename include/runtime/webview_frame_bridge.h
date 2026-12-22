#ifndef MOCKTAIL_RUNTIME_WEBVIEW_FRAME_BRIDGE_H_
#define MOCKTAIL_RUNTIME_WEBVIEW_FRAME_BRIDGE_H_

#include "runtime/webview_helper_launcher.h"

#include <cstdint>
#include <memory>

namespace mocktail::runtime {

struct WebViewDmaBufFrame;
struct WebViewDmaBufFrameSource final {
  bool (*visible)() = nullptr;
  bool (*acquire)(WebViewDmaBufFrame*) = nullptr;
  bool (*rendered)(std::uint64_t, std::uint64_t) = nullptr;
  bool (*released)(std::uint64_t, std::uint64_t) = nullptr;
  bool (*error)(std::uint64_t, std::uint64_t, std::uint32_t) = nullptr;
};

struct WebViewDmaBufFrame final {
  std::uint64_t frame_id = 0;
  std::uint64_t surface_generation = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t pixel_format = 0;
  std::uint64_t modifier = 0;
  std::uint32_t plane_count = 0;
  WebViewFramePlane planes[kMaximumWebViewFramePlanes]{};
  int plane_fds[kMaximumWebViewFramePlanes] = {-1, -1, -1, -1};
  int rendering_fence_fd = -1;
};

// The bridge keeps SCM_RIGHTS descriptors alive until the compositor reports
// that its GPU sampling fence has completed.
void SetWebViewFrameBridgeProcess(
    std::shared_ptr<WebViewHelperProcess> process);
void SetWebViewFrameBridgeVisible(bool visible);

}  // namespace mocktail::runtime

extern "C" {
bool mocktail_webview_frame_visible();
bool mocktail_webview_frame_acquire(
    mocktail::runtime::WebViewDmaBufFrame* frame);
bool mocktail_webview_frame_rendered(std::uint64_t frame_id,
                                     std::uint64_t surface_generation);
bool mocktail_webview_frame_released(std::uint64_t frame_id,
                                     std::uint64_t surface_generation);
bool mocktail_webview_frame_error(std::uint64_t frame_id,
                                  std::uint64_t surface_generation,
                                  std::uint32_t error_code);
}

#endif  // MOCKTAIL_RUNTIME_WEBVIEW_FRAME_BRIDGE_H_
