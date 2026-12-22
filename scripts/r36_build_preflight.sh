#!/usr/bin/env bash
# Read-only host-side preflight for cross-building Mocktail-R36.
# Does not install packages or modify the sysroot.

set -u

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
SYSROOT="${R36_SYSROOT:-$ROOT/sysroot}"
CROSS_PREFIX="${R36_CROSS_PREFIX:-aarch64-linux-gnu}"
CC="${R36_CC:-${CROSS_PREFIX}-gcc}"
CXX="${R36_CXX:-${CROSS_PREFIX}-g++}"
MISSING=0

section() { printf '\n===== %s =====\n' "$1"; }
need_cmd() {
  if command -v "$1" >/dev/null 2>&1; then
    printf '[OK] %s -> %s\n' "$1" "$(command -v "$1")"
  else
    printf '[FALTA] comando: %s\n' "$1"
    MISSING=$((MISSING + 1))
  fi
}
need_file() {
  if [ -e "$1" ]; then
    printf '[OK] %s\n' "$1"
  else
    printf '[FALTA] %s\n' "$1"
    MISSING=$((MISSING + 1))
  fi
}

need_any_file() {
  local candidate
  for candidate in "$@"; do
    if [ -e "$candidate" ]; then
      printf '[OK] %s\\n' "$candidate"
      return 0
    fi
  done
  printf '[FALTA] cualquiera de: %s\\n' "$*"
  MISSING=$((MISSING + 1))
}
check_aarch64_elf() {
  local path="$1"
  if [ -e "$path" ]; then
    if readelf -h "$path" 2>/dev/null | grep -q 'AArch64'; then
      printf '[OK] ELF AArch64: %s\\n' "$path"
    else
      printf '[ERROR] ELF no AArch64 o ilegible: %s\\n' "$path"
      MISSING=$((MISSING + 1))
    fi
  fi
}

section "HERRAMIENTAS"
for cmd in cmake ninja pkg-config file readelf; do need_cmd "$cmd"; done
need_cmd "$CC"
need_cmd "$CXX"

section "COMPILADOR"
if command -v "$CXX" >/dev/null 2>&1; then
  TARGET="$("$CXX" -dumpmachine 2>/dev/null || true)"
  printf 'Target: %s\n' "${TARGET:-desconocido}"
  case "$TARGET" in
    aarch64*|arm64*) ;;
    *) printf '[FALTA] el compilador no informa target AArch64\n'; MISSING=$((MISSING + 1));;
  esac
fi

section "SYSROOT"
printf 'Ruta: %s\n' "$SYSROOT"
need_file "$SYSROOT"
need_file "$SYSROOT/usr/include/SDL3/SDL.h"
need_file "$SYSROOT/usr/include/SDL3_ttf/SDL_ttf.h"
need_file "$SYSROOT/usr/include/EGL/egl.h"
need_file "$SYSROOT/usr/include/GLES3/gl3.h"
need_file "$SYSROOT/usr/include/gbm.h"
need_file "$SYSROOT/usr/include/libdrm/drm.h"
need_file "$SYSROOT/usr/include/curl/curl.h"
need_file "$SYSROOT/usr/include/openssl/ssl.h"
need_file "$SYSROOT/usr/include/nlohmann/json.hpp"
need_file "$SYSROOT/usr/include/yaml.h"
need_file "$SYSROOT/usr/include/capstone/capstone.h"
need_file "$SYSROOT/usr/include/utf8proc.h"
need_file "$SYSROOT/usr/include/fontconfig/fontconfig.h"
need_any_file "$SYSROOT/lib/aarch64-linux-gnu/libc.so.6" "$SYSROOT/usr/lib/aarch64-linux-gnu/libc.so.6"
need_any_file "$SYSROOT/lib/ld-linux-aarch64.so.1" "$SYSROOT/lib/aarch64-linux-gnu/ld-linux-aarch64.so.1"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libSDL3.so.0"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libEGL.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libGLESv2.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libgbm.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libcurl.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libssl.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libcrypto.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libyaml.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libminizip.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libcapstone.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libutf8proc.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libfontconfig.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libgio-2.0.so"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/libSDL3_ttf.so"
check_aarch64_elf "$SYSROOT/usr/lib/aarch64-linux-gnu/libSDL3.so.0"
check_aarch64_elf "$SYSROOT/usr/lib/aarch64-linux-gnu/libEGL.so"
check_aarch64_elf "$SYSROOT/usr/lib/aarch64-linux-gnu/libGLESv2.so"

section "CONFIGURACIONES CMAKE"
for pattern in \
  "$SYSROOT/usr/lib/aarch64-linux-gnu/cmake/SDL3/SDL3Config.cmake" \
  "$SYSROOT/usr/lib/aarch64-linux-gnu/cmake/SDL3_ttf/SDL3_ttfConfig.cmake" \
  "$SYSROOT/usr/lib/cmake/SDL3/SDL3Config.cmake" \
  "$SYSROOT/usr/lib/cmake/SDL3_ttf/SDL3_ttfConfig.cmake"; do
  [ ! -e "$pattern" ] || printf '[OK] %s\\n' "$pattern"
done
if ! find "$SYSROOT/usr" -type f \( -name SDL3Config.cmake -o -name SDL3_ttfConfig.cmake \) -print -quit 2>/dev/null | grep -q .; then
  printf '[FALTA] SDL3Config.cmake / SDL3_ttfConfig.cmake en el sysroot\\n'
  MISSING=$((MISSING + 1))
fi
section "PKG-CONFIG CRUZADO"
if command -v pkg-config >/dev/null 2>&1; then
  export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
  export PKG_CONFIG_LIBDIR="$SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig:$SYSROOT/usr/lib/pkgconfig:$SYSROOT/usr/share/pkgconfig"
  for module in sdl3 SDL3_ttf gio-2.0 libutf8proc fontconfig yaml-0.1 minizip capstone; do
    if pkg-config --exists "$module"; then
      printf '[OK] %-14s %s\n' "$module" "$(pkg-config --modversion "$module")"
    else
      printf '[FALTA] módulo pkg-config: %s\n' "$module"
      MISSING=$((MISSING + 1))
    fi
  done
fi

section "RESULTADO"
if [ "$MISSING" -eq 0 ]; then
  printf 'Preflight estructural completado. Esto no sustituye la compilación ni las pruebas en la R36.\n'
  exit 0
else
  printf 'Elementos pendientes: %s. No se ha iniciado ninguna compilación.\n' "$MISSING"
  exit 1
fi
