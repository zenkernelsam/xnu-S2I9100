/* SPDX-License-Identifier: BSD-2-Clause */
/* Fake-HC/device suite for the bounded SIPC4 transport: REAL
 * enumeration binds the XMM cache, the REAL broker registers the
 * six endpoints, and every wire byte still passes through real
 * QH/qTD descriptor memory and the real SIPC4 codec.  The
 * packet/result model is honest: IN answers come from the canned
 * per-endpoint fifo, OUT lands in the capture buffer, STALL/NAK
 * are device-injected - duplicate-PID/lost-ACK wire behaviours
 * are NOT modelled, no hardware claim. */
#include "i9100_sipc4_transport_facade.h"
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
	struct i9100_usb_device_broker b;
	struct i9100_usb_broker_io bio;
	struct i9100_s4t_link lk;
	struct i9100_sipc4_transport_io tio;
	struct i9100_sipc4_transport t,t2;
} T;
static uint8_t desc_mem[8192] __attribute__((aligned(128)));
static uint8_t data_mem[I9100_EHCI_MAX_XFER][4096] __attribute__((aligned(4096)));
#define DESC_PHYS 0x48000000U
#define DATA_PHYS 0x48010000U
#define OWNER1 ((uintptr_t)0x5a11ceU)
#define OWNER2 ((uintptr_t)0x5a22ceU)
#define CONSUMER ((uintptr_t)0xc011ec7U)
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
	combo_cold(&T.c,&T.m);
	usbdev_io_make(&T.enio,&T.c.ed);
	combo_bio_make(&T.bio,&T.c);
	T.lk.c=&T.c;s4t_io_make(&T.tio,&T.lk);
	if(i9100_usb_enum_init(&T.en,1,&T.e,&T.enio))return -8;
	return i9100_ehci_enable(&T.e);
}
static int setup_broker(void)
{
	unsigned p,d;
	int rc=setup_all();if(rc)return rc;
	T.c.ed.cfg=USBDEV_CFG_XMM;T.c.ed.cfg_len=sizeof(USBDEV_CFG_XMM);
	if(i9100_usb_enumerate(&T.en,1,2000000))return -9;
	if(!T.en.r.configured||!T.en.r.xmm_ok)return -10;
	for(p=0;p<I9100_UDB_NPIPES;p++)for(d=0;d<2;d++)
		usbdev_bulk_ep(&T.c.bd,
			(d?T.en.r.xmm.pipes[p].in_endpoint:
				T.en.r.xmm.pipes[p].out_endpoint)&0x7fU,d);
	return i9100_usb_broker_init(&T.b,1,&T.en,&T.bio);
}
static int setup_transport(void)
{
	int rc=setup_broker();if(rc)return rc;
	return i9100_sipc4_transport_init(&T.t,1,&T.b,42,1,
		CONSUMER,&T.tio);
}
static int teardown(void)
{
	int a=(T.t.self==(uintptr_t)&T.t)?i9100_sipc4_transport_close(&T.t):0;
	int a2=(T.t2.self==(uintptr_t)&T.t2)?i9100_sipc4_transport_close(&T.t2):0;
	int b=(T.b.self==(uintptr_t)&T.b)?i9100_usb_broker_close(&T.b):0;
	int c=i9100_usb_enum_close(&T.en);
	int d=i9100_ehci_close(&T.e);
	int e=i9100_hsic_host_close(&T.host);
	return a?a:(a2?a2:(b?b:(c?c:(d?d:e))));
}
/* Drive the pump and the model engine alternately - each pump
 * work item is counted, each drive tick is 10us of model time. */
static void drive(unsigned n)
{while(n--){i9100_sipc4_transport_pump(&T.t,8);ehci_drive(&T.m,4);}}
/* Settling close: a live receipt is real debt - pump cancels
 * and the same-owner collect reaps it; the close then ends
 * clean.  Bounded like everything else. */
