/* SPDX-License-Identifier: BSD-2-Clause */
/* Fake-HC/device suite for the USB device broker: REAL enumeration
 * through the EHCI control chain binds the XMM three-pipe cache,
 * then the broker registers its six endpoints and runs raw bulk
 * and CLEAR_FEATURE over the same fake-HC packet engine.  Every
 * byte still passes through real QH/qTD descriptor memory. */
#include "i9100_usb_device_broker_facade.h"
#include <stdio.h>
#include <stdlib.h>

static struct {
	struct i9100_ehci_model m;
	struct i9100_hsic_host host;
	struct i9100_hsic_host_io hio;
	struct i9100_ehci_host e;
	struct i9100_ehci_io eio;
	struct i9100_ehci_dma_model desc,data[I9100_EHCI_MAX_XFER];
	struct i9100_usbdev_combo c;
	struct i9100_usb_enum en;
	struct i9100_usb_enum_io enio;
	struct i9100_usb_device_broker b,b2;
	struct i9100_usb_broker_io bio;
} T;
static uint8_t desc_mem[8192] __attribute__((aligned(128)));
static uint8_t data_mem[I9100_EHCI_MAX_XFER][4096] __attribute__((aligned(4096)));
#define DESC_PHYS 0x48000000U
#define DATA_PHYS 0x48010000U
static unsigned fails;
#define CHK(c) do{if(!(c)){printf("FAIL %s:%d %s\n",__func__,__LINE__,#c);fails++;return;}}while(0)
#define BOWNER ((uintptr_t)0x0b20c0deU)

static int setup_all(void)
{
	struct i9100_dma_buffer *db[I9100_EHCI_MAX_XFER];
	unsigned i;
	memset(&T,0,sizeof(T));memset(desc_mem,0,sizeof(desc_mem));
	memset(data_mem,0,sizeof(data_mem));
	ehci_model_cold(&T.m,desc_mem,DESC_PHYS,sizeof(desc_mem));
	ehci_hio_make(&T.hio,&T.m);
	if(i9100_hsic_host_init(&T.host,1,&T.hio,1))return -1;
	if(i9100_hsic_host_enable(&T.host))return -2;
	ehci_io_make(&T.eio,&T.m);
	for(i=0;i<I9100_EHCI_MAX_XFER;i++){
		T.m.data_cpu[i]=data_mem[i];
		T.m.data_phys[i]=DATA_PHYS+i*4096U;
		if(dm_bind(&T.data[i],&T.m,&T.e,data_mem[i],
			DATA_PHYS+i*4096U,4096,I9100_EHCI_IDLE_DATA,i))return -3;
		if(i9100_dma_enable(&T.data[i].buf,1))return -4;
		db[i]=&T.data[i].buf;
	}
	if(dm_bind(&T.desc,&T.m,&T.e,desc_mem,DESC_PHYS,8192,
		I9100_EHCI_IDLE_DESC,0))return -5;
	if(i9100_dma_enable(&T.desc.buf,1))return -6;
	if(i9100_ehci_init(&T.e,1,&T.host,&T.eio,&T.desc.buf,db,1))
		return -7;
	combo_cold(&T.c,&T.m);
	usbdev_io_make(&T.enio,&T.c.ed);
	combo_bio_make(&T.bio,&T.c);
	if(i9100_usb_enum_init(&T.en,1,&T.e,&T.enio))return -8;
	return i9100_ehci_enable(&T.e);
}
/* The real 3-pipe XMM device answers and is configured. */
static int setup_bound(void)
{
	unsigned p,d;
	int rc=setup_all();if(rc)return rc;
	T.c.ed.cfg=USBDEV_CFG_XMM;T.c.ed.cfg_len=sizeof(USBDEV_CFG_XMM);
	if(i9100_usb_enumerate(&T.en,1,2000000))return -9;
	if(!T.en.r.configured||!T.en.r.xmm_ok||
		T.en.r.profile!=I9100_ENUM_PROF_NORMAL||
		T.en.r.phase!=I9100_ENUM_DONE)return -10;
	/* declare the six bulk endpoints on the fake device from the
	 * REAL cached profile - nothing hard-coded */
	for(p=0;p<I9100_UDB_NPIPES;p++)for(d=0;d<2;d++)
		usbdev_bulk_ep(&T.c.bd,
			(d?T.en.r.xmm.pipes[p].in_endpoint:
				T.en.r.xmm.pipes[p].out_endpoint)&0x7fU,d);
	return 0;
}
static int setup_broker(void)
{
	int rc=setup_bound();if(rc)return rc;
	return i9100_usb_broker_init(&T.b,1,&T.en,&T.bio);
}
static int teardown(void)
{
	int a=(T.b.self==(uintptr_t)&T.b)?i9100_usb_broker_close(&T.b):0;
	int b=(T.b2.self==(uintptr_t)&T.b2)?i9100_usb_broker_close(&T.b2):0;
	int c=i9100_usb_enum_close(&T.en);
	int d=i9100_ehci_close(&T.e);
	int e=i9100_hsic_host_close(&T.host);
	return a?a:(b?b:(c?c:(d?d:e)));
}
static void drain(unsigned slot)
{
	unsigned k;
	for(k=0;k<200;k++){i9100_ehci_poll(&T.e);
		if(T.e.x[slot].state!=I9100_EHCI_X_LINKED)break;
		ehci_drive(&T.m,1);}
}
static void drain_tok(uint64_t tok){drain((unsigned)(tok&0xffU));}
static int b_out_submit(unsigned pipe,const uint8_t *src,unsigned len,
	unsigned flags,uint64_t *tok)
{
	uint8_t *p;unsigned mx=0;uint64_t t;int rc;
	rc=i9100_usb_broker_reserve(&T.b,BOWNER,&t);
	if(rc)return rc;
	p=i9100_usb_broker_payload(&T.b,t,&mx);
	if(len&&(!p||mx<I9100_EHCI_STAGE_MAX))return -9;
	if(len)memcpy(p,src,len);
	rc=i9100_usb_broker_submit(&T.b,t,pipe,I9100_UDB_OUT,
		len,flags,200000);
	if(rc){i9100_usb_broker_cancel(&T.b,t);return rc;}
	if(tok)*tok=t;
	return 0;
}

