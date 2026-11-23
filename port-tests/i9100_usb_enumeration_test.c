/* SPDX-License-Identifier: BSD-2-Clause */
/* USB enumeration consumer over the real EHCI control core and the
 * fake HC engine.  The device model only ANSWERS SETUP requests
 * through real qH/qTD descriptor memory - every byte in en->r came
 * through collect(). */
#include "i9100_usb_enumeration_facade.h"
#include <stdio.h>
#include <stdlib.h>

static struct {
	struct i9100_ehci_model m;
	struct i9100_hsic_host host;
	struct i9100_hsic_host_io hio;
	struct i9100_ehci_host e;
	struct i9100_ehci_io eio;
	struct i9100_ehci_dma_model desc,data[I9100_EHCI_MAX_XFER];
	struct i9100_usbdev dev;
	struct i9100_usb_enum en;
	struct i9100_usb_enum_io enio;
} T;
static uint8_t desc_mem[8192] __attribute__((aligned(128)));
static uint8_t data_mem[I9100_EHCI_MAX_XFER][4096] __attribute__((aligned(4096)));
#define DESC_PHYS 0x48000000U
#define DATA_PHYS 0x48010000U
static unsigned fails;
#define CHK(c) do{if(!(c)){printf("FAIL %s:%d %s\n",__func__,__LINE__,#c);fails++;return;}}while(0)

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
	if(i9100_ehci_enable(&T.e))return -8;
	usbdev_cold(&T.dev,&T.m);
	usbdev_io_make(&T.enio,&T.dev);
	return 0;
}
static int setup_enum(void)
{
	int e=setup_all();if(e)return e;
	return i9100_usb_enum_init(&T.en,1,&T.e,&T.enio);
}
/* dev_nostr copies: iProduct lives at dev_desc[15] - index [14]
 * is iManufacturer and must NOT drive the product fetch. */
