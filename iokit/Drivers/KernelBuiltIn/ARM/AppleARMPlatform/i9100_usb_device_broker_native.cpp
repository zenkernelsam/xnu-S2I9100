/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_usb_device_broker_native.h"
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
struct i9100_usb_device_broker_native {
	i9100_usb_enum_native *en;
	IOLock *lifecycle,*work;
	struct i9100_usb_device_broker core;
	uint32_t reserved;
	unsigned borrows;         /* live native-lifetime loans */
};
static volatile uint32_t broker_reserved;
static int take(IOLock *l){return l&&ml_get_interrupts_enabled()&&
	IOLockTryLock(l)?0:-1;}
static int io_lock(void *p)
{return take(((i9100_usb_device_broker_native *)p)->work);}
static void io_unlock(void *p)
{IOLockUnlock(((i9100_usb_device_broker_native *)p)->work);}
static uint64_t bnow(void *)
{uint64_t n=0;absolutetime_to_nanoseconds(mach_absolute_time(),&n);return n;}
static void bdelay(void *,unsigned us){IODelay(us);}

int i9100_usb_device_broker_native_open(int enabled,
	i9100_usb_enum_native *en,
	i9100_usb_device_broker_native **out)
{
	if(!out)return I9100_ENUM_ARGUMENT;
	if(*out)return I9100_EHCI_BUSY;
	if(enabled!=1||!en)return enabled!=1?
		I9100_EHCI_DISABLED:I9100_ENUM_ARGUMENT;
	if(!ml_get_interrupts_enabled())return I9100_EHCI_BUSY;
	/* Lifetime FIRST: a real native borrow pins the parent EN
	 * against close/dispose BEFORE its raw core is ever read -
	 * a legal parent close during this window reports BUSY
	 * instead of freeing the object under our feet.  The loan
	 * is discharged only after the broker core's own EN child
	 * hold has landed (or on the exact failure path). */
	int e=i9100_usb_enum_native_borrow(en);
	if(e)return e;
	struct i9100_usb_enum *ecore=i9100_usb_enum_native_core(en);
	if(!ecore){i9100_usb_enum_native_unborrow(en);
		return I9100_ENUM_ARGUMENT;}
	if(__sync_lock_test_and_set(&broker_reserved,1))
	{i9100_usb_enum_native_unborrow(en);return I9100_EHCI_BUSY;}
	i9100_usb_device_broker_native *n=(i9100_usb_device_broker_native *)
		IOMalloc(sizeof(*n));
	if(!n){__sync_lock_release(&broker_reserved);
		i9100_usb_enum_native_unborrow(en);return I9100_EHCI_IO;}
	memset(n,0,sizeof(*n));n->en=en;n->reserved=1;
	n->lifecycle=IOLockAlloc();n->work=IOLockAlloc();
	e=(!n->lifecycle||!n->work)?I9100_EHCI_IO:0;
	if(!e){
		struct i9100_usb_broker_io io;
		memset(&io,0,sizeof(io));
		io.cookie=n;io.lock=io_lock;io.unlock=io_unlock;
		io.now_ns=bnow;io.delay_us=bdelay;
		e=i9100_usb_broker_init(&n->core,enabled,ecore,&io);
	}
	if(e){
		if(n->core.initialized){
			/* RETAINED debt: the C half already holds resources
			 * it could not release (EN child hold whose release
			 * failed, partial endpoint registrations).  The
			 * object must stay ALIVE - hand it to the caller
			 * so the same owner finishes through close();
			 * freeing it here would orphan the real debt.  The
			 * construction loan is discharged because the
			 * core's own child hold is the parent guard now. */
			i9100_usb_enum_native_unborrow(en);
			*out=n;return e;
		}
		if(n->work)IOLockFree(n->work);
		if(n->lifecycle)IOLockFree(n->lifecycle);
		__sync_lock_release(&broker_reserved);n->reserved=0;
		IOFree(n,sizeof(*n));
		i9100_usb_enum_native_unborrow(en);return e;
	}
	/* the broker core's EN child hold is the real guard now -
	 * the temporary construction loan is honestly discharged */
	i9100_usb_enum_native_unborrow(en);
	*out=n;return 0;
}
static int entry(i9100_usb_device_broker_native *n,
	struct i9100_usb_device_broker **bp)
{
	if(!n||!n->reserved)return I9100_ENUM_ARGUMENT;
	int e=take(n->lifecycle);if(e)return I9100_EHCI_BUSY;
	if(n->core.self!=(uintptr_t)&n->core||!n->core.initialized||
		n->core.io.cookie!=(void *)n)
	{IOLockUnlock(n->lifecycle);return I9100_ENUM_ARGUMENT;}
	*bp=&n->core;return 0;
}
static void leave(i9100_usb_device_broker_native *n)
{IOLockUnlock(n->lifecycle);}
struct i9100_usb_device_broker *i9100_usb_device_broker_native_core(
	i9100_usb_device_broker_native *n)
{
	if(!n||!n->reserved)return 0;
	return &n->core;
}
int i9100_usb_device_broker_native_borrow(
	i9100_usb_device_broker_native *n)
{
	struct i9100_usb_device_broker *b;
	int e=entry(n,&b);
	if(e)return e;
	if(__sync_fetch_and_add(&n->borrows,0)==~(unsigned)0)
	{leave(n);return I9100_EHCI_BUSY;}
	__sync_add_and_fetch(&n->borrows,1);
	leave(n);return 0;
}
void i9100_usb_device_broker_native_unborrow(
	i9100_usb_device_broker_native *n)
{
	unsigned cur;
	if(!n||!n->reserved)return;
	for(cur=__sync_fetch_and_add(&n->borrows,0);cur;
		cur=__sync_fetch_and_add(&n->borrows,0))
		if(__sync_val_compare_and_swap(&n->borrows,cur,cur-1)
			==cur)break;
}
/* lifecycle is held for the whole call: a close cannot free the
 * object mid-request; the core serializes its own state through
 * io.lock (the `work` lock). */
