/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_usb_phy_shared_native.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <machine/machine_routines.h>
#include <string.h>
#undef mach_absolute_time
#undef absolutetime_to_nanoseconds
extern "C" {
#include <mach/mach_time.h>
void absolutetime_to_nanoseconds(uint64_t,uint64_t *);
}
struct i9100_usb_phy_shared_native {
	i9100_peripheral_native *parent;
	i9100_native_parent_hold parent_hold;
	volatile unsigned nlock_held;    /* CAS try-lock flag */
	volatile uint32_t *cmu;          /* mapped 0x10030000 block */
	IOMemoryDescriptor *memory;IOMemoryMap *mapping;
	struct i9100_usb_phy_root root;
	struct i9100_usb_phy_actor cdc,hsic;
	/* Exact export leases: one live export each, the exported object
	 * (res pointer / caller's actor slot) is the owner token; every
	 * get/put/close is serialized by export_gate. */
	volatile unsigned export_gate,export_closing;
	struct {
		volatile unsigned active,generation;
		volatile uintptr_t holder;
	} hsic_x,cdc_x;
	volatile unsigned cdc_retire;   /* deferred retire request */
	volatile uintptr_t irq_borrow_owner;
	volatile uintptr_t irq_status_owner; /* binder cookie */
	int (*irq_status)(void *cookie); void *irq_cookie;
	uint32_t reserved;
};
static volatile uint32_t uphy_reserved;
/* CMU CLKGATE_IP_FSYS cell: vendor clock-exynos4.c 0x0C940,
 * bit12 usbhost, bit13 usbotg.  Only the requested bit is written;
 * every other CMU bit is preserved by RMW. */
#define UPHY_CMU_PA	0x10030000U
#define UPHY_FSYS_OFF	0x0C940U
static unsigned uphy_bit(unsigned w)
{return w==I9100_UPHY_CLK_USBHOST?12U:13U;}
/* Single-attempt CAS: works with interrupts masked (CDC/MCT paths),
 * never sleeps and never spins - a contended caller just sees BUSY. */
static int nlock(void *p)
{
	i9100_usb_phy_shared_native *n=(i9100_usb_phy_shared_native *)p;
	return __sync_bool_compare_and_swap(&n->nlock_held,0U,1U)?0:-1;
}
static void nunlock(void *p)
{__sync_lock_release(&((i9100_usb_phy_shared_native *)p)->nlock_held);}
static uint64_t nnow(void *)
{uint64_t n=0;absolutetime_to_nanoseconds(mach_absolute_time(),&n);return n;}
static uint32_t ngate_rd(void *p,unsigned w)
{
	i9100_usb_phy_shared_native *n=(i9100_usb_phy_shared_native *)p;
	OSSynchronizeIO();
	uint32_t v=n->cmu[UPHY_FSYS_OFF/4U];
	OSSynchronizeIO();
	/* An all-ones word is a faulted/unreachable cell, never a proven
	 * "on": report it as unreadable per the io contract. */
	if(v==0xffffffffU)return 2U;
	return (v>>uphy_bit(w))&1U;
}
static void ngate_set(void *p,unsigned w,unsigned on)
{
	i9100_usb_phy_shared_native *n=(i9100_usb_phy_shared_native *)p;
	volatile uint32_t *cell=&n->cmu[UPHY_FSYS_OFF/4U];
	OSSynchronizeIO();
	uint32_t v=*cell;
	if(on)v|=1U<<uphy_bit(w);else v&=~(1U<<uphy_bit(w));
	*cell=v;OSSynchronizeIO();
}
int i9100_usb_phy_shared_native_open(int enabled,
	i9100_peripheral_native *parent,int verified,void *cmu_window,
	i9100_usb_phy_shared_native **out)
{
	if(!out)return I9100_HSIC_ARGUMENT;
	if(*out)return I9100_HSIC_BUSY;
	if(enabled!=1||!parent||verified!=1)
		return enabled!=1?I9100_HSIC_DISABLED:I9100_HSIC_ARGUMENT;
	if(!ml_get_interrupts_enabled())return I9100_HSIC_BUSY;
	if(__sync_lock_test_and_set(&uphy_reserved,1))return I9100_HSIC_BUSY;
	i9100_usb_phy_shared_native *n=
		(i9100_usb_phy_shared_native *)IOMalloc(sizeof(*n));
	if(!n){__sync_lock_release(&uphy_reserved);return I9100_HSIC_IO;}
	memset(n,0,sizeof(*n));n->parent=parent;n->reserved=1;
	int e=i9100_peripheral_native_hold_get(parent,&n->parent_hold)?
		I9100_HSIC_IO:0;
	if(!e){
		if(cmu_window)n->cmu=(volatile uint32_t *)cmu_window;
		else{
			n->memory=IOMemoryDescriptor::withPhysicalAddress(
				UPHY_CMU_PA,UPHY_FSYS_OFF+4U,kIODirectionInOut);
			if(n->memory)
				n->mapping=n->memory->map(kIOMapInhibitCache);
			n->cmu=n->mapping?
				(volatile uint32_t *)n->mapping->getAddress():0;
		}
		if(!n->cmu)e=I9100_HSIC_IO;
	}
	if(!e){
		struct i9100_usb_phy_root_io io={
			n,nlock,nunlock,nnow,ngate_rd,ngate_set,0};
		e=i9100_usb_phy_root_init(&n->root,&io);
	}
	if(!e)e=i9100_usb_phy_actor_add(&n->root,I9100_UPHY_CLIENT_CDC,
		(uintptr_t)n,&n->cdc);
	if(!e)e=i9100_usb_phy_actor_add(&n->root,I9100_UPHY_CLIENT_HSIC,
		(uintptr_t)n+1U,&n->hsic);
	if(e){
		if(n->root.live){
			struct i9100_usb_phy_root *r=&n->root;
			if(n->cdc.live)(void)i9100_usb_phy_actor_del(r,&n->cdc);
			if(n->hsic.live)(void)i9100_usb_phy_actor_del(r,&n->hsic);
			(void)i9100_usb_phy_root_close(r);
		}
		if(n->mapping)n->mapping->release();
		if(n->memory)n->memory->release();
		if(n->parent_hold.owned)
			i9100_peripheral_native_hold_put(&n->parent_hold);
		__sync_lock_release(&uphy_reserved);n->reserved=0;
		IOFree(n,sizeof(*n));return e;
	}
	*out=n;return 0;
}
/* ---- HSIC production resource bridge ----------------------------- */
/* The HSIC lease ABI is field-identical to the provider lease; the
 * thunk converts only the C type.  Actor identity = &n->hsic (the
 * provider-registered participant slot). */
