/* SPDX-License-Identifier: BSD-2-Clause */
/* Native-bridge scenarios: real i9100_peripheral_native parent hold,
 * real i9100_hsic_host_native child registration, real
 * i9100_dma_native allocations + guard lifecycle and the real EHCI
 * core.  The fake HC engine from the C model is reused verbatim:
 * child_read/write are linker-wrapped so the same register semantics
 * and descriptor executor serve both levels. */
#include "i9100_ehci_host_native.h"
#include "i9100_native_parent_model.h"
#include "i9100_ehci_host_facade.h"

static int fail(){return 0;}
#include "i9100_emmc_dma_facade.inc"

static struct i9100_ehci_model nm;
static struct i9100_hsic_model nprov;
static struct i9100_hsic_host_res res;

#define EREG(o) (memory[0x12580000U][(o)/4U])
#define PHYREG(o) (memory[0x125B0000U][(o)/4U])
#define PMUREG(o) (memory[0x10020000U][(o)/4U])
#define G2REG(o)  (memory[0x11000000U][(o)/4U])
#define EOPS (nm.ext[0]&0xffU)

/* The wraps keep the REAL child qualification (clock, registration,
 * window bound) and then run the shared register semantics + executor
 * over the memory-backed EHCI window. */
extern "C" int __real_i9100_hsic_host_child_read(struct i9100_hsic_host*,void*,unsigned,uint32_t*);
extern "C" int __real_i9100_hsic_host_child_write(struct i9100_hsic_host*,void*,unsigned,uint32_t);
extern "C" int __wrap_i9100_hsic_host_child_read(struct i9100_hsic_host *h,void *id,unsigned off,uint32_t *out)
{
	int rc=__real_i9100_hsic_host_child_read(h,id,off,out);
	if(rc)return rc;
	ehci_tick(&nm);
	*out=ehci_reg_read(&nm,off);
	return 0;
}
extern "C" int __wrap_i9100_hsic_host_child_write(struct i9100_hsic_host *h,void *id,unsigned off,uint32_t v)
{
	uint32_t raw=nm.ext?nm.ext[off/4U]:0;
	int rc=__real_i9100_hsic_host_child_write(h,id,off,v);
	if(rc)return rc;
	if(nm.ext)nm.ext[off/4U]=raw; /* undo the store, replay semantics */
	ehci_reg_write(&nm,off,v);
	ehci_tick(&nm);
	return 0;
}

