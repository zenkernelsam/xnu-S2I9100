/* SPDX-License-Identifier: BSD-2-Clause */
/* No-action CP session observer over the real EN core: the fake HC
 * engine + USB device model serve a REAL enumeration (every result
 * byte crossed real qTD DMA); the observer itself only serializes
 * owner-supplied copies and the EN io.lock snapshot - spy IO proves
 * zero parent/hardware actions. */
#include "i9100_cp_session.h"
#include "i9100_usb_enumeration_facade.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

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
static int setup_enum_xmm(void)
{
	int e=setup_all();if(e)return e;
	T.dev.cfg=USBDEV_CFG_XMM;T.dev.cfg_len=sizeof(USBDEV_CFG_XMM);
	if(i9100_usb_enum_init(&T.en,1,&T.e,&T.enio))return -9;
	return i9100_usb_enumerate(&T.en,1,2000000);
}
static int setup_enum_boot(void)
{
	int e=setup_all();if(e)return e;
	T.dev.dev=USBDEV_DEV_BOOT;T.dev.dev_len=sizeof(USBDEV_DEV_BOOT);
	T.dev.cfg=USBDEV_CFG_BOOT;T.dev.cfg_len=sizeof(USBDEV_CFG_BOOT);
	if(i9100_usb_enum_init(&T.en,1,&T.e,&T.enio))return -9;
	return i9100_usb_enumerate(&T.en,1,2000000);
}
/* ---- R076 CMD-dimension fixtures ---------------------------------
 * the real U1 four-pipe shape per the R075 contract: interfaces
 * 6(ACM comm 2/2/1, union->7, one notification interrupt-IN) +
 * 7(0x0a data, bulk IN+OUT, mps 512).  wTotalLength=205,
 * bNumInterfaces=8, endpoint addresses globally unique vs the
 * three-pipe set (intr 0x89, bulk 0x86/0x06). */
static const uint8_t USBDEV_CFG_XMM8[]={
	9,2, 205,0, 8,1,0, 0x80,0xfa,          /* config, 8 intf */
	9,4, 0,0, 1, 2,2,1, 0,                 /* ctl0 comm */
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 0,1,                      /* UNION master0 slave1 */
	7,5, 0x83,3, 16,0, 10,                 /* intr ep3in */
	9,4, 1,0, 2, 0x0a,0,0, 0,              /* data1 */
	7,5, 0x81,2, 0,2, 0,                   /* bulk ep1in 512 */
	7,5, 0x01,2, 0,2, 0,                   /* bulk ep1out 512 */
	9,4, 2,0, 1, 2,2,1, 0,                 /* ctl2 comm */
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 2,3,                      /* UNION master2 slave3 */
	7,5, 0x85,3, 16,0, 10,                 /* intr ep5in */
	9,4, 3,0, 2, 0x0a,0,0, 0,              /* data3 */
	7,5, 0x82,2, 0,2, 0,                   /* bulk ep2in */
	7,5, 0x02,2, 0,2, 0,                   /* bulk ep2out */
	9,4, 4,0, 1, 2,2,1, 0,                 /* ctl4 comm */
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 4,5,                      /* UNION master4 slave5 */
	7,5, 0x87,3, 16,0, 10,                 /* intr ep7in */
	9,4, 5,0, 2, 0x0a,0,0, 0,              /* data5 */
	7,5, 0x84,2, 0,2, 0,                   /* bulk ep4in */
	7,5, 0x04,2, 0,2, 0,                   /* bulk ep4out */
	9,4, 6,0, 1, 2,2,1, 0,                 /* ctl6 comm, notify */
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 6,7,                      /* UNION master6 slave7 */
	7,5, 0x89,3, 16,0, 10,                 /* intr ep9in notify */
	9,4, 7,0, 2, 0x0a,0,0, 0,              /* data7, 2 ep */
	7,5, 0x86,2, 0,2, 0,                   /* bulk ep6in 512 */
	7,5, 0x06,2, 0,2, 0};                  /* bulk ep6out 512 */
/* union6 names the WRONG slave (5, a valid data interface of pair2)
 * - still configures (slave exists), but the CMD pair is illegal. */
static const uint8_t USBDEV_CFG_XMM8_UNIONBAD[]={
	9,2, 205,0, 8,1,0, 0x80,0xfa,
	9,4, 0,0, 1, 2,2,1, 0,
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 0,1,
	7,5, 0x83,3, 16,0, 10,
	9,4, 1,0, 2, 0x0a,0,0, 0,
	7,5, 0x81,2, 0,2, 0,
	7,5, 0x01,2, 0,2, 0,
	9,4, 2,0, 1, 2,2,1, 0,
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 2,3,
	7,5, 0x85,3, 16,0, 10,
	9,4, 3,0, 2, 0x0a,0,0, 0,
	7,5, 0x82,2, 0,2, 0,
	7,5, 0x02,2, 0,2, 0,
	9,4, 4,0, 1, 2,2,1, 0,
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 4,5,
	7,5, 0x87,3, 16,0, 10,
	9,4, 5,0, 2, 0x0a,0,0, 0,
	7,5, 0x84,2, 0,2, 0,
	7,5, 0x04,2, 0,2, 0,
	9,4, 6,0, 1, 2,2,1, 0,
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 6,5,                      /* WRONG slave 5 */
	7,5, 0x89,3, 16,0, 10,
	9,4, 7,0, 2, 0x0a,0,0, 0,
	7,5, 0x86,2, 0,2, 0,
	7,5, 0x06,2, 0,2, 0};
/* pair3 data side only: interface 7 (0x0a, bulk IN+OUT) is declared
 * while interface 6 and its union are absent entirely - configures
 * (a data interface needs no union master), one-sided pair. */
static const uint8_t USBDEV_CFG_XMM7_SINGLE[]={
	9,2, 179,0, 7,1,0, 0x80,0xfa,          /* config, 7 intf */
	9,4, 0,0, 1, 2,2,1, 0,
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 0,1,
	7,5, 0x83,3, 16,0, 10,
	9,4, 1,0, 2, 0x0a,0,0, 0,
	7,5, 0x81,2, 0,2, 0,
	7,5, 0x01,2, 0,2, 0,
	9,4, 2,0, 1, 2,2,1, 0,
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 2,3,
	7,5, 0x85,3, 16,0, 10,
	9,4, 3,0, 2, 0x0a,0,0, 0,
	7,5, 0x82,2, 0,2, 0,
	7,5, 0x02,2, 0,2, 0,
	9,4, 4,0, 1, 2,2,1, 0,
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 4,5,
	7,5, 0x87,3, 16,0, 10,
	9,4, 5,0, 2, 0x0a,0,0, 0,
	7,5, 0x84,2, 0,2, 0,
	7,5, 0x04,2, 0,2, 0,
	9,4, 7,0, 2, 0x0a,0,0, 0,              /* data7 only, no ctl6 */
	7,5, 0x86,2, 0,2, 0,
	7,5, 0x06,2, 0,2, 0};
