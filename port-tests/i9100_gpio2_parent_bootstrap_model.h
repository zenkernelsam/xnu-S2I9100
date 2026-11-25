/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only model facade for the R124 PARENT-BOOTSTRAP delta patch:
 * the same real __sync-atomic IOLock / try-mutex / counters, live
 * thread_local TLS thread identity and IRQ/ISR injection, MMIO store
 * with one physical backing per address, pointer-tagged event log and
 * PE_parse_boot_argn - extended for the SECOND boot arg
 * i9100gpio2single, the R123 THIRD boot arg i9100parent and
 * free/malloc-callback hooks (ad_free_hook / ad_malloc_hook) so
 * create/destroy reentry, the BORROWING window races and the real
 * bootstrap winner's construction are provable through the real
 * allocator callbacks inside the delta's CREATING/RETIRING windows.
 * The real PATCHED i9100_peripheral_native.cpp (R115 paired patch +
 * R119 delta + R121 parent-borrow delta + R123 parent-bootstrap
 * delta, staged under this relay round's staged/ dir and hash-bound;
 * path injected via I9100_BOOT_STAGED_NATIVE through an explicit
 * -include config) is compiled inside this TU - never the production
 * file and never a hand-written lookalike. R124 extends the observer
 * set with real-builtin fetch_and_add / test_and_set wrappers (the
 * rollback-failure and post-reservation recheck interleaves) and a
 * weak host event hook inside PE_parse_boot_argn so the REAL staged
 * AppleARMPE TU's own start() ordering is provable when the PE host
 * test binary is linked.
 * Never included by the ARM/XNU compiler. */
#ifndef I9100_GPIO2_PARENT_BOOTSTRAP_MODEL_H
#define I9100_GPIO2_PARENT_BOOTSTRAP_MODEL_H
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <map>
#include <mutex>
#include <vector>
#include "offline-native-sdk/i9100_model_iokit.h"
#include "offline-native-sdk/IOKit/IOLib.h"
#include "offline-native-sdk/libkern/OSAtomic.h"
#include "offline-native-sdk/machine/machine_routines.h"
#include "offline-native-sdk/kern/thread.h"
#include "offline-native-sdk/mach/mach_time.h"
typedef uint32_t UInt32;
/* counters can be bumped from a real second thread mid-contention -
 * std::atomic keeps the facade itself free of data races */
static std::atomic<unsigned> ad_alloc_calls{0},ad_fail_alloc{0},
 ad_try_calls{0},ad_unlock_calls{0},ad_barriers{0},
 ad_parse_calls{0},ad_simple_calls{0};
static std::atomic<unsigned> ad_active_allocations{0};
static thread_local bool ad_irq_enabled=true,ad_in_irq=false;
static thread_local char ad_thread_tag;
static uint64_t ad_ns;
static bool ad_bootarg_shared_present,ad_bootarg_single_present;
static bool ad_bootarg_parent_present;
static unsigned ad_bootarg_shared_value,ad_bootarg_single_value;
static unsigned ad_bootarg_parent_value;
static void (*ad_alloc_hook)(void*),*ad_alloc_arg;
static void (*ad_try_hook)(void*),*ad_try_arg;
static void (*ad_unlock_hook)(void*),*ad_unlock_arg;
static void (*ad_sync_hook)(void*),*ad_sync_arg;
/* free-callback hook: IOFree/IOLockFree/IOSimpleLockFree fire it so a
 * destroy-side reentry provably observes RETIRING until the outer
 * teardown finished */
static void (*ad_free_hook)(void*),*ad_free_arg;
/* malloc-callback hook: fires inside the context IOMalloc, which the
 * delta performs AFTER the CREATING CAS - a deterministic point where
 * the winner already holds the reservation, for real cross-thread
 * prove-out without sleeps or spinners */
static void (*ad_malloc_hook)(void*),*ad_malloc_arg;
static std::map<uint32_t,std::vector<uint32_t> > ad_memory;
/* pointer-tagged event logs: let a test split private-lock events from
 * common-gate events and prove acquire/release order. ad_seq keeps one
 * merged stream: (tag, pointer) pairs in call order. */
