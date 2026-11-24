/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only model facade for i9100_gpio2_shared: real __sync atomic
 * primitives (the common gate's CAS, owner registration words and
 * try-mutex are genuinely atomic, so a real second std::thread can
 * contend - and the admission word stays held for a whole ticket
 * lifetime), thread_local IRQ / ISR / thread-identity injection, and
 * callback hooks the test uses to prove reentry during IOLockAlloc /
 * IOLockTryLock / IOLockUnlock can neither flip the phase nor tear a
 * live ticket.
 * Never included by the ARM/XNU compiler. */
#ifndef I9100_GPIO2_SHARED_MODEL_H
#define I9100_GPIO2_SHARED_MODEL_H
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <atomic>
#include "offline-native-sdk/i9100_model_iokit.h"
#include "offline-native-sdk/IOKit/IOLib.h"
#include "offline-native-sdk/libkern/OSAtomic.h"
#include "offline-native-sdk/machine/machine_routines.h"
#include "offline-native-sdk/kern/thread.h"
static thread_local bool gsh_irq_enabled=true,gsh_in_irq=false;
static thread_local char gsh_thread_tag;
/* counters can be bumped from a real second thread mid-contention -
 * std::atomic keeps the facade itself free of data races */
static std::atomic<unsigned> gsh_alloc_calls{0},gsh_fail_alloc{0},
 gsh_try_calls{0},gsh_unlock_calls{0};
static void (*gsh_alloc_hook)(void*),*gsh_alloc_arg;
static void (*gsh_try_hook)(void*),*gsh_try_arg;
static void (*gsh_unlock_hook)(void*),*gsh_unlock_arg;
Boolean OSCompareAndSwap(UInt32 o,UInt32 n,volatile UInt32 *p)
{return __sync_bool_compare_and_swap(p,o,n)!=0;}
IOLock *IOLockAlloc()
{
 gsh_alloc_calls++;
 if(gsh_alloc_hook)gsh_alloc_hook(gsh_alloc_arg);
 if(gsh_alloc_calls.load()==gsh_fail_alloc.load())return 0;
 return new IOLock{false};
}
void IOLockFree(IOLock *p){assert(p&&!p->held);delete p;}
bool IOLockTryLock(IOLock *p)
{
 assert(p);
 gsh_try_calls++;
 if(gsh_try_hook)gsh_try_hook(gsh_try_arg);
 return __sync_bool_compare_and_swap(&p->held,false,true);
}
void IOLockUnlock(IOLock *p)
{
 assert(p&&p->held);
 __sync_lock_release(&p->held);
 gsh_unlock_calls++;
 if(gsh_unlock_hook)gsh_unlock_hook(gsh_unlock_arg);
}
void OSMemoryBarrier(){__sync_synchronize();}
void IOSleep(unsigned){}
extern "C" int ml_get_interrupts_enabled(void){return gsh_irq_enabled;}
extern "C" int ml_at_interrupt_context(void){return gsh_in_irq;}
extern "C" int ml_set_interrupts_enabled(int v)
{int s=gsh_irq_enabled;gsh_irq_enabled=v!=0;return s;}
/* live TLS identity: the address is unique among threads that are
 * alive AT THE SAME TIME, matching XNU where thread_t names a live
 * thread. Once a thread exits its storage may be recycled, so a
 * recorded ticket.thread only proves the OWNER was alive at enter -
 * callers must not invoke leave from a thread that is no longer the
 * live owner. No fake permanent ID is minted here. */
extern "C" thread_t current_thread(void){return &gsh_thread_tag;}
#endif
