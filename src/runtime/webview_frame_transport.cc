#include "runtime/webview_frame_transport.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace mocktail::runtime {
namespace {

constexpr std::array<unsigned char, 4> kMagic{{'M', 'W', 'F', 'R'}};
constexpr std::uint16_t kVersion = 1;
constexpr std::size_t kHeaderSize = 64;
constexpr std::size_t kPlaneSize = 8;
constexpr std::size_t kMaxPacketSize =
    kHeaderSize + kMaximumWebViewFramePlanes * kPlaneSize;
constexpr std::size_t kInputPacketSize = kHeaderSize + 32U;
constexpr std::size_t kMaxFds = kMaximumWebViewFramePlanes + 1;
constexpr std::uint32_t kRenderingFenceFlag = 1U;
constexpr std::uint32_t kReleaseFenceFlag = 2U;
constexpr std::uint32_t kKnownFlags =
    kRenderingFenceFlag | kReleaseFenceFlag;
constexpr std::uint64_t kMaxPixelCount = 64ULL * 1024ULL * 1024ULL;
constexpr std::uint32_t kMaxStride = 64U * 1024U * 1024U;
constexpr std::uint32_t kMaxOffset = 256U * 1024U * 1024U;

enum Offset : std::size_t {
  kVersionOffset = 4,
  kTypeOffset = 6,
  kPacketSizeOffset = 8,
  kFdCountOffset = 12,
  kFrameIdOffset = 16,
  kGenerationOffset = 24,
  kWidthOffset = 32,
  kHeightOffset = 36,
  kFormatOffset = 40,
  kPlaneCountOffset = 44,
  kModifierOffset = 48,
  kErrorCodeOffset = 56,
  kFlagsOffset = 60,
  kPlanesOffset = 64,
};

void SetError(std::string* output, const char* message) {
  if (output != nullptr) *output = message;
}

void Put16(unsigned char* out, std::uint16_t value) {
  out[0] = static_cast<unsigned char>(value);
  out[1] = static_cast<unsigned char>(value >> 8U);
}
void Put32(unsigned char* out, std::uint32_t value) {
  for (unsigned i = 0; i < 4; ++i)
    out[i] = static_cast<unsigned char>(value >> (i * 8U));
}
void Put64(unsigned char* out, std::uint64_t value) {
  for (unsigned i = 0; i < 8; ++i)
    out[i] = static_cast<unsigned char>(value >> (i * 8U));
}
std::uint16_t Get16(const unsigned char* in) {
  return static_cast<std::uint16_t>(in[0]) |
         static_cast<std::uint16_t>(static_cast<std::uint16_t>(in[1]) << 8U);
}
std::uint32_t Get32(const unsigned char* in) {
  std::uint32_t value = 0;
  for (unsigned i = 0; i < 4; ++i)
    value |= static_cast<std::uint32_t>(in[i]) << (i * 8U);
  return value;
}
std::uint64_t Get64(const unsigned char* in) {
  std::uint64_t value = 0;
  for (unsigned i = 0; i < 8; ++i)
    value |= static_cast<std::uint64_t>(in[i]) << (i * 8U);
  return value;
}

bool IsLifecycle(WebViewFrameMessageType type) {
  return type == WebViewFrameMessageType::kFrameRendered ||
         type == WebViewFrameMessageType::kFrameRelease ||
         type == WebViewFrameMessageType::kFrameError;
}
bool IsKnownType(std::uint16_t type) {
  return type >= static_cast<std::uint16_t>(WebViewFrameMessageType::kFrameReady) &&
         type <= static_cast<std::uint16_t>(WebViewFrameMessageType::kInputEvent);
}

bool IsKnownInputType(std::uint32_t type) {
  return type >= static_cast<std::uint32_t>(WebViewInputEventType::kPointerMove) &&
         type <= static_cast<std::uint32_t>(WebViewInputEventType::kSurfaceResize);
}

std::uint32_t FloatBits(float value) {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  return bits;
}

float BitsFloat(std::uint32_t bits) {
  float value = 0.0f;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}
bool IsValidFd(int fd) { return fd >= 0 && fcntl(fd, F_GETFD) != -1; }

bool IsSeqPacketUnixSocket(int fd, std::string* error) {
  if (fd < 0) {
    SetError(error, "socket descriptor is invalid");
    return false;
  }
  int type = 0;
  socklen_t type_size = sizeof(type);
  if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &type_size) != 0 ||
      type != SOCK_SEQPACKET) {
    SetError(error, "frame transport requires SOCK_SEQPACKET");
    return false;
  }
  struct sockaddr_un address {};
  socklen_t address_size = sizeof(address);
  if (getsockname(fd, reinterpret_cast<struct sockaddr*>(&address),
                  &address_size) != 0 ||
      address.sun_family != AF_UNIX) {
    SetError(error, "frame transport requires AF_UNIX");
    return false;
  }
  return true;
}

