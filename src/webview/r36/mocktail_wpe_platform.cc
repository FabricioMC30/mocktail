#include "mocktail_wpe_platform.h"

#include "runtime/webview_frame_transport.h"
#include <wpe/wpe-platform.h>


#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <gbm.h>
#include <glib-unix.h>

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace {

constexpr int kFrameSocketDescriptor = 199;
constexpr guint kMaximumPendingFrames = 3;
constexpr int kDefaultSurfaceWidth = 720;
constexpr int kDefaultSurfaceHeight = 720;

struct PendingFrame final {
  WPEView* view = nullptr;
  WPEBuffer* buffer = nullptr;
  guint64 generation = 0;
  bool rendered = false;
};

typedef struct _MocktailR36WpeDisplay {
  WPEDisplay parent_instance;
} MocktailR36WpeDisplay;

typedef struct _MocktailR36WpeDisplayClass {
  WPEDisplayClass parent_class;
} MocktailR36WpeDisplayClass;

typedef struct _MocktailR36WpeToplevel {
  WPEToplevel parent_instance;
} MocktailR36WpeToplevel;

typedef struct _MocktailR36WpeToplevelClass {
  WPEToplevelClass parent_class;
} MocktailR36WpeToplevelClass;

typedef struct _MocktailR36WpeView {
  WPEView parent_instance;
} MocktailR36WpeView;

typedef struct _MocktailR36WpeViewClass {
  WPEViewClass parent_class;
} MocktailR36WpeViewClass;

typedef struct _MocktailR36WpeDisplayPrivate {
  int frame_fd;
  int drm_fd;
  struct gbm_device* gbm_device;
  EGLDisplay egl_display;
  WPEDRMDevice* drm_device;
  guint frame_source_id;
  guint64 next_frame_id;
  guint64 next_surface_generation;
  GHashTable* pending_frames;
  GHashTable* views_by_generation;
} MocktailR36WpeDisplayPrivate;

G_DEFINE_TYPE_WITH_PRIVATE(MocktailR36WpeDisplay, mocktail_r36_wpe_display,
                           WPE_TYPE_DISPLAY)
G_DEFINE_TYPE(MocktailR36WpeToplevel, mocktail_r36_wpe_toplevel,
              WPE_TYPE_TOPLEVEL)
G_DEFINE_TYPE(MocktailR36WpeView, mocktail_r36_wpe_view, WPE_TYPE_VIEW)

#define MOCKTAIL_R36_WPE_DISPLAY(object) \
  (G_TYPE_CHECK_INSTANCE_CAST((object), mocktail_r36_wpe_display_get_type(), \
                              MocktailR36WpeDisplay))
#define MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(object) \
  (static_cast<MocktailR36WpeDisplayPrivate*>( \
      mocktail_r36_wpe_display_get_instance_private( \
          MOCKTAIL_R36_WPE_DISPLAY(object))))

void PendingFrameDestroy(gpointer data) {
  auto* frame = static_cast<PendingFrame*>(data);
  if (frame == nullptr) {
    return;
  }
  if (frame->buffer != nullptr) {
    g_object_unref(frame->buffer);
  }
  if (frame->view != nullptr) {
    g_object_unref(frame->view);
  }
  g_free(frame);
}

void ReleasePendingFrame(WPEView* view, WPEBuffer* buffer,
                         bool already_rendered) {
  if (!already_rendered) {
    wpe_view_buffer_rendered(view, buffer);
  }
  wpe_view_buffer_released(view, buffer);
}

void ReleaseAllPendingFrames(MocktailR36WpeDisplayPrivate* priv) {
  if (priv == nullptr || priv->pending_frames == nullptr) return;
  GHashTableIter iterator;
  gpointer value = nullptr;
  g_hash_table_iter_init(&iterator, priv->pending_frames);
  while (g_hash_table_iter_next(&iterator, nullptr, &value)) {
    auto* pending = static_cast<PendingFrame*>(value);
    ReleasePendingFrame(pending->view, pending->buffer, pending->rendered);
    g_hash_table_iter_remove(&iterator);
  }
}

void DispatchInputEvent(MocktailR36WpeDisplayPrivate* priv,
                        const mocktail::runtime::WebViewInputEvent& input);

gboolean FrameChannelDispatch(gint fd, GIOCondition condition,
                              gpointer user_data) {
  auto* display = WPE_DISPLAY(user_data);
  auto* priv = MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(display);

  if ((condition & (G_IO_ERR | G_IO_HUP | G_IO_NVAL)) != 0) {
    g_warning("R36 WPE frame channel closed or failed");
    ReleaseAllPendingFrames(priv);
    priv->frame_source_id = 0;
    return G_SOURCE_REMOVE;
  }

  while ((condition & G_IO_IN) != 0) {
    mocktail::runtime::WebViewFrameMessage message;
    std::string error;
    errno = 0;
    if (!mocktail::runtime::ReceiveWebViewFrameMessage(fd, &message, &error)) {
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        break;
      }
      g_warning("R36 WPE frame acknowledgement rejected: %s",
                error.c_str());
      if (errno == 0) {
        // A malformed packet was consumed; skip it and keep the channel alive.
        continue;
      }
      ReleaseAllPendingFrames(priv);
      priv->frame_source_id = 0;
      return G_SOURCE_REMOVE;
    }

    if (message.type ==
        mocktail::runtime::WebViewFrameMessageType::kInputEvent) {
      if (message.has_input_event) {
        DispatchInputEvent(priv, message.input_event);
      }
      continue;
    }

    if (message.type !=
            mocktail::runtime::WebViewFrameMessageType::kFrameRendered &&
        message.type !=
            mocktail::runtime::WebViewFrameMessageType::kFrameRelease &&
        message.type !=
            mocktail::runtime::WebViewFrameMessageType::kFrameError) {
      g_warning("Unexpected packet on the R36 WPE frame acknowledgement channel");
      continue;
    }

    const guint64 frame_id = message.frame.frame_id;
    gpointer value = nullptr;
    if (!g_hash_table_lookup_extended(priv->pending_frames, &frame_id,
                                      nullptr, &value)) {
      g_warning("R36 WPE received an acknowledgement for unknown frame %"
               G_GUINT64_FORMAT, frame_id);
      continue;
    }
    auto* pending = static_cast<PendingFrame*>(value);
    if (message.frame.surface_generation != pending->generation) {
      g_warning("R36 WPE ignored a stale frame generation");
      continue;
    }

    if (message.type ==
        mocktail::runtime::WebViewFrameMessageType::kFrameRendered) {
      if (!pending->rendered) {
        wpe_view_buffer_rendered(pending->view, pending->buffer);
        pending->rendered = true;
      }
      continue;
    }

    // FRAME_RELEASE and FRAME_ERROR both terminate ownership. A normal release
    // may include a native fence; WPEBuffer takes ownership of that descriptor.
    if (message.type ==
            mocktail::runtime::WebViewFrameMessageType::kFrameRelease &&
        message.has_release_fence && message.release_fence_fd >= 0) {
      wpe_buffer_set_release_fence(pending->buffer,
                                   message.release_fence_fd);
      message.release_fence_fd = -1;
    }
    ReleasePendingFrame(pending->view, pending->buffer, pending->rendered);
    g_hash_table_remove(priv->pending_frames, &frame_id);
  }

  return G_SOURCE_CONTINUE;
}

