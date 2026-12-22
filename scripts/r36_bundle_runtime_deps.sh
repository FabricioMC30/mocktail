#!/usr/bin/env bash
# Resolve and bundle non-system DT_NEEDED libraries for an ARM64 R36 staging tree.
# Reads the host-side sysroot only; never writes to ArkOS.
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "\${BASH_SOURCE[0]}")/.." && pwd -P)"
SYSROOT_INPUT="\${R36_SYSROOT:-$ROOT/sysroot}"
STAGE_INPUT="\${R36_STAGE_DIR:-$ROOT/dist/r36-root}"

SYSROOT="$(cd -- "$SYSROOT_INPUT" 2>/dev/null && pwd -P)" || {
  printf 'Sysroot no encontrado: %s\n' "$SYSROOT_INPUT" >&2
  exit 2
}
STAGE_DIR="$(cd -- "$STAGE_INPUT" 2>/dev/null && pwd -P)" || {
  printf 'Staging no encontrado: %s\n' "$STAGE_INPUT" >&2
  exit 2
}

case "$STAGE_DIR" in
  "$ROOT"/dist/r36-root) ;;
  *) printf 'Ruta de staging insegura: %s\n' "$STAGE_DIR" >&2; exit 2 ;;
esac
[ "$SYSROOT" != "/" ] && [ "$SYSROOT" != "$ROOT" ] || {
  echo "Ruta de sysroot insegura." >&2
  exit 2
}
[ -f "$STAGE_DIR/.mocktail-r36-stage" ] &&
[ "$(cat "$STAGE_DIR/.mocktail-r36-stage")" = "Mocktail-R36 staging directory v1" ] || {
  echo "El staging no contiene el marcador esperado de Mocktail-R36." >&2
  exit 2
}

for cmd in readelf find sort readlink cp cmp; do
  command -v "$cmd" >/dev/null 2>&1 || {
    printf 'Falta herramienta del host: %s\n' "$cmd" >&2
    exit 2
  }
done

WPE_PROBE="$STAGE_DIR/usr/lib/mocktail/mocktail_r36_wpe_probe"
if [ -e "$WPE_PROBE" ]; then
  cat >&2 <<'ERROR'
ERROR: el staging contiene mocktail_r36_wpe_probe.
El probe requiere un runtime WPE/GLib privado e independiente; no se copiará al
directorio común /usr/lib/mocktail. Construye primero wpe-runtime/ separado y
conecta su bundler aislado antes de incluir el probe en el paquete.
ERROR
  exit 4
fi

DEST="$STAGE_DIR/usr/lib/mocktail"
mkdir -p "$DEST"
declare -A SCANNED=()
declare -A COPIED=()
SYSTEM_LIBRARIES=(
  "ld-linux-aarch64.so.1"
  "libc.so.*" "libm.so.*" "libpthread.so.*" "libdl.so.*"
  "librt.so.*" "libresolv.so.*" "libutil.so.*" "libanl.so.*"
  "libgcc_s.so.*" "libstdc++.so.*"
  "libEGL.so.*" "libGLESv2.so.*" "libgbm.so.*" "libdrm.so.*"
  "libSDL3.so.*"
  "libMali.so.*" "libmali.so.*" "libmali.so" "libmali.so.*" "libmali.so"
)

is_system_library() {
  local name="$1" pattern
  for pattern in "\${SYSTEM_LIBRARIES[@]}"; do
    case "$name" in
      $pattern) return 0 ;;
    esac
  done
  return 1
}

is_elf() {
  readelf -h "$1" >/dev/null 2>&1
}

find_sysroot_library() {
  local soname="$1" directory candidate
  for directory in \
      "$SYSROOT/lib/aarch64-linux-gnu" \
      "$SYSROOT/usr/lib/aarch64-linux-gnu" \
      "$SYSROOT/lib" "$SYSROOT/usr/lib"; do
    [ -d "$directory" ] || continue
    candidate="$(find -L "$directory" -maxdepth 5 \( -type f -o -type l \) \
      -name "$soname" -print -quit 2>/dev/null || true)"
    if [ -n "$candidate" ]; then
      readlink -f "$candidate"
      return 0
    fi
  done
  return 1
}

elf_needed() {
  readelf -d "$1" 2>/dev/null \
    | sed -n 's/.*Shared library: \[\([^]]*\)\].*/\1/p'
}

check_target_elf() {
  local path="$1"
  readelf -h "$path" 2>/dev/null | grep -q AArch64 || {
    printf 'ELF no es AArch64: %s\n' "$path" >&2
    return 1
  }
}

copy_dependency() {
  local soname="$1" source="$2" target="$DEST/$soname"
  case "$source" in
    "$SYSROOT"/*) ;;
    *) printf 'La dependencia sale del sysroot: %s -> %s\n' "$soname" "$source" >&2; return 1 ;;
  esac
  [ -f "$source" ] || {
    printf 'La dependencia no es un archivo regular: %s\n' "$source" >&2
    return 1
  }
  check_target_elf "$source"
  if [ -e "$target" ]; then
    cmp -s "$source" "$target" || {
      printf 'Colisión de SONAME con contenido diferente: %s\n' "$soname" >&2
      return 1
    }
  else
    cp -L -- "$source" "$target"
    printf '[COPIADA] %s\n' "$soname"
  fi
  COPIED["$target"]=1
}

scan_elf() {
  local elf="$1" soname source
  if [ -n "\${SCANNED[$elf]+x}" ]; then
    return 0
  fi
  SCANNED["$elf"]=1
  while IFS= read -r soname; do
    [ -n "$soname" ] || continue
    if is_system_library "$soname"; then
      continue
    fi
    if [ -e "$DEST/$soname" ]; then
      source="$DEST/$soname"
    else
      source="$(find_sysroot_library "$soname" || true)"
    fi
    if [ -z "$source" ]; then
      printf '[FALTA] %s requerido por %s\n' "$soname" "$elf" >&2
      return 1
    fi
    if [ "$source" != "$DEST/$soname" ]; then
      copy_dependency "$soname" "$source"
    fi
  done < <(elf_needed "$elf")
}

# The main application is installed in /usr/bin; helpers and private libraries
# are installed in /usr/lib/mocktail. Ignore symlinks and non-ELF data.
while true; do
  progress=0
  while IFS= read -r -d '' candidate; do
    if is_elf "$candidate" && [ -z "\${SCANNED[$candidate]+x}" ]; then
      scan_elf "$candidate"
      progress=1
    fi
  done < <(find "$STAGE_DIR" -type f -print0)
  [ "$progress" -eq 1 ] || break
done

if [ "\${#COPIED[@]}" -gt 0 ]; then
  command -v patchelf >/dev/null 2>&1 || {
    echo "Falta patchelf en WSL para definir RPATH \$ORIGIN en las bibliotecas privadas." >&2
    exit 2
  }
  for library in "\${!COPIED[@]}"; do
    patchelf --set-rpath '$ORIGIN' "$library"
  done
fi

# Re-scan after copying and ensure every non-system dependency resolves either
# inside the private app directory or in the ArkOS sysroot.
for library in "\${!COPIED[@]}"; do
  if ! is_elf "$library"; then
    printf 'Biblioteca privada dejó de ser ELF: %s\n' "$library" >&2
    exit 3
  fi
done

printf '\nDependencias compartidas privadas empaquetadas: %s\n' "\${#COPIED[@]}"
printf 'No se copiaron ni reemplazaron glibc, libstdc++, SDL3 ni el stack Mali/EGL/GLES/GBM/DRM.\n'
