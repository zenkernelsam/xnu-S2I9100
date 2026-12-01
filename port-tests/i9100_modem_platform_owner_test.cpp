/* SPDX-License-Identifier: BSD-2-Clause */
/* R192 Modem/HSIC platform owner offline verification.
 *
 * The hardware world is inherited wholesale from the cp_session native
 * fixture: the real EHCI model with an XMM6260 device behind port1, the
 * hsic child-access bridge into that model and the shared memory-backed
 * register space.  The owner under test drives the genuine 7-layer
 * native chain over that world; scenarios observe the world and the
 * owner status/evidence contract without touching production code. */
/* reconcile the two host SDK enum spaces (mfc-worker-facade lesson): the
 * offline-native-sdk IOService model provides the canonical kIOReturn
 * enum; suppress the dma-native-sdk duplicate before any include. */
#define I9100_EMMC_STORAGE_COMMON_H 1
#pragma push_macro("main")
#undef main
#define main cp_session_reference_main
#include "i9100_cp_session_native_test.cpp"
#undef main
#pragma pop_macro("main")
#include "i9100_modem_platform_owner.h"
#include "IOKit/IOService.h"
#include <pthread.h>

/* IOService host-model event tracking (camera lesson: the offline
 * IOService model allocates event storage through these). */
void *i9100_model_event_allocate(size_t bytes){return calloc(1,bytes);}
void i9100_model_event_free(void *p){free(p);}
/* production MODEM_HOOK probe points: observation-only host implementation */
extern "C" void i9100_modem_owner_model_hook(int point){(void)point;}

/* ---- parent borrow/release adapters over a persistent fixture parent ---- */
static i9100_peripheral_native *mo_parent;
static unsigned borrow_count,parent_release_count,hold_live;
extern "C" int i9100_peripheral_parent_borrow(struct i9100_native_parent_hold *h)
{
	if(!h)return -1;
	int rc=i9100_peripheral_native_hold_get(mo_parent,h);
	if(!rc){borrow_count++;hold_live++;}
	return rc;
}
extern "C" int i9100_peripheral_parent_release(struct i9100_native_parent_hold *h)
{
	int rc=i9100_peripheral_native_hold_put(h);
	if(!rc){parent_release_count++;if(hold_live)hold_live--;}
	return rc;
}

/* ---- teardown observability: hsic close + hsic_put ordering wraps ---- */
static unsigned hsic_close_calls,hsic_close_fail_inject,hsic_put_calls,phy_close_calls;
static unsigned teardown_seq[24],teardown_seq_count;
static void seq(unsigned tag){if(teardown_seq_count<24)teardown_seq[teardown_seq_count++]=tag;}
extern "C" int __real_i9100_hsic_host_native_close(i9100_hsic_host_native **);
extern "C" int __wrap_i9100_hsic_host_native_close(i9100_hsic_host_native **n)
{
	hsic_close_calls++;seq(6);
	if(hsic_close_fail_inject)return I9100_HSIC_IO;
	return __real_i9100_hsic_host_native_close(n);
}
extern "C" int __real_i9100_usb_phy_shared_native_hsic_put(i9100_usb_phy_shared_native *,
	struct i9100_hsic_host_res *);
extern "C" int __wrap_i9100_usb_phy_shared_native_hsic_put(i9100_usb_phy_shared_native *n,
	struct i9100_hsic_host_res *r)
{
	hsic_put_calls++;seq(7);
	return __real_i9100_usb_phy_shared_native_hsic_put(n,r);
}
extern "C" int __real_i9100_usb_phy_shared_native_close(i9100_usb_phy_shared_native **);
extern "C" int __wrap_i9100_usb_phy_shared_native_close(i9100_usb_phy_shared_native **n)
{
	phy_close_calls++;seq(8);
	return __real_i9100_usb_phy_shared_native_close(n);
}

/* ---- evidence fixture ---- */
static unsigned pin_calls,check_calls,release_calls;
static int pin_fail,check_fail,release_fail;
static int ev_pin(void *c){(void)c;pin_calls++;return pin_fail;}
static int ev_check(void *c,const struct i9100_modem_owner_claims *cl)
{(void)c;(void)cl;check_calls++;return check_fail;}
static int ev_release(void *c){(void)c;release_calls++;return release_fail;}
static struct i9100_modem_owner_claims integrator_claims;
static void mkclaims(struct i9100_modem_owner_claims *c)
{
	memset(c,0,sizeof(*c));
	c->abi=1;c->size=sizeof(*c);
	c->board_data_reviewed=1;c->hsic_wiring_reviewed=1;
	c->usbotg_shared_reviewed=1;c->eur_u1_verified=1;
	c->hsic_port=1;c->sipc4_version=40;c->sipc4_aligned=1;
	c->enum_deadline_us=2000000U;
}
/* irq admission model: the phy irq_use gate requires a bound status
 * probe (phy-test lesson); zero means the line is idle. */
