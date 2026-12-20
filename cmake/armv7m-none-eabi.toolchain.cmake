# Cross-compilation toolchain for the libcxx-threadx hook library on
# ARM Cortex-M (armv7m-none-eabi, newlib or picolibc C library).
#
# Usage:
#   cmake -B build -G "Ninja Multi-Config" \
#     -DCMAKE_TOOLCHAIN_FILE=cmake/armv7m-none-eabi.toolchain.cmake ...
#
# Multi-config safe: build with `cmake --build build --config Release`.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)

# Find the GNU bare-metal toolchain on PATH; override any of these in a
# cache-local file if your prefix differs.
set(CMAKE_C_COMPILER arm-none-eabi-gcc)
set(CMAKE_CXX_COMPILER arm-none-eabi-g++)
set(CMAKE_ASM_COMPILER arm-none-eabi-gcc)
set(CMAKE_AR arm-none-eabi-ar)
set(CMAKE_RANLIB arm-none-eabi-ranlib)

set(CMAKE_C_COMPILER_TARGET armv7m-none-eabi)
set(CMAKE_CXX_COMPILER_TARGET armv7m-none-eabi)
set(CMAKE_ASM_COMPILER_TARGET armv7m-none-eabi)

set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# Target and ABI flags. -mtp=soft puts the ELF TLS thread pointer in r9,
# which is the picolibc contract this library and the ThreadX port patch
# (patches/cortex_m3-gnu-tls.patch) are built around.
set(CMAKE_C_FLAGS_INIT "-mcpu=cortex-m3 -mfloat-abi=soft -mtp=soft")
set(CMAKE_CXX_FLAGS_INIT "-mcpu=cortex-m3 -mfloat-abi=soft -mtp=soft")
set(CMAKE_ASM_FLAGS_INIT "-mcpu=cortex-m3 -mfloat-abi=soft -mtp=soft")