gboolean MocktailR36WpeDisplayConnect(WPEDisplay* display,
                                      GError** error) {
  auto* priv = MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(display);
  if (priv->frame_fd < 0) {
    g_set_error_literal(error, WPE_DISPLAY_ERROR,
                        WPE_DISPLAY_ERROR_CONNECTION_FAILED,
                        "R36 WPE helper requires the inherited frame socket at fd 199");
    return FALSE;
  }

  int socket_type = 0;
  socklen_t socket_type_size = sizeof(socket_type);
  struct sockaddr_un address {};
  socklen_t address_size = sizeof(address);
  if (getsockopt(priv->frame_fd, SOL_SOCKET, SO_TYPE, &socket_type,
                 &socket_type_size) != 0 ||
      socket_type != SOCK_SEQPACKET ||
      getsockname(priv->frame_fd, reinterpret_cast<struct sockaddr*>(&address),
                  &address_size) != 0 ||
      address.sun_family != AF_UNIX) {
    g_set_error_literal(error, WPE_DISPLAY_ERROR,
                        WPE_DISPLAY_ERROR_CONNECTION_FAILED,
                        "R36 WPE fd 199 is not an AF_UNIX/SOCK_SEQPACKET socket");
    return FALSE;
  }

  if (priv->frame_source_id == 0) {
    priv->frame_source_id = g_unix_fd_add_full(
        G_PRIORITY_DEFAULT, priv->frame_fd,
        static_cast<GIOCondition>(G_IO_IN | G_IO_ERR | G_IO_HUP | G_IO_NVAL),
        FrameChannelDispatch, display, nullptr);
  }
  if (priv->frame_source_id == 0) {
    g_set_error_literal(error, WPE_DISPLAY_ERROR,
                        WPE_DISPLAY_ERROR_CONNECTION_FAILED,
                        "Could not watch the R36 WPE frame socket");
    return FALSE;
  }
  return TRUE;
}

