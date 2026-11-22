/* SPDX-License-Identifier: BSD-2-Clause */
/* Native adapter scenarios: real parent hold + real map() path (model
 * IOMemoryDescriptor), explicit resource struct (shared provider + CMU
 * usbhost gate + IRQ probe through the facade model), close barrier with
 * HCHalted proof, foreign-drift refusal with resource retention, held-
 * lease cleanup retry and single-instance semantics. */
#include "i9100_hsic_host_native.h"
#include "i9100_native_parent_model.h"
#include "i9100_hsic_host_facade.h"

static struct i9100_hsic_model prov;
static struct i9100_hsic_host_res res;

#define PHYREG(o) (memory[0x125B0000U][(o)/4U])
#define PMUREG(o) (memory[0x10020000U][(o)/4U])
#define EHCREG(o) (memory[0x12580000U][(o)/4U])
#define G2REG(o)  (memory[0x11000000U][(o)/4U])

static void cold_regs(void)
{
	memory[0x12580000U].resize(1024);
	memory[0x125B0000U].resize(1024);
	memory[0x10020000U].resize(1024);
	PHYREG(I9100_HSIC_PHYPWR)=I9100_HSIC_HOST_MASK|0x3fU;
	PHYREG(I9100_HSIC_PHYCLK)=I9100_HSIC_P1_COMMON_N;
	EHCREG(0)=0x01000020U;
	EHCREG(4)=0x1113U;EHCREG(8)=0xa010U;
	EHCREG(0x20+I9100_HSIC_USBSTS)=I9100_HSIC_STS_HCH;
}
static i9100_peripheral_native *setup_parent(void)
{
	setup();
	i9100_peripheral_native *c=parent();
	memset(&prov,0,sizeof(prov));
	memset(&res,0,sizeof(res));
	prov.hsic_actor.m=&prov;prov.peer_actor.m=&prov;
	res.shared=&hsic_shared_ops;res.shared_cookie=&prov.hsic_actor;
	res.clock_acquire=hsic_clock_acq;res.clock_check=hsic_clock_chk;
	res.clock_release=hsic_clock_rel;res.irq_in_use=hsic_irq_use;
	res.cookie=&prov;
	res.phy_acquire=hsic_phy_acq;res.phy_check=hsic_phy_chk;
	res.phy_release=hsic_phy_rel;res.phy_refs=hsic_phy_refs;
	res.phy_cookie=&prov;
	cold_regs();
	return c;
}
static i9100_hsic_host_native *open(i9100_peripheral_native *c)
{
	i9100_hsic_host_native *n=0;
	int e=i9100_hsic_host_native_open(1,c,1,0,&res,&n);
	assert(!e&&n);
	return n;
}
static void teardown(i9100_peripheral_native *&c,i9100_hsic_host_native *&n)
{
	assert(!i9100_hsic_host_native_close(&n)&&!n);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}

/* open/enable/close happy path through real maps, real clock and the
 * provider; verify every modified field is restored. */
