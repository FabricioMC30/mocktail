#!/usr/bin/env bash
# Read-only host-side preflight for cross-building Mocktail-R36.
# Does not install packages, change ArkOS, or modify the sysroot.

set -u

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
SYSROOT="${R36_SYSROOT:-$ROOT/sysroot}"
CROSS_PREFIX="${R36_CROSS_PREFIX:-aarch64-linux-gnu}"
CC="${R36_CC:-${CROSS_PREFIX}-gcc}"
CXX="${R36_CXX:-${CROSS_PREFIX}-g++}"
PKG_CONFIG_LIBDIR_VALUE="$SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig:$SYSROOT/lib/aarch64-linux-gnu/pkgconfig:$SYSROOT/usr/lib/pkgconfig:$SYSROOT/usr/share/pkgconfig"
MISSING=0

section() { printf '\n===== %s =====\n' "$1"; }
fail() { printf '[FALTA] %s\n' "$1"; MISSING=$((MISSING + 1)); }
need_cmd() {
  if command -v "$1" >/dev/null 2>&1; then
    printf '[OK] %s -> %s\n' "$1" "$(command -v "$1")"
  else
    fail "comando: $1"
  fi
}
need_file() {
  if [ -e "$1" ]; then
    printf '[OK] %s\n' "$1"
  else
    fail "$1"
  fi
}
need_cmake_config() {
  local name="$1" found=""
  for root in "$SYSROOT/usr" "$SYSROOT/lib"; do
    [ -d "$root" ] || continue
    found="$(find "$root" -type f -name "$name" -print -quit 2>/dev/null || true)"
    [ -n "$found" ] && break
  done
  if [ -n "$found" ]; then
    printf '[OK] CMake config %s -> %s\n' "$name" "$found"
  else
    fail "CMake config: $name"
  fi
}
find_library() {
  local pattern="$1" root found=""
  for root in "$SYSROOT/lib/aarch64-linux-gnu" \
              "$SYSROOT/usr/lib/aarch64-linux-gnu" \
              "$SYSROOT/lib" "$SYSROOT/usr/lib"; do
    [ -d "$root" ] || continue
    found="$(find "$root" -maxdepth 4 \( -type f -o -type l \) \
      -name "$pattern" -print -quit 2>/dev/null || true)"
    [ -n "$found" ] && break
  done
  printf '%s' "$found"
}
need_library() {
  local label="$1"; shift
  local pattern found=""
  for pattern in "$@"; do
    found="$(find_library "$pattern")"
    [ -n "$found" ] && break
  done
  if [ -z "$found" ]; then
    fail "biblioteca de destino: $label (patrones: $*)"
    return
  fi
  if readelf -h "$found" 2>/dev/null | grep -q 'AArch64'; then
    printf '[OK] %-16s %s\n' "$label" "$found"
  else
    fail "$label no es un ELF AArch64 válido: $found"
  fi
}
need_pkg_module() {
  local module="$1"
  if pkg-config --exists "$module"; then
    printf '[OK] pkg-config %-14s %s\n' "$module" "$(pkg-config --modversion "$module")"
  else
    fail "módulo pkg-config: $module"
  fi
}
check_header() {
  need_file "$SYSROOT/usr/include/$1"
}

section "HERRAMIENTAS DEL HOST"
for cmd in cmake ninja pkg-config file readelf find grep awk sort strings; do
  need_cmd "$cmd"
done
need_cmd "$CC"
need_cmd "$CXX"

section "COMPILADOR CRUZADO"
if command -v "$CXX" >/dev/null 2>&1; then
  TARGET="$("$CXX" -dumpmachine 2>/dev/null || true)"
  printf 'Target del compilador: %s\n' "${TARGET:-desconocido}"
  case "$TARGET" in
    aarch64*|arm64*) ;;
    *) fail "el compilador no informa target AArch64";;
  esac
fi

