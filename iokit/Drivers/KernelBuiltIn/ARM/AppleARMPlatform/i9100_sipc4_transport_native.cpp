/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_sipc4_transport_native.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <machine/machine_routines.h>
#include <string.h>
#undef mach_absolute_time
#undef absolutetime_to_nanoseconds
struct i9100_sipc4_transport_native {
	i9100_usb_device_broker_native *bk;
	IOLock *lifecycle,*work;
	struct i9100_sipc4_transport core;
	uint32_t reserved;
	unsigned borrows;          /* live native-lifetime loans */
};
static volatile uint32_t s4t_reserved;
static int take(IOLock *l){return l&&ml_get_interrupts_enabled()&&
	IOLockTryLock(l)?0:-1;}
static int io_lock(void *p)
{return take(((i9100_sipc4_transport_native *)p)->work);}
static void io_unlock(void *p)
{IOLockUnlock(((i9100_sipc4_transport_native *)p)->work);}

int i9100_sipc4_transport_native_open(int enabled,
	i9100_usb_device_broker_native *bk,unsigned version,
	int aligned,uintptr_t consumer,
	i9100_sipc4_transport_native **out)
{
	if(!out)return I9100_ENUM_ARGUMENT;
	if(*out)return I9100_EHCI_BUSY;
	if(enabled!=1||!bk)return enabled!=1?
		I9100_EHCI_DISABLED:I9100_ENUM_ARGUMENT;
	if(!ml_get_interrupts_enabled())return I9100_EHCI_BUSY;
	/* Lifetime FIRST: a real native borrow pins the parent
	 * broker against close/dispose BEFORE its raw core is ever
	 * read - a legal parent close during this window reports
	 * BUSY instead of freeing the object under our feet.  The
	 * loan is discharged only after the transport core's own
	 * broker child hold has landed (or on the failure path). */
	int e=i9100_usb_device_broker_native_borrow(bk);
	if(e)return e;
	struct i9100_usb_device_broker *bcore=
		i9100_usb_device_broker_native_core(bk);
	if(!bcore){i9100_usb_device_broker_native_unborrow(bk);
		return I9100_ENUM_ARGUMENT;}
	if(__sync_lock_test_and_set(&s4t_reserved,1))
	{i9100_usb_device_broker_native_unborrow(bk);
		return I9100_EHCI_BUSY;}
	i9100_sipc4_transport_native *n=(i9100_sipc4_transport_native *)
		IOMalloc(sizeof(*n));
	if(!n){__sync_lock_release(&s4t_reserved);
		i9100_usb_device_broker_native_unborrow(bk);
		return I9100_EHCI_IO;}
	memset(n,0,sizeof(*n));n->bk=bk;n->reserved=1;
	n->lifecycle=IOLockAlloc();n->work=IOLockAlloc();
	e=(!n->lifecycle||!n->work)?I9100_EHCI_IO:0;
	if(!e){
		struct i9100_sipc4_transport_io io;
		memset(&io,0,sizeof(io));
		io.cookie=n;io.lock=io_lock;io.unlock=io_unlock;
		e=i9100_sipc4_transport_init(&n->core,enabled,bcore,
			version,aligned,consumer,&io);
	}
	if(e){
		if(n->core.initialized){
			/* RETAINED debt: the C half already holds
			 * resources it could not release (the broker
			 * child hold whose release failed).  The object
			 * stays ALIVE for the same owner to finish via
			 * close(); freeing here would orphan real debt.
			 * The construction loan is discharged - the
			 * core's own child hold is the guard now. */
			i9100_usb_device_broker_native_unborrow(bk);
			*out=n;return e;
		}
		if(n->work)IOLockFree(n->work);
		if(n->lifecycle)IOLockFree(n->lifecycle);
		__sync_lock_release(&s4t_reserved);n->reserved=0;
		IOFree(n,sizeof(*n));
		i9100_usb_device_broker_native_unborrow(bk);
		return e;
	}
	/* the core's own broker child hold is the real guard now -
	 * the temporary construction loan is honestly discharged */
	i9100_usb_device_broker_native_unborrow(bk);
	*out=n;return 0;
}
static int entry(i9100_sipc4_transport_native *n,
	struct i9100_sipc4_transport **tp)
{
	if(!n||!n->reserved)return I9100_ENUM_ARGUMENT;
	int e=take(n->lifecycle);if(e)return I9100_EHCI_BUSY;
	if(n->core.self!=(uintptr_t)&n->core||!n->core.initialized||
		n->core.io.cookie!=(void *)n)
	{IOLockUnlock(n->lifecycle);return I9100_ENUM_ARGUMENT;}
	*tp=&n->core;return 0;
}
static void leave(i9100_sipc4_transport_native *n)
{IOLockUnlock(n->lifecycle);}
struct i9100_sipc4_transport *i9100_sipc4_transport_native_core(
	i9100_sipc4_transport_native *n)
{
	if(!n||!n->reserved)return 0;
	return &n->core;
}
int i9100_sipc4_transport_native_borrow(
	i9100_sipc4_transport_native *n)
{
	struct i9100_sipc4_transport *t;
	int e=entry(n,&t);
	if(e)return e;
	if(__sync_fetch_and_add(&n->borrows,0)==~(unsigned)0)
	{leave(n);return I9100_EHCI_BUSY;}
	__sync_add_and_fetch(&n->borrows,1);
	leave(n);return 0;
}
void i9100_sipc4_transport_native_unborrow(
	i9100_sipc4_transport_native *n)
{
	unsigned cur;
	if(!n||!n->reserved)return;
	for(cur=__sync_fetch_and_add(&n->borrows,0);cur;
		cur=__sync_fetch_and_add(&n->borrows,0))
		if(__sync_val_compare_and_swap(&n->borrows,cur,cur-1)
			==cur)break;
}
/* lifecycle is held for the whole call: a close cannot free the
 * object mid-request; the core serializes through its own
 * io.lock (the `work` lock). */
