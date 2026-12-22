#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
TMP="$(mktemp -d)"
trap 'rm -rf -- "$TMP"' EXIT

set +e
env -u R36_ALLOW_INCOMPLETE_WEBVIEW \
  R36_SYSROOT="$TMP/empty-sysroot" \
  R36_BUILD_DIR="$TMP/should-not-build" \
  bash "$ROOT/scripts/build_r36.sh" >"$TMP/build-guard.log" 2>&1
guard_status=$?
set -e
[ "$guard_status" -eq 4 ] || {
  cat "$TMP/build-guard.log" >&2
  printf 'Expected build guard exit 4; got %s\n' "$guard_status" >&2
  exit 1
}
grep -q 'BLOQUEADO: falta implementar WPE WebView' "$TMP/build-guard.log"
grep -q 'kWebViewHelperFrameDescriptor = 199' "$ROOT/include/runtime/webview_helper_launcher.h"
grep -q 'SendFrameReleased' "$ROOT/include/runtime/webview_helper_launcher.h"
grep -q 'ReceiveWebViewFrameMessage' "$ROOT/src/runtime/webview_helper_launcher.cc"
grep -q 'PassesSeparateFrameSocketOnDescriptor199' "$ROOT/tests/webview_helper_launcher_test.cc"
bash -n "$ROOT/scripts/r36_link_runtime_sonames.sh"
bash -n "$ROOT/scripts/r36_bundle_runtime_deps.sh"
grep -q "r36_link_runtime_sonames.sh" "$ROOT/scripts/build_r36.sh"
grep -q "create_link libEGL.so" "$ROOT/scripts/r36_link_runtime_sonames.sh"
grep -q "create_link libGLESv2.so" "$ROOT/scripts/r36_link_runtime_sonames.sh"
grep -q "create_link libgbm.so" "$ROOT/scripts/r36_link_runtime_sonames.sh"
grep -q "create_link libdrm.so" "$ROOT/scripts/r36_link_runtime_sonames.sh"
if grep -Fq '\${' "$ROOT/scripts/r36_bundle_runtime_deps.sh"; then
  echo "Bundle runtime script contains escaped shell parameter expansions." >&2
  exit 1
fi
set +e
R36_SYSROOT="$TMP/no-sysroot" bash "$ROOT/scripts/r36_link_runtime_sonames.sh" >"$TMP/link-names.log" 2>&1
link_status=$?
set -e
[ "$link_status" -eq 2 ] || {
  cat "$TMP/link-names.log" >&2
  printf 'Expected linker-name preparation exit 2 for missing sysroot; got %s\n' "$link_status" >&2
  exit 1
}
[ ! -e "$TMP/should-not-build" ] || {
  echo "Build directory was created despite the WebView guard." >&2
  exit 1
}

set +e
R36_SYSROOT="$TMP/nonexistent-sysroot" \
  bash "$ROOT/scripts/r36_build_preflight.sh" >"$TMP/preflight.log" 2>&1
preflight_status=$?
set -e
[ "$preflight_status" -eq 1 ] || {
  cat "$TMP/preflight.log" >&2
  printf 'Expected incomplete preflight exit 1; got %s\n' "$preflight_status" >&2
  exit 1
}
grep -q 'No se inició ninguna compilación ni se modificó ArkOS' "$TMP/preflight.log"
[ ! -e "$TMP/nonexistent-sysroot" ] || {
  echo "Read-only preflight created the missing sysroot." >&2
  exit 1
}

grep -q 'MOCKTAIL_BUILD_R36_WPE_PROBE' "$ROOT/CMakeLists.txt"
grep -q 'mocktail_r36_wpe_probe' "$ROOT/CMakeLists.txt"
grep -q 'wpe_buffer_dma_buf_get_fd' "$ROOT/src/webview/r36/mocktail_wpe_platform.cc"
grep -q "get_preferred_buffer_formats" "$ROOT/src/webview/r36/mocktail_wpe_platform.cc"
grep -q "kDrmArgb8888" "$ROOT/src/webview/r36/mocktail_wpe_platform.cc"
grep -q "kDrmXrgb8888" "$ROOT/src/webview/r36/mocktail_wpe_platform.cc"
grep -q "RemoveViewRegistration" "$ROOT/src/webview/r36/mocktail_wpe_platform.cc"
! grep -q "g_hash_table_size(priv->views_by_generation) == 1" "$ROOT/src/webview/r36/mocktail_wpe_platform.cc"
grep -q "errno = ECONNRESET" "$ROOT/src/runtime/webview_frame_transport.cc"
grep -q 'Experimental WPEPlatform source and probe' "$ROOT/docs/r36/WPE_CUSTOM_PLATFORM_IMPLEMENTATION.md"

bash -n "$ROOT/scripts/r36_bundle_runtime_deps.sh"
grep -q 'r36_bundle_runtime_deps.sh' "$ROOT/scripts/build_r36.sh"
grep -Fq 'INSTALL_RPATH "\$ORIGIN"' "$ROOT/CMakeLists.txt"
grep -q 'webview_frame_bridge.cc' "$ROOT/CMakeLists.txt"
grep -q 'SetWebViewFrameSource(frame_source)' "$ROOT/src/runtime/roblox_experience_composition.cc"
grep -q 'GlesDmaBufWebViewCompositor' "$ROOT/src/window/window.cc"
grep -q 'gles_dma_buf_webview_compositor.cc' "$ROOT/cmake/MocktailPlatformGraphics.cmake"

echo "R36 build guards and read-only preflight tests passed."