static int sh_claim(void *a,struct i9100_hsic_shared_lease *s)
{return i9100_usb_phy_shared_txn.claim(a,(struct i9100_usb_phy_lease *)s);}
static int sh_validate(void *a,const struct i9100_hsic_shared_lease *s)
{return i9100_usb_phy_shared_txn.validate(a,
	(const struct i9100_usb_phy_lease *)s);}
static int sh_release(void *a,struct i9100_hsic_shared_lease *s)
{return i9100_usb_phy_shared_txn.release(a,(struct i9100_usb_phy_lease *)s);}
static const struct i9100_hsic_shared_ops uphy_hsic_ops={
	sh_claim,sh_validate,sh_release};
static int clk_acq(void *a)
{return i9100_usb_phy_shared_clk.acquire(a,I9100_UPHY_CLK_USBHOST);}
static int clk_chk(void *a)
{return i9100_usb_phy_shared_clk.check(a,I9100_UPHY_CLK_USBHOST);}
static int clk_rel(void *a)
{return i9100_usb_phy_shared_clk.release(a,I9100_UPHY_CLK_USBHOST);}
static int phy_acq(void *a)
{return i9100_usb_phy_shared_clk.acquire(a,I9100_UPHY_CLK_USBOTG);}
static int phy_chk(void *a)
{return i9100_usb_phy_shared_clk.check(a,I9100_UPHY_CLK_USBOTG);}
static int phy_rel(void *a)
{return i9100_usb_phy_shared_clk.release(a,I9100_UPHY_CLK_USBOTG);}
/* usbotg refs held by actors OTHER than the caller - the real "a peer
 * CDC device is running on the shared PHY" count the common-CLKSEL
 * admission needs; our own access hold is already subtracted. */
static int phy_refs(void *a)
{return i9100_usb_phy_shared_clk.refs(a,I9100_UPHY_CLK_USBOTG);}
/* Export gate: a CAS flag serializing every export/put/close step so a
 * new export cannot slip between "check holders" and "mark closing".
 * Retire requests raised by the lockless .inc detach hook are serviced
 * inside this gate, never by dereferencing a possibly-freed binding. */
static int export_take(i9100_usb_phy_shared_native *n)
{return __sync_bool_compare_and_swap(&n->export_gate,0U,1U)?0:-1;}
static void export_give(i9100_usb_phy_shared_native *n)
{__sync_lock_release(&n->export_gate);}
static void export_service(i9100_usb_phy_shared_native *n)
{	/* Callers hold export_gate. */
	if(n->cdc_retire){n->cdc_x.active=0;n->cdc_x.holder=0;n->cdc_retire=0;}
}
/* IRQ read-only admission: prefers the real GIC/registry line status
 * injected at open; without bound admission evidence it answers
 * NOT_READY rather than claiming silence; a negative callback code is
 * propagated verbatim instead of being remapped.  A recorded borrower
 * still reports BUSY first.  The res cookie is the ACTOR; the adapter
 * is recovered through the registered root's io cookie. */