void DestroyWeakView(gpointer data) {
  auto* weak = static_cast<GWeakRef*>(data);
  if (weak != nullptr) {
    g_weak_ref_clear(weak);
    g_free(weak);
  }
}

WPEView* FindViewForGeneration(MocktailR36WpeDisplayPrivate* priv,
                               guint64 generation) {
  if (priv->views_by_generation == nullptr || generation == 0) return nullptr;
  auto* weak = static_cast<GWeakRef*>(
      g_hash_table_lookup(priv->views_by_generation, &generation));
  if (weak == nullptr) return nullptr;
  auto* view = WPE_VIEW(g_weak_ref_get(weak));
  if (view == nullptr) {
    // Remove an expired weak entry rather than ever routing stale input to a
    // different view that happens to be the only remaining registration.
    g_hash_table_remove(priv->views_by_generation, &generation);
  }
  return view;
}

void DispatchInputEvent(MocktailR36WpeDisplayPrivate* priv,
                        const mocktail::runtime::WebViewInputEvent& input) {
  WPEView* view = FindViewForGeneration(priv, input.surface_generation);
  if (view == nullptr) return;

  const WPEModifiers modifiers =
      static_cast<WPEModifiers>(input.modifiers);
  WPEEvent* event = nullptr;
  switch (input.type) {
    case mocktail::runtime::WebViewInputEventType::kPointerMove:
      event = wpe_event_pointer_move_new(
          WPE_EVENT_POINTER_MOVE, view, WPE_INPUT_SOURCE_MOUSE,
          input.timestamp_ms, modifiers, input.x, input.y,
          input.delta_x, input.delta_y);
      break;
    case mocktail::runtime::WebViewInputEventType::kPointerButton:
      event = wpe_event_pointer_button_new(
          (input.flags & 1U) != 0 ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP,
          view, WPE_INPUT_SOURCE_MOUSE, input.timestamp_ms, modifiers,
          input.code, input.x, input.y, input.code2 > 0 ? input.code2 : 1U);
      break;
    case mocktail::runtime::WebViewInputEventType::kPointerScroll:
      event = wpe_event_scroll_new(
          view, WPE_INPUT_SOURCE_MOUSE, input.timestamp_ms, modifiers,
          input.delta_x, input.delta_y, (input.flags & 4U) != 0,
          (input.flags & 8U) != 0, input.x, input.y);
      break;
    case mocktail::runtime::WebViewInputEventType::kKeyboard:
      event = wpe_event_keyboard_new(
          (input.flags & 1U) != 0 ? WPE_EVENT_KEYBOARD_KEY_DOWN
                                  : WPE_EVENT_KEYBOARD_KEY_UP,
          view, WPE_INPUT_SOURCE_KEYBOARD, input.timestamp_ms, modifiers,
          input.code, input.code2);
      break;
    case mocktail::runtime::WebViewInputEventType::kTouch: {
      WPEEventType type = WPE_EVENT_TOUCH_MOVE;
      switch (input.code2) {
        case 0: type = WPE_EVENT_TOUCH_DOWN; break;
        case 1: type = WPE_EVENT_TOUCH_MOVE; break;
        case 2: type = WPE_EVENT_TOUCH_UP; break;
        case 3: type = WPE_EVENT_TOUCH_CANCEL; break;
        default: break;
      }
      event = wpe_event_touch_new(type, view, WPE_INPUT_SOURCE_TOUCHSCREEN,
                                  input.timestamp_ms, modifiers,
                                  input.code, input.x, input.y);
      break;
    }
    case mocktail::runtime::WebViewInputEventType::kWindowFocus:
      if ((input.flags & 1U) != 0) wpe_view_focus_in(view);
      else wpe_view_focus_out(view);
      break;
    case mocktail::runtime::WebViewInputEventType::kSurfaceResize: {
      WPEToplevel* toplevel = wpe_view_get_toplevel(view);
      if (toplevel != nullptr) {
        wpe_toplevel_resize(toplevel, static_cast<int>(input.surface_width),
                            static_cast<int>(input.surface_height));
      }
      break;
    }
  }
  if (event != nullptr) {
    wpe_view_event(view, event);
    wpe_event_unref(event);
  }
  g_object_unref(view);
}

struct ViewRegistration final {
  GWeakRef display;
  guint64 generation = 0;
};

