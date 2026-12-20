//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// __cxa_thread_atexit for the ThreadX hook library. libc++abi only builds
// its own implementation on __linux__/__Fuchsia__; on bare-metal ThreadX
// nothing provides this ABI entry point, so this library does. Destructors
// run in reverse registration order (LIFO), matching the Itanium ABI.
//
// Execution points:
// - threads created by this library: the trampoline calls
//   __tx_cxa_run_thread_dtors() before its own TLS key destructors, so
//   thread_local variables are destroyed before libc++'s per-thread state
//   (which carries pending notify_all_at_thread_exit notifications);
// - the main/initialization thread: an atexit() handler registered on
//   first use.
//
// Limitations carried over from the libc++abi fallback implementation:
// thread_locals first initialized after exit() handlers have begun are
// not destroyed, and dso_symbol is ignored (no dlclose on bare metal).
//
//===----------------------------------------------------------------------===//

#include <__external_threading>

#include <stdlib.h>

namespace {

struct __tx_dtor_list {
  void (*__dtor_)(void*);
  void* __obj_;
  __tx_dtor_list* __next_;
};

// The linked list of thread-local destructors to run for this thread.
__thread __tx_dtor_list* __tx_dtors_ = nullptr;

bool __tx_atexit_registered_ = false;
std::__libcpp_mutex_t __tx_cxa_mutex_ = _LIBCPP_MUTEX_INITIALIZER;

} // namespace

extern "C" {

void __tx_cxa_run_thread_dtors(void) {
  while (auto* __head = __tx_dtors_) {
    __tx_dtors_ = __head->__next_;
    __head->__dtor_(__head->__obj_);
    ::free(__head);
  }
}

int __cxa_thread_atexit(void (*__dtor)(void*), void* __obj, void* /*__dso_symbol*/) throw() {
  if (!__tx_atexit_registered_) {
    if (__libcpp_mutex_lock(&__tx_cxa_mutex_) != 0)
      return -1;
    if (!__tx_atexit_registered_) {
      // Runs the (normally empty by then) list for threads that exit
      // through atexit/exit() instead of the trampoline, notably the
      // main/initialization thread.
      if (::atexit(&__tx_cxa_run_thread_dtors) != 0) {
        __libcpp_mutex_unlock(&__tx_cxa_mutex_);
        return -1;
      }
      __tx_atexit_registered_ = true;
    }
    __libcpp_mutex_unlock(&__tx_cxa_mutex_);
  }

  auto* __head = static_cast<__tx_dtor_list*>(::malloc(sizeof(__tx_dtor_list)));
  if (__head == nullptr)
    return -1;
  __head->__dtor_ = __dtor;
  __head->__obj_  = __obj;
  __head->__next_ = __tx_dtors_;
  __tx_dtors_     = __head;
  return 0;
}

} // extern "C"
