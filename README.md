# libcxx-threadx

Native Eclipse ThreadX backend for libc++'s threading API, delivered
through the **upstream** `LIBCXX_HAS_EXTERNAL_THREAD_API` integration
point — no llvm-project patches are required or maintained. This is not
a POSIX compatibility layer: only libc++'s internal `__libcpp_*`
interfaces are implemented.

Baseline: LLVM `llvmorg-23.1.8`, ThreadX 6.5.2, picolibc 1.8.12
(ARM Cortex-M; `-mtp=soft`, thread pointer in r9). This project
self-manages these sources — see *Self-managed dependencies* below.

## What the library provides

- `include/__external_threading` — the header libc++'s
  `<__thread/support/external.h>` includes; supplies the internal
  threading API (mutex/condvar/once/thread/TLS key types and inline
  functions).
- `src/thread.cpp` — `std::thread` lifecycle and the internal TLS key
  API (`__libcpp_tls_*`).
- `src/time.cpp` — ThreadX-tick clocks shared by `<chrono>` and condvar
  timed waits, plus the C `clock_gettime()`/`nanosleep()` that picolibc
  declares (time.h) but does not implement on bare metal; libc++'s
  `<chrono>` uses these via the clock_gettime path
  (picolibc defines `_POSIX_TIMERS=1`).
- `src/cxa_thread_atexit.cpp` — `__cxa_thread_atexit` (libc++abi only
  builds its own on `__linux__`/`__Fuchsia__`; on bare metal nothing
  else provides it). Thread-local destructors run before libc++'s
  per-thread state is torn down, matching glibc's ordering so
  `notify_all_at_thread_exit` notifications fire after thread_local
  destructors.
- `patches/cortex_m3-gnu-tls.patch` — ThreadX 6.5.2 Cortex-M GNU ports
  initialize a fresh thread's r9 (thread pointer) to zero, which faults
  on the first TLS access (e.g. `errno`) in any thread not started via
  this library. The patch installs `_tx_libcpp_default_tp` (provided by
  this library, initialized to the main thread's thread pointer) into
  the initial frame. Apply manually to every Cortex-M GNU port in use;
  the self-managed download does not patch the ThreadX tree.

## Building

The two builds reference each other only at the header level, so the
apparent dependency cycle is broken by installing headers first:

- libc++ compiled with `LIBCXX_HAS_EXTERNAL_THREAD_API=ON` needs this
  project's `include/__external_threading` — declarations only, never
  `libcxx-tx.a`;
- this library compiles against libc++'s headers (`<__config>`,
  `<chrono>`, the generated `__config_site`) — never `libc++.a`;
- `include/` is static and checked in, so it exists before anything is
  built.

**Stage 1 — install the headers only** (nothing is compiled; no ThreadX
or libc++ paths are required, host tools suffice):

```sh
cmake -S . -B build-hdr -G Ninja -DLIBCXX_THREADX_INSTALL_HEADER_ONLY=ON
cmake --install build-hdr --prefix <hdr-prefix>
```

**Stage 2 — build libc++/libc++abi** with the option set below, adding
`<__external_threading>`'s own includes to their compile flags:
`-isystem <hdr-prefix>/include` (pointing at this source tree's
`include/` works too — the header is identical) plus ThreadX's
`-isystem <threadx>/common/inc` and `-isystem <port-inc-dir>`, since
`<__external_threading>` itself includes `<tx_api.h>`. The exported
package also provides `libcxx-threadx::header-only` (include path +
`-mtp=soft`).

**Stage 3 — build this library** against the libc++ build tree from
stage 2. Cross compilation goes through the provided toolchain file;
the dependency headers are self-managed (see below), so the only
required flags are:

```sh
cmake -S . -B build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/armv7m-none-eabi.toolchain.cmake \
  -DLIBCXX_THREADX_INSTALL_HEADER_ONLY=OFF

cmake --build build
cmake --install build --prefix <prefix>
```

## Self-managed dependencies

The library only ever needs *headers* from llvm/libcxx, picolibc and
ThreadX, and it fetches and configures them itself at configure time —
which is also what breaks the apparent libc++ ↔ libcxx-threadx package
cycle (vcpkg refuses dependency cycles). When the matching
`LIBCXX_THREADX_*_DIR` cache variable is empty:

1. the pinned upstream release archive is downloaded into
   `LIBCXX_THREADX_EXTRA_DOWNLOAD_DIR` (default `<build>/download`;
   set it to `$ENV{VCPKG_ROOT}/downloads` to share vcpkg's download
   cache — archive names follow vcpkg's `<org>-<repo>-<ref>` scheme and
   are SHA512-verified, matching hash → cache hit, no download);
2. extracted under `<build>/deps/<name>/` (re-extracted automatically
   if the archive hash changes, tracked via a stamp file);