static int teardown(void)
{
	int a=i9100_usb_enum_close(&T.en);
	int b=i9100_ehci_close(&T.e);
	int c=i9100_hsic_host_close(&T.host);
	return a?a:(b?b:c);
}
static void t_normal(void)
{
	/* NORMAL VID/PID with only a SIMPLIFIED 2-interface CDC set:
	 * identity is recorded and the device classifies as NORMAL,
	 * but the real three-pipe XMM profile matcher refuses the
	 * topology - a VID/PID match is never enough to configure. */
	const struct i9100_usb_enum_result *r;
	CHK(setup_enum()==0);
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	r=&T.en.r;
	CHK(r->phase==I9100_ENUM_DONE&&r->configured==0);
	CHK(r->address==6&&r->vid==0x1519U&&r->pid==0x0020U);
	CHK(r->profile==I9100_ENUM_PROF_NORMAL);
	CHK(r->dev_desc_len==18&&r->dev_desc[0]==18&&r->dev_desc[7]==64);
	CHK(r->cfg_len==sizeof(USBDEV_CFG_NORMAL));
	CHK(!memcmp(r->cfg_raw,USBDEV_CFG_NORMAL,r->cfg_len));
	/* CDC UNION + data interface + endpoints captured */
	CHK(r->cdc_union_present&&r->cdc_data_intf==1);
	CHK(r->n_intf==2&&r->n_ep==3);
	CHK(r->intf[0].number==0&&r->intf[0].class_==2);
	CHK(r->intf[1].number==1&&r->intf[1].class_==10);
	/* strings: real bytes from the device */
	CHK(r->str_lang_len==4&&r->str_lang[1]==3);
	CHK(r->str_product_len==sizeof(USBDEV_PROD)&&r->str_error==0);
	/* profile rejected the simplified topology: NOTHING
	 * configured, xmm_ok stays 0 - honest refusal, no pretend */
	CHK(r->xmm_ok==0&&T.dev.cfg_setups==0);
	CHK(teardown()==0);
}
static void t_normal_xmm(void)
{
	/* The REAL U1 three-pipe set: control 0/2/4 -> data 1/3/5,
	 * CDC comm+acm+at, UNION slave=ctrl+1, HS bulk 512.  The
	 * matcher binds it, the cached profile lands, and only then
	 * is SET_CONFIGURATION issued. */
	const struct i9100_usb_enum_result *r;
	CHK(setup_enum()==0);
	T.dev.cfg=USBDEV_CFG_XMM;T.dev.cfg_len=sizeof(USBDEV_CFG_XMM);
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	r=&T.en.r;
	CHK(r->phase==I9100_ENUM_DONE&&r->configured==1);
	CHK(r->profile==I9100_ENUM_PROF_NORMAL&&r->xmm_ok==1);
	CHK(r->n_intf==6&&r->n_ep==9);
	CHK(r->cdc_union_present==3);
	CHK(r->xmm.vid==0x1519U&&r->xmm.pid==0x0020U);
	CHK(r->xmm.pipes[0].control_interface==0&&
		r->xmm.pipes[0].data_interface==1);
	CHK(r->xmm.pipes[1].control_interface==2&&
		r->xmm.pipes[1].data_interface==3);
	CHK(r->xmm.pipes[2].control_interface==4&&
		r->xmm.pipes[2].data_interface==5);
	CHK(r->xmm.pipes[0].in_endpoint==0x81&&
		r->xmm.pipes[0].out_endpoint==0x01&&
		r->xmm.pipes[0].max_packet==512);
	CHK(r->xmm.pipes[2].in_endpoint==0x84&&
		r->xmm.pipes[2].out_endpoint==0x04);
	CHK(T.dev.cfgd==r->cfg_value&&T.dev.cfg_setups==1);
	CHK(teardown()==0);
}
static void t_address_order(void)
{
	/* strict order: address0 requests BEFORE SET_ADDRESS, new
	 * address only after the status stage + settle.  The model
	 * records (devaddr,req) per IN qTD - the first SET_ADDRESS
	 * must be the last devaddr==0 transaction before a 6. */
	unsigned i,n0=0,saw_sa=0;
	CHK(setup_enum()==0);
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	for(i=0;i<T.dev.calls;i++){
		unsigned req=T.dev.req_log[i]&0xffU;
		unsigned da=(T.dev.req_log[i]>>8)&0x7fU;
		if(!saw_sa){CHK(da==0);n0++;}
		else CHK(da==6);
		if(req==5)saw_sa=i+1;
	}
	CHK(saw_sa&&n0>=3);      /* dev8 + dev18 + status settle */
	CHK(teardown()==0);
}
static void t_boot_recorded(void)
{
	CHK(setup_enum()==0);
	T.dev.dev=USBDEV_DEV_BOOT;T.dev.dev_len=18;
	T.dev.cfg=USBDEV_CFG_BOOT;T.dev.cfg_len=sizeof(USBDEV_CFG_BOOT);
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	/* boot profile is ENUMERATED + RECORDED, never configured:
	 * no firmware/CP business from the HC layer */
	CHK(T.en.r.phase==I9100_ENUM_DONE);
	CHK(T.en.r.profile==I9100_ENUM_PROF_BOOT);
	CHK(T.en.r.vid==0x058bU&&T.en.r.pid==0x0041U);
	CHK(T.en.r.configured==0&&T.dev.cfg_setups==0);
	CHK(teardown()==0);
}
static void t_unknown_recorded(void)
{
	CHK(setup_enum()==0);
	T.dev.dev=USBDEV_DEV_UNK;T.dev.dev_len=18;
	T.dev.cfg=USBDEV_CFG_UNK;T.dev.cfg_len=sizeof(USBDEV_CFG_UNK);
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	CHK(T.en.r.phase==I9100_ENUM_DONE);
	CHK(T.en.r.profile==I9100_ENUM_PROF_UNKNOWN);
	CHK(T.en.r.configured==0&&T.dev.cfg_setups==0);
	CHK(teardown()==0);
}
static void t_no_device(void)
{
	CHK(setup_enum()==0);
	T.m.portsc[1]&=~I9100_EHCI_PSC_CCS;
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==I9100_ENUM_NO_DEVICE);
	CHK(T.en.r.phase==I9100_ENUM_FAILED);
	CHK(T.en.r.error==I9100_ENUM_NO_DEVICE);
	CHK(T.dev.calls==0); /* zero transfers on an empty port */
	CHK(teardown()==0);
}
static void t_port_owner(void)
{
	CHK(setup_enum()==0);
	T.m.portsc[1]|=I9100_EHCI_PSC_OWNER;
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==I9100_ENUM_NO_DEVICE);
	CHK(T.dev.calls==0);
	CHK(teardown()==0);
}
static void t_overcurrent(void)
{
	CHK(setup_enum()==0);
	T.m.portsc[1]|=I9100_EHCI_PSC_OCC;
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==I9100_ENUM_OVERCURRENT);
	CHK(T.dev.calls==0);
	CHK(teardown()==0);
}
static void t_addr_ignored(void)
{
	/* device ignores SET_ADDRESS: the dev18 re-read at the new
	 * address must fail - the settle/address proof is real */
	CHK(setup_enum()==0);
	T.dev.ignore_addr=1;
	CHK(i9100_usb_enumerate(&T.en,1,2000000)!=0);
	CHK(T.en.r.phase==I9100_ENUM_FAILED);
	CHK(T.en.r.error==I9100_EHCI_TIMEOUT);
	CHK(teardown()==0);
}
static void t_stall_cfg(void)
{
	CHK(setup_enum()==0);
	T.dev.stall_idx=2; /* STALL every config-descriptor request */
	CHK(i9100_usb_enumerate(&T.en,1,2000000)!=0);
	CHK(T.en.r.phase==I9100_ENUM_FAILED);
	CHK(T.en.r.error==I9100_EHCI_STALL);
	CHK(T.en.r.address==6); /* address stage had landed */
	CHK(teardown()==0);
}
static void t_nak_timeout(void)
{
	CHK(setup_enum()==0);
	T.dev.nak_calls=0xffffU;
	CHK(i9100_usb_enumerate(&T.en,1,200000)==I9100_EHCI_TIMEOUT);
	CHK(T.en.r.phase==I9100_ENUM_FAILED);
	CHK(T.en.r.error==I9100_EHCI_TIMEOUT);
	CHK(teardown()==0);
}
static void t_malformed(void)
{
	static const struct{const uint8_t *c;unsigned l;int err;}cases[]={
		{USBDEV_CFG_DUPEP,sizeof(USBDEV_CFG_DUPEP),I9100_ENUM_PARSE},
		{USBDEV_CFG_ZEROMPs,sizeof(USBDEV_CFG_ZEROMPs),I9100_ENUM_PARSE},
		{USBDEV_CFG_OVERRUN,sizeof(USBDEV_CFG_OVERRUN),I9100_ENUM_PARSE},
		{USBDEV_CFG_ZEROLEN,sizeof(USBDEV_CFG_ZEROLEN),I9100_ENUM_PARSE},
		{USBDEV_CFG_NOINTF,sizeof(USBDEV_CFG_NOINTF),I9100_ENUM_NO_CONFIG},
	};
	unsigned i;
	for(i=0;i<sizeof(cases)/sizeof(cases[0]);i++){
		int rc;
		if(setup_enum()){printf("FAIL setup malformed %u\n",i);
			fails++;continue;}
		T.dev.cfg=cases[i].c;T.dev.cfg_len=cases[i].l;
		rc=i9100_usb_enumerate(&T.en,1,2000000);
		if(rc!=cases[i].err){printf(
			"FAIL malformed %u rc=%d want=%d\n",i,rc,cases[i].err);
			fails++;}
		if(T.en.r.error!=cases[i].err){printf(
			"FAIL malformed %u err=%d\n",i,T.en.r.error);fails++;}
		if(teardown()){printf("FAIL teardown malformed %u\n",i);
			fails++;}
	}
}
static void t_strings_independent(void)
{
	/* iProduct==0 device: no string fetch at all, result still
	 * honest (str_lang_len==0, str_error==0) - nothing faked. */
	static uint8_t dev_nostr[18];
	CHK(setup_enum()==0);
	memcpy(dev_nostr,USBDEV_DEV_NORMAL,18);dev_nostr[15]=0;
	T.dev.dev=dev_nostr;
	T.dev.cfg=USBDEV_CFG_UNK;T.dev.cfg_len=sizeof(USBDEV_CFG_UNK);
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	CHK(T.en.r.str_lang_len==0&&T.en.r.str_error==0);
	CHK(teardown()==0);
	/* string STALL: enumeration still lands, failure is only
	 * recorded - never propagated as a device error */
	CHK(setup_enum()==0);
	T.dev.stall_idx=3;
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	CHK(T.en.r.phase==I9100_ENUM_DONE);
	CHK(T.en.r.str_error!=0);
	CHK(teardown()==0);
}
static void t_short_device(void)
{
	/* an 8-byte device descriptor: the full 18B read must be
	 * reported short - never padded with stale data page */
	CHK(setup_enum()==0);
	T.dev.dev=USBDEV_DEV_SHORT;T.dev.dev_len=8;
	CHK(i9100_usb_enumerate(&T.en,1,2000000)!=0);
	CHK(T.en.r.phase==I9100_ENUM_FAILED);
	CHK(T.en.r.dev_desc_len==8); /* 8B read landed, 18B short */
	CHK(teardown()==0);
}
static void t_consumer_close_barrier(void)
{
	/* a live consumer holds the controller: EHCI close refuses
	 * while the lease exists, then succeeds after release */
	CHK(setup_enum()==0);
	CHK(T.en.held==1);
	CHK(i9100_ehci_close(&T.e)==I9100_EHCI_BUSY);
	CHK(i9100_usb_enum_close(&T.en)==0);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_collect_identity(void)
{
	/* a collected slot cannot be re-collected with the same old
	 * receipt: identity dies with the reap */
	uint64_t tok=0;struct i9100_ehci_xsw v;
	unsigned n;uint8_t buf[32];int slot;
	CHK(setup_enum()==0);
	slot=i9100_ehci_reserve(&T.e,&tok);CHK(slot>=0&&tok);
	CHK(i9100_ehci_cancel_on(&T.e,tok)==0);
	/* cancelled reservation frees instantly; old receipt dead */
	CHK(i9100_ehci_collect(&T.e,tok,&v,buf,32,&n)!=0);
	/* reserve again on the SAME slot - old token still invalid */
	{uint64_t tok2=0;int s2=i9100_ehci_reserve(&T.e,&tok2);
	CHK(s2==slot&&tok2!=tok);
	CHK(i9100_ehci_collect(&T.e,tok,&v,buf,32,&n)!=0);
	CHK(i9100_ehci_cancel_on(&T.e,tok2)==0);}
	CHK(teardown()==0);
}
static void t_busy_lock(void)
{
	CHK(setup_enum()==0);
	T.dev.elock=1; /* consumer serialization held: BUSY, no I/O */
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==I9100_EHCI_BUSY);
	CHK(T.dev.calls==0);
	T.dev.elock=0;
	CHK(i9100_usb_enumerate(&T.en,1,2000000)==0);
	CHK(teardown()==0);
}
static void t_disabled(void)
{
	struct i9100_usb_enum e2;
	memset(&e2,0,sizeof(e2));
	CHK(setup_all()==0);
	/* disabled attach: no lease, no port I/O, closes cleanly */
	CHK(i9100_usb_enum_init(&e2,0,&T.e,&T.enio)==0);
	CHK(e2.held==0);
	CHK(i9100_usb_enumerate(&e2,1,2000000)==I9100_ENUM_STATE);
	CHK(T.dev.calls==0);
	CHK(i9100_usb_enum_close(&e2)==0);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_disabled_nonboolean(void)
{
	/* Strict enabled==1: 2 and -1 are disabled - no lease, no
	 * port I/O, enumerate refuses before touching the HC. */
	struct i9100_usb_enum e2;
	CHK(setup_all()==0);
	memset(&e2,0,sizeof(e2));
	CHK(i9100_usb_enum_init(&e2,2,&T.e,&T.enio)==0);
	CHK(e2.held==0&&e2.enabled==0);
	CHK(i9100_usb_enumerate(&e2,1,2000000)==I9100_ENUM_STATE);
	CHK(T.dev.calls==0);
	CHK(i9100_usb_enum_close(&e2)==0);
	memset(&e2,0,sizeof(e2));
	CHK(i9100_usb_enum_init(&e2,-1,&T.e,&T.enio)==0);
	CHK(e2.held==0&&e2.enabled==0);
	CHK(i9100_usb_enumerate(&e2,1,2000000)==I9100_ENUM_STATE);
	CHK(i9100_usb_enum_close(&e2)==0);
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
static void t_deadlines(void)
{
	/* deadline==0 refuses before ANY I/O; a 1ms deadline never
	 * starts the 55ms reset - the failure is bounded and no
	 * address/settle phase is even attempted. */
	unsigned reads0,writes0;
	CHK(setup_enum()==0);
	reads0=T.m.h.reads;writes0=T.m.h.writes;
	CHK(i9100_usb_enumerate(&T.en,1,0)==I9100_ENUM_ARGUMENT);
	CHK(T.m.h.reads==reads0&&T.m.h.writes==writes0);
	CHK(i9100_usb_enumerate(&T.en,1,1000)==I9100_EHCI_TIMEOUT);
	CHK(T.en.r.phase==I9100_ENUM_FAILED);
	CHK(T.en.r.error==I9100_EHCI_TIMEOUT&&T.dev.calls==0);
	CHK(teardown()==0);
}
static void t_settle_proof(void)
{
	/* A delay source that does NOT advance the clock can never
	 * satisfy the 2ms address-settle proof - the failure is a
	 * bounded refusal, not a silently skipped wait. */
	CHK(setup_enum()==0);
	T.dev.skip_delay=1;
	CHK(i9100_usb_enumerate(&T.en,1,2000000)!=0);
	CHK(T.en.r.phase==I9100_ENUM_FAILED);
	CHK(T.en.r.error==I9100_EHCI_TIMEOUT);
	CHK(T.en.r.address==0); /* new address never reached */
	CHK(teardown()==0);
}
static void t_close_inflight(void)
{
	/* enum_close while a transfer is in flight cancels ONLY our
	 * receipt: the foreign reservation below is untouched */
	uint64_t ftok=0;int fslot;
	CHK(setup_enum()==0);
	fslot=i9100_ehci_reserve(&T.e,&ftok);CHK(fslot>=0);
	CHK(i9100_usb_enum_close(&T.en)==0);
	/* our lease is gone; the foreign reservation still stands */
	{struct i9100_ehci_xsw v;unsigned n;uint8_t b[4];
	CHK(i9100_ehci_collect(&T.e,ftok,&v,b,4,&n)!=0);/* still RESERVED */
	CHK(i9100_ehci_cancel_on(&T.e,ftok)==0);}
	CHK(i9100_ehci_close(&T.e)==0);
	CHK(i9100_hsic_host_close(&T.host)==0);
}
int main(void)
{
	t_normal();t_normal_xmm();t_address_order();t_boot_recorded();
	t_unknown_recorded();t_no_device();t_port_owner();
	t_overcurrent();t_addr_ignored();t_stall_cfg();t_nak_timeout();
	t_malformed();t_strings_independent();t_short_device();
	t_consumer_close_barrier();t_collect_identity();
	t_busy_lock();t_disabled();t_disabled_nonboolean();
	t_deadlines();t_settle_proof();t_close_inflight();
	if(fails){printf("usb-enum: %u FAILURES\n",fails);return 1;}
	printf("usb-enum: all scenarios passed\n");return 0;
}
