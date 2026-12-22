# Cross-compilation toolchain for ArkOS4Clone on the R36 Ultra.
# Usage: R36_SYSROOT=/absolute/path/to/sysroot cmake ... -DCMAKE_TOOLCHAIN_FILE=...

if(NOT DEFINED CMAKE_SYSROOT)
  if(DEFINED ENV{R36_SYSROOT} AND NOT "$ENV{R36_SYSROOT}" STREQUAL "")
    set(CMAKE_SYSROOT "$ENV{R36_SYSROOT}" CACHE PATH "R36 ARM64 sysroot")
  else()
    message(FATAL_ERROR "Set R36_SYSROOT or pass -DCMAKE_SYSROOT=/path/to/sysroot")
  endif()
endif()

if(NOT IS_DIRECTORY "${CMAKE_SYSROOT}")
  message(FATAL_ERROR "R36 sysroot does not exist: ${CMAKE_SYSROOT}")
endif()

if(NOT DEFINED CMAKE_C_COMPILER)
  if(DEFINED ENV{R36_CC} AND NOT "$ENV{R36_CC}" STREQUAL "")
    set(CMAKE_C_COMPILER "$ENV{R36_CC}" CACHE FILEPATH "AArch64 C compiler")
  else()
    set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc CACHE FILEPATH "AArch64 C compiler")
  endif()
endif()

if(NOT DEFINED CMAKE_CXX_COMPILER)
  if(DEFINED ENV{R36_CXX} AND NOT "$ENV{R36_CXX}" STREQUAL "")
    set(CMAKE_CXX_COMPILER "$ENV{R36_CXX}" CACHE FILEPATH "AArch64 C++ compiler")
  else()
    set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++ CACHE FILEPATH "AArch64 C++ compiler")
  endif()
endif()

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_FIND_ROOT_PATH "${CMAKE_SYSROOT}")
set(CMAKE_SYSROOT_LINK "${CMAKE_SYSROOT}")
set(CMAKE_LIBRARY_ARCHITECTURE aarch64-linux-gnu CACHE STRING "Target multiarch tuple")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Keep pkg-config lookups inside the target sysroot.
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${CMAKE_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR}
  "${CMAKE_SYSROOT}/usr/lib/aarch64-linux-gnu/pkgconfig:${CMAKE_SYSROOT}/lib/aarch64-linux-gnu/pkgconfig:${CMAKE_SYSROOT}/usr/lib/pkgconfig:${CMAKE_SYSROOT}/usr/share/pkgconfig"
)
unset(ENV{PKG_CONFIG_PATH})

set(ENV{PKG_CONFIG_ALLOW_CROSS} "1")
