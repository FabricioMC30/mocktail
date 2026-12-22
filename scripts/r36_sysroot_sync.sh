#!/usr/bin/env bash
# Copy existing ArkOS runtime files into a host-side sysroot; device is read-only.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
TARGET="${R36_SSH_TARGET:-ark@192.168.100.25}"
SYSROOT="${R36_SYSROOT:-$ROOT/sysroot}"
REMOTE_RSYNC_PATH="${R36_REMOTE_RSYNC_PATH:-sudo -n rsync}"
[ -n "$TARGET" ] && [ "$TARGET" != "/" ] || { echo "Invalid SSH target" >&2; exit 2; }
[ -n "$SYSROOT" ] && [ "$SYSROOT" != "/" ] && [ "$SYSROOT" != "$ROOT" ] || { echo "Unsafe sysroot path" >&2; exit 2; }
for c in ssh rsync; do command -v "$c" >/dev/null || { echo "Missing host command: $c" >&2; exit 2; }; done
ssh "$TARGET" 'command -v rsync >/dev/null 2>&1 && sudo -n true' || { echo "Remote rsync/sudo -n unavailable; no changes made." >&2; exit 2; }
mkdir -p "$SYSROOT"
copy_tree() {
  local remote="$1" dest="$2"
  if ssh "$TARGET" "test -d '/$remote'"; then
    mkdir -p "$SYSROOT/$dest"
    rsync -a --copy-unsafe-links --numeric-ids --rsync-path="$REMOTE_RSYNC_PATH" "$TARGET:/$remote/" "$SYSROOT/$dest/"
  else echo "[SKIP] /$remote not present"; fi
}
copy_file() {
  local remote="$1" dest="$2"
  if ssh "$TARGET" "test -e '/$remote'"; then
    mkdir -p "$(dirname "$SYSROOT/$dest")"
    rsync -a --copy-unsafe-links --numeric-ids --rsync-path="$REMOTE_RSYNC_PATH" "$TARGET:/$remote" "$SYSROOT/$dest"
  else echo "[SKIP] /$remote not present"; fi
}
copy_tree lib/aarch64-linux-gnu lib/aarch64-linux-gnu
copy_tree usr/lib/aarch64-linux-gnu usr/lib/aarch64-linux-gnu
copy_tree usr/include usr/include
copy_tree usr/share/pkgconfig usr/share/pkgconfig
copy_tree usr/share/cmake usr/share/cmake
copy_tree usr/share/glib-2.0 usr/share/glib-2.0
copy_tree usr/share/fontconfig usr/share/fontconfig
copy_tree etc/ld.so.conf.d etc/ld.so.conf.d
copy_tree etc/fonts etc/fonts
copy_file lib/ld-linux-aarch64.so.1 lib/ld-linux-aarch64.so.1
copy_file etc/ld.so.conf etc/ld.so.conf
ssh "$TARGET" 'getconf GNU_LIBC_VERSION; uname -r; dpkg --print-architecture; readlink -f /usr/lib/aarch64-linux-gnu/libSDL3.so.0 2>/dev/null || true' > "$SYSROOT/.r36-device-manifest.txt"
echo "Base sysroot copied to $SYSROOT. Missing -dev headers must be added on host, not on ArkOS."
