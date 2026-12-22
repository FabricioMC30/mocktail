# WPEPlatform custom integration plan for Mocktail-R36

Status: experimental WPEPlatform source and a dedicated probe target are now present, in addition to the fd-199 launcher channel. None of these new WPE sources has been built on the ARM64 sysroot yet, and there is still no SDL compositor connection or Roblox authentication integration. This is not a working WebView backend.

## Why the current helper must change

The existing helper is a GTK4/WebKitGTK program. Replacing its window with WPE's built-in DRM platform would take over the physical output, while SDL KMSDRM already owns the R36 display during gameplay.

WPEPlatform allows an out-of-tree implementation to subclass WPEDisplay, WPEToplevel and WPEView and link those classes directly into an application/helper. The WPEView receives each WPEBuffer from WebKit and the implementation chooses how to present it.

References:
- Official WPEPlatform overview: https://wpewebkit.org/blog/2026-10-06-wpe-platform.html
- Official WPE graphics/buffer lifecycle: https://docs.webkit.org/Ports/WebKitGTK%20and%20WPE%20WebKit/Graphics.html
- MIT-licensed API reference: https://github.com/neodesys/blog-the-wpe-platform-api/tree/v1.0

Do not reuse the GLFW window or its physical swap path: Mocktail must retain a single display owner.

## Selected design: logical WPE surface plus DMA-BUF IPC

Keep mocktail_webview_helper as a separate child process. It remains responsible for WebKit, the web process, cookies, TLS, JavaScript bridges and CAPTCHA/BrowserService behavior. Replace GTK window presentation with a custom WPEPlatform backend whose toplevel is logical only and never opens a display output.

The custom WPEDisplay connects to a private GBM/EGL context backed by the R36 Mali render device. It must not perform a modeset, page flip, scanout or DRM-master operation. The custom WPEView receives rendered WPEBuffer frames and forwards their DMA-BUF descriptors to the parent Mocktail process.

The parent process already owns the SDL EGL context and calls its GLES text overlay compositor immediately before SDL_GL_SwapWindow. Extend that render path with a WebView overlay compositor that imports received DMA-BUF as EGLImage/GL texture and draws into the existing SDL backbuffer. WPE produces buffers; SDL remains the only process presenting to the physical display.

If DMA-BUF import is unavailable on the Mali stack, allow a bounded SHM copy path for diagnostics only. Do not assume CPU copies at 60 FPS will meet the RK3326 performance budget.

## Experimental WPEPlatform source and probe

The optional backend source is now in:
- `src/webview/r36/mocktail_wpe_platform.h`
- `src/webview/r36/mocktail_wpe_platform.cc`
- `src/webview/r36/mocktail_r36_wpe_probe.cc`

It subclasses the public WPE 2.54.5 `WPEDisplay`, `WPEToplevel` and `WPEView` classes. The display opens a GBM/EGL device for buffer rendering only; it does not modeset, page-flip or request DRM master. The view forwards DMA-BUF planes and an optional rendering fence through fd 199. It holds each `WPEBuffer` until the separate `FRAME_RENDERED` and `FRAME_RELEASE` acknowledgements arrive. Pending buffers are released if the frame channel closes.

CMake exposes this as an opt-in, non-production target. It is OFF by default and requires a R36 cross sysroot that already contains the matching WPE WebKit 2.54.5 development package, GBM and EGL:

~~~bash
cmake -S . -B build-r36-wpe-probe -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/r36-arkos.cmake \
  -DCMAKE_SYSROOT="$PWD/sysroot" \
  -DMOCKTAIL_R36_TARGET=ON \
  -DMOCKTAIL_R36_ALLOW_INCOMPLETE_WEBVIEW=ON \
  -DMOCKTAIL_BUILD_R36_WPE_PROBE=ON \
  -DBUILD_TESTING=OFF
cmake --build build-r36-wpe-probe --target mocktail_r36_wpe_probe --parallel 2
~~~