section "SYSROOT Y ABI GLIBC"
printf 'Sysroot: %s\n' "$SYSROOT"
need_file "$SYSROOT"
need_file "$SYSROOT/usr/include/features.h"
need_file "$SYSROOT/usr/lib/aarch64-linux-gnu/glib-2.0/include/glibconfig.h"
need_library "libc" "libc.so.6"
need_library "dynamic-loader" "ld-linux-aarch64.so.1" "ld-2.30.so"
need_library "libstdc++" "libstdc++.so.6"
need_library "libgcc" "libgcc_s.so.1"

if command -v "$CC" >/dev/null 2>&1 && [ -d "$SYSROOT" ]; then
  MACROS="$("$CC" --sysroot="$SYSROOT" -dM -E -include features.h -x c /dev/null 2>/dev/null || true)"
  GLIBC_MAJOR="$(printf '%s\n' "$MACROS" | awk '$2=="__GLIBC__" {print $3; exit}')"
  GLIBC_MINOR="$(printf '%s\n' "$MACROS" | awk '$2=="__GLIBC_MINOR__" {print $3; exit}')"
  if [ "$GLIBC_MAJOR" = "2" ] && [ "$GLIBC_MINOR" = "30" ]; then
    printf '[OK] headers glibc %s.%s\n' "$GLIBC_MAJOR" "$GLIBC_MINOR"
  else
    fail "se esperaba glibc 2.30 en el sysroot; detectado ${GLIBC_MAJOR:-?}.${GLIBC_MINOR:-?}"
  fi
fi

if command -v "$CXX" >/dev/null 2>&1 && [ -d "$SYSROOT" ]; then
  if printf '#include <cstdint>\n#include <string>\nint main(){ std::string s; return static_cast<int>(sizeof(std::uint64_t) + s.size()); }\n' \
      | "$CXX" --sysroot="$SYSROOT" -std=c++17 -x c++ -fsyntax-only - >/dev/null 2>&1; then
    printf '[OK] compilación de prueba C++17 contra el sysroot\n'
  else
    fail "el compilador AArch64 no puede compilar C++17 contra el sysroot"
  fi
fi

section "HEADERS DE DESARROLLO"
for header in \
  SDL3/SDL.h SDL3/SDL_version.h SDL3_ttf/SDL_ttf.h \
  EGL/egl.h GLES3/gl3.h gbm.h libdrm/drm.h \
  curl/curl.h openssl/ssl.h nlohmann/json.hpp \
  yaml.h capstone/capstone.h utf8proc.h \
  fontconfig/fontconfig.h glib-2.0/gio/gio.h glib-2.0/glib.h; do
  check_header "$header"
done

section "BIBLIOTECAS ARM64"
for linker_name in libcurl.so libssl.so libcrypto.so libyaml-0.so libyaml.so \
                   libminizip.so libcapstone.so libutf8proc.so \
                   libfontconfig.so libgio-2.0.so libglib-2.0.so; do
  found_link=0
  for root in "$SYSROOT/usr/lib/aarch64-linux-gnu" \
              "$SYSROOT/lib/aarch64-linux-gnu" "$SYSROOT/usr/lib" "$SYSROOT/lib"; do
    if [ -e "$root/$linker_name" ]; then
      found_link=1
      break
    fi
  done
  if [ "$found_link" -eq 1 ]; then
    printf '[OK] linker name %s\\n' "$linker_name"
  else
    fail "falta nombre de enlace de desarrollo: $linker_name; ejecuta scripts/r36_link_runtime_sonames.sh"
  fi