/* --- open gates ------------------------------------------------- */

static void t_open_normal(void)
{
	unsigned p,d;struct i9100_ehci_ep_status st;
	CHK(setup_broker()==0);
	CHK(T.b.bound==6&&T.b.valid&&T.b.child_hold&&T.b.dev_gen==1);
	for(p=0;p<I9100_UDB_NPIPES;p++)for(d=0;d<2;d++){
		CHK(i9100_usb_broker_status(&T.b,p,d,&st)==0);
		CHK(st.registered&&st.live);
		CHK(st.ep==(d?(T.b.prof.pipes[p].in_endpoint&0x7fU):
			(T.b.prof.pipes[p].out_endpoint&0x7fU)));
		CHK(st.dir==d&&st.mps==512&&st.dev==6);
		CHK(st.dt_known&&!st.dt); /* fresh pipe starts DATA0 */
	}
	CHK(teardown()==0);
}
static void t_disabled(void)
{
	uint64_t t=0;unsigned cap=1;
	CHK(setup_all()==0);
	CHK(i9100_usb_broker_init(&T.b,0,&T.en,&T.bio)==0);
	CHK(T.b.initialized&&!T.b.enabled&&!T.b.bound);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==I9100_ENUM_STATE);
	CHK(i9100_usb_broker_payload(&T.b,1,&cap)==0&&cap==0);
	CHK(i9100_usb_broker_submit(&T.b,1,I9100_UDB_RAW,
		I9100_UDB_OUT,64,0,1000)==I9100_ENUM_STATE);
	CHK(i9100_usb_broker_poll(&T.b)==0);
	CHK(teardown()==0);
}
static void t_reject_unconfigured(void)
{
	CHK(setup_all()==0);
	/* simplified 2-interface set: DONE but never configured */
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	CHK(T.en.r.phase==I9100_ENUM_DONE&&!T.en.r.configured);
	CHK(i9100_usb_broker_init(&T.b,1,&T.en,&T.bio)==
		I9100_ENUM_STATE);
	CHK(!T.b.bound&&!T.b.valid&&!T.b.child_hold);
	CHK(teardown()==0);
}
static void t_reject_boot(void)
{
	CHK(setup_all()==0);
	T.c.ed.dev=USBDEV_DEV_BOOT;T.c.ed.dev_len=sizeof(USBDEV_DEV_BOOT);
	T.c.ed.cfg=USBDEV_CFG_BOOT;T.c.ed.cfg_len=sizeof(USBDEV_CFG_BOOT);
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	CHK(T.en.r.profile==I9100_ENUM_PROF_BOOT);
	CHK(i9100_usb_broker_init(&T.b,1,&T.en,&T.bio)==
		I9100_ENUM_STATE);
	CHK(teardown()==0);
}
static void t_reject_unknown(void)
{
	CHK(setup_all()==0);
	T.c.ed.dev=USBDEV_DEV_UNK;T.c.ed.dev_len=sizeof(USBDEV_DEV_UNK);
	T.c.ed.cfg=USBDEV_CFG_UNK;T.c.ed.cfg_len=sizeof(USBDEV_CFG_UNK);
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	CHK(T.en.r.profile==I9100_ENUM_PROF_UNKNOWN);
	CHK(i9100_usb_broker_init(&T.b,1,&T.en,&T.bio)==
		I9100_ENUM_STATE);
	CHK(teardown()==0);
}
static void t_reject_noenum(void)
{
	CHK(setup_all()==0);
	CHK(i9100_usb_broker_init(&T.b,1,&T.en,&T.bio)==
		I9100_ENUM_STATE);
	CHK(i9100_usb_broker_init(&T.b,1,0,&T.bio)==
		I9100_ENUM_ARGUMENT);
	CHK(!T.b.child_hold);
	CHK(teardown()==0);
}
static void t_reject_badcache(void)
{
	CHK(setup_bound()==0);
	/* a corrupt pipe cache entry: the broker never trusts it */
	T.en.r.xmm.pipes[0].in_endpoint=0;
	CHK(i9100_usb_broker_init(&T.b,1,&T.en,&T.bio)!=0);
	CHK(!T.b.bound&&!T.b.child_hold); /* exact rollback */
	CHK(teardown()==0);
}
static void t_dup_broker(void)
{
	struct i9100_ehci_ep_status st;
	CHK(setup_broker()==0);
	/* second broker on the same binding: an identical live
	 * (dev_key,dev_gen,dev,ep,dir) registration is a duplicate
	 * per the endpoint contract - refused, rolled back, and the
	 * EN pin released. */
	CHK(i9100_usb_broker_init(&T.b2,1,&T.en,&T.bio)==
		I9100_EHCI_STATE);
	CHK(!T.b2.bound&&!T.b2.child_hold);
	CHK(T.b.bound==6&&T.b.valid);
	CHK(i9100_usb_broker_status(&T.b,I9100_UDB_RAW,
		I9100_UDB_IN,&st)==0&&st.live);
	CHK(teardown()==0);
}
static void t_enum_gates(void)
{
	CHK(setup_broker()==0);
	/* a bound broker pins the EN: no re-enumeration, no close */
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==I9100_EHCI_BUSY);
	CHK(i9100_usb_enum_close(&T.en)==I9100_EHCI_BUSY);
	CHK(T.en.children==1&&T.b.valid);
	CHK(teardown()==0);
}