This command is a build instruction, not a claim that the target has compiled. WPE, JavaScriptCore and their private GLib/GIO >=2.70 dependency chain still need to be built for ARM64/glibc 2.30 first. The probe can load a URL and export frames, but deliberately does not implement Roblox cookies, CAPTCHA, BrowserService, JavaScript bridge handlers, input routing or screen composition.

## Transport code now present

The repository now has:
- `include/runtime/webview_frame_transport.h`
- `src/runtime/webview_frame_transport.cc`
- `tests/webview_frame_transport_test.cc`

The utility accepts only AF_UNIX/SOCK_SEQPACKET sockets and implements a versioned little-endian packet with a fixed 64-byte header and up to four plane metadata entries. It passes the plane FDs plus optional rendering fence with SCM_RIGHTS; lifecycle events distinguish FRAME_RENDERED, FRAME_RELEASE (with optional release fence), and FRAME_ERROR. Received FDs are CLOEXEC and are owned by a move-only WebViewFrameMessage that closes them on reset/destruction. The parser rejects wrong socket types, malformed/truncated packets, unknown flags, incorrect FD counts, invalid frame identifiers, unsupported bounds and invalid planes.

The utility has unit tests for descriptor transfer/ownership, acquire/release fences, lifecycle packets, invalid metadata, wrong socket types and malformed packets. The launcher now creates fd 199 as a separate non-blocking AF_UNIX/SOCK_SEQPACKET pair, inherits it into the child, exposes DrainFrames() and sends FRAME_RENDERED/FRAME_RELEASE/FRAME_ERROR acknowledgements. A process-level test verifies that a helper can send a plane FD and receive both lifecycle acknowledgements. The WPE helper still does not send real WPE buffers, and the parent still does not import or draw frames; this is not yet a functioning overlay.

## IPC extension

Preserve the existing control/event contract on fd 198 (MOCKTAIL-WEBVIEW 1). Do not overload it with frame traffic.

The launcher now reserves fd 199 for a separate frame socketpair. The control channel on fd 198 is unchanged:
- FRAME_READY: frame sequence, logical surface generation, dimensions, DRM pixel format, plane count, per-plane stride/offset, modifier and acquire-fence metadata; pass plane FDs and the rendering-fence FD (when present) using SCM_RIGHTS.
- FRAME_RENDERED: parent acknowledgement that the frame has been submitted for presentation; the helper calls wpe_view_buffer_rendered() on its GLib main context.
- FRAME_RELEASE: parent acknowledgement that GPU sampling has completed; optionally pass a native release-fence FD using SCM_RIGHTS, then the helper sets the WPEBuffer release fence and calls wpe_view_buffer_released().
- FRAME_ERROR: bounded status for invalid format, import failure or stale generation.

The public WPEPlatform API exposes the required DMA-BUF metadata through WPEBufferDMABuf: wpe_buffer_dma_buf_get_n_planes(), wpe_buffer_dma_buf_get_fd(), wpe_buffer_dma_buf_get_format(), wpe_buffer_dma_buf_get_stride(), wpe_buffer_dma_buf_get_offset() and wpe_buffer_dma_buf_get_modifier(). WPEBuffer also exposes the rendering and release fence APIs. Do not infer buffer layout from width/height or assume a single plane.

The helper retains each WPEBuffer until its final release acknowledgement. The two lifecycle notifications are distinct: buffer_rendered tells WebKit that the frame has been drawn and another frame may be produced; buffer_released tells WebKit that the storage can be reused. Never collapse them into one acknowledgement. All WPE calls are marshalled back to the helper's GLib main context.

Bound in-flight frames to two or three initially. If the queue is full, replace/drop superseded frames and release them correctly. Validate packet length, generation, plane count (maximum four), dimensions, strides, offsets, modifier, all ancillary FDs and every fence descriptor. Start only with ARGB8888/XRGB8888 formats and modifiers proven by the R36 EGL/GBM probe.

The parent waits on the incoming rendering fence before sampling. After issuing the overlay draw, it sends FRAME_RENDERED. The buffer remains retained until the GL/EGL completion fence signals; then the parent sends FRAME_RELEASE. Prefer EGL/GL sync objects and delayed acknowledgement; avoid glFinish on every frame. Where supported, pass the native release fence back to the helper and set it on the WPEBuffer before the release notification.