std::array<unsigned char, kMaxPacketSize> Encode(
    WebViewFrameMessageType type, std::uint32_t packet_size,
    std::uint32_t fd_count, const WebViewFrameMetadata& frame,
    std::uint32_t error_code, std::uint32_t flags) {
  std::array<unsigned char, kMaxPacketSize> out{};
  std::memcpy(out.data(), kMagic.data(), kMagic.size());
  Put16(out.data() + kVersionOffset, kVersion);
  Put16(out.data() + kTypeOffset, static_cast<std::uint16_t>(type));
  Put32(out.data() + kPacketSizeOffset, packet_size);
  Put32(out.data() + kFdCountOffset, fd_count);
  Put64(out.data() + kFrameIdOffset, frame.frame_id);
  Put64(out.data() + kGenerationOffset, frame.surface_generation);
  Put32(out.data() + kWidthOffset, frame.width);
  Put32(out.data() + kHeightOffset, frame.height);
  Put32(out.data() + kFormatOffset, frame.pixel_format);
  Put32(out.data() + kPlaneCountOffset, frame.plane_count);
  Put64(out.data() + kModifierOffset, frame.modifier);
  Put32(out.data() + kErrorCodeOffset, error_code);
  Put32(out.data() + kFlagsOffset, flags);
  for (std::uint32_t i = 0; i < frame.plane_count; ++i) {
    const std::size_t at = kPlanesOffset + i * kPlaneSize;
    Put32(out.data() + at, frame.planes[i].stride);
    Put32(out.data() + at + 4U, frame.planes[i].offset);
  }
  return out;
}

bool SendPacket(int socket_fd, const unsigned char* packet,
                std::size_t packet_size, const int* fds,
                std::size_t fd_count, std::string* error) {
  if (!IsSeqPacketUnixSocket(socket_fd, error)) return false;
  if (fd_count > kMaxFds || (fd_count != 0 && fds == nullptr)) {
    SetError(error, "invalid descriptor array");
    return false;
  }
  for (std::size_t i = 0; i < fd_count; ++i) {
    if (!IsValidFd(fds[i])) {
      SetError(error, "one or more descriptors are invalid");
      return false;
    }
  }

  struct iovec vector {};
  vector.iov_base = const_cast<unsigned char*>(packet);
  vector.iov_len = packet_size;
  alignas(struct cmsghdr)
      std::array<unsigned char, CMSG_SPACE(sizeof(int) * kMaxFds)> control{};
  struct msghdr message {};
  message.msg_iov = &vector;
  message.msg_iovlen = 1;
  if (fd_count != 0) {
    message.msg_control = control.data();
    message.msg_controllen = CMSG_SPACE(sizeof(int) * fd_count);
    struct cmsghdr* cmsg = CMSG_FIRSTHDR(&message);
    if (cmsg == nullptr) {
      SetError(error, "could not allocate SCM_RIGHTS control message");
      return false;
    }
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int) * fd_count);
    std::memcpy(CMSG_DATA(cmsg), fds, sizeof(int) * fd_count);
  }

  ssize_t sent = -1;
  do {
    sent = sendmsg(socket_fd, &message, MSG_NOSIGNAL);
  } while (sent < 0 && errno == EINTR);
  if (sent < 0 || static_cast<std::size_t>(sent) != packet_size) {
    SetError(error, "could not send complete frame packet");
    return false;
  }
  return true;
}

