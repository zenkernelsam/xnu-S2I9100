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
	IOLock *lock;
	volatile uint32_t *cmu;          /* mapped 0x10030000 block */
	IOMemoryDescriptor *memory;IOMemoryMap *mapping;
	struct i9100_usb_phy_root root;
	struct i9100_usb_phy_actor cdc,hsic;
	volatile unsigned irq_borrowed;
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
static int nlock(void *p)
{
	i9100_usb_phy_shared_native *n=(i9100_usb_phy_shared_native *)p;
	return ml_get_interrupts_enabled()&&IOLockTryLock(n->lock)?0:-1;
}
static void nunlock(void *p)
{IOLockUnlock(((i9100_usb_phy_shared_native *)p)->lock);}
static uint64_t nnow(void *)
{uint64_t n=0;absolutetime_to_nanoseconds(mach_absolute_time(),&n);return n;}
static uint32_t ngate_rd(void *p,unsigned w)
{
	i9100_usb_phy_shared_native *n=(i9100_usb_phy_shared_native *)p;
	OSSynchronizeIO();
	uint32_t v=n->cmu[UPHY_FSYS_OFF/4U];
	OSSynchronizeIO();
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
	n->lock=IOLockAlloc();
	int e=!n->lock?I9100_HSIC_IO:0;
	if(!e)e=i9100_peripheral_native_hold_get(parent,&n->parent_hold)?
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
			n,nlock,nunlock,nnow,ngate_rd,ngate_set};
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
		if(n->lock)IOLockFree(n->lock);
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
/* IRQ read-only admission: counts recorded borrowers only - it never
 * arms, masks or touches GIC state.  The res cookie is the ACTOR; the
 * adapter is recovered through the registered root's io cookie. */
static int irq_use(void *a)
{
	const struct i9100_usb_phy_actor *t=
		(const struct i9100_usb_phy_actor *)a;
	if(!t||t->self!=(uintptr_t)t||!t->root)return I9100_HSIC_OWNER;
	struct i9100_usb_phy_root *r=(struct i9100_usb_phy_root *)t->root;
	i9100_usb_phy_shared_native *n=
		(i9100_usb_phy_shared_native *)r->io.cookie;
	return n->irq_borrowed?I9100_HSIC_BUSY:0;
}
void i9100_usb_phy_shared_native_hsic_res(i9100_usb_phy_shared_native *n,
	struct i9100_hsic_host_res *res)
{
	if(!n||!res)return;
	memset(res,0,sizeof(*res));
	res->shared=&uphy_hsic_ops;res->shared_cookie=&n->hsic;
	res->clock_acquire=clk_acq;res->clock_check=clk_chk;
	res->clock_release=clk_rel;
	res->irq_in_use=irq_use;res->cookie=&n->hsic;
	res->phy_acquire=phy_acq;res->phy_check=phy_chk;
	res->phy_release=phy_rel;res->phy_cookie=&n->hsic;
}
void i9100_usb_phy_shared_native_cdc(i9100_usb_phy_shared_native *n,
	const struct i9100_usb_phy_ops **txn,
	const struct i9100_usb_phy_clock_ops **clk,void **actor)
{
	if(txn)*txn=&i9100_usb_phy_shared_txn;
	if(clk)*clk=&i9100_usb_phy_shared_clk;
	if(actor)*actor=n?&n->cdc:0;
}
void i9100_usb_phy_shared_native_irq_borrow(i9100_usb_phy_shared_native *n,
	int borrowed)
{
	if(!n)return;
	if(borrowed)__sync_add_and_fetch(&n->irq_borrowed,1);
	else if(n->irq_borrowed)__sync_sub_and_fetch(&n->irq_borrowed,1);
}
struct i9100_usb_phy_root *i9100_usb_phy_shared_native_root(
	i9100_usb_phy_shared_native *n)
{return n?&n->root:0;}
int i9100_usb_phy_shared_native_close(i9100_usb_phy_shared_native **np)
{
	if(!np||!*np)return I9100_HSIC_ARGUMENT;
	i9100_usb_phy_shared_native *n=*np;
	/* First close marks the root closing (refuses new children and
	 * transactions) and reports BUSY while anything is live - that
	 * first refusal is expected because our own actors still exist;
	 * they are deleted before the second, decisive close. */
	(void)i9100_usb_phy_root_close(&n->root);
	if(n->cdc.live)(void)i9100_usb_phy_actor_del(&n->root,&n->cdc);
	if(n->hsic.live)(void)i9100_usb_phy_actor_del(&n->root,&n->hsic);
	int e=i9100_usb_phy_root_close(&n->root);
	if(e)return e; /* foreign holds/transactions live: retain all */
	if(n->mapping)n->mapping->release();
	if(n->memory)n->memory->release();
	if(n->lock)IOLockFree(n->lock);
	if(n->parent_hold.owned)i9100_peripheral_native_hold_put(&n->parent_hold);
	__sync_lock_release(&uphy_reserved);n->reserved=0;
	IOFree(n,sizeof(*n));*np=0;return 0;
}
