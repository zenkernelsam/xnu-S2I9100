/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_ehci_host_native.h"
#include "i9100_dma_native.h"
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
struct i9100_ehci_idle_ctx {
	i9100_ehci_host_native *n;
	unsigned which,slot;
};
struct i9100_ehci_host_native {
	i9100_peripheral_native *parent;
	i9100_native_parent_hold parent_hold;
	i9100_hsic_host_native *hsic;
	IOLock *lifecycle,*core_lock;
	struct i9100_ehci_host core;
	i9100_dma_native *pool,*data[I9100_EHCI_MAX_XFER];
	struct i9100_ehci_idle_ctx idle_ctx[1+I9100_EHCI_MAX_XFER];
	uint32_t reserved;
	unsigned borrows;         /* live native-lifetime loans: close
	                           * refuses while any are outstanding */
};
static volatile uint32_t ehci_reserved;
static int take(IOLock *l){return l&&ml_get_interrupts_enabled()&&IOLockTryLock(l)?0:-1;}
static int core_take(void *p){return take(((i9100_ehci_host_native *)p)->core_lock);}
static void core_drop(void *p){IOLockUnlock(((i9100_ehci_host_native *)p)->core_lock);}
static uint64_t ehci_now(void *)
{uint64_t n=0;absolutetime_to_nanoseconds(mach_absolute_time(),&n);return n;}
static void ehci_delay(void *,unsigned us){IODelay(us);}
/* Lock-free idle proof - invoked under the guard lock; taking the core
 * lock here would self-deadlock (complete() is called under it). */
