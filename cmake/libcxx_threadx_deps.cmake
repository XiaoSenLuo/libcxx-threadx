# Self-managed dependency support for libcxx-threadx.
#
# The library only ever needs *headers* from its three upstream sources
# (llvm-project/libcxx, picolibc, threadx), so instead of adding CMake
# package dependencies (which would create the libcxx <-> libcxx-threadx
# cycle vcpkg refuses), the project downloads, extracts and patches the
# pinned archives itself at configure time:
#
#   libcxx_threadx_download_distfile(<out> URLS <url>... FILENAME <name> SHA512 <sha>)
#       vcpkg_download_distfile-style download using file(DOWNLOAD).
#       Files are stored under LIBCXX_THREADX_EXTRA_DOWNLOAD_DIR with
#       vcpkg's "<org>-<repo>-<ref>.tar.gz" naming, so pointing that
#       variable at $ENV{VCPKG_ROOT}/downloads shares the cache with
#       vcpkg ports fetching the same archives.
#
#   libcxx_threadx_extract_and_patch(NAME <dep> ARCHIVE <file> SHA512 <sha>
#                                   [PATCHES <patch>...]
#                                   OUT_SOURCE_DIR <out>)
#       Extracts into ${CMAKE_BINARY_DIR}/deps/<name>/ (wiped and redone
#       whenever the archive or patch set changes, tracked via a stamp
#       file) and applies patches with `git apply`.
#
#   libc++'s __config_site and picolibc's picolibc.h (the two generated
#   headers the builds need) are produced by running each project's own
#   build-system configure step (cmake / meson) on the extracted trees;
#   see CMakeLists.txt. libc++'s <__config> includes <__config_site>
#   unconditionally, so consumers building against plain source headers
#   need it on the include path.

# ---------------------------------------------------------------------------
# Download
# ---------------------------------------------------------------------------