int i9100_usb_device_broker_native_reserve(
	i9100_usb_device_broker_native *n,uintptr_t owner,uint64_t *tok)
{
	struct i9100_usb_device_broker *b;
	int rc=entry(n,&b);if(rc)return rc;
	rc=i9100_usb_broker_reserve(b,owner,tok);leave(n);return rc;
}
uint8_t *i9100_usb_device_broker_native_payload(
	i9100_usb_device_broker_native *n,uint64_t token,unsigned *cap)
{
	struct i9100_usb_device_broker *b;uint8_t *r;
	if(entry(n,&b)){if(cap)*cap=0;return 0;}
	r=i9100_usb_broker_payload(b,token,cap);leave(n);return r;
}
int i9100_usb_device_broker_native_submit(
	i9100_usb_device_broker_native *n,uint64_t token,
	unsigned pipe,unsigned dir,unsigned data_len,
	unsigned flags,unsigned timeout_us)
{
	struct i9100_usb_device_broker *b;
	int rc=entry(n,&b);if(rc)return rc;
	rc=i9100_usb_broker_submit(b,token,pipe,dir,data_len,flags,
		timeout_us);leave(n);return rc;
}
int i9100_usb_device_broker_native_clear_halt(
	i9100_usb_device_broker_native *n,uint64_t token,
	unsigned pipe,unsigned dir,unsigned timeout_us)
{
	struct i9100_usb_device_broker *b;
	int rc=entry(n,&b);if(rc)return rc;
	rc=i9100_usb_broker_clear_halt(b,token,pipe,dir,timeout_us);
	leave(n);return rc;
}
int i9100_usb_device_broker_native_poll(
	i9100_usb_device_broker_native *n)
{
	struct i9100_usb_device_broker *b;
	int rc=entry(n,&b);if(rc)return rc;
	rc=i9100_usb_broker_poll(b);leave(n);return rc;
}
int i9100_usb_device_broker_native_cancel(
	i9100_usb_device_broker_native *n,uint64_t token)
{
	struct i9100_usb_device_broker *b;
	int rc=entry(n,&b);if(rc)return rc;
	rc=i9100_usb_broker_cancel(b,token);leave(n);return rc;
}
int i9100_usb_device_broker_native_collect(
	i9100_usb_device_broker_native *n,uint64_t token,
	struct i9100_usb_broker_result *out,uint8_t *dst,
	unsigned cap,unsigned *len)
{
	struct i9100_usb_device_broker *b;
	int rc=entry(n,&b);if(rc)return rc;
	rc=i9100_usb_broker_collect(b,token,out,dst,cap,len);
	leave(n);return rc;
}
int i9100_usb_device_broker_native_status(
	i9100_usb_device_broker_native *n,unsigned pipe,unsigned dir,
	struct i9100_ehci_ep_status *out)
{
	struct i9100_usb_device_broker *b;
	int rc=entry(n,&b);if(rc)return rc;
	rc=i9100_usb_broker_status(b,pipe,dir,out);leave(n);return rc;
}
int i9100_usb_device_broker_native_invalidate(
	i9100_usb_device_broker_native *n)
{
	struct i9100_usb_device_broker *b;
	int rc=entry(n,&b);if(rc)return rc;
	rc=i9100_usb_broker_invalidate(b);leave(n);return rc;
}
int i9100_usb_device_broker_native_close(
	i9100_usb_device_broker_native **pn)
{
	if(!pn||!*pn)return I9100_ENUM_ARGUMENT;
	i9100_usb_device_broker_native *n=*pn;
	if(!n->reserved)return I9100_ENUM_ARGUMENT;
	if(take(n->lifecycle))return I9100_EHCI_BUSY;
	if(__sync_fetch_and_add(&n->borrows,0))
	{IOLockUnlock(n->lifecycle);return I9100_EHCI_BUSY;}
	/* a live pipe/request debt keeps io paths busy: close
	 * reports BUSY and stays open for the same owner to retry. */
	int rc=i9100_usb_broker_close(&n->core);
	IOLockUnlock(n->lifecycle);
	if(rc)return rc;
	__sync_lock_release(&broker_reserved);
	n->reserved=0;
	if(n->work)IOLockFree(n->work);
	if(n->lifecycle)IOLockFree(n->lifecycle);
	IOFree(n,sizeof(*n));*pn=0;
	return 0;
}