static int tclose(void)
{
	unsigned k;int rc;
	for(k=0;k<400;k++){
		rc=i9100_sipc4_transport_close(&T.t);
		if(rc!=I9100_EHCI_BUSY)return rc;
		drive(1);
	}
	return rc;
}
static int tclose2(void)
{
	unsigned k;int rc;
	for(k=0;k<400;k++){
		rc=i9100_sipc4_transport_close(&T.t2);
		if(rc!=I9100_EHCI_BUSY)return rc;
		i9100_sipc4_transport_pump(&T.t2,8);ehci_drive(&T.m,4);
	}
	return rc;
}
static int tx_done(uint64_t j)
{
	unsigned i;
	for(i=0;i<I9100_S4T_MAX_TX;i++)
		if(T.t.tx[i].id==j)return T.t.tx[i].state==I9100_S4T_TX_DONE;
	return -1;
}
static void pump_job(uint64_t j)
{
	unsigned k;
	for(k=0;k<800&&tx_done(j)<=0;k++)drive(1);
}
static unsigned iep(unsigned p){return T.en.r.xmm.pipes[p].in_endpoint&0x7fU;}
static unsigned oep(unsigned p){return T.en.r.xmm.pipes[p].out_endpoint&0x7fU;}
/* device-side OUT capture for a logical pipe */
static unsigned out_len(unsigned p){return T.c.bd.ep[oep(p)][0].tx_len;}
static unsigned out_pkts(unsigned p){return T.c.bd.ep[oep(p)][0].packets;}
static const uint8_t *out_buf(unsigned p){return T.c.bd.ep[oep(p)][0].tx;}
static void feed_in(unsigned p,const uint8_t *src,unsigned len)
{usbdev_bulk_rx_fill(&T.c.bd,iep(p),src,len);}
static int rx_one(unsigned p,struct i9100_s4t_message *meta,
	uint8_t *dst,unsigned cap,unsigned *n)
{unsigned k;int rc=I9100_EHCI_BUSY;
	for(k=0;k<800&&rc==I9100_EHCI_BUSY;k++){
		drive(1);
		rc=i9100_sipc4_transport_recv(&T.t,CONSUMER,p,meta,
			dst,cap,n);
	}
	return rc;
}
/* Hand-built FMT fragment wire frame: first fragment's payload
 * must start with the le16 reassembly target.  The transport
 * runs aligned=1 - every record carries its 4B padding, like a
 * real aligned encode does. */
static unsigned frag_wire(uint8_t *out,unsigned id,int more,
	const uint8_t *pl,unsigned len)
{
	unsigned w=(len+5U+3U)&~3U;
	memset(out,0,w);
	out[0]=0x7f;out[1]=(uint8_t)(len+3U);out[2]=(uint8_t)((len+3U)>>8);
	out[3]=(uint8_t)(id|(more?0x80:0));memcpy(out+4,pl,len);
	out[4+len]=0x7e;return w;
}

static void t_disabled(void)
{
	uint64_t j;uint8_t b[8]={1};
	CHK(setup_broker()==0);
	/* disabled attach: no broker contact at all - closing the
	 * unpinned broker right after proves nothing was taken. */
	CHK(i9100_sipc4_transport_init(&T.t,0,&T.b,42,1,
		CONSUMER,&T.tio)==0);
	CHK(i9100_usb_broker_close(&T.b)==0);
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,b,8,&j)==
		I9100_ENUM_STATE);
	CHK(tclose()==0);
	CHK(i9100_usb_enum_close(&T.en)==0);
	CHK(i9100_ehci_close(&T.e)==0&&i9100_hsic_host_close(&T.host)==0);
}
static void t_init_gates(void)
{
	CHK(setup_broker()==0);
	CHK(i9100_sipc4_transport_init(&T.t,1,&T.b,39,1,
		CONSUMER,&T.tio)==I9100_ENUM_ARGUMENT);
	CHK(i9100_sipc4_transport_init(&T.t,1,&T.b,42,2,
		CONSUMER,&T.tio)==I9100_ENUM_ARGUMENT);
	/* a broker whose EN binding is already dead refuses the
	 * enabled attach - pin never lands */
	CHK(i9100_usb_broker_invalidate(&T.b)==0);
	CHK(i9100_sipc4_transport_init(&T.t,1,&T.b,42,1,
		CONSUMER,&T.tio)==I9100_ENUM_STATE);
	CHK(!T.t.child_pin&&!T.t.initialized);
	CHK(i9100_sipc4_transport_close(&T.t)==0); /* clean release */
	CHK(teardown()==0);
	/* uninitialized/foreign broker object: child hold refuses */
	CHK(setup_all()==0);
	CHK(i9100_sipc4_transport_init(&T.t,1,&T.b,42,1,
		CONSUMER,&T.tio)!=0);
	CHK(!T.t.initialized);
	CHK(teardown()==0);
}
static void t_rfs_out_refused(void)
{
	uint64_t j;uint8_t pl[16]={9,9,9};
	CHK(setup_transport()==0);
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,2,1,0,pl,16,&j)
		==I9100_ENUM_STATE&&j==0);
	CHK(out_len(2)==0);  /* RFS pipe: never a wire attempt */
	CHK(tclose()==0);
	CHK(teardown()==0);
}
static void t_fmt_tx_small(void)
{
	uint64_t j;uint8_t pl[100],want[4100];unsigned u,k;
	struct i9100_s4t_tx_result r;
	CHK(setup_transport()==0);
	for(k=0;k<100;k++)pl[k]=(uint8_t)k;
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,7,0x21,pl,
		100,&j)==0&&j);
	CHK(i9100_sipc4_encode(I9100_SIPC_FMT,7,0x21,pl,100,1,
		want,sizeof(want),&u)==0);
	pump_job(j);
	CHK(tx_done(j)==1);
	/* the wire carries the REAL encode image - used bytes with
	 * padding - byte-for-byte, nothing re-encoded */
	CHK(out_len(0)==u&&!memcmp(out_buf(0),want,u));
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==0);
	CHK(r.completed==u&&r.error==0&&r.epoch==T.b.dev_gen);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