/* intf6 legal ACM but protocol 0 instead of AT proto1 - the CMD
 * declaration is class-shaped but not the XMM contract profile. */
static const uint8_t USBDEV_CFG_XMM8_PROTO0[]={
	9,2, 205,0, 8,1,0, 0x80,0xfa,
	9,4, 0,0, 1, 2,2,1, 0,
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 0,1,
	7,5, 0x83,3, 16,0, 10,
	9,4, 1,0, 2, 0x0a,0,0, 0,
	7,5, 0x81,2, 0,2, 0,
	7,5, 0x01,2, 0,2, 0,
	9,4, 2,0, 1, 2,2,1, 0,
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 2,3,
	7,5, 0x85,3, 16,0, 10,
	9,4, 3,0, 2, 0x0a,0,0, 0,
	7,5, 0x82,2, 0,2, 0,
	7,5, 0x02,2, 0,2, 0,
	9,4, 4,0, 1, 2,2,1, 0,
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 4,5,
	7,5, 0x87,3, 16,0, 10,
	9,4, 5,0, 2, 0x0a,0,0, 0,
	7,5, 0x84,2, 0,2, 0,
	7,5, 0x04,2, 0,2, 0,
	9,4, 6,0, 1, 2,2,0, 0,                 /* ctl6 proto0 */
	5,0x24,0x00,0x20,0x01,
	5,0x24,0x06, 6,7,
	7,5, 0x89,3, 16,0, 10,
	9,4, 7,0, 2, 0x0a,0,0, 0,
	7,5, 0x86,2, 0,2, 0,
	7,5, 0x06,2, 0,2, 0};
static int setup_enum_cfg(const uint8_t *cfg,unsigned n)
{
	int e=setup_all();if(e)return e;
	T.dev.cfg=cfg;T.dev.cfg_len=n;
	if(i9100_usb_enum_init(&T.en,1,&T.e,&T.enio))return -9;
	return i9100_usb_enumerate(&T.en,1,2000000);
}

/* spy observer io: own lock/clock only, controllable time */
static struct {unsigned locks,unlocks,now_calls;uint64_t now;
	int lock_rc;} spyio;
static int spy_lock(void *c)
{(void)c;if(spyio.lock_rc)return spyio.lock_rc;spyio.locks++;return 0;}
static void spy_unlock(void *c){(void)c;spyio.unlocks++;}
static uint64_t spy_now(void *c){(void)c;spyio.now_calls++;return spyio.now;}
static void spy_make(struct i9100_cp_session_io *io)
{memset(io,0,sizeof(*io));io->cookie=&spyio;
	io->lock=spy_lock;io->unlock=spy_unlock;io->now_ns=spy_now;}
static void spy_reset(void){memset(&spyio,0,sizeof(spyio));}

static struct i9100_cp_session S;
static struct i9100_cp_session_sources src;
static struct i9100_cp_session_observation out;

static void t_disabled(void)
{
	spy_reset();memset(&S,0,sizeof(S));
	struct i9100_cp_session_io io;spy_make(&io);
	CHK(!i9100_cp_session_init(&S,0,&io));
	memset(&src,0,sizeof(src));memset(&out,0xa5,sizeof(out));
	CHK(i9100_cp_session_sample(&S,&src,&out)==I9100_CPS_DISABLED);
	CHK(spyio.locks==0&&spyio.now_calls==0);
	CHK(((uint8_t*)&out)[0]==0xa5); /* untouched */
	CHK(!i9100_cp_session_close(&S));
	CHK(!i9100_cp_session_close(&S));  /* idempotent, zero io */
	CHK(spyio.locks==0&&spyio.unlocks==0);
	/* every non-1 enabled value is a disabled observer, and the
	 * disabled form never dereferences its io argument */
	memset(&S,0,sizeof(S));
	CHK(!i9100_cp_session_init(&S,2,0));
	CHK(i9100_cp_session_sample(&S,&src,&out)==I9100_CPS_DISABLED);
	CHK(!i9100_cp_session_close(&S));
	memset(&S,0,sizeof(S));
	CHK(!i9100_cp_session_init(&S,-7,0));
	CHK(i9100_cp_session_sample(&S,&src,&out)==I9100_CPS_DISABLED);
}
static void t_arguments(void)
{
	struct i9100_cp_session_io io;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);
	CHK(i9100_cp_session_init(0,1,&io)==I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_init(&S,1,0)==I9100_CPS_ARGUMENT);
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));
	CHK(i9100_cp_session_sample(&S,0,&out)==I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_sample(&S,&src,0)==I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_sample(0,&src,&out)==I9100_CPS_STATE);
	/* out aliasing the sources or the observer refuses; src
	 * aliasing the observer refuses; a misaligned out refuses. */
	CHK(i9100_cp_session_sample(&S,(void *)&out,&out)==
		I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_sample(&S,&src,(void *)&S)==
		I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_sample(&S,(void *)&S,&out)==
		I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_sample(&S,&src,
		(void *)((char *)&out+1))==I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_init(&S,1,&io)==I9100_CPS_STATE);
	CHK(!i9100_cp_session_close(&S));
}
/* a valid allocation block +1, io+1, en+1, out+1 or a wrapping
 * out span must refuse ARGUMENT BEFORE any typed dereference -
 * under UBSan a member read through the misaligned pointer would
 * abort this whole suite, so a clean refusal is the proof the
 * check ran first and nothing was read or written. */
static void t_misaligned_inputs(void)
{
	struct i9100_cp_session_io io;
	struct i9100_en_snapshot sn;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);
	/* aligned NUMERIC wrapping spans (no storage behind them):
	 * ARGUMENT/STATE with zero io and zero writes - proved by
	 * pure address arithmetic before any member read */
#define WRAP_AT(a) ((void *)(UINTPTR_MAX&~(uintptr_t)((a)-1)))
	CHK(i9100_cp_session_init(WRAP_AT(__alignof__(S)),1,&io)==
		I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_init(WRAP_AT(__alignof__(S)),0,0)==
		I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_close(WRAP_AT(__alignof__(S)))==
		I9100_CPS_STATE);
	CHK(i9100_cp_session_sample(WRAP_AT(__alignof__(S)),&src,&out)==
		I9100_CPS_STATE);
	CHK(spyio.locks==0&&spyio.now_calls==0);
	/* a wrapping io refuses before io->lock is ever read */
	CHK(i9100_cp_session_init(&S,1,WRAP_AT(__alignof__(io)))==
		I9100_CPS_ARGUMENT);
	CHK(S.self==0&&S.initialized==0&&spyio.locks==0);
	/* an io aliased into the LIVE s allocation tail refuses by
	 * separation before any member read - S stays zeroed */
	CHK(i9100_cp_session_init(&S,1,
		(void *)((char *)&S+sizeof(S)-__alignof__(io)))==
		I9100_CPS_ARGUMENT);
	CHK(S.self==0&&S.initialized==0&&S.io.lock==0&&
		spyio.locks==0&&spyio.now_calls==0);
