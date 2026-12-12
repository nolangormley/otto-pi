# Cross-compile for 32-bit Raspberry Pi OS (armhf, ARMv7: Pi 2 / Pi 3 in 32-bit mode).
# Used with the Docker image in scripts/xbuild/Dockerfile (Ubuntu 22.04 + armhf multiarch).
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(CMAKE_C_COMPILER arm-linux-gnueabihf-gcc-12)
set(CMAKE_CXX_COMPILER arm-linux-gnueabihf-g++-12)

# Cortex-A7 (Pi 2 v1.1) baseline; also runs on A53 (Pi 2 v1.2 / Pi 3).
set(OTTO_ARM_FLAGS "-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard")
set(CMAKE_C_FLAGS_INIT "${OTTO_ARM_FLAGS}")
set(CMAKE_CXX_FLAGS_INIT "${OTTO_ARM_FLAGS}")
# Ship libstdc++/libgcc statically so the binary doesn't depend on the Pi's GCC version.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static-libstdc++ -static-libgcc")

# Multiarch layout: armhf libs/headers live under /usr/lib/arm-linux-gnueabihf.
set(CMAKE_LIBRARY_ARCHITECTURE arm-linux-gnueabihf)
set(ENV{PKG_CONFIG_LIBDIR} "/usr/lib/arm-linux-gnueabihf/pkgconfig:/usr/share/pkgconfig")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