static void t_wire_zlp(void)
{
	uint64_t j;uint8_t pl[505];
	CHK(setup_transport()==0);
	memset(pl,0x33,sizeof(pl));
	/* FMT payload 505 + aligned1 -> used 512 -> the final
	 * segment's URB_ZERO_PACKET appends exactly one ZLP. */
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,7,0x21,pl,
		505,&j)==0);
	pump_job(j);
	CHK(tx_done(j)==1);
	CHK(out_len(0)==512&&out_pkts(0)==2); /* data+ZLP */
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,
		&(struct i9100_s4t_tx_result){0})==0);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
static void t_wire_multi_segment(void)
{
	uint64_t j;uint8_t pl[4088];unsigned k;
	struct i9100_s4t_tx_result r;
	CHK(setup_transport()==0);
	for(k=0;k<sizeof(pl);k++)pl[k]=(uint8_t)(k*7U);
	/* RAW len 4088 -> wire 4096: 3584 non-final (7 packets, no
	 * ZLP) + final 512 + one ZLP = 9 packets on the wire. */
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,1,9,0x10,pl,
		sizeof(pl),&j)==0);
	pump_job(j);
	CHK(tx_done(j)==1);
	CHK(out_len(1)==4096&&out_pkts(1)==9);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==0&&
		r.completed==4096&&r.error==0);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
static void t_wire_max(void)
{
	uint64_t j;uint8_t pl[4100];struct i9100_s4t_tx_result r;
	CHK(setup_transport()==0);
	memset(pl,0x5c,sizeof(pl));
	/* FMT payload 4093 aligned0 -> wire 4098 (legal); RAW 4090
	 * -> 4098, FMT 4093 aligned1 -> 4100: none may be refused. */
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,7,0x21,pl,
		4093,&j)==0);
	pump_job(j);CHK(tx_done(j)==1);
	CHK(out_len(0)==4100);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==0);
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,7,0x21,pl,
		4094,&j)==I9100_SIPC_OVERFLOW);
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,7,0x21,pl,
		4093,&j)==0);
	pump_job(j);CHK(tx_done(j)==1);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==0);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
