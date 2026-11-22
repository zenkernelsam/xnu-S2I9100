/* SPDX-License-Identifier: BSD-2-Clause */
/* Native shared-provider scenarios: real parent hold + real CMU map
 * (model IOMemoryDescriptor over 0x10030000), FSYS bit12/13 RMW with
 * exact preservation, the provider driving a REAL i9100_hsic_host_res
 * end-to-end, CDC attach triple with the integration .inc, shared
 * usbotg across both participants, exact export-lease/owner-token
 * rules, IRQ-admission tokens and retained-resource close. */
#include "i9100_usb_phy_shared_native.h"
#include "i9100_native_parent_model.h"

#define CMUREG(o) (memory[0x10030000U][(o)/4U])
#define PHYREG(o) (memory[0x125B0000U][(o)/4U])
#define PMUREG(o) (memory[0x10020000U][(o)/4U])
#define EHCREG(o) (memory[0x12580000U][(o)/4U])
#define G2REG(o)  (memory[0x11000000U][(o)/4U])
#define FSYS 0x0C940U

/* the CDC integration model needs a small host struct - plus a model
 * DWC2 device file for the R028 detach quiesce hook */
struct i9100_uphy_model { uint32_t phy[64]; unsigned spin_us;
	uint32_t cdc_ureg[0x400]; unsigned ureg_fault_off;
	unsigned ep_stuck,csft_stuck; };
static struct i9100_uphy_model cdc_model_store;
static __attribute__((unused)) struct i9100_uphy_model *m=&cdc_model_store;
static int i9100_model_quiesce(struct i9100_uphy_model *m)
{
	static const unsigned GRSTCTL=0x010,GINTMSK=0x018,DCTL=0x804,
		DIEPMSK=0x810,DOEPMSK=0x814,DAINTMSK=0x81c;
	unsigned i;uint32_t v;
#define URQ(o) (m->cdc_ureg[(o)/4U])
#define URR(o) ((o)==m->ureg_fault_off?0xffffffffU:URQ(o))
	/* R029: an in-flight core reset completes first (self-clearing
	 * CSFT; csft_stuck = the hung reset that must NOT be claimed),
	 * masks, SFTDIS, per-endpoint EPDIS whose EPENA ack is modelled
	 * in the WRITE path (ep_stuck = the core that ignores it), and
	 * the AHB master idle proof LAST - the R028 hole was releasing
	 * the lifecycle clock while the bus stayed busy. */
	v=URR(GRSTCTL);if(v==0xffffffffU)return I9100_HSIC_IO;
	if(v&(1U<<0)){
		if(m->csft_stuck)return I9100_HSIC_IO;
		URQ(GRSTCTL)=v&~(1U<<0);
	}
	URQ(GINTMSK)=URQ(DIEPMSK)=URQ(DOEPMSK)=URQ(DAINTMSK)=0;
	if(URR(GINTMSK)|URR(DIEPMSK)|URR(DOEPMSK)|URR(DAINTMSK))
		return I9100_HSIC_IO;
	v=URR(DCTL);if(v==0xffffffffU)return I9100_HSIC_IO;
	URQ(DCTL)=v|(1U<<1);
	for(i=0;i<4;i++){
		v=URR(0x900U+i*0x20U);if(v==0xffffffffU)return I9100_HSIC_IO;
		if(v&(1U<<31)){URQ(0x900U+i*0x20U)=v|(1U<<30);
			if(!m->ep_stuck)URQ(0x900U+i*0x20U)&=~(1U<<31);
			v=URR(0x900U+i*0x20U);
			if(v==0xffffffffU||(v&(1U<<31)))return I9100_HSIC_IO;}
		v=URR(0xb00U+i*0x20U);if(v==0xffffffffU)return I9100_HSIC_IO;
		if(v&(1U<<31)){URQ(0xb00U+i*0x20U)=v|(1U<<30);
			if(!m->ep_stuck)URQ(0xb00U+i*0x20U)&=~(1U<<31);
			v=URR(0xb00U+i*0x20U);
			if(v==0xffffffffU||(v&(1U<<31)))return I9100_HSIC_IO;}
	}
	v=URR(GRSTCTL);
	if(v==0xffffffffU||!(v&(1U<<31)))return I9100_HSIC_IO;
	v=URR(DCTL);if(v==0xffffffffU||!(v&(1U<<1)))return I9100_HSIC_IO;
	return 0;
#undef URR
#undef URQ
}
/* Bind the include's store hooks to the REAL memory map so the bound
 * own-mask writes share the same modeled register file the host
 * participant reads and writes - cross-domain preservation is
 * observed, not assumed. */
