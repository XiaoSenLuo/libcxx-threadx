//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include <__external_threading>

#include <stdint.h>
#include <stdlib.h>

#if defined(__THREAD_LOCAL_STORAGE)
#  include <picotls.h>
#endif

#ifndef _LIBCXX_THREADX_STACK_SIZE
#  define _LIBCXX_THREADX_STACK_SIZE 4096
#endif

#ifndef _LIBCXX_THREADX_PRIORITY
#  define _LIBCXX_THREADX_PRIORITY 16
#endif

// Runs thread-local destructors registered via __cxa_thread_atexit()
// (see src/cxa_thread_atexit.cpp). The trampoline runs it before the
// internal TLS key destructors so that thread_local variables are
// destroyed before any pending notify_all_at_thread_exit notifications
// fire, matching the order glibc provides.
extern "C" void __tx_cxa_run_thread_dtors(void);

// Default value for the thread pointer installed into a thread's initial
// stack frame by the ThreadX port patch (tx_thread_stack_build.S, initial
// r9 with -mtp=soft). Threads that run without a picolibc TLS block of
// their own (ThreadX kernel threads and threads not created by std::thread)
// therefore share the main thread's TLS block. Initialized from the
// current thread pointer, which crt0 set to __tls_base before main.
extern "C" {
_LIBCPP_EXPORTED_FROM_ABI void* _tx_libcpp_default_tp = nullptr;
}

#if defined(__THREAD_LOCAL_STORAGE) && defined(__arm__)
extern "C" void* __aeabi_read_tp(void);
namespace {
struct __tx_default_tp_init {
  __tx_default_tp_init() { _tx_libcpp_default_tp = __aeabi_read_tp(); }
};
__tx_default_tp_init __tx_default_tp_init_instance_;
} // namespace
#endif

namespace {

constexpr int __tx_max_tls_keys = 64;

struct __tx_tls_key_entry {
  void (*__dtor_)(void*);
  bool __used_;
};

struct __tx_thread_block {
  TX_THREAD __tcb_;
  TX_SEMAPHORE __done_;
  void* __stack_;
  void* __tls_block_;
  void* (*__entry_)(void*);
  void* __arg_;
  bool __detached_;
  void* __tls_values_[__tx_max_tls_keys];
};

__tx_tls_key_entry __tx_tls_keys_[__tx_max_tls_keys] = {};
std::__libcpp_mutex_t __tx_tls_keys_mutex_ = _LIBCPP_MUTEX_INITIALIZER;
void* __tx_tls_values_main_[__tx_max_tls_keys] = {};

// Per-thread pointer to the key-value slots. Threads created by
// __libcpp_thread_create point it at their control block; threads
// running before the kernel starts (and threads not created by libc++)
// fall back to the shared main storage.
__thread void** __tx_tls_values_current_ = nullptr;

inline void** __tx_current_tls_values() {
  return __tx_tls_values_current_ != nullptr ? __tx_tls_values_current_ : __tx_tls_values_main_;
}

VOID __tx_thread_trampoline(ULONG __arg) {
  auto* __b = reinterpret_cast<__tx_thread_block*>(static_cast<uintptr_t>(__arg));
#if defined(__THREAD_LOCAL_STORAGE)
  if (__b->__tls_block_ != nullptr)
    _set_tls(__b->__tls_block_);
#endif
  __tx_tls_values_current_ = __b->__tls_values_;
  __b->__entry_(__b->__arg_);
  __tx_cxa_run_thread_dtors();
  for (int __i = 0; __i < __tx_max_tls_keys; ++__i) {
    void* __v = __b->__tls_values_[__i];
    if (__v != nullptr && __tx_tls_keys_[__i].__dtor_ != nullptr) {
      __b->__tls_values_[__i] = nullptr;
      __tx_tls_keys_[__i].__dtor_(__v);
    }
  }
  tx_semaphore_put(&__b->__done_);
}

} // namespace

_LIBCPP_BEGIN_NAMESPACE_STD