void CloseFds(int* fds, std::size_t count) {
  for (std::size_t i = 0; i < count; ++i) {
    if (fds[i] >= 0) {
      close(fds[i]);
      fds[i] = -1;
    }
  }
}

bool Decode(const unsigned char* packet, std::size_t packet_size,
            std::size_t fd_count, WebViewFrameMessage* message,
            std::string* error) {
  if (packet_size < kHeaderSize ||
      std::memcmp(packet, kMagic.data(), kMagic.size()) != 0) {
    SetError(error, "invalid frame packet header");
    return false;
  }
  if (Get16(packet + kVersionOffset) != kVersion) {
    SetError(error, "unsupported frame packet version");
    return false;
  }
  const std::uint16_t raw_type = Get16(packet + kTypeOffset);
  if (!IsKnownType(raw_type)) {
    SetError(error, "unknown frame packet type");
    return false;
  }
  const auto type = static_cast<WebViewFrameMessageType>(raw_type);
  const std::uint32_t declared_size = Get32(packet + kPacketSizeOffset);
  const std::uint32_t declared_fds = Get32(packet + kFdCountOffset);
  const std::uint32_t width = Get32(packet + kWidthOffset);
  const std::uint32_t height = Get32(packet + kHeightOffset);
  const std::uint32_t format = Get32(packet + kFormatOffset);
  const std::uint32_t planes = Get32(packet + kPlaneCountOffset);
  const std::uint64_t modifier = Get64(packet + kModifierOffset);
  const std::uint32_t error_code = Get32(packet + kErrorCodeOffset);
  const std::uint32_t flags = Get32(packet + kFlagsOffset);
  const std::uint64_t frame_id = Get64(packet + kFrameIdOffset);
  const std::uint64_t generation = Get64(packet + kGenerationOffset);

  if (declared_size != packet_size || declared_fds != fd_count) {
    SetError(error, "packet size, ancillary FD count or flags are invalid");
    return false;
  }
  if (frame_id == 0 || generation == 0) {
    SetError(error, "frame id and generation must be non-zero");
    return false;
  }

  WebViewFrameMetadata frame{};
  frame.frame_id = frame_id;
  frame.surface_generation = generation;
  std::size_t expected_fds = 0;
  if (type == WebViewFrameMessageType::kInputEvent) {
    if (declared_size != kInputPacketSize || fd_count != 0 ||
        planes != 0 || !IsKnownInputType(format) ||
        width == 0 || height == 0 ||
        width > kMaximumWebViewFrameDimension ||
        height > kMaximumWebViewFrameDimension ||
        error_code > 0x7fffffffU) {
      SetError(error, "input event packet metadata is malformed");
      return false;
    }
    const std::uint32_t code = Get32(packet + kHeaderSize);
    const std::uint32_t code2 = Get32(packet + kHeaderSize + 4U);
    const float x = BitsFloat(Get32(packet + kHeaderSize + 8U));
    const float y = BitsFloat(Get32(packet + kHeaderSize + 12U));
    const float delta_x = BitsFloat(Get32(packet + kHeaderSize + 16U));
    const float delta_y = BitsFloat(Get32(packet + kHeaderSize + 20U));
    const float pressure = BitsFloat(Get32(packet + kHeaderSize + 24U));
    const std::uint32_t reserved = Get32(packet + kHeaderSize + 28U);
    if (reserved != 0 || !std::isfinite(x) || !std::isfinite(y) ||
        !std::isfinite(delta_x) || !std::isfinite(delta_y) ||
        !std::isfinite(pressure) || pressure < 0.0f || pressure > 1.0f) {
      SetError(error, "input event coordinates or reserved field are invalid");
      return false;
    }
    if ((flags & ~0x0fU) != 0 || (modifier >> 32U) != 0) {
      SetError(error, "input event flags or modifiers are unsupported");
      return false;
    }
    message->Reset();
    message->type = type;
    message->frame.frame_id = frame_id;
    message->frame.surface_generation = generation;
    message->input_event.sequence = frame_id;
    message->input_event.surface_generation = generation;
    message->input_event.type = static_cast<WebViewInputEventType>(format);
    message->input_event.surface_width = width;
    message->input_event.surface_height = height;
    message->input_event.timestamp_ms = error_code;
    message->input_event.code = code;
    message->input_event.code2 = code2;
    message->input_event.modifiers = static_cast<std::uint32_t>(modifier);
    message->input_event.flags = flags;
    message->input_event.x = x;
    message->input_event.y = y;
    message->input_event.delta_x = delta_x;
    message->input_event.delta_y = delta_y;
    message->input_event.pressure = pressure;
    message->has_input_event = true;
    return true;
  }

  if (type == WebViewFrameMessageType::kFrameReady) {
    if ((flags & ~kRenderingFenceFlag) != 0 ||
        planes == 0 || planes > kMaximumWebViewFramePlanes ||
        declared_size != kHeaderSize + planes * kPlaneSize ||
        error_code != 0 || (flags & kReleaseFenceFlag) != 0) {
      SetError(error, "FRAME_READY metadata is malformed");
      return false;
    }
    frame.width = width;
    frame.height = height;
    frame.pixel_format = format;
    frame.modifier = modifier;
    frame.plane_count = planes;
    for (std::uint32_t i = 0; i < planes; ++i) {
      const std::size_t at = kPlanesOffset + i * kPlaneSize;
      frame.planes[i].stride = Get32(packet + at);
      frame.planes[i].offset = Get32(packet + at + 4U);
    }
    if (!IsValidWebViewFrameMetadata(frame, error)) return false;
    expected_fds = planes + ((flags & kRenderingFenceFlag) ? 1U : 0U);
  } else {
    const bool release_fence = (flags & kReleaseFenceFlag) != 0;
    if (!IsLifecycle(type) || declared_size != kHeaderSize ||
        width != 0 || height != 0 || format != 0 || planes != 0 ||
        modifier != 0 || (flags & ~kReleaseFenceFlag) != 0 ||
        (type != WebViewFrameMessageType::kFrameRelease && flags != 0) ||
        (type == WebViewFrameMessageType::kFrameRelease &&
         (flags & kRenderingFenceFlag) != 0) ||
        ((type == WebViewFrameMessageType::kFrameError) != (error_code != 0))) {
      SetError(error, "lifecycle packet contains invalid frame data");
      return false;
    }
    expected_fds = release_fence ? 1U : 0U;
  }
  if (expected_fds != fd_count) {
    SetError(error, "ancillary FD count does not match frame metadata");
    return false;
  }

  message->Reset();
  message->type = type;
  message->frame = frame;
  message->error_code = error_code;
  if (type == WebViewFrameMessageType::kFrameReady) {
    message->plane_fds.reserve(planes);
    for (std::uint32_t i = 0; i < planes; ++i)
      message->plane_fds.push_back(-1);
    message->has_rendering_fence = (flags & kRenderingFenceFlag) != 0;
  } else if (type == WebViewFrameMessageType::kFrameRelease) {
    message->has_release_fence = (flags & kReleaseFenceFlag) != 0;
  }
  return true;
}

}  // namespace