function(libcxx_threadx_download_distfile out_var)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "FILENAME;SHA512" "URLS")

    if(NOT DEFINED arg_URLS)
        message(FATAL_ERROR "libcxx_threadx_download_distfile requires a URLS argument.")
    endif()
    if(NOT DEFINED arg_FILENAME)
        message(FATAL_ERROR "libcxx_threadx_download_distfile requires a FILENAME argument.")
    endif()
    if(NOT DEFINED arg_SHA512)
        message(FATAL_ERROR "libcxx_threadx_download_distfile requires a SHA512 argument.
If you do not know the file's SHA512, set it to \"0\" and retry.")
    endif()

    if("${arg_SHA512}" STREQUAL "0")
        string(REPEAT "0" 128 arg_SHA512)
    else()
        string(LENGTH "${arg_SHA512}" arg_SHA512_length)
        if(NOT arg_SHA512_length EQUAL 128 OR NOT arg_SHA512 MATCHES "^[a-zA-Z0-9]+$")
            message(FATAL_ERROR "Invalid SHA512: ${arg_SHA512}.
If you do not know the file's SHA512, set it to \"0\".")
        endif()
        string(TOLOWER "${arg_SHA512}" arg_SHA512)
    endif()

    set(_dl_dir "${LIBCXX_THREADX_EXTRA_DOWNLOAD_DIR}")
    get_filename_component(_subdir "${arg_FILENAME}" DIRECTORY)
    if("${_subdir}" STREQUAL "")
        file(MAKE_DIRECTORY "${_dl_dir}")
    else()
        file(MAKE_DIRECTORY "${_dl_dir}/${_subdir}")
    endif()

    set(_path "${_dl_dir}/${arg_FILENAME}")
    if(EXISTS "${_path}")
        file(SHA512 "${_path}" _hash)
        if(_hash STREQUAL arg_SHA512)
            message(STATUS "libcxx-threadx deps: using cached ${arg_FILENAME}")
            set("${out_var}" "${_path}" PARENT_SCOPE)
            return()
        endif()

        # Same collision scheme as vcpkg: the expected hash changed for an
        # existing FILENAME, retry under <name>-<hash8><ext> so both files
        # can coexist in a shared cache directory.
        get_filename_component(_we "${arg_FILENAME}" NAME_WE)
        get_filename_component(_ext "${arg_FILENAME}" EXT)
        string(SUBSTRING "${arg_SHA512}" 0 8 _hash8)
        set(arg_FILENAME "${_we}-${_hash8}${_ext}")
        if(NOT "${_subdir}" STREQUAL "")
            set(arg_FILENAME "${_subdir}/${arg_FILENAME}")
        endif()
        set(_path "${_dl_dir}/${arg_FILENAME}")
        if(EXISTS "${_path}")
            file(SHA512 "${_path}" _hash)
            if(_hash STREQUAL arg_SHA512)
                message(STATUS "libcxx-threadx deps: using cached ${arg_FILENAME}")
                set("${out_var}" "${_path}" PARENT_SCOPE)
                return()
            endif()
            message(FATAL_ERROR
                "  ${_path}: error: existing downloaded file had an unexpected hash\n"
                "  Expected: ${arg_SHA512}\n"
                "  Actual  : ${_hash}\n"
                "  Delete the file and reconfigure to redownload.")
        endif()
    endif()

    foreach(_url IN LISTS arg_URLS)
        message(STATUS "libcxx-threadx deps: downloading ${arg_FILENAME}...")
        file(DOWNLOAD "${_url}" "${_path}"
            STATUS _status
            SHOW_PROGRESS
            TLS_VERIFY ON
            EXPECTED_HASH SHA512=${arg_SHA512})
        if(_status EQUAL 0)
            set("${out_var}" "${_path}" PARENT_SCOPE)
            return()
        endif()
        file(REMOVE "${_path}")
    endforeach()

    message(FATAL_ERROR
        "Downloading '${arg_FILENAME}' failed: ${_status}\n"
        "URLs: ${arg_URLS}\n"
        "Check the network or set LIBCXX_THREADX_EXTRA_DOWNLOAD_DIR to a\n"
        "directory that already holds the file (e.g. \$ENV{VCPKG_ROOT}/downloads).")
endfunction()

# ---------------------------------------------------------------------------
# Extract and patch
# ---------------------------------------------------------------------------

function(libcxx_threadx_extract_and_patch)
    cmake_parse_arguments(PARSE_ARGV 0 arg "" "NAME;ARCHIVE;SHA512;OUT_SOURCE_DIR" "PATCHES")

    if(NOT DEFINED arg_NAME OR NOT DEFINED arg_ARCHIVE OR NOT DEFINED arg_SHA512)
        message(FATAL_ERROR "libcxx_threadx_extract_and_patch requires NAME, ARCHIVE and SHA512.")
    endif()

    set(_root "${CMAKE_BINARY_DIR}/deps/${arg_NAME}")
    set(_stamp "${_root}/.stamp")
    set(_stamp_expected "${arg_SHA512}")
    foreach(_patch IN LISTS arg_PATCHES)
        file(SHA512 "${_patch}" _patch_hash)
        string(APPEND _stamp_expected "\n${_patch_hash}")
    endforeach()

    function(_libcxx_threadx_source_dir root out_var)
        file(GLOB _entries "${root}/*")
        # .stamp must not count as the (single) top-level entry; glob rules
        # around dot files vary, so filter it explicitly.
        list(FILTER _entries EXCLUDE REGEX "/[^/]*\\.stamp$")
        list(LENGTH _entries _n)
        if(_n EQUAL 1 AND IS_DIRECTORY "${_entries}")
            set("${out_var}" "${_entries}" PARENT_SCOPE)
        else()
            set("${out_var}" "${root}" PARENT_SCOPE)
        endif()
    endfunction()

    set(_hit FALSE)
    set(_src "")
    if(EXISTS "${_stamp}")
        file(READ "${_stamp}" _stamp_old)
        if(_stamp_old STREQUAL _stamp_expected)
            set(_hit TRUE)
            _libcxx_threadx_source_dir("${_root}" _src)
        endif()
    endif()

    if(NOT _hit)
        file(REMOVE_RECURSE "${_root}")
        file(MAKE_DIRECTORY "${_root}")
        message(STATUS "libcxx-threadx deps: extracting ${arg_NAME}...")
        file(ARCHIVE_EXTRACT INPUT "${arg_ARCHIVE}" DESTINATION "${_root}")

        _libcxx_threadx_source_dir("${_root}" _src)

        if(arg_PATCHES)
            if(NOT GIT_EXECUTABLE)
                find_package(Git QUIET REQUIRED)
            endif()
            foreach(_patch IN LISTS arg_PATCHES)
                get_filename_component(_patch_name "${_patch}" NAME)
                message(STATUS "libcxx-threadx deps: applying ${_patch_name} to ${arg_NAME}")
                # --ignore-whitespace: patch files can be checked out with
                # CRLF (core.autocrlf) while the extracted sources are LF.
                execute_process(
                    COMMAND "${GIT_EXECUTABLE}" apply -p1 --ignore-whitespace --whitespace=nowarn "${_patch}"
                    WORKING_DIRECTORY "${_src}"
                    RESULT_VARIABLE _rc
                    OUTPUT_QUIET
                    ERROR_VARIABLE _err)
                if(NOT _rc EQUAL 0)
                    message(FATAL_ERROR
                        "Applying ${_patch} to ${arg_NAME} failed (git apply, exit ${_rc}): ${_err}")
                endif()
            endforeach()
        endif()

        file(WRITE "${_stamp}" "${_stamp_expected}")
    endif()

    set("${arg_OUT_SOURCE_DIR}" "${_src}" PARENT_SCOPE)
endfunction()
