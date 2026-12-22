#!/usr/bin/env bash
# Prepare SDL3 3.4.20 headers/imported CMake package and cross-build SDL3_ttf 3.2.2.
# All downloads/build outputs stay on the PC. ArkOS is never modified.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
SYSROOT="${R36_SYSROOT:-$ROOT/sysroot}"
TOOLCHAIN="$ROOT/cmake/toolchains/r36-arkos.cmake"
WORK="$ROOT/build-r36-deps"
SOURCE="$WORK/source"
BUILD="$WORK/build-sdl3-ttf"
SDL_TAG="release-3.4.20"
TTF_TAG="release-3.2.2"
SDL_LIBDIR="$SYSROOT/usr/lib/aarch64-linux-gnu"
SDL_INCLUDEDIR="$SYSROOT/usr/include"
SDL_CMAKE_DIR="$SDL_LIBDIR/cmake/SDL3"

for cmd in git cmake ninja readelf; do
  command -v "$cmd" >/dev/null 2>&1 || { printf 'Falta herramienta del host: %s\n' "$cmd" >&2; exit 2; }
done
[ -d "$SYSROOT" ] || { printf 'Sysroot no encontrado: %s\n' "$SYSROOT" >&2; exit 2; }
[ -f "$TOOLCHAIN" ] || { printf 'Toolchain no encontrado: %s\n' "$TOOLCHAIN" >&2; exit 2; }
[ -d "$SDL_LIBDIR" ] || { printf 'Falta directorio de bibliotecas ARM64: %s\n' "$SDL_LIBDIR" >&2; exit 2; }

SDL_RUNTIME=""
for candidate in "$SDL_LIBDIR/libSDL3.so.0.4.20" "$SDL_LIBDIR/libSDL3.so.0" "$SDL_LIBDIR/libSDL3.so"; do
  if [ -e "$candidate" ]; then SDL_RUNTIME="$candidate"; break; fi
done
[ -n "$SDL_RUNTIME" ] || { echo "No se encontró el runtime SDL3 copiado desde ArkOS." >&2; exit 2; }
readelf -h "$SDL_RUNTIME" 2>/dev/null | grep -q 'AArch64' || {
  printf 'El SDL3 runtime no es AArch64: %s\n' "$SDL_RUNTIME" >&2
  exit 2
}

mkdir -p "$SOURCE"
clone_tag() {
  local url="$1" tag="$2" dest="$3"
  if [ -e "$dest" ] && [ ! -d "$dest/.git" ]; then
    printf 'Ruta de fuente ocupada y no es un repositorio Git: %s\n' "$dest" >&2
    exit 2
  fi
  if [ ! -d "$dest/.git" ]; then
    git clone --depth 1 --branch "$tag" --recurse-submodules "$url" "$dest"
  else
    git -C "$dest" fetch --depth 1 origin "$tag"
    git -C "$dest" checkout --detach FETCH_HEAD
    git -C "$dest" submodule update --init --recursive
  fi
  actual="$(git -C "$dest" describe --tags --exact-match 2>/dev/null || true)"
  [ "$actual" = "$tag" ] || {
    printf 'La fuente descargada no coincide con el pin %s: %s\n' "$tag" "$actual" >&2
    exit 2
  }
}

clone_tag https://github.com/libsdl-org/SDL.git "$SDL_TAG" "$SOURCE/SDL"
clone_tag https://github.com/libsdl-org/SDL_ttf.git "$TTF_TAG" "$SOURCE/SDL_ttf"

mkdir -p "$SDL_INCLUDEDIR/SDL3" "$SDL_CMAKE_DIR"
cp -a "$SOURCE/SDL/include/SDL3/." "$SDL_INCLUDEDIR/SDL3/"

if [ ! -e "$SDL_LIBDIR/libSDL3.so" ]; then
  target="$(basename -- "$(readlink -f "$SDL_RUNTIME")")"
  ln -s "$target" "$SDL_LIBDIR/libSDL3.so"
fi

cat > "$SDL_CMAKE_DIR/SDL3Config.cmake" <<'CMAKE'
set(SDL3_FOUND TRUE)
set(SDL3_VERSION "3.4.20")
set(SDL3_Headers_FOUND TRUE)
set(SDL3_SDL3-shared_FOUND TRUE)
set(SDL3_SDL3_FOUND TRUE)