WebViewFrameMessage::~WebViewFrameMessage() { Reset(); }

WebViewFrameMessage::WebViewFrameMessage(WebViewFrameMessage&& other) noexcept {
  *this = std::move(other);
}

WebViewFrameMessage& WebViewFrameMessage::operator=(
    WebViewFrameMessage&& other) noexcept {
  if (this == &other) return *this;
  Reset();
  type = other.type;
  frame = other.frame;
  plane_fds = std::move(other.plane_fds);
  rendering_fence_fd = other.rendering_fence_fd;
  release_fence_fd = other.release_fence_fd;
  error_code = other.error_code;
  has_rendering_fence = other.has_rendering_fence;
  has_release_fence = other.has_release_fence;
  other.plane_fds.clear();
  other.rendering_fence_fd = -1;
  other.release_fence_fd = -1;
  other.error_code = 0;
  other.has_rendering_fence = false;
  other.has_release_fence = false;
  input_event = other.input_event;
  has_input_event = other.has_input_event;
  other.input_event = {};
  other.has_input_event = false;
  other.frame = {};
  other.type = WebViewFrameMessageType::kFrameError;
  return *this;
}

void WebViewFrameMessage::Reset() noexcept {
  for (int fd : plane_fds) if (fd >= 0) close(fd);
  plane_fds.clear();
  if (rendering_fence_fd >= 0) close(rendering_fence_fd);
  if (release_fence_fd >= 0) close(release_fence_fd);
  rendering_fence_fd = -1;
  release_fence_fd = -1;
  frame = {};
  error_code = 0;
  has_rendering_fence = false;
  has_release_fence = false;
  input_event = {};
  has_input_event = false;
  type = WebViewFrameMessageType::kFrameError;
}