#undef WRAP_AT
	/* misaligned s: ARGUMENT on enabled AND disabled forms,
	 * nothing written through the bad pointer */
	CHK(i9100_cp_session_init((void *)((char *)&S+1),1,&io)==
		I9100_CPS_ARGUMENT);
	CHK(S.self==0&&S.initialized==0);
	CHK(i9100_cp_session_init((void *)((char *)&S+1),0,&io)==
		I9100_CPS_ARGUMENT);
	CHK(S.self==0&&S.initialized==0);
	/* io+1: refused before io->lock is ever read */
	CHK(i9100_cp_session_init(&S,1,(void *)((char *)&io+1))==
		I9100_CPS_ARGUMENT);
	CHK(S.self==0&&S.initialized==0);
	CHK(spyio.locks==0&&spyio.now_calls==0);
	CHK(!i9100_cp_session_init(&S,1,&io));
	/* src+1 on the live observer: ARGUMENT, no io call */
	memset(&src,0,sizeof(src));
	CHK(i9100_cp_session_sample(&S,(void *)((char *)&src+1),&out)==
		I9100_CPS_ARGUMENT);
	CHK(spyio.locks==0);
	CHK(!i9100_cp_session_close(&S));
	/* en snapshot: en+1 / out+1 / a wrapping out span all refuse
	 * ARGUMENT with out byte-untouched and no io call at all */
	CHK(!setup_enum_xmm());
	memset(&sn,0xa5,sizeof(sn));
	CHK(i9100_cp_session_en_snapshot(1,(void *)((char *)&T.en+1),
		&sn)==I9100_CPS_ARGUMENT);
	CHK(((uint8_t *)&sn)[0]==0xa5);
	CHK(i9100_cp_session_en_snapshot(1,
		(struct i9100_usb_enum *)(UINTPTR_MAX&~(__alignof__(
		struct i9100_usb_enum)-1)),&sn)==I9100_CPS_ARGUMENT);
	CHK(((uint8_t *)&sn)[0]==0xa5);
	CHK(i9100_cp_session_en_snapshot(1,&T.en,
		(void *)((char *)&sn+1))==I9100_CPS_ARGUMENT);
	CHK(((uint8_t *)&sn)[0]==0xa5);
	CHK(i9100_cp_session_en_snapshot(1,&T.en,
		(void *)(uintptr_t)-8)==I9100_CPS_ARGUMENT);
	CHK(((uint8_t *)&sn)[0]==0xa5);
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
/* io passed by an aliased pointer is refused BEFORE any write -
 * init(&S,1,&S.io) must not erase the very io it would copy. */
static void t_init_io_alias(void)
{
	struct i9100_cp_session_io io;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);
	S.io=io;
	CHK(i9100_cp_session_init(&S,1,&S.io)==I9100_CPS_ARGUMENT);
	CHK(S.io.lock==spy_lock);             /* object untouched */
	CHK(S.self==0&&S.initialized==0);
	CHK(i9100_cp_session_init(&S,1,&io)==0);
	CHK(!i9100_cp_session_close(&S));
}
/* a byte copy of a live observer is not the observer: self is bound
 * to the address, so sample on the copy refuses STATE and consumes
 * no seq; the original stays fully usable. */
static void t_copied_observer(void)
{
	struct i9100_cp_session_io io;struct i9100_cp_session copy;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));
	copy=S;
	CHK(i9100_cp_session_sample(&copy,&src,&out)==I9100_CPS_STATE);
	CHK(i9100_cp_session_close(&copy)==I9100_CPS_STATE);
	CHK(S.obs_gen==0);
	CHK(!i9100_cp_session_sample(&S,&src,&out));
	CHK(out.obs_gen==1);
	CHK(!i9100_cp_session_close(&S));
}
static void t_unavailable_and_partial(void)
{
	struct i9100_cp_session_io io;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);spyio.now=100;
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));memset(&out,0,sizeof(out));
	CHK(!i9100_cp_session_sample(&S,&src,&out));
	CHK(out.obs_gen==1);
	CHK(!(out.flags&I9100_CPS_OBS_CLOCK_ANOMALY)); /* first: no
	                                                  fake freeze */
	CHK(out.flags&I9100_CPS_OBS_PARTIAL);
	CHK(out.dims.cp.pins.valid==0&&
		out.dims.cp.pins.error==I9100_CPS_CP_UNAVAILABLE);
	CHK(out.dims.cp.status.error==I9100_CPS_CP_UNAVAILABLE);
	CHK(out.dims.en.error==I9100_CPS_EN_ABSENT);
	CHK(out.dims.en_present==0);
	/* every published EN dimension keeps the fixed UNKNOWN bit -
	 * no cfg existence is consulted, no ONLINE is claimed */
	CHK(out.dims.en.flags&I9100_EN_SNAP_CMD_UNKNOWN);
	CHK(!i9100_cp_session_close(&S));
}
static void t_partial_keeps_valid(void)
{
	struct i9100_cp_session_io io;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);spyio.now=10;
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));
	src.cp.pins.valid=1;src.cp.pins.start_ns=5;src.cp.pins.end_ns=8;
	src.cp.pins.pins.cp_on=1;src.cp.pins.pins.seq=7;
	src.cp.status.valid=1;src.cp.status.start_ns=6;
	src.cp.status.end_ns=4;                  /* reversed: only this dim dies */
	memset(&out,0,sizeof(out));
	CHK(!i9100_cp_session_sample(&S,&src,&out));
	CHK(out.obs_gen==1);
	CHK(out.flags&I9100_CPS_OBS_PARTIAL);
	CHK(out.dims.cp.pins.valid==1&&out.dims.cp.pins.pins.cp_on==1&&
		out.dims.cp.pins.pins.seq==7);
	CHK(out.dims.cp.status.valid==0&&
		out.dims.cp.status.error==I9100_CPS_TIME_REVERSED);
	CHK(out.dims.cp.status.status.state==0); /* payload zeroed */
	CHK(!i9100_cp_session_close(&S));
}
/* a failed CP receipt never publishes valid: valid=1 + error!=0
 * keeps the error, drops the payload, reports PARTIAL; a
 * non-canonical valid (2) is never truthy. */
