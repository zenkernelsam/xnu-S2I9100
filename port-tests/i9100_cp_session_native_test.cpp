/* SPDX-License-Identifier: BSD-2-Clause */
/* Native EN snapshot adapter: the real borrow/core/unborrow window
 * over the real EN native object; the fake HC + device model are
 * the same ones the C suite uses. Wrapped borrow/unborrow count
 * pairing, prove close is BUSY inside our borrow window and that
 * no hardware write rides along. */
#include "i9100_cp_session_native.h"
#include "i9100_native_parent_model.h"
#include "i9100_usb_enumeration_facade.h"
#include <vector>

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

static unsigned n_wr;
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
	n_wr++;
	if(nm.ext)nm.ext[off/4U]=raw;
	ehci_reg_write(&nm,off,v);
	ehci_tick(&nm);
	return 0;
}
/* borrow wrap: failure injection, pair counting and the live close
 * probe inside the borrowed window. */
static int wrap_borrow_rc;
static unsigned n_borrow,n_unborrow,close_probe,close_busy;
extern "C" int __real_i9100_usb_enum_native_borrow(i9100_usb_enum_native*);
extern "C" int __wrap_i9100_usb_enum_native_borrow(i9100_usb_enum_native *n)
{
	if(wrap_borrow_rc)return wrap_borrow_rc;
	int rc=__real_i9100_usb_enum_native_borrow(n);
	if(!rc){n_borrow++;
		if(close_probe){i9100_usb_enum_native *tmp=n;
			if(i9100_usb_enum_native_close(&tmp)==I9100_EHCI_BUSY
				&&tmp)close_busy++;}}
	return rc;
}
extern "C" void __real_i9100_usb_enum_native_unborrow(i9100_usb_enum_native*);
extern "C" void __wrap_i9100_usb_enum_native_unborrow(i9100_usb_enum_native *n)
{n_unborrow++;__real_i9100_usb_enum_native_unborrow(n);}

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
	n_wr=n_borrow=n_unborrow=close_probe=close_busy=0;
	wrap_borrow_rc=0;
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
	i9100_hsic_host_native *&h,i9100_ehci_host_native *&e,
	i9100_usb_enum_native *&en)
{
	if(en)assert(!i9100_usb_enum_native_close(&en)&&!en);
	if(e)assert(!i9100_ehci_host_native_close(&e)&&!e);
	if(h)assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
	c=0;h=0;e=0;
}
static i9100_peripheral_native *chain(i9100_hsic_host_native **h,
	i9100_ehci_host_native **e,i9100_usb_enum_native **en)
{
	i9100_peripheral_native *c=setup_all();
	*en=0;
	*h=open_hsic(c);*e=open_ehci(c,*h);
	assert(!i9100_ehci_host_native_enable(*e));
	usbdev_cold(&ndev,&nm);
	ndev.cfg=USBDEV_CFG_XMM;ndev.cfg_len=sizeof(USBDEV_CFG_XMM);
	assert(!i9100_usb_enum_native_open(1,*e,en)&&*en);
	assert(!i9100_usb_enum_native_enumerate(*en,1,2000000));
	return c;
}
static void t_snapshot_normal(void)
{
	i9100_hsic_host_native *h;i9100_ehci_host_native *e;
	i9100_usb_enum_native *en;
	i9100_peripheral_native *c=chain(&h,&e,&en);
	struct i9100_en_snapshot sn;memset(&sn,0,sizeof(sn));
	unsigned w0=n_wr,b0=n_borrow,u0=n_unborrow;
	assert(!i9100_cp_session_native_en_snapshot(1,en,&sn));
	assert(sn.valid==1&&sn.binding.valid==1);
	assert(sn.binding.vid==0x1519U&&sn.binding.pid==0x0020U);
	assert(sn.result.phase==I9100_ENUM_DONE&&sn.result.xmm_ok);
	assert(sn.flags&I9100_EN_SNAP_CMD_UNKNOWN);
	assert(!(sn.flags&I9100_EN_SNAP_SEAL_SHIFTED));
	assert(n_borrow==b0+1&&n_unborrow==u0+1); /* exactly paired */
	assert(n_wr==w0);                          /* zero HC writes */
	teardown(c,h,e,en);
}
static void t_snapshot_disabled(void)
{
	i9100_hsic_host_native *h;i9100_ehci_host_native *e;
	i9100_usb_enum_native *en;
	i9100_peripheral_native *c=chain(&h,&e,&en);
	struct i9100_en_snapshot sn;memset(&sn,0xa5,sizeof(sn));
	unsigned b0=n_borrow;
	assert(i9100_cp_session_native_en_snapshot(0,en,&sn)==
		I9100_CPS_DISABLED);
	assert(n_borrow==b0);                      /* no parent touch */
	assert(((uint8_t*)&sn)[0]==0xa5);          /* out untouched */
	teardown(c,h,e,en);
}
static void t_snapshot_args(void)
{
	i9100_hsic_host_native *h;i9100_ehci_host_native *e;
	i9100_usb_enum_native *en;
	i9100_peripheral_native *c=chain(&h,&e,&en);
	struct i9100_en_snapshot sn;
	assert(i9100_cp_session_native_en_snapshot(1,0,&sn)==
		I9100_CPS_ARGUMENT);
	assert(i9100_cp_session_native_en_snapshot(1,en,0)==
		I9100_CPS_ARGUMENT);
	teardown(c,h,e,en);
}
static void t_snapshot_borrow_fail(void)
{
	i9100_hsic_host_native *h;i9100_ehci_host_native *e;
	i9100_usb_enum_native *en;
	i9100_peripheral_native *c=chain(&h,&e,&en);
	struct i9100_en_snapshot sn;memset(&sn,0xa5,sizeof(sn));
	unsigned u0=n_unborrow;
	wrap_borrow_rc=I9100_EHCI_BUSY;
	int rc=i9100_cp_session_native_en_snapshot(1,en,&sn);
	assert(rc==I9100_EHCI_BUSY);
	/* nonzero return: the caller must not consume - out is
	 * byte-for-byte untouched, no diagnostic write, no unborrow. */
	assert(((uint8_t*)&sn)[0]==0xa5&&sn.valid==0xa5a5a5a5U);
	assert(n_unborrow==u0);
	wrap_borrow_rc=0;
	teardown(c,h,e,en);
}
/* an out that aliases the real native prefix, the core object OR
 * the private tail (reserved/borrows live at core end) is refused
 * BEFORE any borrow attempt - the EN owner's own extent check
 * covers the true [n, n+sizeof(*n)) span, so an injected borrow
 * failure proves the check ran first and the parent memory is
 * byte-identical through the whole object. */