static void t_tx_queue_full(void)
{
	uint64_t j[6];uint8_t pl[8]={1};unsigned k;
	CHK(setup_transport()==0);
	for(k=0;k<I9100_S4T_MAX_TX;k++)
		CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,
			8,&j[k])==0);
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,8,&j[5])
		==I9100_EHCI_BUSY); /* host software BUSY, no publish */
	for(k=0;k<I9100_S4T_MAX_TX;k++){
		pump_job(j[k]);CHK(tx_done(j[k])==1);
		CHK(i9100_sipc4_transport_tx_collect(&T.t,j[k],OWNER1,
			0?0:&(struct i9100_s4t_tx_result){0})==0);}
	CHK(tclose()==0);
	CHK(teardown()==0);
}
static void t_tx_owner_gates(void)
{
	uint64_t j;uint8_t pl[8]={1};
	struct i9100_s4t_tx_result r;
	CHK(setup_transport()==0);
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,8,&j)==0);
	/* zero/foreign/stale: refused, nothing consumed */
	CHK(i9100_sipc4_transport_tx_collect(&T.t,0,OWNER1,&r)==
		I9100_EHCI_OWNER);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER2,&r)==
		I9100_EHCI_OWNER);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,0xdeadbeef,OWNER1,
		&r)==I9100_EHCI_OWNER);
	CHK(i9100_sipc4_transport_tx_cancel(&T.t,j,OWNER2)==
		I9100_EHCI_OWNER);
	CHK(tx_done(j)==0);            /* nothing consumed */
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==
		I9100_EHCI_BUSY);        /* live job: still running */
	pump_job(j);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==0);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==
		I9100_EHCI_OWNER);       /* collected: stale now */
	CHK(tclose()==0);
	CHK(teardown()==0);
}
static void t_tx_cancel(void)
{
	uint64_t j;uint8_t pl[8]={1};
	CHK(setup_transport()==0);
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,8,&j)==0);
	CHK(i9100_sipc4_transport_tx_cancel(&T.t,j,OWNER1)==0);
	CHK(tx_done(j)<=0);            /* slot freed, never queued */
	CHK(out_len(0)==0);            /* nothing ever published */
	CHK(tclose()==0);
	CHK(teardown()==0);
}
static void t_tx_stall(void)
{
	uint64_t j;uint8_t pl[64]={2};
	struct i9100_s4t_tx_result r;
	CHK(setup_transport()==0);
	T.c.bd.ep[oep(0)][0].halt=1;   /* device stalls the OUT pipe */
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,64,&j)==0);
	pump_job(j);
	CHK(tx_done(j)==1);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==0);
	CHK(r.error==I9100_EHCI_STALL&&r.completed==0);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