bool IsValidWebViewFrameMetadata(const WebViewFrameMetadata& frame,
                                 std::string* error) {
  if (frame.frame_id == 0 || frame.surface_generation == 0) {
    SetError(error, "frame id and generation must be non-zero");
    return false;
  }
  if (frame.width == 0 || frame.height == 0 ||
      frame.width > kMaximumWebViewFrameDimension ||
      frame.height > kMaximumWebViewFrameDimension ||
      static_cast<std::uint64_t>(frame.width) * frame.height > kMaxPixelCount) {
    SetError(error, "frame dimensions exceed supported bounds");
    return false;
  }
  if (frame.pixel_format == 0) {
    SetError(error, "frame pixel format is invalid");
    return false;
  }
  if (frame.plane_count == 0 ||
      frame.plane_count > kMaximumWebViewFramePlanes) {
    SetError(error, "frame plane count is invalid");
    return false;
  }
  for (std::uint32_t i = 0; i < frame.plane_count; ++i) {
    if (frame.planes[i].stride == 0 ||
        frame.planes[i].stride > kMaxStride ||
        frame.planes[i].offset > kMaxOffset) {
      SetError(error, "plane stride or offset exceeds supported bounds");
      return false;
    }
  }
  return true;
}

bool SendWebViewFrameReady(int socket_fd,
                           const WebViewFrameMetadata& frame,
                           const int* plane_fds,
                           std::size_t plane_fd_count,
                           int rendering_fence_fd,
                           std::string* error) {
  if (!IsValidWebViewFrameMetadata(frame, error)) return false;
  if (plane_fd_count != frame.plane_count || plane_fds == nullptr) {
    SetError(error, "plane FD count does not match frame metadata");
    return false;
  }
  for (std::size_t i = 0; i < plane_fd_count; ++i) {
    if (!IsValidFd(plane_fds[i])) {
      SetError(error, "plane FD is invalid");
      return false;
    }
  }
  if (rendering_fence_fd < -1 ||
      (rendering_fence_fd >= 0 && !IsValidFd(rendering_fence_fd))) {
    SetError(error, "rendering fence FD is invalid");
    return false;
  }

  const bool has_fence = rendering_fence_fd >= 0;
  const std::uint32_t fd_count =
      static_cast<std::uint32_t>(plane_fd_count + (has_fence ? 1U : 0U));
  const std::uint32_t packet_size = static_cast<std::uint32_t>(
      kHeaderSize + frame.plane_count * kPlaneSize);
  auto packet = Encode(WebViewFrameMessageType::kFrameReady, packet_size,
                       fd_count, frame, 0,
                       has_fence ? kRenderingFenceFlag : 0U);
  std::array<int, kMaxFds> fds{};
  for (std::size_t i = 0; i < plane_fd_count; ++i) fds[i] = plane_fds[i];
  if (has_fence) fds[plane_fd_count] = rendering_fence_fd;
  return SendPacket(socket_fd, packet.data(), packet_size, fds.data(),
                    fd_count, error);
}

