# libcxx-threadx

Native Eclipse ThreadX backend for libc++'s threading API, delivered
through the **upstream** `LIBCXX_HAS_EXTERNAL_THREAD_API` integration
point — no llvm-project patches are required or maintained. This is not
a POSIX compatibility layer: only libc++'s internal `__libcpp_*`
interfaces are implemented.

Baseline: LLVM `llvmorg-23.1.8`, ThreadX 6.5.2, picolibc 1.8.12
(ARM Cortex-M; `-mtp=soft`, thread pointer in r9).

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
  the initial frame. Apply to every Cortex-M GNU port in use.

## Building

Standard CMake multi-config project. Cross compilation goes through the
provided toolchain file:

```sh
cmake -S . -B build -G "Ninja Multi-Config" \
  -DCMAKE_TOOLCHAIN_FILE=cmake/armv7m-none-eabi.toolchain.cmake \
  -DLIBCXX_THREADX_PORT_INC_DIR=<threadx>/ports/cortex_m3/gnu/inc \
  -DLIBCXX_THREADX_LIBCXX_INCLUDE_DIR=<libcxx-headers> \
  -DLIBCXX_THREADX_CONFIG_SITE_DIR=<dir-with-generated-__config_site>

cmake --build build --config Release        # also: Debug, RelWithDebInfo, MinSizeRel
cmake --install build --config Release --prefix <prefix>
```

Configurations: `Debug`, `Release`, `RelWithDebInfo`, `MinSizeRel` (the
project adds any of these missing from the generator's default list).
Consuming projects can use the exported package:

```cmake
find_package(libcxx-threadx 1.0 REQUIRED)
target_link_libraries(myapp PRIVATE libcxx-threadx::libcxx-threadx)
# propagates: include/ on the include path and -mtp=soft on the compile
# flags, so the TLS thread-pointer ABI stays consistent everywhere.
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

and add this project's `include/` to their compile flags; final link
order: `libc++.a libc++abi.a libcxx-threadx.a ThreadX picolibc`.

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
