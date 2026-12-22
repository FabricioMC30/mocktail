#!/usr/bin/env python3
"""Read-only SDL3 capability probe for the Mocktail-R36 port.

This script only queries SDL version metadata and the compiled-in video-driver
list. It deliberately does not call SDL_Init or initialize video/input,
open DRM/framebuffer/input devices, or interact with EmulationStation.
"""
import ctypes
import ctypes.util
import os
import sys

candidates = [
    "/usr/lib/aarch64-linux-gnu/libSDL3.so.0",
    "/usr/local/lib/aarch64-linux-gnu/libSDL3.so.0",
    ctypes.util.find_library("SDL3"),
]
library = next((p for p in candidates if p and
                (os.path.isabs(p) and os.path.exists(p) or not os.path.isabs(p))),
               None)

print("===== SDL3 READ-ONLY PROBE =====")
if not library:
    print("[ERROR] No se encontro libSDL3.")
    sys.exit(1)

try:
    sdl = ctypes.CDLL(library)
except OSError as exc:
    print(f"[ERROR] No se pudo cargar SDL3: {exc}")
    sys.exit(1)

try:
    get_version = sdl.SDL_GetVersion
    get_version.argtypes = []
    get_version.restype = ctypes.c_int

    get_count = sdl.SDL_GetNumVideoDrivers
    get_count.argtypes = []
    get_count.restype = ctypes.c_int

    get_driver = sdl.SDL_GetVideoDriver
    get_driver.argtypes = [ctypes.c_int]
    get_driver.restype = ctypes.c_char_p
except AttributeError as exc:
    print(f"[ERROR] Faltan funciones SDL3 esperadas: {exc}")
    sys.exit(1)

version = get_version()
major = version // 1_000_000
minor = (version // 1_000) % 1_000
patch = version % 1_000
print(f"Biblioteca: {library}")
print(f"Version SDL: {major}.{minor}.{patch}")

count = get_count()
print(f"Controladores de video compilados: {count}")
drivers = []
for index in range(max(0, count)):
    raw = get_driver(index)
    name = raw.decode("utf-8", "replace") if raw else "<null>"
    drivers.append(name)
    print(f"  [{index}] {name}")

if any("kmsdrm" in name.lower() for name in drivers):
    print("[INFO] SDL incluye un controlador KMSDRM.")
else:
    print("[INFO] No aparece KMSDRM en la lista de controladores.")

print("[OK] No se inicializo SDL ni se abrieron dispositivos graficos o de entrada.")