static unsigned mo_irq_line;
static int model_irq_status(void *c){return (int)*(unsigned *)c;}
static struct i9100_modem_owner_evidence mkev(void)
{
	struct i9100_modem_owner_evidence e;
	memset(&e,0,sizeof(e));
	e.abi=1;e.size=sizeof(e);e.ready=1;
	e.claims=&integrator_claims;
	mo_irq_line=0;
	e.cmu_window=0;e.hsic_maps=0;e.irq_status=model_irq_status;e.irq_cookie=&mo_irq_line;
	e.cookie=(void *)0xcafe07;
	e.pin=ev_pin;e.check=ev_check;e.release=ev_release;
	return e;
}

/* modem_cp layer pin world (cp-native-test recipe): cold board with all
 * CP control pins input/low except hostwake idle high; neighbor cells
 * carry non-zero patterns so untouched-cell evidence stays meaningful. */
static void cp_preset_cold(void)
{
	memory[0x11000000U][0x1a0U/4U]=0xa5a5a5a5U;
	memory[0x11000000U][0x1a4U/4U]=0x9696dbdbU;
	memory[0x11000000U][(0x1a0U+8U)/4U]=0xccccccccU;
	memory[0x11000000U][(0x1a0U+12U)/4U]=0x3f5f7f9fU;
	memory[0x11000000U][0xc20U/4U]=0xa5a5a5a5U;
	memory[0x11000000U][0xc24U/4U]=0x9696dbdbU;
	memory[0x11000000U][0xc28U/4U]=0xccccccccU;
	memory[0x11000000U][(0xc20U+12U)/4U]=0x3f5f7f9fU;
	memory[0x11400000U].resize(1024);
	memory[0x11400000U][0x80U/4U]=0xa5a5a5a5U;
	memory[0x11400000U][0x84U/4U]=0x9696dbdbU;
	memory[0x11400000U][0x88U/4U]=0xccccccccU;
	memory[0x11400000U][0x8cU/4U]=0x3f5f7f9fU;
	static const unsigned our_gpc1=1U<<1,our_gpx1=(1U<<0)|(1U<<1)|(1U<<2)|(1U<<3)|(1U<<4)|(1U<<6),
	 our_gpy4=(1U<<2)|(1U<<6);
	for(unsigned pin=0;pin<8U;pin++){
		if(our_gpc1&(1U<<pin)){memory[0x11400000U][0x80U/4U]&=~(15U<<(pin*4U));memory[0x11400000U][0x84U/4U]&=~(1U<<pin);}
		if(our_gpx1&(1U<<pin)){memory[0x11000000U][0xc20U/4U]&=~(15U<<(pin*4U));memory[0x11000000U][0xc24U/4U]&=~(1U<<pin);}
		if(our_gpy4&(1U<<pin)){memory[0x11000000U][0x1a0U/4U]&=~(15U<<(pin*4U));memory[0x11000000U][0x1a4U/4U]&=~(1U<<pin);}
	}
	memory[0x11000000U][0xc24U/4U]|=2U; /* hostwake idle high */
}
/* ---- scenario world assembly ---- */
static IOService *platform;
static void mo_setup(void)
{
	setup();
	platform=new IOService;
	mo_parent=0;
	assert(!i9100_peripheral_native_create(1,&mo_parent)&&mo_parent);
	pin_calls=check_calls=release_calls=0;
	pin_fail=check_fail=release_fail=0;
	borrow_count=parent_release_count=hold_live=0;
	hsic_close_calls=hsic_close_fail_inject=hsic_put_calls=phy_close_calls=0;
	teardown_seq_count=0;memset(teardown_seq,0,sizeof(teardown_seq));
	mkclaims(&integrator_claims);
	/* hardware world: identical recipe to the cp_session fixture */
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
	nm.desc_cpu=dma_model_memory;nm.desc_phys=0x46000000U;
	nm.desc_bytes=4096U;
	for(unsigned i=0;i<4;i++){
		nm.data_cpu[i]=dma_model_memory+4096U*(1+i);
		nm.data_phys[i]=0x46000000U+4096U*(1+i);
	}
	usbdev_cold(&ndev,&nm);
	ndev.cfg=USBDEV_CFG_XMM;ndev.cfg_len=sizeof(USBDEV_CFG_XMM);
	cp_preset_cold();
	i9100_iodelay_pump=iodelay_pump;
	n_wr=n_borrow=n_unborrow=0;
	wrap_borrow_rc=0;
}
static void mo_teardown(void)
{
	if(mo_parent){
		i9100_peripheral_native *c=mo_parent;
		assert(!i9100_peripheral_native_destroy(&c)&&!c);
		mo_parent=0;
	}
	platform->release();platform=0;
	assert(!active_allocations);
}
/* force both refused identities by rewriting the device descriptor
 * vid/pid bytes (little-endian at offsets 8..11). */