/* --- data path --------------------------------------------------- */

static void t_raw_io(void)
{
	uint8_t src[1024],dst[512];unsigned i,n=0;
	uint64_t t,ti;struct i9100_usb_broker_result r;
	CHK(setup_broker()==0);
	for(i=0;i<sizeof(src);i++)src[i]=(uint8_t)i;
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512); /* RAW IN ep=2in */
	CHK(b_out_submit(I9100_UDB_RAW,src,1024,0,&t)==0);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,0,0,0)==0);
	CHK(r.xfer.state==I9100_EHCI_X_DONE&&r.pipe==I9100_UDB_RAW);
	CHK(r.dir==I9100_UDB_OUT&&r.epoch==1&&r.owner==BOWNER);
	CHK(T.c.bd.ep[2][0].tx_len==1024&&
		!memcmp(T.c.bd.ep[2][0].tx,src,1024));
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&ti)==0);
	CHK(i9100_usb_broker_submit(&T.b,ti,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,200000)==0);
	drain_tok(ti);
	CHK(i9100_usb_broker_collect(&T.b,ti,&r,dst,sizeof(dst),&n)==0);
	CHK(r.xfer.state==I9100_EHCI_X_DONE&&n==512);
	CHK(r.pipe==I9100_UDB_RAW&&r.dir==I9100_UDB_IN&&r.epoch==1);
	CHK(!memcmp(dst,src,512));
	CHK(teardown()==0);
}
static void t_all_pipes(void)
{
	static const unsigned ep_in[3]={1,2,4};
	uint64_t t;struct i9100_usb_broker_result r;
	uint8_t src[512],dst[512];unsigned p,n;int rc;
	memset(src,0xa5,sizeof(src));
	CHK(setup_broker()==0);
	/* all three pipes carry traffic on their real endpoints */
	for(p=0;p<I9100_UDB_NPIPES;p++){
		usbdev_bulk_rx_fill(&T.c.bd,ep_in[p],src,512);
		CHK(b_out_submit(p,src,512,0,&t)==0);
		drain_tok(t);
		CHK(i9100_usb_broker_collect(&T.b,t,&r,0,0,0)==0);
		CHK(r.xfer.state==I9100_EHCI_X_DONE&&r.pipe==p);
		CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
		rc=i9100_usb_broker_submit(&T.b,t,p,I9100_UDB_IN,
			512,0,200000);
		CHK(rc==0);drain_tok(t);
		n=0;
		CHK(i9100_usb_broker_collect(&T.b,t,&r,dst,sizeof(dst),
			&n)==0);
		CHK(r.xfer.state==I9100_EHCI_X_DONE&&r.dir==1&&n==512);
	}
	CHK(teardown()==0);
}
static void t_clear_halt(void)
{
	uint64_t t;struct i9100_usb_broker_result r;
	struct i9100_ehci_ep_status st;
	uint8_t src[512],dst[512];unsigned n=0;
	memset(src,0x5a,sizeof(src));
	CHK(setup_broker()==0);
	/* device halts RAW IN: the IN submit STALLs, the pipe
	 * latches halted, then a REAL CLEAR_FEATURE revives it. */
	T.c.bd.ep[2][1].halt=1;
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
	CHK(i9100_usb_broker_submit(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,200000)==0);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,0,0,0)==0);
	CHK(r.xfer.state==I9100_EHCI_X_STALL);
	CHK(i9100_usb_broker_status(&T.b,I9100_UDB_RAW,
		I9100_UDB_IN,&st)==0&&st.halted);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
	CHK(i9100_usb_broker_clear_halt(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,200000)==0);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,0,0,0)==0);
	CHK(r.xfer.state==I9100_EHCI_X_DONE&&T.c.bd.clear_feat==1);
	CHK(i9100_usb_broker_status(&T.b,I9100_UDB_RAW,
		I9100_UDB_IN,&st)==0&&!st.halted&&!st.dt&&st.dt_known);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
	CHK(i9100_usb_broker_submit(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,200000)==0);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,dst,sizeof(dst),
		&n)==0);
	CHK(r.xfer.state==I9100_EHCI_X_DONE&&n==512);
	CHK(teardown()==0);
}
static void t_receipts(void)
{
	uint64_t t[5]={0};unsigned i;
	CHK(setup_broker()==0);
	/* the four in-flight receipts bound the broker exactly as
	 * the controller is bound - the fifth reserve refuses. */
	for(i=0;i<4;i++)
		CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t[i])==0);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t[4])!=0);
	for(i=0;i<4;i++){
		int rc=i9100_usb_broker_cancel(&T.b,t[i]);
		CHK(rc==0||rc==I9100_EHCI_STATE);
		drain_tok(t[i]);
		{struct i9100_usb_broker_result r;
		 rc=i9100_usb_broker_collect(&T.b,t[i],&r,0,0,0);
		 CHK(rc==0||rc==I9100_EHCI_OWNER);}
	}
	CHK(teardown()==0);
}