bool SendWebViewFrameEvent(int socket_fd,
                           WebViewFrameMessageType type,
                           std::uint64_t frame_id,
                           std::uint64_t surface_generation,
                           std::uint32_t error_code,
                           int release_fence_fd,
                           std::string* error) {
  if (!IsLifecycle(type)) {
    SetError(error, "only FRAME_RENDERED, FRAME_RELEASE and FRAME_ERROR are lifecycle messages");
    return false;
  }
  if (frame_id == 0 || surface_generation == 0) {
    SetError(error, "frame id and generation must be non-zero");
    return false;
  }
  if ((type == WebViewFrameMessageType::kFrameError) != (error_code != 0)) {
    SetError(error, "FRAME_ERROR must have a non-zero error code");
    return false;
  }
  if (release_fence_fd < -1 ||
      (release_fence_fd >= 0 &&
       (type != WebViewFrameMessageType::kFrameRelease ||
        !IsValidFd(release_fence_fd)))) {
    SetError(error, "release fence FD is only valid on FRAME_RELEASE");
    return false;
  }

  WebViewFrameMetadata frame{};
  frame.frame_id = frame_id;
  frame.surface_generation = surface_generation;
  const bool has_fence = release_fence_fd >= 0;
  auto packet = Encode(type, static_cast<std::uint32_t>(kHeaderSize),
                       has_fence ? 1U : 0U, frame, error_code,
                       has_fence ? kReleaseFenceFlag : 0U);
  const int fds[] = {release_fence_fd};
  return SendPacket(socket_fd, packet.data(), kHeaderSize,
                    has_fence ? fds : nullptr, has_fence ? 1U : 0U, error);
}

bool SendWebViewInputEvent(int socket_fd,
                          const WebViewInputEvent& event,
                          std::string* error) {
  if (!IsSeqPacketUnixSocket(socket_fd, error)) return false;
  if (event.sequence == 0 || event.surface_generation == 0 ||
      event.surface_width == 0 || event.surface_height == 0 ||
      event.surface_width > kMaximumWebViewFrameDimension ||
      event.surface_height > kMaximumWebViewFrameDimension ||
      !IsKnownInputType(static_cast<std::uint32_t>(event.type)) ||
      (event.flags & ~0x0fU) != 0 ||
      !std::isfinite(event.x) || !std::isfinite(event.y) ||
      !std::isfinite(event.delta_x) || !std::isfinite(event.delta_y) ||
      !std::isfinite(event.pressure) || event.pressure < 0.0f ||
      event.pressure > 1.0f) {
    SetError(error, "input event data is invalid");
    return false;
  }

  WebViewFrameMetadata frame{};
  frame.frame_id = event.sequence;
  frame.surface_generation = event.surface_generation;
  frame.width = event.surface_width;
  frame.height = event.surface_height;
  frame.pixel_format = static_cast<std::uint32_t>(event.type);
  frame.modifier = event.modifiers;
  const auto packet = Encode(WebViewFrameMessageType::kInputEvent,
                             static_cast<std::uint32_t>(kInputPacketSize), 0,
                             frame, event.timestamp_ms, event.flags);
  auto mutable_packet = packet;
  Put32(mutable_packet.data() + kHeaderSize, event.code);
  Put32(mutable_packet.data() + kHeaderSize + 4U, event.code2);
  Put32(mutable_packet.data() + kHeaderSize + 8U, FloatBits(event.x));
  Put32(mutable_packet.data() + kHeaderSize + 12U, FloatBits(event.y));
  Put32(mutable_packet.data() + kHeaderSize + 16U, FloatBits(event.delta_x));
  Put32(mutable_packet.data() + kHeaderSize + 20U, FloatBits(event.delta_y));
  Put32(mutable_packet.data() + kHeaderSize + 24U, FloatBits(event.pressure));
  Put32(mutable_packet.data() + kHeaderSize + 28U, 0);
  return SendPacket(socket_fd, mutable_packet.data(), kInputPacketSize,
                    nullptr, 0, error);
}

