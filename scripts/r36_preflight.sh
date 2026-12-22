#!/usr/bin/env bash
# Read-only diagnostics for the Mocktail-R36 port.
# This script does not install packages, change permissions, stop services,
# open DRM devices, or modify the display.

set -u

section() {
  printf '\n===== %s =====\n' "$1"
}

show_file() {
  local path="$1"
  if [ -r "$path" ]; then
    cat "$path"
  else
    printf '[no disponible o sin permisos] %s\n' "$path"
  fi
}

section "IDENTIDAD DEL SISTEMA"
printf 'Kernel: '
uname -a 2>/dev/null || true
printf 'Arquitectura: '
uname -m 2>/dev/null || true
printf 'Bits userspace: '
getconf LONG_BIT 2>/dev/null || true
printf 'Distribución:\n'
show_file /etc/os-release

section "MEMORIA"
if [ -r /proc/meminfo ]; then
  grep -E '^(MemTotal|MemAvailable|SwapTotal|SwapFree):' /proc/meminfo || true
else
  printf '[no disponible]\n'
fi

section "ALMACENAMIENTO"
df -h / /roms 2>/dev/null || true

section "GPU MALI"
if [ -e /sys/class/misc/mali0 ]; then
  printf 'mali0: presente\n'
  printf 'Driver: '
  readlink -f /sys/class/misc/mali0/device/driver 2>/dev/null || true
  printf 'Dispositivo:\n'
  show_file /sys/class/misc/mali0/device/uevent
else
  printf 'mali0: no encontrado\n'
fi

section "DISPOSITIVOS GRAFICOS"
for path in /dev/dri/card* /dev/dri/renderD* /dev/mali0 /dev/fb*; do
  [ -e "$path" ] || continue
  ls -l "$path" 2>/dev/null || true
done

section "DRM: ESTADO ACTUAL (SOLO LECTURA)"
if [ -r /sys/kernel/debug/dri/0/clients ]; then
  cat /sys/kernel/debug/dri/0/clients
else
  printf 'DRM clients: no disponible o requiere permisos elevados\n'
fi
if [ -r /sys/kernel/debug/dri/0/state ]; then
  grep -E '^(plane|crtc|connector|\s*crtc=|\s*fb=|\s*active=)' \
    /sys/kernel/debug/dri/0/state | head -60 || true
else
  printf 'DRM state: no disponible o requiere permisos elevados\n'
fi

section "SESION Y PROCESOS"
printf 'Usuario: '
id 2>/dev/null || true
printf 'Variables de sesión gráfica:\n'
env | grep -E '^(DISPLAY|WAYLAND_DISPLAY|XDG_SESSION_TYPE|SDL_VIDEODRIVER)=' || true
printf 'Procesos relevantes:\n'
ps -eo pid,comm,args 2>/dev/null | grep -E '[e]mulationstation|[w]eston|[X]org|[X]wayland' || true

section "SDL3 Y GRAFICOS USERSpace"
if command -v ldconfig >/dev/null 2>&1; then
  ldconfig -p 2>/dev/null | grep -E 'lib(SDL3|EGL|GLESv2|vulkan|gbm|drm)\.so' || true
else
  printf 'ldconfig: no disponible\n'
fi
for path in /usr/lib/aarch64-linux-gnu/libSDL3.so* \
            /usr/local/lib/aarch64-linux-gnu/libSDL3.so* \
            /usr/lib/aarch64-linux-gnu/mali/libmali-bifrost-g31-g29p1.so; do
  [ -e "$path" ] && ls -l "$path" 2>/dev/null
done

section "ENTRADAS"
for path in /dev/input/event*; do
  [ -e "$path" ] || continue
  ls -l "$path" 2>/dev/null || true
done

section "FIN"
printf 'Diagnostico de solo lectura completado. No se modifico el sistema.\n'