static void t_cp_error_dims(void)
{
	struct i9100_cp_session_io io;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);spyio.now=10;
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));
	src.cp.pins.valid=1;src.cp.pins.error=I9100_CP_IO;
	src.cp.pins.start_ns=1;src.cp.pins.end_ns=2;
	src.cp.pins.pins.cp_reset=1;src.cp.pins.pins.phone_active=1;
	src.cp.status.valid=2;                   /* truthy is not canonical */
	src.cp.status.start_ns=1;src.cp.status.end_ns=2;
	src.cp.status.status.state=I9100_CP_BOOTING;
	memset(&out,0,sizeof(out));
	CHK(!i9100_cp_session_sample(&S,&src,&out));
	CHK(out.flags&I9100_CPS_OBS_PARTIAL);
	CHK(out.dims.cp.pins.valid==0&&
		out.dims.cp.pins.error==I9100_CP_IO);
	CHK(out.dims.cp.pins.pins.cp_reset==0&&
		out.dims.cp.pins.pins.phone_active==0); /* payload zeroed */
	CHK(out.dims.cp.status.valid==0&&
		out.dims.cp.status.status.state==0);
	CHK(!i9100_cp_session_close(&S));
}
static void t_gen_clock(void)
{
	struct i9100_cp_session_io io;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);spyio.now=50;
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));
	memset(&out,0,sizeof(out));
	CHK(!i9100_cp_session_sample(&S,&src,&out));
	CHK(out.obs_gen==1&&!(out.flags&I9100_CPS_OBS_CLOCK_ANOMALY));
	CHK(!i9100_cp_session_sample(&S,&src,&out)); /* frozen clock */
	CHK(out.obs_gen==2&&(out.flags&I9100_CPS_OBS_CLOCK_ANOMALY));
	spyio.now=20;                              /* rewind */
	CHK(!i9100_cp_session_sample(&S,&src,&out));
	CHK(out.obs_gen==3&&(out.flags&I9100_CPS_OBS_CLOCK_ANOMALY));
	CHK(out.taken_ns==20);
	CHK(!i9100_cp_session_close(&S));
}
static void t_saturate(void)
{
	struct i9100_cp_session_io io;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);spyio.now=1;
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));
	S.obs_gen=~0U-1U;
	CHK(!i9100_cp_session_sample(&S,&src,&out));
	CHK(out.obs_gen==~0U);
	memset(&out,0xa5,sizeof(out));
	CHK(i9100_cp_session_sample(&S,&src,&out)==I9100_CPS_SATURATED);
	CHK(out.obs_gen==0xa5a5a5a5U);        /* untouched, no wrap */
	CHK(S.obs_gen==~0U);
	CHK(!i9100_cp_session_close(&S));
}
static void t_lock_busy(void)
{
	struct i9100_cp_session_io io;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);spyio.lock_rc=-1;
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));
	CHK(i9100_cp_session_sample(&S,&src,&out)==I9100_CPS_BUSY);
	CHK(S.obs_gen==0);
	/* close serializes on the same lock: the refusal propagates
	 * verbatim and the observer stays valid for the retry. */
	CHK(i9100_cp_session_close(&S)==-1);
	CHK(S.initialized==1);
	spyio.lock_rc=0;
	CHK(!i9100_cp_session_close(&S));
}
/* real pthread mutex io: a sample holding the io lock inside its
 * own now_ns callback must block a racing close - deterministic
 * interleave, not a spy stub. */
static pthread_mutex_t rmtx;
static volatile int cs_entered,cs_release,close_done,close_rc;
static int mtx_lock(void *c)
{(void)c;return pthread_mutex_lock(&rmtx)?-1:0;}
static void mtx_unlock(void *c){(void)c;pthread_mutex_unlock(&rmtx);}
static uint64_t mtx_now(void *c)
{unsigned long i;(void)c;cs_entered=1;
	for(i=0;i<600000000UL&&!cs_release;i++);
	return 77;
}
static void *th_sample(void *p)
{(void)p;i9100_cp_session_sample(&S,&src,&out);return 0;}
static void *th_close(void *p)
{(void)p;close_rc=i9100_cp_session_close(&S);close_done=1;return 0;}
static void t_close_serializes(void)
{
	pthread_t a,b;unsigned long i;
	struct i9100_cp_session_io io;
	spy_reset();memset(&S,0,sizeof(S));
	pthread_mutex_init(&rmtx,0);
	memset(&io,0,sizeof(io));
	io.lock=mtx_lock;io.unlock=mtx_unlock;io.now_ns=mtx_now;
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));
	cs_entered=cs_release=close_done=0;close_rc=-1;
	CHK(!pthread_create(&a,0,th_sample,0));
	for(i=0;i<600000000UL&&!cs_entered;i++);
	CHK(cs_entered);                     /* sample inside io.lock */
	CHK(!pthread_create(&b,0,th_close,0));
	for(i=0;i<30000000UL;i++);
	CHK(!close_done);                    /* close is really blocked */
	cs_release=1;
	CHK(!pthread_join(a,0));CHK(!pthread_join(b,0));
	CHK(close_done&&close_rc==0);        /* close ran after unlock */
	CHK(i9100_cp_session_sample(&S,&src,&out)==I9100_CPS_STATE);
	pthread_mutex_destroy(&rmtx);
}
static void t_post_close(void)
{
	struct i9100_cp_session_io io;
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);
	CHK(!i9100_cp_session_init(&S,1,&io));
	CHK(!i9100_cp_session_close(&S));
	CHK(!i9100_cp_session_close(&S));          /* same owner: idempotent */
	CHK(S.initialized==1);                   /* immutable after init */
	memset(&src,0,sizeof(src));
	CHK(i9100_cp_session_sample(&S,&src,&out)==I9100_CPS_STATE);
	CHK(!i9100_cp_session_close(&S));        /* still idempotent */
	CHK(spyio.locks==4&&spyio.unlocks==4);   /* 3 closes + the
	                                  post-close sample's lock entry */
}