static void force_identity(uint16_t vid,uint16_t pid)
{
	static uint8_t devref[18];
	memcpy(devref,USBDEV_DEV_NORMAL,sizeof(devref));
	devref[8]=vid&0xff;devref[9]=(uint8_t)(vid>>8);
	devref[10]=pid&0xff;devref[11]=(uint8_t)(pid>>8);
	ndev.dev=devref;ndev.dev_len=sizeof(devref);
}

/* ============================ scenarios ============================ */
static void t_disabled_zero_cost(void)
{
	mo_setup();
	struct i9100_modem_platform_owner_handle h;
	memset(&h,0,sizeof(h));
	struct i9100_modem_owner_evidence e=mkev();
	assert(i9100_modem_platform_owner_open(0,platform,&e,&h)==I9100_MODEM_OWNER_DISABLED);
	assert(!h.owner&&!h.owned);
	assert(!pin_calls&&!check_calls&&!borrow_count);
	mo_teardown();
}
static void t_claims_review_missing(void)
{
	for(unsigned bit=0;bit<4;bit++){
		mo_setup();
		struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
		struct i9100_modem_owner_evidence e=mkev();
		struct i9100_modem_owner_claims c=integrator_claims;
		if(bit==0)c.board_data_reviewed=0;
		if(bit==1)c.hsic_wiring_reviewed=0;
		if(bit==2)c.usbotg_shared_reviewed=0;
		if(bit==3)c.eur_u1_verified=0;
		e.claims=&c;
		assert(i9100_modem_platform_owner_open(1,platform,&e,&h)==I9100_MODEM_OWNER_PROVIDER);
		assert(!h.owner);
		mo_teardown();
	}
}
static void t_port_and_version_refused(void)
{
	/* hsic_port!=1 -> REFUSED */
	for(unsigned port=0;port<=2;port+=2){
		mo_setup();
		struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
		struct i9100_modem_owner_evidence e=mkev();
		struct i9100_modem_owner_claims c=integrator_claims;
		c.hsic_port=port;e.claims=&c;
		assert(i9100_modem_platform_owner_open(1,platform,&e,&h)==I9100_MODEM_OWNER_REFUSED);
		mo_teardown();
	}
	/* sipc4_version outside 40/41/42 -> REFUSED */
	unsigned bad[]={39,43,0,100};
	for(unsigned i=0;i<4;i++){
		mo_setup();
		struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
		struct i9100_modem_owner_evidence e=mkev();
		struct i9100_modem_owner_claims c=integrator_claims;
		c.sipc4_version=bad[i];e.claims=&c;
		assert(i9100_modem_platform_owner_open(1,platform,&e,&h)==I9100_MODEM_OWNER_REFUSED);
		mo_teardown();
	}
	/* 41/42 must pass validation (open reaches BOUND) */
	unsigned good[]={41,42};
	for(unsigned i=0;i<2;i++){
		mo_setup();
		struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
		struct i9100_modem_owner_evidence e=mkev();
		struct i9100_modem_owner_claims c=integrator_claims;
		c.sipc4_version=good[i];e.claims=&c;
		assert(!i9100_modem_platform_owner_open(1,platform,&e,&h)&&h.owner);
		assert(!i9100_modem_platform_owner_close(&h)&&!h.owner);
		mo_teardown();
	}
}
static void t_open_bound_zero_contact(void)
{
	mo_setup();
	struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
	struct i9100_modem_owner_evidence e=mkev();
	assert(!i9100_modem_platform_owner_open(1,platform,&e,&h)&&h.owner&&h.owned);
	struct i9100_modem_owner_status st;
	assert(!i9100_modem_platform_owner_status(&h,&st));
	assert(st.phase==I9100_MODEM_OWNER_PHASE_BOUND);
	assert(!st.phy_open&&!st.hsic_res_held&&!st.hsic_open&&!st.ehci_open);
	assert(!st.enum_open&&!st.broker_open&&!st.sipc4_open&&!st.cp_open);
	/* zero PHY/HSIC/EHCI/CP contact: no hsic child writes, no enum
	 * borrows, evidence pinned+parent borrowed exactly once. */
	assert(n_wr==0&&n_borrow==0);
	assert(pin_calls==1&&check_calls==1&&borrow_count==1);
	assert(!i9100_modem_platform_owner_close(&h)&&!h.owner);
	mo_teardown();
}
static void t_full_lifecycle(void)
{
	mo_setup();
	struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
	struct i9100_modem_owner_evidence e=mkev();
	assert(!i9100_modem_platform_owner_open(1,platform,&e,&h));
	int src=i9100_modem_platform_owner_start(&h);
	if(src){
		struct i9100_modem_owner_status dst;memset(&dst,0,sizeof(dst));
		i9100_modem_platform_owner_status(&h,&dst);
		printf("START-FAIL rc=%d err=%d cleanup=%d phase=%u phy=%u res=%u hsic=%u ehci=%u en=%u broker=%u sipc4=%u cp=%u\n",
			src,dst.error,dst.cleanup_error,dst.phase,dst.phy_open,dst.hsic_res_held,
			dst.hsic_open,dst.ehci_open,dst.enum_open,dst.broker_open,dst.sipc4_open,dst.cp_open);
		fflush(stdout);
	}
	assert(!src);
	struct i9100_modem_owner_status st;
	assert(!i9100_modem_platform_owner_status(&h,&st));
	assert(st.phase==I9100_MODEM_OWNER_PHASE_LIVE);
	assert(st.phy_open&&st.hsic_res_held&&st.hsic_open&&st.ehci_open);
	assert(st.enum_open&&st.broker_open&&st.sipc4_open&&st.cp_open);
	assert(st.enum_vid==0x1519U&&st.enum_pid==0x0020U);
	/* readonly en_snapshot: XMM identity visible, borrow paired */
	struct i9100_en_snapshot sn;memset(&sn,0,sizeof(sn));
	unsigned b0=n_borrow,u0=n_unborrow;
	assert(!i9100_modem_platform_owner_en_snapshot(&h,&sn));
	assert(sn.valid==1&&sn.binding.valid==1);
	assert(sn.binding.vid==0x1519U&&sn.binding.pid==0x0020U);
	assert(n_borrow==b0+1&&n_unborrow==u0+1);
	/* stop returns to BOUND, close tears down the rest */
	assert(!i9100_modem_platform_owner_stop(&h));
	assert(!i9100_modem_platform_owner_status(&h,&st));
	assert(st.phase==I9100_MODEM_OWNER_PHASE_BOUND);
	assert(!st.phy_open&&!st.cp_open);
	assert(!i9100_modem_platform_owner_close(&h)&&!h.owner);
	/* strict reverse teardown order: hsic_close(6) precedes
	 * hsic_put(7) precedes phy_close(8). */
	unsigned i6=99,i7=99,i8=99;
	for(unsigned i=0;i<teardown_seq_count;i++){
		if(teardown_seq[i]==6&&i6==99)i6=i;
		if(teardown_seq[i]==7&&i7==99)i7=i;
		if(teardown_seq[i]==8&&i8==99)i8=i;
	}
	assert(i6<99&&i7<99&&i8<99&&i6<i7&&i7<i8);
	assert(parent_release_count==1&&release_calls==1);
	mo_teardown();
}
static void t_refuse_bootrom_and_cdc(void)
{
	const struct{uint16_t vid,pid;} bad[2]={{0x058b,0x0041},{0x0525,0xa4a7}};
	for(unsigned k=0;k<2;k++){
		mo_setup();
		force_identity(bad[k].vid,bad[k].pid);
		struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
		struct i9100_modem_owner_evidence e=mkev();
		assert(!i9100_modem_platform_owner_open(1,platform,&e,&h));
		assert(i9100_modem_platform_owner_start(&h)==I9100_MODEM_OWNER_REFUSED);
		struct i9100_modem_owner_status st;
		assert(!i9100_modem_platform_owner_status(&h,&st));
		assert(st.phase==I9100_MODEM_OWNER_PHASE_FAILED);
		/* refused device torn down: no broker/sipc4/cp survived */
		assert(!st.broker_open&&!st.sipc4_open&&!st.cp_open);
		assert(!st.phy_open&&!st.ehci_open&&!st.enum_open);
		/* close from FAILED still completes the owner teardown */
		assert(!i9100_modem_platform_owner_close(&h)&&!h.owner);
		mo_teardown();
	}
}
static void t_usbotg_bit13_shared(void)
{
	mo_setup();
	struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
	struct i9100_modem_owner_evidence e=mkev();
	assert(!i9100_modem_platform_owner_open(1,platform,&e,&h));
	assert(!i9100_modem_platform_owner_start(&h));
	/* the usbotg bit13 is shared with the CDC peer: the owner contract
	 * says never force-clear it.  Whatever teardown does to PHYPWR,
	 * a bit13 that was live must survive. */
	uint32_t phypwr_live=PHYREG(I9100_HSIC_PHYPWR);
	assert(!i9100_modem_platform_owner_stop(&h));
	assert(!i9100_modem_platform_owner_close(&h));
	uint32_t after=PHYREG(I9100_HSIC_PHYPWR);
	if(phypwr_live&(1U<<13))assert(after&(1U<<13));
	mo_teardown();
}
static void t_hsic_close_failure_no_put(void)
{
	mo_setup();
	struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
	struct i9100_modem_owner_evidence e=mkev();
	assert(!i9100_modem_platform_owner_open(1,platform,&e,&h));
	assert(!i9100_modem_platform_owner_start(&h));
	hsic_close_fail_inject=1;
	assert(i9100_modem_platform_owner_stop(&h)==I9100_MODEM_OWNER_FAULT);
	/* hsic close failed => hsic_put MUST NOT have run for this
	 * teardown, and phy_close must not follow either. */
	assert(hsic_close_calls>=1);
	assert(hsic_put_calls==0);
	assert(phy_close_calls==0);
	/* clear the injection: close retries the teardown and completes */
	hsic_close_fail_inject=0;
	assert(!i9100_modem_platform_owner_close(&h)&&!h.owner);
	mo_teardown();
}
static void t_snapshot_readonly(void)
{
	mo_setup();
	struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
	struct i9100_modem_owner_evidence e=mkev();
	assert(!i9100_modem_platform_owner_open(1,platform,&e,&h));
	assert(!i9100_modem_platform_owner_start(&h));
	unsigned w0=n_wr;
	struct i9100_en_snapshot sn;memset(&sn,0,sizeof(sn));
	for(unsigned i=0;i<8;i++)
		assert(!i9100_modem_platform_owner_en_snapshot(&h,&sn));
	/* snapshots never wrote hardware */
	assert(n_wr==w0);
	assert(sn.epoch_after>=sn.epoch_before);
	assert(!i9100_modem_platform_owner_stop(&h));
	assert(!i9100_modem_platform_owner_close(&h));
	mo_teardown();
}
/* ---- pthread contention ---- */
static struct i9100_modem_platform_owner_handle shared_h;
static void *worker_startstop(void *arg)
{
	unsigned long id=(unsigned long)arg;
	for(unsigned i=0;i<40;i++){
		i9100_modem_platform_owner_start(&shared_h);
		i9100_modem_platform_owner_stop(&shared_h);
		if((id+i)%3==0){
			struct i9100_modem_owner_status st;
			i9100_modem_platform_owner_status(&shared_h,&st);
		}
	}
	return 0;
}
static void t_pthread_contention(void)
{
	mo_setup();
	memset(&shared_h,0,sizeof(shared_h));
	struct i9100_modem_owner_evidence e=mkev();
	assert(!i9100_modem_platform_owner_open(1,platform,&e,&shared_h));
	pthread_t th[4];
	for(unsigned long i=0;i<4;i++)
		assert(!pthread_create(&th[i],0,worker_startstop,(void *)i));
	for(unsigned i=0;i<4;i++)pthread_join(th[i],0);
	/* quiesce: stop then close must succeed exactly once */
	i9100_modem_platform_owner_stop(&shared_h);
	assert(!i9100_modem_platform_owner_close(&shared_h)&&!shared_h.owner);
	mo_teardown();
}
extern "C" void i9100_modem_owner_model_force_generation_exhausted(void);
static void t_generation_exhausted(void)
{
	mo_setup();
	i9100_modem_owner_model_force_generation_exhausted();
	struct i9100_modem_platform_owner_handle h;memset(&h,0,sizeof(h));
	struct i9100_modem_owner_evidence e=mkev();
	assert(i9100_modem_platform_owner_open(1,platform,&e,&h)==I9100_MODEM_OWNER_EXHAUSTED);
	assert(!h.owner);
	mo_teardown();
}

int main(void)
{
	t_disabled_zero_cost();
	t_claims_review_missing();
	t_port_and_version_refused();
	t_open_bound_zero_contact();
	t_full_lifecycle();
	t_refuse_bootrom_and_cdc();
	t_usbotg_bit13_shared();
	t_hsic_close_failure_no_put();
	t_snapshot_readonly();
	t_pthread_contention();
	t_generation_exhausted();
	printf("i9100_modem_platform_owner_test: all scenarios PASS\n");
	return 0;
}