void RemoveViewRegistration(gpointer data) {
  auto* registration = static_cast<ViewRegistration*>(data);
  if (registration == nullptr) return;
  auto* display = WPE_DISPLAY(g_weak_ref_get(&registration->display));
  if (display != nullptr) {
    auto* priv = MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(display);
    if (priv->views_by_generation != nullptr) {
      g_hash_table_remove(priv->views_by_generation,
                          &registration->generation);
    }
    g_object_unref(display);
  }
  g_weak_ref_clear(&registration->display);
  g_free(registration);
}

WPEView* MocktailR36WpeDisplayCreateView(WPEDisplay* display) {
  auto* priv = MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(display);
  if (priv->next_surface_generation == G_MAXUINT64) return nullptr;

  auto* view = WPE_VIEW(g_object_new(
      mocktail_r36_wpe_view_get_type(), "display", display, nullptr));
  if (view == nullptr) return nullptr;

  const guint64 generation = ++priv->next_surface_generation;
  auto* stored_generation = g_new(guint64, 1);
  *stored_generation = generation;
  g_object_set_data_full(G_OBJECT(view), "mocktail-r36-surface-generation",
                         stored_generation, g_free);

  auto* registration = g_new0(ViewRegistration, 1);
  registration->generation = generation;
  g_weak_ref_init(&registration->display, G_OBJECT(display));
  g_object_set_data_full(G_OBJECT(view), "mocktail-r36-view-registration",
                         registration, RemoveViewRegistration);

  auto* weak = g_new0(GWeakRef, 1);
  g_weak_ref_init(weak, G_OBJECT(view));
  auto* key = g_new(guint64, 1);
  *key = generation;
  g_hash_table_insert(priv->views_by_generation, key, weak);
  return view;
}

WPEToplevel* MocktailR36WpeDisplayCreateToplevel(WPEDisplay* display,
                                                  guint max_views) {
  return WPE_TOPLEVEL(g_object_new(
      mocktail_r36_wpe_toplevel_get_type(), "display", display,
      "max-views", max_views, nullptr));
}

bool HasEglExtension(const char* extensions, const char* name) {
  if (extensions == nullptr || name == nullptr || *name == '\0') return false;
  const std::size_t length = std::strlen(name);
  const char* cursor = extensions;
  while ((cursor = std::strstr(cursor, name)) != nullptr) {
    const bool left_boundary =
        cursor == extensions || cursor[-1] == ' ';
    const char after = cursor[length];
    const bool right_boundary = after == '\0' || after == ' ';
    if (left_boundary && right_boundary) return true;
    cursor += length;
  }
  return false;
}