static void lifecycle(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=0;
	assert(i9100_hsic_host_native_open(0,c,1,0,0,&n)==I9100_HSIC_DISABLED&&!n);
	assert(i9100_hsic_host_native_open(1,0,1,0,0,&n)==I9100_HSIC_ARGUMENT&&!n);
	assert(i9100_hsic_host_native_open(1,c,0,0,0,&n)==I9100_HSIC_ARGUMENT&&!n);
	n=open(c);
	struct i9100_hsic_host_status s;
	assert(!i9100_hsic_host_native_status(n,&s)&&s.enabled&&!s.configured);
	assert(!i9100_hsic_host_native_enable(n));
	assert(!i9100_hsic_host_native_status(n,&s));
	assert(s.configured&&s.state==I9100_HSIC_ACTIVE&&s.caplength==0x20);
	assert(s.lease_active==0&&s.lease_generation==1);
	assert(s.clock_held==1&&prov.clock_held==1);
	assert((PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)==0);
	assert(PMUREG(I9100_HSIC_PMU_HOST)==1);
	assert((G2REG(I9100_HSIC_ETC6PUD)&I9100_HSIC_OVERCUR_MASK)
		==I9100_HSIC_OVERCUR_MASK);
	teardown(c,n);
	assert((PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK&&PMUREG(I9100_HSIC_PMU_HOST)==0);
	assert(!prov.clock_held);
	/* exact restore: every field back to its pre-enable value */
	assert((G2REG(I9100_HSIC_ETC6PUD)&I9100_HSIC_OVERCUR_MASK)==0);
	assert((PHYREG(I9100_HSIC_PHY1CON)&I9100_HSIC_FPENABLEN)==0);
	assert((PHYREG(I9100_HSIC_PHYCLK)&(I9100_HSIC_CLKSEL_MASK|
		I9100_HSIC_P1_COMMON_N))==I9100_HSIC_P1_COMMON_N);
	assert((EHCREG(I9100_HSIC_INSNREG00)&I9100_HSIC_ENA_DMA_INCR)==0);
}

/* Without resources the adapter opens but enable() is honest: no
 * writes and no gated-domain reads happen at all. */
static void no_provider(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=0;
	assert(!i9100_hsic_host_native_open(1,c,1,0,0,&n)&&n);
	assert(i9100_hsic_host_native_enable(n)==I9100_HSIC_NOT_READY);
	assert(prov.claim_calls==0&&prov.clock_calls==0);
	assert((PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK);
	teardown(c,n);
}

/* Provider present but clock callbacks missing -> the same honest
 * NOT_READY gate; observe-only is still allowed. */
static void no_clock(void)
{
	i9100_peripheral_native *c=setup_parent();
	res.clock_acquire=0;res.clock_check=0;res.clock_release=0;
	i9100_hsic_host_native *n=0;
	assert(!i9100_hsic_host_native_open(1,c,1,0,&res,&n)&&n);
	assert(i9100_hsic_host_native_enable(n)==I9100_HSIC_NOT_READY);
	assert((PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK);
	teardown(c,n);
}

/* Missing usbotg PHY-access clock -> NOT_READY before any register
 * access; the usbhost gate alone cannot qualify the shared PHY file. */
static void no_phy_clock(void)
{
	i9100_peripheral_native *c=setup_parent();
	res.phy_acquire=0;res.phy_check=0;res.phy_release=0;
	i9100_hsic_host_native *n=0;
	assert(!i9100_hsic_host_native_open(1,c,1,0,&res,&n)&&n);
	assert(i9100_hsic_host_native_enable(n)==I9100_HSIC_NOT_READY);
	assert(prov.phy_calls==0);
	assert((PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK);
	teardown(c,n);
}

/* Drained teardown on the real adapter: a one-shot release BUSY at the
 * end of close keeps the same lease+clocks+object; the retry only
 * finishes the handback - same lease, no re-claim. */
static void close_release_teardown(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c);
	assert(!i9100_hsic_host_native_enable(n));
	prov.release_once=prov.release_calls+1;
	i9100_hsic_host_native *victim=n;
	assert(i9100_hsic_host_native_close(&victim)==I9100_HSIC_BUSY);
	assert(victim==n);
	struct i9100_hsic_host_status s;
	assert(!i9100_hsic_host_native_status(n,&s)&&s.configured&&
		s.lease_active&&s.clock_held);
	unsigned claims=prov.claim_calls;
	assert(!i9100_hsic_host_native_close(&victim)&&!victim);
	assert(prov.claim_calls==claims);
	assert(!prov.active_lease.active&&!prov.clock_held&&!prov.phy_held);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}

/* Claim-window race on the real adapter: the claim grant races a peer
 * starting the host PHY+HC; post-claim admission refuses STATE with
 * zero shared/host writes and the foreign RUN left untouched. */
static int race_claim(void *c,struct i9100_hsic_shared_lease *l)
{
	int e=hsic_claim(c,l);
	if(!e){
		PHYREG(I9100_HSIC_PHYPWR)&=~I9100_HSIC_STD_APD;
		PMUREG(I9100_HSIC_PMU_HOST)|=1U;
		EHCREG(0x20+I9100_HSIC_USBCMD)|=I9100_HSIC_CMD_RUN;
		EHCREG(0x20+I9100_HSIC_USBSTS)&=~I9100_HSIC_STS_HCH;
	}
	return e;
}
static const struct i9100_hsic_shared_ops race_ops=
	{race_claim,hsic_validate,hsic_release};
static void claim_race_admit(void)
{
	i9100_peripheral_native *c=setup_parent();
	res.shared=&race_ops;
	i9100_hsic_host_native *n=open(c);
	assert(i9100_hsic_host_native_enable(n)==I9100_HSIC_STATE);
	assert(EHCREG(0x20+I9100_HSIC_USBCMD)&I9100_HSIC_CMD_RUN);
	assert(!(PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_STD_APD));
	assert(!prov.active_lease.active&&!prov.clock_held&&!prov.phy_held);
	i9100_hsic_host_native *victim=n;
	assert(!i9100_hsic_host_native_close(&victim)&&!victim);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}

/* Foreign INSNREG change on the real adapter: close refuses OWNER and
 * retains instead of covering the drifted own-window field; after the
 * field is repaired to our attempted value cleanup completes. */
static void insn_drift(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c);
	assert(!i9100_hsic_host_native_enable(n));
	EHCREG(I9100_HSIC_INSNREG00)&=~(1U<<22);
	i9100_hsic_host_native *victim=n;
	assert(i9100_hsic_host_native_close(&victim)==I9100_HSIC_OWNER);
	assert(victim==n);
	EHCREG(I9100_HSIC_INSNREG00)|=(1U<<22);
	assert(!i9100_hsic_host_native_close(&victim)&&!victim);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}

/* Single controller instance; second open is refused. */
static void single_instance(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c),*second=0;
	assert(i9100_hsic_host_native_open(1,c,1,0,&res,&second)
		==I9100_HSIC_BUSY&&!second);
	teardown(c,n);
	c=setup_parent();
	n=open(c);teardown(c,n);
}

/* Peer CDC clobbers PHYPWR between transactions: close refuses, retains
 * resources, same-owner retry still refuses, cooperative restore lets it
 * through. */
static void peer_drift_retain(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c);
	assert(!i9100_hsic_host_native_enable(n));
	uint32_t shadow=PHYREG(I9100_HSIC_PHYPWR);
	struct i9100_hsic_shared_lease l={0,0,0,0};
	assert(!hsic_claim(&prov.peer_actor,&l));
	PHYREG(I9100_HSIC_PHYPWR)=0x1f80U;
	PHYREG(I9100_HSIC_PHYCLK)=3U;
	PHYREG(I9100_HSIC_RSTCON)=0U;
	assert(!hsic_release(&prov.peer_actor,&l));
	i9100_hsic_host_native *victim=n;
	assert(i9100_hsic_host_native_close(&victim)==I9100_HSIC_OWNER);
	assert(victim==n);
	struct i9100_hsic_host_status s;
	assert(!i9100_hsic_host_native_status(n,&s)&&s.configured&&s.error==I9100_HSIC_OWNER);
	assert(i9100_hsic_host_native_close(&victim)==I9100_HSIC_OWNER);
	l=(struct i9100_hsic_shared_lease){0,0,0,0};
	assert(!hsic_claim(&prov.peer_actor,&l));
	PHYREG(I9100_HSIC_PHYPWR)=shadow;
	PHYREG(I9100_HSIC_PHYCLK)=I9100_HSIC_CLKSEL_24M;
	PHYREG(I9100_HSIC_RSTCON)=0U;
	assert(!hsic_release(&prov.peer_actor,&l));
	teardown(c,n);
}