static int engine_idle(void *p)
{
	struct i9100_ehci_idle_ctx *c=(struct i9100_ehci_idle_ctx *)p;
	if(!c||!c->n||!c->n->reserved)return 1;
	return i9100_ehci_dma_idle(&c->n->core,c->which,c->slot);
}
static void dispose(i9100_ehci_host_native *n)
{
	if(n->lifecycle)IOLockFree(n->lifecycle);
	if(n->core_lock)IOLockFree(n->core_lock);
	IOFree(n,sizeof(*n));
}
int i9100_ehci_host_native_open(int enabled,i9100_peripheral_native *parent,
	i9100_hsic_host_native *hsic,int verified,
	i9100_ehci_host_native **out)
{
	if(!out)return I9100_EHCI_ARGUMENT;
	if(*out)return I9100_EHCI_BUSY;
	if(enabled!=1||!parent||!hsic||verified!=1)
		return enabled!=1?I9100_EHCI_DISABLED:I9100_EHCI_ARGUMENT;
	if(!ml_get_interrupts_enabled())return I9100_EHCI_BUSY;
	if(__sync_lock_test_and_set(&ehci_reserved,1))return I9100_EHCI_BUSY;
	i9100_ehci_host_native *n=(i9100_ehci_host_native *)IOMalloc(sizeof(*n));
	if(!n){__sync_lock_release(&ehci_reserved);return I9100_EHCI_IO;}
	memset(n,0,sizeof(*n));n->parent=parent;n->hsic=hsic;n->reserved=1;
	n->lifecycle=IOLockAlloc();n->core_lock=IOLockAlloc();
	int e=0;
	if(!n->lifecycle||!n->core_lock)e=I9100_EHCI_IO;
	if(!e)e=i9100_peripheral_native_hold_get(parent,&n->parent_hold)?
		I9100_EHCI_IO:0;
	/* Descriptor pool (4KiB page, slot-strided) + one 4KiB data page
	 * per transfer slot, all through the real allocator/guard; the
	 * engine cookie stays alive for the object lifetime. */
	for(unsigned i=0;i<=I9100_EHCI_MAX_XFER&&!e;i++){
		n->idle_ctx[i].n=n;
		n->idle_ctx[i].which=i?I9100_EHCI_IDLE_DATA:I9100_EHCI_IDLE_DESC;
		n->idle_ctx[i].slot=i?i-1:0;
		if(i==0)e=i9100_dma_native_allocate_aligned(enabled,
			I9100_EHCI_POOL_BYTES>4096U?I9100_EHCI_POOL_BYTES:4096U,
			4096,&n->idle_ctx[i],engine_idle,&n->pool)?
			I9100_EHCI_IO:0;
		else e=i9100_dma_native_allocate_aligned(enabled,
			I9100_EHCI_DATA_BYTES,4096,
			&n->idle_ctx[i],engine_idle,&n->data[i-1])?
			I9100_EHCI_IO:0;
	}
	if(!e){
		struct i9100_hsic_host *h=i9100_hsic_host_native_core(hsic);
		struct i9100_dma_buffer *db[I9100_EHCI_MAX_XFER];
		e=i9100_dma_enable(i9100_dma_native_buffer(n->pool),1);
		for(unsigned i=0;i<I9100_EHCI_MAX_XFER;i++)
			db[i]=i9100_dma_native_buffer(n->data[i]);
		for(unsigned i=0;i<I9100_EHCI_MAX_XFER&&!e;i++)
			e=i9100_dma_enable(db[i],1);
		if(!e){
			struct i9100_ehci_io io;
			memset(&io,0,sizeof(io));
			io.cookie=n;io.lock=core_take;io.unlock=core_drop;
			io.now_ns=ehci_now;io.delay_us=ehci_delay;
			e=i9100_ehci_init(&n->core,enabled,h,&io,
				i9100_dma_native_buffer(n->pool),db,verified);
		}
	}
	if(e){
		/* Same-owner retained failure: a live child registration or
		 * prepared DMA is handed back for explicit close; zero-
		 * resource failures free at once. */
		int retained=n->core.initialized&&
			(n->core.enabled||n->core.host);
		if(retained){*out=n;return e;}
		for(unsigned i=0;i<I9100_EHCI_MAX_XFER;i++)
			if(n->data[i])i9100_dma_native_destroy(&n->data[i]);
		if(n->pool)i9100_dma_native_destroy(&n->pool);
		if(n->parent_hold.owned)i9100_peripheral_native_hold_put(&n->parent_hold);
		__sync_lock_release(&ehci_reserved);n->reserved=0;
		dispose(n);return e;
	}
	*out=n;return 0;
}
static int entry(i9100_ehci_host_native *n,struct i9100_ehci_host **ep)
{
	if(!n||!n->reserved)return I9100_EHCI_ARGUMENT;
	int e=take(n->lifecycle);if(e)return I9100_EHCI_BUSY;
	if(n->core.self!=(uintptr_t)&n->core||!n->core.initialized||
		n->core.io.cookie!=(void *)n)
	{IOLockUnlock(n->lifecycle);return I9100_EHCI_ARGUMENT;}
	*ep=&n->core;return 0;
}
static void leave(i9100_ehci_host_native *n){IOLockUnlock(n->lifecycle);}
int i9100_ehci_host_native_enable(i9100_ehci_host_native *n)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_enable(e);leave(n);return rc;
}
uint8_t *i9100_ehci_host_native_data(i9100_ehci_host_native *n,
	unsigned slot,uint32_t *phys)
{
	struct i9100_ehci_host *e;
	if(entry(n,&e))return 0;
	uint8_t *p=i9100_ehci_data_cpu(e,slot,phys);
	leave(n);return p;
}
uint8_t *i9100_ehci_host_native_payload(i9100_ehci_host_native *n,
	uint64_t token,unsigned *max)
{
	struct i9100_ehci_host *e;
	if(entry(n,&e))return 0;
	uint8_t *p=i9100_ehci_payload(e,token,max);
	leave(n);return p;
}
int i9100_ehci_host_native_next_free(i9100_ehci_host_native *n)
{
	struct i9100_ehci_host *e;int rc;
	if(entry(n,&e))return I9100_EHCI_STATE;
	rc=i9100_ehci_next_free(e);leave(n);return rc;
}
int i9100_ehci_host_native_reserve(i9100_ehci_host_native *n,
	uint64_t *token)
{
	struct i9100_ehci_host *e;int rc;
	if(entry(n,&e))return I9100_EHCI_STATE;
	rc=i9100_ehci_reserve(e,token);leave(n);return rc;
}
int i9100_ehci_host_native_receipt(i9100_ehci_host_native *n,
	unsigned slot,uint64_t *token)
{
	struct i9100_ehci_host *e;uint64_t t;
	if(entry(n,&e))return I9100_EHCI_STATE;
	t=i9100_ehci_receipt(e,slot);leave(n);
	if(!t)return I9100_EHCI_STATE;
	if(token)*token=t;return 0;
}
int i9100_ehci_host_native_control(i9100_ehci_host_native *n,
	unsigned dev,unsigned ep,unsigned mps,const uint8_t setup8[8],
	unsigned data_is_in,unsigned data_len,unsigned timeout_us)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_control(e,dev,ep,mps,setup8,data_is_in,data_len,
		timeout_us);
	leave(n);return rc;
}
int i9100_ehci_host_native_control_on(i9100_ehci_host_native *n,
	uint64_t token,unsigned dev,unsigned ep,unsigned mps,
	const uint8_t setup8[8],unsigned data_is_in,unsigned data_len,
	unsigned timeout_us)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_control_on(e,token,dev,ep,mps,setup8,data_is_in,
		data_len,timeout_us);
	leave(n);return rc;
}
int i9100_ehci_host_native_cancel_on(i9100_ehci_host_native *n,
	uint64_t token)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_cancel_on(e,token);leave(n);return rc;
}
int i9100_ehci_host_native_poll(i9100_ehci_host_native *n)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_poll(e);leave(n);return rc;
}
int i9100_ehci_host_native_cancel(i9100_ehci_host_native *n,unsigned slot)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_cancel(e,slot);leave(n);return rc;
}
int i9100_ehci_host_native_xfer(i9100_ehci_host_native *n,unsigned slot,
	struct i9100_ehci_xsw *out)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_xfer_status(e,slot,out);leave(n);return rc;
}
int i9100_ehci_host_native_collect(i9100_ehci_host_native *n,
	uint64_t token,struct i9100_ehci_xsw *verdict,
	uint8_t *dst,unsigned dstcap,unsigned *dstlen)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_collect(e,token,verdict,dst,dstcap,dstlen);
	leave(n);return rc;
}
int i9100_ehci_host_native_consumer_acquire(i9100_ehci_host_native *n)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_consumer_acquire(e);leave(n);return rc;
}
int i9100_ehci_host_native_consumer_release(i9100_ehci_host_native *n)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_consumer_release(e);leave(n);return rc;
}
struct i9100_ehci_host *i9100_ehci_host_native_core(
	i9100_ehci_host_native *n)
{
	if(!n||!n->reserved)return 0;
	if(n->core.self!=(uintptr_t)&n->core||n->core.io.cookie!=(void *)n)
		return 0;
	return &n->core;
}
/* A real native-lifetime loan for in-process consumers: the borrow
 * pins the object against close/dispose until `unborrow` runs or the
 * borrower's own C-level hold lands.  A dead object refuses the loan
 * BEFORE its raw core is ever touched; a live one counts exactly
 * once per call and is never double-counted or leaked.
 *
 * Counter discipline is a single atomic protocol on ALL three
 * access points: increment and close's observation use the same
 * __sync builtins as release - a lock-held plain store can never
 * overwrite a concurrent CAS release, and a release can never be
 * lost between an observer's load and add. */
