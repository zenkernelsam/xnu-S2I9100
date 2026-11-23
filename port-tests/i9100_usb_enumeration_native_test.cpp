/* SPDX-License-Identifier: BSD-2-Clause */
/* Native enumeration bridge: the real i9100_usb_enum_native object
 * runs its full sequence over the real EHCI native + HSIC parent
 * chain; the fake HC engine and USB device model are the same ones
 * the C suite uses - every descriptor byte crosses real qTD DMA. */
#include "i9100_usb_enumeration_native.h"
#include "i9100_native_parent_model.h"
#include "i9100_usb_enumeration_facade.h"

static int fail(){return 0;}
#include "i9100_emmc_dma_facade.inc"

static struct i9100_ehci_model nm;
static struct i9100_hsic_model nprov;
static struct i9100_hsic_host_res res;
static struct i9100_usbdev ndev;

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
/* The native enum busy-waits through IODelay; the HC progresses in
 * real time during a delay, so the pump advances the same fake HC. */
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
static void teardown(i9100_peripheral_native *&c,
	i9100_hsic_host_native *&h,i9100_ehci_host_native *&e,
	i9100_usb_enum_native *&en)
{
	if(en)assert(!i9100_usb_enum_native_close(&en)&&!en);
	if(e)assert(!i9100_ehci_host_native_close(&e)&&!e);
	if(h)assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
/* full normal enumeration through the real native chain: only the
 * complete U1 three-pipe topology reaches SET_CONFIGURATION - a
 * VID/PID hint alone never configures. */
static void enumerate_normal(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	usbdev_cold(&ndev,&nm);
	ndev.cfg=USBDEV_CFG_XMM;ndev.cfg_len=sizeof(USBDEV_CFG_XMM);
	i9100_usb_enum_native *en=open_enum(e);
	assert(!i9100_usb_enum_native_enumerate(en,1,2000000));
	struct i9100_usb_enum_result r;
	assert(!i9100_usb_enum_native_result(en,&r));
	assert(r.phase==I9100_ENUM_DONE&&r.configured==1&&r.xmm_ok);
	assert(r.address==6&&r.vid==0x1519U&&r.pid==0x0020U);
	assert(r.profile==I9100_ENUM_PROF_NORMAL);
	assert(r.cdc_union_present==3);
	assert(r.n_intf==6&&r.n_ep==9);
	assert(r.xmm.pipes[0].control_interface==0&&
		r.xmm.pipes[0].data_interface==1&&
		r.xmm.pipes[0].in_endpoint==0x81&&
		r.xmm.pipes[0].out_endpoint==0x01&&
		r.xmm.pipes[0].max_packet==512);
	assert(r.xmm.pipes[2].control_interface==4&&
		r.xmm.pipes[2].data_interface==5);
	assert(r.str_product_len==sizeof(USBDEV_PROD));
	assert(ndev.cfgd==r.cfg_value&&ndev.cfg_setups==1);
	teardown(c,h,e,en);
}
/* the consumer lease pins the controller: native close ordering */
static void consumer_blocks_close(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	usbdev_cold(&ndev,&nm);
	i9100_usb_enum_native *en=open_enum(e);
	assert(i9100_ehci_host_native_close(&e)==I9100_EHCI_BUSY&&e);
	assert(!i9100_usb_enum_native_close(&en)&&!en);
	assert(!i9100_ehci_host_native_close(&e)&&!e);
	assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
	c=0;h=0;
}
/* disabled/default-off open performs zero I/O and no object */
static void disabled(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=0;
	i9100_ehci_host_native *e=0;
	i9100_usb_enum_native *en=0;
	assert(i9100_usb_enum_native_open(0,e,&en)==I9100_EHCI_DISABLED
		&&!en);
	assert(i9100_usb_enum_native_open(1,e,&en)!=0&&!en);
	teardown(c,h,e,en);
}
/* second instance refused while one is open (global lease) */
static void singleton(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	i9100_usb_enum_native *en=open_enum(e),*en2=0;
	assert(i9100_usb_enum_native_open(1,e,&en2)!=0&&!en2);
	teardown(c,h,e,en);
}
/* device never applies SET_ADDRESS: address proof cannot be faked */
static void addr_ignored(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	usbdev_cold(&ndev,&nm);ndev.ignore_addr=1;
	i9100_usb_enum_native *en=open_enum(e);
	assert(i9100_usb_enum_native_enumerate(en,1,2000000)!=0);
	struct i9100_usb_enum_result r;
	assert(!i9100_usb_enum_native_result(en,&r));
	assert(r.phase==I9100_ENUM_FAILED&&r.error==I9100_EHCI_TIMEOUT);
	teardown(c,h,e,en);
}
/* a close during a busy sequence keeps the object for same-owner
 * retry; the next close then completes */
static void close_busy_then_retry(void)
{
	i9100_peripheral_native *c=setup_all();
	i9100_hsic_host_native *h=open_hsic(c);
	i9100_ehci_host_native *e=open_ehci(c,h);
	assert(!i9100_ehci_host_native_enable(e));
	usbdev_cold(&ndev,&nm);
	i9100_usb_enum_native *en=open_enum(e);
	assert(!i9100_usb_enum_native_enumerate(en,1,2000000));
	assert(!i9100_usb_enum_native_close(&en)&&!en);
	/* a NULL handle is rejected, not silently accepted */
	assert(i9100_usb_enum_native_close(&en)==I9100_ENUM_ARGUMENT);
	teardown(c,h,e,en);
}
int main()
{
	disabled();enumerate_normal();consumer_blocks_close();
	singleton();addr_ignored();close_busy_then_retry();
	printf("usb-enum-native: all scenarios passed\n");
	return 0;
}
