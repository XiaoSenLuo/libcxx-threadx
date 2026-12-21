cmake_minimum_required(VERSION 3.20)

project(libcxx-threadx
    VERSION 1.0.0
    DESCRIPTION "Eclipse ThreadX backend for libc++'s external threading API"
    LANGUAGES CXX C ASM)

# Standalone ThreadX backend for libc++'s external threading API
# (_LIBCPP_HAS_THREAD_API_EXTERNAL). Builds a static library providing:
#  - the <__external_threading> header (add this project's include/ to
#    every compile that uses libc++, see libcxx-threadx.cfg)
#  - __libcpp_* implementations on top of the Eclipse ThreadX API
#  - clock_gettime()/nanosleep() for picolibc (declared there, unimplemented)
#  - __cxa_thread_atexit() (libc++abi only builds it on linux/fuchsia)
#
# Cross compilation goes through a toolchain file, e.g.:
#   cmake -B build -G "Ninja Multi-Config" \
#     -DCMAKE_TOOLCHAIN_FILE=cmake/armv7m-none-eabi.toolchain.cmake
#     -DLIBCXX_THREADX_PORT_INC_DIR=... -DLIBCXX_THREADX_LIBCXX_INCLUDE_DIR=...
#
# Multi-config safe: per-config flags come from CMake's CONFIG-specific
# defaults; select with `cmake --build build --config Release`.
#
# The library is compiled against libc++'s headers for <__config>; point
# LIBCXX_THREADX_LIBCXX_INCLUDE_DIR at the libc++ include directory and
# LIBCXX_THREADX_CONFIG_SITE_DIR at the directory holding the generated
# __config_site (both come from the libc++ build tree).

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# ---------------------------------------------------------------------------
# Multi-config / build-type defaults
# ---------------------------------------------------------------------------

get_property(LIBCXX_THREADX_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)

if(LIBCXX_THREADX_MULTI_CONFIG)
    # Ninja Multi-Config defaults to only Debug/Release/RelWithDebInfo;
    # add any missing standard configurations without dropping user-defined
    # ones.
    set(_libcxx_threadx_all_types Debug Release RelWithDebInfo MinSizeRel)
    set(_libcxx_threadx_missing "")
    foreach(_t IN LISTS _libcxx_threadx_all_types)
        if(NOT _t IN_LIST CMAKE_CONFIGURATION_TYPES)
            list(APPEND _libcxx_threadx_missing ${_t})
        endif()
    endforeach()
    if(_libcxx_threadx_missing)
        list(APPEND CMAKE_CONFIGURATION_TYPES ${_libcxx_threadx_missing})
        set(CMAKE_CONFIGURATION_TYPES "${CMAKE_CONFIGURATION_TYPES}"
            CACHE STRING "Configurations for libcxx-threadx" FORCE)
    endif()
    unset(_libcxx_threadx_all_types)
    unset(_libcxx_threadx_missing)
