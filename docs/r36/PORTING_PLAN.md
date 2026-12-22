# R36 Ultra porting plan

This document tracks the device-specific work for running the Android ARM64
Roblox client through Mocktail on the R36 Ultra. The target is an experimental
handheld configuration, not a supported upstream platform yet.

## Target snapshot

The following values were collected from the actual handheld:

| Item | Observed value |
| --- | --- |
| Device | R36 Ultra |
| SoC | Rockchip RK3326 |
| Userspace architecture | AArch64 |
| Operating system | ArkOS4Clone, Ubuntu 19.10 userspace |
| Kernel | Linux 5.10.252-arkos4clone |
| RAM | About 968 MiB reported |
| GPU | ARM Mali-G31, Bifrost |
| Mali DDK | g29p1-12eac0 |
| Display | DSI-1, 720 × 720 |
| Graphics devices | `/dev/dri/card0`, `/dev/dri/renderD128`, `/dev/mali0` |

These are diagnostic observations, not build-time assumptions. Re-run the
preflight script if the OS image, kernel, or graphics stack changes.

## Verified so far

- The Mali kernel driver is bound to the Rockchip GPU device.
- The matching Mali userspace library loads successfully.
- GBM can create a device using `/dev/dri/renderD128`.
- EGL initializes through the GBM platform.
- An OpenGL ES 3 context was created successfully.
- The context reports `GL_RENDERER = Mali-G31` and OpenGL ES 3.2.
- The test rendered off-screen to a pbuffer and returned `GL_ERROR = 0x0`.
- These tests did not take DRM master or change the active display.
- EmulationStation has previously been observed holding DRM master on
  `/dev/dri/card0`.

## Not verified yet

- Vulkan loader and Mali Vulkan ICD functionality.
- SDL3 availability and its compiled-in video backends on ArkOS.
- SDL3 KMSDRM window creation on this kernel/device.
- A safe, exclusive display handoff from EmulationStation.
- Mocktail startup on the R36 Ultra.
- Android ARM64 Roblox client startup, login, or gameplay.
- Frame rate, input latency, audio, thermal behavior, or sustained stability.

An installed `libvulkan.so.1` alone is not proof of a working Vulkan driver.

## Work stages

### 1. Reproducible target diagnostics

Run `bash scripts/r36_preflight.sh` on the handheld and retain the output
with the porting notes. The script is read-only: it does not install packages,
change permissions, stop EmulationStation, open DRM devices, or modify display
state.

### 2. Establish the SDL3 display path

Determine whether the SDL3 build used by Mocktail includes KMSDRM support and
whether the ArkOS kernel exposes the interfaces SDL requires. The current
Mocktail platform adapter extracts X11 and Wayland native handles only. A
KMSDRM path therefore needs an explicit design; it must not pretend that a
KMSDRM window is an X11 or Wayland surface.

### 3. Select a graphics path based on evidence

The confirmed starting point is system EGL/OpenGL ES 3.2 through GBM. Vulkan
must be tested independently before enabling the Vulkan/ANGLE path. Keep
backend selection fail-closed: do not silently fall back to software rendering
or claim hardware acceleration unless the real device was validated.

### 4. Add device-specific runtime configuration

Introduce an opt-in R36 profile only after checking how the existing device
profile and graphics configuration are consumed by the Android guest. Do not
change the default profile or impersonate an unrelated device as a workaround.

### 5. Validate input, audio, and resources

Check SDL gamepad mapping, the handheld controls, memory headroom, audio
availability, and CPU/GPU load. The target has approximately 1 GiB RAM, so
measure actual peak resident memory before deciding whether texture or cache
limits are necessary.

### 6. Run the client and measure performance

Only after the display, graphics, and input paths pass independent tests should
the ARM64 Roblox client be started. Record startup logs, renderer, frame rate,
memory use, and stability. Do not infer playability from a successful EGL
context alone.

## Safety constraints

- Never call `drmSetMaster`, perform a KMS modeset, page flip, or plane update
  while EmulationStation owns the display.
- Do not stop EmulationStation as part of routine diagnostics.
- Do not change permissions on `/dev/dri` or `/dev/mali0` as a shortcut.
- Do not replace ArkOS Mali libraries, change `mali-select`, or upgrade the
  system glibc to satisfy a desktop-oriented package.
- Keep experiments on a separate development branch and make device changes
  reversible.
- Do not bundle modified Roblox clients or add executors, injectors, or
  anti-cheat bypasses.

## Current development branch

Device-specific work is being staged on `r36-port`. The upstream
`main` branch remains the reference implementation.
