#ifndef MOCKTAIL_RUNTIME_WEBVIEW_FRAME_TRANSPORT_H_
#define MOCKTAIL_RUNTIME_WEBVIEW_FRAME_TRANSPORT_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mocktail::runtime {

inline constexpr std::uint32_t kMaximumWebViewFrameDimension = 8192;
inline constexpr std::uint32_t kMaximumWebViewFramePlanes = 4;

enum class WebViewFrameMessageType : std::uint16_t {
  kFrameReady = 1,
  kFrameRendered = 2,
  kFrameRelease = 3,
  kFrameError = 4,
  kInputEvent = 5,
};

enum class WebViewInputEventType : std::uint32_t {
  kPointerMove = 1,
  kPointerButton = 2,
  kPointerScroll = 3,
  kKeyboard = 4,
  kTouch = 5,
  kWindowFocus = 6,
  kSurfaceResize = 7,
};

struct WebViewInputEvent final {
  std::uint64_t sequence = 0;
  std::uint64_t surface_generation = 0;
  WebViewInputEventType type = WebViewInputEventType::kPointerMove;
  std::uint32_t surface_width = 0;
  std::uint32_t surface_height = 0;
  std::uint32_t timestamp_ms = 0;
  std::uint32_t code = 0;
  std::uint32_t code2 = 0;
  std::uint32_t modifiers = 0;
  std::uint32_t flags = 0;
  float x = 0.0f;
  float y = 0.0f;
  float delta_x = 0.0f;
  float delta_y = 0.0f;
  float pressure = 0.0f;
};

struct WebViewFramePlane final {
  std::uint32_t stride = 0;
  std::uint32_t offset = 0;
};

struct WebViewFrameMetadata final {
  std::uint64_t frame_id = 0;
  std::uint64_t surface_generation = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t pixel_format = 0;
  std::uint64_t modifier = 0;
  std::uint32_t plane_count = 0;
  WebViewFramePlane planes[kMaximumWebViewFramePlanes]{};
};

// A received message owns every descriptor it contains. Moving a message
// transfers ownership; destroying or resetting it closes unclaimed FDs.
class WebViewFrameMessage final {
 public:
  WebViewFrameMessage() = default;
  ~WebViewFrameMessage();

  WebViewFrameMessage(const WebViewFrameMessage&) = delete;
  WebViewFrameMessage& operator=(const WebViewFrameMessage&) = delete;
  WebViewFrameMessage(WebViewFrameMessage&& other) noexcept;
  WebViewFrameMessage& operator=(WebViewFrameMessage&& other) noexcept;

  void Reset() noexcept;

  WebViewFrameMessageType type = WebViewFrameMessageType::kFrameError;
  WebViewFrameMetadata frame{};
  std::vector<int> plane_fds;
  int rendering_fence_fd = -1;
  int release_fence_fd = -1;
  std::uint32_t error_code = 0;
  bool has_rendering_fence = false;
  bool has_release_fence = false;
  WebViewInputEvent input_event{};
  bool has_input_event = false;
};

// The socket must be AF_UNIX/SOCK_SEQPACKET. The caller retains ownership of
// sent descriptors; SCM_RIGHTS creates independent descriptors in the receiver.
bool SendWebViewFrameReady(int socket_fd,
                           const WebViewFrameMetadata& frame,
                           const int* plane_fds,
                           std::size_t plane_fd_count,
                           int rendering_fence_fd = -1,
                           std::string* error = nullptr);

// Only FRAME_RENDERED, FRAME_RELEASE and FRAME_ERROR are accepted here.
// FRAME_RELEASE may carry an optional release-fence descriptor.
bool SendWebViewFrameEvent(int socket_fd,
                           WebViewFrameMessageType type,
                           std::uint64_t frame_id,
                           std::uint64_t surface_generation,
                           std::uint32_t error_code = 0,
                           int release_fence_fd = -1,
                           std::string* error = nullptr);

// Receives exactly one packet. All received descriptors are transferred into
// message or closed on every failure path.
bool SendWebViewInputEvent(int socket_fd,
                          const WebViewInputEvent& event,
                          std::string* error = nullptr);

bool ReceiveWebViewFrameMessage(int socket_fd,
                               WebViewFrameMessage* message,
                               std::string* error = nullptr);

bool IsValidWebViewFrameMetadata(const WebViewFrameMetadata& frame,
                                std::string* error = nullptr);

}  // namespace mocktail::runtime

#endif  // MOCKTAIL_RUNTIME_WEBVIEW_FRAME_TRANSPORT_H_