/* --- lifetime / epoch -------------------------------------------- */

static void t_close_busy(void)
{
	uint8_t src[512],dst[512];uint64_t t;unsigned n=0;
	struct i9100_usb_broker_result r;
	CHK(setup_broker()==0);
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512);
	T.c.bd.ep[2][1].nak=60;       /* slow device */
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
	CHK(i9100_usb_broker_submit(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,2000000)==0);
	/* in-flight endpoint: close refuses and retains everything */
	CHK(i9100_usb_broker_close(&T.b)==I9100_EHCI_BUSY);
	CHK(T.b.ep_reg[I9100_UDB_RAW][I9100_UDB_IN]&&T.b.child_hold);
	CHK(i9100_usb_enum_close(&T.en)==I9100_EHCI_BUSY);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,dst,sizeof(dst),
		&n)==0);
	CHK(n==512);
	CHK(i9100_usb_broker_close(&T.b)==0);
	CHK(!T.b.bound&&!T.b.child_hold);
	CHK(i9100_usb_enum_close(&T.en)==0);
	CHK(i9100_ehci_close(&T.e)==0&&i9100_hsic_host_close(&T.host)==0);
}
static void t_invalidate(void)
{
	uint8_t src[512],dst[512];uint64_t t,t2;unsigned n=0;
	struct i9100_usb_broker_result r;
	CHK(setup_broker()==0);
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512);
	T.c.bd.ep[2][1].nak=60;
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
	CHK(i9100_usb_broker_submit(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,2000000)==0);
	CHK(i9100_usb_broker_invalidate(&T.b)==0);
	CHK(!T.b.valid&&!T.en.device_valid);
	/* no new submits or clear-halts on the dead binding */
	CHK(i9100_usb_broker_submit(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,1000)==I9100_ENUM_STATE);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t2)==
		I9100_ENUM_STATE);
	CHK(i9100_usb_broker_clear_halt(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,1000)==I9100_ENUM_STATE);
	/* the OLD owner still retires its own outstanding request,
	 * and the result still reports the OLD epoch. */
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,dst,sizeof(dst),
		&n)==0);
	CHK(n==512&&r.epoch==1&&r.owner==BOWNER&&
		r.pipe==I9100_UDB_RAW);
	CHK(i9100_usb_broker_close(&T.b)==0);
	CHK(teardown()==0);
}
static void t_roundtrip(void)
{
	uint8_t src[512],dst[512];uint64_t t;
	struct i9100_usb_broker_result r;
	struct i9100_ehci_ep_status st;unsigned n=0;
	memset(src,0x77,sizeof(src));
	CHK(setup_broker()==0);
	/* complete detach cycle: invalidate -> owner drains -> close
	 * endpoints + child -> re-enumerate -> new broker/pipe. */
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
	CHK(i9100_usb_broker_submit(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,2000000)==0);
	CHK(i9100_usb_broker_invalidate(&T.b)==0);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,dst,sizeof(dst),
		&n)==0);
	CHK(r.epoch==1&&n==512);
	CHK(i9100_usb_broker_close(&T.b)==0);
	/* device-side reset for the re-enumeration */
	T.c.ed.addr=0;usbdev_bulk_init(&T.c.bd,&T.m,6);
	{unsigned p,d;
	 for(p=0;p<I9100_UDB_NPIPES;p++)for(d=0;d<2;d++)
		usbdev_bulk_ep(&T.c.bd,
			(d?T.en.r.xmm.pipes[p].in_endpoint:
				T.en.r.xmm.pipes[p].out_endpoint)&0x7fU,d);}
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	CHK(T.en.r.configured&&T.en.r.xmm_ok&&T.en.device_epoch==2);
	CHK(i9100_usb_broker_init(&T.b,1,&T.en,&T.bio)==0);
	CHK(T.b.dev_gen==2&&T.b.valid&&T.b.bound==6);
	/* new epoch endpoints registered fresh on the same physical
	 * addresses - the old generation's DT never leaks across. */
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
	CHK(i9100_usb_broker_submit(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,200000)==0);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,dst,sizeof(dst),&n)==0);
	CHK(r.xfer.state==I9100_EHCI_X_DONE&&r.epoch==2&&n==512);
	CHK(!memcmp(dst,src,512));
	CHK(i9100_usb_broker_status(&T.b,I9100_UDB_RAW,
		I9100_UDB_IN,&st)==0&&st.dev_gen==2);
	CHK(teardown()==0);
}
static void t_epoch_exhaustion(void)
{
	CHK(setup_bound()==0);
	/* saturate the generation counter: the next landed
	 * configuration wraps, the binding stays permanently
	 * invalid instead of aliasing generation zero. */
	T.en.device_epoch=~0U;
	T.c.ed.addr=0;
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	CHK(T.en.r.configured&&!T.en.device_valid);
	CHK(T.en.device_epoch==~0U);
	CHK(i9100_usb_broker_init(&T.b,1,&T.en,&T.bio)==
		I9100_ENUM_STATE);
	CHK(teardown()==0);
}
static void t_foreign_receipt(void)
{
	uint64_t t;struct i9100_usb_broker_result r;
	CHK(setup_broker()==0);
	/* a receipt the broker never issued has no attribution and
	 * the HC layer's own credential checks still apply */
	CHK(i9100_ehci_reserve(&T.e,&t)>=0);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,0,0,0)!=0);
	{int rc=i9100_ehci_cancel_on(&T.e,t);
	 CHK(rc==0||rc==I9100_EHCI_STATE);}
	drain_tok(t);
	{int rc=i9100_ehci_collect(&T.e,t,&r.xfer,0,0,0);
	 CHK(rc==0||rc==I9100_EHCI_OWNER);}
	CHK(teardown()==0);
}
/* Request qualification: a structurally valid parent-HC receipt
 * proves NOTHING - the bounded journal is the only authority.
 * Foreign tokens are refused before ANY HC path is touched. */