bool ReceiveWebViewFrameMessage(int socket_fd,
                                WebViewFrameMessage* message,
                                std::string* error) {
  if (message == nullptr) {
    SetError(error, "message output is null");
    return false;
  }
  message->Reset();
  if (!IsSeqPacketUnixSocket(socket_fd, error)) return false;

  std::array<unsigned char, kMaxPacketSize> packet{};
  struct iovec vector {};
  vector.iov_base = packet.data();
  vector.iov_len = packet.size();
  constexpr std::size_t kControlCapacity = 16;
  alignas(struct cmsghdr)
      std::array<unsigned char, CMSG_SPACE(sizeof(int) * kControlCapacity)>
          control{};
  struct msghdr wire {};
  wire.msg_iov = &vector;
  wire.msg_iovlen = 1;
  wire.msg_control = control.data();
  wire.msg_controllen = control.size();

  int receive_flags = MSG_TRUNC;
#ifdef MSG_CMSG_CLOEXEC
  receive_flags |= MSG_CMSG_CLOEXEC;
#endif
  ssize_t received = -1;
  do {
    received = recvmsg(socket_fd, &wire, receive_flags);
  } while (received < 0 && errno == EINTR);
  if (received == 0) {
    errno = ECONNRESET;
    SetError(error, "frame socket reached EOF");
    return false;
  }
  if (received < 0) {
    SetError(error, "frame socket receive failed");
    return false;
  }

  std::array<int, kControlCapacity> received_fds{};
  std::size_t fd_count = 0;
  bool malformed_control = false;
  for (struct cmsghdr* cmsg = CMSG_FIRSTHDR(&wire); cmsg != nullptr;
       cmsg = CMSG_NXTHDR(&wire, cmsg)) {
    if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS ||
        cmsg->cmsg_len < CMSG_LEN(0)) {
      malformed_control = true;
      continue;
    }
    const std::size_t bytes = cmsg->cmsg_len - CMSG_LEN(0);
    if (bytes % sizeof(int) != 0) {
      malformed_control = true;
      continue;
    }
    const std::size_t count = bytes / sizeof(int);
    const auto* data =
        reinterpret_cast<const unsigned char*>(CMSG_DATA(cmsg));
    for (std::size_t i = 0; i < count; ++i) {
      int fd = -1;
      std::memcpy(&fd, data + i * sizeof(int), sizeof(int));
      if (fd_count < received_fds.size()) {
        const int descriptor_flags = fcntl(fd, F_GETFD);
        if (descriptor_flags < 0 ||
            fcntl(fd, F_SETFD, descriptor_flags | FD_CLOEXEC) != 0) {
          malformed_control = true;
        }
        received_fds[fd_count++] = fd;
      } else {
        if (fd >= 0) close(fd);
        malformed_control = true;
      }
    }
  }

  if ((wire.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) != 0 ||
      static_cast<std::size_t>(received) > packet.size() ||
      malformed_control) {
    CloseFds(received_fds.data(), fd_count);
    SetError(error, "frame packet or ancillary descriptor data was truncated or malformed");
    return false;
  }
  if (!Decode(packet.data(), static_cast<std::size_t>(received), fd_count,
              message, error)) {
    CloseFds(received_fds.data(), fd_count);
    return false;
  }

  if (message->type == WebViewFrameMessageType::kFrameReady) {
    for (std::uint32_t i = 0; i < message->frame.plane_count; ++i) {
      message->plane_fds[i] = received_fds[i];
      received_fds[i] = -1;
    }
    if (message->has_rendering_fence) {
      message->rendering_fence_fd = received_fds[message->frame.plane_count];
      received_fds[message->frame.plane_count] = -1;
    }
  } else if (message->has_release_fence) {
    message->release_fence_fd = received_fds[0];
    received_fds[0] = -1;
  }
  CloseFds(received_fds.data(), fd_count);
  return true;
}

}  // namespace mocktail::runtime