int i9100_sipc4_transport_native_send(
	i9100_sipc4_transport_native *n,uintptr_t owner,
	unsigned pipe,unsigned channel,unsigned control,
	const uint8_t *payload,unsigned length,uint64_t *job)
{
	struct i9100_sipc4_transport *t;
	int rc=entry(n,&t);if(rc)return rc;
	rc=i9100_sipc4_transport_send(t,owner,pipe,channel,control,
		payload,length,job);leave(n);return rc;
}
int i9100_sipc4_transport_native_tx_cancel(
	i9100_sipc4_transport_native *n,uint64_t job,uintptr_t owner)
{
	struct i9100_sipc4_transport *t;
	int rc=entry(n,&t);if(rc)return rc;
	rc=i9100_sipc4_transport_tx_cancel(t,job,owner);
	leave(n);return rc;
}
int i9100_sipc4_transport_native_tx_collect(
	i9100_sipc4_transport_native *n,uint64_t job,uintptr_t owner,
	struct i9100_s4t_tx_result *out)
{
	struct i9100_sipc4_transport *t;
	int rc=entry(n,&t);if(rc)return rc;
	rc=i9100_sipc4_transport_tx_collect(t,job,owner,out);
	leave(n);return rc;
}
int i9100_sipc4_transport_native_pump(
	i9100_sipc4_transport_native *n,unsigned budget)
{
	struct i9100_sipc4_transport *t;
	int rc=entry(n,&t);if(rc)return rc;
	rc=i9100_sipc4_transport_pump(t,budget);leave(n);return rc;
}
int i9100_sipc4_transport_native_recv(
	i9100_sipc4_transport_native *n,uintptr_t consumer,
	unsigned pipe,struct i9100_s4t_message *meta,uint8_t *dst,
	unsigned cap,unsigned *len)
{
	struct i9100_sipc4_transport *t;
	int rc=entry(n,&t);if(rc)return rc;
	rc=i9100_sipc4_transport_recv(t,consumer,pipe,meta,dst,cap,
		len);leave(n);return rc;
}
int i9100_sipc4_transport_native_invalidate(
	i9100_sipc4_transport_native *n)
{
	struct i9100_sipc4_transport *t;
	int rc=entry(n,&t);if(rc)return rc;
	rc=i9100_sipc4_transport_invalidate(t);leave(n);return rc;
}
int i9100_sipc4_transport_native_close(
	i9100_sipc4_transport_native **pn)
{
	if(!pn||!*pn)return I9100_ENUM_ARGUMENT;
	i9100_sipc4_transport_native *n=*pn;
	if(!n->reserved)return I9100_ENUM_ARGUMENT;
	if(take(n->lifecycle))return I9100_EHCI_BUSY;
	if(__sync_fetch_and_add(&n->borrows,0))
	{IOLockUnlock(n->lifecycle);return I9100_EHCI_BUSY;}
	/* a live job/receipt debt keeps the object alive: close
	 * reports BUSY and stays open for the same owner. */
	int rc=i9100_sipc4_transport_close(&n->core);
	IOLockUnlock(n->lifecycle);
	if(rc)return rc;
	__sync_lock_release(&s4t_reserved);
	n->reserved=0;
	if(n->work)IOLockFree(n->work);
	if(n->lifecycle)IOLockFree(n->lifecycle);
	IOFree(n,sizeof(*n));*pn=0;
	return 0;
}