int i9100_ehci_host_native_borrow(i9100_ehci_host_native *n)
{
	int e;
	if(!n||!n->reserved)return I9100_EHCI_ARGUMENT;
	e=take(n->lifecycle);if(e)return I9100_EHCI_BUSY;
	if(n->core.self!=(uintptr_t)&n->core||!n->core.initialized||
		n->core.io.cookie!=(void *)n)
	{leave(n);return I9100_EHCI_ARGUMENT;}
	/* lifecycle lock validates the object; the counter itself is
	 * always __sync so a racing release cannot be lost - and a
	 * saturated counter refuses rather than wrapping. */
	if(__sync_fetch_and_add(&n->borrows,0)==~(unsigned)0)
	{leave(n);return I9100_EHCI_BUSY;}
	__sync_add_and_fetch(&n->borrows,1);
	leave(n);return 0;
}
void i9100_ehci_host_native_unborrow(i9100_ehci_host_native *n)
{
	unsigned cur;
	if(!n||!n->reserved)return;
	/* The outstanding loan itself pins the object against free, so
	 * an atomic release needs no lock and can never touch a dead
	 * object.  Paired exactly once per borrow - the CAS refuses to
	 * underflow if that contract is ever broken. */
	for(cur=__sync_fetch_and_add(&n->borrows,0);cur;
		cur=__sync_fetch_and_add(&n->borrows,0))
		if(__sync_val_compare_and_swap(&n->borrows,cur,cur-1)==cur)
			break;
}
int i9100_ehci_host_native_port(i9100_ehci_host_native *n,unsigned port,
	uint32_t *out)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_port_status(e,port,out);leave(n);return rc;
}
int i9100_ehci_host_native_port_reset(i9100_ehci_host_native *n,unsigned port)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_port_reset(e,port);leave(n);return rc;
}
unsigned i9100_ehci_host_native_port_reset_debt(
	i9100_ehci_host_native *n,unsigned port)
{
	struct i9100_ehci_host *e;unsigned d;
	if(entry(n,&e))return 1;
	d=i9100_ehci_port_reset_debt(e,port);leave(n);return d;
}
int i9100_ehci_host_native_port_reset_settle(
	i9100_ehci_host_native *n,unsigned port,unsigned budget_us)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_port_reset_settle(e,port,budget_us);
	leave(n);return rc;
}
int i9100_ehci_host_native_port_reset_budget(i9100_ehci_host_native *n,
	unsigned port,unsigned budget_us)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_port_reset_budget(e,port,budget_us);leave(n);return rc;
}
int i9100_ehci_host_native_status(i9100_ehci_host_native *n,
	struct i9100_ehci_status *out)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_status(e,out);leave(n);return rc;
}
int i9100_ehci_host_native_ep_open(i9100_ehci_host_native *n,
	uint64_t dev_key,unsigned dev_gen,unsigned dev,unsigned ep,
	unsigned dir,unsigned mps,uintptr_t owner,uint64_t *handle)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_ep_open(e,dev_key,dev_gen,dev,ep,dir,mps,owner,
		handle);
	leave(n);return rc;
}
int i9100_ehci_host_native_ep_status(i9100_ehci_host_native *n,
	uint64_t handle,struct i9100_ehci_ep_status *out)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_ep_status(e,handle,out);leave(n);return rc;
}
int i9100_ehci_host_native_ep_invalidate(i9100_ehci_host_native *n,
	uint64_t dev_key)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_ep_invalidate(e,dev_key);leave(n);return rc;
}
int i9100_ehci_host_native_ep_close(i9100_ehci_host_native *n,
	uint64_t handle,uintptr_t owner)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_ep_close(e,handle,owner);leave(n);return rc;
}
int i9100_ehci_host_native_bulk_on(i9100_ehci_host_native *n,
	uint64_t receipt,uint64_t ep_handle,unsigned data_len,
	unsigned flags,unsigned timeout_us)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_bulk_on(e,receipt,ep_handle,data_len,flags,
		timeout_us);
	leave(n);return rc;
}
int i9100_ehci_host_native_ep_clear_halt(i9100_ehci_host_native *n,
	uint64_t receipt,uint64_t ep_handle,unsigned timeout_us)
{
	struct i9100_ehci_host *e;int rc=entry(n,&e);if(rc)return rc;
	rc=i9100_ehci_ep_clear_halt(e,receipt,ep_handle,timeout_us);
	leave(n);return rc;
}
int i9100_ehci_host_native_close(i9100_ehci_host_native **owner)
{
	if(!owner||!*owner)return I9100_EHCI_ARGUMENT;
	i9100_ehci_host_native *n=*owner;
	if(!n->reserved||take(n->lifecycle))return I9100_EHCI_BUSY;
	if(n->core.self!=(uintptr_t)&n->core)
	{leave(n);return I9100_EHCI_ARGUMENT;}
	if(__sync_fetch_and_add(&n->borrows,0))
	{leave(n);return I9100_EHCI_BUSY;}
	int e=i9100_ehci_close(&n->core);
	if(e){leave(n);return e;}
	if(n->core.initialized||!n->core.closed)
	{leave(n);return I9100_EHCI_STATE;}
	/* Engine still provably idle -> guard-complete handback; only
	 * then may the native allocations die.  engine_cookie outlives
	 * the core close until destroy() returns. */
	for(unsigned i=0;i<I9100_EHCI_MAX_XFER;i++)
		if(n->data[i]){e=i9100_dma_native_destroy(&n->data[i]);
			if(e){leave(n);return e;}}
	if(n->pool){e=i9100_dma_native_destroy(&n->pool);
		if(e){leave(n);return e;}}
	if(n->parent_hold.owned){
		e=i9100_peripheral_native_hold_put(&n->parent_hold);
		if(e){leave(n);return e;}
	}
	leave(n);
	__sync_lock_release(&ehci_reserved);n->reserved=0;
	dispose(n);*owner=0;return 0;
}