/* ---- real EN snapshot over the enumerated device ------------- */
static void t_en_snapshot_normal(void)
{
	struct i9100_en_snapshot sn;
	CHK(!setup_enum_xmm());
	CHK(T.en.r.phase==I9100_ENUM_DONE&&T.en.r.configured&&
		T.en.r.xmm_ok&&T.en.r.profile==I9100_ENUM_PROF_NORMAL);
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.valid==1&&sn.error==0);
	CHK(sn.flags&I9100_EN_SNAP_CMD_UNKNOWN);
	CHK(!(sn.flags&I9100_EN_SNAP_SEAL_SHIFTED));
	CHK(!(sn.flags&I9100_EN_SNAP_EPOCH_SHIFTED));
	CHK(!(sn.flags&I9100_EN_SNAP_CLOCK_ANOMALY));
	CHK(sn.binding.valid==1);
	CHK(sn.binding.dev_key==T.en.dev_key);
	CHK(sn.binding.vid==0x1519U&&sn.binding.pid==0x0020U);
	CHK(sn.binding.profile==I9100_ENUM_PROF_NORMAL);
	CHK(sn.binding.xmm.pipes[0].in_endpoint==0x81);
	CHK(sn.epoch_before==sn.epoch_at&&sn.epoch_at==sn.epoch_after);
	CHK(sn.epoch_at==T.en.device_epoch&&sn.epoch_at>=1);
	CHK(sn.binding.dev_gen==sn.epoch_at);
	CHK(sn.diag_valid==(I9100_EN_SNAP_DV_SEAL|
		I9100_EN_SNAP_DV_EPOCH_BEFORE|I9100_EN_SNAP_DV_EPOCH_AT|
		I9100_EN_SNAP_DV_EPOCH_AFTER|I9100_EN_SNAP_DV_TIME|
		I9100_EN_SNAP_DV_LIFECYCLE));
	CHK(sn.start_ns&&sn.end_ns>=sn.start_ns);
	CHK(sn.lifecycle_bits&I9100_EN_LC_INITIALIZED);
	CHK(sn.lifecycle_bits&I9100_EN_LC_VALID);
	CHK(!(sn.lifecycle_bits&I9100_EN_LC_RUNNING));
	CHK(sn.result.phase==I9100_ENUM_DONE&&
		sn.result.vid==0x1519U&&sn.result.xmm_ok==1);
	/* CMD dim: the six-interface NORMAL cache declares neither
	 * pair side - ABSENT with a live binding epoch. */
	CHK(sn.cmd.state==I9100_CMD_ABSENT&&sn.cmd.valid==1);
	CHK(sn.cmd.reason==I9100_CMD_RSN_NO_PAIR);
	CHK(sn.cmd.live_binding==1&&
		sn.cmd.source_epoch==sn.epoch_at&&sn.cmd.source_epoch!=0);
	CHK(!(sn.cmd.flags&I9100_CMD_F_SHIFT_DOWNGRADE));
	CHK(T.en.device_valid==1&&T.en.proto_seal==0); /* unchanged */
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
/* snapshot the LIVE enumerator once and return only the cmd dim:
 * every mutation below edits the acquired cfg cache (T.en.r) and
 * never the read-only fixture, so each case is independent. */