#define I9100_UPHY_RD(o) (PHYREG(o))
#define I9100_UPHY_WR(o,v) (PHYREG(o)=(v))
#define I9100_UPHY_PMU_RD(o) (PMUREG(o))
#define I9100_UPHY_PMU_WR(o,v) (PMUREG(o)|=(v))
#define I9100_UPHY_SPIN(us) (m->spin_us+=(us))
#define I9100_UPHY_QUIESCE() i9100_model_quiesce(m)
#define I9100_PHY_TEST_MODEL 1
#include "i9100_usb_phy_cdc_integration.inc"
#include "i9100_usb_phy_cdc_model.inc"

static void cold_regs(void)
{
	memory[0x10030000U].resize(0x10000U/4U);
	memory[0x12580000U].resize(1024);
	memory[0x125B0000U].resize(1024);
	memory[0x10020000U].resize(1024);
	PHYREG(I9100_HSIC_PHYPWR)=I9100_HSIC_HOST_MASK|0x3fU;
	PHYREG(I9100_HSIC_PHYCLK)=I9100_HSIC_P1_COMMON_N;
	EHCREG(0)=0x01000020U;
	EHCREG(4)=0x1113U;EHCREG(8)=0xa010U;
	EHCREG(0x20+I9100_HSIC_USBSTS)=I9100_HSIC_STS_HCH;
}
static i9100_peripheral_native *setup_all(void)
{
	setup();cold_regs();
	/* the .inc statics are global across cases: reset the binding */
	i9100_usb_phy_actor=0;i9100_usb_phy_txn=0;i9100_usb_phy_clk=0;
	i9100_usb_phy_closing=0;i9100_usb_phy_users=0;
	i9100_usb_phy_otg_held=0;i9100_usb_phy_deferred=0;
	i9100_usb_phy_otg_life=0;i9100_usb_phy_reset_debt=0;
	i9100_usb_phy_epoch=i9100_usb_phy_dev_epoch=0;
	i9100_usb_phy_live=0;i9100_usb_phy_hw_silent=0;
	i9100_usb_phy_dirty=0;
	i9100_usb_phy_stage=I9100_UPHY_BOUND;
	i9100_usb_phy_cdc_lease=(struct i9100_usb_phy_lease){0,0,0,0};
	i9100_usb_phy_attached=0;i9100_usb_phy_detached=0;
	cdc_mode=cdc_enum=cdc_configured=cdc_reset_calls=0;
	m->ep_stuck=m->csft_stuck=0;
	memset(m->cdc_ureg,0,sizeof(m->cdc_ureg));
	/* A quiet device reports its AHB master idle - the default a
	 * healthy session leaves behind; a scenario clears the bit to
	 * inject a bus that never drains before the clock drops. */
	m->cdc_ureg[0x010U/4U]=1U<<31;
	return parent();
}
static uint32_t base_fsys;
static unsigned gic_line;
static int model_gic_status(void *c){return (int)*(unsigned *)c;}
/* CDC lifecycle hooks must reach the provider: production glue wires
 * them through the .inc i9100_usb_phy_bind_hooks entry point. */
extern "C" void i9100_usb_phy_bind_hooks(void (*)(void),void (*)(void));
void i9100_usb_phy_shared_native_cdc_hooks(void (**)(void),void (**)(void));
static i9100_usb_phy_shared_native *open_uphy(i9100_peripheral_native *c)
{
	i9100_usb_phy_shared_native *n=0;
	assert(!i9100_usb_phy_shared_native_open(1,c,1,0,&n)&&n);
	base_fsys=CMUREG(FSYS); /* parent may inherit firmware gates */
	/* bind the read-only GIC admission + CDC lifecycle hooks */
	gic_line=0;
	assert(!i9100_usb_phy_shared_native_irq_status(n,model_gic_status,
		&gic_line));
	{
		void(*a)(void),(*d)(void);
		i9100_usb_phy_shared_native_cdc_hooks(&a,&d);
		i9100_usb_phy_bind_hooks(a,d);
	}
	return n;
}
/* 1. Full production path: uphy provider res -> real hsic native
 * adapter -> enable claims the real lease + both real CMU gates; close
 * restores every field and every gate bit. */