static void t_foreign_gates(void)
{
	uint64_t t;unsigned cap=0,wr;
	struct i9100_usb_broker_result r;
	CHK(setup_broker()==0);
	CHK(i9100_ehci_reserve(&T.e,&t)>=0);
	CHK(i9100_usb_broker_payload(&T.b,t,&cap)==0&&!cap);
	wr=T.m.h.writes;
	CHK(i9100_usb_broker_submit(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_OUT,1,0,200000)==I9100_EHCI_OWNER);
	CHK(T.m.h.writes==wr);
	CHK(i9100_usb_broker_clear_halt(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,200000)==I9100_EHCI_OWNER);
	CHK(T.m.h.writes==wr);
	CHK(i9100_usb_broker_cancel(&T.b,t)==I9100_EHCI_OWNER);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,0,0,0)==
		I9100_EHCI_OWNER);
	CHK(i9100_ehci_cancel_on(&T.e,t)==0);
	CHK(teardown()==0);
}
/* A RESERVED-but-never-submitted receipt is real debt: close
 * must answer BUSY and keep everything accessible - and once it
 * does, the one-way gate admits no new work ever again. */
static void t_reserved_close(void)
{
	uint64_t t,t2=0;
	CHK(setup_broker()==0);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
	CHK(i9100_usb_broker_close(&T.b)==I9100_EHCI_BUSY);
	CHK(T.b.initialized&&T.en.children);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t2)==
		I9100_ENUM_STATE); /* closing gate */
	CHK(i9100_usb_broker_cancel(&T.b,t)==0);
	CHK(i9100_usb_broker_close(&T.b)==0);
	CHK(!T.en.children);
	CHK(teardown()==0);
}
/* R055 F01 regression: the generic HC control path returns the
 * SLOT it published on (0..3), not 0 - any non-negative rc is a
 * real publication.  A clear-halt landing on a nonzero slot must
 * mark the receipt submitted, return exactly 0 to the caller and
 * keep journal+HC debt until its true collect - the old !rc test
 * dropped the slot's attribution so cancel freed debt the HC
 * still owned, and collect could only answer OWNER forever. */
static void t_nonzero_slot_clear(void)
{
	uint64_t t0=0,t1=0,t2=0,t3=0;
	struct i9100_usb_broker_result r;
	uint8_t src[512],dst[512];unsigned n=0,i;
	CHK(setup_broker()==0);
	memset(src,0x66,sizeof(src));
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512);
	T.c.bd.ep[2][1].nak=60;        /* slow RAW IN: slot0 stays live */
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t0)==0);
	CHK(i9100_usb_broker_submit(&T.b,t0,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,2000000)==0);       /* slot0 */
	/* three real CLEAR_FEATUREs land on slots 1,2,3 - each API
	 * call returns 0 (never the raw slot number) and the
	 * journal marks every receipt submitted. */
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t1)==0);
	CHK(i9100_usb_broker_clear_halt(&T.b,t1,I9100_UDB_FMT,
		I9100_UDB_IN,200000)==0);              /* slot1 */
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t2)==0);
	CHK(i9100_usb_broker_clear_halt(&T.b,t2,I9100_UDB_RFS,
		I9100_UDB_IN,200000)==0);              /* slot2 */
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t3)==0);
	CHK(i9100_usb_broker_clear_halt(&T.b,t3,I9100_UDB_FMT,
		I9100_UDB_OUT,200000)==0);             /* slot3 */
	for(i=0;i<I9100_UDB_MAX_REQ;i++)
		if(T.b.req[i].tok)CHK(T.b.req[i].submitted);
	/* owner-settle on a nonzero slot: cancel the in-flight
	 * clear, collect keeps the exact first attribution. */
	CHK(i9100_usb_broker_cancel(&T.b,t1)==0);
	drain_tok(t1);
	CHK(i9100_usb_broker_collect(&T.b,t1,&r,0,0,0)==0);
	CHK(r.xfer.state==I9100_EHCI_X_CANCELLED&&
		r.pipe==I9100_UDB_FMT&&r.dir==I9100_UDB_IN&&
		r.epoch==1&&r.owner==BOWNER);
	drain_tok(t2);drain_tok(t3);
	CHK(i9100_usb_broker_collect(&T.b,t2,&r,0,0,0)==0);
	CHK(r.xfer.state==I9100_EHCI_X_DONE&&r.pipe==I9100_UDB_RFS);
	CHK(i9100_usb_broker_collect(&T.b,t3,&r,0,0,0)==0);
	CHK(r.xfer.state==I9100_EHCI_X_DONE&&r.dir==I9100_UDB_OUT);
	drain_tok(t0);
	CHK(i9100_usb_broker_collect(&T.b,t0,&r,dst,sizeof(dst),&n)==0);
	CHK(r.xfer.state==I9100_EHCI_X_DONE&&n==512);
	CHK(teardown()==0);
}
/* The same slot-index convention applies to bulk publish: a
 * submit landing on a nonzero slot is success - returns 0,
 * journals submitted, and settles with its own attribution. */