int __libcpp_thread_create(__libcpp_thread_t* __t, void* (*__func)(void*), void* __arg) {
  auto* __b = static_cast<__tx_thread_block*>(::malloc(sizeof(__tx_thread_block)));
  if (__b == nullptr)
    return EAGAIN;
  void* __stack = ::malloc(_LIBCXX_THREADX_STACK_SIZE);
  if (__stack == nullptr) {
    ::free(__b);
    return EAGAIN;
  }
  __b->__entry_ = __func;
  __b->__arg_   = __arg;
  __b->__stack_ = __stack;
  __b->__detached_ = false;
  for (int __i = 0; __i < __tx_max_tls_keys; ++__i)
    __b->__tls_values_[__i] = nullptr;
#if defined(__THREAD_LOCAL_STORAGE)
  __b->__tls_block_ = ::malloc(_tls_size());
  if (__b->__tls_block_ == nullptr) {
    ::free(__stack);
    ::free(__b);
    return EAGAIN;
  }
  _init_tls(__b->__tls_block_);
#else
  __b->__tls_block_ = nullptr;
#endif
  UINT __status = tx_semaphore_create(&__b->__done_, const_cast<CHAR*>("libcxx_thread_done"), 0);
  if (__status != TX_SUCCESS) {
#if defined(__THREAD_LOCAL_STORAGE)
    ::free(__b->__tls_block_);
#endif
    ::free(__stack);
    ::free(__b);
    return EAGAIN;
  }
  __status      = tx_thread_create(
      &__b->__tcb_,
      const_cast<CHAR*>("std::thread"),
      __tx_thread_trampoline,
      static_cast<ULONG>(reinterpret_cast<uintptr_t>(__b)),
      static_cast<VOID*>(__stack),
      _LIBCXX_THREADX_STACK_SIZE,
      _LIBCXX_THREADX_PRIORITY,
      _LIBCXX_THREADX_PRIORITY,
      TX_NO_TIME_SLICE,
      TX_DONT_START);
  if (__status != TX_SUCCESS) {
    tx_semaphore_delete(&__b->__done_);
#if defined(__THREAD_LOCAL_STORAGE)
    ::free(__b->__tls_block_);
#endif
    ::free(__stack);
    ::free(__b);
    return EAGAIN;
  }
  __status = tx_thread_resume(&__b->__tcb_);
  if (__status != TX_SUCCESS) {
    // The thread exists but could not be started; leave its resources
    // in place (they can no longer be reclaimed) and report failure.
    return EAGAIN;
  }
  __t->__impl_ = __b;
  return 0;
}

__libcpp_thread_id __libcpp_thread_get_id(const __libcpp_thread_t* __t) {
  auto* __b = static_cast<__tx_thread_block*>(__t->__impl_);
  return __b != nullptr ? &__b->__tcb_ : nullptr;
}

int __libcpp_thread_join(__libcpp_thread_t* __t) {
  auto* __b = static_cast<__tx_thread_block*>(__t->__impl_);
  if (__b == nullptr)
    return EINVAL;
  if (tx_semaphore_get(&__b->__done_, TX_WAIT_FOREVER) != TX_SUCCESS)
    return EINVAL;
  // The done semaphore is posted by the entry function; the shell entry
  // still has to publish TX_COMPLETED before the control block can be
  // deleted, and tx_thread_delete transiently refuses while that
  // transition is in progress.
  while (__b->__tcb_.tx_thread_state != TX_COMPLETED && __b->__tcb_.tx_thread_state != TX_TERMINATED)
    tx_thread_sleep(1);
  while (tx_thread_delete(&__b->__tcb_) != TX_SUCCESS)
    tx_thread_sleep(1);
#if defined(__THREAD_LOCAL_STORAGE)
  ::free(__b->__tls_block_);
#endif
  ::free(__b->__stack_);
  ::free(__b);
  __t->__impl_ = nullptr;
  return 0;
}

// Note: a detached thread's control block, stack and TLS block are
// intentionally leaked when it exits; ThreadX has no exit hook from
// which they could be safely reclaimed. Prefer joining threads.
int __libcpp_thread_detach(__libcpp_thread_t* __t) {
  auto* __b = static_cast<__tx_thread_block*>(__t->__impl_);
  if (__b == nullptr)
    return EINVAL;
  __b->__detached_ = true;
  __t->__impl_     = nullptr;
  return 0;
}

int __libcpp_tls_create(__libcpp_tls_key* __key, void (*__at_exit)(void*)) {
  if (__libcpp_mutex_lock(&__tx_tls_keys_mutex_) != 0)
    return EAGAIN;
  int __slot = -1;
  for (int __i = 0; __i < __tx_max_tls_keys; ++__i) {
    if (!__tx_tls_keys_[__i].__used_) {
      __slot = __i;
      break;
    }
  }
  if (__slot >= 0) {
    __tx_tls_keys_[__slot].__dtor_ = __at_exit;
    __tx_tls_keys_[__slot].__used_ = true;
    *__key                         = __slot;
  }
  __libcpp_mutex_unlock(&__tx_tls_keys_mutex_);
  return __slot >= 0 ? 0 : EAGAIN;
}

void* __libcpp_tls_get(__libcpp_tls_key __key) { return __tx_current_tls_values()[__key]; }

int __libcpp_tls_set(__libcpp_tls_key __key, void* __p) {
  __tx_current_tls_values()[__key] = __p;
  return 0;
}

_LIBCPP_END_NAMESPACE_STD
