/* SPDX-License-Identifier: BSD-2-Clause */
/* Native device-broker bridge: the real i9100_usb_device_broker
 * object runs over the real EN native + EHCI native + HSIC parent
 * chain; the fake HC engine and combined USB device model are the
 * same ones the C suite uses - every byte crosses real qTD DMA. */
#include "i9100_usb_device_broker_native.h"
#include "i9100_native_parent_model.h"
#include "i9100_usb_device_broker_facade.h"

static int fail(){return 0;}
#include "i9100_emmc_dma_facade.inc"

static struct i9100_ehci_model nm;
static struct i9100_hsic_model nprov;
static struct i9100_hsic_host_res res;
static struct i9100_usbdev_combo ndev;

#define EREG(o) (memory[0x12580000U][(o)/4U])
#define PHYREG(o) (memory[0x125B0000U][(o)/4U])
#define PMUREG(o) (memory[0x10020000U][(o)/4U])
#define G2REG(o)  (memory[0x11000000U][(o)/4U])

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
	if(nm.ext)nm.ext[off/4U]=raw;
	ehci_reg_write(&nm,off,v);
	ehci_tick(&nm);
	return 0;
}
static void iodelay_pump(unsigned){ehci_tick(&nm);}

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
	i9100_iodelay_pump=iodelay_pump;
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
	nm.desc_cpu=dma_model_memory;nm.desc_phys=0x46000000U;
	nm.desc_bytes=4096U;
	for(unsigned i=0;i<4;i++){
		nm.data_cpu[i]=dma_model_memory+4096U*(1+i);
		nm.data_phys[i]=0x46000000U+4096U*(1+i);
	}
	return n;
}
static i9100_usb_enum_native *open_enum(i9100_ehci_host_native *e)
{
	i9100_usb_enum_native *n=0;
	assert(!i9100_usb_enum_native_open(1,e,&n)&&n);
	return n;
}
/* full XMM enumeration through the real native chain; the combo
 * device carries the real three-pipe topology. */