WPEBufferFormats* MocktailR36WpeDisplayGetPreferredBufferFormats(
    WPEDisplay* display) {
  auto* drm_device = wpe_display_get_drm_device(display);
  auto* builder = wpe_buffer_formats_builder_new(drm_device);
  if (builder == nullptr) return nullptr;
  wpe_buffer_formats_builder_append_group(
      builder, nullptr, WPE_BUFFER_FORMAT_USAGE_RENDERING);

  GError* error = nullptr;
  auto* egl_display = static_cast<EGLDisplay>(
      wpe_display_get_egl_display(display, &error));
  if (error != nullptr) g_error_free(error);
  if (egl_display == EGL_NO_DISPLAY || egl_display == nullptr) {
    // Return an explicit empty format set. Returning nullptr would make
    // WPEDisplay fall back to its generic list of every EGL DMA-BUF format.
    return wpe_buffer_formats_builder_end(builder);
  }

  const char* extensions = eglQueryString(egl_display, EGL_EXTENSIONS);
  if (!HasEglExtension(extensions, "EGL_EXT_image_dma_buf_import")) {
    return wpe_buffer_formats_builder_end(builder);
  }
  auto query_formats =
      reinterpret_cast<PFNEGLQUERYDMABUFFORMATSEXTPROC>(
          eglGetProcAddress("eglQueryDmaBufFormatsEXT"));
  if (query_formats == nullptr) {
    return wpe_buffer_formats_builder_end(builder);
  }

  EGLint format_count = 0;
  if (!query_formats(egl_display, 0, nullptr, &format_count) ||
      format_count <= 0 || format_count > 4096) {
    return wpe_buffer_formats_builder_end(builder);
  }
  std::vector<EGLint> formats(static_cast<std::size_t>(format_count));
  if (!query_formats(egl_display, format_count, formats.data(),
                     &format_count)) {
    return wpe_buffer_formats_builder_end(builder);
  }

  constexpr guint32 kDrmArgb8888 = 0x34325241U;  // AR24.
  constexpr guint32 kDrmXrgb8888 = 0x34325258U;  // XR24.
  constexpr guint64 kDrmFormatModifierInvalid =
      std::numeric_limits<guint64>::max();
  const bool modifier_extension =
      HasEglExtension(extensions,
                      "EGL_EXT_image_dma_buf_import_modifiers");
  auto query_modifiers =
      modifier_extension
          ? reinterpret_cast<PFNEGLQUERYDMABUFMODIFIERSEXTPROC>(
                eglGetProcAddress("eglQueryDmaBufModifiersEXT"))
          : nullptr;

  guint accepted = 0;
  for (const guint32 fourcc : {kDrmArgb8888, kDrmXrgb8888}) {
    if (std::find(formats.begin(), formats.end(),
                  static_cast<EGLint>(fourcc)) == formats.end()) {
      continue;
    }

    if (query_modifiers == nullptr) {
      // Match WPE's generic EGL path when the modifier query extension is
      // unavailable; the EGL implementation owns the implicit layout choice.
      wpe_buffer_formats_builder_append_format(
          builder, fourcc, kDrmFormatModifierInvalid);
      ++accepted;
      continue;
    }

    EGLint modifier_count = 0;
    if (!query_modifiers(egl_display, static_cast<EGLint>(fourcc), 0,
                         nullptr, nullptr, &modifier_count) ||
        modifier_count <= 0 || modifier_count > 4096) {
      continue;
    }
    std::vector<EGLuint64KHR> modifiers(
        static_cast<std::size_t>(modifier_count));
    std::vector<EGLBoolean> external_only(
        static_cast<std::size_t>(modifier_count), EGL_FALSE);
    if (!query_modifiers(egl_display, static_cast<EGLint>(fourcc),
                         modifier_count, modifiers.data(),
                         external_only.data(), &modifier_count)) {
      continue;
    }
    for (EGLint i = 0; i < modifier_count; ++i) {
      if (modifiers[static_cast<std::size_t>(i)] == 0 &&
          external_only[static_cast<std::size_t>(i)] == EGL_FALSE) {
        wpe_buffer_formats_builder_append_format(builder, fourcc, 0);
        ++accepted;
        break;
      }
    }
  }

  (void)accepted;
  return wpe_buffer_formats_builder_end(builder);
}

WPEDRMDevice* MocktailR36WpeDisplayGetDRMDevice(WPEDisplay* display) {
  auto* priv = MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(display);
  if (priv->drm_device != nullptr) {
    return priv->drm_device;
  }

  const char* primary = g_getenv("MOCKTAIL_WPE_DRM_PRIMARY_NODE");
  if (primary == nullptr || *primary == '\0') {
    primary = "/dev/dri/card0";
  }
  const char* render = g_getenv("MOCKTAIL_WPE_DRM_RENDER_NODE");
  if (render == nullptr || *render == '\0') {
    render = "/dev/dri/renderD128";
  }
  if (access(render, R_OK | W_OK) != 0) {
    render = nullptr;
  }
  if (access(primary, R_OK | W_OK) != 0 && render == nullptr) {
    return nullptr;
  }

  priv->drm_device = wpe_drm_device_new(primary, render);
  return priv->drm_device;
}

gpointer MocktailR36WpeDisplayGetEGLDisplay(WPEDisplay* display,
                                            GError** error) {
  auto* priv = MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(display);
  if (priv->egl_display != EGL_NO_DISPLAY) {
    return priv->egl_display;
  }

  auto* drm_device = wpe_display_get_drm_device(display);
  if (drm_device == nullptr) {
    g_set_error_literal(error, WPE_DISPLAY_ERROR,
                        WPE_DISPLAY_ERROR_NOT_SUPPORTED,
                        "No accessible R36 DRM device was found");
    return nullptr;
  }

  const char* render_node = wpe_drm_device_get_render_node(drm_device);
  const char* primary_node = wpe_drm_device_get_primary_node(drm_device);
  const char* candidates[] = {
      render_node != nullptr ? render_node : "",
      primary_node != nullptr ? primary_node : "", nullptr};

  PFNEGLGETPLATFORMDISPLAYEXTPROC get_platform_display =
      reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
          eglGetProcAddress("eglGetPlatformDisplayEXT"));
  if (get_platform_display == nullptr) {
    g_set_error_literal(error, WPE_DISPLAY_ERROR,
                        WPE_DISPLAY_ERROR_NOT_SUPPORTED,
                        "EGL_EXT_platform_base is required for GBM");
    return nullptr;
  }

  for (const char** candidate = candidates; *candidate != nullptr; ++candidate) {
    if (**candidate == '\0') {
      continue;
    }
    const int fd = open(*candidate, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
      continue;
    }
    struct gbm_device* gbm_device = gbm_create_device(fd);
    if (gbm_device == nullptr) {
      close(fd);
      continue;
    }

    EGLDisplay egl_display = get_platform_display(
        EGL_PLATFORM_GBM_KHR, gbm_device, nullptr);
    if (egl_display == EGL_NO_DISPLAY) {
      gbm_device_destroy(gbm_device);
      close(fd);
      continue;
    }

    priv->drm_fd = fd;
    priv->gbm_device = gbm_device;
    priv->egl_display = egl_display;
    return egl_display;
  }

  g_set_error_literal(error, WPE_DISPLAY_ERROR,
                      WPE_DISPLAY_ERROR_CONNECTION_FAILED,
                      "Could not open an R36 GBM device or create its EGL display");
  return nullptr;
}

