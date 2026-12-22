#!/usr/bin/env bash
# Read-only ArkOS diagnostics for R36 input, audio, DRM and graphics permissions.
# Does not stop services, change permissions, install packages or open DRM for modesetting.
set -u
section() { printf '\n===== %s =====\n' "$1"; }
have() { command -v "$1" >/dev/null 2>&1; }

section "SYSTEM / ABI"
uname -a
[ ! -r /etc/os-release ] || sed -n '1,8p' /etc/os-release
getconf GNU_LIBC_VERSION 2>/dev/null || true
dpkg --print-architecture 2>/dev/null || true
id
printf '\nMemory:\n'
awk '/^(MemTotal|MemAvailable|SwapTotal|SwapFree):/ {print}' /proc/meminfo 2>/dev/null

section "STORAGE"
df -h / 2>/dev/null || true
df -h /roms 2>/dev/null || true

section "DISPLAY / DRM DEVICE PERMISSIONS"
for path in /dev/dri /dev/mali0 /dev/fb0; do
  if [ -e "$path" ]; then
    ls -ld "$path"
    [ ! -d "$path" ] || ls -l "$path"
  else
    printf '[NO EXISTE] %s\n' "$path"
  fi
done
if have fuser && [ -e /dev/dri/card0 ]; then
  echo "Procesos que mantienen abiertos card0 (solo lectura):"
  fuser -v /dev/dri/card0 2>&1 || true
fi

section "INPUT DEVICES"
if [ -r /proc/bus/input/devices ]; then
  awk '
    /^I: Bus=/ { if (name != "") print name "\n" handlers "\n"; name=""; handlers="" }
    /^N: Name=/ { name=$0 }
    /^H: Handlers=/ { handlers=$0 }
    END { if (name != "") print name "\n" handlers "\n" }
  ' /proc/bus/input/devices
fi
if [ -d /dev/input ]; then ls -l /dev/input; else echo "/dev/input no existe"; fi

section "AUDIO DEVICES"
if [ -r /proc/asound/cards ]; then cat /proc/asound/cards; else echo "/proc/asound/cards no existe"; fi
if [ -d /dev/snd ]; then ls -l /dev/snd; else echo "/dev/snd no existe"; fi
if have aplay; then aplay -l 2>&1 || true; else echo "aplay no está instalado"; fi
if have arecord; then arecord -l 2>&1 || true; else echo "arecord no está instalado"; fi

section "RUNTIME LIBRARIES"
if have ldconfig; then
  ldconfig -p 2>/dev/null | grep -Ei \
    'libSDL3|SDL3_ttf|libEGL|libGLESv2|libgbm|libdrm|libasound|libpulse|libcurl|libssl|libcrypto|libyaml|libminizip|libcapstone|libutf8proc|libfontconfig|libgio-2.0|libglib-2.0' \
    || true
fi
for path in /usr/lib/aarch64-linux-gnu/libSDL3.so.0 \
            /usr/lib/aarch64-linux-gnu/libSDL3.so.0.4.20; do
  [ ! -e "$path" ] || ls -l "$path"
done

section "PKG-CONFIG DEVELOPMENT METADATA"
if have pkg-config; then
  for module in sdl3 SDL3_ttf gio-2.0 yaml-0.1 minizip capstone libutf8proc fontconfig; do
    if pkg-config --exists "$module"; then
      printf '[DISPONIBLE] %-14s %s\n' "$module" "$(pkg-config --modversion "$module")"
    else
      printf '[NO DISPONIBLE] %s\n' "$module"
    fi
  done
else
  echo "pkg-config no está instalado"
fi
printf '\nDiagnóstico completado. No se modificó ArkOS ni se intentó tomar DRM master.\n'
