//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

// CLOCK_MONOTONIC visibility differs between C libraries (picolibc keys
// it off POSIX.1-2001 visibility, newlib off _POSIX_MONOTONIC_CLOCK);
// toolchains that do not set these globally get them from here. Must
// precede all includes because <__external_threading> pulls in <ctime>.
#ifndef _POSIX_C_SOURCE
#  define _POSIX_C_SOURCE 200809L
#endif
#ifndef _POSIX_MONOTONIC_CLOCK
#  define _POSIX_MONOTONIC_CLOCK 200809L
#endif

#include <__external_threading>

#include <time.h>
#include <errno.h>

_LIBCPP_BEGIN_NAMESPACE_STD

namespace {

__libcpp_mutex_t __tx_realtime_mutex_ = _LIBCPP_MUTEX_INITIALIZER;
unsigned long long __tx_realtime_offset_ns_ = 0;

inline unsigned long long __tx_monotonic_ns_() {
  // The tick counter is ULONG; with a 32-bit tick this multiplication
  // cannot overflow unsigned long long for any tick rate.
  return static_cast<unsigned long long>(tx_time_get()) * 1000000000ULL / TX_TIMER_TICKS_PER_SECOND;
}

} // namespace

// The resolution of both clocks is the ThreadX tick period; sub-tick
// precision is not available. Increase TX_TIMER_TICKS_PER_SECOND for
// finer resolution.

_LIBCPP_EXPORTED_FROM_ABI unsigned long long __libcpp_threadx_monotonic_ns() { return __tx_monotonic_ns_(); }

_LIBCPP_EXPORTED_FROM_ABI unsigned long long __libcpp_threadx_realtime_ns() {
  if (__libcpp_mutex_lock(&__tx_realtime_mutex_) != 0)
    return __tx_monotonic_ns_();
  unsigned long long __ns = __tx_realtime_offset_ns_ + __tx_monotonic_ns_();
  __libcpp_mutex_unlock(&__tx_realtime_mutex_);
  return __ns;
}

_LIBCPP_EXPORTED_FROM_ABI void __libcpp_threadx_set_realtime_ns(unsigned long long __ns) {
  if (__libcpp_mutex_lock(&__tx_realtime_mutex_) != 0)
    return;
  __tx_realtime_offset_ns_ = __ns - __tx_monotonic_ns_();
  __libcpp_mutex_unlock(&__tx_realtime_mutex_);
}

_LIBCPP_END_NAMESPACE_STD

// C standard timing functions. picolibc declares clock_gettime() and
// timespec_get() but leaves the implementation to the board; providing
// them here backs both the C API and libc++'s <chrono> (which uses the
// clock_gettime path since picolibc defines _POSIX_TIMERS=1).

extern "C" int clock_gettime(clockid_t __clock, struct timespec* __tp) {
  if (__tp == nullptr)
    return EFAULT;
  unsigned long long __ns;
  switch (__clock) {
  case CLOCK_REALTIME:
    __ns = std::__libcpp_threadx_realtime_ns();
    break;
  case CLOCK_MONOTONIC:
    __ns = std::__libcpp_threadx_monotonic_ns();
    break;
  default:
    return EINVAL;
  }
  __tp->tv_sec  = static_cast<time_t>(__ns / 1000000000ULL);
  __tp->tv_nsec = static_cast<long>(__ns % 1000000000ULL);
  return 0;
}

extern "C" int nanosleep(const struct timespec* __req, struct timespec* /*__rem*/) {
  if (__req == nullptr || __req->tv_sec < 0 || __req->tv_nsec < 0 || __req->tv_nsec >= 1000000000L)
    return EINVAL;
  unsigned long long __ns =
      static_cast<unsigned long long>(__req->tv_sec) * 1000000000ULL + static_cast<unsigned long long>(__req->tv_nsec);
  if (__ns == 0)
    return 0;
  // Round up to whole ticks; the remainder is not trackable (no timer
  // continuation on early wake), which nanosleep's __rem cannot express
  // at sub-tick resolution anyway.
  unsigned long long __ticks = (__ns + std::__libcpp_threadx_tick_ns() - 1) / std::__libcpp_threadx_tick_ns();
  tx_thread_sleep(static_cast<ULONG>(__ticks));
  return 0;
}
