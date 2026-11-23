/* SPDX-License-Identifier: BSD-2-Clause */
/* Fake-HC/device suite for generic EHCI bulk endpoints: real QH/qTD
 * memory, per-packet device answers, owner-scoped handles.  The
 * driver is judged only through shared descriptor state. */
#include "i9100_ehci_bulk_facade.h"
#include <stdio.h>
#include <stdlib.h>

static struct {
	struct i9100_ehci_model m;
	struct i9100_usbdev_bulk dev;
	struct i9100_hsic_host host;
	struct i9100_hsic_host_io hio;
	struct i9100_ehci_host e;
	struct i9100_ehci_io eio;
	struct i9100_ehci_dma_model desc,data[I9100_EHCI_MAX_XFER];
} T;
static uint8_t desc_mem[8192] __attribute__((aligned(128)));
static uint8_t data_mem[I9100_EHCI_MAX_XFER][4096] __attribute__((aligned(4096)));
#define DESC_PHYS 0x48000000U
#define DATA_PHYS 0x48010000U
static unsigned fails;
#define CHK(c) do{if(!(c)){printf("FAIL %s:%d %s\n",__func__,__LINE__,#c);fails++;return;}}while(0)
#define DEVA 6U
#define OWNER ((uintptr_t)0x0b10cafeU)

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
	usbdev_bulk_init(&T.dev,&T.m,DEVA);
	usbdev_bulk_attach(&T.dev,&T.m);
	return i9100_ehci_enable(&T.e);
}
static void drain(unsigned slot)
{
	unsigned k;
	for(k=0;k<200;k++){i9100_ehci_poll(&T.e);
		if(T.e.x[slot].state!=I9100_EHCI_X_LINKED)break;
		ehci_drive(&T.m,1);}
}
/* token's low byte is the slot - drain the slot a receipt names */
static void drain_tok(uint64_t tok){drain((unsigned)(tok&0xffU));}
static int out_submit_to(uint64_t h,const uint8_t *src,unsigned len,
	unsigned flags,unsigned timeout_us,uint64_t *tok)
{
	uint8_t *p;unsigned mx=0;int rc;
	uint64_t t;
	rc=i9100_ehci_reserve(&T.e,&t);
	if(rc<0)return rc;
	p=i9100_ehci_payload(&T.e,t,&mx);
	if(len&&(!p||mx<I9100_EHCI_STAGE_MAX))return -9;
	if(len)memcpy(p,src,len);
	rc=i9100_ehci_bulk_on(&T.e,t,h,len,flags,timeout_us);
	if(rc<0){i9100_ehci_cancel_on(&T.e,t);return rc;}
	if(tok)*tok=t;
	return rc;
}
static int out_submit(uint64_t h,const uint8_t *src,unsigned len,
	unsigned flags,uint64_t *tok)
{
	return out_submit_to(h,src,len,flags,200000,tok);
}
static uint32_t *qhslot(unsigned s){return (uint32_t *)(desc_mem+s*I9100_EHCI_SLOT);}

/* OUT transfer, full pace: staged bytes arrive packet-by-packet at
 * the device with sequential toggles; overlay dt lands back in the
 * endpoint state. */
