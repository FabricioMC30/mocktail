#!/usr/bin/env bash
# Copy the existing ArkOS ARM64 runtime into a host-side sysroot.
# This script only reads the console. It never installs packages or changes ArkOS.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)"
TARGET="${R36_SSH_TARGET:-ark@192.168.100.25}"
SYSROOT_INPUT="${R36_SYSROOT:-$ROOT/sysroot}"

[ -n "$TARGET" ] && [ "$TARGET" != "/" ] || { echo "Destino SSH inválido. Usa usuario@IP." >&2; exit 2; }
[ -n "$SYSROOT_INPUT" ] && [ "$SYSROOT_INPUT" != "/" ] || { echo "Ruta de sysroot insegura." >&2; exit 2; }
command -v ssh >/dev/null 2>&1 || { echo "Falta ssh en el host." >&2; exit 2; }
command -v tar >/dev/null 2>&1 || { echo "Falta tar en el host." >&2; exit 2; }

mkdir -p "$SYSROOT_INPUT"
SYSROOT="$(cd -- "$SYSROOT_INPUT" && pwd -P)"
[ "$SYSROOT" != "/" ] && [ "$SYSROOT" != "$ROOT" ] || {
  echo "Se rechazó una ruta de sysroot que apunta a una carpeta crítica." >&2
  exit 2
}
printf 'Destino SSH: %s\nSysroot local: %s\n' "$TARGET" "$SYSROOT"
ssh "$TARGET" 'sudo -n true' || {
  echo "sudo -n no está disponible en el destino; no se ha copiado nada." >&2
  exit 2
}

if command -v rsync >/dev/null 2>&1 && ssh "$TARGET" 'command -v rsync >/dev/null 2>&1'; then
  echo "[INFO] Sincronizando con rsync de solo lectura."
  copy_tree() {
    local remote="$1"
    if ssh "$TARGET" "test -d '/$remote'"; then
      mkdir -p "$SYSROOT/$remote"
      rsync -a --copy-unsafe-links --numeric-ids --rsync-path="sudo -n rsync" \
        "$TARGET:/$remote/" "$SYSROOT/$remote/"
    else echo "[OMITIDO] /$remote no existe."; fi
  }
  copy_file() {
    local remote="$1"
    if ssh "$TARGET" "test -e '/$remote'"; then
      mkdir -p "$SYSROOT/$(dirname -- "$remote")"
      rsync -a --copy-unsafe-links --numeric-ids --rsync-path="sudo -n rsync" \
        "$TARGET:/$remote" "$SYSROOT/$remote"
    else echo "[OMITIDO] /$remote no existe."; fi
  }
  for path in lib/aarch64-linux-gnu usr/lib/aarch64-linux-gnu usr/include \
              usr/share/pkgconfig usr/share/cmake usr/share/glib-2.0 \
              usr/share/fontconfig etc/ld.so.conf.d etc/fonts; do
    copy_tree "$path"
  done
  copy_file lib/ld-linux-aarch64.so.1
  copy_file etc/ld.so.conf
else
  echo "[INFO] rsync remoto no disponible; usando tar sobre SSH."
  REMOTE_PATHS="$(ssh "$TARGET" '
    for path in lib/aarch64-linux-gnu usr/lib/aarch64-linux-gnu usr/include \
                usr/share/pkgconfig usr/share/cmake usr/share/glib-2.0 \
                usr/share/fontconfig etc/ld.so.conf.d etc/fonts \
                lib/ld-linux-aarch64.so.1 etc/ld.so.conf; do
      if [ -e "/$path" ]; then printf "%s\n" "$path"; fi
    done
  ')"
  [ -n "$REMOTE_PATHS" ] || { echo "No se encontraron rutas del sysroot en el destino." >&2; exit 2; }
  ssh "$TARGET" "sudo -n tar --dereference -C / -cf - $REMOTE_PATHS" | tar -C "$SYSROOT" -xf -
fi

ssh "$TARGET" '
  printf "=== OS ===\n"
  . /etc/os-release 2>/dev/null && printf "%s %s\n" "${ID:-unknown}" "${VERSION_ID:-unknown}"
  printf "=== GLIBC ===\n"
  getconf GNU_LIBC_VERSION 2>/dev/null || true
  printf "=== KERNEL ===\n"
  uname -r
  printf "=== ARCH ===\n"
  dpkg --print-architecture 2>/dev/null || uname -m
  printf "=== SDL3 ===\n"
  readlink -f /usr/lib/aarch64-linux-gnu/libSDL3.so.0 2>/dev/null || true
' > "$SYSROOT/.r36-device-manifest.txt"

printf '\nSysroot base copiado en %s\n' "$SYSROOT"
printf '%s\n' "Esto solo copia archivos existentes en ArkOS." \
  "Los headers -dev ausentes se deben añadir al sysroot desde WSL, no desde la consola."
