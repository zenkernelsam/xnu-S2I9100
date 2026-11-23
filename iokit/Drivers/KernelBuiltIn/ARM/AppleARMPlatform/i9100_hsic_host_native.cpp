/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_hsic_host_native.h"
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
struct i9100_hsic_host_native {
	i9100_peripheral_native *parent;
	i9100_native_parent_hold parent_hold;
	IOLock *lifecycle,*core_lock;
	struct i9100_hsic_host host;
	struct i9100_hsic_host_res res;
	volatile uint8_t *regs[I9100_HSIC_WCOUNT];
	IOMemoryDescriptor *memory[I9100_HSIC_WCOUNT];
	IOMemoryMap *mapping[I9100_HSIC_WCOUNT];
	uint32_t reserved;
};
static volatile uint32_t hsic_host_reserved;
static int take(IOLock *l){return l&&ml_get_interrupts_enabled()&&IOLockTryLock(l)?0:-1;}
static int core_take(void *p){return take(((i9100_hsic_host_native *)p)->core_lock);}
static void core_drop(void *p){IOLockUnlock(((i9100_hsic_host_native *)p)->core_lock);}
/* res callbacks take res->cookie, not the io cookie - adapt. */
static int res_clk_acq(void *p){i9100_hsic_host_native *n=(i9100_hsic_host_native *)p;return n->res.clock_acquire(n->res.cookie);}
static int res_clk_chk(void *p){i9100_hsic_host_native *n=(i9100_hsic_host_native *)p;return n->res.clock_check(n->res.cookie);}
static int res_clk_rel(void *p){i9100_hsic_host_native *n=(i9100_hsic_host_native *)p;return n->res.clock_release(n->res.cookie);}
static int res_irq_use(void *p){i9100_hsic_host_native *n=(i9100_hsic_host_native *)p;return n->res.irq_in_use(n->res.cookie);}
/* PHY-access clock callbacks take res->phy_cookie (a different provider
 * than the usbhost gate - usbotg is shared with the CDC device path). */