static void t_rx_fmt_basic(void)
{
	uint8_t pl[200],wire[4100],got[1024];unsigned u,k,n=0;
	struct i9100_s4t_message meta;
	CHK(setup_transport()==0);
	for(k=0;k<200;k++)pl[k]=(uint8_t)(255-k);
	CHK(i9100_sipc4_encode(I9100_SIPC_FMT,5,0x33,pl,200,1,
		wire,sizeof(wire),&u)==0);
	feed_in(0,wire,u);
	CHK(rx_one(0,&meta,got,sizeof(got),&n)==0);
	CHK(n==200&&!memcmp(got,pl,200));
	CHK(meta.channel==0&&meta.control==0x33&&meta.format==1&&
		meta.epoch==T.b.dev_gen&&meta.src==T.t.cred);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* A single wire frame SPLIT across two separate IN transfers is
 * reassembled byte-for-byte by the real parser. */
static void t_rx_split(void)
{
	uint8_t pl[700],wire[4100],got[1024];unsigned u,k,n=0;
	struct i9100_s4t_message meta;
	CHK(setup_transport()==0);
	for(k=0;k<700;k++)pl[k]=(uint8_t)(k^0x5a);
	CHK(i9100_sipc4_encode(I9100_SIPC_FMT,3,0x44,pl,700,1,
		wire,sizeof(wire),&u)==0&&u>512);
	feed_in(0,wire,512);           /* first chunk only */
	drive(40);
	feed_in(0,wire+512,u-512);     /* remainder */
	CHK(rx_one(0,&meta,got,sizeof(got),&n)==0);
	CHK(n==700&&!memcmp(got,pl,700));
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* Two complete frames inside ONE IN transfer become two queued
 * messages in order. */
static void t_rx_merged(void)
{
	uint8_t a[60],b[80],wire[4100],got[256];unsigned u1,u2,n=0;
	struct i9100_s4t_message m1,m2;
	CHK(setup_transport()==0);
	memset(a,0x11,sizeof(a));memset(b,0x22,sizeof(b));
	CHK(i9100_sipc4_encode(I9100_SIPC_FMT,1,0x10,a,60,1,wire,
		sizeof(wire),&u1)==0);
	CHK(i9100_sipc4_encode(I9100_SIPC_FMT,2,0x20,b,80,1,
		wire+u1,sizeof(wire)-u1,&u2)==0);
	feed_in(0,wire,u1+u2);
	CHK(rx_one(0,&m1,got,sizeof(got),&n)==0&&n==60&&
		m1.control==0x10&&!memcmp(got,a,60));
	CHK(rx_one(0,&m2,got,sizeof(got),&n)==0&&n==80&&
		m2.control==0x20&&!memcmp(got,b,80));
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* RAW and RFS pipes deliver on their own channels: RFS carries
 * command+channel attribution. */
static void t_rx_raw_rfs(void)
{
	uint8_t pl[300],wire[4100],got[512];unsigned u,n=0;
	struct i9100_s4t_message meta;
	CHK(setup_transport()==0);
	memset(pl,0x77,sizeof(pl));
	CHK(i9100_sipc4_encode(I9100_SIPC_RAW,9,0x55,pl,300,1,
		wire,sizeof(wire),&u)==0);
	feed_in(1,wire,u);
	CHK(rx_one(1,&meta,got,sizeof(got),&n)==0);
	CHK(n==300&&meta.format==2&&meta.channel==9&&
		meta.control==0x55&&!memcmp(got,pl,300));
	CHK(i9100_sipc4_encode(I9100_SIPC_RFS,4,0xa0,pl,300,1,
		wire,sizeof(wire),&u)==0);
	feed_in(2,wire,u);
	CHK(rx_one(2,&meta,got,sizeof(got),&n)==0);
	CHK(n==300&&meta.format==3&&meta.command==0xa0&&
		meta.channel==4&&!memcmp(got,pl,300));
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* 16KiB FMT reassembly across many IN transfers: the existing
 * single-fragment-ID path holds, bytes reassembled exactly. */
static void t_rx_fragment_16k(void)
{
	static uint8_t body[16384],frag[4200],wire[20480],got[16500];
	uint8_t head[2];unsigned t0=16384,off=0,wlen=0,n=0,pos,fl;
	struct i9100_s4t_message meta;
	CHK(setup_transport()==0);
	for(off=0;off<t0;off++)body[off]=(uint8_t)(off*31U);
	head[0]=(uint8_t)t0;head[1]=(uint8_t)(t0>>8);
	/* fragment 1: target le16 + first body chunk (payload>=7) */
	memcpy(frag,head,2);memcpy(frag+2,body,3000);
	wlen+=frag_wire(wire+wlen,3,1,frag,3002);
	/* fragments 2..N: same id, more bit until the last - the
	 * summed payload must reach the le16 target exactly. */
	for(off=3000;off<t0-2U;){
		unsigned c=t0-2U-off>3000?3000:t0-2U-off;
		wlen+=frag_wire(wire+wlen,3,off+c<t0-2U,body+off,c);
		off+=c;
	}
	CHK(wlen<sizeof(wire));
	/* feed the whole wire image in device-sized chunks across
	 * successive armed INs */
	for(pos=0;pos<wlen;){
		unsigned c=wlen-pos>3584?3584:wlen-pos;
		feed_in(0,wire+pos,c);pos+=c;
		/* the fifo model is overwrite-on-fill: wait for the
		 * armed IN to drain it (tok clears on collect+feed)
		 * before queueing the next chunk - bounded wait. */
		for(fl=0;fl<300&&(T.t.rx[0].tok||
			T.c.bd.ep[iep(0)][1].rx_len!=
			T.c.bd.ep[iep(0)][1].rx_off);fl++)drive(1);
	}
	CHK(rx_one(0,&meta,got,sizeof(got),&n)==0);
	{static uint8_t expect[16384];
	 expect[0]=(uint8_t)t0;expect[1]=(uint8_t)(t0>>8);
	 memcpy(expect+2,body,t0-2U);
	 CHK(n==t0&&!memcmp(got,expect,t0));}
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* Interleaved fragment IDs: the real parser fault is latched,
 * no corrupted message is ever delivered. */
static void t_rx_fragment_bad_id(void)
{
	uint8_t wire[4100],got[512],pl[20]={1,2,3};unsigned pos=0,n=0;
	struct i9100_s4t_message meta;
	CHK(setup_transport()==0);
	pos+=frag_wire(wire,3,1,pl,20);
	pos+=frag_wire(wire+pos,4,1,pl,20); /* different id: reject */
	feed_in(0,wire,pos);
	drive(40);
	CHK(T.t.rx[0].fault&&T.t.rx[0].error==I9100_SIPC_FRAGMENT);
	CHK(i9100_sipc4_transport_recv(&T.t,CONSUMER,0,&meta,got,
		sizeof(got),&n)==I9100_EHCI_BUSY);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* Queue-full backpressure: un-consumed bytes are retained
 * byte-exact and delivered after a slot frees - order kept. */
static void t_rx_backpressure(void)
{
	uint8_t pl[50],wire[4100],got[128];unsigned u,n=0,k;
	struct i9100_s4t_message meta;
	CHK(setup_transport()==0);
	/* fill the queue WITHOUT recv: four frames arrive while the
	 * consumer never drains - every one queues in order */
	for(k=0;k<I9100_S4T_MAX_RXMSG;k++){
		memset(pl,(int)k+1,50);
		CHK(i9100_sipc4_encode(I9100_SIPC_FMT,k+1,0x40,pl,50,1,
			wire,sizeof(wire),&u)==0);
		feed_in(0,wire,u);drive(25);
	}
	CHK(T.t.rxq_len==I9100_S4T_MAX_RXMSG);
	/* one more frame's bytes on the wire: nothing is swallowed
	 * - the queue stays full and the remainder is retained or
	 * simply never armed into an undrainable queue */
	memset(pl,0x7b,50);
	CHK(i9100_sipc4_encode(I9100_SIPC_FMT,9,0x40,pl,50,1,
		wire,sizeof(wire),&u)==0);
	feed_in(0,wire,u);
	drive(40);
	CHK(T.t.rxq_len==I9100_S4T_MAX_RXMSG);
	/* drain in order; the retained tail completes byte-exact */
	for(k=0;k<I9100_S4T_MAX_RXMSG;k++)
		CHK(i9100_sipc4_transport_recv(&T.t,CONSUMER,0,&meta,
			got,sizeof(got),&n)==0&&n==50);
	for(k=0;k<60&&T.t.rxq_len==0;k++)drive(1);
	CHK(i9100_sipc4_transport_recv(&T.t,CONSUMER,0,&meta,got,
		sizeof(got),&n)==0&&n==50&&meta.control==0x40&&
		got[0]==0x7b);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
static void t_rx_smallcap_foreign(void)
{
	uint8_t pl[60],wire[4100],got[64];unsigned u,n=0;
	struct i9100_s4t_message meta;
	CHK(setup_transport()==0);
	memset(pl,0x66,60);
	CHK(i9100_sipc4_encode(I9100_SIPC_FMT,2,0x22,pl,60,1,
		wire,sizeof(wire),&u)==0);
	feed_in(0,wire,u);
	drive(40);
	/* foreign principal: refused, message intact */
	CHK(i9100_sipc4_transport_recv(&T.t,OWNER2,0,&meta,got,
		sizeof(got),&n)==I9100_EHCI_OWNER);
	/* small cap: refused, message intact */
	CHK(i9100_sipc4_transport_recv(&T.t,CONSUMER,0,&meta,got,59,
		&n)==I9100_SIPC_OVERFLOW&&n==0);
	CHK(T.t.rxq_len==1);
	/* correct consumer + real cap: delivered */
	CHK(i9100_sipc4_transport_recv(&T.t,CONSUMER,0,&meta,got,
		sizeof(got),&n)==0&&n==60);
	/* empty: BUSY */
	CHK(i9100_sipc4_transport_recv(&T.t,CONSUMER,0,&meta,got,
		sizeof(got),&n)==I9100_EHCI_BUSY);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* A 0-byte/ZLP IN poll feeds nothing and never spins forever:
 * the arm is a separate counted work item. */
static void t_rx_zlp_bounded(void)
{
	unsigned done=0,k;
	CHK(setup_transport()==0);
	/* device has nothing: armed IN completes 0B repeatedly -
	 * every pump call still terminates inside its budget. */
	for(k=0;k<30;k++)done+=(unsigned)i9100_sipc4_transport_pump(
		&T.t,8);
	(void)done;
	CHK(T.t.rxq_len==0);
	/* armed receipts are real close debt: BUSY keeps them */
	CHK(i9100_sipc4_transport_close(&T.t)==I9100_EHCI_BUSY);
	for(k=0;k<40;k++)drive(1);   /* same-owner cancel+reap */
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* A halted IN pipe records the real fault and never re-arms -
 * no implicit CLEAR_FEATURE. */
static void t_rx_stall(void)
{
	unsigned k;
	CHK(setup_transport()==0);
	T.c.bd.ep[iep(0)][1].halt=1;
	drive(30);
	CHK(T.t.rx[0].fault&&T.t.rx[0].error==I9100_EHCI_STALL);
	CHK(!T.t.rx[0].tok);
	T.c.bd.ep[iep(0)][1].halt=0;  /* device recovers */
	for(k=0;k<20;k++)drive(1);
	CHK(!T.t.rx[0].tok);          /* still not armed: no CLR */
	for(k=0;k<60;k++)drive(1);   /* drain pipes 1/2 arms */
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* Direct broker close while a transport lives: BUSY before the
 * closing gate - the broker stays fully usable. */
static void t_broker_pin(void)
{
	uint64_t j;uint8_t pl[32]={5};
	struct i9100_s4t_tx_result r;
	CHK(setup_transport()==0);
	CHK(T.b.children==1);
	CHK(i9100_usb_broker_close(&T.b)==I9100_EHCI_BUSY);
	CHK(!T.b.closing&&T.b.valid&&T.b.bound==6);
	/* the pinned broker still does real work */
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,32,&j)==0);
	pump_job(j);CHK(tx_done(j)==1);
	CHK(out_len(0)>0);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==0);
	CHK(i9100_usb_broker_close(&T.b)==I9100_EHCI_BUSY);
	CHK(tclose()==0);
	CHK(T.b.children==0);
	CHK(i9100_usb_broker_close(&T.b)==0);
	CHK(i9100_usb_enum_close(&T.en)==0);
	CHK(i9100_ehci_close(&T.e)==0&&i9100_hsic_host_close(&T.host)==0);
}
/* invalidate: new submits and parser delivery stop, armed
 * receipts settle under the OLD generation, queued messages
 * keep provenance; a same-owner close can then finish. */
static void t_invalidate(void)
{
	uint64_t j;uint8_t pl[80],wire[4100],got[256];unsigned u,n=0;
	struct i9100_s4t_message meta;struct i9100_s4t_tx_result r;
	unsigned k;
	CHK(setup_transport()==0);
	memset(pl,0x51,80);
	CHK(i9100_sipc4_encode(I9100_SIPC_FMT,4,0x31,pl,80,1,
		wire,sizeof(wire),&u)==0);
	feed_in(0,wire,u);
	drive(30);          /* one parsed message sits queued */
	CHK(T.t.rxq_len==1);
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,80,&j)==0);
	CHK(i9100_sipc4_transport_invalidate(&T.t)==0);
	{uint64_t j2;
	 CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,80,&j2)
		==I9100_ENUM_STATE&&j2==0);}
	/* the never-published job terminated STATE for its owner */
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==0&&
		r.error==I9100_ENUM_STATE);
	/* armed receipts settle via pump cancel+reap; old queued
	 * message stays collectable with old attribution */
	for(k=0;k<40;k++)drive(1);
	CHK(i9100_sipc4_transport_recv(&T.t,CONSUMER,0,&meta,got,
		sizeof(got),&n)==0&&n==80&&meta.epoch==T.b.dev_gen);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* A close with real debt is BUSY and keeps everything for the
 * same owner to settle through pump. */
static void t_close_busy(void)
{
	uint64_t j;uint8_t pl[48]={8};unsigned k;
	struct i9100_s4t_tx_result r;
	CHK(setup_transport()==0);
	drive(8);   /* let RX arms go live: real close debt */
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,48,&j)==0);
	CHK(i9100_sipc4_transport_close(&T.t)==I9100_EHCI_BUSY);
	CHK(T.t.closing);
	/* a queued-never-published job terminates for its owner at
	 * the close gate (the closing gate stops new publishes) and
	 * stays collectable with honest error+attribution; the armed
	 * receipts settle through pump cancel+reap */
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,&r)==0&&
		r.error==I9100_ENUM_STATE&&r.owner==OWNER1&&r.pipe==0&&
		!r.completed);
	CHK(tx_done(j)<=0);
	for(k=0;k<200;k++)drive(1);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* Pump bounds: a call never exceeds its budget and the four HC
 * receipt slots are never oversubscribed (<=3 RX + <=1 TX). */
