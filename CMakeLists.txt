cmake_minimum_required(VERSION 3.20)
project(libcxx-threadx CXX)

# Standalone ThreadX backend for libc++'s external threading API
# (_LIBCPP_HAS_THREAD_API_EXTERNAL). Builds a static library providing:
#  - the <__external_threading> header (add this project's include/ to
#    every compile that uses libc++, see libcxx-threadx.cfg)
#  - __libcpp_* implementations on top of the Eclipse ThreadX API
#  - clock_gettime()/nanosleep() for picolibc (declared there, unimplemented)
#  - __cxa_thread_atexit() (libc++abi only builds it on linux/fuchsia)
#
# The library is compiled against libc++'s headers for <__config>; point
# LIBCXX_THREADX_LIBCXX_INCLUDE_DIR at the libc++ include directory and
# LIBCXX_THREADX_CONFIG_SITE_DIR at the directory holding the generated
# __config_site (both come from the libc++ build tree).

set(LIBCXX_THREADX_TARGET_TRIPLE "armv7m-none-eabi" CACHE STRING "Target triple")
set(LIBCXX_THREADX_CPU "cortex-m3" CACHE STRING "Target CPU, e.g. cortex-m3/cortex-m4/cortex-m7")
set(LIBCXX_THREADX_INC_DIR "${CMAKE_CURRENT_LIST_DIR}/../threadx/common/inc" CACHE PATH "ThreadX common include dir")
set(LIBCXX_THREADX_PORT_INC_DIR "" CACHE PATH "ThreadX port include dir (tx_port.h), e.g. ports/cortex_m3/gnu/inc")
set(LIBCXX_THREADX_LIBCXX_INCLUDE_DIR "" CACHE PATH "libc++ include directory")
set(LIBCXX_THREADX_CONFIG_SITE_DIR "" CACHE PATH "Directory containing the generated __config_site")
set(LIBCXX_THREADX_STACK_SIZE "4096" CACHE STRING "std::thread stack size in bytes")
set(LIBCXX_THREADX_PRIORITY "16" CACHE STRING "std::thread priority")

if(NOT LIBCXX_THREADX_PORT_INC_DIR)
  message(FATAL_ERROR "LIBCXX_THREADX_PORT_INC_DIR is required (directory holding tx_port.h)")
endif()
if(NOT LIBCXX_THREADX_LIBCXX_INCLUDE_DIR)
  message(FATAL_ERROR "LIBCXX_THREADX_LIBCXX_INCLUDE_DIR is required")
endif()

add_library(libcxx-threadx STATIC
  src/thread.cpp
  src/time.cpp
  src/cxa_thread_atexit.cpp
)

target_include_directories(libcxx-threadx PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)
target_include_directories(libcxx-threadx PRIVATE
  ${LIBCXX_THREADX_INC_DIR}
  ${LIBCXX_THREADX_PORT_INC_DIR}
  ${LIBCXX_THREADX_LIBCXX_INCLUDE_DIR}
  ${LIBCXX_THREADX_CONFIG_SITE_DIR}
)

target_compile_definitions(libcxx-threadx PRIVATE
  _LIBCXX_THREADX_STACK_SIZE=${LIBCXX_THREADX_STACK_SIZE}
  _LIBCXX_THREADX_PRIORITY=${LIBCXX_THREADX_PRIORITY}
)

target_compile_options(libcxx-threadx PRIVATE
  --target=${LIBCXX_THREADX_TARGET_TRIPLE}
  -mcpu=${LIBCXX_THREADX_CPU}
  -mfloat-abi=soft
  # ARM32 ELF TLS uses r9 as the thread pointer (picolibc contract).
  -mtp=soft
  -fno-exceptions
  -fno-rtti
  -nostdinc++
)