gboolean MocktailR36WpeDisplayUseExplicitSync(WPEDisplay*) {
  // WPE waits for the rendering fence before render_buffer(). The parent
  // confirms GPU completion with FRAME_RELEASE, so a release fence is optional.
  return FALSE;
}

void MocktailR36WpeDisplayDispose(GObject* object) {
  auto* display = WPE_DISPLAY(object);
  auto* priv = MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(display);

  if (priv->frame_source_id != 0) {
    g_source_remove(priv->frame_source_id);
    priv->frame_source_id = 0;
  }

  if (priv->pending_frames != nullptr) {
    GHashTableIter iterator;
    gpointer value = nullptr;
    g_hash_table_iter_init(&iterator, priv->pending_frames);
    while (g_hash_table_iter_next(&iterator, nullptr, &value)) {
      auto* pending = static_cast<PendingFrame*>(value);
      ReleasePendingFrame(pending->view, pending->buffer, pending->rendered);
      g_hash_table_iter_remove(&iterator);
    }
    g_hash_table_unref(priv->pending_frames);
    priv->pending_frames = nullptr;
  }

  // Let WPEDisplay terminate EGL before destroying the GBM device it belongs to.
  G_OBJECT_CLASS(mocktail_r36_wpe_display_parent_class)->dispose(object);

  if (priv->views_by_generation != nullptr) {
    g_hash_table_unref(priv->views_by_generation);
    priv->views_by_generation = nullptr;
  }
  if (priv->drm_device != nullptr) {
    wpe_drm_device_unref(priv->drm_device);
    priv->drm_device = nullptr;
  }
  if (priv->gbm_device != nullptr) {
    gbm_device_destroy(priv->gbm_device);
    priv->gbm_device = nullptr;
  }
  if (priv->drm_fd >= 0) {
    close(priv->drm_fd);
    priv->drm_fd = -1;
  }
}

void MocktailR36WpeDisplayFinalize(GObject* object) {
  auto* priv = MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(object);
  if (priv->frame_fd >= 0) {
    close(priv->frame_fd);
    priv->frame_fd = -1;
  }
  G_OBJECT_CLASS(mocktail_r36_wpe_display_parent_class)->finalize(object);
}

void mocktail_r36_wpe_display_class_init(
    MocktailR36WpeDisplayClass* display_class) {
  GObjectClass* object_class = G_OBJECT_CLASS(display_class);
  object_class->dispose = MocktailR36WpeDisplayDispose;
  object_class->finalize = MocktailR36WpeDisplayFinalize;

  WPEDisplayClass* wpe_class = WPE_DISPLAY_CLASS(display_class);
  wpe_class->connect = MocktailR36WpeDisplayConnect;
  wpe_class->create_view = MocktailR36WpeDisplayCreateView;
  wpe_class->create_toplevel = MocktailR36WpeDisplayCreateToplevel;
  wpe_class->get_egl_display = MocktailR36WpeDisplayGetEGLDisplay;
  wpe_class->get_drm_device = MocktailR36WpeDisplayGetDRMDevice;
  wpe_class->get_preferred_buffer_formats =
      MocktailR36WpeDisplayGetPreferredBufferFormats;
  wpe_class->use_explicit_sync = MocktailR36WpeDisplayUseExplicitSync;
}

void mocktail_r36_wpe_display_init(MocktailR36WpeDisplay* self) {
  auto* priv = MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(self);
  priv->frame_fd = fcntl(kFrameSocketDescriptor, F_GETFD) >= 0
                       ? kFrameSocketDescriptor
                       : -1;
  priv->drm_fd = -1;
  priv->gbm_device = nullptr;
  priv->egl_display = EGL_NO_DISPLAY;
  priv->drm_device = nullptr;
  priv->frame_source_id = 0;
  priv->next_frame_id = 1;
  priv->next_surface_generation = 0;
  priv->pending_frames =
      g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free,
                            PendingFrameDestroy);
  priv->views_by_generation =
      g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free,
                            DestroyWeakView);
}