3. configured with the project's own build system, so the two generated
   headers stay upstream-managed across version bumps:
   - **libc++**: a standalone CMake configure of the extracted
     `libcxx/` tree (compiler checks run on the cross compiler, nothing
     is linked) generates `__config_site` with the option set from the
     block below; `LIBCXX_THREADX_LIBC` (`picolibc`|`newlib`) selects
     the C library markers via `RUNTIMES_USE_LIBC`;
   - **picolibc**: `meson setup` with picolibc's own
     `scripts/cross-arm-none-eabi.txt` cross file generates
     `picolibc.h` (meson defaults, plus explicit
     `thread-local-storage-api=true` and `newlib-global-errno=false`,
     which this library's std::thread/TLS support is built around);
   - **ThreadX**: headers only, no configuration.

Stage 1 (header-only install) performs no downloads. Requirements in
full-library mode: `meson`, `git` and `ninja` on PATH. Existing trees
take precedence: pass `LIBCXX_THREADX_LIBCXX_INCLUDE_DIR`,
`LIBCXX_THREADX_CONFIG_SITE_DIR`, `LIBCXX_THREADX_INC_DIR`,
`LIBCXX_THREADX_PORT_INC_DIR` (with `LIBCXX_THREADX_TX_PORT`, default
`cortex_m3/gnu`) or `LIBCXX_THREADX_PICOLIBC_INCLUDE_DIR` to skip the
corresponding fetch.

Configurations: `Debug`, `Release`, `RelWithDebInfo`, `MinSizeRel` (the
project adds any of these missing from the generator's default list).
Consuming projects can use the exported package:

```cmake
find_package(libcxx-threadx 1.0 REQUIRED)
target_link_libraries(myapp PRIVATE libcxx-threadx::libcxx-threadx)
# propagates: include/ on the include path and -mtp=soft on the compile
# flags, so the TLS thread-pointer ABI stays consistent everywhere.
# libcxx-threadx::header-only provides just the interface (no library),
# for builds that only need the declarations (e.g. the libc++ build).
```

Consuming compiles that use libc++ headers must also make `include/`
visible — `clang --config=libcxx-threadx.cfg` from this directory does
that standalone. Omitting it fails loudly (`'__external_threading' file
not found`), which is intentional.

Configure libc++/libc++abi with (all upstream options, no patches):

```
LIBCXX_ENABLE_THREADS=ON            LIBCXXABI_ENABLE_THREADS=ON
LIBCXX_HAS_EXTERNAL_THREAD_API=ON   LIBCXXABI_HAS_EXTERNAL_THREAD_API=ON
LIBCXX_ENABLE_SHARED=OFF            LIBCXX_ENABLE_LOCALIZATION=OFF
LIBCXX_ENABLE_RANDOM_DEVICE=OFF     LIBCXX_ENABLE_FILESYSTEM=OFF
LIBCXX_ENABLE_TIME_ZONE_DATABASE=OFF
LIBCXX_ENABLE_WIDE_CHARACTERS=OFF   LIBCXX_ENABLE_UNICODE=OFF
LIBCXX_ENABLE_MONOTONIC_CLOCK=ON
```

plus `-isystem <hdr-prefix>/include` and the ThreadX include dirs on
their compile flags (see stage 2); final link order: `libc++.a
libc++abi.a libcxx-tx.a ThreadX picolibc`. The self-managed flow
generates `__config_site` with exactly this option set (see above), so
consumers building against its headers match the libc++ you configure
here.

## Threading model notes

- `std::thread` allocates a control block, stack, and a picolibc TLS
  block (`_tls_size()`/`_init_tls()`), installs the TLS block with
  `_set_tls()` in the trampoline, and posts a completion semaphore
  before ThreadX's shell entry completes the thread. `join()` waits on
  the semaphore, waits for `TX_COMPLETED`, then `tx_thread_delete`s and
  frees.
- ThreadX mutexes are recursive and, with `TX_INHERIT`, provide
  priority inheritance; relocking a std::mutex owned by the same thread
  is accepted (undefined behavior in C++, permitted here).
- `std::condition_variable` is a counting `TX_SEMAPHORE` plus an atomic
  waiter count; surplus tokens can only cause spurious wakeups.
- Both `std::chrono` clocks and condition-variable timed waits share
  one time source: the ThreadX tick counter. Resolution is one tick
  (1/TX_TIMER_TICKS_PER_SECOND s); increase the tick rate for finer
  resolution. `system_clock` starts at kernel boot; call
  `std::__libcpp_threadx_set_realtime_ns()` (or use the provided
  `clock_gettime`) once an RTC is available.

## TLS memory model

The compiler's ELF TLS (picolibc local-exec) places every TLS variable
of the whole final image into one template block; each `std::thread`
copies `__tls_size` bytes. The runtime's own TLS usage (errno, libc++'s
per-thread state pointer, libc++abi's destructor list) is small
(tens of bytes per thread), but a large application `thread_local`
object is paid by *every* thread. Check `__tls_size` in the map file
(or `nm`), and keep large per-thread buffers out of `thread_local` —
use per-thread pools or this library's `std::__libcpp_tls_*` key API
instead. Kernel threads and threads created directly with
`tx_thread_create()` share the main thread's block and cost nothing.
Emulated TLS (`-femulated-tls`) would trade this for per-access locking
and latency and is deliberately not pursued.

## Known limitations

- Kernel threads (timer thread) and foreign threads share the main
  thread's TLS block (errno is common). Use `std::thread` for isolated
  TLS; do not construct thread_local objects with destructors in timer
  callbacks.
- `detach()` intentionally leaks the thread's stack, control block and
  TLS block when the thread exits; ThreadX has no exit hook from which
  they could be safely reclaimed. Prefer `join()`.
- `hardware_concurrency()` returns 0 (no `_SC_NPROCESSORS_ONLN` in
  picolibc); the compile-time warning in libc++ is expected.
- ThreadX's create APIs are function-like macros under error-checking
  builds; the backend's lazy-init therefore takes create callables, not
  function pointers.
