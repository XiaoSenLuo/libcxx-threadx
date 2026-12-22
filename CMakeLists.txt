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
# Dependencies are self-managed: the library only needs *headers* from
# llvm/libcxx, picolibc and ThreadX, so when the matching
# LIBCXX_THREADX_*_DIR cache variables are empty, the pinned upstream
# release archives are downloaded at configure time (into
# LIBCXX_THREADX_EXTRA_DOWNLOAD_DIR, named and hash-verified the way
# vcpkg does it, so \$ENV{VCPKG_ROOT}/downloads can be shared) and
# extracted to ${CMAKE_BINARY_DIR}/deps/. libc++ and picolibc are then
# configured with their own build systems, which generates __config_site
# and picolibc.h; the option values mirror the libc++ configure
# documented in README.md. This keeps the two builds referencing each
# other only at the header level, so a libcxx-threadx package never
# depends on a libcxx package (vcpkg refuses cycles). See
# cmake/libcxx_threadx_deps.cmake.
#
# Cross compilation goes through a toolchain file, e.g.:
#   cmake -B build -G Ninja \
#     -DCMAKE_TOOLCHAIN_FILE=cmake/armv7m-none-eabi.toolchain.cmake

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------

set(LIBCXX_THREADX_INC_DIR ""
    CACHE PATH "ThreadX common include dir (empty: self-managed download)")
set(LIBCXX_THREADX_PORT_INC_DIR ""
    CACHE PATH "ThreadX port include dir (tx_port.h) (empty: self-managed download)")
set(LIBCXX_THREADX_LIBCXX_INCLUDE_DIR ""
    CACHE PATH "libc++ include directory (for <__config>) (empty: self-managed download)")
set(LIBCXX_THREADX_CONFIG_SITE_DIR ""
    CACHE PATH "Directory containing the generated __config_site (empty: generated from the self-managed download)")
set(LIBCXX_THREADX_PICOLIBC_INCLUDE_DIR ""
    CACHE PATH "picolibc include directory (empty: self-managed download when LIBCXX_THREADX_LIBC=picolibc)")
set(LIBCXX_THREADX_STACK_SIZE "4096"
    CACHE STRING "std::thread stack size in bytes")
set(LIBCXX_THREADX_PRIORITY "16"
    CACHE STRING "std::thread priority")
set(LIBCXX_THREADX_ARM_TP_FLAGS ON
    CACHE BOOL "Add -mtp=soft to this library and to consumers via INTERFACE (ARM32 ELF TLS in r9)")
option(LIBCXX_THREADX_INSTALL_HEADER_ONLY "Install only the <__external_threading> header" ON)

# Self-managed dependency downloads. Archive file names follow vcpkg's
# "<org>-<repo>-<ref>.tar.gz" convention so LIBCXX_THREADX_EXTRA_DOWNLOAD_DIR
# can point at $ENV{VCPKG_ROOT}/downloads to share the vcpkg download cache.
set(LIBCXX_THREADX_EXTRA_DOWNLOAD_DIR "${CMAKE_BINARY_DIR}/download"
    CACHE PATH "Directory for downloaded dependency archives")
set(LIBCXX_THREADX_TX_PORT "cortex_m3/gnu"
    CACHE STRING "ThreadX port under ports/ holding tx_port.h (e.g. cortex_m4/gnu, cortex_m33/gnu)")
set(LIBCXX_THREADX_LIBC "picolibc"
    CACHE STRING "C library compiled against: picolibc or newlib (selects the libc markers in the generated __config_site)")
if(NOT "${LIBCXX_THREADX_LIBC}" MATCHES "^(picolibc|newlib)$")
    message(FATAL_ERROR "LIBCXX_THREADX_LIBC must be \"picolibc\" or \"newlib\", not \"${LIBCXX_THREADX_LIBC}\".")
endif()

set(LIBCXX_THREADX_LLVM_URL "https://github.com/llvm/llvm-project/archive/refs/tags/llvmorg-23.1.8.tar.gz")
set(LIBCXX_THREADX_LLVM_FILENAME "llvm-llvm-project-llvmorg-23.1.8.tar.gz")
set(LIBCXX_THREADX_LLVM_SHA512 "dbb24becc9cfa76588d19e4ce277989e1a13a8018a1783e9a7945c1d112d1cc00672c5dcf244fb706eec841bab2d62e994020ce8154c00374a9fea3f810a51e9")
set(LIBCXX_THREADX_PICOLIBC_URL "https://github.com/picolibc/picolibc/archive/refs/tags/1.8.12.tar.gz")
set(LIBCXX_THREADX_PICOLIBC_FILENAME "picolibc-picolibc-1.8.12.tar.gz")
set(LIBCXX_THREADX_PICOLIBC_SHA512 "b61117a57f398fd88ba24fdddd5853c824bfabf69596f04be26cdbb1002157f2f039d41d012a5cc50c524755ea33c3fe55365fc83f3d530dafd9025b815fc8db")
set(LIBCXX_THREADX_THREADX_URL "https://github.com/eclipse-threadx/threadx/archive/refs/tags/v6.5.2.202603b_rel.tar.gz")
set(LIBCXX_THREADX_THREADX_FILENAME "eclipse-threadx-ThreadX-v6.5.2.202603b_rel.tar.gz")
set(LIBCXX_THREADX_THREADX_SHA512 "e9260a0ef42e0a812613422e67b9bfe3ecb9106a6dc458f57111f45c6a79ec6191de22015c4cdf31ba19413429a5dfef80c3b385d203100ca4eef16f1e00c12f")

