# WebView and display architecture for R36

Status: design plus standalone DMA-BUF frame transport utility and a parent/child launcher channel at fd 199; WPE backend and SDL compositor integration are not implemented.

The selected design is a custom WPEPlatform logical surface inside the existing WebView helper. It sends WPE DMA-BUF frames to the parent Mocktail process over a separate SCM_RIGHTS frame socket. The parent imports and composites those frames in its existing SDL/EGL render thread immediately before SDL_GL_SwapWindow. WPE never opens a physical output or takes DRM master; SDL remains the only display owner.

Keep the existing control/event protocol on fd 198 unchanged. The proposed frame channel is separate (fd 199) and uses FRAME_READY, FRAME_RELEASE and FRAME_ERROR packets with bounded in-flight frames, frame generations, validated plane metadata and GPU-completion acknowledgements.

The parent must route input through the existing PlatformEventObserver owner rather than registering a competing observer. The WebKit helper must continue to preserve secure Roblox cookies, origin-checked JavaScript bridges, CAPTCHA callbacks, BrowserService and popup behavior.

WPE 2.54.5 requires a private GLib/GObject/GIO >=2.70 stack because ArkOS has GLib 2.62.4. Build that private stack for ARM64/glibc 2.30 and expose it only to the helper.

See WPE_CUSTOM_PLATFORM_IMPLEMENTATION.md for the implementation sequence, IPC contract and acceptance tests.

Official references:
- https://wpewebkit.org/blog/2026-10-06-wpe-platform.html
- https://docs.webkit.org/Ports/WebKitGTK%20and%20WPE%20WebKit/Graphics.html
- https://github.com/neodesys/blog-the-wpe-platform-api/tree/v1.0


The standalone transport API is `mocktail::runtime::SendWebViewFrameReady`, `SendWebViewFrameEvent` and `ReceiveWebViewFrameMessage`. It is built into `Mocktail::WebViewLauncher`; the launcher now passes a separate non-blocking frame socket at child fd 199 and exposes DrainFrames()/lifecycle acknowledgements. Unit tests cover descriptor inheritance and the two-phase frame acknowledgement. The WPE helper has not yet connected real WPEBuffer objects, and the SDL renderer does not yet import or draw the frames.


## Current DMA-BUF rendering boundary

The optional SDL GLES path imports only single-plane 32-bit RGB DMA-BUFs and composites them immediately before the existing game-surface swap. It retains WPE buffers until a GLES sync fence completes. This is an experimental first format path; multi-plane YUV and other pixel layouts are rejected instead of being misinterpreted. No R36/Mali runtime verification has been performed.
