#include "mocktail_wpe_platform.h"

#include "runtime/webview_helper_launcher.h"

#include <wpe/webkit.h>
#include <glib-unix.h>

#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <string>
#include <string_view>

namespace {

constexpr int kControlDescriptor = 198;
constexpr std::size_t kInitialRequestLimit =
    mocktail::runtime::kMaximumWebViewUrlBytes + 64;

struct ProbeContext {
  GMainLoop* loop = nullptr;
  WebKitWebView* web_view = nullptr;
  WPEView* wpe_view = nullptr;
  WPEToplevel* toplevel = nullptr;
};

bool ReadInitialRequest(std::string* request) {
  char buffer[4096];
  while (true) {
    const ssize_t count = read(STDIN_FILENO, buffer, sizeof(buffer));
    if (count < 0 && errno == EINTR) {
      continue;
    }
    if (count <= 0) {
      return count == 0 && !request->empty();
    }
    if (request->size() + static_cast<std::size_t>(count) >
        kInitialRequestLimit) {
      return false;
    }
    request->append(buffer, static_cast<std::size_t>(count));
  }
}

bool SendReadyEvent() {
  std::string packet;
  if (!mocktail::runtime::EncodeWebViewHelperEventPacket(
          mocktail::runtime::WebViewHelperEventType::kReady, {}, &packet)) {
    return false;
  }
  ssize_t sent = -1;
  do {
    sent = send(kControlDescriptor, packet.data(), packet.size(), MSG_NOSIGNAL);
  } while (sent < 0 && errno == EINTR);
  return sent == static_cast<ssize_t>(packet.size());
}

gboolean ControlChannelDispatch(gint fd, GIOCondition condition,
                                gpointer user_data) {
  auto* context = static_cast<ProbeContext*>(user_data);
  if ((condition & (G_IO_ERR | G_IO_HUP | G_IO_NVAL)) != 0) {
    g_main_loop_quit(context->loop);
    return G_SOURCE_REMOVE;
  }

  char packet[mocktail::runtime::kMaximumWebViewControlPacketBytes] = {};
  const ssize_t count =
      recv(fd, packet, sizeof(packet), MSG_DONTWAIT | MSG_TRUNC);
  if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
    return G_SOURCE_CONTINUE;
  }
  if (count <= 0 || static_cast<std::size_t>(count) > sizeof(packet)) {
    g_main_loop_quit(context->loop);
    return G_SOURCE_REMOVE;
  }

  mocktail::runtime::WebViewHelperControlCommand command;
  std::string error;
  if (!mocktail::runtime::DecodeWebViewHelperControlPacket(
          std::string_view(packet, static_cast<std::size_t>(count)),
          &command, &error)) {
    g_warning("R36 WPE probe rejected a control packet: %s", error.c_str());
    return G_SOURCE_CONTINUE;
  }

  switch (command.operation) {
    case mocktail::runtime::WebViewHelperControlOperation::kLoadUrl:
      webkit_web_view_load_uri(context->web_view, command.payload.c_str());
      break;
    case mocktail::runtime::WebViewHelperControlOperation::kSetTitle:
      wpe_toplevel_set_title(context->toplevel, command.payload.c_str());
      break;
    case mocktail::runtime::WebViewHelperControlOperation::kSetVisible:
      wpe_view_set_visible(context->wpe_view, command.visible);
      break;
    case mocktail::runtime::WebViewHelperControlOperation::kEvaluateJavaScript:
      webkit_web_view_evaluate_javascript(
          context->web_view, command.payload.c_str(), -1, nullptr, nullptr,
          nullptr, nullptr, nullptr);
      break;
    case mocktail::runtime::WebViewHelperControlOperation::kClose:
      g_main_loop_quit(context->loop);
      return G_SOURCE_REMOVE;
    case mocktail::runtime::WebViewHelperControlOperation::kSetBackNavigationDisabled:
    case mocktail::runtime::WebViewHelperControlOperation::kSetShowDomainAsTitle:
    case mocktail::runtime::WebViewHelperControlOperation::kSetRobloxCookie:
    case mocktail::runtime::WebViewHelperControlOperation::kClearRobloxCookie:
    case mocktail::runtime::WebViewHelperControlOperation::kRetainPersistentRobloxCookie:
      // This executable is a WPE platform bring-up probe, not the production
      // Roblox helper; auth/cookie/bridge operations are intentionally absent.
      break;
  }
  return G_SOURCE_CONTINUE;
}

void WebProcessTerminated(WebKitWebView*, WebKitWebProcessTerminationReason,
                          gpointer user_data) {
  auto* context = static_cast<ProbeContext*>(user_data);
  g_warning("WPE web process terminated during the R36 platform probe");
  g_main_loop_quit(context->loop);
}

}  // namespace

int main() {
  std::string request;
  if (!ReadInitialRequest(&request)) {
    g_printerr("R36 WPE probe did not receive a valid launcher request\n");
    return 2;
  }

  std::string url;
  std::string decode_error;
  if (!mocktail::runtime::DecodeWebViewRequest(request, &url, &decode_error)) {
    g_printerr("R36 WPE probe rejected the initial URL: %s\\n", decode_error.c_str());
    return 2;
  }

  WPEDisplay* display = mocktail_r36_wpe_display_new();
  GError* display_error = nullptr;
  if (!wpe_display_connect(display, &display_error)) {
    g_printerr("R36 WPE display connection failed: %s\\n",
               display_error != nullptr ? display_error->message : "unknown error");
    g_clear_error(&display_error);
    g_object_unref(display);
    return 3;
  }

  auto* web_view = WEBKIT_WEB_VIEW(
      g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, nullptr));
  WPEView* wpe_view = webkit_web_view_get_wpe_view(web_view);
  if (wpe_view == nullptr) {
    g_printerr("WPE WebKit did not create a WPEView\n");
    g_object_unref(web_view);
    g_object_unref(display);
    return 3;
  }

  WPEToplevel* toplevel = wpe_display_create_toplevel(display, 1);
  if (toplevel == nullptr) {
    g_printerr("R36 WPE display did not create a logical toplevel\n");
    g_object_unref(web_view);
    g_object_unref(display);
    return 3;
  }
  wpe_toplevel_set_title(toplevel, "Mocktail R36 WPE platform probe");
  wpe_toplevel_resize(toplevel, 720, 720);
  wpe_view_set_toplevel(wpe_view, toplevel);

  ProbeContext context;
  context.loop = g_main_loop_new(nullptr, FALSE);
  context.web_view = web_view;
  context.wpe_view = wpe_view;
  context.toplevel = toplevel;
  g_signal_connect(web_view, "web-process-terminated",
                   G_CALLBACK(WebProcessTerminated), &context);

  const guint control_source = g_unix_fd_add_full(
      G_PRIORITY_DEFAULT, kControlDescriptor,
      static_cast<GIOCondition>(G_IO_IN | G_IO_ERR | G_IO_HUP | G_IO_NVAL),
      ControlChannelDispatch, &context, nullptr);
  if (control_source == 0 || !SendReadyEvent()) {
    g_printerr("R36 WPE probe could not initialize its control channel\n");
    if (control_source != 0) {
      g_source_remove(control_source);
    }
    g_main_loop_unref(context.loop);
    g_object_unref(toplevel);
    g_object_unref(web_view);
    g_object_unref(display);
    return 4;
  }

  webkit_web_view_load_uri(web_view, url.c_str());
  g_main_loop_run(context.loop);

  g_source_remove(control_source);
  g_main_loop_unref(context.loop);
  g_object_unref(toplevel);
  g_object_unref(web_view);
  g_object_unref(display);
  return 0;
}
