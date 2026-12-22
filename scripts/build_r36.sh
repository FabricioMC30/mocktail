#!/usr/bin/env bash
# Cross-build and stage the R36 ARM64 runtime.
# This is a build/package preparation script, not an on-device installer.

set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
SYSROOT="${R36_SYSROOT:-$ROOT/sysroot}"
BUILD_DIR="${R36_BUILD_DIR:-$ROOT/build-r36}"
STAGE_DIR="$ROOT/dist/r36-root"
JOBS="${R36_BUILD_JOBS:-2}"

if [ ! -d "$SYSROOT" ]; then
  printf 'R36 sysroot no encontrado: %s\n' "$SYSROOT" >&2
  printf 'Construye primero un sysroot ARM64 compatible con ArkOS; no uses el sysroot x86-64 de WSL.\n' >&2
  exit 2
fi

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
  -DMOCKTAIL_BUILD_DESKTOP_WEBVIEW_HELPER=OFF \
  -DMOCKTAIL_BUILD_DESKTOP_FAILURE_DIALOG=OFF \
  -DMOCKTAIL_BUILD_FREEBSD_SOCKET_HELPER=OFF

cmake --build "$BUILD_DIR" --parallel "$JOBS"

case "$STAGE_DIR" in
  "$ROOT"/dist/r36-root) ;;
  *) printf 'Ruta de staging insegura: %s\\n' "$STAGE_DIR" >&2; exit 2 ;;
esac
rm -rf -- "$STAGE_DIR"
DESTDIR="$STAGE_DIR" cmake --install "$BUILD_DIR"

for binary in "$STAGE_DIR/usr/bin/mocktail" \
              "$STAGE_DIR/usr/lib/mocktail/mocktail_updater" \
              "$STAGE_DIR/usr/lib/mocktail/mocktail_cookie_helper"; do
  if [ ! -f "$binary" ]; then
    printf 'Falta el binario esperado: %s\n' "$binary" >&2
    exit 3
  fi
  readelf -h "$binary" | grep -q 'AArch64' || {
    printf 'ELF no AArch64: %s\n' "$binary" >&2
    exit 3
  }
done

mkdir -p "$ROOT/dist"
tar -C "$STAGE_DIR" -czf "$ROOT/dist/mocktail-r36-arm64-rootfs.tar.gz" .
sha256sum "$ROOT/dist/mocktail-r36-arm64-rootfs.tar.gz" \
  > "$ROOT/dist/mocktail-r36-arm64-rootfs.tar.gz.sha256"

printf '\nPaquete de staging creado:\n%s\n' \
  "$ROOT/dist/mocktail-r36-arm64-rootfs.tar.gz"
printf 'ATENCION: esto aún no es un instalador de consola. WebView/login y la transferencia segura de pantalla siguen pendientes.\n'
