#!/usr/bin/env bash
# Add host-sysroot linker names for versioned ARM64 runtime libraries.
# This script never changes the ArkOS device or installs packages.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
SYSROOT_INPUT="${R36_SYSROOT:-$ROOT/sysroot}"
SYSROOT="$(cd -- "$SYSROOT_INPUT" 2>/dev/null && pwd -P)" || {
  echo "No existe el sysroot: $SYSROOT_INPUT" >&2
  exit 2
}
[ "$SYSROOT" != "/" ] && [ "$SYSROOT" != "$ROOT" ] || {
  echo "Ruta de sysroot insegura." >&2
  exit 2
}
for cmd in find readelf sort readlink realpath; do
  command -v "$cmd" >/dev/null 2>&1 || {
    printf 'Falta herramienta del host: %s\n' "$cmd" >&2
    exit 2
  }
done

LIBDIRS=(
  "$SYSROOT/usr/lib/aarch64-linux-gnu"
  "$SYSROOT/lib/aarch64-linux-gnu"
  "$SYSROOT/usr/lib"
  "$SYSROOT/lib"
)

create_link() {
  local link_name="$1"
  shift
  local patterns=("$@")
  local directory candidate resolved relative link_path

  for directory in "${LIBDIRS[@]}"; do
    [ -d "$directory" ] || continue
    link_path="$directory/$link_name"
    if [ -e "$link_path" ]; then
      readelf -h "$link_path" 2>/dev/null | grep -q AArch64 || {
        printf 'El enlace existente no apunta a un ELF ARM64: %s\n' "$link_path" >&2
        return 1
      }
      printf '[OK] %s ya existe\n' "$link_path"
      return 0
    fi
    if [ -L "$link_path" ]; then
      printf 'Existe un enlace roto; no se reemplazará automáticamente: %s\n' "$link_path" >&2
      return 1
    fi

    candidate=""
    for pattern in "${patterns[@]}"; do
      candidate="$(find -L "$directory" -maxdepth 4 -type f \
        -name "$pattern" -print 2>/dev/null | sort -V | tail -n 1)"
      [ -n "$candidate" ] && break
    done
    [ -n "$candidate" ] || continue

    resolved="$(readlink -f "$candidate")"
    case "$resolved" in
      "$SYSROOT"/*) ;;
      *)
        printf 'La biblioteca resuelta sale del sysroot: %s -> %s\n' "$candidate" "$resolved" >&2
        return 1
        ;;
    esac
    readelf -h "$resolved" 2>/dev/null | grep -q AArch64 || {
      printf 'Biblioteca candidata no es AArch64: %s\n' "$resolved" >&2
      return 1
    }
    relative="$(realpath --relative-to="$directory" "$resolved")"
    ln -s -- "$relative" "$link_path"
    printf '[CREADO] %s -> %s\n' "$link_path" "$relative"
    return 0
  done

  printf '[FALTA] %s (runtime versionado ausente en el sysroot)\n' "$link_name" >&2
  return 1
}

failures=0
create_link libEGL.so 'libEGL.so.*' || failures=$((failures + 1))
create_link libGLESv2.so 'libGLESv2.so.*' || failures=$((failures + 1))
create_link libgbm.so 'libgbm.so.*' || failures=$((failures + 1))
create_link libdrm.so 'libdrm.so.*' || failures=$((failures + 1))
create_link libcurl.so 'libcurl.so.*' || failures=$((failures + 1))
create_link libssl.so 'libssl.so.*' || failures=$((failures + 1))
create_link libcrypto.so 'libcrypto.so.*' || failures=$((failures + 1))
create_link libyaml-0.so 'libyaml-0.so.*' || failures=$((failures + 1))
create_link libyaml.so 'libyaml-0.so.*' 'libyaml.so.*' || failures=$((failures + 1))
create_link libminizip.so 'libminizip.so.*' || failures=$((failures + 1))
create_link libcapstone.so 'libcapstone.so.*' || failures=$((failures + 1))
create_link libutf8proc.so 'libutf8proc.so.*' || failures=$((failures + 1))
create_link libfontconfig.so 'libfontconfig.so.*' || failures=$((failures + 1))
create_link libgio-2.0.so 'libgio-2.0.so.*' || failures=$((failures + 1))
create_link libglib-2.0.so 'libglib-2.0.so.*' || failures=$((failures + 1))

if [ "$failures" -ne 0 ]; then
  printf 'No se pudieron preparar %s nombres de enlace. El sysroot sigue siendo recuperable; no se modificó ArkOS.\n' "$failures" >&2
  exit 1
fi
printf '\nNombres de enlace preparados en el sysroot del host. No se modificó ArkOS.\n'
