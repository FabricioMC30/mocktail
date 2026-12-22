# WebView and display architecture for R36

Status: design only. WPE backend is NOT implemented.

## Engine candidate
Use stable WPE WebKit 2.54.5, not 2.55 development. WPEPlatform is the embedded integration layer and avoids requiring GTK4. ArkOS has GLib 2.62.4; WPE 2.48+ requires GLib >=2.70. Therefore build private GLib/GObject/GIO >=2.70 and WPE for ARM64 against glibc 2.30. Keep the stack private to the helper with relative RPATH. Preserve TLS and sandbox.

## Preserve Mocktail IPC
Keep the existing SOCK_SEQPACKET contract, MOCKTAIL-WEBVIEW 1, fd 198, operations LoadUrl, SetTitle, SetVisible, EvaluateJavaScript, Close, SetBackNavigationDisabled, SetShowDomainAsTitle, SetRobloxCookie, ClearRobloxCookie, RetainPersistentRobloxCookie, and events Ready, ExecuteRoblox, RobloxWKHybrid, RobloxCookie.

Use WPE WebKitWebView, WebKitNetworkSession/CookieManager, WebsiteDataManager and UserContentManager. Reuse webview_helper_policy.cc, ParseCaptchaEvent and BuildCallbackScript. Validate Roblox origin before exposing privileged JS bridges. Keep .ROBLOSECURITY Secure/HttpOnly and out of argv/logs.

## Display ownership
WPEPlatform DRM/KMS and SDL KMSDRM both need display ownership. A separate WPE DRM helper cannot simply overlay the running game.

Preferred design: integrate WPE buffers into Mocktail's existing renderer/compositor, importing DMA-BUF when supported and synchronizing fences, formats, buffer lifetime and input. SHM is diagnostic fallback only.

Alternative prototype: pause client, destroy/release SDL/EGL and DRM master, run WPE DRM, close it, recreate SDL/EGL and resume. Not accepted until surface recreation and BrowserService work. Never run WPE DRM concurrently with SDL KMSDRM.

## EmulationStation
Ports launcher must request clean frontend exit, wait for DRM master release, run Mocktail, release EGL/DRM on every exit/signal/timeout, explicitly restart EmulationStation and verify display recovery. The observed service has Restart=on-failure; normal stop does not guarantee restart. Do not use killall or the experimental watchdog.

## Acceptance
- WPE ARM64 loads using private libs with glibc <=2.30 and sandbox active.
- Roblox login and valid TLS work.
- Secure cookie persistence works.
- executeRoblox and RobloxWKHybrid bridges work.
- CAPTCHA and BrowserService open/mutate/close work.
- Untrusted origins never receive privileged bridges.
- WebView coexists with game without competing for DRM master.
- Peak memory is measured with client and browser together.