void MocktailR36WpeToplevelConstructed(GObject* object) {
  G_OBJECT_CLASS(mocktail_r36_wpe_toplevel_parent_class)->constructed(object);
  auto* toplevel = WPE_TOPLEVEL(object);
  wpe_toplevel_resized(toplevel, kDefaultSurfaceWidth, kDefaultSurfaceHeight);
  wpe_toplevel_state_changed(toplevel, WPE_TOPLEVEL_STATE_ACTIVE);
}

gboolean MocktailR36WpeToplevelResize(WPEToplevel* toplevel, int width,
                                      int height) {
  if (width <= 0 || height <= 0) {
    return FALSE;
  }
  wpe_toplevel_resized(toplevel, width, height);
  wpe_toplevel_foreach_view(
      toplevel,
      [](WPEToplevel* current, WPEView* view, gpointer) -> gboolean {
        int current_width = 0;
        int current_height = 0;
        wpe_toplevel_get_size(current, &current_width, &current_height);
        wpe_view_resized(view, current_width, current_height);
        return FALSE;
      },
      nullptr);
  return TRUE;
}

gboolean MocktailR36WpeToplevelSetFullscreen(WPEToplevel* toplevel,
                                             gboolean fullscreen) {
  auto state = wpe_toplevel_get_state(toplevel);
  if (fullscreen) {
    state = static_cast<WPEToplevelState>(state | WPE_TOPLEVEL_STATE_FULLSCREEN);
  } else {
    state = static_cast<WPEToplevelState>(state & ~WPE_TOPLEVEL_STATE_FULLSCREEN);
  }
  wpe_toplevel_state_changed(toplevel, state);
  return TRUE;
}

gboolean MocktailR36WpeToplevelSetMaximized(WPEToplevel* toplevel,
                                            gboolean maximized) {
  auto state = wpe_toplevel_get_state(toplevel);
  if (maximized) {
    state = static_cast<WPEToplevelState>(state | WPE_TOPLEVEL_STATE_MAXIMIZED);
  } else {
    state = static_cast<WPEToplevelState>(state & ~WPE_TOPLEVEL_STATE_MAXIMIZED);
  }
  wpe_toplevel_state_changed(toplevel, state);
  return TRUE;
}

gboolean MocktailR36WpeToplevelSetMinimized(WPEToplevel* toplevel) {
  auto state = wpe_toplevel_get_state(toplevel);
  state = static_cast<WPEToplevelState>(state & ~WPE_TOPLEVEL_STATE_ACTIVE);
  wpe_toplevel_state_changed(toplevel, state);
  return TRUE;
}

void mocktail_r36_wpe_toplevel_class_init(
    MocktailR36WpeToplevelClass* toplevel_class) {
  GObjectClass* object_class = G_OBJECT_CLASS(toplevel_class);
  object_class->constructed = MocktailR36WpeToplevelConstructed;

  WPEToplevelClass* wpe_class = WPE_TOPLEVEL_CLASS(toplevel_class);
  wpe_class->resize = MocktailR36WpeToplevelResize;
  wpe_class->set_fullscreen = MocktailR36WpeToplevelSetFullscreen;
  wpe_class->set_maximized = MocktailR36WpeToplevelSetMaximized;
  wpe_class->set_minimized = MocktailR36WpeToplevelSetMinimized;
}

void mocktail_r36_wpe_toplevel_init(MocktailR36WpeToplevel*) {}

void MocktailR36WpeViewToplevelChanged(WPEView* view, GParamSpec*,
                                       gpointer) {
  WPEToplevel* toplevel = wpe_view_get_toplevel(view);
  if (toplevel == nullptr) {
    wpe_view_focus_out(view);
    wpe_view_unmap(view);
    return;
  }

  int width = 0;
  int height = 0;
  wpe_toplevel_get_size(toplevel, &width, &height);
  if (width > 0 && height > 0) {
    wpe_view_resized(view, width, height);
  }
  wpe_view_map(view);
  wpe_view_focus_in(view);
}