include("${CMAKE_CURRENT_LIST_DIR}/cmake/libcxx_threadx_deps.cmake")

# ---------------------------------------------------------------------------
# Dependency resolution (self-managed; full-library mode only)
# ---------------------------------------------------------------------------

set(_picolibc_gen_include_dir "")
if(NOT LIBCXX_THREADX_INSTALL_HEADER_ONLY)
    if(NOT LIBCXX_THREADX_LIBCXX_INCLUDE_DIR)
        libcxx_threadx_download_distfile(_llvm_archive
            URLS ${LIBCXX_THREADX_LLVM_URL}
            FILENAME ${LIBCXX_THREADX_LLVM_FILENAME}
            SHA512 ${LIBCXX_THREADX_LLVM_SHA512})
        libcxx_threadx_extract_and_patch(
            NAME llvm
            ARCHIVE "${_llvm_archive}"
            SHA512 ${LIBCXX_THREADX_LLVM_SHA512}
            OUT_SOURCE_DIR _llvm_src)
        set(LIBCXX_THREADX_LIBCXX_INCLUDE_DIR "${_llvm_src}/libcxx/include")
    endif()
    if(NOT LIBCXX_THREADX_CONFIG_SITE_DIR)
        # Generate __config_site by configuring libc++ itself, so the header
        # stays managed by libc++ across version bumps. The nested configure
        # runs its compiler checks on the cross compiler and never links
        # (STATIC_LIBRARY try compiles). Option set mirrors the libc++
        # configure documented in README.md; RUNTIMES_USE_LIBC selects the
        # C library markers (_LIBCPP_LIBC_PICOLIBC/_LIBCPP_LIBC_NEWLIB).
        string(SUBSTRING "${LIBCXX_THREADX_LLVM_SHA512}" 0 8 _llvm_hash8)
        set(_config_site_build_dir "${CMAKE_BINARY_DIR}/deps/libcxx-config-${_llvm_hash8}")
        if(NOT EXISTS "${_config_site_build_dir}/include/c++/v1/__config_site")
            message(STATUS "libcxx-threadx deps: configuring libc++ (generates __config_site)...")
            execute_process(
                COMMAND "${CMAKE_COMMAND}" -S "${_llvm_src}/runtimes" -B "${_config_site_build_dir}"
                -G "${CMAKE_GENERATOR}"
                -DCMAKE_SYSTEM_NAME=Generic
                -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY
                -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
                -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}
                -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY
                -DLLVM_ENABLE_RUNTIMES=libcxx;libcxxabi
                -DLIBCXX_CXX_ABI=none
                -DLIBCXX_INCLUDE_TESTS=OFF
                -DLIBCXX_ENABLE_THREADS=ON
                -DLIBCXX_HAS_EXTERNAL_THREAD_API=ON
                -DLIBCXX_ENABLE_MONOTONIC_CLOCK=ON
                -DLIBCXX_ENABLE_SHARED=OFF
                -DLIBCXX_SHARED_OUTPUT_NAME=c++-shared
                -DLIBCXX_ENABLE_FILESYSTEM=OFF
                -DLIBCXX_ENABLE_LOCALIZATION=OFF
                -DLIBCXX_ENABLE_RANDOM_DEVICE=OFF
                -DLIBCXX_ENABLE_UNICODE=OFF
                -DLIBCXX_ENABLE_TIME_ZONE_DATABASE=OFF
                -DLIBCXX_ENABLE_EXCEPTIONS=OFF
                -DLIBCXX_ENABLE_RTTI=OFF
                -DLIBCXXABI_BAREMETAL=ON
                -DLIBCXXABI_ENABLE_SHARED=OFF
                -DLIBCXXABI_SHARED_OUTPUT_NAME=c++abi-shared
                -DLIBCXXABI_ENABLE_THREADS=ON
                -DLIBCXXABI_HAS_EXTERNAL_THREAD_API=ON
                -DLIBCXXABI_ENABLE_EXCEPTIONS=OFF
                -DLIBCXXABI_USE_LLVM_UNWINDER=OFF
                -DLIBUNWIND_SHARED_OUTPUT_NAME=unwind-shared
                RESULT_VARIABLE _rc
                # OUTPUT_QUIET
                ERROR_VARIABLE _err
            )
            if(NOT _rc EQUAL 0 OR NOT EXISTS "${_config_site_build_dir}/include/c++/v1/__config_site")
                message(FATAL_ERROR "Configuring libc++ failed (exit ${_rc}): ${_err}")
            endif()
        endif()
        set(LIBCXX_THREADX_CONFIG_SITE_DIR "${_config_site_build_dir}/include/c++/v1")
    endif()

    if(NOT LIBCXX_THREADX_INC_DIR OR NOT LIBCXX_THREADX_PORT_INC_DIR)
        libcxx_threadx_download_distfile(_threadx_archive
            URLS ${LIBCXX_THREADX_THREADX_URL}
            FILENAME ${LIBCXX_THREADX_THREADX_FILENAME}
            SHA512 ${LIBCXX_THREADX_THREADX_SHA512})
        libcxx_threadx_extract_and_patch(
            NAME threadx
            ARCHIVE "${_threadx_archive}"
            SHA512 ${LIBCXX_THREADX_THREADX_SHA512}
            OUT_SOURCE_DIR _threadx_src)
        if(NOT LIBCXX_THREADX_INC_DIR)
            set(LIBCXX_THREADX_INC_DIR "${_threadx_src}/common/inc")
        endif()
        if(NOT LIBCXX_THREADX_PORT_INC_DIR)
            set(LIBCXX_THREADX_PORT_INC_DIR "${_threadx_src}/ports/${LIBCXX_THREADX_TX_PORT}/inc")
        endif()
    endif()
    if(NOT EXISTS "${LIBCXX_THREADX_PORT_INC_DIR}/tx_port.h")
        message(FATAL_ERROR
            "tx_port.h not found under LIBCXX_THREADX_PORT_INC_DIR (${LIBCXX_THREADX_PORT_INC_DIR}); "
            "check LIBCXX_THREADX_TX_PORT.")
    endif()

    if("${LIBCXX_THREADX_LIBC}" STREQUAL "picolibc")
        if(NOT LIBCXX_THREADX_PICOLIBC_INCLUDE_DIR)
            libcxx_threadx_download_distfile(_picolibc_archive
                URLS ${LIBCXX_THREADX_PICOLIBC_URL}
                FILENAME ${LIBCXX_THREADX_PICOLIBC_FILENAME}
                SHA512 ${LIBCXX_THREADX_PICOLIBC_SHA512})
            libcxx_threadx_extract_and_patch(
                NAME picolibc
                ARCHIVE "${_picolibc_archive}"
                SHA512 ${LIBCXX_THREADX_PICOLIBC_SHA512}
                OUT_SOURCE_DIR _picolibc_src)
            # picolibc's headers include <picolibc.h>, generated by
            # picolibc's own build system at configure time. Configure the
            # extracted tree with meson (nothing is compiled; the cross
            # file ships with picolibc) so the generated header stays
            # managed by picolibc across version bumps. Options: meson
            # defaults, with the TLS API this library is built around and
            # the thread-local errno that goes with it made explicit.
            find_program(_libcxx_threadx_MESON meson)
            if(NOT _libcxx_threadx_MESON)
                message(FATAL_ERROR
                    "meson is required to configure the downloaded picolibc (it generates picolibc.h). "
                    "Install meson, or point LIBCXX_THREADX_PICOLIBC_INCLUDE_DIR at a configured picolibc include directory.")
            endif()
            string(SUBSTRING "${LIBCXX_THREADX_PICOLIBC_SHA512}" 0 8 _picolibc_hash8)
            set(_picolibc_build_dir "${CMAKE_BINARY_DIR}/deps/picolibc-meson-${_picolibc_hash8}")
            if(NOT EXISTS "${_picolibc_build_dir}/picolibc.h")
                message(STATUS "libcxx-threadx deps: configuring picolibc (meson)...")
                execute_process(
                    COMMAND "${_libcxx_threadx_MESON}" setup "${_picolibc_build_dir}" "${_picolibc_src}"
                    --cross-file "${_picolibc_src}/scripts/cross-arm-none-eabi.txt"
                    -Dtests=false
                    -Dthread-local-storage-api=true
                    -Dnewlib-global-errno=false
                    -Dsingle-thread=false
                    RESULT_VARIABLE _rc
                    OUTPUT_QUIET
                    ERROR_VARIABLE _err)
                if(NOT _rc EQUAL 0 OR NOT EXISTS "${_picolibc_build_dir}/picolibc.h")
                    message(FATAL_ERROR "Configuring picolibc with meson failed (exit ${_rc}): ${_err}")
                endif()
            endif()
            set(LIBCXX_THREADX_PICOLIBC_INCLUDE_DIR "${_picolibc_src}/libc/include")
            set(_picolibc_gen_include_dir "${_picolibc_build_dir}")
        endif()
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
# picolibc's public headers (picotls.h etc.), including the picolibc.h that
# switches its TLS API (__THREAD_LOCAL_STORAGE) on, come from picolibc's own
# configuration — via meson in a self-managed build, via the installed tree
# when LIBCXX_THREADX_PICOLIBC_INCLUDE_DIR is given. Private: consumers bring
# their own C library setup (picolibc.specs).
if(LIBCXX_THREADX_PICOLIBC_INCLUDE_DIR)
    target_include_directories(libcxx-threadx PRIVATE
        ${LIBCXX_THREADX_PICOLIBC_INCLUDE_DIR}
        ${_picolibc_gen_include_dir})
endif()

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
