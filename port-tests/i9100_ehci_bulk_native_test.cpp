/* SPDX-License-Identifier: BSD-2-Clause */
/* Native-bridge bulk scenarios: real parent hold / child
 * registration / dma guard / endpoint handles through the bridge. */
#include "i9100_ehci_host_native.h"
#include "i9100_native_parent_model.h"
#include "i9100_ehci_bulk_facade.h"

static int fail(){return 0;}
#include "i9100_emmc_dma_facade.inc"

static struct i9100_ehci_model nm;
static struct i9100_usbdev_bulk ndev;
static struct i9100_hsic_model nprov;
static struct i9100_hsic_host_res res;

#define EREG(o) (memory[0x12580000U][(o)/4U])
#define PHYREG(o) (memory[0x125B0000U][(o)/4U])
#define PMUREG(o) (memory[0x10020000U][(o)/4U])
#define G2REG(o)  (memory[0x11000000U][(o)/4U])
#define EOPS (nm.ext[0]&0xffU)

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
	usbdev_bulk_init(&ndev,&nm,6);
	usbdev_bulk_attach(&ndev,&nm);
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
	for(unsigned k=0;k<200;k++){
		drive(1);
		i9100_ehci_host_native_poll(e);
		if(!i9100_ehci_host_native_xfer(e,slot,x)&&
			x->state!=I9100_EHCI_X_LINKED)return 0;
	}
	return -1;
}
#define OWNER ((uintptr_t)0x0b10cafeU)

/* disabled: bulk endpoints do nothing without an enabled core */
static void disabled(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=0;
	i9100_ehci_host_native *e=0;
	assert(i9100_ehci_host_native_open(0,c,h,1,&e)==I9100_EHCI_DISABLED&&!e);
	teardown(c,h,e);
}
/* full native bulk OUT through real descriptors + endpoint handle;
 * device receives packet-split bytes with sequential toggles. */
static void bulk_out(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	usbdev_bulk_ep(&ndev,2,0);
	uint64_t h2,t;
	assert(!i9100_ehci_host_native_ep_open(e,0xbeef,1,6,2,0,512,OWNER,&h2));
	uint8_t src[1024];unsigned mx=0;
	for(unsigned i=0;i<1024;i++)src[i]=(uint8_t)i;
	assert(i9100_ehci_host_native_reserve(e,&t)>=0);
	uint8_t *p=i9100_ehci_host_native_payload(e,t,&mx);
	assert(p&&mx==I9100_EHCI_STAGE_MAX);
	memcpy(p,src,1024);
	assert(i9100_ehci_host_native_bulk_on(e,t,h2,1024,0,900000)==0);
	struct i9100_ehci_xsw x;
	assert(!drained(e,0,&x));
	assert(x.state==I9100_EHCI_X_DONE);
	assert(ndev.ep[2][0].tx_len==1024&&!memcmp(ndev.ep[2][0].tx,src,1024));
	assert(ndev.ep[2][0].packets==2);
	struct i9100_ehci_ep_status st;
	assert(!i9100_ehci_host_native_ep_status(e,h2,&st));
	assert(st.dt==0&&st.dt_known==1); /* 2 packets: DATA0->1->0 */
	/* drained()'s xfer_status already reaped the terminal result */
	assert(!i9100_ehci_host_native_ep_close(e,h2,OWNER));
	teardown(c,h,e);
}
/* bulk IN short packet + ZLP out flag through native bridge */
static void bulk_in_zlp(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	usbdev_bulk_ep(&ndev,3,1);
	usbdev_bulk_ep(&ndev,3,0);
	uint8_t rx[700];
	for(unsigned i=0;i<700;i++)rx[i]=(uint8_t)(0x70+i);
	usbdev_bulk_rx_fill(&ndev,3,rx,700);
	uint64_t hi,ho,t;
	assert(!i9100_ehci_host_native_ep_open(e,0xbe11,1,6,3,1,512,OWNER,&hi));
	assert(!i9100_ehci_host_native_ep_open(e,0xbe11,1,6,3,0,512,OWNER,&ho));
	assert(i9100_ehci_host_native_reserve(e,&t)>=0);
	assert(i9100_ehci_host_native_bulk_on(e,t,hi,1024,0,900000)==0);
	struct i9100_ehci_xsw x;
	uint8_t dst[1024];unsigned n=0;
	/* collect under the credentialed receipt: retries while LINKED,
	 * reaps with the real delivered byte count when terminal */
	for(unsigned k=0;k<400;k++){
		drive(1);i9100_ehci_host_native_poll(e);
		if(!i9100_ehci_host_native_collect(e,t,&x,dst,sizeof(dst),&n))
			break;
		assert(k<390);
	}
	assert(x.state==I9100_EHCI_X_DONE&&n==700);
	assert(!memcmp(dst,rx,700));
	assert(i9100_ehci_host_native_reserve(e,&t)>=0);
	uint8_t src[512];memset(src,0x5c,512);
	unsigned mx2=0;
	uint8_t *p=i9100_ehci_host_native_payload(e,t,&mx2);
	assert(p);memcpy(p,src,512);
	assert(i9100_ehci_host_native_bulk_on(e,t,ho,512,
		I9100_EHCI_BULK_ZLP,900000)==0);
	assert(!drained(e,(unsigned)(t&0xffU),&x));
	assert(x.state==I9100_EHCI_X_DONE);
	assert(ndev.ep[3][0].tx_len==512&&ndev.ep[3][0].packets==2);
	assert(!i9100_ehci_host_native_ep_close(e,hi,OWNER));
	assert(!i9100_ehci_host_native_ep_close(e,ho,OWNER));
	teardown(c,h,e);
}
/* endpoint open during parent borrow/close window stays safe;
 * controller close refuses while an endpoint is registered. */