static void t_partial_alias_refusal(void)
{
	i9100_hsic_host_native *h;i9100_ehci_host_native *e;
	i9100_usb_enum_native *en;
	i9100_peripheral_native *c=chain(&h,&e,&en);
	unsigned char *raw=(unsigned char *)en;
	struct i9100_usb_enum *core=i9100_usb_enum_native_core(en);
	/* the tail is exactly reserved+borrows: cover the real object
	 * end without knowing the private sizeof. */
	size_t bytes=(unsigned char *)core-raw+sizeof(*core)+8;
	std::vector<unsigned char> orig(bytes);
	memcpy(orig.data(),raw,bytes);
	unsigned b0=n_borrow;
	wrap_borrow_rc=I9100_EHCI_BUSY;
	struct i9100_en_snapshot *ov=(struct i9100_en_snapshot *)(raw+8);
	assert(i9100_cp_session_native_en_snapshot(1,en,ov)==
		I9100_CPS_ARGUMENT);
	assert(!memcmp(orig.data(),raw,bytes));   /* parent untouched */
	ov=(struct i9100_en_snapshot *)((unsigned char *)core+8);
	assert(i9100_cp_session_native_en_snapshot(1,en,ov)==
		I9100_CPS_ARGUMENT);
	assert(!memcmp(orig.data(),raw,bytes));
	ov=(struct i9100_en_snapshot *)((unsigned char *)core+
		sizeof(*core)-16);
	assert(i9100_cp_session_native_en_snapshot(1,en,ov)==
		I9100_CPS_ARGUMENT);                  /* core tail alias */
	assert(!memcmp(orig.data(),raw,bytes));
	ov=(struct i9100_en_snapshot *)(core+1);  /* private tail start */
	assert(i9100_cp_session_native_en_snapshot(1,en,ov)==
		I9100_CPS_ARGUMENT);
	assert(!memcmp(orig.data(),raw,bytes));   /* tail untouched too */
	assert(n_borrow==b0);                     /* borrow never ran */
	wrap_borrow_rc=0;
	teardown(c,h,e,en);
}
/* a refused EN io.lock inside the real borrowed window publishes
 * EN_IO_BUSY + valid=0 with proven before/after diagnostics - the
 * borrow still unborrows exactly once. */
static int fail_io_lock(void *){return -5;}
/* the EN owner's extent API itself: NULL/zero/wrapped spans refuse,
 * a real external buffer passes, and prefix/core/tail all refuse -
 * the check performs no borrow and writes nothing. */