static void t_pump_bounded(void)
{
	uint64_t j;uint8_t pl[64]={3};unsigned i,k,live;
	CHK(setup_transport()==0);
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,64,&j)==0);
	for(i=0;i<64;i++){
		int w=i9100_sipc4_transport_pump(&T.t,3);
		CHK(w>=0&&w<=3);
		ehci_drive(&T.m,4);
		live=T.t.tx_live;
		for(k=0;k<3U;k++)live+=T.t.rx[k].tok?1:0;
		CHK(live<=4);
	}
	for(i=0;i<200&&tx_done(j)<=0;i++)drive(1);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,
		&(struct i9100_s4t_tx_result){0})==0);
	for(i=0;i<120;i++)drive(1);
	CHK(tclose()==0);
	CHK(teardown()==0);
}
/* After a fully clean transport close the broker keeps working:
 * a second transport attaches, runs a real round-trip and the
 * old one's debts never leak into it. */
static void t_second_transport(void)
{
	uint64_t j;uint8_t pl[40]={0x42},got[64],wire[4100];
	unsigned u,n=0;struct i9100_s4t_message meta;
	struct i9100_s4t_tx_result r;
	CHK(setup_transport()==0);
	CHK(tclose()==0);
	CHK(i9100_sipc4_transport_init(&T.t2,1,&T.b,41,0,
		CONSUMER,&T.tio)==0);
	CHK(T.b.children==1);
	CHK(i9100_sipc4_transport_send(&T.t2,OWNER2,1,2,0x11,pl,
		40,&j)==0);
	for(u=0;u<800&&tx_done(j)<=0;u++)
		{i9100_sipc4_transport_pump(&T.t2,8);ehci_drive(&T.m,4);}
	CHK(i9100_sipc4_transport_tx_collect(&T.t2,j,OWNER2,&r)==0&&
		r.completed>0&&r.error==0);
	CHK(i9100_sipc4_encode(I9100_SIPC_RAW,6,0x66,pl,40,0,
		wire,sizeof(wire),&u)==0);
	feed_in(1,wire,u);
	for(u=0;u<800;u++){
		i9100_sipc4_transport_pump(&T.t2,8);ehci_drive(&T.m,4);
		if(i9100_sipc4_transport_recv(&T.t2,CONSUMER,1,&meta,
			got,sizeof(got),&n)==0)break;
	}
	CHK(n==40&&!memcmp(got,pl,40)&&meta.epoch==T.b.dev_gen);
	CHK(tclose2()==0);
	CHK(teardown()==0);
}
/* Transport io lock refusal: every entry reports BUSY and no
 * state is lost - a released lock resumes normally. */
