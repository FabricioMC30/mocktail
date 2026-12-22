#!/usr/bin/env bash
# Cross-build and stage the R36 ARM64 runtime.
# This is a build/package preparation script, not an on-device installer.

set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
SYSROOT="${R36_SYSROOT:-$ROOT/sysroot}"
BUILD_DIR="${R36_BUILD_DIR:-$ROOT/build-r36}"
STAGE_DIR="$ROOT/dist/r36-root"
JOBS="${R36_BUILD_JOBS:-2}"
ALLOW_INCOMPLETE_WEBVIEW="${R36_ALLOW_INCOMPLETE_WEBVIEW:-0}"

case "$JOBS" in
  ''|*[!0-9]*|0) echo "R36_BUILD_JOBS debe ser un entero positivo." >&2; exit 2 ;;
esac
if [ "$ALLOW_INCOMPLETE_WEBVIEW" != "1" ]; then
  echo "BLOQUEADO: falta implementar WPE WebView; no se genera paquete instalable. Usa R36_ALLOW_INCOMPLETE_WEBVIEW=1 solo para pruebas ABI experimentales." >&2
  exit 4
fi
if [ ! -d "$SYSROOT" ]; then
  printf 'R36 sysroot no encontrado: %s\n' "$SYSROOT" >&2
  printf 'Construye primero un sysroot ARM64 compatible con ArkOS; no uses el sysroot x86-64 de WSL.\n' >&2
  exit 2
fi

R36_SYSROOT="$SYSROOT" bash "$ROOT/scripts/r36_link_runtime_sonames.sh" || {
  printf 'No se pudieron preparar los nombres de enlace ARM64 en el sysroot del host.\n' >&2
  exit 2
}

R36_SYSROOT="$SYSROOT" bash "$ROOT/scripts/r36_build_preflight.sh" || {
  printf 'Preflight falló. No se inició la compilación.\n' >&2
  exit 2
}

cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/toolchains/r36-arkos.cmake" \
  -DCMAKE_SYSROOT="$SYSROOT" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DBUILD_TESTING=OFF \
  -DMOCKTAIL_R36_TARGET=ON \
  -DMOCKTAIL_R36_ALLOW_INCOMPLETE_WEBVIEW=ON \
  -DMOCKTAIL_R36_SDL3_VERSION=3.4.20 \
  -DMOCKTAIL_R36_SDL3_TTF_VERSION=3.2.2 \
  -DMOCKTAIL_BUILD_DESKTOP_WEBVIEW_HELPER=OFF \
  -DMOCKTAIL_BUILD_DESKTOP_FAILURE_DIALOG=OFF \
  -DMOCKTAIL_BUILD_FREEBSD_SOCKET_HELPER=OFF

cmake --build "$BUILD_DIR" --parallel "$JOBS"

if [ -L "$ROOT/dist" ]; then
  echo "El directorio dist no puede ser un enlace simbólico." >&2
  exit 2
fi
mkdir -p "$ROOT/dist"
case "$STAGE_DIR" in
  "$ROOT"/dist/r36-root) ;;
  *) printf 'Ruta de staging insegura: %s\n' "$STAGE_DIR" >&2; exit 2 ;;
esac
STAGE_MARKER="$STAGE_DIR/.mocktail-r36-stage"
if [ -e "$STAGE_DIR" ]; then
  if [ -L "$STAGE_DIR" ] || [ ! -d "$STAGE_DIR" ] || [ ! -f "$STAGE_MARKER" ] ||
     [ "$(cat "$STAGE_MARKER" 2>/dev/null || true)" != "Mocktail-R36 staging directory v1" ]; then
    printf 'Staging existente sin marcador válido; no se eliminará: %s\n' "$STAGE_DIR" >&2
    exit 2
  fi
  rm -rf -- "$STAGE_DIR"
fi
mkdir -p "$STAGE_DIR"
printf '%s\n' "Mocktail-R36 staging directory v1" > "$STAGE_MARKER"
trap 'if [ -d "$STAGE_DIR" ] && [ ! -e "$STAGE_MARKER" ]; then printf "%s\n" "Mocktail-R36 staging directory v1" > "$STAGE_MARKER"; fi' EXIT
DESTDIR="$STAGE_DIR" cmake --install "$BUILD_DIR"

R36_SYSROOT="$SYSROOT" R36_STAGE_DIR="$STAGE_DIR" \
  bash "$ROOT/scripts/r36_bundle_runtime_deps.sh"

for binary in "$STAGE_DIR/usr/bin/mocktail" \
              "$STAGE_DIR/usr/lib/mocktail/mocktail_updater" \
              "$STAGE_DIR/usr/lib/mocktail/mocktail_cookie_helper"; do
  if [ ! -f "$binary" ]; then
    printf 'Falta el binario esperado: %s\n' "$binary" >&2
    exit 3
  fi
done

check_elf() {
  local path="$1" arch max_glibc
  arch="$(readelf -h "$path" 2>/dev/null | awk -F: '/Machine:/ {sub(/^[[:space:]]+/, "", $2); print $2; exit}')"
  if [ "$arch" != "AArch64" ]; then
    printf 'ELF con arquitectura inesperada (%s): %s\n' "$arch" "$path" >&2
    return 1
  fi
  max_glibc="$(readelf --version-info "$path" 2>/dev/null \
    | grep -oE 'GLIBC_[0-9]+(\.[0-9]+)*' \
    | sed 's/^GLIBC_//' | sort -Vu | tail -n 1 || true)"
  if [ -n "$max_glibc" ] &&
     [ "$(printf '%s\n' 2.30 "$max_glibc" | sort -V | tail -n 1)" != "2.30" ]; then
    printf 'El ELF requiere GLIBC_%s, superior al objetivo 2.30: %s\n' "$max_glibc" "$path" >&2
    return 1
  fi
  printf '[OK] AArch64 / glibc<=2.30: %s\n' "$path"
}

while IFS= read -r -d '' candidate; do
  if readelf -h "$candidate" >/dev/null 2>&1; then
    check_elf "$candidate"
  fi
done < <(find "$STAGE_DIR" -type f -print0)

mkdir -p "$ROOT/dist"
rm -f -- "$STAGE_MARKER"
tar -C "$STAGE_DIR" -czf "$ROOT/dist/mocktail-r36-arm64-EXPERIMENTAL.tar.gz" .
sha256sum "$ROOT/dist/mocktail-r36-arm64-EXPERIMENTAL.tar.gz" \
  > "$ROOT/dist/mocktail-r36-arm64-EXPERIMENTAL.tar.gz.sha256"
printf '%s\n' "Mocktail-R36 staging directory v1" > "$STAGE_MARKER"
trap - EXIT

printf '\nPaquete de staging creado:\n%s\n' \
  "$ROOT/dist/mocktail-r36-arm64-EXPERIMENTAL.tar.gz"
printf 'EXPERIMENTAL_NOT_INSTALLABLE: WebView, DRM, entrada, audio y experiencia real no validados.\n'