done
need_library "SDL3" "libSDL3.so" "libSDL3.so.*"
need_library "EGL" "libEGL.so" "libEGL.so.*"
need_library "GLESv2" "libGLESv2.so" "libGLESv2.so.*"
need_library "GBM" "libgbm.so" "libgbm.so.*"
need_library "DRM" "libdrm.so" "libdrm.so.*"
need_library "curl" "libcurl.so" "libcurl.so.*"
need_library "OpenSSL ssl" "libssl.so" "libssl.so.*"
need_library "OpenSSL crypto" "libcrypto.so" "libcrypto.so.*"
need_library "libyaml" "libyaml-0.so" "libyaml-0.so.*" "libyaml.so" "libyaml.so.*"
need_library "minizip" "libminizip.so" "libminizip.so.*"
need_library "Capstone" "libcapstone.so" "libcapstone.so.*"
need_library "utf8proc" "libutf8proc.so" "libutf8proc.so.*"
need_library "fontconfig" "libfontconfig.so" "libfontconfig.so.*"
need_library "GIO" "libgio-2.0.so" "libgio-2.0.so.*"
need_library "GLib" "libglib-2.0.so" "libglib-2.0.so.*"
need_library "SDL3_ttf" "libSDL3_ttf.so" "libSDL3_ttf.so.*"

section "CONFIGURACIONES CMAKE"
need_cmake_config SDL3Config.cmake
need_cmake_config SDL3_ttfConfig.cmake
need_cmake_config nlohmann_jsonConfig.cmake

section "PKG-CONFIG CRUZADO"
if command -v pkg-config >/dev/null 2>&1; then
  export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
  export PKG_CONFIG_LIBDIR="$PKG_CONFIG_LIBDIR_VALUE"
  unset PKG_CONFIG_PATH
  for module in gio-2.0 libutf8proc fontconfig yaml-0.1 minizip capstone; do
    need_pkg_module "$module"
  done
fi

section "VERSIÓN DEL SDK SDL"
SDL_VERSION_HEADER="$SYSROOT/usr/include/SDL3/SDL_version.h"
if [ -f "$SDL_VERSION_HEADER" ]; then
  SDL_MAJOR="$(awk '/#define SDL_MAJOR_VERSION/ {print $3; exit}' "$SDL_VERSION_HEADER")"
  SDL_MINOR="$(awk '/#define SDL_MINOR_VERSION/ {print $3; exit}' "$SDL_VERSION_HEADER")"
  SDL_MICRO="$(awk '/#define SDL_MICRO_VERSION/ {print $3; exit}' "$SDL_VERSION_HEADER")"
  SDL_FOUND="${SDL_MAJOR:-?}.${SDL_MINOR:-?}.${SDL_MICRO:-?}"
  if [ "$SDL_FOUND" = "3.4.20" ]; then
    printf '[OK] headers SDL3 %s (coinciden con la biblioteca de ArkOS)\n' "$SDL_FOUND"
  else
    fail "headers SDL3 $SDL_FOUND; se requieren exactamente 3.4.20"
  fi
fi
TTF_VERSION_HEADER="$SYSROOT/usr/include/SDL3_ttf/SDL_ttf.h"
if [ -f "$TTF_VERSION_HEADER" ]; then
  TTF_MAJOR="$(awk '/#define SDL_TTF_MAJOR_VERSION/ {print $3; exit}' "$TTF_VERSION_HEADER")"
  TTF_MINOR="$(awk '/#define SDL_TTF_MINOR_VERSION/ {print $3; exit}' "$TTF_VERSION_HEADER")"
  TTF_MICRO="$(awk '/#define SDL_TTF_MICRO_VERSION/ {print $3; exit}' "$TTF_VERSION_HEADER")"
  TTF_FOUND="${TTF_MAJOR:-?}.${TTF_MINOR:-?}.${TTF_MICRO:-?}"
  if [ "$TTF_FOUND" = "3.2.2" ]; then
    printf '[OK] headers SDL3_ttf %s\n' "$TTF_FOUND"
  else
    fail "headers SDL3_ttf $TTF_FOUND; se requieren exactamente 3.2.2"
  fi
else
  fail "headers SDL3_ttf no encontrados"
fi

section "RESULTADO"
if [ "$MISSING" -eq 0 ]; then
  printf 'Preflight estructural correcto. Aún no prueba el enlace final, la presentación KMSDRM ni el runtime en la consola.\n'
  exit 0
else
  printf 'Elementos pendientes: %s. No se inició ninguna compilación ni se modificó ArkOS.\n' "$MISSING"
  exit 1
fi