/* Close barrier: RUN, missing HCHalted and ASS each keep the object. */
static void close_barrier(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c);
	assert(!i9100_hsic_host_native_enable(n));
	EHCREG(0x20+I9100_HSIC_USBCMD)|=I9100_HSIC_CMD_RUN;
	i9100_hsic_host_native *victim=n;
	assert(i9100_hsic_host_native_close(&victim)==I9100_HSIC_BUSY&&victim==n);
	EHCREG(0x20+I9100_HSIC_USBCMD)&=~I9100_HSIC_CMD_RUN;
	EHCREG(0x20+I9100_HSIC_USBSTS)=0; /* HCHalted cleared: not silent */
	assert(i9100_hsic_host_native_close(&victim)==I9100_HSIC_BUSY&&victim==n);
	EHCREG(0x20+I9100_HSIC_USBSTS)=I9100_HSIC_STS_HCH|I9100_HSIC_STS_ASS;
	assert(i9100_hsic_host_native_close(&victim)==I9100_HSIC_BUSY);
	EHCREG(0x20+I9100_HSIC_USBSTS)=I9100_HSIC_STS_HCH;
	teardown(c,n);
}

/* Release BUSY at end of enable: the retained lease is reused by close
 * (no new claim) and teardown completes. */
static void release_retry(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c);
	prov.release_once=1;
	assert(i9100_hsic_host_native_enable(n)==I9100_HSIC_BUSY);
	struct i9100_hsic_host_status s;
	assert(!i9100_hsic_host_native_status(n,&s)&&s.configured&&s.lease_active);
	unsigned claims=prov.claim_calls;
	i9100_hsic_host_native *victim=n;
	assert(!i9100_hsic_host_native_close(&victim)&&!victim);
	assert(prov.claim_calls==claims);
	assert(!prov.active_lease.active&&!prov.clock_held);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}