static void cold_regs(void)
{
	memory[0x12580000U].resize(1024);
	memory[0x125B0000U].resize(1024);
	memory[0x10020000U].resize(1024);
	memory[0x11000000U].resize(1024);
	PHYREG(I9100_HSIC_PHYPWR)=I9100_HSIC_HOST_MASK|0x3fU;
	PHYREG(I9100_HSIC_PHYCLK)=I9100_HSIC_P1_COMMON_N;
	EREG(0)=0x01000020U;EREG(4)=0x1113U;EREG(8)=0xa010U;
	EREG(0x20U+I9100_HSIC_USBSTS)=I9100_HSIC_STS_HCH;
}
static i9100_peripheral_native *setup_all(void)
{
	setup();
	i9100_peripheral_native *c=parent();
	dma_model_next=0;
	memset(&nm,0,sizeof(nm));memset(&nprov,0,sizeof(nprov));
	memset(&res,0,sizeof(res));
	nprov.hsic_actor.m=&nprov;nprov.peer_actor.m=&nprov;
	res.shared=&hsic_shared_ops;res.shared_cookie=&nprov.hsic_actor;
	res.clock_acquire=hsic_clock_acq;res.clock_check=hsic_clock_chk;
	res.clock_release=hsic_clock_rel;res.irq_in_use=hsic_irq_use;
	res.cookie=&nprov;
	res.phy_acquire=hsic_phy_acq;res.phy_check=hsic_phy_chk;
	res.phy_release=hsic_phy_rel;res.phy_refs=hsic_phy_refs;
	res.phy_cookie=&nprov;
	cold_regs();
	nm.ext=memory[0x12580000U].data();
	nm.owned_hash=5381U;nm.fill=0xa5U;
	nm.connect1=1;
	nm.portsc[1]=I9100_EHCI_PSC_CCS|I9100_EHCI_PSC_CSC;
	return c;
}
static i9100_hsic_host_native *open_hsic(i9100_peripheral_native *c)
{
	i9100_hsic_host_native *n=0;
	assert(!i9100_hsic_host_native_open(1,c,1,0,&res,&n)&&n);
	assert(!i9100_hsic_host_native_enable(n));
	return n;
}
static i9100_ehci_host_native *open_ehci(i9100_peripheral_native *c,
	i9100_hsic_host_native *h)
{
	i9100_ehci_host_native *n=0;
	assert(!i9100_ehci_host_native_open(1,c,h,1,&n)&&n);
	/* allocator order: pool slice 0, data slices 1..4 (deterministic) */
	nm.desc_cpu=dma_model_memory;nm.desc_phys=0x46000000U;
	nm.desc_bytes=4096U;
	for(unsigned i=0;i<4;i++){
		nm.data_cpu[i]=dma_model_memory+4096U*(1+i);
		nm.data_phys[i]=0x46000000U+4096U*(1+i);
	}
	return n;
}
static void teardown(i9100_peripheral_native *&c,
	i9100_hsic_host_native *&h,i9100_ehci_host_native *&e)
{
	if(e)assert(!i9100_ehci_host_native_close(&e)&&!e);
	if(h)assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
static void drive(unsigned n){while(n--)ehci_tick(&nm);}
static int drained(i9100_ehci_host_native *e,unsigned slot,
	struct i9100_ehci_xsw *x)
{
	for(unsigned k=0;k<40;k++){
		drive(1);
		i9100_ehci_host_native_poll(e);
		if(!i9100_ehci_host_native_xfer(e,slot,x)&&
			x->state!=I9100_EHCI_X_LINKED)return 0;
	}
	return -1;
}

/* disabled/default-off: no I/O happens at all */
static void disabled(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=0;
	i9100_ehci_host_native *e=0;
	assert(i9100_ehci_host_native_open(0,c,h,1,&e)==I9100_EHCI_DISABLED&&!e);
	assert(i9100_ehci_host_native_open(1,c,0,1,&e)==I9100_EHCI_ARGUMENT&&!e);
	assert(i9100_ehci_host_native_open(1,c,h,0,&e)==I9100_EHCI_ARGUMENT&&!e);
	unsigned w=memory[0x12580000U][(0x20U+I9100_EHCI_USBCMD)/4U];
	assert(w==0); /* zero writes through a disabled path */
	teardown(c,h,e);
}
/* full native control-IN through real descriptors, guard and bridge */
static void control_in(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	struct i9100_ehci_status st;
	assert(!i9100_ehci_host_native_status(e,&st));
	assert(st.running&&st.n_ports==3);
	static const uint8_t GET[8]={0x80,6,0,1,0,0,8,0};
	assert(i9100_ehci_host_native_control(e,5,0,64,GET,1,8,500000)==0);
	struct i9100_ehci_xsw x;
	assert(!drained(e,0,&x));
	assert(x.state==I9100_EHCI_X_DONE&&x.residual==0);
	/* the fake HC DMA'd the fill pattern into the real data page */
	assert(nm.data_cpu[0][0x100]==0xa5&&nm.data_cpu[0][0x107]==0xa5);
	teardown(c,h,e);
}
/* control-OUT: staged payload must reach the device model verbatim */
static void control_out(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	/* reserve first: the staged payload is bound to THIS slot's
	 * receipt and the later submit provably picks the same one */
	assert(i9100_ehci_host_native_next_free(e)==0);
	uint64_t tok=0;
	assert(!i9100_ehci_host_native_receipt(e,0,&tok)&&tok);
	unsigned max;uint8_t *cpu=i9100_ehci_host_native_payload(e,tok,&max);
	assert(cpu&&max==I9100_EHCI_STAGE_MAX);
	memset(cpu,0x5c,16);
	/* SET_DESCRIPTOR: OUT direction AND wLength=4 - real data stage;
	 * anonymous submit refuses while a reservation is live */
	static const uint8_t CFG[8]={0x00,7,0,8,0,0,4,0};
	assert(i9100_ehci_host_native_control(e,3,0,64,CFG,0,4,500000)<0);
	assert(i9100_ehci_host_native_control_on(e,tok,3,0,64,CFG,0,4,
		500000)==0);
	struct i9100_ehci_xsw x;
	assert(!drained(e,0,&x));
	assert(x.state==I9100_EHCI_X_DONE);
	assert(nm.setup_len==8&&!memcmp(nm.setup8,CFG,8));
	assert(nm.last_out_len==4&&nm.last_out[0]==0x5c); /* data stage */
	teardown(c,h,e);
}
/* host close is pinned by a live child; release order is enforced */
static void close_barrier(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	assert(i9100_hsic_host_native_close(&h)==I9100_HSIC_BUSY&&h);
	teardown(c,h,e);
}
/* IAA never lands: cancel/close retain every resource; same-owner
 * recovery finishes after the proof exists. */
static void iaa_dead(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	static const uint8_t GET[8]={0x80,6,0,1,0,0,8,0};
	nm.nak=1000;
	assert(i9100_ehci_host_native_control(e,5,0,64,GET,1,8,500000)==0);
	nm.iaa_dead=1;
	assert(i9100_ehci_host_native_cancel(e,0)!=0);
	assert(i9100_ehci_host_native_close(&e)!=0&&e); /* retained */
	assert(dma_model_descriptors==5); /* nothing released */
	nm.iaa_dead=0;nm.nak=0;
	assert(!i9100_ehci_host_native_close(&e)&&!e);
	assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
	c=0;h=0;
}
/* clock loss mid-flight: qualification stops all access; state and
 * resources are retained for same-owner recovery */
static void clock_lost(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	static const uint8_t GET[8]={0x80,6,0,1,0,0,8,0};
	assert(i9100_ehci_host_native_control(e,5,0,64,GET,1,8,500000)==0);
	drive(2); /* engine answers into descriptors anyway */
	nprov.clock_held=0; /* usbhost gate drops */
	assert(i9100_ehci_host_native_poll(e)!=0); /* retire MMIO gated */
	assert(i9100_ehci_host_native_close(&e)!=0&&e);
	nprov.clock_held=1;
	teardown(c,h,e);
}
/* a peer CDC actor may still claim the shared provider while the HC
 * runs - the EHCI runtime never holds the PHY lease */
static void concurrent_cdc(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	struct i9100_hsic_shared_lease l={0,0,0,0};
	assert(!hsic_claim(&nprov.peer_actor,&l)); /* peer lease while running */
	assert(!hsic_release(&nprov.peer_actor,&l));
	teardown(c,h,e);
}
/* cancel on a live link: unlink + IAA reclaim leaves a clean ring */
static void cancel_xfer(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	static const uint8_t GET[8]={0x80,6,0,1,0,0,8,0};
	nm.nak=1000;
	assert(i9100_ehci_host_native_control(e,5,0,64,GET,1,8,500000)==0);
	assert(!i9100_ehci_host_native_cancel(e,0));
	struct i9100_ehci_xsw x;
	assert(!i9100_ehci_host_native_xfer(e,0,&x));
	assert(x.state==I9100_EHCI_X_CANCELLED);
	teardown(c,h,e);
}
/* RESET debt across a dying clock: the assert landed before the
 * provider dropped, so the line may still be asserted.  Close is
 * refused while the deassert is unproven; once the clock returns the
 * same-owner settle performs a real deassert + readback, clears the
 * debt and the object, and the model shows RESET released. */
static void reset_debt(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	static int once;once=0;
	i9100_iodelay_pump=[](unsigned us){(void)us;
		if(!once){once=1;nprov.clock_held=0;}};
	assert(i9100_ehci_host_native_port_reset_budget(e,1,60000)!=0);
	assert(nm.portsc[1]&I9100_EHCI_PSC_RESET); /* still asserted */
	assert(i9100_ehci_host_native_port_reset_debt(e,1)==1);
	assert(i9100_ehci_host_native_close(&e)!=0&&e); /* retained */
	i9100_iodelay_pump=0;nprov.clock_held=1;
	assert(!i9100_ehci_host_native_port_reset_settle(e,1,60000));
	assert(!(nm.portsc[1]&I9100_EHCI_PSC_RESET));
	assert(!i9100_ehci_host_native_port_reset_debt(e,1));
	/* phase 2: the controller's OWN close must settle a fresh debt
	 * inside its locked section once the clock returns - no explicit
	 * settle call, no re-entering public entry. */
	once=0;i9100_iodelay_pump=[](unsigned us){(void)us;
		if(!once){once=1;nprov.clock_held=0;}};
	assert(i9100_ehci_host_native_port_reset_budget(e,1,60000)!=0);
	assert(nm.portsc[1]&I9100_EHCI_PSC_RESET);
	assert(i9100_ehci_host_native_port_reset_debt(e,1)==1);
	i9100_iodelay_pump=0;nprov.clock_held=1;
	assert(!i9100_ehci_host_native_close(&e)&&!e); /* self-settled */
	assert(!(nm.portsc[1]&I9100_EHCI_PSC_RESET));
	teardown(c,h,e);
}
int main()
{
	disabled();control_in();control_out();close_barrier();
	iaa_dead();clock_lost();concurrent_cdc();cancel_xfer();
	reset_debt();
	printf("ehci-native: all scenarios passed\n");
	return 0;
}
