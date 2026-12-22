# Mocktail-R36

[![Upstream](https://img.shields.io/badge/upstream-komaruworld%2Fmocktail-blue)](https://github.com/komaruworld/mocktail)
[![Platform](https://img.shields.io/badge/target-R36%20Ultra-orange)](#hardware-target)
[![Architecture](https://img.shields.io/badge/architecture-ARM64-green)](#hardware-target)
[![Status](https://img.shields.io/badge/status-experimental-yellow)](#project-status)
[![License](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)

**Mocktail-R36** is an experimental device-adaptation project based on
[Mocktail](https://github.com/komaruworld/mocktail). Its goal is to investigate
whether the Android ARM64 Roblox client can run on the **R36 Ultra handheld
running ArkOS**.

This repository focuses on device-specific compatibility, graphics, input,
and performance research. It is not an official Roblox product and is not
affiliated with Roblox Corporation.

> **Current status:** the R36 Ultra's Mali graphics stack has been initialized
> successfully through GBM/EGL, and an OpenGL ES 3.2 context has been created on
> the render node. This confirms accelerated graphics initialization; it does
> **not** yet mean Mocktail or Roblox is running on the handheld.

## Project status

The port is in the initial bring-up phase. The device-specific branch is
`r36-port`; the upstream-derived runtime has not yet been modified to claim
KMSDRM or Roblox compatibility.

See the [R36 porting plan](docs/r36/PORTING_PLAN.md) for verified results,
unknowns, and safety constraints.

## Project goals

- Validate the ARM64 Mocktail runtime on the R36 Ultra.
- Adapt the graphics path to the device's ArkOS/Linux environment.
- Investigate SDL3 display and input support without disrupting ArkOS or
  EmulationStation.
- Verify Android ARM64 Roblox client startup and compatibility.
- Measure rendering performance, memory use, stability, and thermal behavior.
- Keep device changes reversible; avoid replacing system graphics libraries
  or modifying boot configuration.

## Hardware target

| Component | Detected / known configuration |
| --- | --- |
| Handheld | R36 Ultra |
| SoC | Rockchip RK3326 |
| CPU architecture | AArch64 (ARM64) |
| GPU | ARM Mali-G31 (Bifrost) |
| Graphics driver | Mali DDK g29p1-12eac0 |
| Display | 720 × 720, DSI-1 |
| Memory | Approximately 1 GB |
| Operating system | ArkOS4Clone |
| Base userspace | Ubuntu 19.10 (Eoan) |
| Kernel | Linux 5.10.252-arkos4clone |

Hardware details are based on diagnostics collected from the target handheld
and may be refined as testing continues.

## Verified graphics capabilities

The following checks have been completed directly on the R36 Ultra:

| Test | Result |
| --- | --- |
| ARM64 userspace | Passed |
| Mali-G31 kernel driver detected | Passed |
| Mali userspace library loaded | Passed |
| GBM device created from `/dev/dri/renderD128` | Passed |
| EGL initialized through GBM | Passed |
| OpenGL ES 3 context created | Passed |
| OpenGL ES 3.2 renderer identified as Mali-G31 | Passed |
| Basic GL error check | `0x0` |
| Vulkan rendering | Not yet tested |
| Mocktail startup on the handheld | Not yet tested |
| Roblox gameplay | Not yet tested |

The graphics test uses a GBM/EGL pbuffer on the render node. It does not take
DRM master, change the display mode, or replace the framebuffer used by
EmulationStation.

## Compatibility approach

Mocktail provides Android ABI and JNI compatibility for the Android Roblox
client and connects it to Linux graphics and input components. Upstream
Mocktail offers experimental AArch64 builds for the Android `arm64-v8a`
client.

The R36 Ultra is more constrained than a typical Linux desktop. ArkOS currently
runs without a conventional desktop session in this setup. Adaptation work
must therefore establish:

1. Whether the ARM64 release starts with the libraries available on ArkOS.
2. Whether SDL3 can use the handheld's display and input stack.
3. Whether a safe display path is possible while respecting DRM ownership.
4. Whether the Roblox client can initialize and render on the Mali-G31.
5. Whether the device's memory and CPU/GPU performance are sufficient.

No compatibility or performance result will be claimed until it has been
reproduced on the actual device.

## Development principles

- **Preserve ArkOS:** do not replace the system image or update core system
  libraries as a shortcut.
- **Protect the active display:** do not seize DRM master or change KMS modes
  while EmulationStation is using the display.
- **Prefer isolated tests:** use the DRM render node and off-screen rendering
  where possible.
- **Make reversible changes:** keep experimental files separate from the
  system installation and document configuration changes.
- **Use legitimate client files:** Mocktail does not bundle Roblox. Use its
  supported client acquisition flow; do not use modified clients, executors,
  injectors, or anti-cheat bypasses.

## Working on the R36 Ultra

Run the read-only diagnostic script on the handheld:

```bash
bash scripts/r36_preflight.sh
```

It collects OS, memory, storage, Mali, DRM, SDL3/library, and input-device
information. It does not install packages, change permissions, stop
EmulationStation, open DRM devices, or modify the display.

The [R36 porting plan](docs/r36/PORTING_PLAN.md) tracks the staged work.

For the installable device build, see the [R36 installation requirements](docs/r36/INSTALLATION_REQUIREMENTS.md). See [R36 build dependencies](docs/r36/BUILD_DEPENDENCIES.md) and [WebView/display architecture](docs/r36/WEBVIEW_AND_DISPLAY_DESIGN.md). The WPE design now includes a standalone frame-transport utility and a dedicated fd-199 channel in the helper launcher, with a process-level test. Real WPEBuffer export and SDL composition remain pending. See the [WPE custom platform implementation plan](docs/r36/WPE_CUSTOM_PLATFORM_IMPLEMENTATION.md) and the [read-only sysroot linker-name preparation](scripts/r36_link_runtime_sonames.sh) and [R36 device diagnostics](scripts/r36_device_diagnostics.sh). A read-only cross-build preflight is available at `bash scripts/r36_build_preflight.sh`. The preflight does not compile or install anything.

**Release status:** no R36 installation package is ready yet. The target sysroot, SDL3 development headers, KMSDRM presentation, Roblox WebView backend, and on-device end-to-end validation remain outstanding.

## Upstream project

This repository is a device-focused fork of
[komaruworld/mocktail](https://github.com/komaruworld/mocktail). The upstream
implementation, documentation, release history, and licensing remain the
source of truth for the underlying compatibility layer.

- [Upstream source](https://github.com/komaruworld/mocktail)
- [Upstream releases](https://github.com/komaruworld/mocktail/releases)
- [Upstream documentation](https://github.com/komaruworld/mocktail#readme)

AArch64 support in upstream Mocktail is experimental. The existence of an
ARM64 build does not guarantee compatibility with the RK3326, Mali-G31, or
ArkOS environment.

## License

This project retains the upstream [Apache License 2.0](LICENSE). Third-party
components remain subject to their respective licenses.
