/* SPDX-License-Identifier: BSD-2-Clause */
/* Native shared-provider scenarios: real parent hold + real CMU map
 * (model IOMemoryDescriptor over 0x10030000), FSYS bit12/13 RMW with
 * exact preservation, the provider driving a REAL i9100_hsic_host_res
 * end-to-end, CDC attach triple with the integration .inc, shared
 * usbotg across both participants, and retained-resource close. */
#include "i9100_usb_phy_shared_native.h"
#include "i9100_native_parent_model.h"

#define CMUREG(o) (memory[0x10030000U][(o)/4U])
#define PHYREG(o) (memory[0x125B0000U][(o)/4U])
#define PMUREG(o) (memory[0x10020000U][(o)/4U])
#define EHCREG(o) (memory[0x12580000U][(o)/4U])
#define G2REG(o)  (memory[0x11000000U][(o)/4U])
#define FSYS 0x0C940U

/* the CDC integration model needs a small host struct */
struct i9100_uphy_model { uint32_t phy[64]; unsigned spin_us; };
static struct i9100_uphy_model cdc_model_store;
static __attribute__((unused)) struct i9100_uphy_model *m=&cdc_model_store;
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
	setup();cold_regs();return parent();
}
static uint32_t base_fsys;
static i9100_usb_phy_shared_native *open_uphy(i9100_peripheral_native *c)
{
	i9100_usb_phy_shared_native *n=0;
	assert(!i9100_usb_phy_shared_native_open(1,c,1,0,&n)&&n);
	base_fsys=CMUREG(FSYS); /* parent may inherit firmware gates */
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
	i9100_usb_phy_shared_native_hsic_res(u,&res);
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
	i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor);
	assert(actor&&i9100_usb_phy_attach(txn,clk,actor)==0);
	/* CDC claims the domain -> HSIC enable must see BUSY, not write */
	assert(!i9100_usb_shared_begin());
	struct i9100_hsic_host_res res;
	i9100_usb_phy_shared_native_hsic_res(u,&res);
	i9100_hsic_host_native *h=0;
	assert(!i9100_hsic_host_native_open(1,c,1,0,&res,&h)&&h);
	assert(i9100_hsic_host_native_enable(h)==I9100_HSIC_BUSY);
	assert((PHYREG(I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK); /* zero shared writes */
	assert(i9100_usb_phy_root_deferred(i9100_usb_phy_shared_native_root(u))==1);
	/* CDC finishes; HSIC now runs; both hold usbotg (ref 2) */
	assert(!i9100_usb_shared_end());
	assert(!i9100_hsic_host_native_enable(h));
	assert(i9100_usb_phy_shared_native_root(u)->gate_ref[I9100_UPHY_CLK_USBOTG]==1);
	/* CDC holds ONLY the usbotg clock (no txn) while the host
	 * tears down: the shared access clock must survive HSIC close. */
	assert(!i9100_usb_phy_shared_clk.acquire(actor,I9100_UPHY_CLK_USBOTG));
	assert(i9100_usb_phy_shared_native_root(u)->gate_ref[I9100_UPHY_CLK_USBOTG]==2);
	assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert((CMUREG(FSYS)&(1U<<13))!=0);
	assert(!(CMUREG(FSYS)&(1U<<12))); /* usbhost fully released */
	assert(!i9100_usb_phy_shared_clk.release(actor,I9100_UPHY_CLK_USBOTG));
	assert(!(CMUREG(FSYS)&(3U<<12))); /* both our bits released */
	/* detach: no in-flight users -> unbind cleanly */
	assert(i9100_usb_phy_detach()==0);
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
	i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor);
	assert(i9100_usb_phy_attach(txn,clk,actor)==0);
	assert(!i9100_usb_shared_begin());   /* CDC holds otg only */
	assert((CMUREG(FSYS)&(1U<<12))==0); /* usbhost untouched */
	assert(!i9100_usb_shared_end());
	/* inherited usbotg on is preserved after the last release */
	assert((CMUREG(FSYS)&(1U<<13))!=0&&(CMUREG(FSYS)&(0xa5U<<16)));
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
	i9100_usb_phy_shared_native_cdc(u,&txn,&clk,&actor);
	assert(!i9100_usb_phy_shared_clk.acquire(actor,I9100_UPHY_CLK_USBOTG));
	i9100_usb_phy_shared_native *victim=u;
	assert(i9100_usb_phy_shared_native_close(&victim)==I9100_HSIC_BUSY);
	assert(victim==u); /* object + map + parent retained */
	assert(!i9100_usb_phy_shared_clk.release(actor,I9100_UPHY_CLK_USBOTG));
	assert(!i9100_usb_phy_shared_native_close(&victim)&&!victim);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 5. IRQ read-only admission: a recorded borrower makes the HSIC close
 * barrier BUSY until retired; it never touches real IRQ state. */
static void irq_admission(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_usb_phy_shared_native *u=open_uphy(c);
	struct i9100_hsic_host_res res;
	i9100_usb_phy_shared_native_hsic_res(u,&res);
	i9100_hsic_host_native *h=0;
	assert(!i9100_hsic_host_native_open(1,c,1,0,&res,&h)&&h);
	assert(!i9100_hsic_host_native_enable(h));
	i9100_usb_phy_shared_native_irq_borrow(u,1);
	assert(res.irq_in_use(res.cookie)==I9100_HSIC_BUSY);
	i9100_hsic_host_native *victim=h;
	assert(i9100_hsic_host_native_close(&victim)==I9100_HSIC_BUSY);
	assert(victim==h);
	i9100_usb_phy_shared_native_irq_borrow(u,0);
	assert(!i9100_hsic_host_native_close(&victim)&&!victim);
	assert(!i9100_usb_phy_shared_native_close(&u)&&!u);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* 6. Single instance; second open BUSY; map-failure open frees clean. */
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
int main(void)
{
	hsic_end_to_end();
	cdc_attach_contention();
	off_and_inherit();
	close_retention();
	irq_admission();
	instance_and_mapfail();
	puts("i9100_usb_phy_shared_native_test: all scenarios PASS");
	return 0;
}
