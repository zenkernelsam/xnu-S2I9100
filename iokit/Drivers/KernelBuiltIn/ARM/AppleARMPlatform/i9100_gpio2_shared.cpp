/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_gpio2_shared.h"
#include <IOKit/IOLocks.h>
#include <IOKit/IOLib.h>
#include <machine/machine_routines.h>
#include <kern/thread.h>
#include <string.h>
#define TMAGIC 0x47534854U /* 'GSHT' - set only while the ticket holds */
/* Global control domain: the kernel-lifetime common gate.
 *
 * Two real atomic words order everything; no volatile-as-mutex:
 *  - `phase`    : boot decision (NEW/PREPARING/ON/LEGACY_OFF/FAILED),
 *                 written only by bounded __sync CAS. The publisher
 *                 orders the IOLock pointer store before the ON flip
 *                 with OSMemoryBarrier; consumers take a real atomic
 *                 snapshot (__sync RMW read, a full barrier on ARM)
 *                 before touching g.lock.
 *  - `admission`: in-flight-operation word. Every public entry claims
 *                 it with a bounded CAS before any validation, callback
 *                 or phase read; a call re-entered from inside any
 *                 callback (IOLockAlloc/IOLockTryLock/IOLockUnlock or a
 *                 future io op) can never reach a second callback - it
 *                 gets BUSY. Acquire pairs CAS+OSMemoryBarrier, release
 *                 pairs OSMemoryBarrier+__sync_lock_release. The
 *                 reservation lasts the whole ticket lifetime: a
 *                 successful enter keeps it so every other
 *                 enter/prepare stays BUSY for the hold, and the
 *                 owner leaves it only after its ticket retired.
 * `owner`/`owner_thread` are the registered live ticket and its
 * thread_t as atomic uintptr_t words: published by the owner (thread
 * first, owner last) with __sync release stores, revoked owner first,
 * read by any leaver through real atomic snapshots. A legal leave
 * never competes for admission - the registration decides eligibility
 * before a single ticket byte is read, so a peer's enter/prepare can
 * never hold the owner hostage behind a void-returning unlock. */
