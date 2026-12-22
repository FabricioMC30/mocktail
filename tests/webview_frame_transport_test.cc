#include "runtime/webview_frame_transport.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <limits>
#include <string>

#include <gtest/gtest.h>

namespace mocktail::runtime {
namespace {

class SocketPair final {
 public:
  SocketPair() {
    descriptors_[0] = -1;
    descriptors_[1] = -1;
    valid_ = socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0,
                        descriptors_.data()) == 0;
  }
  ~SocketPair() {
    for (int fd : descriptors_) {
      if (fd >= 0) close(fd);
    }
  }
  bool valid() const { return valid_; }
  int sender() const { return descriptors_[0]; }
  int receiver() const { return descriptors_[1]; }
 private:
  std::array<int, 2> descriptors_{};
  bool valid_ = false;
};

class Pipe final {
 public:
  Pipe() {
    descriptors_[0] = -1;
    descriptors_[1] = -1;
    valid_ = pipe(descriptors_.data()) == 0;
  }
  ~Pipe() {
    for (int fd : descriptors_) {
      if (fd >= 0) close(fd);
    }
  }
  bool valid() const { return valid_; }
  int read_end() const { return descriptors_[0]; }
 private:
  std::array<int, 2> descriptors_{};
  bool valid_ = false;
};

WebViewFrameMetadata ValidFrame() {
  WebViewFrameMetadata frame{};
  frame.frame_id = 17;
  frame.surface_generation = 4;
  frame.width = 720;
  frame.height = 720;
  frame.pixel_format = 0x34325241;  // DRM_FORMAT_ARGB8888.
  frame.modifier = 0;
  frame.plane_count = 2;
  frame.planes[0] = {2880, 0};
  frame.planes[1] = {1440, 2073600};
  return frame;
}

TEST(WebViewFrameTransportTest, TransfersPlaneAndRenderingFenceDescriptors) {
  SocketPair sockets;
  Pipe plane0;
  Pipe plane1;
  Pipe fence;
  ASSERT_TRUE(sockets.valid());
  ASSERT_TRUE(plane0.valid());
  ASSERT_TRUE(plane1.valid());
  ASSERT_TRUE(fence.valid());

  const WebViewFrameMetadata frame = ValidFrame();
  const int planes[] = {plane0.read_end(), plane1.read_end()};
  std::string error;
  ASSERT_TRUE(SendWebViewFrameReady(sockets.sender(), frame, planes, 2,
                                    fence.read_end(), &error)) << error;

  WebViewFrameMessage message;
  ASSERT_TRUE(ReceiveWebViewFrameMessage(sockets.receiver(), &message, &error))
      << error;
  EXPECT_EQ(message.type, WebViewFrameMessageType::kFrameReady);
  EXPECT_EQ(message.frame.frame_id, frame.frame_id);
  EXPECT_EQ(message.frame.surface_generation, frame.surface_generation);
  EXPECT_EQ(message.frame.width, frame.width);
  EXPECT_EQ(message.frame.height, frame.height);
  EXPECT_EQ(message.frame.pixel_format, frame.pixel_format);
  EXPECT_EQ(message.frame.modifier, frame.modifier);
  EXPECT_EQ(message.frame.plane_count, frame.plane_count);
  ASSERT_EQ(message.plane_fds.size(), 2U);
  EXPECT_GE(message.plane_fds[0], 0);
  EXPECT_GE(message.plane_fds[1], 0);
  EXPECT_GE(message.rendering_fence_fd, 0);
  EXPECT_TRUE(message.has_rendering_fence);
  EXPECT_NE(message.plane_fds[0], plane0.read_end());
  EXPECT_NE(message.rendering_fence_fd, fence.read_end());

  const int received_plane_fd = message.plane_fds[0];
  const int flags = fcntl(received_plane_fd, F_GETFD);
  ASSERT_NE(flags, -1);
  EXPECT_NE(flags & FD_CLOEXEC, 0);
  message.Reset();
  EXPECT_EQ(fcntl(received_plane_fd, F_GETFD), -1);
  EXPECT_EQ(errno, EBADF);
}

TEST(WebViewFrameTransportTest, TransfersLifecycleMessagesAndReleaseFence) {
  SocketPair sockets;
  Pipe fence;
  ASSERT_TRUE(sockets.valid());
  ASSERT_TRUE(fence.valid());
  std::string error;

  ASSERT_TRUE(SendWebViewFrameEvent(
      sockets.sender(), WebViewFrameMessageType::kFrameRendered, 8, 2, 0, -1,
      &error)) << error;
  WebViewFrameMessage rendered;
  ASSERT_TRUE(ReceiveWebViewFrameMessage(sockets.receiver(), &rendered,
                                         &error)) << error;
  EXPECT_EQ(rendered.type, WebViewFrameMessageType::kFrameRendered);
  EXPECT_EQ(rendered.frame.frame_id, 8U);
  EXPECT_EQ(rendered.frame.surface_generation, 2U);
  EXPECT_TRUE(rendered.plane_fds.empty());
  EXPECT_EQ(rendered.rendering_fence_fd, -1);

  ASSERT_TRUE(SendWebViewFrameEvent(
      sockets.sender(), WebViewFrameMessageType::kFrameRelease, 8, 2, 0,
      fence.read_end(), &error)) << error;
  WebViewFrameMessage released;
  ASSERT_TRUE(ReceiveWebViewFrameMessage(sockets.receiver(), &released,
                                         &error)) << error;
  EXPECT_EQ(released.type, WebViewFrameMessageType::kFrameRelease);
  EXPECT_TRUE(released.has_release_fence);
  EXPECT_GE(released.release_fence_fd, 0);

  ASSERT_TRUE(SendWebViewFrameEvent(
      sockets.sender(), WebViewFrameMessageType::kFrameError, 8, 2, 19, -1,
      &error)) << error;
  WebViewFrameMessage failed;
  ASSERT_TRUE(ReceiveWebViewFrameMessage(sockets.receiver(), &failed,
                                         &error)) << error;
  EXPECT_EQ(failed.type, WebViewFrameMessageType::kFrameError);
  EXPECT_EQ(failed.error_code, 19U);
}

TEST(WebViewFrameTransportTest, RejectsInvalidMetadataAndDescriptorCounts) {
  SocketPair sockets;
  Pipe plane;
  ASSERT_TRUE(sockets.valid());
  ASSERT_TRUE(plane.valid());
  std::string error;
  WebViewFrameMetadata frame = ValidFrame();
  const int plane_fd = plane.read_end();

  frame.width = 0;
  EXPECT_FALSE(SendWebViewFrameReady(sockets.sender(), frame, &plane_fd, 1, -1,
                                     &error));
  frame = ValidFrame();
  EXPECT_FALSE(SendWebViewFrameReady(sockets.sender(), frame, &plane_fd, 1, -1,
                                     &error));
  EXPECT_FALSE(SendWebViewFrameEvent(
      sockets.sender(), WebViewFrameMessageType::kFrameRelease, 0, 1, 0, -1,
      &error));
  EXPECT_FALSE(SendWebViewFrameEvent(
      sockets.sender(), WebViewFrameMessageType::kFrameError, 1, 1, 0, -1,
      &error));
}

TEST(WebViewFrameTransportTest, TransfersPointerAndKeyboardInputEvents) {
  SocketPair sockets;
  ASSERT_TRUE(sockets.valid());
  std::string error;

  WebViewInputEvent pointer{};
  pointer.sequence = 23;
  pointer.surface_generation = 7;
  pointer.type = WebViewInputEventType::kPointerMove;
  pointer.surface_width = 720;
  pointer.surface_height = 720;
  pointer.timestamp_ms = 321;
  pointer.modifiers = 3;
  pointer.x = 120.5f;
  pointer.y = 456.25f;
  pointer.delta_x = 1.0f;
  pointer.delta_y = -2.0f;
  ASSERT_TRUE(SendWebViewInputEvent(sockets.sender(), pointer, &error)) << error;

  WebViewFrameMessage received;
  ASSERT_TRUE(ReceiveWebViewFrameMessage(sockets.receiver(), &received, &error))
      << error;
  ASSERT_TRUE(received.has_input_event);
  EXPECT_EQ(received.type, WebViewFrameMessageType::kInputEvent);
  EXPECT_EQ(received.input_event.sequence, 23U);
  EXPECT_EQ(received.input_event.surface_generation, 7U);
  EXPECT_EQ(received.input_event.type, WebViewInputEventType::kPointerMove);
  EXPECT_FLOAT_EQ(received.input_event.x, 120.5f);
  EXPECT_FLOAT_EQ(received.input_event.y, 456.25f);
  EXPECT_FLOAT_EQ(received.input_event.delta_y, -2.0f);
  EXPECT_EQ(received.input_event.modifiers, 3U);

  WebViewInputEvent key{};
  key.sequence = 24;
  key.surface_generation = 7;
  key.type = WebViewInputEventType::kKeyboard;
  key.surface_width = 720;
  key.surface_height = 720;
  key.timestamp_ms = 322;
  key.code = 30;       // Linux evdev keycode.
  key.code2 = 'a';     // XKB keysym.
  key.flags = 1;       // key down.
  ASSERT_TRUE(SendWebViewInputEvent(sockets.sender(), key, &error)) << error;
  WebViewFrameMessage received_key;
  ASSERT_TRUE(ReceiveWebViewFrameMessage(sockets.receiver(), &received_key,
                                         &error)) << error;
  ASSERT_TRUE(received_key.has_input_event);
  EXPECT_EQ(received_key.input_event.type, WebViewInputEventType::kKeyboard);
  EXPECT_EQ(received_key.input_event.code, 30U);
  EXPECT_EQ(received_key.input_event.code2, static_cast<std::uint32_t>('a'));
  EXPECT_EQ(received_key.input_event.flags, 1U);

  WebViewInputEvent scroll{};
  scroll.sequence = 25;
  scroll.surface_generation = 7;
  scroll.type = WebViewInputEventType::kPointerScroll;
  scroll.surface_width = 720;
  scroll.surface_height = 720;
  scroll.timestamp_ms = 323;
  scroll.flags = 0x0c;  // precise wheel delta + scroll-stop marker.
  scroll.delta_x = 1.25f;
  scroll.delta_y = -3.5f;
  ASSERT_TRUE(SendWebViewInputEvent(sockets.sender(), scroll, &error)) << error;
  WebViewFrameMessage received_scroll;
  ASSERT_TRUE(ReceiveWebViewFrameMessage(sockets.receiver(), &received_scroll,
                                         &error)) << error;
  ASSERT_TRUE(received_scroll.has_input_event);
  EXPECT_EQ(received_scroll.input_event.flags, 0x0cU);
  EXPECT_FLOAT_EQ(received_scroll.input_event.delta_x, 1.25f);
  EXPECT_FLOAT_EQ(received_scroll.input_event.delta_y, -3.5f);

  key.sequence = 26;
  key.flags = 3;  // key down + repeat.
  ASSERT_TRUE(SendWebViewInputEvent(sockets.sender(), key, &error)) << error;
  WebViewFrameMessage received_repeat;
  ASSERT_TRUE(ReceiveWebViewFrameMessage(sockets.receiver(), &received_repeat,
                                         &error)) << error;
  ASSERT_TRUE(received_repeat.has_input_event);
  EXPECT_EQ(received_repeat.input_event.flags, 3U);
}

TEST(WebViewFrameTransportTest, RejectsInvalidInputEvents) {
  SocketPair sockets;
  ASSERT_TRUE(sockets.valid());
  WebViewInputEvent event{};
  event.sequence = 1;
  event.surface_generation = 1;
  event.type = WebViewInputEventType::kTouch;
  event.surface_width = 720;
  event.surface_height = 720;
  event.x = std::numeric_limits<float>::quiet_NaN();
  std::string error;
  EXPECT_FALSE(SendWebViewInputEvent(sockets.sender(), event, &error));
  event.x = 0.5f;
  event.pressure = 2.0f;
  EXPECT_FALSE(SendWebViewInputEvent(sockets.sender(), event, &error));
}

TEST(WebViewFrameTransportTest, RejectsNonSequencePacketSockets) {
  int sockets[2] = {-1, -1};
  ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets), 0);
  std::string error;
  EXPECT_FALSE(SendWebViewFrameEvent(
      sockets[0], WebViewFrameMessageType::kFrameRendered, 1, 1, 0, -1,
      &error));
  WebViewFrameMessage message;
  EXPECT_FALSE(ReceiveWebViewFrameMessage(sockets[1], &message, &error));
  close(sockets[0]);
  close(sockets[1]);
}

TEST(WebViewFrameTransportTest, RejectsMalformedPacket) {
  SocketPair sockets;
  ASSERT_TRUE(sockets.valid());
  std::array<unsigned char, 64> packet{};
  ASSERT_EQ(send(sockets.sender(), packet.data(), packet.size(), MSG_NOSIGNAL),
            static_cast<ssize_t>(packet.size()));
  WebViewFrameMessage message;
  std::string error;
  EXPECT_FALSE(
      ReceiveWebViewFrameMessage(sockets.receiver(), &message, &error));
  EXPECT_FALSE(error.empty());
}

}  // namespace
}  // namespace mocktail
