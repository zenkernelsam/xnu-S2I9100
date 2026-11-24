/* SPDX-License-Identifier: BSD-2-Clause */
/* Native-object lifecycle for the SIPC4 transport: the REAL
 * construction chain peripheral -> hsic -> ehci -> enum -> broker
 * -> transport runs through the actual native wrappers, the real
 * EHCI control+bulk engine, the combined XMM device model and
 * the real codec - every byte crosses real qTD DMA. */
#include "i9100_sipc4_transport_native.h"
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
#define CONSUMER ((uintptr_t)0xc011ec7U)
#define OWNER1 ((uintptr_t)0x5a11ceU)
#define OWNER2 ((uintptr_t)0x5a22ceU)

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
/* full XMM enumeration through the real native chain. */
static i9100_usb_enum_native *enumerate_xmm(
	i9100_ehci_host_native *e)
{
	i9100_usb_enum_native *en=0;
	assert(!i9100_usb_enum_native_open(1,e,&en)&&en);
	combo_cold(&ndev,&nm);
	ndev.ed.cfg=USBDEV_CFG_XMM;
	ndev.ed.cfg_len=sizeof(USBDEV_CFG_XMM);
	assert(!i9100_usb_enum_native_enumerate(en,1,2000000));
	struct i9100_usb_enum_result r;
	assert(!i9100_usb_enum_native_result(en,&r));
	assert(r.phase==I9100_ENUM_DONE&&r.configured&&r.xmm_ok);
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
static i9100_sipc4_transport_native *open_transport(
	i9100_usb_device_broker_native *b)
{
	i9100_sipc4_transport_native *t=0;
	assert(!i9100_sipc4_transport_native_open(1,b,42,1,
		CONSUMER,&t)&&t);
	return t;
}
/* bounded pump+drive: each pump step is counted, each drive is
 * 10us of real model time. */
static void drive_t(i9100_sipc4_transport_native *t,unsigned n)
{
	while(n--){i9100_sipc4_transport_native_pump(t,8);
		ehci_drive(&nm,4);}
}
/* Settling close at the native layer: armed receipts are real
 * debt - the same owner pumps them to cancel+reap, then close
 * ends clean.  Bounded like everything else. */
static void settle_close(i9100_sipc4_transport_native *&t)
{
	unsigned k;int rc;
	for(k=0;k<400;k++){
		rc=i9100_sipc4_transport_native_close(&t);
		if(rc!=I9100_EHCI_BUSY){assert(!rc&&!t);return;}
		drive_t(t,1);
	}
	assert(0);
}
static void teardown(i9100_peripheral_native *&c,
	i9100_hsic_host_native *&h,i9100_ehci_host_native *&e,
	i9100_usb_enum_native *&en,
	i9100_usb_device_broker_native *&b,
	i9100_sipc4_transport_native *&t)
{
	if(t)settle_close(t);
	if(b)assert(!i9100_usb_device_broker_native_close(&b)&&!b);
	if(en)assert(!i9100_usb_enum_native_close(&en)&&!en);
	if(e)assert(!i9100_ehci_host_native_close(&e)&&!e);
	if(h)assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
static unsigned in_ep(i9100_usb_enum_native *en,unsigned p)
{
	struct i9100_usb_enum_result r;
	i9100_usb_enum_native_result(en,&r);
	return r.xmm.pipes[p].in_endpoint&0x7fU;
}
static unsigned out_ep(i9100_usb_enum_native *en,unsigned p)
{
	struct i9100_usb_enum_result r;
	i9100_usb_enum_native_result(en,&r);
	return r.xmm.pipes[p].out_endpoint&0x7fU;
}

static void open_close(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	i9100_sipc4_transport_native *t=open_transport(b);
	struct i9100_sipc4_transport *core=
		i9100_sipc4_transport_native_core(t);
	assert(core&&core->child_pin&&core->version==42&&
		core->aligned==1&&core->valid);
	assert(i9100_usb_device_broker_native_core(b)->children==1);
	/* a second open while one lives: global lease refuses */
	{
		i9100_sipc4_transport_native *t2=0;
		assert(i9100_sipc4_transport_native_open(1,b,42,1,
			CONSUMER,&t2)==I9100_EHCI_BUSY&&!t2);
	}
	teardown(c,h,e,en,b,t);
}
/* Real wire round-trip through the native bridge: an encoded
 * FMT frame IN delivers a byte-exact message; a native send
 * lands the real encode image in the device capture. */
static void roundtrip(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	i9100_sipc4_transport_native *t=open_transport(b);
	uint8_t pl[120],wire[4100],got[256],want[4100];
	unsigned u,n=0,k;uint64_t j;
	struct i9100_s4t_message meta;
	struct i9100_s4t_tx_result res;
	for(k=0;k<120;k++)pl[k]=(uint8_t)(k+3);
	assert(!i9100_sipc4_encode(I9100_SIPC_FMT,6,0x2a,pl,120,1,
		wire,sizeof(wire),&u));
	usbdev_bulk_rx_fill(&ndev.bd,in_ep(en,0),wire,u);
	for(k=0;k<800;k++){
		drive_t(t,1);
		if(!i9100_sipc4_transport_native_recv(t,CONSUMER,0,
			&meta,got,sizeof(got),&n))break;
	}
	assert(n==120&&!memcmp(got,pl,120)&&meta.channel==0&&
		meta.control==0x2a&&meta.format==1);
	assert(!i9100_sipc4_transport_native_send(t,OWNER1,0,6,
		0x2a,pl,120,&j)&&j);
	assert(!i9100_sipc4_encode(I9100_SIPC_FMT,6,0x2a,pl,120,1,
		want,sizeof(want),&u));
	for(k=0;k<800;k++){
		drive_t(t,1);
		if(!i9100_sipc4_transport_native_tx_collect(t,j,OWNER1,
			&res))break;
	}
	assert(res.completed==u&&res.error==0&&
		res.epoch==meta.epoch);
	assert(!memcmp(ndev.bd.ep[out_ep(en,0)][0].tx,want,u));
	teardown(c,h,e,en,b,t);
}
/* A real native borrow pins the transport against close. */
static void borrow_pins_close(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	i9100_sipc4_transport_native *t=open_transport(b);
	assert(!i9100_sipc4_transport_native_borrow(t));
	assert(i9100_sipc4_transport_native_close(&t)==
		I9100_EHCI_BUSY&&t);
	i9100_sipc4_transport_native_unborrow(t);
	settle_close(t);
	teardown(c,h,e,en,b,t);
}
/* The broker child pin is real: direct parent close while a
 * transport lives reports BUSY and releases nothing - broker
 * work keeps running through the transport's own path. */
static void parent_close_pinned(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	i9100_sipc4_transport_native *t=open_transport(b);
	assert(i9100_usb_device_broker_native_close(&b)==
		I9100_EHCI_BUSY&&b);
	/* still usable: a send crosses the real wire */
	{
		uint8_t pl[24]={7};uint64_t j;unsigned k;
		struct i9100_s4t_tx_result res;
		assert(!i9100_sipc4_transport_native_send(t,OWNER1,0,
			1,0,pl,24,&j));
		for(k=0;k<800;k++){
			drive_t(t,1);
			if(!i9100_sipc4_transport_native_tx_collect(t,j,
				OWNER1,&res))break;
		}
		assert(res.error==0&&res.completed>0);
	}
	settle_close(t);
	assert(!i9100_usb_device_broker_native_close(&b)&&!b);
	teardown(c,h,e,en,b,t);
}
/* Construction failure on a dead binding: the enabled attach
 * refuses, the broker pin is rolled back exactly and nothing
 * retained is left behind - the parent stays fully owned. */
static void dead_binding_refused(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	assert(!i9100_usb_device_broker_native_invalidate(b));
	i9100_sipc4_transport_native *t=0;
	assert(i9100_sipc4_transport_native_open(1,b,42,1,
		CONSUMER,&t)!=0);
	if(t)settle_close(t);
	assert(!i9100_usb_device_broker_native_core(b)->children);
	teardown(c,h,e,en,b,t);
}
/* Allocation-failure sweep at native open: each injection either
 * unwinds completely or returns a retained object the same owner
 * can close - the global lease never leaks. */
static void alloc_failures(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	for(unsigned f=1;f<=3;f++){
		i9100_sipc4_transport_native *t=0;
		fail_alloc=allocations+f;
		assert(i9100_sipc4_transport_native_open(1,b,42,1,
			CONSUMER,&t)!=0&&!t);
		fail_alloc=0;
	}
	assert(!i9100_usb_device_broker_native_core(b)->children);
	i9100_sipc4_transport_native *t=open_transport(b);
	teardown(c,h,e,en,b,t);
}
/* Close with real debt is BUSY until the same owner settles it
 * through pump - nothing freed, nothing leaked. */
static void close_busy(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=enumerate_xmm(e);
	i9100_usb_device_broker_native *b=open_broker(en);
	i9100_sipc4_transport_native *t=open_transport(b);
	uint8_t pl[32]={9};uint64_t j;unsigned k;
	struct i9100_s4t_tx_result res;
	assert(!i9100_sipc4_transport_native_send(t,OWNER1,0,1,0,
		pl,32,&j));
	assert(i9100_sipc4_transport_native_close(&t)==
		I9100_EHCI_BUSY&&t);
	for(k=0;k<800;k++){
		drive_t(t,1);
		if(!i9100_sipc4_transport_native_tx_collect(t,j,OWNER1,
			&res))break;
	}
	for(k=0;k<160;k++)drive_t(t,1);
	settle_close(t);
	teardown(c,h,e,en,b,t);
}
int main()
{
	open_close();roundtrip();borrow_pins_close();
	parent_close_pinned();dead_binding_refused();
	alloc_failures();close_busy();
	printf("sipc4-transport-native: all scenarios passed\n");
	return 0;
}