static void t_nonzero_slot_submit(void)
{
	uint64_t t[4]={0,0,0,0};struct i9100_usb_broker_result r;
	static const unsigned ep_in[3]={1,2,4};
	uint8_t src[512],dst[512];unsigned n=0,i;
	CHK(setup_broker()==0);
	memset(src,0x77,sizeof(src));
	for(i=0;i<3;i++)usbdev_bulk_rx_fill(&T.c.bd,ep_in[i],src,512);
	for(i=0;i<3;i++)T.c.bd.ep[ep_in[i]][1].nak=60;
	/* four in-flight requests occupy slots 0-3 at once. */
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t[0])==0);
	CHK(i9100_usb_broker_submit(&T.b,t[0],I9100_UDB_RAW,
		I9100_UDB_IN,512,0,2000000)==0);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t[1])==0);
	CHK(i9100_usb_broker_submit(&T.b,t[1],I9100_UDB_FMT,
		I9100_UDB_IN,512,0,2000000)==0);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t[2])==0);
	CHK(i9100_usb_broker_submit(&T.b,t[2],I9100_UDB_RFS,
		I9100_UDB_IN,512,0,2000000)==0);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t[3])==0);
	CHK(i9100_usb_broker_clear_halt(&T.b,t[3],I9100_UDB_RAW,
		I9100_UDB_OUT,200000)==0);
	for(i=0;i<I9100_UDB_MAX_REQ;i++)CHK(T.b.req[i].submitted);
	for(i=0;i<4;i++){
		drain_tok(t[i]);n=0;
		CHK(i9100_usb_broker_collect(&T.b,t[i],&r,dst,
			sizeof(dst),&n)==0);
		CHK(r.epoch==1&&r.owner==BOWNER);
	}
	CHK(teardown()==0);
}
/* Token zero is never a live receipt: journal_find refuses it
 * before it could counterfeit an empty slot's record - every
 * gated entry point reports OWNER and touches no HC path. */
static void t_zero_token(void)
{
	unsigned cap=0,wr;struct i9100_usb_broker_result r;
	CHK(setup_broker()==0);
	wr=T.m.h.writes;
	CHK(i9100_usb_broker_payload(&T.b,0,&cap)==0&&!cap);
	CHK(i9100_usb_broker_submit(&T.b,0,I9100_UDB_RAW,
		I9100_UDB_OUT,1,0,200000)==I9100_EHCI_OWNER);
	CHK(i9100_usb_broker_clear_halt(&T.b,0,I9100_UDB_RAW,
		I9100_UDB_IN,200000)==I9100_EHCI_OWNER);
	CHK(i9100_usb_broker_cancel(&T.b,0)==I9100_EHCI_OWNER);
	CHK(i9100_usb_broker_collect(&T.b,0,&r,0,0,0)==
		I9100_EHCI_OWNER);
	CHK(T.m.h.writes==wr);
	CHK(teardown()==0);
}
/* Honest partial copy: a dst smaller than the received stage is
 * capped at dstcap - the verdict still reaps cleanly and the
 * byte count reports what was actually copied. */
static void t_partial_copy(void)
{
	uint8_t src[512],dst[128];uint64_t t;unsigned n=0;
	struct i9100_usb_broker_result r;
	CHK(setup_broker()==0);
	memset(src,0x31,sizeof(src));
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
	CHK(i9100_usb_broker_submit(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,200000)==0);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,dst,sizeof(dst),&n)==0);
	CHK(r.xfer.state==I9100_EHCI_X_DONE&&n==sizeof(dst));
	CHK(!memcmp(dst,src,sizeof(dst)));
	CHK(teardown()==0);
}
/* Full generation cycle across EN OBJECTS: old EN+broker drain
 * and close completely, a NEW en object re-claims the same port
 * and re-enumerates address 6, and a fresh broker binds - the
 * old generation's receipts stay foreign to it. */