static void t_extent_api(void)
{
	i9100_hsic_host_native *h;i9100_ehci_host_native *e;
	i9100_usb_enum_native *en;
	i9100_peripheral_native *c=chain(&h,&e,&en);
	struct i9100_usb_enum *core=i9100_usb_enum_native_core(en);
	struct i9100_en_snapshot sn;
	unsigned b0=n_borrow;
	assert(i9100_usb_enum_native_output_separate(0,&sn,sizeof(sn)));
	assert(i9100_usb_enum_native_output_separate(en,0,sizeof(sn)));
	assert(i9100_usb_enum_native_output_separate(en,&sn,0));
	assert(i9100_usb_enum_native_output_separate(en,
		(void *)(~(uintptr_t)0xff),(unsigned long)0x200));
	assert(!i9100_usb_enum_native_output_separate(en,&sn,sizeof(sn)));
	assert(i9100_usb_enum_native_output_separate(en,(void *)en,8));
	assert(i9100_usb_enum_native_output_separate(en,core,8));
	assert(i9100_usb_enum_native_output_separate(en,core+1,8));
	/* one byte INTO the live allocation: alignment refuses before
	 * any member read - under UBSan an n->reserved read here would
	 * abort the suite, so a clean ARGUMENT proves the order. */
	assert(i9100_usb_enum_native_output_separate(
		(i9100_usb_enum_native *)((unsigned char *)en+1),
		&sn,sizeof(sn)));
	/* a wrapping out span refuses on pure arithmetic - the API
	 * never needs readable storage at the out address. */
	assert(i9100_usb_enum_native_output_separate(en,
		(void *)(uintptr_t)-8,sizeof(sn)));
	assert(n_borrow==b0);                     /* pure query */
	teardown(c,h,e,en);
}
/* the same before-deref discipline on the observer path: en_n+1
 * or a wrapping out is ARGUMENT before any borrow attempt and
 * leaves out byte-untouched. */
static void t_misaligned_en(void)
{
	i9100_hsic_host_native *h;i9100_ehci_host_native *e;
	i9100_usb_enum_native *en;
	i9100_peripheral_native *c=chain(&h,&e,&en);
	struct i9100_en_snapshot sn;memset(&sn,0xa5,sizeof(sn));
	unsigned b0=n_borrow;
	assert(i9100_cp_session_native_en_snapshot(1,
		(i9100_usb_enum_native *)((unsigned char *)en+1),
		&sn)==I9100_CPS_ARGUMENT);
	assert(((uint8_t *)&sn)[0]==0xa5);
	assert(i9100_cp_session_native_en_snapshot(1,en,
		(struct i9100_en_snapshot *)(uintptr_t)-8)==
		I9100_CPS_ARGUMENT);
	assert(((uint8_t *)&sn)[0]==0xa5);
	assert(n_borrow==b0);                     /* borrow never ran */
	teardown(c,h,e,en);
}
static void t_io_busy_real(void)
{
	i9100_hsic_host_native *h;i9100_ehci_host_native *e;
	i9100_usb_enum_native *en;
	i9100_peripheral_native *c=chain(&h,&e,&en);
	struct i9100_usb_enum *core=i9100_usb_enum_native_core(en);
	struct i9100_en_snapshot sn;memset(&sn,0,sizeof(sn));
	unsigned b0=n_borrow,u0=n_unborrow;
	int (*saved)(void *)=core->io.lock;
	core->io.lock=fail_io_lock;
	assert(!i9100_cp_session_native_en_snapshot(1,en,&sn));
	core->io.lock=saved;
	assert(sn.valid==0&&sn.error==I9100_CPS_EN_IO_BUSY);
	assert(sn.result.phase==0&&sn.binding.valid==0);
	assert(sn.diag_valid&I9100_EN_SNAP_DV_SEAL);
	assert(!(sn.diag_valid&I9100_EN_SNAP_DV_LIFECYCLE));
	assert(n_borrow==b0+1&&n_unborrow==u0+1);
	teardown(c,h,e,en);
}
static void t_borrow_window_close(void)
{
	i9100_hsic_host_native *h;i9100_ehci_host_native *e;
	i9100_usb_enum_native *en;
	i9100_peripheral_native *c=chain(&h,&e,&en);
	struct i9100_en_snapshot sn;
	close_probe=1;
	assert(!i9100_cp_session_native_en_snapshot(1,en,&sn));
	assert(sn.valid==1);
	assert(close_busy==1);                     /* close BUSY in window */
	close_probe=0;
	assert(!i9100_usb_enum_native_close(&en)&&!en); /* then real close */
	assert(!i9100_ehci_host_native_close(&e)&&!e);
	assert(!i9100_hsic_host_native_close(&h)&&!h);
	assert(!i9100_peripheral_native_destroy(&c)&&!active_allocations);
}
static void t_snapshot_running(void)
{
	i9100_hsic_host_native *h;i9100_ehci_host_native *e;
	i9100_usb_enum_native *en;
	i9100_peripheral_native *c=chain(&h,&e,&en);
	struct i9100_usb_enum *core=i9100_usb_enum_native_core(en);
	struct i9100_en_snapshot sn;memset(&sn,0,sizeof(sn));
	core->running=1;                           /* in-flight mark */
	assert(!i9100_cp_session_native_en_snapshot(1,en,&sn));
	assert(sn.valid==0&&sn.error==I9100_CPS_EN_RUNNING);
	assert(sn.result.phase==0);
	core->running=0;
	teardown(c,h,e,en);
}
int main(void)
{
	t_snapshot_normal();t_snapshot_disabled();t_snapshot_args();
	t_snapshot_borrow_fail();t_partial_alias_refusal();
	t_extent_api();t_misaligned_en();
	t_io_busy_real();t_borrow_window_close();
	t_snapshot_running();
	return 0;
}