## Input routing

SDL events currently flow through one PlatformEventObserverGate owned by RobloxWindowInputRuntime. WPE must not register a second competing observer.

Extend the existing owner/routing boundary so:
- with no visible browser surface, PlatformEvent follows the current Roblox path unchanged;
- while a WebView is visible, touch, pointer, keyboard and appropriate controller navigation are routed to WPEView using wpe_view_event;
- only events owned by the browser are consumed;
- pointer/touch coordinates are mapped to WPE surface dimensions;
- key/button down/up/cancel pairs remain balanced;
- when the browser closes or fails, input ownership returns to Roblox immediately.

Support multiple logical views/popups with a generation id so late frames/events from a closed surface cannot reach a later login attempt.

## WebKit behavior to preserve

Port the existing helper logic rather than recreating a minimal browser. Preserve:
- WebKitNetworkSession and persistent WebsiteDataManager storage.
- Secure, HttpOnly .ROBLOSECURITY cookie set, clear, retain and capture.
- WebKitUserContentManager handlers executeRoblox, RobloxWKHybrid and mocktailRobloxBridge.
- Origin restrictions before accepting privileged bridge messages.
- ParseCaptchaEvent, BuildCallbackScript and the cookie policy in webview_helper_policy.cc.
- BrowserService open/close/configure/execute JavaScript.
- popup/related views, navigation policy, TLS errors and web-process termination handling.

The helper's retry banner and toolbar are GTK-only; replace them with a small WPE-compatible presentation/state UI.

## Build requirements

- WPE WebKit 2.54.5 stable.
- WPEPlatform modules wpe-webkit-2.0 and wpe-platform-2.0.
- Private GLib/GObject/GIO >=2.70, built ARM64 against glibc 2.30.
- WPE/JavaScriptCore/WebKit dependencies built against the same target sysroot.
- GBM/EGL/GLES headers and runtime libraries compatible with the R36 Mali stack.
- The WebView helper stays sandboxed and uses the private library path only in that child process.

## Implementation sequence

1. Build a minimal WPE helper that loads a test HTTPS page using a custom WPEPlatform logical toplevel and render-node-only EGL.
2. Add frame IPC and show one test page through the existing SDL GLES overlay path. Validate format/modifier import, buffer lifetime, synchronization and queue bounds.
3. Add keyboard/touch event forwarding and close/reopen generation handling.
4. Port WebKit session, secure cookie and existing bridge/policy behavior from mocktail_webview_helper.cc.
5. Validate login, CAPTCHA, BrowserService, multiple views and real Roblox flows.
6. Measure frame time, memory, CPU/GPU load, thermals and stability with a running experience.

Do not implement WPE DRM presentation in parallel with SDL KMSDRM. Do not build the Ports installer until display and WebView failure paths are recoverable.


## SDL DMA-BUF compositor status

The parent now has an opt-in-at-runtime SDL GLES compositor in `src/graphics/gles_dma_buf_webview_compositor.cc`. It imports a DMA-BUF with `EGL_EXT_image_dma_buf_import` and `GL_OES_EGL_image`, draws it into the existing game backbuffer immediately before `SDL_GL_SwapWindow`, and returns WPE's separate rendered/released acknowledgements using GLES sync objects. It does not create another SDL window, EGL display, DRM mode or DRM master.

The initial import path intentionally accepts only one-plane 32-bit RGB formats (ARGB8888, XRGB8888, ABGR8888, XBGR8888). Multi-plane YUV, unsupported modifiers and driver-specific layouts are rejected with a frame error and released safely. The code is present but has not been compiled against the R36 sysroot or exercised on the Mali-G31, so the actual import extension availability, format compatibility and visible presentation remain unverified.

The frame bridge keeps received SCM_RIGHTS FDs alive until the GLES sampling fence signals. The current WPE surface does not claim production readiness: the Roblox cookie store, CAPTCHA, WKHybrid bridge, BrowserService semantics and complete text-input method context still need to be preserved when the production WPE helper replaces the existing GTK helper.