static void t_cross_en_roundtrip(void)
{
	uint64_t t=0,old_tok=0;struct i9100_usb_broker_result r;
	struct i9100_usb_enum en2;
	uint8_t src[512],dst[512];
	unsigned n=0,p,iep[3],oep[3];
	CHK(setup_broker()==0);
	memset(src,0x88,sizeof(src));
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t)==0);
	old_tok=t;
	CHK(i9100_usb_broker_submit(&T.b,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,2000000)==0);
	CHK(i9100_usb_broker_invalidate(&T.b)==0);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b,t,&r,dst,sizeof(dst),&n)==0);
	CHK(n==512&&r.epoch==1);
	for(p=0;p<I9100_UDB_NPIPES;p++){
		iep[p]=T.en.r.xmm.pipes[p].in_endpoint&0x7fU;
		oep[p]=T.en.r.xmm.pipes[p].out_endpoint&0x7fU;
	}
	CHK(i9100_usb_broker_close(&T.b)==0);
	CHK(i9100_usb_enum_close(&T.en)==0);
	/* a NEW EN object re-claims the same port and address 6. */
	memset(&en2,0,sizeof(en2));
	CHK(i9100_usb_enum_init(&en2,1,&T.e,&T.enio)==0);
	T.c.ed.addr=0;usbdev_bulk_init(&T.c.bd,&T.m,6);
	for(p=0;p<I9100_UDB_NPIPES;p++)
		{usbdev_bulk_ep(&T.c.bd,iep[p],1);
		 usbdev_bulk_ep(&T.c.bd,oep[p],0);}
	CHK(i9100_usb_enumerate(&en2,1,2000000)==0);
	CHK(en2.r.configured&&en2.r.xmm_ok&&en2.device_valid&&
		en2.device_epoch==1);
	CHK(i9100_usb_broker_init(&T.b2,1,&en2,&T.bio)==0);
	/* the old generation's receipt is foreign to the new
	 * broker: OWNER before any HC path is touched. */
	CHK(i9100_usb_broker_cancel(&T.b2,old_tok)==I9100_EHCI_OWNER);
	CHK(i9100_usb_broker_collect(&T.b2,old_tok,&r,0,0,0)==
		I9100_EHCI_OWNER);
	memset(src,0x99,sizeof(src));
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512);
	CHK(i9100_usb_broker_reserve(&T.b2,BOWNER,&t)==0);
	CHK(i9100_usb_broker_submit(&T.b2,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,200000)==0);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b2,t,&r,dst,sizeof(dst),&n)==0);
	CHK(n==512&&r.epoch==1&&!memcmp(dst,src,512));
	CHK(i9100_usb_broker_close(&T.b2)==0);
	CHK(i9100_usb_enum_close(&en2)==0);
	CHK(i9100_ehci_close(&T.e)==0&&i9100_hsic_host_close(&T.host)==0);
}
/* R056 F01 regression: a close that FAILS HALFWAY has already
 * released real identity (address6 gone, port still held) - the
 * object must be terminal for every admission path: no new
 * binding, child hold, work lease or re-enumerate, only a
 * same-owner close retry may finish.  The early children/
 * workers BUSY never seals the gate, so a refused close with
 * nothing released keeps the binding fully usable. */
static unsigned hc_lock_calls;
static int (*saved_hc_lock)(void *);
static int fail_second_hc_lock(void *p)
{if(++hc_lock_calls==2)return -1;return saved_hc_lock(p);}
static void t_closing_gate(void)
{
	struct i9100_usb_enum en2;struct i9100_usb_enum_binding sn;
	uint64_t t=0;struct i9100_usb_broker_result r;
	uint8_t src[512],dst[512];unsigned n=0,p,iep[3],oep[3];
	CHK(setup_broker()==0);
	for(p=0;p<I9100_UDB_NPIPES;p++){
		iep[p]=T.en.r.xmm.pipes[p].in_endpoint&0x7fU;
		oep[p]=T.en.r.xmm.pipes[p].out_endpoint&0x7fU;
	}
	CHK(i9100_usb_broker_close(&T.b)==0);
	/* port release's HC lock refuses once: close dies after the
	 * address grant is already gone - half-released identity. */
	saved_hc_lock=T.e.io.lock;T.e.io.lock=fail_second_hc_lock;
	hc_lock_calls=0;
	CHK(i9100_usb_enum_close(&T.en)==I9100_EHCI_BUSY);
	T.e.io.lock=saved_hc_lock;
	CHK(T.en.claimed_addr==-1&&T.en.claimed_port==1&&
		T.en.device_valid&&T.en.closing);
	/* every admission path on the half-released object refuses */
	CHK(i9100_usb_broker_init(&T.b,1,&T.en,&T.bio)==
		I9100_ENUM_STATE&&!T.b.bound);
	CHK(i9100_usb_enum_child_hold(&T.en)==I9100_ENUM_STATE);
	CHK(i9100_usb_enum_work_begin(&T.en,T.en.dev_key,
		T.en.device_epoch)==I9100_ENUM_STATE);
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==I9100_ENUM_STATE);
	CHK(i9100_usb_enum_binding(&T.en,&sn)==0&&!sn.valid);
	/* a same-owner close retry finishes: every remaining
	 * reference drops - port, consumer lease, the object. */
	CHK(i9100_usb_enum_close(&T.en)==0);
	CHK(T.en.claimed_port==-1&&!T.en.held&&T.en.closed);
	/* a NEW EN object re-claims port+address and runs the full
	 * broker path - the sealed object never reopened. */
	memset(&en2,0,sizeof(en2));
	CHK(i9100_usb_enum_init(&en2,1,&T.e,&T.enio)==0);
	T.c.ed.addr=0;usbdev_bulk_init(&T.c.bd,&T.m,6);
	for(p=0;p<I9100_UDB_NPIPES;p++)
		{usbdev_bulk_ep(&T.c.bd,iep[p],1);
		 usbdev_bulk_ep(&T.c.bd,oep[p],0);}
	CHK(i9100_usb_enumerate(&en2,1,2000000)==0);
	CHK(en2.r.configured&&en2.device_valid);
	CHK(i9100_usb_broker_init(&T.b2,1,&en2,&T.bio)==0);
	CHK(T.b2.bound==6&&T.b2.valid);
	memset(src,0x44,sizeof(src));
	usbdev_bulk_rx_fill(&T.c.bd,2,src,512);
	CHK(i9100_usb_broker_reserve(&T.b2,BOWNER,&t)==0);
	CHK(i9100_usb_broker_submit(&T.b2,t,I9100_UDB_RAW,
		I9100_UDB_IN,512,0,200000)==0);
	drain_tok(t);
	CHK(i9100_usb_broker_collect(&T.b2,t,&r,dst,sizeof(dst),&n)==0);
	CHK(n==512&&!memcmp(dst,src,512));
	CHK(i9100_usb_broker_close(&T.b2)==0);
	CHK(i9100_usb_enum_close(&en2)==0);
	CHK(i9100_ehci_close(&T.e)==0&&i9100_hsic_host_close(&T.host)==0);
}
/* The wire port is ONE shared resource: a second EN on the same
 * controller+port is refused BEFORE it can write RESET - the
 * old binding's device_valid survives untouched. */