static int irq_use(void *a)
{
	const struct i9100_usb_phy_actor *t=
		(const struct i9100_usb_phy_actor *)a;
	if(!t||t->self!=(uintptr_t)t||!t->root)return I9100_HSIC_OWNER;
	struct i9100_usb_phy_root *r=(struct i9100_usb_phy_root *)t->root;
	i9100_usb_phy_shared_native *n=
		(i9100_usb_phy_shared_native *)r->io.cookie;
	if(n->irq_borrow_owner)return I9100_HSIC_BUSY;
	if(!n->irq_status)return I9100_HSIC_NOT_READY;
	{
		int s=n->irq_status(n->irq_cookie);
		if(s<0)return s; /* propagate the exact readback fault */
		return s?I9100_HSIC_BUSY:0;
	}
}
int i9100_usb_phy_shared_native_hsic_res(i9100_usb_phy_shared_native *n,
	struct i9100_hsic_host_res *res)
{
	int e;
	struct i9100_hsic_host_res staged;
	if(!n||!res)return I9100_HSIC_ARGUMENT;
	if(export_take(n))return I9100_HSIC_BUSY;
	export_service(n);
	e=I9100_HSIC_BUSY;
	/* Qualify first, publish last: a repeated/closing export answers
	 * BUSY without touching the caller's still-live res. */
	if(n->export_closing||n->hsic_x.active)goto out;
	memset(&staged,0,sizeof(staged));
	staged.shared=&uphy_hsic_ops;staged.shared_cookie=&n->hsic;
	staged.clock_acquire=clk_acq;staged.clock_check=clk_chk;
	staged.clock_release=clk_rel;
	staged.irq_in_use=irq_use;staged.cookie=&n->hsic;
	staged.phy_acquire=phy_acq;staged.phy_check=phy_chk;
	staged.phy_release=phy_rel;staged.phy_refs=phy_refs;
	staged.phy_cookie=&n->hsic;
	/* The exported res borrows the HSIC actor under an exact export
	 * lease: the res pointer itself is the owner token. */
	n->hsic_x.holder=(uintptr_t)res;n->hsic_x.active=1;
	n->hsic_x.generation++;
	*res=staged;e=0;
out:
	export_give(n);return e;
}
/* Return contract for hsic_res: hand back the EXACT exported res once
 * the host context is fully torn down.  A wrong, copied or stale token
 * is refused OWNER - it cannot retire someone else's borrow. */
int i9100_usb_phy_shared_native_hsic_put(i9100_usb_phy_shared_native *n,
	struct i9100_hsic_host_res *res)
{
	int e;
	if(!n||!res)return I9100_HSIC_ARGUMENT;
	if(export_take(n))return I9100_HSIC_BUSY;
	export_service(n);
	e=I9100_HSIC_OWNER;
	if(n->hsic_x.active&&n->hsic_x.holder==(uintptr_t)res)
		{n->hsic_x.active=0;n->hsic_x.holder=0;e=0;}
	export_give(n);return e;
}
/* CDC attach/detach lifecycle reported through the .inc bind hooks.
 * cdc_bound only names the adapter that owns the live CDC export; the
 * lockless detached hook raises a retire REQUEST which is serviced at
 * the next gated operation, so the hook itself never needs the export
 * gate and can never touch a freed provider. */
static i9100_usb_phy_shared_native *cdc_bound;
static void uphy_cdc_attached(void){if(cdc_bound)cdc_bound->cdc_retire=0;}
static void uphy_cdc_detached(void)
{if(cdc_bound){cdc_bound->cdc_retire=1;cdc_bound=0;}}
int i9100_usb_phy_shared_native_cdc(i9100_usb_phy_shared_native *n,
	const struct i9100_usb_phy_ops **txn,
	const struct i9100_usb_phy_clock_ops **clk,void **actor)
{
	int e;
	if(!n||!actor)return I9100_HSIC_ARGUMENT;
	if(export_take(n))return I9100_HSIC_BUSY;
	export_service(n);
	e=I9100_HSIC_BUSY;
	/* Same publish-last contract as hsic_res: BUSY/error never writes
	 * the caller's txn/clk/actor outputs. */
	if(n->export_closing||n->cdc_x.active)goto out;
	if(txn)*txn=&i9100_usb_phy_shared_txn;
	if(clk)*clk=&i9100_usb_phy_shared_clk;
	*actor=&n->cdc;
	/* The caller's actor slot address is the owner token: cdc_put must
	 * present the same address to retire this exact export. */
	n->cdc_x.holder=(uintptr_t)actor;n->cdc_x.active=1;
	n->cdc_x.generation++;cdc_bound=n;e=0;
out:
	export_give(n);return e;
}
/* Lifecycle hooks for the .inc i9100_usb_phy_bind_hooks glue. */
void i9100_usb_phy_shared_native_cdc_hooks(void (**a)(void),void (**d)(void))
{if(a)*a=uphy_cdc_attached;if(d)*d=uphy_cdc_detached;}
/* Explicit retire when the CDC context is torn down without the .inc
 * detach running (e.g. glue-level unbind): requires the owner token. */
