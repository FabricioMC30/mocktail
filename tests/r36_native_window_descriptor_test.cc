#include <gtest/gtest.h>

#include "mocktail/platform/platform_runtime.h"

namespace mocktail::platform {

TEST(R36NativeWindowDescriptorTest, AcceptsCompleteKmsDrmBorrowedHandles) {
  NativeWindowDescriptor descriptor;
  descriptor.window_system = NativeWindowSystem::kKmsDrm;
  descriptor.kmsdrm_drm_fd = 7;
  descriptor.kmsdrm_device_index = 0;
  descriptor.kmsdrm_gbm_device = reinterpret_cast<void*>(0x1);

  EXPECT_TRUE(descriptor.HasPlatformHandle());
}

TEST(R36NativeWindowDescriptorTest, RejectsIncompleteKmsDrmHandles) {
  NativeWindowDescriptor descriptor;
  descriptor.window_system = NativeWindowSystem::kKmsDrm;
  descriptor.kmsdrm_drm_fd = 7;
  EXPECT_FALSE(descriptor.HasPlatformHandle());

  descriptor.kmsdrm_gbm_device = reinterpret_cast<void*>(0x1);
  descriptor.kmsdrm_drm_fd = -1;
  EXPECT_FALSE(descriptor.HasPlatformHandle());
}

TEST(R36NativeWindowDescriptorTest, KeepsX11AndWaylandContracts) {
  NativeWindowDescriptor x11;
  x11.window_system = NativeWindowSystem::kX11;
  x11.native_display = reinterpret_cast<void*>(0x1);
  x11.native_window = 2;
  EXPECT_TRUE(x11.HasPlatformHandle());

  NativeWindowDescriptor wayland;
  wayland.window_system = NativeWindowSystem::kWayland;
  wayland.native_display = reinterpret_cast<void*>(0x1);
  wayland.native_surface = reinterpret_cast<void*>(0x2);
  EXPECT_TRUE(wayland.HasPlatformHandle());
}

TEST(R36NativeWindowDescriptorTest, RejectsUnknownAndIncompleteHandles) {
  NativeWindowDescriptor descriptor;
  EXPECT_FALSE(descriptor.HasPlatformHandle());

  descriptor.window_system = NativeWindowSystem::kKmsDrm;
  descriptor.kmsdrm_drm_fd = 0;
  EXPECT_FALSE(descriptor.HasPlatformHandle());
}

}  // namespace mocktail::platform
