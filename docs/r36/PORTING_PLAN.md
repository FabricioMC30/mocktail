# R36 Ultra porting plan

This document tracks the device-specific work for running the Android ARM64 Roblox client through Mocktail on the R36 Ultra. This remains an experimental target.

## Target snapshot (22 Dec 2026)

| Item | Observed value |
| --- | --- |
| Device / SoC | R36 Ultra / Rockchip RK3326 |
| Userspace | AArch64, 64-bit |
| OS | ArkOS4Clone, Ubuntu 19.10 (Eoan) userspace |
| Kernel | Linux 5.10.252-arkos4clone |
| RAM | 992,080 kB total; 653,232 kB available in latest preflight |
| Swap | 1 GiB total; 1 GiB free |
| GPU | ARM Mali-G31 Bifrost |
| Mali DDK | g29p1-12eac0 |
| Display | DSI-1, 720 × 720 (previously confirmed) |
| Graphics devices | `/dev/dri/card0`, `/dev/dri/renderD128`, `/dev/mali0`, `/dev/fb0` |
| SDL3 library | `/usr/lib/aarch64-linux-gnu/libSDL3.so.0.4.20` |
| Input nodes | `/dev/input/event0` through `event3` |
| Root filesystem | 11 GiB total, 1.9 GiB available |
| `/roms` filesystem | 221 GiB total, 100 GiB available |

The preflight ran as user `ark`. DRM debugfs files were not readable without elevated permissions; this does not mean DRM is absent. EmulationStation was running (launcher PID 526, main process PID 544). User `ark` belongs to `video` and `input`, but not `render`.

## Verified graphics capabilities

- Mali kernel driver is bound to the Rockchip GPU.
- Mali userspace library loads successfully.
- GBM creates a device using `/dev/dri/renderD128`.
- EGL initializes through GBM.
- An OpenGL ES 3 context was created successfully.
- The context reports `GL_RENDERER = Mali-G31` and OpenGL ES 3.2.
- Off-screen pbuffer test returned `GL_ERROR = 0x0`.
- These tests did not take DRM master or change the active display.
- EmulationStation has previously been observed holding DRM master on `/dev/dri/card0`.

## Latest preflight findings

- SDL3 is installed, but its exact version and compiled-in video drivers (including KMSDRM) are not yet confirmed. Library presence alone does not prove KMSDRM support.
- Four input event nodes exist. Their device names, capabilities, and SDL mappings are not yet identified.
- `libvulkan.so.1` exists, but Vulkan ICD functionality and actual Mali Vulkan rendering are unverified.
- DRM debugfs state was unavailable to the unprivileged preflight process.
- Keep large downloads and build artifacts on `/roms`; the root filesystem has only 1.9 GiB free.
- About 653 MiB RAM was available at preflight time. This is a major constraint; measure peak memory before launching the Android client.

## Not verified yet

- Exact SDL3 version and compiled-in video backends.
- SDL3 KMSDRM display creation on this kernel/device.
- Safe, exclusive display handoff from EmulationStation.
- Mapping of the four input nodes to handheld controls.
- Vulkan loader and Mali Vulkan ICD functionality.
- Mocktail startup; Roblox startup, login, or gameplay.
- Frame rate, input latency, audio, thermal behavior, or sustained stability.

An installed `libvulkan.so.1` alone is not proof of a working Vulkan driver.

## Work stages

### 1. Reproducible target diagnostics

Run `bash scripts/r36_preflight.sh`. It is read-only and does not install packages, change permissions, stop EmulationStation, open DRM devices, or modify display state.

### 2. Identify SDL3 capabilities without opening the display

Run `python3 scripts/r36_sdl_probe.py`. It queries SDL version metadata and the compiled-in video-driver list. It deliberately does not call `SDL_Init`, initialize video/input, or access DRM, framebuffer, or input devices.

### 3. Establish the SDL3 display path

If KMSDRM is present, inspect its requirements before any display test. The current Mocktail platform adapter extracts X11 and Wayland native handles only. KMSDRM needs an explicit adapter; it must not be represented as an X11 or Wayland surface. Any display ownership test requires a separately planned EmulationStation handoff and recovery path.

### 4. Select a graphics path based on evidence

The confirmed starting point is system EGL/OpenGL ES 3.2 through GBM. Test Vulkan independently before enabling the Vulkan/ANGLE path. Backend selection must fail closed; do not silently fall back to software rendering or claim acceleration without device validation.

### 5. Add device-specific runtime configuration

Introduce an opt-in R36 profile only after checking how device profiles and graphics configuration are consumed by the Android guest. Do not change the default profile or impersonate an unrelated device.

### 6. Validate input, audio, and resources

Identify input devices and SDL gamepad mappings without consuming events from the active frontend. Check audio, memory headroom, and CPU/GPU load. Measure peak resident memory before tuning texture or cache limits.

### 7. Run the client and measure performance

Start the ARM64 Roblox client only after display, graphics, and input paths pass independent tests. Record startup logs, renderer, frame rate, memory, and stability. Do not infer playability from a successful EGL context.

## Safety constraints

- Never call `drmSetMaster`, perform a KMS modeset, page flip, or plane update while EmulationStation owns the display.
- Do not stop EmulationStation for routine diagnostics.
- Do not change permissions on `/dev/dri` or `/dev/mali0` as a shortcut.
- Do not replace ArkOS Mali libraries, change `mali-select`, or upgrade system glibc to satisfy a desktop-oriented package.
- Keep experiments on `r36-port` and make device changes reversible.
- Do not bundle modified Roblox clients or add executors, injectors, or anti-cheat bypasses.

## Current development branch

Device-specific work is staged on `r36-port`. The upstream-derived `main` branch remains the reference implementation.