static int cmd_probe(struct i9100_cmd_dim *d)
{
	struct i9100_en_snapshot sn;int rc;
	memset(&sn,0,sizeof(sn));
	rc=i9100_cp_session_en_snapshot(1,&T.en,&sn);
	*d=sn.cmd;return rc;
}
static void t_en_snapshot_cmd_dim(void)
{
	struct i9100_en_snapshot sn;struct i9100_cmd_dim d;
	/* DECLARED: the real four-pipe shape configures normally
	 * (the three-pipe profile is untouched), and the dimension
	 * reports the legal pair3 declaration - still never a bind
	 * or ONLINE claim (CMD_UNKNOWN stays set). */
	CHK(!setup_enum_cfg(USBDEV_CFG_XMM8,sizeof(USBDEV_CFG_XMM8)));
	CHK(T.en.r.phase==I9100_ENUM_DONE&&T.en.r.xmm_ok==1);
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.valid==1&&sn.binding.valid==1);
	CHK(sn.cmd.state==I9100_CMD_DECLARED&&sn.cmd.valid==1);
	CHK(sn.cmd.master_intf==6&&sn.cmd.slave_intf==7);
	CHK(sn.cmd.data_in_ep==0x86&&sn.cmd.data_out_ep==0x06);
	CHK(sn.cmd.mps==512&&sn.cmd.ctrl_notify==1);
	CHK(sn.cmd.live_binding==1&&sn.cmd.source_epoch==sn.epoch_at);
	CHK(sn.flags&I9100_EN_SNAP_CMD_UNKNOWN); /* bound stays UKN */
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
	/* MALFORMED: union names the wrong (but existing) slave. */
	CHK(!setup_enum_cfg(USBDEV_CFG_XMM8_UNIONBAD,
		sizeof(USBDEV_CFG_XMM8_UNIONBAD)));
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.cmd.state==I9100_CMD_MALFORMED&&sn.cmd.valid==1);
	CHK(sn.cmd.reason==I9100_CMD_RSN_UNION);
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
	/* MALFORMED: data7 declared with no ctl6/union - one-sided
	 * pair on a fully configured live binding. */
	CHK(!setup_enum_cfg(USBDEV_CFG_XMM7_SINGLE,
		sizeof(USBDEV_CFG_XMM7_SINGLE)));
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.cmd.state==I9100_CMD_MALFORMED&&sn.cmd.valid==1);
	CHK(sn.cmd.reason==I9100_CMD_RSN_SINGLE_SIDE);
	CHK(sn.cmd.live_binding==1);
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
	/* MALFORMED: pair3 present but protocol 0, not AT proto1. */
	CHK(!setup_enum_cfg(USBDEV_CFG_XMM8_PROTO0,
		sizeof(USBDEV_CFG_XMM8_PROTO0)));
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.cmd.state==I9100_CMD_MALFORMED&&sn.cmd.valid==1);
	CHK(sn.cmd.reason==I9100_CMD_RSN_CLASS);
	/* UNKNOWN mutations on the acquired cache: each degraded
	 * input stays UNKNOWN with its own reason - never ABSENT. */
	T.en.r.profile=I9100_ENUM_PROF_BOOT;
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.cmd.state==I9100_CMD_UNKNOWN&&sn.cmd.valid==1);
	CHK(sn.cmd.reason==I9100_CMD_RSN_NON_NORMAL);
	T.en.r.profile=I9100_ENUM_PROF_NORMAL;
	T.en.r.cfg_len=0;
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.cmd.state==I9100_CMD_UNKNOWN&&
		sn.cmd.reason==I9100_CMD_RSN_NO_CFG);
	T.en.r.cfg_len=20;
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.cmd.state==I9100_CMD_UNKNOWN&&
		sn.cmd.reason==I9100_CMD_RSN_TOTAL_MISMATCH);
	T.en.r.cfg_len=8;
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.cmd.state==I9100_CMD_UNKNOWN&&
		sn.cmd.reason==I9100_CMD_RSN_TRUNCATED);
	T.en.r.cfg_len=sizeof(USBDEV_CFG_XMM8_PROTO0);
	T.en.r.cfg_raw[1]=9;
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.cmd.state==I9100_CMD_UNKNOWN&&
		sn.cmd.reason==I9100_CMD_RSN_BAD_HEADER);
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
	/* MALFORMED mutation matrix on the legally acquired XMM8
	 * cache: each case edits ONE descriptor byte (or the cached
	 * length/identity), proves the specific reason, and restores.
	 * Byte offsets are the USBDEV_CFG_XMM8 layout above. */
	CHK(!setup_enum_cfg(USBDEV_CFG_XMM8,sizeof(USBDEV_CFG_XMM8)));
	CHK(T.en.r.phase==I9100_ENUM_DONE);
	/* union missing: the CS union subtype under intf6 is gone. */
	T.en.r.cfg_raw[172]=0;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_UNION);
	T.en.r.cfg_raw[172]=6;
	/* union self-target: bSlaveInterface0 == master. */
	T.en.r.cfg_raw[174]=6;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_UNION);
	T.en.r.cfg_raw[174]=7;
	/* duplicate union: turn the header CS under intf6 into a
	 * second union6->7 descriptor. */
	T.en.r.cfg_raw[167]=6;T.en.r.cfg_raw[168]=6;T.en.r.cfg_raw[169]=7;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_UNION);
	T.en.r.cfg_raw[167]=0;T.en.r.cfg_raw[168]=0x20;
	T.en.r.cfg_raw[169]=1;
	/* global alt0 endpoint alias: ep6out reuses the ep6in addr. */
	T.en.r.cfg_raw[200]=0x86;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_DUP_EP);
	T.en.r.cfg_raw[200]=0x06;
	/* data endpoint non-bulk attribute. */
	T.en.r.cfg_raw[194]=3;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_EP_SHAPE);
	T.en.r.cfg_raw[194]=2;
	/* IN/OUT bulk MPS disagree (512 vs 64). */
	T.en.r.cfg_raw[202]=64;T.en.r.cfg_raw[203]=0;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_EP_SHAPE);
	T.en.r.cfg_raw[202]=0;T.en.r.cfg_raw[203]=2;
	/* intf7 declared endpoint count lies (3 declared, 2 actual). */
	T.en.r.cfg_raw[186]=3;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_EP_COUNT);
	T.en.r.cfg_raw[186]=2;
	/* nonzero alternate setting on the pair3 data side. */
	T.en.r.cfg_raw[185]=1;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_ALT);
	T.en.r.cfg_raw[185]=0;
	/* duplicate (number,alt): intf3 steals intf1's identity. */
	T.en.r.cfg_raw[86]=1;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_DUP_INTF);
	T.en.r.cfg_raw[86]=3;
	/* bNumInterfaces disagrees with the distinct count. */
	T.en.r.cfg_raw[4]=7;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_BNUM);
	T.en.r.cfg_raw[4]=8;
	/* bLength 0 inside a COMPLETE buffer is an illegal record
	 * (MALFORMED), not incomplete evidence. */
	T.en.r.cfg_raw[191]=0;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_DESC_BOUND);
	T.en.r.cfg_raw[191]=7;
	/* same for a claimed interface record too short for its
	 * type minimum - complete buffer, illegal record. */
	T.en.r.cfg_raw[182]=5;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_DESC_BOUND);
	T.en.r.cfg_raw[182]=9;
	/* tail cut with a CONSISTENT wTotalLength: the final bulk
	 * descriptor now overruns the cache - bound, not malformed. */
	T.en.r.cfg_raw[2]=200;T.en.r.cfg_len=200;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_UNKNOWN&&
		d.reason==I9100_CMD_RSN_DESC_BOUND);
	T.en.r.cfg_raw[2]=205;T.en.r.cfg_len=205;
	/* declared length above the 512 cache cap (defensive). */
	T.en.r.cfg_len=520;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_UNKNOWN&&
		d.reason==I9100_CMD_RSN_CAP);
	T.en.r.cfg_len=205;
	/* wrong VID: identity is not the XMM6260 normal profile. */
	T.en.r.vid=0x04e8;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_UNKNOWN&&
		d.reason==I9100_CMD_RSN_NON_NORMAL);
	T.en.r.vid=0x1519;
	/* MAINT profile: a different legal device, still not NORMAL. */
	T.en.r.profile=I9100_ENUM_PROF_MAINT;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_UNKNOWN&&
		d.reason==I9100_CMD_RSN_NON_NORMAL);
	T.en.r.profile=I9100_ENUM_PROF_NORMAL;
	/* whole-config grammar group (mirrors the R076 frozen
	 * invariant cases on the legally acquired cache):
	 * a union whose slave field points at its own owner. */
	T.en.r.cfg_raw[27]=0;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_UNION);
	T.en.r.cfg_raw[27]=1;
	/* interface 0 loses its default alt0 member. */
	T.en.r.cfg_raw[12]=1;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_ALT);
	T.en.r.cfg_raw[12]=0;
	/* a non-CMD bulk endpoint MPS of zero is still illegal. */
	T.en.r.cfg_raw[48]=0;T.en.r.cfg_raw[49]=0;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_EP_SHAPE);
	T.en.r.cfg_raw[48]=0;T.en.r.cfg_raw[49]=2;
	/* the CMD notification endpoint MPS of zero. */
	T.en.r.cfg_raw[179]=0;T.en.r.cfg_raw[180]=0;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_EP_SHAPE);
	T.en.r.cfg_raw[179]=16;T.en.r.cfg_raw[180]=0;
	/* bConfigurationValue 0: illegal config header, not ABSENT. */
	T.en.r.cfg_raw[5]=0;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_BAD_HEADER);
	T.en.r.cfg_raw[5]=1;
	/* a structurally empty configuration (bNumInterfaces 0) is
	 * MALFORMED - never an ABSENT verdict. */
	T.en.r.cfg_len=9;T.en.r.cfg_raw[2]=9;
	T.en.r.cfg_raw[3]=0;T.en.r.cfg_raw[4]=0;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_BNUM);
	T.en.r.cfg_len=205;T.en.r.cfg_raw[2]=205;
	T.en.r.cfg_raw[3]=0;T.en.r.cfg_raw[4]=8;
	/* a second union under a non-pair3 COMM owner. */
	T.en.r.cfg_raw[20]=6;T.en.r.cfg_raw[21]=0;T.en.r.cfg_raw[22]=1;
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_UNION);
	T.en.r.cfg_raw[20]=0;T.en.r.cfg_raw[21]=0x20;
	T.en.r.cfg_raw[22]=1;
	/* a union descriptor owned by a DATA interface (master 7 is
	 * 0x0a, not COMM). */
	{static const uint8_t bad_union[]={5,0x24,6,7,3};
	memcpy(T.en.r.cfg_raw+T.en.r.cfg_len,bad_union,sizeof(bad_union));
	T.en.r.cfg_len+=sizeof(bad_union);
	T.en.r.cfg_raw[2]=(uint8_t)T.en.r.cfg_len;
	T.en.r.cfg_raw[3]=(uint8_t)(T.en.r.cfg_len>>8);
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_UNION);
	T.en.r.cfg_len-=sizeof(bad_union);
	T.en.r.cfg_raw[2]=(uint8_t)T.en.r.cfg_len;
	T.en.r.cfg_raw[3]=(uint8_t)(T.en.r.cfg_len>>8);}
	/* duplicate endpoint inside a NON-alt0 alternate record. */
	{static const uint8_t bad_alt[]={9,4,0,1,2,2,2,1,0,
		7,5,1,2,0,2,0,7,5,1,2,0,2,0};
	memcpy(T.en.r.cfg_raw+T.en.r.cfg_len,bad_alt,sizeof(bad_alt));
	T.en.r.cfg_len+=sizeof(bad_alt);
	T.en.r.cfg_raw[2]=(uint8_t)T.en.r.cfg_len;
	T.en.r.cfg_raw[3]=(uint8_t)(T.en.r.cfg_len>>8);
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_MALFORMED&&
		d.reason==I9100_CMD_RSN_DUP_EP);
	T.en.r.cfg_len-=sizeof(bad_alt);
	T.en.r.cfg_raw[2]=(uint8_t)T.en.r.cfg_len;
	T.en.r.cfg_raw[3]=(uint8_t)(T.en.r.cfg_len>>8);}
	/* restored cache must evaluate DECLARED again - the matrix
	 * did not silently corrupt it. */
	CHK(!cmd_probe(&d)&&d.state==I9100_CMD_DECLARED&&
		d.mps==512&&d.live_binding==1);
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
static void t_en_snapshot_boot(void)
{
	struct i9100_en_snapshot sn;
	CHK(!setup_enum_boot());
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.valid==1);
	CHK(sn.binding.valid==0);                 /* BOOT never binds */
	CHK(sn.result.profile==I9100_ENUM_PROF_BOOT);
	CHK(sn.flags&I9100_EN_SNAP_CMD_UNKNOWN);
	/* non-NORMAL identity: descriptor evidence exists but the
	 * dimension stays UNKNOWN - never an ABSENT verdict on a
	 * BOOT device. */
	CHK(sn.cmd.state==I9100_CMD_UNKNOWN&&sn.cmd.valid==1);
	CHK(sn.cmd.reason==I9100_CMD_RSN_NON_NORMAL);
	CHK(sn.cmd.live_binding==0);
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
static void t_en_snapshot_iobusy(void)
{
	struct i9100_en_snapshot sn;
	CHK(!setup_enum_xmm());
	T.dev.elock=1;                            /* io.lock refuses */
	memset(&sn,0xa5,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.valid==0&&sn.error==I9100_CPS_EN_IO_BUSY);
	CHK(sn.result.phase==0&&sn.binding.valid==0); /* no mutable copy */
	/* the refused window still publishes what it could prove:
	 * seal/epoch before+after and the clock window are real. */
	CHK((sn.diag_valid&(I9100_EN_SNAP_DV_SEAL|
		I9100_EN_SNAP_DV_EPOCH_BEFORE|
		I9100_EN_SNAP_DV_EPOCH_AFTER|I9100_EN_SNAP_DV_TIME))==
		(I9100_EN_SNAP_DV_SEAL|I9100_EN_SNAP_DV_EPOCH_BEFORE|
		I9100_EN_SNAP_DV_EPOCH_AFTER|I9100_EN_SNAP_DV_TIME));
	CHK(!(sn.diag_valid&(I9100_EN_SNAP_DV_EPOCH_AT|
		I9100_EN_SNAP_DV_LIFECYCLE)));
	CHK(sn.flags&I9100_EN_SNAP_CMD_UNKNOWN);
	/* refused capture: cmd dim stays the zero UNKNOWN state. */
	CHK(sn.cmd.state==I9100_CMD_UNKNOWN&&sn.cmd.valid==0);
	CHK(sn.cmd.live_binding==0&&sn.cmd.source_epoch==0);
	T.dev.elock=0;
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
static void t_en_snapshot_running(void)
{
	struct i9100_en_snapshot sn;
	CHK(!setup_enum_xmm());
	T.en.running=1;                           /* in-flight mark */
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	CHK(sn.valid==0&&sn.error==I9100_CPS_EN_RUNNING);
	CHK(sn.result.phase==0&&sn.binding.valid==0);
	/* lifecycle and epoch_at WERE provable under the held lock. */
	CHK(sn.diag_valid&I9100_EN_SNAP_DV_LIFECYCLE);
	CHK(sn.diag_valid&I9100_EN_SNAP_DV_EPOCH_AT);
	CHK(sn.lifecycle_bits&I9100_EN_LC_RUNNING);
	CHK(sn.epoch_at==T.en.device_epoch);
	T.en.running=0;
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
/* a protocol seal published inside the lock-acquire window must be
 * diagnosed, never cleared, and the binding must evaluate sealed. */
static int seal_then_lock(void *c)
{
	unsigned g=__atomic_load_n(&T.en.device_epoch,__ATOMIC_ACQUIRE);
	i9100_usb_enum_protocol_seal(&T.en,g);
	return usbdev_elock(c);
}
static void t_en_snapshot_seal_shift(void)
{
	struct i9100_en_snapshot sn;
	CHK(!setup_enum_xmm());
	T.en.io.lock=seal_then_lock;
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	T.en.io.lock=usbdev_elock;
	CHK(sn.flags&I9100_EN_SNAP_SEAL_SHIFTED);
	CHK(sn.seal_before==0&&sn.seal_after!=0);
	CHK(sn.binding.valid==0);                 /* sealed ⇒ no bind */
	/* sealed window: descriptor truth (ABSENT on XMM6) survives
	 * as history but live_binding is forced 0 + downgrade flag. */
	CHK(sn.cmd.state==I9100_CMD_ABSENT&&sn.cmd.valid==1);
	CHK(sn.cmd.live_binding==0);
	CHK(sn.cmd.flags&I9100_CMD_F_SHIFT_DOWNGRADE);
	CHK(i9100_usb_enum_protocol_sealed(&T.en)); /* never cleared */
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
/* an epoch advance inside the window marks EPOCH_SHIFTED - the
 * binding generation is the in-lock value, honestly. */
static int bump_epoch_lock(void *c)
{
	unsigned g=__atomic_load_n(&T.en.device_epoch,__ATOMIC_ACQUIRE);
	__atomic_store_n(&T.en.device_epoch,g+1,__ATOMIC_RELEASE);
	return usbdev_elock(c);
}
static void t_en_snapshot_epoch_shift(void)
{
	struct i9100_en_snapshot sn;
	CHK(!setup_enum_xmm());
	T.en.io.lock=bump_epoch_lock;
	memset(&sn,0,sizeof(sn));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&sn));
	T.en.io.lock=usbdev_elock;
	CHK(sn.valid==1);
	CHK(sn.flags&I9100_EN_SNAP_EPOCH_SHIFTED);
	CHK(sn.epoch_at==sn.epoch_before+1);
	CHK(sn.epoch_at==sn.epoch_after);
	/* shifted window: descriptor ABSENT survives as history,
	 * live_binding 0 + downgrade; source_epoch is the in-lock
	 * generation honestly. */
	CHK(sn.cmd.state==I9100_CMD_ABSENT&&sn.cmd.live_binding==0);
	CHK(sn.cmd.flags&I9100_CMD_F_SHIFT_DOWNGRADE);
	CHK(sn.cmd.source_epoch==sn.epoch_at);
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
static void t_en_snapshot_gates(void)
{
	struct i9100_en_snapshot sn;struct i9100_usb_enum bogus;
	CHK(!setup_enum_xmm());
	memset(&sn,0xa5,sizeof(sn));
	CHK(i9100_cp_session_en_snapshot(0,&T.en,&sn)==
		I9100_CPS_DISABLED);
	CHK(((uint8_t*)&sn)[0]==0xa5);            /* untouched */
	CHK(i9100_cp_session_en_snapshot(1,0,&sn)==I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_en_snapshot(1,&T.en,0)==I9100_CPS_ARGUMENT);
	CHK(i9100_cp_session_en_snapshot(1,&T.en,
		(void *)&T.en)==I9100_CPS_ARGUMENT); /* out overlaps core */
	CHK(i9100_cp_session_en_snapshot(1,&T.en,
		(void *)((char *)&sn+1))==I9100_CPS_ARGUMENT); /* align */
	/* a zeroed struct with live io callbacks is not an EN:
	 * self must name the object's own address. */
	memset(&bogus,0,sizeof(bogus));
	bogus.io.lock=spy_lock;bogus.io.unlock=spy_unlock;
	bogus.io.now_ns=spy_now;bogus.io.cookie=&spyio;
	CHK(i9100_cp_session_en_snapshot(1,&bogus,&sn)==I9100_CPS_ARGUMENT);
	bogus.self=(uintptr_t)&bogus;             /* bound but never init */
	CHK(i9100_cp_session_en_snapshot(1,&bogus,&sn)==I9100_CPS_ARGUMENT);
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
/* the refused-capture diagnostics flow into the observation intact:
 * seal before/after, flags and lifecycle stay while only the
 * mutable payload is dropped - and en_present is reported. */
static void t_sample_keeps_en_diag(void)
{
	struct i9100_cp_session_io io;struct i9100_en_snapshot snap;
	CHK(!setup_enum_xmm());
	T.en.running=1;T.en.io.lock=seal_then_lock;
	memset(&snap,0,sizeof(snap));
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&snap));
	T.en.io.lock=usbdev_elock;T.en.running=0;
	CHK(snap.valid==0&&snap.error==I9100_CPS_EN_RUNNING);
	CHK(snap.seal_before==0&&snap.seal_after!=0&&
		(snap.flags&I9100_EN_SNAP_SEAL_SHIFTED));
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);spyio.now=42;
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));
	src.en_present=1;src.en=snap;
	memset(&out,0,sizeof(out));
	CHK(!i9100_cp_session_sample(&S,&src,&out));
	CHK(out.dims.en_present==1);
	CHK(out.dims.en.seal_before==snap.seal_before&&
		out.dims.en.seal_after==snap.seal_after);
	CHK(out.dims.en.flags==snap.flags);
	CHK(out.dims.en.diag_valid==snap.diag_valid);
	CHK(out.dims.en.lifecycle_bits==snap.lifecycle_bits);
	CHK(out.dims.en.valid==0&&
		out.dims.en.error==I9100_CPS_EN_RUNNING);
	CHK(out.dims.en.result.phase==0&&out.dims.en.binding.valid==0);
	/* non-canonical EN window: the cmd mutable dimension is
	 * reverted to the zero UNKNOWN state, never partial. */
	CHK(out.dims.en.cmd.state==I9100_CMD_UNKNOWN&&
		out.dims.en.cmd.valid==0&&out.dims.en.cmd.live_binding==0);
	CHK(out.flags&I9100_CPS_OBS_SEAL_SHIFTED);
	CHK(out.flags&I9100_CPS_OBS_PARTIAL);
	CHK(!i9100_cp_session_close(&S));
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
/* a full observation over a REAL snapshot: binding facts surface
 * unchanged and there is still no ONLINE/READY summary. */
