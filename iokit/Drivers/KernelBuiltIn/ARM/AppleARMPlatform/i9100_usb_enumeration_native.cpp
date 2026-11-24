/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_usb_enumeration_native.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <machine/machine_routines.h>
#include <string.h>
#undef mach_absolute_time
#undef absolutetime_to_nanoseconds
extern "C" {
#include <mach/mach_time.h>
void absolutetime_to_nanoseconds(uint64_t,uint64_t *);
}
struct i9100_usb_enum_native {
	i9100_ehci_host_native *ehci;
	IOLock *lifecycle,*work;
	struct i9100_usb_enum core;
	uint32_t reserved;
	unsigned borrows;         /* live native-lifetime loans: close
	                           * refuses while a borrow is out */
};
static volatile uint32_t enum_reserved;
static int take(IOLock *l){return l&&ml_get_interrupts_enabled()&&
	IOLockTryLock(l)?0:-1;}
static int io_lock(void *p)
{return take(((i9100_usb_enum_native *)p)->work);}
static void io_unlock(void *p)
{IOLockUnlock(((i9100_usb_enum_native *)p)->work);}
static uint64_t enow(void *)
{uint64_t n=0;absolutetime_to_nanoseconds(mach_absolute_time(),&n);return n;}
static void edelay(void *,unsigned us){IODelay(us);}

int i9100_usb_enum_native_open(int enabled,
	i9100_ehci_host_native *ehci,i9100_usb_enum_native **out)
{
	if(!out)return I9100_ENUM_ARGUMENT;
	if(*out)return I9100_EHCI_BUSY;
	if(enabled!=1||!ehci)return enabled!=1?
		I9100_EHCI_DISABLED:I9100_ENUM_ARGUMENT;
	if(!ml_get_interrupts_enabled())return I9100_EHCI_BUSY;
	/* Lifetime FIRST: a real native borrow pins the parent against
	 * close/dispose BEFORE its raw core is ever read - a legal
	 * parent close during this window reports BUSY instead of
	 * freeing the object under our feet.  The loan is discharged
	 * only after the child's own C consumer hold has landed (or
	 * on the exact failure path, never leaked or double-released). */
	int e=i9100_ehci_host_native_borrow(ehci);
	if(e)return e;
	struct i9100_ehci_host *core=i9100_ehci_host_native_core(ehci);
	if(!core){i9100_ehci_host_native_unborrow(ehci);
		return I9100_ENUM_ARGUMENT;}
	if(__sync_lock_test_and_set(&enum_reserved,1))
	{i9100_ehci_host_native_unborrow(ehci);return I9100_EHCI_BUSY;}
	i9100_usb_enum_native *n=(i9100_usb_enum_native *)
		IOMalloc(sizeof(*n));
	if(!n){__sync_lock_release(&enum_reserved);
		i9100_ehci_host_native_unborrow(ehci);return I9100_EHCI_IO;}
	memset(n,0,sizeof(*n));n->ehci=ehci;n->reserved=1;
	n->lifecycle=IOLockAlloc();n->work=IOLockAlloc();
	e=(!n->lifecycle||!n->work)?I9100_EHCI_IO:0;
	if(!e){
		struct i9100_usb_enum_io io;
		memset(&io,0,sizeof(io));
		io.cookie=n;io.lock=io_lock;io.unlock=io_unlock;
		io.now_ns=enow;io.delay_us=edelay;
		e=i9100_usb_enum_init(&n->core,enabled,core,&io);
	}
	if(e){
		if(n->work)IOLockFree(n->work);
		if(n->lifecycle)IOLockFree(n->lifecycle);
		__sync_lock_release(&enum_reserved);n->reserved=0;
		IOFree(n,sizeof(*n));
		i9100_ehci_host_native_unborrow(ehci);return e;
	}
	/* child's consumer hold is the real guard now - the
	 * temporary construction loan is honestly discharged */
	i9100_ehci_host_native_unborrow(ehci);
	*out=n;return 0;
}
static int entry(i9100_usb_enum_native *n,struct i9100_usb_enum **ep)
{
	if(!n||!n->reserved)return I9100_ENUM_ARGUMENT;
	int e=take(n->lifecycle);if(e)return I9100_EHCI_BUSY;
	if(n->core.self!=(uintptr_t)&n->core||!n->core.initialized||
		n->core.io.cookie!=(void *)n)
	{IOLockUnlock(n->lifecycle);return I9100_ENUM_ARGUMENT;}
	*ep=&n->core;return 0;
}
static void leave(i9100_usb_enum_native *n)
{IOLockUnlock(n->lifecycle);}
struct i9100_usb_enum *i9100_usb_enum_native_core(
	i9100_usb_enum_native *n)
{
	if(!n||!n->reserved)return 0;
	return &n->core;
}
/* Native-lifetime loan for in-process consumers (the device
 * broker): same atomic protocol as the EHCI parent - the lifecycle
 * lock validates the object, the counter itself is always __sync
 * (increment, close's observation, release) so a racing release is
 * never lost and a saturated counter refuses rather than wraps. */