enum {AD_EV_ALLOC=1,AD_EV_TRY,AD_EV_UNLOCK,AD_EV_SYNC,AD_EV_FREE};
static std::mutex ad_events_mu;
static std::vector<void *> ad_try_log,ad_unlock_log,ad_alloc_log;
static std::vector<std::pair<unsigned,void *> > ad_seq;
static void ad_ev(unsigned tag,void *p)
{std::lock_guard<std::mutex> g(ad_events_mu);ad_seq.push_back({tag,p});}
static bool ad_allocate()
{ad_alloc_calls++;if(ad_alloc_calls.load()==ad_fail_alloc.load())return false;
 ad_active_allocations++;return true;}
void *IOMalloc(size_t n)
{if(ad_malloc_hook)ad_malloc_hook(ad_malloc_arg);
 return ad_allocate()?calloc(1,n):0;}
void IOFree(void *p,size_t)
{if(p){assert(ad_active_allocations);ad_active_allocations--;
 if(ad_free_hook)ad_free_hook(ad_free_arg);free(p);}}
IOLock *IOLockAlloc()
{
 if(ad_alloc_hook)ad_alloc_hook(ad_alloc_arg);
 if(!ad_allocate())return 0;
 IOLock *p=new IOLock{false};
 {std::lock_guard<std::mutex> g(ad_events_mu);ad_alloc_log.push_back(p);}
 ad_ev(AD_EV_ALLOC,p);return p;
}
void IOLockFree(IOLock *p)
{
 assert(p&&!p->held&&ad_active_allocations);
 if(ad_free_hook)ad_free_hook(ad_free_arg);
 ad_active_allocations--;delete p;
}
bool IOLockTryLock(IOLock *p)
{
 assert(p);
 ad_try_calls++;
 {std::lock_guard<std::mutex> g(ad_events_mu);ad_try_log.push_back(p);}
 ad_ev(AD_EV_TRY,p);if(ad_try_hook)ad_try_hook(ad_try_arg);
 return __sync_bool_compare_and_swap(&p->held,false,true);
}
void IOLockUnlock(IOLock *p)
{
 assert(p&&p->held);
 __sync_lock_release(&p->held);
 ad_unlock_calls++;
 {std::lock_guard<std::mutex> g(ad_events_mu);ad_unlock_log.push_back(p);}
 ad_ev(AD_EV_UNLOCK,p);if(ad_unlock_hook)ad_unlock_hook(ad_unlock_arg);
}
IOSimpleLock *IOSimpleLockAlloc()
{
 ad_simple_calls++;
 if(!ad_allocate())return 0;return new IOSimpleLock{false};
}
void IOSimpleLockFree(IOSimpleLock *p)
{assert(p&&!p->held&&ad_active_allocations);
 if(ad_free_hook)ad_free_hook(ad_free_arg);
 ad_active_allocations--;delete p;}
IOInterruptState IOSimpleLockLockDisableInterrupt(IOSimpleLock *p)
{
 assert(p);
 bool old=__sync_lock_test_and_set(&p->held,true);
 assert(!old);
 IOInterruptState saved=ad_irq_enabled;ad_irq_enabled=false;return saved;
}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *p,IOInterruptState saved)
{assert(p&&p->held);__sync_lock_release(&p->held);ad_irq_enabled=saved!=0U;}
Boolean OSCompareAndSwap(UInt32 o,UInt32 n,volatile UInt32 *p)
{return __sync_bool_compare_and_swap(p,o,n)!=0;}
void OSMemoryBarrier(){__sync_synchronize();}
void IOSleep(unsigned){}
extern "C" int ml_get_interrupts_enabled(void){return ad_irq_enabled;}
extern "C" int ml_at_interrupt_context(void){return ad_in_irq;}
extern "C" int ml_set_interrupts_enabled(int v)
{int s=ad_irq_enabled;ad_irq_enabled=v!=0;return s;}
extern "C" uint64_t mach_absolute_time(void){return ad_ns;}
extern "C" void absolutetime_to_nanoseconds(uint64_t v,uint64_t *o){*o=v;}
void IODelay(unsigned us){ad_ns+=(uint64_t)us*1000U;}
void OSSynchronizeIO()
{
 ad_barriers++;
 ad_ev(AD_EV_SYNC,0);
 if(ad_sync_hook)ad_sync_hook(ad_sync_arg);
}
/* R124 F15: when this TU is linked into the PE host test binary the
 * optional pe_host_event sink (weak - unresolved/NULL in the pure
 * native model link) records each real parse so the staged
 * AppleARMPE::start ordering relative to bootstrap is observable
 * without touching the production PE bytes. */