static int res_phy_acq(void *p){i9100_hsic_host_native *n=(i9100_hsic_host_native *)p;return n->res.phy_acquire(n->res.phy_cookie);}
static int res_phy_chk(void *p){i9100_hsic_host_native *n=(i9100_hsic_host_native *)p;return n->res.phy_check(n->res.phy_cookie);}
static int res_phy_rel(void *p){i9100_hsic_host_native *n=(i9100_hsic_host_native *)p;return n->res.phy_release(n->res.phy_cookie);}
/* Peer-domain fact: usbotg refs held by actors OTHER than this host. */
static int res_phy_refs(void *p){i9100_hsic_host_native *n=(i9100_hsic_host_native *)p;return n->res.phy_refs?n->res.phy_refs(n->res.phy_cookie):I9100_HSIC_NOT_READY;}
static uint64_t hsic_now(void *)
{uint64_t n=0;absolutetime_to_nanoseconds(mach_absolute_time(),&n);return n;}
static void hsic_delay(void *,unsigned us){IODelay(us);}
static uint32_t hsic_rd(void *p,unsigned w,unsigned off)
{
	i9100_hsic_host_native *n=(i9100_hsic_host_native *)p;
	if(w>=I9100_HSIC_WCOUNT||!n->regs[w])return 0;
	OSSynchronizeIO();
	uint32_t v=*(volatile uint32_t *)(n->regs[w]+off);
	OSSynchronizeIO();
	return v;
}
static void hsic_wr(void *p,unsigned w,unsigned off,uint32_t v)
{
	i9100_hsic_host_native *n=(i9100_hsic_host_native *)p;
	if(w>=I9100_HSIC_WCOUNT||!n->regs[w])return;
	OSSynchronizeIO();
	*(volatile uint32_t *)(n->regs[w]+off)=v;
	OSSynchronizeIO();
}
static void dispose(i9100_hsic_host_native *n)
{
	for(unsigned w=0;w<I9100_HSIC_WCOUNT;w++){
		if(n->mapping[w])n->mapping[w]->release();
		if(n->memory[w])n->memory[w]->release();
	}
	if(n->lifecycle)IOLockFree(n->lifecycle);
	if(n->core_lock)IOLockFree(n->core_lock);
	IOFree(n,sizeof(*n));
}
static int map_one(i9100_hsic_host_native *n,unsigned w,uint32_t pa,uint32_t bytes)
{
	n->memory[w]=IOMemoryDescriptor::withPhysicalAddress(pa,bytes,
		kIODirectionInOut);
	if(!n->memory[w])return -1;
	n->mapping[w]=n->memory[w]->map(kIOMapInhibitCache);
	n->regs[w]=n->mapping[w]?(volatile uint8_t *)n->mapping[w]->getAddress():0;
	return n->regs[w]?0:-1;
}
int i9100_hsic_host_native_open(int enabled,i9100_peripheral_native *parent,
	int verified,const struct i9100_hsic_host_maps *maps,
	const struct i9100_hsic_host_res *res,
	i9100_hsic_host_native **out)
{
	if(!out)return I9100_HSIC_ARGUMENT;
	if(*out)return I9100_HSIC_BUSY;
	if(enabled!=1||!parent||verified!=1)
		return enabled!=1?I9100_HSIC_DISABLED:I9100_HSIC_ARGUMENT;
	if(!ml_get_interrupts_enabled())return I9100_HSIC_BUSY;
	if(__sync_lock_test_and_set(&hsic_host_reserved,1))return I9100_HSIC_BUSY;
	i9100_hsic_host_native *n=(i9100_hsic_host_native *)IOMalloc(sizeof(*n));
	if(!n){__sync_lock_release(&hsic_host_reserved);return I9100_HSIC_IO;}
	memset(n,0,sizeof(*n));n->parent=parent;n->reserved=1;
	n->lifecycle=IOLockAlloc();n->core_lock=IOLockAlloc();
	int e=0;
	if(!n->lifecycle||!n->core_lock)e=I9100_HSIC_IO;
	if(!e)e=i9100_peripheral_native_hold_get(parent,&n->parent_hold)?
		I9100_HSIC_IO:0;
	if(!e){
		if(maps){
			n->regs[I9100_HSIC_EHCI]=(volatile uint8_t *)maps->ehci;
			n->regs[I9100_HSIC_PHY]=(volatile uint8_t *)maps->phy;
			n->regs[I9100_HSIC_PMU]=(volatile uint8_t *)maps->pmu;
			n->regs[I9100_HSIC_GPIO2]=(volatile uint8_t *)maps->gpio2;
		}else{
			static const uint32_t pa[I9100_HSIC_WCOUNT]={
				I9100_HSIC_EHCI_PA,I9100_HSIC_PHY_PA,
				I9100_HSIC_PMU_PA,I9100_HSIC_GPIO2_PA};
			static const uint32_t sz[I9100_HSIC_WCOUNT]={4096U,4096U,4096U,4096U};
			for(unsigned w=0;w<I9100_HSIC_WCOUNT&&!e;w++)
				if(map_one(n,w,pa[w],sz[w]))e=I9100_HSIC_IO;
		}
		if(!e){
			for(unsigned w=0;w<I9100_HSIC_WCOUNT;w++)
				if(!n->regs[w])e=I9100_HSIC_IO;
		}
	}
	if(!e){
		struct i9100_hsic_host_io io;
		memset(&io,0,sizeof(io));
		io.cookie=n;io.lock=core_take;io.unlock=core_drop;
		io.now_ns=hsic_now;io.delay_us=hsic_delay;
		io.read32=hsic_rd;io.write32=hsic_wr;
		if(res){
			n->res=*res;
			io.shared=res->shared;io.shared_cookie=res->shared_cookie;
			if(res->clock_acquire)io.clock_acquire=res_clk_acq;
			if(res->clock_check)io.clock_check=res_clk_chk;
			if(res->clock_release)io.clock_release=res_clk_rel;
			if(res->irq_in_use)io.irq_in_use=res_irq_use;
			if(res->phy_acquire)io.phy_acquire=res_phy_acq;
			if(res->phy_check)io.phy_check=res_phy_chk;
			if(res->phy_release)io.phy_release=res_phy_rel;
			if(res->phy_refs)io.phy_refs=res_phy_refs;
		}
		/* Missing provider members are not patched over: the core's
		 * qualification gate reports NOT_READY before any register
		 * access instead of pretending a private lock exists. */
		e=i9100_hsic_host_init(&n->host,1,&io,verified);
	}
	if(e){
		/* Partial-open retention mirrors the CP adapter: a live core
		 * holding clock/provider resources is handed back for explicit
		 * same-owner close; zero-resource failures free at once. */
		int retained=n->host.initialized&&
			(n->host.configured||n->host.clock_held||n->host.phy_held||
			 n->host.lease.active);
		if(retained){*out=n;return e;}
		if(n->parent_hold.owned)i9100_peripheral_native_hold_put(&n->parent_hold);
		__sync_lock_release(&hsic_host_reserved);n->reserved=0;
		dispose(n);return e;
	}
	*out=n;return 0;
}
static int entry(i9100_hsic_host_native *n,struct i9100_hsic_host **hp)
{
	if(!n||!n->reserved)return I9100_HSIC_ARGUMENT;
	int e=take(n->lifecycle);if(e)return I9100_HSIC_BUSY;
	if(n->host.self!=(uintptr_t)&n->host||!n->host.initialized||
		n->host.io.cookie!=(void *)n)
	{IOLockUnlock(n->lifecycle);return I9100_HSIC_ARGUMENT;}
	*hp=&n->host;return 0;
}
static void leave(i9100_hsic_host_native *n){IOLockUnlock(n->lifecycle);}
int i9100_hsic_host_native_enable(i9100_hsic_host_native *n)
{
	struct i9100_hsic_host *h;int e=entry(n,&h);if(e)return e;
	e=i9100_hsic_host_enable(h);leave(n);return e;
}
int i9100_hsic_host_native_status(i9100_hsic_host_native *n,
	struct i9100_hsic_host_status *out)
{
	struct i9100_hsic_host *h;int e=entry(n,&h);if(e)return e;
	e=i9100_hsic_host_status(h,out);leave(n);return e;
}
struct i9100_hsic_host *i9100_hsic_host_native_core(i9100_hsic_host_native *n)
{
	if(!n||!n->reserved)return 0;
	if(n->host.self!=(uintptr_t)&n->host||!n->host.initialized)return 0;
	return &n->host;
}
int i9100_hsic_host_native_close(i9100_hsic_host_native **owner)
{
	if(!owner||!*owner)return I9100_HSIC_ARGUMENT;
	i9100_hsic_host_native *n=*owner;
	if(!n->reserved||take(n->lifecycle))return I9100_HSIC_BUSY;
	if(n->host.self!=(uintptr_t)&n->host||!n->host.initialized)
	{leave(n);return I9100_HSIC_ARGUMENT;}
	int e=i9100_hsic_host_close(&n->host);
	if(e){leave(n);return e;}
	/* Success only when the core provably holds nothing: no live
	 * configuration, no clock/phy/lease, no unrestored fields, no init. */
	if(n->host.configured||n->host.clock_held||n->host.phy_held||
		n->host.lease.active||n->host.modified||
		n->host.initialized||!n->host.closed)
	{leave(n);return I9100_HSIC_STATE;}
	if(n->parent_hold.owned){
		e=i9100_peripheral_native_hold_put(&n->parent_hold);
		if(e){leave(n);return e;}
	}
	leave(n);
	__sync_lock_release(&hsic_host_reserved);n->reserved=0;
	dispose(n);*owner=0;return 0;
}