static unsigned reset_writes;
static void (*saved_w32)(void *,unsigned,unsigned,uint32_t);
static void counting_w32(void *c,unsigned w,unsigned o,uint32_t v)
{
	if(w==I9100_HSIC_EHCI&&o==EOPS_OFF(&T.m)+
		I9100_EHCI_PORTSC0+4U&&(v&I9100_EHCI_PSC_RESET))
		reset_writes++;
	saved_w32(c,w,o,v);
}
static void t_second_en_port(void)
{
	struct i9100_usb_enum en2;
	CHK(setup_broker()==0);
	memset(&en2,0,sizeof(en2));
	CHK(i9100_usb_enum_init(&en2,1,&T.e,&T.enio)==0);
	saved_w32=T.host.io.write32;T.host.io.write32=counting_w32;
	CHK(i9100_usb_enumerate(&en2,1,2000000)==I9100_EHCI_BUSY);
	CHK(reset_writes==0&&T.en.device_valid&&T.en.children==1);
	T.host.io.write32=saved_w32;
	CHK(i9100_usb_enum_close(&en2)==0);
	CHK(teardown()==0);
}
/* Journal lifecycle: four reserve/cancel cycles free every slot
 * - capacity is bounded but never consumed permanently, and a
 * recycled slot still carries exact attribution. */
static void t_journal_churn(void)
{
	uint64_t t[4],t5;unsigned i;uint8_t src[17];
	struct i9100_usb_broker_result r;
	CHK(setup_broker()==0);
	for(i=0;i<4;i++)CHK(i9100_usb_broker_reserve(&T.b,BOWNER,
		&t[i])==0);
	CHK(i9100_usb_broker_reserve(&T.b,BOWNER,&t5)==
		I9100_EHCI_BUSY); /* full journal - no HC token taken */
	for(i=0;i<4;i++)CHK(i9100_usb_broker_cancel(&T.b,t[i])==0);
	memset(src,0x55,sizeof(src));
	CHK(b_out_submit(I9100_UDB_RAW,src,sizeof(src),0,&t5)==0);
	drain_tok(t5);
	CHK(i9100_usb_broker_collect(&T.b,t5,&r,0,0,0)==0);
	CHK(r.owner==BOWNER&&r.epoch==1&&r.pipe==I9100_UDB_RAW);
	CHK(teardown()==0);
}

int main(void)
{
	void(*f[])(void)={t_open_normal,t_disabled,
		t_reject_unconfigured,t_reject_boot,t_reject_unknown,
		t_reject_noenum,t_reject_badcache,t_dup_broker,
		t_enum_gates,t_raw_io,t_all_pipes,t_clear_halt,
		t_receipts,t_close_busy,t_invalidate,t_roundtrip,
		t_epoch_exhaustion,t_foreign_receipt,t_foreign_gates,
		t_reserved_close,t_nonzero_slot_clear,
		t_nonzero_slot_submit,t_zero_token,t_partial_copy,
		t_cross_en_roundtrip,t_closing_gate,
		t_second_en_port,t_journal_churn};
	unsigned i;for(i=0;i<sizeof(f)/sizeof(*f);i++)f[i]();
	if(fails){printf("FAILS %u\n",fails);return 1;}
	printf("PASS %zu\n",sizeof(f)/sizeof(*f));return 0;
}