int i9100_usb_enum_native_borrow(i9100_usb_enum_native *n)
{
	struct i9100_usb_enum *en;
	int e=entry(n,&en);
	if(e)return e;
	if(__sync_fetch_and_add(&n->borrows,0)==~(unsigned)0)
	{leave(n);return I9100_EHCI_BUSY;}
	__sync_add_and_fetch(&n->borrows,1);
	leave(n);return 0;
}
void i9100_usb_enum_native_unborrow(i9100_usb_enum_native *n)
{
	unsigned cur;
	if(!n||!n->reserved)return;
	/* The outstanding loan pins the object against free: an
	 * atomic release needs no lock and can never touch a dead
	 * object - paired exactly once per borrow, CAS refuses
	 * underflow if that contract is ever broken. */
	for(cur=__sync_fetch_and_add(&n->borrows,0);cur;
		cur=__sync_fetch_and_add(&n->borrows,0))
		if(__sync_val_compare_and_swap(&n->borrows,cur,cur-1)
			==cur)break;
}
/* sizeof(*n) is honest here - the only place the private layout is
 * concrete.  The whole span including the reserved/borrows tail is
 * compared, so a buffer anywhere inside the real object refuses.
 * Pure address arithmetic ONLY: no pointer is dereferenced, so the
 * NULL/alignment/span checks are the whole precondition and need no
 * readable storage at either address.  Caller liveness (borrow or
 * owner hold) is what makes the span meaningful - this is not a
 * freed-pointer probe. */
int i9100_usb_enum_native_output_separate(i9100_usb_enum_native *n,
	const volatile void *out,unsigned long out_bytes)
{
	uintptr_t base,end,lo,hi;
	if(!n||!out||!out_bytes)return I9100_ENUM_ARGUMENT;
	if((uintptr_t)n&(alignof(i9100_usb_enum_native)-1))
		return I9100_ENUM_ARGUMENT;
	base=(uintptr_t)n;end=base+sizeof(*n);
	lo=(uintptr_t)out;hi=lo+out_bytes;
	if(end<base||hi<lo)return I9100_ENUM_ARGUMENT;
	return hi<=base||lo>=end?0:I9100_ENUM_ARGUMENT;
}
/* lifecycle is held for the whole call: a close cannot free the
 * object mid-sequence; the core serializes the transfer itself
 * through io.lock (the `work` lock). */
int i9100_usb_enum_native_enumerate(i9100_usb_enum_native *n,
	unsigned port,unsigned deadline_us)
{
	struct i9100_usb_enum *en;int rc=entry(n,&en);if(rc)return rc;
	rc=i9100_usb_enumerate(en,port,deadline_us);
	leave(n);return rc;
}
int i9100_usb_enum_native_cancel(i9100_usb_enum_native *n)
{
	struct i9100_usb_enum *en;int rc=entry(n,&en);if(rc)return rc;
	rc=i9100_usb_enum_cancel(en);leave(n);return rc;
}
int i9100_usb_enum_native_result(i9100_usb_enum_native *n,
	struct i9100_usb_enum_result *out)
{
	struct i9100_usb_enum *en;
	if(!out)return I9100_ENUM_ARGUMENT;
	int rc=entry(n,&en);if(rc)return rc;
	*out=en->r;leave(n);return 0;
}
int i9100_usb_enum_native_close(i9100_usb_enum_native **pn)
{
	if(!pn||!*pn)return I9100_ENUM_ARGUMENT;
	i9100_usb_enum_native *n=*pn;
	if(!n->reserved)return I9100_ENUM_ARGUMENT;
	if(take(n->lifecycle))return I9100_EHCI_BUSY;
	/* a live borrow (broker construction window) or a bound
	 * broker child hold pins this object - BUSY, not free */
	if(__sync_fetch_and_add(&n->borrows,0))
	{IOLockUnlock(n->lifecycle);return I9100_EHCI_BUSY;}
	/* a running sequence keeps io.lock busy: close reports BUSY
	 * and stays open for the same owner to retry. */
	int rc=i9100_usb_enum_close(&n->core);
	IOLockUnlock(n->lifecycle);
	if(rc)return rc;
	__sync_lock_release(&enum_reserved);
	n->reserved=0;
	if(n->work)IOLockFree(n->work);
	if(n->lifecycle)IOLockFree(n->lifecycle);
	IOFree(n,sizeof(*n));*pn=0;
	return 0;
}