get_filename_component(_SDL3_PREFIX "${CMAKE_CURRENT_LIST_DIR}/../../../../" ABSOLUTE)
get_filename_component(_SDL3_LIBRARY "${CMAKE_CURRENT_LIST_DIR}/../../libSDL3.so" REALPATH)
set(_SDL3_INCLUDE_DIR "${_SDL3_PREFIX}/include")

if(NOT TARGET SDL3::Headers)
  add_library(SDL3::Headers INTERFACE IMPORTED)
  set_target_properties(SDL3::Headers PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${_SDL3_INCLUDE_DIR}")
endif()
if(NOT TARGET SDL3::SDL3-shared)
  add_library(SDL3::SDL3-shared SHARED IMPORTED)
  set_target_properties(SDL3::SDL3-shared PROPERTIES
    IMPORTED_LOCATION "${_SDL3_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${_SDL3_INCLUDE_DIR}")
endif()
if(NOT TARGET SDL3::SDL3)
  add_library(SDL3::SDL3 INTERFACE IMPORTED)
  set_target_properties(SDL3::SDL3 PROPERTIES
    INTERFACE_LINK_LIBRARIES SDL3::SDL3-shared
    INTERFACE_INCLUDE_DIRECTORIES "${_SDL3_INCLUDE_DIR}")
endif()
set(SDL3_LIBRARIES SDL3::SDL3)
CMAKE

cat > "$SDL_CMAKE_DIR/SDL3ConfigVersion.cmake" <<'CMAKE'
set(PACKAGE_VERSION "3.4.20")
if(PACKAGE_FIND_VERSION VERSION_EQUAL PACKAGE_VERSION)
  set(PACKAGE_VERSION_EXACT TRUE)
  set(PACKAGE_VERSION_COMPATIBLE TRUE)
elseif(PACKAGE_FIND_VERSION VERSION_LESS PACKAGE_VERSION)
  set(PACKAGE_VERSION_COMPATIBLE TRUE)
endif()
CMAKE

cmake -S "$SOURCE/SDL_ttf" -B "$BUILD" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
  -DCMAKE_SYSROOT="$SYSROOT" \
  -DSDL3_DIR="$SDL_CMAKE_DIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_LIBDIR=lib/aarch64-linux-gnu \
  -DBUILD_SHARED_LIBS=ON \
  -DSDLTTF_VENDORED=ON \
  -DSDLTTF_HARFBUZZ=OFF \
  -DSDLTTF_PLUTOSVG=OFF \
  -DSDLTTF_INSTALL=ON \
  -DSDLTTF_INSTALL_CPACK=OFF \
  -DSDLTTF_SAMPLES=OFF

cmake --build "$BUILD" --parallel "${R36_BUILD_JOBS:-2}"
DESTDIR="$SYSROOT" cmake --install "$BUILD" --prefix /usr

TTF_CONFIG="$(find "$SYSROOT/usr" -type f -name SDL3_ttfConfig.cmake -print -quit)"
[ -n "$TTF_CONFIG" ] || { echo "No se generó SDL3_ttfConfig.cmake." >&2; exit 3; }
TTF_LIBRARY="$(find "$SDL_LIBDIR" -maxdepth 2 -name 'libSDL3_ttf.so*' -type f -print -quit)"
[ -n "$TTF_LIBRARY" ] || { echo "No se encontró la biblioteca compartida SDL3_ttf." >&2; exit 3; }
readelf -h "$TTF_LIBRARY" 2>/dev/null | grep -q 'AArch64' || {
  printf 'La biblioteca SDL3_ttf no es AArch64: %s\n' "$TTF_LIBRARY" >&2
  exit 3
}
printf '\nSDK preparado en sysroot:\n  SDL3 headers: %s/SDL3\n  SDL3 CMake:   %s\n  SDL3_ttf:     %s\n' "$SDL_INCLUDEDIR" "$SDL_CMAKE_DIR" "$TTF_CONFIG"
printf 'No se ha reemplazado libSDL3 runtime de ArkOS ni se ha escrito en la consola.\n'