static struct i9100_gsh_control {
 uint32_t phase;
 uint32_t admission;
 IOLock *lock;
 uintptr_t owner;
 uintptr_t owner_thread;
} g;
static int span_ok(const void *p,size_t len,size_t align)
{
 uintptr_t a=(uintptr_t)p;
 return p&&len&&!(a&(align-1U))&&a+len>=a;
}
static int xsect(const void *a,size_t al,const void *b,size_t bl)
{
 return (uintptr_t)a<(uintptr_t)b+bl&&(uintptr_t)b<(uintptr_t)a+al;
}
static int ticket_ok(const struct i9100_gpio2_shared_ticket *t)
{
 if(!span_ok(t,sizeof(*t),__alignof__(*t)))return 0;
 if(xsect(t,sizeof(*t),&g,sizeof(g)))return 0;
 return 1;
}
static int ticket_is_zero(const struct i9100_gpio2_shared_ticket *t)
{
 return !t->self&&!t->thread&&!t->mode&&!t->participant&&
        !t->held&&!t->busy&&!t->magic;
}
static int context_ok(void)
{
 return !ml_at_interrupt_context()&&ml_get_interrupts_enabled();
}
static uint32_t snap32(uint32_t *p)
{
 /* real atomic snapshot: __sync RMW is a documented full barrier on
  * every supported target - no torn read, no reordered follow-up */
 return __sync_fetch_and_add(p,0);
}
static uintptr_t snapv(uintptr_t *p)
{
 return __sync_fetch_and_add(p,0);
}
static int admit(void)
{
 if(!context_ok())return I9100_GSH_BUSY;
 if(!__sync_bool_compare_and_swap(&g.admission,0,1))
  return I9100_GSH_BUSY;
 OSMemoryBarrier();   /* acquire: nothing below hoists above the CAS */
 return 0;
}
static void admit_release(void)
{
 OSMemoryBarrier();   /* every store above is visible first */
 __sync_lock_release(&g.admission);
}
int i9100_gpio2_shared_prepare(unsigned enable)
{
 int rc;
 if(enable>1U)return I9100_GSH_ARGUMENT;
 rc=admit();
 if(rc)return rc;
 uint32_t phase=snap32(&g.phase);
 if(!enable){
  if(phase==I9100_GSH_NEW)
   rc=__sync_bool_compare_and_swap(&g.phase,I9100_GSH_NEW,
        I9100_GSH_LEGACY_OFF)?0:I9100_GSH_STATE;
  else if(phase==I9100_GSH_LEGACY_OFF)rc=0;
  else if(phase==I9100_GSH_PREPARING)rc=I9100_GSH_BUSY;
  else rc=I9100_GSH_STATE;      /* ON/FAILED are irreversible */
 }else if(phase==I9100_GSH_NEW){
  (void)__sync_bool_compare_and_swap(&g.phase,I9100_GSH_NEW,
       I9100_GSH_PREPARING);
  IOLock *lock=IOLockAlloc();
  if(lock){
   g.lock=lock;
   OSMemoryBarrier(); /* lock pointer published before ON */
   (void)__sync_bool_compare_and_swap(&g.phase,I9100_GSH_PREPARING,
        I9100_GSH_ON);
   rc=0;
  }else{
   (void)__sync_bool_compare_and_swap(&g.phase,I9100_GSH_PREPARING,
        I9100_GSH_FAILED);
   rc=I9100_GSH_STATE;
  }
 }else if(phase==I9100_GSH_PREPARING)rc=I9100_GSH_BUSY;
 else if(phase==I9100_GSH_ON)rc=0;
 else rc=I9100_GSH_STATE;       /* LEGACY_OFF/FAILED/corrupt */
 admit_release();
 return rc;
}
int i9100_gpio2_shared_state(void)
{
 return (int)snap32(&g.phase);
}
int i9100_gpio2_shared_enter(struct i9100_gpio2_shared_ticket *ticket,
                            unsigned mode,unsigned participant)
{
 int rc=admit();
 if(rc)return rc;
 /* every caller-side contract failure is decided before any phase
  * read/mutation: a dirty ticket cannot pin the boot legacy, cannot
  * claim a legacy bypass and cannot fire a callback */
 if(!ticket_ok(ticket))rc=I9100_GSH_ARGUMENT;
 else if(mode!=I9100_GSH_MODE_PARENT&&mode!=I9100_GSH_MODE_SD_ONLY)
  rc=I9100_GSH_ARGUMENT;
 else if(snapv(&g.owner)&&
         xsect(ticket,sizeof(*ticket),(void*)snapv(&g.owner),
               sizeof(*ticket)))
  rc=I9100_GSH_ARGUMENT;  /* no byte of a live owner may be aliased */
 else if(!ticket_is_zero(ticket))rc=I9100_GSH_ARGUMENT;
 else{
  uint32_t phase=snap32(&g.phase);
  if(phase==I9100_GSH_NEW){
   /* first opt-in caller in NEW pins legacy for the whole boot */
   (void)__sync_bool_compare_and_swap(&g.phase,I9100_GSH_NEW,
        I9100_GSH_LEGACY_OFF);
   rc=1;
  }else if(phase==I9100_GSH_LEGACY_OFF)rc=1;
  else if(phase==I9100_GSH_PREPARING)rc=I9100_GSH_BUSY;
  else if(phase==I9100_GSH_FAILED)rc=I9100_GSH_STATE;
  else if(phase!=I9100_GSH_ON)rc=I9100_GSH_STATE;
  else if(!IOLockTryLock(g.lock))rc=I9100_GSH_BUSY;
  else{
   ticket->self=ticket;ticket->thread=current_thread();
   ticket->mode=mode;ticket->participant=participant;
   ticket->held=1;ticket->magic=TMAGIC;
   /* registration: owner_thread first, owner last - that commit word
    * is what a leaver checks first. Admission stays held for the
    * whole ticket lifetime: enter does NOT release it on success. A
    * CAS publish also self-checks the invariant (admission held means
    * the slots must be 0) - on a violation the lock is dropped and
    * the reservation released rather than half-registering. */
   if(!__sync_bool_compare_and_swap(&g.owner_thread,0,
        (uintptr_t)current_thread())||
      !__sync_bool_compare_and_swap(&g.owner,0,(uintptr_t)ticket)){
    __sync_lock_release(&g.owner);
    __sync_lock_release(&g.owner_thread);
    IOLockUnlock(g.lock);
    memset(ticket,0,sizeof(*ticket));
    admit_release();
    return I9100_GSH_STATE;
   }
   return 0;
  }
 }
 admit_release();
 return rc;
}
int i9100_gpio2_shared_leave(struct i9100_gpio2_shared_ticket *ticket)
{
 /* the legal owner never competes for admission: IRQ/context first,
  * then span, then the registration atomics - only the registered
  * live owner thread may read a single ticket field. A wrong thread
  * or a foreign ticket is refused with zero ticket writes and zero
  * unlock callbacks, even while the real owner is mid-retire. */
 if(!context_ok())return I9100_GSH_BUSY;
 if(!ticket_ok(ticket))return I9100_GSH_ARGUMENT;
 if(snapv(&g.owner)!=(uintptr_t)ticket)return I9100_GSH_ARGUMENT;
 if(snapv(&g.owner_thread)!=(uintptr_t)current_thread())
  return I9100_GSH_ARGUMENT;
 if(ticket->busy)return I9100_GSH_BUSY;
 if(ticket->magic!=TMAGIC||ticket->self!=ticket||!ticket->held||
    ticket->thread!=current_thread())
  return I9100_GSH_ARGUMENT;
 ticket->busy=1;
 IOLockUnlock(g.lock);
 memset(ticket,0,sizeof(*ticket));
 __sync_lock_release(&g.owner);         /* revoke commit first */
 __sync_lock_release(&g.owner_thread);
 admit_release();
 return 0;
}