static void t_sample_with_real_en(void)
{
	struct i9100_cp_session_io io;
	CHK(!setup_enum_xmm());
	spy_reset();memset(&S,0,sizeof(S));spy_make(&io);spyio.now=42;
	CHK(!i9100_cp_session_init(&S,1,&io));
	memset(&src,0,sizeof(src));
	src.en_present=1;
	CHK(!i9100_cp_session_en_snapshot(1,&T.en,&src.en));
	src.cp.pins.valid=1;src.cp.pins.start_ns=1;src.cp.pins.end_ns=2;
	src.cp.status.valid=1;src.cp.status.start_ns=1;
	src.cp.status.end_ns=3;
	memset(&out,0,sizeof(out));
	CHK(!i9100_cp_session_sample(&S,&src,&out));
	CHK(!(out.flags&I9100_CPS_OBS_PARTIAL));
	CHK(out.dims.en_present==1);
	CHK(out.dims.en.valid==1&&out.dims.en.binding.valid==1&&
		out.dims.en.flags&I9100_EN_SNAP_CMD_UNKNOWN);
	/* a canonical EN window carries its cmd dim by value. */
	CHK(out.dims.en.cmd.state==I9100_CMD_ABSENT&&
		out.dims.en.cmd.valid==1&&out.dims.en.cmd.live_binding==1);
	CHK(out.obs_gen==1);
	CHK(!i9100_cp_session_close(&S));
	CHK(!i9100_usb_enum_close(&T.en));
	CHK(!i9100_ehci_close(&T.e));
	CHK(!i9100_hsic_host_close(&T.host));
}
int main(void)
{
	t_disabled();t_arguments();t_misaligned_inputs();
	t_init_io_alias();
	t_copied_observer();t_unavailable_and_partial();
	t_partial_keeps_valid();t_cp_error_dims();
	t_gen_clock();t_saturate();t_lock_busy();
	t_close_serializes();t_post_close();
	t_en_snapshot_normal();t_en_snapshot_cmd_dim();
	t_en_snapshot_boot();
	t_en_snapshot_iobusy();t_en_snapshot_running();
	t_en_snapshot_seal_shift();t_en_snapshot_epoch_shift();
	t_en_snapshot_gates();t_sample_keeps_en_diag();
	t_sample_with_real_en();
	printf("cp-session %s %u\n",fails?"FAIL":"PASS",fails);
	return fails?1:0;
}