static void t_out_basic(void)
{
	uint64_t h,t;struct i9100_ehci_ep_status st;
	struct i9100_ehci_xsw v;uint8_t src[1536];unsigned i;
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	CHK(i9100_ehci_ep_open(&T.e,0xd001,1,DEVA,2,0,512,OWNER,&h)==0);
	for(i=0;i<sizeof(src);i++)src[i]=(uint8_t)i;
	CHK(out_submit(h,src,sizeof(src),0,&t)==0);
	CHK((qhslot(1)[1]&(1U<<14))==0); /* DTC=0 */
	CHK((qhslot(1)[1]>>16&0x7ffU)==512);
	CHK((qhslot(1)[1]&0x7f)==DEVA);
	CHK((qhslot(1)[1]>>8&0xf)==2);
	drain_tok(t);
	CHK(T.e.x[t&0xffU].state==I9100_EHCI_X_DONE);
	CHK(T.dev.ep[2][0].tx_len==1536);
	CHK(!memcmp(T.dev.ep[2][0].tx,src,1536));
	CHK(T.dev.ep[2][0].packets==3); /* 3 full packets */
	CHK(T.dev.ep[2][0].expect_dt==1); /* DATA0->1->0->1 */
	CHK(i9100_ehci_ep_status(&T.e,h,&st)==0);
	CHK(st.dt==1&&st.dt_known==1&&!st.halted);
	CHK(i9100_ehci_collect(&T.e,t,&v,0,0,0)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* IN short packet = normal completion with honest received count;
 * device-side dt matches host overlay at every packet. */
static void t_in_short(void)
{
	uint64_t h,t;struct i9100_ehci_xsw v;
	struct i9100_ehci_ep_status st;
	uint8_t rx[300],dst[1024];unsigned i,n=0;
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,3,1);
	for(i=0;i<sizeof(rx);i++)rx[i]=(uint8_t)(0x5a+i);
	usbdev_bulk_rx_fill(&T.dev,3,rx,sizeof(rx));
	CHK(i9100_ehci_ep_open(&T.e,0xd002,1,DEVA,3,1,512,OWNER,&h)==0);
	CHK(i9100_ehci_reserve(&T.e,&t)==0);
	CHK(i9100_ehci_bulk_on(&T.e,t,h,1024,0,200000)==0);
	drain_tok(t);
	CHK(T.e.x[t&0xffU].state==I9100_EHCI_X_DONE); /* NOT short-error */
	CHK(i9100_ehci_collect(&T.e,t,&v,dst,sizeof(dst),&n)==0);
	CHK(n==300&&!memcmp(dst,rx,300));
	CHK(T.dev.ep[3][1].packets==1); /* one 300B packet */
	/* one ACKed packet flipped the wire toggle: host proves DT1
	 * through the endpoint status, never a tautology. */
	CHK(i9100_ehci_ep_status(&T.e,h,&st)==0);
	CHK(st.dt==1&&st.dt_known==1);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* ZLP policy: flag + MPS-multiple appends a real zero packet that
 * flips the toggle once more; non-multiple never appends; len0 is
 * itself one zero packet. */
static void t_out_zlp(void)
{
	uint64_t h,t;struct i9100_ehci_ep_status st;
	uint8_t src[512];
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,1,0);
	CHK(i9100_ehci_ep_open(&T.e,0xd003,1,DEVA,1,0,512,OWNER,&h)==0);
	memset(src,0x33,sizeof(src));
	CHK(out_submit(h,src,512,I9100_EHCI_BULK_ZLP,&t)==0);
	drain_tok(t);
	CHK(T.e.x[t&0xffU].state==I9100_EHCI_X_DONE);
	CHK(T.dev.ep[1][0].tx_len==512);
	CHK(T.dev.ep[1][0].packets==2); /* data + ZLP */
	CHK(i9100_ehci_ep_status(&T.e,h,&st)==0&&st.dt==0);
	CHK(i9100_ehci_collect(&T.e,t,&(struct i9100_ehci_xsw){0},0,0,0)==0);
	/* non-multiple: no ZLP even with the flag */
	CHK(out_submit(h,src,511,I9100_EHCI_BULK_ZLP,&t)==0);
	drain_tok(t);
	CHK(T.dev.ep[1][0].tx_len==512+511);
	CHK(T.dev.ep[1][0].packets==3); /* one 511 packet */
	CHK(i9100_ehci_collect(&T.e,t,&(struct i9100_ehci_xsw){0},0,0,0)==0);
	/* zero-length OUT is itself exactly one ZLP */
	CHK(out_submit(h,0,0,I9100_EHCI_BULK_ZLP,&t)==0);
	drain_tok(t);
	CHK(T.dev.ep[1][0].packets==4); /* one ZLP */
	CHK(i9100_ehci_ep_status(&T.e,h,&st)==0&&st.dt==0);
	CHK(i9100_ehci_collect(&T.e,t,&(struct i9100_ehci_xsw){0},0,0,0)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* NAK holds the packet, no toggle advance, honest timeout retry. */
static void t_out_nak_timeout(void)
{
	uint64_t h,t;uint8_t src[512];
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	T.dev.ep[2][0].nak=9999; /* never ACKs */
	CHK(i9100_ehci_ep_open(&T.e,0xd004,1,DEVA,2,0,512,OWNER,&h)==0);
	CHK(out_submit_to(h,src,512,0,300,&t)==0);
	drain_tok(t);
	CHK(T.e.x[t&0xffU].state==I9100_EHCI_X_TIMEOUT);
	CHK(T.dev.ep[2][0].packets==0);
	CHK(T.dev.ep[2][0].expect_dt==0); /* untouched */
	CHK(i9100_ehci_ep_status(&T.e,h,
		&(struct i9100_ehci_ep_status){0})==0);
	CHK(T.e.ep[0].dt_known==1&&T.e.ep[0].dt==0);
	CHK(i9100_ehci_collect(&T.e,t,&(struct i9100_ehci_xsw){0},0,0,0)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* STALL halts the endpoint; only a REAL CLEAR_FEATURE control
 * transfer whose status lands resets host toggle to DATA0. */
static void t_stall_clearhalt(void)
{
	uint64_t h,t,ct;
	uint8_t src[512];struct i9100_ehci_xsw v;
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,4,0);
	T.dev.ep[4][0].halt=1; /* device comes up stalled */
	CHK(i9100_ehci_ep_open(&T.e,0xd005,1,DEVA,4,0,512,OWNER,&h)==0);
	CHK(out_submit(h,src,512,0,&t)==0);
	drain_tok(t);
	CHK(T.e.x[t&0xffU].state==I9100_EHCI_X_STALL);
	CHK(T.e.ep[0].halted==1);
	/* halted endpoint refuses NEW data */
	CHK(i9100_ehci_reserve(&T.e,&ct)>=0);
	CHK(i9100_ehci_bulk_on(&T.e,ct,h,512,0,200000)==I9100_EHCI_STALL);
	CHK(i9100_ehci_cancel_on(&T.e,ct)==0);
	CHK(i9100_ehci_collect(&T.e,t,&v,0,0,0)==0);
	/* real CLEAR_FEATURE as a credentialed control transfer */
	CHK(i9100_ehci_reserve(&T.e,&ct)>=0);
	CHK(i9100_ehci_ep_clear_halt(&T.e,ct,h,200000)>=0);
	drain_tok(ct);
	CHK(T.e.x[ct&0xffU].state==I9100_EHCI_X_DONE);
	CHK(T.dev.clear_feat==1);
	CHK(T.e.ep[0].halted==0&&T.e.ep[0].dt==0&&T.e.ep[0].dt_known==1);
	CHK(T.dev.ep[4][0].expect_dt==0); /* device reset too */
	CHK(i9100_ehci_collect(&T.e,ct,&v,0,0,0)==0);
	/* pipe works again */
	CHK(out_submit(h,src,512,0,&t)==0);
	drain_tok(t);
	CHK(T.e.x[t&0xffU].state==I9100_EHCI_X_DONE&&T.dev.ep[4][0].tx_len==512);
	CHK(i9100_ehci_collect(&T.e,t,&v,0,0,0)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* A stalled clear-halt request never clears: halt + toggle stay. */
static void t_clearhalt_fails(void)
{
	uint64_t h,t,ct;struct i9100_ehci_xsw v;
	uint8_t src[512];
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,4,0);
	T.dev.ep[4][0].halt=1;
	CHK(i9100_ehci_ep_open(&T.e,0xd006,1,DEVA,4,0,512,OWNER,&h)==0);
	CHK(out_submit(h,src,512,0,&t)==0);
	drain_tok(t);
	CHK(T.e.x[t&0xffU].state==I9100_EHCI_X_STALL&&T.e.ep[0].halted==1);
	CHK(i9100_ehci_collect(&T.e,t,&v,0,0,0)==0);
	/* CLEAR_FEATURE itself stalls at status (ep0 forced stall) */
	T.m.stall=3; /* halt the control qTDs */
	CHK(i9100_ehci_reserve(&T.e,&ct)>=0);
	CHK(i9100_ehci_ep_clear_halt(&T.e,ct,h,200000)>=0);
	drain_tok(ct);
	CHK(T.e.x[ct&0xffU].state==I9100_EHCI_X_STALL);
	CHK(T.e.ep[0].halted==1); /* NOT reset */
	CHK(i9100_ehci_collect(&T.e,ct,&v,0,0,0)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* Slot sharing: 6 logical directions rotate through 4 slots; each
 * endpoint's toggle is preserved across slot reuse. */
static void t_six_dirs_four_slots(void)
{
	uint64_t h[6],t;struct i9100_ehci_ep_status st;
	uint8_t src[512];unsigned i;
	CHK(setup_all()==0);
	for(i=0;i<3;i++){usbdev_bulk_ep(&T.dev,1+i,0);
		usbdev_bulk_ep(&T.dev,1+i,1);}
	for(i=0;i<6;i++)
		CHK(i9100_ehci_ep_open(&T.e,0xd007,1,DEVA,
			1+i/2,i&1,512,OWNER,&h[i])==0);
	/* interleave: 6 sequential transfers across reused slots */
	for(i=0;i<6;i++){
		uint64_t *hh=&h[i];
		if(i&1){ /* IN: fill device rx */
			uint8_t rx[512];unsigned k;
			for(k=0;k<512;k++)rx[k]=(uint8_t)(i*7+k);
			usbdev_bulk_rx_fill(&T.dev,1+i/2,rx,512);
			CHK(i9100_ehci_reserve(&T.e,&t)==0);
			CHK(i9100_ehci_bulk_on(&T.e,t,*hh,512,0,200000)>=0);
		}else{
			CHK(out_submit(*hh,src,512,0,&t)>=0);
		}
		drain_tok(t);
		{static uint8_t inbuf[1024];
		 CHK(i9100_ehci_collect(&T.e,t,
			&(struct i9100_ehci_xsw){0},
			(i&1)?(void*)inbuf:0,(i&1)?512U:0U,0)==0);}
		CHK(i9100_ehci_ep_status(&T.e,*hh,&st)==0&&st.dt==1);
	}
	for(i=0;i<6;i++)
		CHK(i9100_ehci_ep_close(&T.e,h[i],OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* Invalidation blocks only NEW submits: old receipt still collects,
 * closes and cancels by its real owner. */
static void t_invalidate(void)
{
	uint64_t h,t;
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	CHK(i9100_ehci_ep_open(&T.e,0xd008,7,DEVA,2,0,512,OWNER,&h)==0);
	CHK(i9100_ehci_ep_invalidate(&T.e,0xd008)==0);
	CHK(T.e.ep[0].live==0&&T.e.ep[0].registered==1);
	/* new submit refused */
	CHK(i9100_ehci_reserve(&T.e,&t)>=0);
	CHK(i9100_ehci_bulk_on(&T.e,t,h,512,0,200000)==I9100_EHCI_STATE);
	CHK(i9100_ehci_cancel_on(&T.e,t)==0);
	/* cleanup APIs still legal on the invalidated handle */
	CHK(i9100_ehci_ep_status(&T.e,h,
		&(struct i9100_ehci_ep_status){0})==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* Bad handles: forged, stale, foreign-magic, wrong-incarnation and
 * owner-mismatched closes all refuse and touch nothing. */
static void t_bad_handles(void)
{
	uint64_t h,h2;
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	CHK(i9100_ehci_ep_open(&T.e,0xd009,1,DEVA,2,0,512,OWNER,&h)==0);
	CHK(i9100_ehci_bulk_on(&T.e,1,h,64,0,1000)!=0); /* fake receipt */
	CHK(i9100_ehci_ep_close(&T.e,h+1,OWNER)!=0);   /* stale gen */
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER+1)==I9100_EHCI_OWNER);
	CHK(i9100_ehci_ep_open(&T.e,0xd009,1,DEVA,2,0,512,OWNER,&h2)
		==I9100_EHCI_STATE); /* duplicate */
	CHK(i9100_ehci_ep_open(&T.e,0xd009,1,DEVA,0,0,512,OWNER,&h2)
		==I9100_EHCI_ARGUMENT);
	CHK(i9100_ehci_ep_open(&T.e,0xd009,1,DEVA,2,0,64,OWNER,&h2)
		==I9100_EHCI_ARGUMENT); /* mps must be 512 */
	CHK(i9100_ehci_ep_open(&T.e,0xd009,1,DEVA,2,0,512,0,&h2)
		==I9100_EHCI_ARGUMENT); /* owner required */
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)!=0); /* dead handle */
	CHK(i9100_ehci_close(&T.e)==0);
}
/* Endpoint registrations pin the controller: close refuses while
 * any endpoint lives; a failed endpoint close keeps the pin. */
static void t_ep_pins_controller(void)
{
	uint64_t h,t;
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	CHK(i9100_ehci_ep_open(&T.e,0xd00a,1,DEVA,2,0,512,OWNER,&h)==0);
	CHK(i9100_ehci_close(&T.e)==I9100_EHCI_BUSY); /* consumer pin */
	/* in-flight transfer keeps the endpoint AND controller */
	{
		uint8_t src[512];
		CHK(out_submit(h,src,512,0,&t)==0);
	}
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==I9100_EHCI_BUSY);
	CHK(T.e.ep[0].registered==1); /* retained */
	drain_tok(t);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==I9100_EHCI_BUSY); /* result owed */
	CHK(i9100_ehci_collect(&T.e,t,&(struct i9100_ehci_xsw){0},0,0,0)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* dt mismatch: if the QH overlay is seeded with a WRONG toggle the
 * device answers a real transaction error - not a silent pass. */
static void t_dt_mismatch_xact(void)
{
	uint64_t h,t;uint8_t src[512];
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	T.dev.ep[2][0].expect_dt=1; /* device expects DATA1 */
	CHK(i9100_ehci_ep_open(&T.e,0xd00b,1,DEVA,2,0,512,OWNER,&h)==0);
	CHK(out_submit(h,src,512,0,&t)==0);
	drain_tok(t);
	CHK(T.e.x[t&0xffU].state==I9100_EHCI_X_ERROR);
	CHK(i9100_ehci_collect(&T.e,t,&(struct i9100_ehci_xsw){0},0,0,0)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* capacity: 8 registrations fill the registry; a 9th gets BUSY. */
static void t_ep_capacity(void)
{
	uint64_t h[8],x;unsigned i;
	CHK(setup_all()==0);
	for(i=0;i<8;i++)
		CHK(i9100_ehci_ep_open(&T.e,0xd00c,1,DEVA,1+(i%15),
			i&1,512,OWNER,&h[i])==0);
	CHK(i9100_ehci_ep_open(&T.e,0xd00c,1,DEVA,9,0,512,OWNER,&x)
		==I9100_EHCI_BUSY);
	for(i=0;i<8;i++)
		CHK(i9100_ehci_ep_close(&T.e,h[i],OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* masked params: bad flags, oversized RX request, unstaged OUT,
 * wrong-direction ZLP flag - all refused before any descriptor. */
static void t_masked_params(void)
{
	uint64_t h,t;
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);usbdev_bulk_ep(&T.dev,2,1);
	CHK(i9100_ehci_ep_open(&T.e,0xd00d,1,DEVA,2,0,512,OWNER,&h)==0);
	CHK(i9100_ehci_reserve(&T.e,&t)>=0);
	CHK(i9100_ehci_bulk_on(&T.e,t,h,512,0x80,1000)
		==I9100_EHCI_ARGUMENT); /* bad flag */
	CHK(i9100_ehci_bulk_on(&T.e,t,h,512,0,1000)
		==I9100_EHCI_ARGUMENT); /* OUT without stage */
	CHK(i9100_ehci_cancel_on(&T.e,t)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_ep_open(&T.e,0xd00d,1,DEVA,2,1,512,OWNER,&h)==0);
	CHK(i9100_ehci_reserve(&T.e,&t)>=0);
	CHK(i9100_ehci_bulk_on(&T.e,t,h,0,0,1000)
		==I9100_EHCI_ARGUMENT); /* zero-length IN refused */
	CHK(i9100_ehci_bulk_on(&T.e,t,h,4096,0,1000)
		==I9100_EHCI_ARGUMENT); /* over 3584 */
	CHK(i9100_ehci_bulk_on(&T.e,t,h,300,0,1000)
		==I9100_EHCI_ARGUMENT); /* not MPS multiple */
	CHK(i9100_ehci_bulk_on(&T.e,t,h,512,I9100_EHCI_BULK_ZLP,1000)
		==I9100_EHCI_ARGUMENT); /* ZLP is OUT-only */
	CHK(i9100_ehci_cancel_on(&T.e,t)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* multi-packet wire order: a 513B OUT is packet 512 + packet 1,
 * each with its own toggle; a 3584 chunk is 7 whole packets. */
static void t_wire_packets(void)
{
	uint64_t h,t;uint8_t src[3584];unsigned i;
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	CHK(i9100_ehci_ep_open(&T.e,0xd00e,1,DEVA,2,0,512,OWNER,&h)==0);
	for(i=0;i<sizeof(src);i++)src[i]=(uint8_t)i;
	CHK(out_submit(h,src,3584,0,&t)==0);
	drain_tok(t);
	CHK(T.dev.ep[2][0].packets==7); /* 7 whole 512B packets */
	CHK(T.dev.ep[2][0].tx_len==3584);
	CHK(!memcmp(T.dev.ep[2][0].tx,src,3584));
	CHK(i9100_ehci_collect(&T.e,t,&(struct i9100_ehci_xsw){0},0,0,0)==0);
	/* 513 = full 512 packet + one 1-byte packet, two toggles */
	CHK(out_submit(h,src,513,0,&t)==0);
	drain_tok(t);
	CHK(T.dev.ep[2][0].packets==9);
	CHK(T.dev.ep[2][0].tx_len==3584+513);
	CHK(!memcmp(T.dev.ep[2][0].tx+3584,src,513));
	CHK(i9100_ehci_collect(&T.e,t,&(struct i9100_ehci_xsw){0},0,0,0)==0);
	CHK(T.e.ep[0].dt==1); /* 7+2=9 flips: 0->1 */
	CHK(i9100_ehci_ep_status(&T.e,h,
		&(struct i9100_ehci_ep_status){0})==0);
	CHK(T.e.ep[0].dt==1); /* 9 flips total from DATA0 */
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* lost-write/clock-dead cleanup keeps debt: submit under a dead
 * clock never consumes the reservation silently. */
static void t_dead_clock_debt(void)
{
	uint64_t h,t;
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	CHK(i9100_ehci_ep_open(&T.e,0xd00f,1,DEVA,2,0,512,OWNER,&h)==0);
	T.m.ff=1; /* register file reads all-ones = dead */
	CHK(i9100_ehci_reserve(&T.e,&t)>=0);
	CHK(i9100_ehci_bulk_on(&T.e,t,h,64,0,1000)!=0); /* refused */
	T.m.ff=0;
	/* receipt still the caller's: cancel cleans it up */
	CHK(i9100_ehci_cancel_on(&T.e,t)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* Same physical pipe, one wire order: a second submit while the
 * endpoint's first transfer is still in flight must be BUSY and
 * must keep its reservation - never a second QH seeding the same
 * toggle. */
static void t_same_ep_busy(void)
{
	uint64_t h,t1,t2;struct i9100_ehci_xsw v;
	uint8_t src[512];int rc;
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	CHK(i9100_ehci_ep_open(&T.e,0xd010,1,DEVA,2,0,512,OWNER,&h)==0);
	T.dev.ep[2][0].nak=4; /* keep the first transfer in flight */
	CHK(out_submit(h,src,sizeof(src),0,&t1)==0);
	CHK(i9100_ehci_reserve(&T.e,&t2)>=0);
	memcpy(i9100_ehci_payload(&T.e,t2,0),src,sizeof(src));
	rc=i9100_ehci_bulk_on(&T.e,t2,h,sizeof(src),0,200000);
	CHK(rc==I9100_EHCI_BUSY);
	CHK(T.e.x[t2&0xffU].state==I9100_EHCI_X_RESERVED); /* kept */
	CHK(i9100_ehci_cancel_on(&T.e,t2)==0);
	drain_tok(t1);
	CHK(T.e.x[t1&0xffU].state==I9100_EHCI_X_DONE);
	CHK(i9100_ehci_collect(&T.e,t1,&v,0,0,0)==0);
	/* after the first result is reaped the pipe is free again */
	CHK(out_submit(h,src,sizeof(src),0,&t2)==0);
	drain_tok(t2);
	CHK(i9100_ehci_collect(&T.e,t2,&v,0,0,0)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* A logical close+reopen of the same physical pipe inherits the
 * PROVEN wire toggle: the device stays at DATA1 and the second
 * transfer must present DATA1 or the device answers XACT. */
static void t_reopen_phys_dt(void)
{
	uint64_t h,h2,t;struct i9100_ehci_ep_status st;
	struct i9100_ehci_xsw v;uint8_t src[512];
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	CHK(i9100_ehci_ep_open(&T.e,0xd011,1,DEVA,2,0,512,OWNER,&h)==0);
	CHK(out_submit(h,src,sizeof(src),0,&t)==0);
	drain_tok(t);
	CHK(T.dev.ep[2][0].tx_len==512); /* one packet -> device at DT1 */
	CHK(i9100_ehci_collect(&T.e,t,&v,0,0,0)==0);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_ep_open(&T.e,0xd011,1,DEVA,2,0,512,OWNER,&h2)==0);
	CHK(i9100_ehci_ep_status(&T.e,h2,&st)==0);
	CHK(st.dt==1&&st.dt_known==1); /* physical truth preserved */
	CHK(out_submit(h2,src,sizeof(src),0,&t)==0);
	drain_tok(t);
	CHK(T.e.x[t&0xffU].state==I9100_EHCI_X_DONE);
	CHK(T.dev.ep[2][0].tx_len==1024); /* both packets accepted */
	CHK(i9100_ehci_collect(&T.e,t,&v,0,0,0)==0);
	CHK(i9100_ehci_ep_close(&T.e,h2,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}
/* A reaped bulk slot carries no staged authority: an anonymous
 * control OUT on the freed slot must be refused, never transmit
 * leftover staged bytes. */
static void t_unstaged_ctl_after_bulk(void)
{
	uint64_t h,t;struct i9100_ehci_xsw v;
	uint8_t src[512],setup8[8]={0x40,0x09,0,0,0,0,8,0};
	CHK(setup_all()==0);
	usbdev_bulk_ep(&T.dev,2,0);
	CHK(i9100_ehci_ep_open(&T.e,0xd012,1,DEVA,2,0,512,OWNER,&h)==0);
	CHK(out_submit(h,src,sizeof(src),0,&t)==0);
	drain_tok(t);
	CHK(i9100_ehci_collect(&T.e,t,&v,0,0,0)==0);
	CHK(i9100_ehci_control(&T.e,DEVA,0,64,setup8,0,8,200000)
		==I9100_EHCI_ARGUMENT);
	CHK(i9100_ehci_ep_close(&T.e,h,OWNER)==0);
	CHK(i9100_ehci_close(&T.e)==0);
}

int main(void)
{
	t_out_basic();
	t_in_short();
	t_out_zlp();
	t_out_nak_timeout();
	t_stall_clearhalt();
	t_clearhalt_fails();
	t_six_dirs_four_slots();
	t_invalidate();
	t_bad_handles();
	t_ep_pins_controller();
	t_dt_mismatch_xact();
	t_ep_capacity();
	t_masked_params();
	t_wire_packets();
	t_dead_clock_debt();
	t_same_ep_busy();
	t_reopen_phys_dt();
	t_unstaged_ctl_after_bulk();
	if(fails){printf("FAILED %u\n",fails);return 1;}
	printf("PASS bulk-suite\n");return 0;
}