elseif(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING
        "Build type (single-config generators)" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY
        STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------

set(LIBCXX_THREADX_INC_DIR "${CMAKE_CURRENT_LIST_DIR}/../threadx/common/inc"
    CACHE PATH "ThreadX common include dir")
set(LIBCXX_THREADX_PORT_INC_DIR ""
    CACHE PATH "ThreadX port include dir (tx_port.h), e.g. ports/cortex_m3/gnu/inc")
set(LIBCXX_THREADX_LIBCXX_INCLUDE_DIR ""
    CACHE PATH "libc++ include directory (for <__config>)")
set(LIBCXX_THREADX_CONFIG_SITE_DIR ""
    CACHE PATH "Directory containing the generated __config_site")
set(LIBCXX_THREADX_STACK_SIZE "4096"
    CACHE STRING "std::thread stack size in bytes")
set(LIBCXX_THREADX_PRIORITY "16"
    CACHE STRING "std::thread priority")
set(LIBCXX_THREADX_ARM_TP_FLAGS ON
    CACHE BOOL "Add -mtp=soft to this library and to consumers via INTERFACE (ARM32 ELF TLS in r9)")
option(LIBCXX_THREADX_INSTALL_HEADER_ONLY "Install only the <__external_threading> header" ON)


if(NOT LIBCXX_THREADX_INSTALL_HEADER_ONLY)
    if(NOT LIBCXX_THREADX_PORT_INC_DIR)
        message(FATAL_ERROR "LIBCXX_THREADX_PORT_INC_DIR is required (directory holding tx_port.h)")
    endif()
    if(NOT LIBCXX_THREADX_LIBCXX_INCLUDE_DIR)
        message(FATAL_ERROR "LIBCXX_THREADX_LIBCXX_INCLUDE_DIR is required")
    endif()
endif()

# ---------------------------------------------------------------------------
# Library
# ---------------------------------------------------------------------------

add_library(libcxx-threadx-header-only INTERFACE)
target_include_directories(libcxx-threadx-header-only
    INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
add_library(libcxx-threadx::header-only ALIAS libcxx-threadx-header-only)
set_target_properties(libcxx-threadx-header-only PROPERTIES EXPORT_NAME header-only)

# Keep the TLS thread-pointer ABI consistent between this library,
# libc++/libc++abi builds and application code (r9 on ARM32, picolibc
# contract). Turn LIBCXX_THREADX_ARM_TP_FLAGS off for non-ARM targets.
if(LIBCXX_THREADX_ARM_TP_FLAGS)
    target_compile_options(libcxx-threadx-header-only INTERFACE
        $<$<CXX_COMPILER_ID:Clang,GNU,AppleClang>:-mtp=soft>)
endif()

add_library(libcxx-threadx STATIC
    src/thread.cpp
    src/time.cpp
    src/cxa_thread_atexit.cpp)
add_library(libcxx-threadx::libcxx-threadx ALIAS libcxx-threadx)

if(LIBCXX_THREADX_INSTALL_HEADER_ONLY)
    set_target_properties(libcxx-threadx PROPERTIES EXCLUDE_FROM_ALL TRUE)
else()
    set_target_properties(libcxx-threadx PROPERTIES EXCLUDE_FROM_ALL FALSE)
endif()

target_link_libraries(libcxx-threadx PUBLIC libcxx-threadx-header-only)
target_include_directories(libcxx-threadx PRIVATE
    ${LIBCXX_THREADX_INC_DIR}
    ${LIBCXX_THREADX_PORT_INC_DIR}
    ${LIBCXX_THREADX_LIBCXX_INCLUDE_DIR}
    ${LIBCXX_THREADX_CONFIG_SITE_DIR})

target_compile_definitions(libcxx-threadx PRIVATE
    _LIBCXX_THREADX_STACK_SIZE=${LIBCXX_THREADX_STACK_SIZE}
    _LIBCXX_THREADX_PRIORITY=${LIBCXX_THREADX_PRIORITY})

# The hook library is freestanding support code: no EH/RTTI machinery,
# and no host C++ standard headers (-nostdinc++ keeps the compiler's own
# C++ headers out so <__config> and newlib/picolibc C headers stay in
# charge of what <cstdlib>/<stdlib.h> resolve to).
target_compile_options(libcxx-threadx PRIVATE
    $<$<CXX_COMPILER_ID:Clang,GNU,AppleClang>:-fno-exceptions -fno-rtti -nostdinc++>)

# Archive name: lib prefix + cxx-tx -> libcxx-tx.a (avoids the doubled
# liblibcxx-threadx.a). The exported target name stays
# libcxx-threadx::libcxx-threadx for consumers.
set_target_properties(libcxx-threadx PROPERTIES
    EXPORT_NAME libcxx-threadx
    OUTPUT_NAME cxx-tx)

# ---------------------------------------------------------------------------
# Installation and package export
# ---------------------------------------------------------------------------

if(LIBCXX_THREADX_INSTALL_HEADER_ONLY)
    # Nothing to install for an INTERFACE target; it only joins the export set
    # so find_package() consumers get libcxx-threadx::header-only.
    install(TARGETS libcxx-threadx-header-only
        EXPORT libcxx-threadxTargets)
else()
    install(TARGETS libcxx-threadx libcxx-threadx-header-only
        EXPORT libcxx-threadxTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
endif()
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES libcxx-threadx.cfg DESTINATION ${CMAKE_INSTALL_DATADIR}/libcxx-threadx)

set(_libcxx_threadx_package_dir ${CMAKE_INSTALL_LIBDIR}/cmake/libcxx-threadx)

configure_package_config_file(
    cmake/libcxx-threadxConfig.cmake.in
    libcxx-threadxConfig.cmake
    INSTALL_DESTINATION ${_libcxx_threadx_package_dir})
write_basic_package_version_file(
    libcxx-threadxConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)

install(EXPORT libcxx-threadxTargets
    NAMESPACE libcxx-threadx::
    DESTINATION ${_libcxx_threadx_package_dir})
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/libcxx-threadxConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/libcxx-threadxConfigVersion.cmake"
    DESTINATION ${_libcxx_threadx_package_dir})

export(EXPORT libcxx-threadxTargets
    NAMESPACE libcxx-threadx::
    FILE libcxx-threadxTargets.cmake)
export(PACKAGE libcxx-threadx)