int i9100_usb_phy_shared_native_cdc_put(i9100_usb_phy_shared_native *n,
	void **actor)
{
	int e;
	if(!n||!actor)return I9100_HSIC_ARGUMENT;
	if(export_take(n))return I9100_HSIC_BUSY;
	export_service(n);
	e=I9100_HSIC_OWNER;
	if(n->cdc_x.active&&n->cdc_x.holder==(uintptr_t)actor)
		{n->cdc_x.active=0;n->cdc_x.holder=0;
		if(cdc_bound==n)cdc_bound=0;e=0;}
	export_give(n);return e;
}
int i9100_usb_phy_shared_native_irq_borrow(i9100_usb_phy_shared_native *n,
	uintptr_t owner)
{
	if(!n||!owner)return I9100_HSIC_ARGUMENT;
	return __sync_bool_compare_and_swap(&n->irq_borrow_owner,
		(uintptr_t)0,owner)?0:I9100_HSIC_BUSY;
}
int i9100_usb_phy_shared_native_irq_unborrow(i9100_usb_phy_shared_native *n,
	uintptr_t owner)
{
	if(!n||!owner)return I9100_HSIC_ARGUMENT;
	return __sync_bool_compare_and_swap(&n->irq_borrow_owner,
		owner,(uintptr_t)0)?0:I9100_HSIC_OWNER;
}
struct i9100_usb_phy_root *i9100_usb_phy_shared_native_root(
	i9100_usb_phy_shared_native *n)
{return n?&n->root:0;}
/* Optional production IRQ admission: a real read-only GIC/registry
 * status for the EHCI line (0 quiet, >0 busy/foreign, <0 unreadable).
 * Until bound, irq_in_use reports NOT_READY - never fake silence.
 * Unbinding requires the binding cookie and is refused while a
 * borrower holds the line. */
int i9100_usb_phy_shared_native_irq_status(i9100_usb_phy_shared_native *n,
	int (*status)(void *cookie),void *cookie)
{
	if(!n)return I9100_HSIC_ARGUMENT;
	if(!status){
		if(n->irq_borrow_owner)return I9100_HSIC_BUSY;
		if(n->irq_status&&n->irq_status_owner!=(uintptr_t)cookie)
			return I9100_HSIC_OWNER;
		n->irq_status=0;n->irq_cookie=0;n->irq_status_owner=0;
		return 0;
	}
	n->irq_status=status;n->irq_cookie=cookie;
	n->irq_status_owner=(uintptr_t)cookie;
	return 0;
}
int i9100_usb_phy_shared_native_close(i9100_usb_phy_shared_native **np)
{
	int e;
	if(!np||!*np)return I9100_HSIC_ARGUMENT;
	i9100_usb_phy_shared_native *n=*np;
	/* The export barrier latches FIRST: no new res/CDC export can slip
	 * in while the old holders are rechecked.  A pending cdc retire
	 * request is serviced inside the same gate. */
	if(export_take(n))return I9100_HSIC_BUSY;
	n->export_closing=1;
	export_service(n);
	if(n->hsic_x.active||n->cdc_x.active){
		export_give(n);return I9100_HSIC_BUSY;
	}
	export_give(n);
	/* First close marks the root closing (refuses new children and
	 * transactions) and reports BUSY while anything is live - that
	 * first refusal is expected because our own actors still exist;
	 * they are deleted before the second, decisive close. */
	(void)i9100_usb_phy_root_close(&n->root);
	if(n->cdc.live)(void)i9100_usb_phy_actor_del(&n->root,&n->cdc);
	if(n->hsic.live)(void)i9100_usb_phy_actor_del(&n->root,&n->hsic);
	e=i9100_usb_phy_root_close(&n->root);
	if(e)return e; /* foreign holds/transactions live: retain all */
	if(n->mapping)n->mapping->release();
	if(n->memory)n->memory->release();
	if(n->parent_hold.owned)i9100_peripheral_native_hold_put(&n->parent_hold);
	__sync_lock_release(&uphy_reserved);n->reserved=0;
	IOFree(n,sizeof(*n));*np=0;return 0;
}