static void t_lock_refusal(void)
{
	uint64_t j;uint8_t pl[16]={1},got[16];unsigned n=0;
	struct i9100_s4t_message meta;
	CHK(setup_transport()==0);
	T.lk.block=1;                 /* jam: lock() always fails */
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,16,&j)
		==I9100_EHCI_BUSY);
	CHK(i9100_sipc4_transport_pump(&T.t,4)==I9100_EHCI_BUSY);
	CHK(i9100_sipc4_transport_recv(&T.t,CONSUMER,0,&meta,got,
		sizeof(got),&n)==I9100_EHCI_BUSY);
	CHK(i9100_sipc4_transport_close(&T.t)==I9100_EHCI_BUSY);
	T.lk.block=0;                 /* release */
	CHK(i9100_sipc4_transport_send(&T.t,OWNER1,0,1,0,pl,16,&j)==0);
	pump_job(j);
	CHK(i9100_sipc4_transport_tx_collect(&T.t,j,OWNER1,
		&(struct i9100_s4t_tx_result){0})==0);
	CHK(tclose()==0);
	CHK(teardown()==0);
}

int main(void)
{
	void (*f[])(void)={t_disabled,t_init_gates,t_rfs_out_refused,
		t_fmt_tx_small,t_wire_zlp,t_wire_multi_segment,
		t_wire_max,t_tx_queue_full,t_tx_owner_gates,
		t_tx_cancel,t_tx_stall,t_rx_fmt_basic,t_rx_split,
		t_rx_merged,t_rx_raw_rfs,t_rx_fragment_16k,
		t_rx_fragment_bad_id,t_rx_backpressure,
		t_rx_smallcap_foreign,t_rx_zlp_bounded,t_rx_stall,
		t_broker_pin,t_invalidate,t_close_busy,t_pump_bounded,
		t_second_transport,t_lock_refusal};
	unsigned i;for(i=0;i<sizeof(f)/sizeof(*f);i++)f[i]();
	if(fails){printf("FAILS %u\n",fails);return 1;}
	printf("PASS %zu\n",sizeof(f)/sizeof(*f));return 0;
}