static void ep_lifetime(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	uint64_t h2;
	assert(!i9100_ehci_host_native_ep_open(e,0xbe22,1,6,1,0,512,OWNER,&h2));
	/* registered endpoint pins the controller like a consumer */
	assert(i9100_ehci_host_native_close(&e)==I9100_EHCI_BUSY&&e);
	/* a foreign owner cannot close it */
	assert(i9100_ehci_host_native_ep_close(e,h2,OWNER+1)==I9100_EHCI_OWNER);
	assert(!i9100_ehci_host_native_ep_close(e,h2,OWNER));
	assert(!i9100_ehci_host_native_close(&e)&&!e);
	assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* native clear-halt lifecycle: a LINKED CLEAR_FEATURE pins the
 * endpoint (close=BUSY), its DONE verdict resets the pipe, an
 * invalidated handle refuses a NEW request, and a stalled
 * clear-halt does not rewind the endpoint. */
static void clearhalt_lifetime(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	usbdev_bulk_ep(&ndev,2,0);
	uint64_t h2,t;struct i9100_ehci_xsw x;
	struct i9100_ehci_ep_status st;
	uint8_t src[512];memset(src,0x33,512);
	assert(!i9100_ehci_host_native_ep_open(e,0xbe33,1,6,2,0,512,OWNER,&h2));
	ndev.ep[2][0].halt=1; /* device will STALL the data packet */
	assert(i9100_ehci_host_native_reserve(e,&t)>=0);
	uint8_t *p=i9100_ehci_host_native_payload(e,t,0);assert(p);
	memcpy(p,src,512);
	assert(i9100_ehci_host_native_bulk_on(e,t,h2,512,0,900000)==0);
	for(unsigned k=0;k<400;k++){
		drive(1);i9100_ehci_host_native_poll(e);
		if(!i9100_ehci_host_native_collect(e,t,&x,0,0,0))break;
		assert(k<390);}
	assert(x.state==I9100_EHCI_X_STALL);
	assert(!i9100_ehci_host_native_ep_status(e,h2,&st));
	assert(st.halted);
	/* CLEAR_FEATURE pins the endpoint while LINKED: close=BUSY */
	assert(i9100_ehci_host_native_reserve(e,&t)>=0);
	ndev.ep[2][0].halt=0; /* device-side halt clears on the wire
	                       * request; keep halted until DONE lands */
	assert(i9100_ehci_host_native_ep_clear_halt(e,t,h2,900000)>=0);
	assert(i9100_ehci_host_native_ep_close(e,h2,OWNER)==I9100_EHCI_BUSY);
	for(unsigned k=0;k<400;k++){
		drive(1);i9100_ehci_host_native_poll(e);
		if(!i9100_ehci_host_native_collect(e,t,&x,0,0,0))break;
		assert(k<390);}
	assert(x.state==I9100_EHCI_X_DONE);
	assert(ndev.clear_feat==1);
	assert(!i9100_ehci_host_native_ep_status(e,h2,&st));
	assert(!st.halted&&st.dt==0&&st.dt_known==1);
	/* endpoint usable again: real bulk OUT lands */
	assert(i9100_ehci_host_native_reserve(e,&t)>=0);
	p=i9100_ehci_host_native_payload(e,t,0);assert(p);memcpy(p,src,512);
	assert(i9100_ehci_host_native_bulk_on(e,t,h2,512,0,900000)==0);
	for(unsigned k=0;k<400;k++){
		drive(1);i9100_ehci_host_native_poll(e);
		if(!i9100_ehci_host_native_collect(e,t,&x,0,0,0))break;
		assert(k<390);}
	assert(x.state==I9100_EHCI_X_DONE&&ndev.ep[2][0].tx_len==512);
	/* invalidated binding refuses a NEW clear-halt but keeps the
	 * old owner's cleanup rights; the registration still closes. */
	assert(!i9100_ehci_host_native_ep_invalidate(e,0xbe33));
	assert(i9100_ehci_host_native_reserve(e,&t)>=0);
	assert(i9100_ehci_host_native_ep_clear_halt(e,t,h2,900000)<0);
	assert(!i9100_ehci_host_native_cancel_on(e,t));
	assert(!i9100_ehci_host_native_ep_close(e,h2,OWNER));
	teardown(c,h,e);
}

/* pump the EHCI model inside API-internal delays (IAA doorbell) */
static void pump_ehci(unsigned){ehci_tick(&nm);}
/* authoritative progress may live ONLY in an inactive current
 * overlay: the data qTD's memory token is still ACTIVE with the
 * original length while the QH overlay already finished a short
 * IN (U1 ehci-q.c:452-456).  cancel/collect must report the
 * overlay truth byte-exact, and the uncollected result pins the
 * endpoint until reaped. */
static void inactive_overlay_progress(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	usbdev_bulk_ep(&ndev,2,1);
	uint8_t rx[700];for(unsigned i=0;i<700;i++)rx[i]=(uint8_t)(0x30+i);
	usbdev_bulk_rx_fill(&ndev,2,rx,700);
	uint64_t h2,t;struct i9100_ehci_xsw x;
	struct i9100_ehci_host *core=i9100_ehci_host_native_core(e);
	assert(core);
	assert(!i9100_ehci_host_native_ep_open(e,0xbe55,1,6,2,1,512,OWNER,&h2));
	assert(i9100_ehci_host_native_reserve(e,&t)>=0);
	assert(i9100_ehci_host_native_bulk_on(e,t,h2,1024,0,900000)==0);
	/* snapshot the DATA qTD's live token BEFORE the HC advances */
	unsigned sl=(unsigned)(t&0xffU);
	unsigned td_i=core->x[sl].td_slot[core->x[sl].data_td];
	uint32_t *td=(uint32_t *)(nm.desc_cpu+
		(I9100_EHCI_TD0+td_i)*I9100_EHCI_SLOT);
	uint32_t stale=td[2];
	ehci_drive(&nm,1); /* 512+188 short -> 700 bytes, qTD retires */
	assert(ndev.ep[2][1].rx_off==700);
	uint8_t *qh=nm.desc_cpu+core->x[sl].qhs*I9100_EHCI_SLOT;
	assert(!(((const uint32_t *)qh)[6]&I9100_EHCI_TOK_ACTIVE));
	td[2]=stale; /* memory qTD lags the now-INACTIVE current overlay */
	i9100_iodelay_pump=pump_ehci;
	assert(!i9100_ehci_host_native_cancel_on(e,t));
	i9100_iodelay_pump=0;
	/* terminal-but-uncollected still pins the endpoint/close */
	assert(i9100_ehci_host_native_ep_close(e,h2,OWNER)==I9100_EHCI_BUSY);
	uint8_t dst[1024];unsigned n=0;
	assert(!i9100_ehci_host_native_collect(e,t,&x,dst,sizeof(dst),&n));
	assert(n==700&&x.received==700&&x.residual==324);
	assert(!memcmp(dst,rx,700));
	assert(!i9100_ehci_host_native_ep_close(e,h2,OWNER));
	teardown(c,h,e);
}
/* the SAME physical-pipe wire exclusion gates both directions: a
 * LINKED CLEAR_FEATURE blocks new bulk DATA and a LINKED bulk
 * blocks CLEAR_FEATURE - BUSY always preserves the caller's
 * reservation; a different endpoint still runs concurrently. */
static void clr_bulk_order(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	usbdev_bulk_ep(&ndev,2,0);usbdev_bulk_ep(&ndev,3,0);
	uint64_t h2,h3,t,ct,t2,t3;struct i9100_ehci_xsw x;
	struct i9100_ehci_host *core=i9100_ehci_host_native_core(e);
	assert(core);
	assert(!i9100_ehci_host_native_ep_open(e,0xbe66,1,6,2,0,512,OWNER,&h2));
	assert(!i9100_ehci_host_native_ep_open(e,0xbe66,1,6,3,0,512,OWNER,&h3));
	uint8_t src[512];memset(src,0x44,512);
	/* bulk LINKED -> CLEAR_FEATURE is BUSY, its receipt preserved */
	assert(i9100_ehci_host_native_reserve(e,&t)>=0);
	uint8_t *p=i9100_ehci_host_native_payload(e,t,0);assert(p);
	memcpy(p,src,512);
	assert(i9100_ehci_host_native_bulk_on(e,t,h2,512,0,900000)==0);
	assert(i9100_ehci_host_native_reserve(e,&ct)>=0);
	assert(i9100_ehci_host_native_ep_clear_halt(e,ct,h2,900000)==
		I9100_EHCI_BUSY);
	assert(core->x[ct&0xffU].state==I9100_EHCI_X_RESERVED);
	for(unsigned k=0;k<400;k++){drive(1);
		i9100_ehci_host_native_poll(e);
		if(!i9100_ehci_host_native_collect(e,t,&x,0,0,0))break;
		assert(k<390);}
	assert(x.state==I9100_EHCI_X_DONE&&ndev.ep[2][0].tx_len==512);
	/* data retired -> the SAME preserved receipt submits the clear */
	assert(i9100_ehci_host_native_ep_clear_halt(e,ct,h2,900000)>=0);
	/* clear LINKED -> bulk DATA is BUSY, reservation preserved */
	assert(i9100_ehci_host_native_reserve(e,&t2)>=0);
	p=i9100_ehci_host_native_payload(e,t2,0);assert(p);
	memcpy(p,src,512);
	assert(i9100_ehci_host_native_bulk_on(e,t2,h2,512,0,900000)==
		I9100_EHCI_BUSY);
	assert(core->x[t2&0xffU].state==I9100_EHCI_X_RESERVED);
	/* a DIFFERENT physical endpoint still publishes while ep2 is
	 * occupied by the linked clear-halt */
	assert(i9100_ehci_host_native_reserve(e,&t3)>=0);
	p=i9100_ehci_host_native_payload(e,t3,0);assert(p);
	memcpy(p,src,512);
	assert(i9100_ehci_host_native_bulk_on(e,t3,h3,512,0,900000)>=0);
	/* drain both actors; the pinned ep2 reservation then lands */
	for(unsigned k=0;k<400;k++){drive(1);
		i9100_ehci_host_native_poll(e);
		if(!i9100_ehci_host_native_collect(e,ct,&x,0,0,0))break;
		assert(k<390);}
	assert(x.state==I9100_EHCI_X_DONE&&ndev.clear_feat==1);
	for(unsigned k=0;k<400;k++){drive(1);
		i9100_ehci_host_native_poll(e);
		if(!i9100_ehci_host_native_collect(e,t3,&x,0,0,0))break;
		assert(k<390);}
	assert(x.state==I9100_EHCI_X_DONE&&ndev.ep[3][0].tx_len==512);
	assert(i9100_ehci_host_native_bulk_on(e,t2,h2,512,0,900000)>=0);
	for(unsigned k=0;k<400;k++){drive(1);
		i9100_ehci_host_native_poll(e);
		if(!i9100_ehci_host_native_collect(e,t2,&x,0,0,0))break;
		assert(k<390);}
	assert(x.state==I9100_EHCI_X_DONE&&ndev.ep[2][0].tx_len==1024);
	assert(!i9100_ehci_host_native_ep_close(e,h2,OWNER));
	assert(!i9100_ehci_host_native_ep_close(e,h3,OWNER));
	teardown(c,h,e);
}

int main()
{
	disabled();
	bulk_out();
	bulk_in_zlp();
	ep_lifetime();
	clearhalt_lifetime();
	inactive_overlay_progress();
	clr_bulk_order();
	return 0;
}