gboolean MocktailR36WpeViewRenderBuffer(WPEView* view, WPEBuffer* buffer,
                                        const WPERectangle*, guint,
                                        GError** error) {
  if (!WPE_IS_BUFFER_DMA_BUF(buffer)) {
    g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED,
                        "R36 WPE frame is not a DMA-BUF buffer");
    return FALSE;
  }

  auto* display = WPE_DISPLAY(wpe_view_get_display(view));
  auto* priv = MOCKTAIL_R36_WPE_DISPLAY_GET_PRIVATE(display);
  if (g_hash_table_size(priv->pending_frames) >= kMaximumPendingFrames) {
    // Drop a superseded frame without handing its storage to the parent.
    wpe_view_buffer_rendered(view, buffer);
    wpe_view_buffer_released(view, buffer);
    return TRUE;
  }

  auto* dmabuf = WPE_BUFFER_DMA_BUF(buffer);
  const guint32 plane_count = wpe_buffer_dma_buf_get_n_planes(dmabuf);
  if (plane_count == 0 ||
      plane_count > mocktail::runtime::kMaximumWebViewFramePlanes) {
    wpe_view_buffer_rendered(view, buffer);
    wpe_view_buffer_released(view, buffer);
    g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED,
                        "R36 WPE DMA-BUF has an invalid plane count");
    return FALSE;
  }

  mocktail::runtime::WebViewFrameMetadata metadata{};
  metadata.frame_id = priv->next_frame_id++;
  auto* surface_generation = static_cast<guint64*>(g_object_get_data(
      G_OBJECT(view), "mocktail-r36-surface-generation"));
  if (surface_generation == nullptr || *surface_generation == 0) {
    wpe_view_buffer_rendered(view, buffer);
    wpe_view_buffer_released(view, buffer);
    g_set_error_literal(error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED,
                        "R36 WPE view has no active surface generation");
    return FALSE;
  }
  metadata.surface_generation = *surface_generation;
  metadata.width = static_cast<guint32>(wpe_buffer_get_width(buffer));
  metadata.height = static_cast<guint32>(wpe_buffer_get_height(buffer));
  metadata.pixel_format = wpe_buffer_dma_buf_get_format(dmabuf);
  metadata.modifier = wpe_buffer_dma_buf_get_modifier(dmabuf);
  metadata.plane_count = plane_count;

  int plane_fds[mocktail::runtime::kMaximumWebViewFramePlanes] = {-1, -1, -1, -1};
  for (guint32 i = 0; i < plane_count; ++i) {
    plane_fds[i] = wpe_buffer_dma_buf_get_fd(dmabuf, i);
    metadata.planes[i].stride = wpe_buffer_dma_buf_get_stride(dmabuf, i);
    metadata.planes[i].offset = wpe_buffer_dma_buf_get_offset(dmabuf, i);
  }

  const int rendering_fence = wpe_buffer_take_rendering_fence(buffer);
  std::string transport_error;
  const bool sent = mocktail::runtime::SendWebViewFrameReady(
      priv->frame_fd, metadata, plane_fds, plane_count, rendering_fence,
      &transport_error);
  if (rendering_fence >= 0) {
    close(rendering_fence);
  }
  if (!sent) {
    g_warning("Dropping R36 WPE frame because fd 199 rejected it: %s",
              transport_error.c_str());
    wpe_view_buffer_rendered(view, buffer);
    wpe_view_buffer_released(view, buffer);
    return TRUE;
  }

  auto* pending = g_new0(PendingFrame, 1);
  pending->view = WPE_VIEW(g_object_ref(view));
  pending->buffer = WPE_BUFFER(g_object_ref(buffer));
  pending->generation = metadata.surface_generation;
  pending->rendered = false;
  auto* key = g_new(guint64, 1);
  *key = metadata.frame_id;
  g_hash_table_insert(priv->pending_frames, key, pending);
  return TRUE;
}

void mocktail_r36_wpe_view_class_init(MocktailR36WpeViewClass* view_class) {
  GObjectClass* object_class = G_OBJECT_CLASS(view_class);
  object_class->constructed = [](GObject* object) {
    G_OBJECT_CLASS(mocktail_r36_wpe_view_parent_class)->constructed(object);
    g_signal_connect(object, "notify::toplevel",
                     G_CALLBACK(MocktailR36WpeViewToplevelChanged), nullptr);
  };

  WPEViewClass* wpe_class = WPE_VIEW_CLASS(view_class);
  wpe_class->render_buffer = MocktailR36WpeViewRenderBuffer;
}

void mocktail_r36_wpe_view_init(MocktailR36WpeView*) {}

}  // namespace

WPEDisplay* mocktail_r36_wpe_display_new(void) {
  return WPE_DISPLAY(g_object_new(mocktail_r36_wpe_display_get_type(), nullptr));
}