static i9100_usb_enum_native *enumerate_xmm(
	i9100_ehci_host_native *e)
{
	i9100_usb_enum_native *en=open_enum(e);
	combo_cold(&ndev,&nm);
	ndev.ed.cfg=USBDEV_CFG_XMM;
	ndev.ed.cfg_len=sizeof(USBDEV_CFG_XMM);
	assert(!i9100_usb_enum_native_enumerate(en,1,2000000));
	struct i9100_usb_enum_result r;
	assert(!i9100_usb_enum_native_result(en,&r));
	assert(r.phase==I9100_ENUM_DONE&&r.configured&&r.xmm_ok);
	assert(r.address==6&&r.profile==I9100_ENUM_PROF_NORMAL);
	for(unsigned p=0;p<3;p++)for(unsigned d=0;d<2;d++)
		usbdev_bulk_ep(&ndev.bd,
			(d?r.xmm.pipes[p].in_endpoint:
				r.xmm.pipes[p].out_endpoint)&0x7fU,d);
	return en;
}
static i9100_usb_device_broker_native *open_broker(
	i9100_usb_enum_native *en)
{
	i9100_usb_device_broker_native *n=0;
	assert(!i9100_usb_device_broker_native_open(1,en,&n)&&n);
	return n;
}
static void teardown(i9100_peripheral_native *&c,
	i9100_hsic_host_native *&h,i9100_ehci_host_native *&e,
	i9100_usb_enum_native *&en,
	i9100_usb_device_broker_native *&b)
{
	if(b)assert(!i9100_usb_device_broker_native_close(&b)&&!b);
	if(en)assert(!i9100_usb_enum_native_close(&en)&&!en);
	if(e)assert(!i9100_ehci_host_native_close(&e)&&!e);
	if(h)assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* drive a slot until the transfer leaves LINKED: the real
 * controller core lives inside the native wrapper - borrow the
 * core pointer only to READ the fake-HC-visible slot state. */
static void pump_slot(i9100_usb_device_broker_native *b,
	i9100_ehci_host_native *e,uint64_t tok)
{
	unsigned slot=(unsigned)(tok&0xffU),k;
	for(k=0;k<200;k++){i9100_usb_device_broker_native_poll(b);
		struct i9100_ehci_host *ec=
			i9100_ehci_host_native_core(e);
		if(ec&&ec->x[slot].state!=I9100_EHCI_X_LINKED)break;
		ehci_drive(&nm,1);}
}

static void broker_open_close(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	/* all six endpoints live under the EN-verified binding */
	for(unsigned p=0;p<3;p++)for(unsigned d=0;d<2;d++){
		struct i9100_ehci_ep_status st;
		assert(!i9100_usb_device_broker_native_status(b,p,d,&st));
		assert(st.registered&&st.live&&st.mps==512&&st.dev==6);
	}
	/* the bound broker pins the EN native: close refuses */
	assert(i9100_usb_enum_native_close(&en)==I9100_EHCI_BUSY&&en);
	assert(!i9100_usb_device_broker_native_close(&b)&&!b);
	assert(!i9100_usb_enum_native_close(&en)&&!en);
	assert(!i9100_ehci_host_native_close(&e)&&!e);
	assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
	c=0;h=0;
}
static void open_before_enumerate(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	combo_cold(&ndev,&nm);
	i9100_usb_enum_native *en=open_enum(e);
	i9100_usb_device_broker_native *b=0;
	/* no DONE/configured result cache - the broker refuses */
	assert(i9100_usb_device_broker_native_open(1,en,&b)!=0&&!b);
	teardown(c,h,e,en,b);
}
static void disabled(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=0;i9100_ehci_host_native *e=0;
	i9100_usb_enum_native *en=0;
	i9100_usb_device_broker_native *b=0;
	assert(i9100_usb_device_broker_native_open(0,en,&b)==
		I9100_EHCI_DISABLED&&!b);
	assert(i9100_usb_device_broker_native_open(1,en,&b)!=0&&!b);
	teardown(c,h,e,en,b);
}
static void data_io(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	uint8_t src[512],dst[512];
	memset(src,0x3c,sizeof(src));
	usbdev_bulk_rx_fill(&ndev.bd,2,src,512);
	uint64_t t=0;
	assert(!i9100_usb_device_broker_native_reserve(b,0xb0,&t)&&t);
	unsigned cap=0;
	uint8_t *p=i9100_usb_device_broker_native_payload(b,t,&cap);
	assert(p&&cap>=3840);
	memcpy(p,src,512);
	assert(!i9100_usb_device_broker_native_submit(b,t,
		I9100_UDB_RAW,I9100_UDB_OUT,512,0,200000));
	pump_slot(b,e,t);
	struct i9100_usb_broker_result r;
	assert(!i9100_usb_device_broker_native_collect(b,t,&r,0,0,0));
	assert(r.xfer.state==I9100_EHCI_X_DONE&&r.pipe==I9100_UDB_RAW);
	assert(!i9100_usb_device_broker_native_reserve(b,0xb0,&t));
	assert(!i9100_usb_device_broker_native_submit(b,t,
		I9100_UDB_RAW,I9100_UDB_IN,512,0,200000));
	pump_slot(b,e,t);
	unsigned n=0;
	assert(!i9100_usb_device_broker_native_collect(b,t,&r,
		dst,sizeof(dst),&n));
	assert(r.xfer.state==I9100_EHCI_X_DONE&&n==512&&r.epoch==1);
	assert(!memcmp(dst,src,512));
	assert(ndev.bd.ep[2][0].tx_len==512);
	teardown(c,h,e,en,b);
}
static void invalidate_settles(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	uint8_t src[512];memset(src,0x51,sizeof(src));
	usbdev_bulk_rx_fill(&ndev.bd,2,src,512);
	ndev.bd.ep[2][1].nak=60;
	uint64_t t=0;
	assert(!i9100_usb_device_broker_native_reserve(b,0xb0,&t));
	assert(!i9100_usb_device_broker_native_submit(b,t,
		I9100_UDB_RAW,I9100_UDB_IN,512,0,2000000));
	assert(!i9100_usb_device_broker_native_invalidate(b));
	uint64_t t2=0;
	assert(i9100_usb_device_broker_native_reserve(b,0xb0,&t2)!=0);
	assert(i9100_usb_device_broker_native_clear_halt(b,t,
		I9100_UDB_RAW,I9100_UDB_IN,1000)==I9100_ENUM_STATE);
	pump_slot(b,e,t);
	struct i9100_usb_broker_result r;
	uint8_t dst[512];unsigned n=0;
	assert(!i9100_usb_device_broker_native_collect(b,t,&r,
		dst,sizeof(dst),&n));
	assert(n==512&&r.epoch==1&&r.owner==0xb0);
	teardown(c,h,e,en,b);
}
static void constructor_parent_borrow(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	/* a live native borrow pins the EN object: close refuses
	 * instead of freeing under the borrower's feet */
	assert(!i9100_usb_enum_native_borrow(en));
	assert(i9100_usb_enum_native_close(&en)==I9100_EHCI_BUSY&&en);
	i9100_usb_enum_native_unborrow(en);
	i9100_usb_device_broker_native *b=open_broker(en);
	assert(!i9100_usb_device_broker_native_borrow(b));
	assert(i9100_usb_device_broker_native_close(&b)==
		I9100_EHCI_BUSY&&b);
	i9100_usb_device_broker_native_unborrow(b);
	teardown(c,h,e,en,b);
}
static void roundtrip(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	/* detach barrier -> owner settles -> full unbind -> the
	 * SAME en re-enumerates to epoch 2 -> new broker. */
	assert(!i9100_usb_device_broker_native_invalidate(b));
	assert(!i9100_usb_device_broker_native_close(&b)&&!b);
	ndev.ed.addr=0;usbdev_bulk_init(&ndev.bd,&nm,6);
	assert(!i9100_usb_enum_native_enumerate(en,1,2000000));
	struct i9100_usb_enum_result r;
	assert(!i9100_usb_enum_native_result(en,&r));
	assert(r.configured&&r.xmm_ok);
	for(unsigned p=0;p<3;p++)for(unsigned d=0;d<2;d++)
		usbdev_bulk_ep(&ndev.bd,
			(d?r.xmm.pipes[p].in_endpoint:
				r.xmm.pipes[p].out_endpoint)&0x7fU,d);
	b=open_broker(en);
	struct i9100_usb_device_broker *core=
		i9100_usb_device_broker_native_core(b);
	assert(core&&core->dev_gen==2&&core->valid&&core->bound==6);
	uint8_t src[512];memset(src,0x42,sizeof(src));
	usbdev_bulk_rx_fill(&ndev.bd,2,src,512);
	uint64_t t=0;
	assert(!i9100_usb_device_broker_native_reserve(b,0xb0,&t));
	assert(!i9100_usb_device_broker_native_submit(b,t,
		I9100_UDB_RAW,I9100_UDB_IN,512,0,200000));
	pump_slot(b,e,t);
	struct i9100_usb_broker_result br;
	uint8_t dst[512];unsigned n=0;
	assert(!i9100_usb_device_broker_native_collect(b,t,&br,
		dst,sizeof(dst),&n));
	assert(br.epoch==2&&n==512);
	teardown(c,h,e,en,b);
}
/* Init-failure retention: when the C init cannot unwind its own
 * EN child hold (injected release-lock failure), the wrapper must
 * NOT free the object - the caller gets the live retained broker
 * and finishes through a normal close. */
static int (*saved_elock)(void *);
static unsigned elock_calls;
static int release_failing_elock(void *p)
{if(++elock_calls==3)return -1;return saved_elock(p);}
static void retained_init_failure(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	combo_cold(&ndev,&nm);
	i9100_usb_enum_native *en=open_enum(e);
	struct i9100_usb_enum *ec=i9100_usb_enum_native_core(en);
	saved_elock=ec->io.lock;ec->io.lock=release_failing_elock;
	i9100_usb_device_broker_native *b=0;
	int rc=i9100_usb_device_broker_native_open(1,en,&b);
	ec->io.lock=saved_elock;
	/* retained object: error AND a live handle (children=1) */
	assert(rc&&b&&ec->children==1);
	assert(!i9100_usb_device_broker_native_close(&b)&&!b);
	assert(!ec->children);
	teardown(c,h,e,en,b);
}
/* Real construction window: the FIRST en->io.lock call inside
 * i9100_usb_device_broker_native_open is the core child_hold's -
 * at that instant the native construction borrow is live but the
 * core's own child hold has not landed yet.  A legal parent
 * close and an HC close inside that exact window both report
 * BUSY: nothing is freed under the borrower's feet.  No manual
 * pre-borrow is staged - the loan under test is the one the real
 * open path itself takes. */
static int (*cw_saved_lock)(void *);
static unsigned cw_hits;
static i9100_usb_enum_native *cw_en;
static i9100_ehci_host_native *cw_ehci;
static int cw_lock(void *p)
{
	if(++cw_hits==1){
		i9100_usb_enum_native *e=cw_en;
		assert(i9100_usb_enum_native_close(&e)==
			I9100_EHCI_BUSY&&e==cw_en);
		i9100_ehci_host_native *h=cw_ehci;
		assert(i9100_ehci_host_native_close(&h)==
			I9100_EHCI_BUSY&&h==cw_ehci);
	}
	return cw_saved_lock(p);
}
static int rejecting_en_lock(void *){return -1;}
static void construction_window(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	struct i9100_usb_enum *ec=i9100_usb_enum_native_core(en);
	assert(ec);
	/* allocator failures 1/2/3 (IOMalloc, lifecycle lock, work
	 * lock): each refused open unwinds exactly - no retained
	 * object, the construction borrow paired back, the parent
	 * still fully owned by the test. */
	for(unsigned f=1;f<=3;f++){
		i9100_usb_device_broker_native *b=0;
		fail_alloc=allocations+f;
		assert(i9100_usb_device_broker_native_open(1,en,&b)
			!=0&&!b);
		fail_alloc=0;
	}
	/* EN lock rejection on the real child-hold path: open fails
	 * cleanly - the same exact unwind, nothing retained. */
	cw_saved_lock=ec->io.lock;ec->io.lock=rejecting_en_lock;
	{i9100_usb_device_broker_native *b=0;
	 assert(i9100_usb_device_broker_native_open(1,en,&b)!=0&&!b);}
	ec->io.lock=cw_saved_lock;
	/* the refused opens left nothing pinned: the EN reports no
	 * children and no workers leaked from the failed paths. */
	assert(!ec->children&&!ec->workers);
	/* real construction window: hook the first EN lock
	 * acquisition inside the actual open path. */
	cw_en=en;cw_ehci=e;cw_hits=0;
	cw_saved_lock=ec->io.lock;ec->io.lock=cw_lock;
	i9100_usb_device_broker_native *b=0;
	assert(!i9100_usb_device_broker_native_open(1,en,&b)&&b);
	ec->io.lock=cw_saved_lock;
	assert(cw_hits>=1&&ec->children==1);
	/* the landed child hold is the real guard now: the parent
	 * still refuses close until the broker goes away. */
	assert(i9100_usb_enum_native_close(&en)==I9100_EHCI_BUSY&&en);
	teardown(c,h,e,en,b);
}
/* Terminal-lifecycle gate at the native layer: inject a single
 * HC lock refusal at the port release inside the real native
 * EN close - the half-released object (address gone, port held,
 * closing sealed) refuses every admission: broker open, enum
 * re-enumerate.  A same-owner native close retry finishes the
 * release and the whole chain tears down with zero leaks. */
static int (*cg_saved_lock)(void *);
static unsigned cg_calls;
static int cg_fail_second(void *p)
{if(++cg_calls==2)return -1;return cg_saved_lock(p);}
static void closing_gate(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	assert(!i9100_usb_device_broker_native_close(&b)&&!b);
	struct i9100_ehci_host *ec=
		i9100_ehci_host_native_core(e);
	struct i9100_usb_enum *enc=
		i9100_usb_enum_native_core(en);
	assert(ec&&enc);
	/* the second HC lock acquisition inside enum_close - the
	 * port release - refuses once. */
	cg_saved_lock=ec->io.lock;ec->io.lock=cg_fail_second;
	cg_calls=0;
	assert(i9100_usb_enum_native_close(&en)==
		I9100_EHCI_BUSY&&en);
	ec->io.lock=cg_saved_lock;
	assert(enc->claimed_addr==-1&&enc->claimed_port==1&&
		enc->device_valid&&enc->closing);
	/* every native admission path refuses on the sealed
	 * object: broker open (child hold) and re-enumerate. */
	assert(i9100_usb_device_broker_native_open(1,en,&b)!=0&&!b);
	assert(i9100_usb_enum_native_enumerate(en,1,1000)==
		I9100_ENUM_STATE);
	/* same-owner retry finishes: port + consumer + object all
	 * released (the C model proves the field-level teardown;
	 * here the core is freed so only the return contract is
	 * checkable), then the chain closes with nothing pinned. */
	assert(!i9100_usb_enum_native_close(&en)&&!en);
	teardown(c,h,e,en,b);
}
/* A RESERVED receipt is real close debt at the native layer too:
 * close propagates BUSY and keeps the object alive. */
static void reserved_close(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	uint64_t t=0;
	assert(!i9100_usb_device_broker_native_reserve(b,0xb0,&t));
	assert(i9100_usb_device_broker_native_close(&b)==
		I9100_EHCI_BUSY&&b);
	assert(!i9100_usb_device_broker_native_cancel(b,t));
	assert(!i9100_usb_device_broker_native_close(&b)&&!b);
	teardown(c,h,e,en,b);
}
int main()
{
	disabled();open_before_enumerate();broker_open_close();
	data_io();invalidate_settles();constructor_parent_borrow();
	roundtrip();retained_init_failure();construction_window();
	closing_gate();reserved_close();
	printf("usb-device-broker-native: all scenarios passed\n");
	return 0;
}