extern "C" void pe_host_event(const char *) __attribute__((weak));
extern "C" int PE_parse_boot_argn(const char *key,void *out,int n)
{
 ad_parse_calls++;
 assert(n==(int)sizeof(unsigned));
 if(pe_host_event){char tag[64];snprintf(tag,sizeof tag,
  "parse:%s",key);pe_host_event(tag);}
 if(!strcmp(key,"i9100gpio2shared")&&ad_bootarg_shared_present)
 {*(unsigned *)out=ad_bootarg_shared_value;return 1;}
 if(!strcmp(key,"i9100gpio2single")&&ad_bootarg_single_present)
 {*(unsigned *)out=ad_bootarg_single_value;return 1;}
 if(!strcmp(key,"i9100parent")&&ad_bootarg_parent_present)
 {*(unsigned *)out=ad_bootarg_parent_value;return 1;}
 assert(!strcmp(key,"i9100gpio2shared")||!strcmp(key,"i9100gpio2single")||
        !strcmp(key,"i9100parent")||!strcmp(key,"i9100hidabi"));
 return 0;
}
IOMemoryDescriptor *IOMemoryDescriptor::withPhysicalAddress(uint32_t physical,size_t n,unsigned)
{
 if(!ad_allocate())return 0;
 IOMemoryDescriptor *p=new IOMemoryDescriptor;p->physical=physical;p->bytes=n;
 if(!ad_memory.count(physical))ad_memory[physical].resize(n/4U);
 assert(ad_memory[physical].size()*4U>=n);return p;
}
IOMemoryMap *IOMemoryDescriptor::map(unsigned)
{if(!ad_allocate())return 0;IOMemoryMap *p=new IOMemoryMap;
 p->address=(uintptr_t)ad_memory[physical].data();return p;}
uintptr_t IOMemoryMap::getAddress(){return address;}
void IOMemoryMap::release(){assert(ad_active_allocations);ad_active_allocations--;delete this;}
void IOMemoryDescriptor::release(){assert(ad_active_allocations);ad_active_allocations--;delete this;}
/* live TLS identity: unique among threads alive AT THE SAME TIME,
 * matching XNU where thread_t names a live thread. */
extern "C" thread_t current_thread(void){return &ad_thread_tag;}
/* The REAL delta-patched parent TU, staged by the checker from
 * production + R115 paired patch + R119 single-owner delta + R121
 * parent-borrow delta + R123 parent-bootstrap delta under the relay
 * round's own staged/ dir - compiled inside this TU like the
 * historical native-parent model, but never the live production file.
 * There is no fixed repo/out config header: the checker compiles the
 * model TU with an explicit `-include <round>/staged/config/
 * parent-bootstrap-stage.h` (or an equivalent explicit -D pair) whose
 * real argv is recorded in the receipt. Missing the macro is a hard
 * build error, not a silent fallback to any default stage. */
#ifndef I9100_BOOT_STAGED_NATIVE
#error "I9100_BOOT_STAGED_NATIVE undefined - compile via check_i9100_gpio2_parent_bootstrap.py (-include <round>/staged/config/parent-bootstrap-stage.h)"
#endif
/* R122 F13: host-only REAL-atomic observer for the staged TU. The
 * wrapper executes the real __sync builtin first - the CAS, its full
 * barrier and every other atomic keep exact production semantics;
 * only a SUCCESSFUL CAS on an observer-registered exact address
 * additionally invokes the test hook after the real write is already
 * visible. No production callback is added, no function is cloned
 * and no extra synchronization is inserted into kernel code: the
 * macro is scoped to this include only and the hook lives entirely
 * on the host side. ad_observed_cas is defined BEFORE the macro so
 * its own builtin call is never re-wrapped. */