static void hsic_end_to_end(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	struct i9100_hsic_host_res res;
	assert(!i9100_usb_phy_shared_native_hsic_res(u,&res));
	assert(res.shared&&res.clock_acquire&&res.phy_acquire&&res.irq_in_use);
	i9100_hsic_host_native *h=0;
	assert(!i9100_hsic_host_native_open(1,c,1,0,&res,&h)&&h);
	assert(!i9100_hsic_host_native_enable(h));
	assert((CMUREG(FSYS)&(3U<<12))==(3U<<12)); /* both gates on */
	assert(PMUREG(I9100_HSIC_PMU_HOST)==1);
	struct i9100_hsic_host_status s;
	assert(!i9100_hsic_host_native_status(h,&s)&&s.configured&&
		s.lease_generation==1&&s.clock_held&&s.phy_held);
	assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(CMUREG(FSYS)==base_fsys); /* restores inherited value */
	assert((PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK);
	/* the exported res still borrows the HSIC actor */
	assert(i9100_usb_phy_shared_native_close(&u)==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_shared_native_hsic_put(u,&res));
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 2. CDC attach: the opt-in triple drives the REAL provider; usbotg
 * stays armed while the HSIC participant also holds it (refcount), and
 * HSIC closing must not kill the CDC clock. */
static void cdc_attach_contention(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	const struct i9100_usb_phy_ops *txn;
	const struct i9100_usb_phy_clock_ops *clk;void *actor;
	assert(!i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor));
	assert(actor&&i9100_usb_phy_attach(txn,clk,actor)==0);
	/* CDC claims the domain -> HSIC enable must see BUSY, not write */
	assert(!i9100_usb_shared_begin());
	struct i9100_hsic_host_res res;
	assert(!i9100_usb_phy_shared_native_hsic_res(u,&res));
	i9100_hsic_host_native *h=0;
	assert(!i9100_hsic_host_native_open(1,c,1,0,&res,&h)&&h);
	assert(i9100_hsic_host_native_enable(h)==I9100_HSIC_BUSY);
	assert((PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK); /* zero shared writes */
	assert(i9100_usb_phy_root_deferred(i9100_usb_phy_shared_native_root(u))==1);
	/* CDC finishes its transaction; the LIFECYCLE hold stays.  The
	 * common CLKSEL admission is now real: the cold PHYCLK still
	 * runs a foreign select (P1_COMMON_N, select 0) while the live
	 * CDC lifecycle owns the usbotg domain - the host refuses STATE
	 * before the first shared store rather than reprogramming the
	 * peer's running frequency. */
	assert(!i9100_usb_shared_end());
	assert(i9100_hsic_host_native_enable(h)==I9100_HSIC_STATE);
	assert((PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK); /* zero shared writes */
	/* an equal common select coexists with the peer's live hold. */
	PHYREG(I9100_HSIC_PHYCLK)|=I9100_HSIC_CLKSEL_24M;
	assert(!i9100_hsic_host_native_enable(h));
	assert(i9100_usb_phy_shared_native_root(u)->gate_ref[I9100_UPHY_CLK_USBOTG]==2);
	/* CDC holds ONLY the usbotg clocks (life + this extra ref, no
	 * txn) while the host tears down: the shared access clock must
	 * survive HSIC close. */
	assert(!i9100_usb_phy_shared_clk.acquire(actor,I9100_UPHY_CLK_USBOTG));
	assert(i9100_usb_phy_shared_native_root(u)->gate_ref[I9100_UPHY_CLK_USBOTG]==3);
	assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert((CMUREG(FSYS)&(1U<<13))!=0);
	assert(!(CMUREG(FSYS)&(1U<<12))); /* usbhost fully released */
	assert(!i9100_usb_phy_shared_clk.release(actor,I9100_UPHY_CLK_USBOTG));
	assert((CMUREG(FSYS)&(1U<<13))!=0); /* the lifecycle hold stays */
	/* detach: no in-flight users -> unbind cleanly AND release the
	 * lifecycle clock; the detached hook requests retirement of the
	 * CDC export (serviced at the next gated op) so the provider can
	 * close */
	assert(i9100_usb_phy_detach()==0);
	assert(!(CMUREG(FSYS)&(3U<<12))); /* both our bits released */
	assert(!i9100_usb_phy_shared_native_hsic_put(u,&res));
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 3. Default-off / partial open: enabled=0 refused; missing parent
 * refused; inherited gate bits preserved exactly. */
static void off_and_inherit(void)
{
	i9100_peripheral_native *c=setup_all();
	CMUREG(FSYS)=(1U<<13)|(0xa5U<<16); /* firmware usbotg on + foreign */
	i9100_usb_phy_shared_native *u=0;
	assert(i9100_usb_phy_shared_native_open(0,c,1,0,&u)
		==I9100_HSIC_DISABLED&&!u);
	assert(i9100_usb_phy_shared_native_open(1,0,1,0,&u)
		==I9100_HSIC_ARGUMENT&&!u);
	u=open_uphy(c);
	assert(CMUREG(FSYS)==((1U<<13)|(0xa5U<<16)));
	const struct i9100_usb_phy_ops *txn;
	const struct i9100_usb_phy_clock_ops *clk;void *actor;
	assert(!i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor));
	assert(i9100_usb_phy_attach(txn,clk,actor)==0);
	assert(!i9100_usb_shared_begin());   /* CDC holds otg only */
	assert((CMUREG(FSYS)&(1U<<12))==0); /* usbhost untouched */
	assert(!i9100_usb_shared_end());
	/* inherited usbotg on is preserved after the last release */
	assert((CMUREG(FSYS)&(1U<<13))!=0&&(CMUREG(FSYS)&(0xa5U<<16)));
	assert(i9100_usb_phy_detach()==0);
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 4. Retention: a held clock lease keeps the adapter+parent alive on
 * close failure; same-owner cleanup completes it. */
static void close_retention(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	const struct i9100_usb_phy_ops *txn;
	const struct i9100_usb_phy_clock_ops *clk;void *actor;
	assert(!i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor));
	/* exporting the CDC triple holds a live context */
	assert(i9100_usb_phy_shared_native_close(&u)==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_shared_native_cdc_put(u,&actor));
	assert(!i9100_usb_phy_shared_clk.acquire(actor,I9100_UPHY_CLK_USBOTG));
	i9100_usb_phy_shared_native *victim=u;
	assert(i9100_usb_phy_shared_native_close(&victim)==I9100_HSIC_BUSY);
	assert(victim==u); /* object + map + parent retained */
	assert(!i9100_usb_phy_shared_clk.release(actor,I9100_UPHY_CLK_USBOTG));
	assert(!i9100_usb_phy_shared_native_close(&victim)&&!victim);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 5. IRQ read-only admission: an exact owner-token borrower makes the
 * HSIC close barrier BUSY until the SAME token retires; a foreign
 * token can neither take nor retire the borrow. */
static void irq_admission(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	struct i9100_hsic_host_res res;
	assert(!i9100_usb_phy_shared_native_hsic_res(u,&res));
	i9100_hsic_host_native *h=0;
	assert(!i9100_hsic_host_native_open(1,c,1,0,&res,&h)&&h);
	assert(!i9100_hsic_host_native_enable(h));
	assert(!i9100_usb_phy_shared_native_irq_borrow(u,0x1111U));
	assert(res.irq_in_use(res.cookie)==I9100_HSIC_BUSY);
	/* a second borrower and a foreign release both refuse */
	assert(i9100_usb_phy_shared_native_irq_borrow(u,0x2222U)
		==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_shared_native_irq_unborrow(u,0x2222U)
		==I9100_HSIC_OWNER);
	i9100_hsic_host_native *victim=h;
	assert(i9100_hsic_host_native_close(&victim)==I9100_HSIC_BUSY);
	assert(victim==h);
	assert(!i9100_usb_phy_shared_native_irq_unborrow(u,0x1111U));
	/* foreign GIC line state is busy too */
	gic_line=1;
	assert(res.irq_in_use(res.cookie)==I9100_HSIC_BUSY);
	gic_line=0;
	assert(!i9100_hsic_host_native_close(&victim)&&!victim);
	assert(!i9100_usb_phy_shared_native_hsic_put(u,&res));
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 6. IRQ admission without bound evidence answers NOT_READY, and the
 * masked-context CAS lock still works for CDC IRQ-adjacent callers. */
static void irq_not_ready_and_masked(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=0;
	assert(!i9100_usb_phy_shared_native_open(1,c,1,0,&u)&&u);
	base_fsys=CMUREG(FSYS);
	struct i9100_hsic_host_res res;
	assert(!i9100_usb_phy_shared_native_hsic_res(u,&res));
	/* no irq_status bound: admission is honest, not fake silence */
	assert(res.irq_in_use(res.cookie)==I9100_HSIC_NOT_READY);
	/* masked context: the CAS try-lock still serves provider calls */
	const struct i9100_usb_phy_ops *txn;
	const struct i9100_usb_phy_clock_ops *clk;void *actor;
	assert(!i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor));
	(void)txn;
	interrupts=false;
	assert(!clk->acquire(actor,I9100_UPHY_CLK_USBOTG));
	assert((CMUREG(FSYS)&(1U<<13))!=0);
	assert(!clk->release(actor,I9100_UPHY_CLK_USBOTG));
	assert((CMUREG(FSYS)&(1U<<13))==(base_fsys&(1U<<13)));
	interrupts=true;
	assert(!i9100_usb_phy_shared_native_hsic_put(u,&res));
	assert(!i9100_usb_phy_shared_native_cdc_put(u,&actor));
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 7. Single instance; second open BUSY; map-failure open frees clean. */
static void instance_and_mapfail(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c),*second=0;
	assert(i9100_usb_phy_shared_native_open(1,c,1,0,&second)
		==I9100_HSIC_BUSY&&!second);
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
	c=setup_all();
	fail_alloc=allocations+2; /* fail the descriptor alloc */
	assert(i9100_usb_phy_shared_native_open(1,c,1,0,&u)==I9100_HSIC_IO&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 8. Export-lease rules: ONE live export per context; the exported
 * object is the owner token - a wrong, copied or double put refuses
 * OWNER and cannot retire someone else's borrow. */
static void export_token_rules(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	struct i9100_hsic_host_res res,res2;
	assert(!i9100_usb_phy_shared_native_hsic_res(u,&res));
	assert(i9100_usb_phy_shared_native_hsic_res(u,&res2)
		==I9100_HSIC_BUSY); /* one live export only */
	assert(i9100_usb_phy_shared_native_hsic_put(u,&res2)
		==I9100_HSIC_OWNER); /* wrong token */
	assert(i9100_usb_phy_shared_native_hsic_put(u,&res)==0);
	assert(i9100_usb_phy_shared_native_hsic_put(u,&res)
		==I9100_HSIC_OWNER); /* double put: already retired */
	/* retired export can be handed out again with a fresh token */
	assert(!i9100_usb_phy_shared_native_hsic_res(u,&res2));
	assert(!i9100_usb_phy_shared_native_hsic_put(u,&res2));
	/* same rules for the CDC export: owner token = caller's slot */
	const struct i9100_usb_phy_ops *txn;
	const struct i9100_usb_phy_clock_ops *clk;
	void *actor=0,*actor2=0;
	assert(!i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor));
	assert(i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor2)
		==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_shared_native_cdc_put(u,&actor2)
		==I9100_HSIC_OWNER);
	assert(!i9100_usb_phy_shared_native_cdc_put(u,&actor));
	assert(i9100_usb_phy_shared_native_cdc_put(u,&actor)
		==I9100_HSIC_OWNER);
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 9. Close barrier ordering: closing latches BEFORE holders are
 * rechecked - a live export blocks the close AND any new export;
 * once every export is retired the same close finishes. */
static void close_barrier_order(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	struct i9100_hsic_host_res res,res2;
	const struct i9100_usb_phy_ops *txn;
	const struct i9100_usb_phy_clock_ops *clk;void *actor=0;
	assert(!i9100_usb_phy_shared_native_hsic_res(u,&res));
	assert(!i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor));
	assert(i9100_usb_phy_shared_native_close(&u)==I9100_HSIC_BUSY);
	/* the closing latch also refuses NEW exports, not just close */
	assert(i9100_usb_phy_shared_native_hsic_res(u,&res2)
		==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_shared_native_hsic_put(u,&res));
	assert(i9100_usb_phy_shared_native_close(&u)==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_shared_native_cdc_put(u,&actor));
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 10. IRQ status truth: a negative callback code is propagated
 * verbatim (a read fault, never remapped to BUSY/NOT_READY), and the
 * binding cannot be dropped while a borrower owns the line or by a
 * foreign cookie. */
static void irq_status_truth(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	struct i9100_hsic_host_res res;
	assert(!i9100_usb_phy_shared_native_hsic_res(u,&res));
	gic_line=(unsigned)-9;
	assert(res.irq_in_use(res.cookie)==-9); /* exact fault code */
	gic_line=0;
	/* unbind while a borrower holds the line: BUSY */
	assert(!i9100_usb_phy_shared_native_irq_borrow(u,0x7777U));
	assert(i9100_usb_phy_shared_native_irq_status(u,0,&gic_line)
		==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_shared_native_irq_unborrow(u,0x7777U));
	/* unbind with a foreign cookie: OWNER */
	assert(i9100_usb_phy_shared_native_irq_status(u,0,(void *)0xdead)
		==I9100_HSIC_OWNER);
	/* the exact binder cookie unbinds */
	assert(!i9100_usb_phy_shared_native_irq_status(u,0,&gic_line));
	assert(res.irq_in_use(res.cookie)==I9100_HSIC_NOT_READY);
	assert(!i9100_usb_phy_shared_native_hsic_put(u,&res));
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 11. CDC detach retires the export through the deferred request:
 * after .inc detach the hook only raised a retire flag; the next
 * gated operation services it and the provider can close. */
static void cdc_detach_retire(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	const struct i9100_usb_phy_ops *txn;
	const struct i9100_usb_phy_clock_ops *clk;void *actor=0;
	assert(!i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor));
	assert(i9100_usb_phy_attach(txn,clk,actor)==0);
	assert(i9100_usb_phy_shared_native_close(&u)==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_detach()); /* hook raises retire request */
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 12. Native CDC hardinit with interrupts masked runs the REAL
 * integration sequence end-to-end (begin under the usbotg clock,
 * shared writes, end, mode advance). */
static void cdc_hardinit_masked(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	const struct i9100_usb_phy_ops *txn;
	const struct i9100_usb_phy_clock_ops *clk;void *actor=0;
	assert(!i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor));
	assert(i9100_usb_phy_attach(txn,clk,actor)==0);
	interrupts=false;
	assert(!cdc_hardinit(m));
	assert(cdc_mode==CDC_OURS&&cdc_reset_calls==1);
	interrupts=true;
	assert(i9100_usb_phy_detach()==0);
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 13. Refused exports never touch caller outputs: a repeated hsic_res
 * answers BUSY with the still-live res byte-identical; a repeated CDC
 * get leaves txn/clk/actor untouched; a closing-latched export refuses
 * without clearing the caller's buffer either. */
static void export_refusal_keeps_output(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	struct i9100_hsic_host_res res,res2;
	const struct i9100_usb_phy_ops *txn=0,*txn2=0;
	const struct i9100_usb_phy_clock_ops *clk=0,*clk2=0;
	void *actor=0,*actor2=0;
	assert(!i9100_usb_phy_shared_native_hsic_res(u,&res));
	struct i9100_hsic_host_res snapshot=res;
	assert(i9100_usb_phy_shared_native_hsic_res(u,&res)
		==I9100_HSIC_BUSY); /* same still-live res */
	assert(!memcmp(&res,&snapshot,sizeof(res)));
	memset(&res2,0xa5,sizeof(res2));
	assert(i9100_usb_phy_shared_native_hsic_res(u,&res2)
		==I9100_HSIC_BUSY); /* second slot while one export lives */
	assert(res2.shared!=0&&res2.clock_acquire!=0&&
		res2.phy_release!=0); /* sentinel bytes kept: no writes */
	assert(!i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor));
	void *sa=actor;const void *st=(const void *)txn,*sc=(const void *)clk;
	assert(i9100_usb_phy_shared_native_cdc(u,&txn2,&clk2,&actor2)
		==I9100_HSIC_BUSY);
	assert(actor2==0&&txn2==0&&clk2==0); /* refused get wrote nothing */
	assert(actor==sa&&txn==(const void *)st&&clk==(const void *)sc);
	assert(i9100_usb_phy_shared_native_close(&u)==I9100_HSIC_BUSY);
	/* closing latch live: a fresh export refuses, still no writes */
	memset(&res2,0xa5,sizeof(res2));
	assert(i9100_usb_phy_shared_native_hsic_res(u,&res2)
		==I9100_HSIC_BUSY);
	assert(res2.clock_acquire!=0);
	assert(!i9100_usb_phy_shared_native_hsic_put(u,&res));
	assert(!i9100_usb_phy_shared_native_cdc_put(u,&actor));
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
int main(void)
{
	hsic_end_to_end();
	cdc_attach_contention();
	off_and_inherit();
	close_retention();
	irq_admission();
	irq_not_ready_and_masked();
	instance_and_mapfail();
	export_token_rules();
	close_barrier_order();
	irq_status_truth();
	cdc_detach_retire();
	cdc_hardinit_masked();
	export_refusal_keeps_output();
	puts("i9100_usb_phy_shared_native_test: all scenarios PASS");
	return 0;
}
