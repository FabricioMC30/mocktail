# R36 ARM64 build dependencies

Target: ArkOS4Clone, AArch64, glibc 2.30, kernel 5.10.252-arkos4clone. Do not link against WSL x86-64 libraries or glibc 2.39.

## Base sysroot
Run from WSL:
```bash
cd ~/src/Mocktail-R36
R36_SSH_TARGET=ark@192.168.100.25 bash scripts/r36_sysroot_sync.sh
```
This copies existing files read-only from ArkOS. It does not install packages or generate missing development headers. Add ARM64 -dev packages to the host sysroot from compatible Ubuntu Eoan archives or source builds. Never apt install on the console.

## SDL pins
- SDL3: release-3.4.20 exact; headers, CMake config and ARM64 library must match the runtime observed on R36.
- SDL3_ttf: release-3.2.2 exact. Its CMake minimum is SDL 3.2.6, satisfied by 3.4.20.
- Build SDL with KMSDRM and OpenGL ES; omit X11/Wayland unless evidence requires them. Determine audio driver from actual ArkOS devices before enabling ALSA/PulseAudio/OSS.
- Do not replace Mali/EGL/GLES libraries on ArkOS.

## Direct CMake dependencies
| Dependency | Metadata | Target files |
|---|---|---|
| OpenSSL | FindOpenSSL | headers, libssl, libcrypto |
| libcurl | FindCURL | curl headers, libcurl |
| nlohmann-json | CMake config | json.hpp and config |
| libyaml | yaml-0.1 | yaml.h, libyaml-0.so |
| minizip | minizip | headers, libminizip |
| Capstone | capstone | capstone.h, libcapstone |
| GLib/GIO | gio-2.0 | glib/gio headers and libraries |
| utf8proc | libutf8proc | utf8proc.h and library |
| fontconfig | fontconfig | headers and library |
| EGL/GLES/GBM/DRM | platform headers | EGL, GLES3, gbm, libdrm headers/runtime |
| SDL3_ttf | CMake config | SDL_ttf.h and exact 3.2.2 library/config |

Use actual SONAMEs and pkg-config metadata: libyaml may be libyaml-0.so.2, not libyaml.so. Build private libraries if needed; never replace libc, libstdc++, Mali, EGL or GLES on the device.

## WPE private dependencies
WPE WebKit 2.54.5 is the recommended candidate. WPE 2.48+ requires GLib >= 2.70; ArkOS has GLib 2.62.4. Build private GLib/GObject/GIO >=2.70 and WPE plus its dependencies for ARM64/glibc 2.30, isolated to the helper with relative RPATH. Keep it out of EmulationStation and the Android client process.

References:
- https://github.com/libsdl-org/SDL/tree/release-3.4.20
- https://github.com/libsdl-org/SDL_ttf/tree/release-3.2.2
- https://wpewebkit.org/release/wpewebkit-2.54.5.html
- https://wpewebkit.org/about/architecture.html


## Preparar SDL3/SDL3_ttf en el sysroot del host

Tras sincronizar el sysroot base y tener instalado el compilador cruzado:

~~~bash
cd ~/src/Mocktail-R36
R36_SYSROOT="$PWD/sysroot" R36_BUILD_JOBS=2 \
  bash scripts/r36_prepare_sdl_sdk.sh
~~~

El script descarga SDL3 `release-3.4.20` y SDL_ttf `release-3.2.2` en `build-r36-deps/`, copia los headers públicos SDL3 y crea un CMake package importado que referencia la biblioteca SDL3 ya copiada del dispositivo. Después compila SDL3_ttf como biblioteca ARM64 compartida, con dependencias vendored, e instala los artefactos solo dentro del sysroot del host mediante DESTDIR.

No reemplaza el runtime SDL3, EGL/GLES ni ninguna biblioteca del dispositivo. Inspecciona los resultados con:

~~~bash
R36_SYSROOT="$PWD/sysroot" bash scripts/r36_build_preflight.sh
~~~

No ejecutes el build principal hasta que el preflight pase. La compatibilidad debe comprobarse también mediante CMake/link y en la consola.


## Initial SDL3_ttf footprint profile

The host-side SDL SDK preparation script builds SDL3_ttf 3.2.2 with vendored FreeType. Optional HarfBuzz shaping and PlutoSVG color-emoji rendering are disabled for the first low-footprint R36 profile. Basic UI text is the target; complex-script shaping and SVG color emoji are not claimed. Reconsider these features only after memory and text-rendering measurements on the device.


## Runtime sonames and linker names

ArkOS may include runtime-only files such as `libcurl.so.4` or `libssl.so.1.1` without the unversioned linker names required by CMake and pkg-config. After synchronizing the device sysroot, run:

~~~bash
cd ~/src/Mocktail-R36
R36_SYSROOT="$PWD/sysroot" bash scripts/r36_link_runtime_sonames.sh
~~~

The script creates relative symlinks inside the host-side sysroot only, and only when it can resolve an AArch64 library already present there. It refuses broken existing links and never writes to ArkOS. The preflight checks these linker names before allowing the main CMake configure step.


Host dependency for packaging: install `patchelf` in WSL before running the final package step. It is used only on copied ARM64 shared libraries inside the local staging directory to set their private `$ORIGIN` RPATH; it does not touch the device sysroot or ArkOS.