static const volatile void *ad_cas_observe_target;
static void (*ad_cas_observe_hook)(uintptr_t,uintptr_t);
template<class T,class O,class N>
static bool ad_observed_cas(T *p,O o,N n)
{bool rc=__sync_bool_compare_and_swap(p,o,n);
 if(rc&&(const volatile void *)p==ad_cas_observe_target&&
    ad_cas_observe_hook)ad_cas_observe_hook((uintptr_t)o,(uintptr_t)n);
 return rc;}
/* R124: the same host-only real-builtin observer for fetch_and_add
 * (competitor parked after its reservation read) and test_and_set
 * (winner parked inside the real FAILED latch before the reservation
 * is released). The real builtin always executes first; the hook
 * fires only on the registered exact address. */
static const volatile void *ad_faa_observe_target;
static void (*ad_faa_observe_hook)(uintptr_t);
template<class T,class N>
static T ad_observed_faa(T *p,N n)
{ /* (T)(uintptr_t)n keeps the call legal for pointer-element
   * atomics too: the builtin's value operand takes the element type
   * and the staged TU only ever fetches pointer cells with 0 */
T rc=__sync_fetch_and_add(p,(T)(uintptr_t)n);
 if((const volatile void *)p==ad_faa_observe_target&&
    ad_faa_observe_hook)ad_faa_observe_hook((uintptr_t)rc);
 return rc;}
static const volatile void *ad_tas_observe_target;
static void (*ad_tas_observe_hook)(uintptr_t);
template<class T,class N>
static T ad_observed_tas(T *p,N n)
{T rc=__sync_lock_test_and_set(p,(T)(uintptr_t)n);
 if((const volatile void *)p==ad_tas_observe_target&&
    ad_tas_observe_hook)ad_tas_observe_hook((uintptr_t)rc);
 return rc;}
#define __sync_bool_compare_and_swap(p,o,n) ad_observed_cas(p,o,n)
#define __sync_fetch_and_add(p,n) ad_observed_faa(p,n)
#define __sync_lock_test_and_set(p,n) ad_observed_tas(p,n)
#include I9100_BOOT_STAGED_NATIVE
#undef __sync_bool_compare_and_swap
#undef __sync_fetch_and_add
#undef __sync_lock_test_and_set
/* R124 F15: extern "C" model-state accessors for the SEPARATE PE host
 * test TU - the staged native's observable boot outcome and the
 * facade counters are read across the TU boundary without exposing
 * the static facade globals. No production code is involved. */
extern "C" unsigned ad_model_alloc_calls(void)
{return ad_alloc_calls.load();}
extern "C" unsigned ad_model_active_allocations(void)
{return ad_active_allocations.load();}
extern "C" unsigned ad_model_barriers(void){return ad_barriers.load();}
extern "C" unsigned ad_model_parse_calls(void)
{return ad_parse_calls.load();}
extern "C" void ad_model_set_fail_alloc(unsigned n){ad_fail_alloc=n;}
extern "C" void ad_model_set_bootargs(int shp,unsigned shv,int sgp,
                                      unsigned sgv,int pp,unsigned pv)
{ad_bootarg_shared_present=shp!=0;ad_bootarg_shared_value=shv;
 ad_bootarg_single_present=sgp!=0;ad_bootarg_single_value=sgv;
 ad_bootarg_parent_present=pp!=0;ad_bootarg_parent_value=pv;}
extern "C" int ad_model_boot_state(void)
{return (int)__sync_fetch_and_add(&boot_state,0);}
extern "C" int ad_model_boot_failure(void)
{return __sync_fetch_and_add(&boot_failure,0);}
extern "C" int ad_model_single_op(void)
{return (int)__sync_fetch_and_add(&single_op,0);}
extern "C" int ad_model_single_root(void)
{return (int)__sync_fetch_and_add(&single_root,0);}
extern "C" uintptr_t ad_model_owner(void)
{return (uintptr_t)__sync_fetch_and_add(&single_owner,0);}
extern "C" unsigned ad_model_root_children(void)
{i9100_peripheral_native *o=(i9100_peripheral_native *)
  __sync_fetch_and_add(&single_owner,0);
 return o?__sync_fetch_and_add(&o->children,0):0U;}
#endif