/* Enable failure (stolen lease) -> OWNER fault, retained cleanup still
 * possible through close, no writes leaked into the shared domain. */
static void stolen_lease(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c);
	prov.stolen=1;
	int e=i9100_hsic_host_native_enable(n);
	assert(e==I9100_HSIC_OWNER&&n);
	struct i9100_hsic_host_status s;
	assert(!i9100_hsic_host_native_status(n,&s)&&s.fault&&!s.configured);
	assert(PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_STD_APD);
	prov.stolen=0;
	teardown(c,n);
}

/* Frozen model clock: the vendor 10us delay is verified through
 * now_ns - a frozen time source must fault TIMEOUT, not pass silently. */
static void frozen_clock(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c);
	freeze_model_time=1;
	assert(i9100_hsic_host_native_enable(n)==I9100_HSIC_TIMEOUT);
	struct i9100_hsic_host_status s;
	assert(!i9100_hsic_host_native_status(n,&s)&&s.fault);
	freeze_model_time=0;
	teardown(c,n);
}

/* Per-transaction budget on the real adapter: a host parked 100ms
 * after enable still closes; the enable deadline is not a lifetime
 * limit. */
static void expired_close(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c);
	assert(!i9100_hsic_host_native_enable(n));
	ns+=100000000ULL; /* 100ms idle, enable deadline long expired */
	i9100_hsic_host_native *victim=n;
	assert(!i9100_hsic_host_native_close(&victim)&&!victim);
	assert(!prov.active_lease.active&&!prov.clock_held);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}

/* A validate error is refused-IO, not a release: cleanup hands the
 * provider lease back explicitly; close sees a clean provider. */
static void validate_keeps_lease(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c);
	prov.validate_rc=(unsigned)-7;
	assert(i9100_hsic_host_native_enable(n)==I9100_HSIC_OWNER);
	assert(!prov.active_lease.active); /* handed back, not stranded */
	prov.validate_rc=0;
	teardown(c,n);
}

/* A TIMEOUT inside the reset delay leaves RSTCON asserted: cleanup
 * deasserts exactly our bits before the clock is dropped. */
static void reset_deasserted(void)
{
	i9100_peripheral_native *c=setup_parent();
	i9100_hsic_host_native *n=open(c);
	freeze_model_time=1;
	assert(i9100_hsic_host_native_enable(n)==I9100_HSIC_TIMEOUT);
	assert((PHYREG(I9100_HSIC_RSTCON)&
		(I9100_HSIC_LINK_SWRST|I9100_HSIC_PHY1_SWRST))==0);
	assert(PMUREG(I9100_HSIC_PMU_HOST)==0&&!prov.clock_held);
	freeze_model_time=0;
	teardown(c,n);
}

/* Map failure at open: injected maps missing a window -> clean free. */
static void map_fail(void)
{
	i9100_peripheral_native *c=setup_parent();
	struct i9100_hsic_host_maps maps={
		memory[0x12580000U].data(),memory[0x125B0000U].data(),0,
		memory[0x11000000U].data()};
	i9100_hsic_host_native *n=0;
	assert(i9100_hsic_host_native_open(1,c,1,&maps,&res,&n)
		==I9100_HSIC_IO&&!n);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}

int main(void)
{
	lifecycle();
	no_provider();
	no_clock();
	no_phy_clock();
	single_instance();
	peer_drift_retain();
	close_barrier();
	release_retry();
	stolen_lease();
	frozen_clock();
	expired_close();
	validate_keeps_lease();
	reset_deasserted();
	close_release_teardown();
	claim_race_admit();
	insn_drift();
	map_fail();
	puts("i9100_hsic_host_native_test: all scenarios PASS");
	return 0;
}
