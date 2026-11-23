/* SPDX-License-Identifier: BSD-2-Clause */
/* Fake USB device for the enumeration tests.  The device does not
 * "complete" transfers: it only ANSWERS real SETUP requests through
 * the EHCI executor - SETUP bytes are captured from the overlay
 * setup area, descriptor bytes are returned through the real data
 * IN qTD DMA path, and the status stage is a real IN/OUT zero. */
#ifndef I9100_USB_ENUMERATION_FACADE_H
#define I9100_USB_ENUMERATION_FACADE_H
#include "i9100_usb_enumeration.h"
#include "i9100_ehci_host_facade.h"

/* ---- descriptor presets ---------------------------------------- */

/* XMM6260 main profile 1519:0020 - a SIMPLIFIED 2-interface CDC
 * set: same VID/PID as the real device but NOT the full three-pipe
 * U1 topology, so the real i9100_xmm6260_profile() matcher refuses
 * it (an identity hint is not a service topology). */
static const uint8_t USBDEV_DEV_NORMAL[18]={
	18,1,0x00,0x02, 0,0,0, 64, 0x19,0x15,0x20,0x00, 0x00,0x01,
	1,2,3, 1};
static const uint8_t USBDEV_CFG_NORMAL[]={
	9,2, 58,0, 2,1,0, 0x80,0xfa,           /* config, 2 intf */
	9,4, 0,0, 1, 2,2,1, 4,                /* intf0 comm, 1 ep */
	5,0x24,0x00,0x10,0x01,                /* CDC header */
	5,0x24,0x06,0,1,                      /* UNION master0 slave1 */
	7,5, 0x82,3, 16,0, 9,                 /* intr ep2in */
	9,4, 1,0, 2, 10,0,0, 5,               /* intf1 data, 2 ep */
	7,5, 0x81,2, 0,2, 0,                  /* bulk ep1in HS512 */
	7,5, 0x01,2, 0,2, 0};                 /* bulk ep1out HS512 */
/* The REAL U1 three-pipe shape the existing matcher binds: control
 * interfaces 0/2/4 (CDC comm class2, ACM sub2, AT proto1) each with
 * a UNION naming data slave 1/3/5 (CDC data 0x0a) and one
 * interrupt endpoint, each data interface with HS bulk IN+OUT.
 * wTotalLength=156 = the exact served byte count. */
static const uint8_t USBDEV_CFG_XMM[]={
	9,2, 156,0, 6,1,0, 0x80,0xfa,          /* config, 6 intf */
	9,4, 0,0, 1, 2,2,1, 0,                 /* ctl0 comm, 1 ep */
	5,0x24,0x00,0x20,0x01,                 /* CDC header */
	5,0x24,0x06, 0,1,                      /* UNION master0 slave1 */
	7,5, 0x83,3, 16,0, 10,                 /* intr ep3in */
	9,4, 1,0, 2, 0x0a,0,0, 0,              /* data1, 2 ep */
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
	7,5, 0x04,2, 0,2, 0};                  /* bulk ep4out */
static const uint8_t USBDEV_DEV_BOOT[18]={
	18,1,0x00,0x02, 0,0,0, 64, 0x8b,0x05,0x41,0x00, 0x00,0x01,
	1,2,0, 1};
static const uint8_t USBDEV_CFG_BOOT[]={
	9,2, 32,0, 1,1,0, 0x80,0xfa,
	9,4, 0,0, 2, 255,0,0, 0,
	7,5, 0x81,2, 0,2, 0,
	7,5, 0x01,2, 0,2, 0};
static const uint8_t USBDEV_DEV_UNK[18]={
	18,1,0x00,0x02, 0,0,0, 64, 0x34,0x12,0x78,0x56, 0x00,0x01,
	0,0,0, 1};
static const uint8_t USBDEV_CFG_UNK[]={
	9,2, 25,0, 1,1,0, 0x80,0x32,
	9,4, 0,0, 1, 255,0,0, 0,
	7,5, 0x81,2, 0,2, 0};
static const uint8_t USBDEV_LANG[4]={4,3,0x09,0x04};
static const uint8_t USBDEV_PROD[]={10,3,'I','0','9','0','1','0','0','0'};

/* malformed sets */
static const uint8_t USBDEV_CFG_DUPEP[]={
	9,2, 39,0, 1,1,0, 0x80,0x32,
	9,4, 0,0, 3, 10,0,0, 0,
	7,5, 0x81,2, 0,2, 0,
	7,5, 0x81,2, 0,2, 0,                 /* duplicate ep1in */
	7,5, 0x01,2, 0,2, 0};
static const uint8_t USBDEV_CFG_ZEROMPs[]={
	9,2, 25,0, 1,1,0, 0x80,0x32,
	9,4, 0,0, 1, 10,0,0, 0,
	7,5, 0x81,2, 0,0, 0};                /* MPS=0 invalid */
static const uint8_t USBDEV_CFG_OVERRUN[]={
	9,2, 26,0, 1,1,0, 0x80,0x32,
	9,4, 0,0, 1, 10,0,0, 0,
	7,5, 0x81,2, 0,2, 0,
	7,5, 0x01,2, 0,2, 0};                /* wTotal=26 < actual 32 */
static const uint8_t USBDEV_CFG_ZEROLEN[]={
	9,2, 20,0, 1,1,0, 0x80,0x32,
	9,4, 0,0, 1, 10,0,0, 0,
	0,5};                                /* zero bLength element */
static const uint8_t USBDEV_CFG_NOINTF[]={
	9,2, 9,0, 0,1,0, 0x80,0x32};         /* declares 0 intf */
static const uint8_t USBDEV_DEV_SHORT[8]={8,1,0x00,0x02,0,0,0,64};

struct i9100_usbdev {
	struct i9100_ehci_model *m;
	unsigned elock;         /* enum serialization cell (NOT the
	                           EHCI core lock - a consumer lock is
	                           held across whole requests) */
	unsigned addr;          /* effective address (0 = default) */
	unsigned cfgd;          /* bConfigurationValue applied */
	const uint8_t *dev;unsigned dev_len;
	const uint8_t *cfg;unsigned cfg_len;
	const uint8_t *lang;unsigned lang_len;
	const uint8_t *prod;unsigned prod_len;
	int stall_req;          /* bRequest to STALL (-1 none) */
	int stall_idx;          /* descriptor index to STALL (-1) */
	unsigned nak_calls;     /* NAK the next N IN qTDs */
	unsigned ignore_addr;   /* never apply SET_ADDRESS */
	unsigned skip_delay;    /* delay source that does NOT advance
	                           the clock - the settle proof must
	                           fail, never silently pass */
	unsigned calls;         /* answer invocations */
	unsigned last_req;      /* last (bmRT<<8)|bRequest */
	unsigned cfg_setups;    /* SET_CONFIGURATION count */
	uint32_t req_log[64];   /* (devaddr<<8)|bRequest per IN qTD */
};

/* Served on every IN qTD: data IN for GET_DESCRIPTOR (may be short
 * per wLength) and the len==0 status IN for SET_ADDRESS/CONFIG.
 * Unknown requests and address mismatches are honest STALL/NAK. */
static int __attribute__((unused)) usbdev_answer(void *c,unsigned devaddr,
	const uint8_t *req8,uint8_t *dst,unsigned cap)
{
	struct i9100_usbdev *d=(struct i9100_usbdev *)c;
	const uint8_t *src=0;unsigned sl=0,wlen,n,type,idx;
	d->calls++;d->last_req=((unsigned)req8[0]<<8)|req8[1];
	if(d->calls<=64)
		d->req_log[d->calls-1]=(devaddr<<8)|req8[1];
	if(d->nak_calls){d->nak_calls--;return -2;}
	if(devaddr!=d->addr)return -2;  /* not our address */
	switch(req8[1]){
	case 6: /* GET_DESCRIPTOR */
		if(!cap)return 0;          /* status stage */
		type=req8[3];idx=req8[2];
		wlen=(unsigned)req8[6]|((unsigned)req8[7]<<8);
		if(d->stall_idx>=(int)0&&(int)type==d->stall_idx)
			return -1;
		if(type==1){src=d->dev;sl=d->dev_len;}
		else if(type==2){src=d->cfg;sl=d->cfg_len;}
		else if(type==3){src=idx?d->prod:d->lang;
			sl=idx?d->prod_len:d->lang_len;}
		if(!src||!sl)return -1;
		n=wlen<sl?wlen:sl;if(n>cap)n=cap;
		memcpy(dst,src,n);return (int)n;
	case 5: /* SET_ADDRESS - the status IN is this very call */
		if(!d->ignore_addr)d->addr=req8[2];
		return 0;
	case 9: /* SET_CONFIGURATION */
		d->cfgd=req8[2];d->cfg_setups++;
		return 0;
	case 1: /* CLEAR_FEATURE etc: bare ack */
		return 0;
	default:
		if(d->stall_req>=0&&(int)req8[1]==d->stall_req)return -1;
		return -1;
	}
}
static void __attribute__((unused)) usbdev_cold(struct i9100_usbdev *d,
	struct i9100_ehci_model *m)
{
	memset(d,0,sizeof(*d));d->m=m;
	d->stall_req=-1;d->stall_idx=-1;
	d->dev=USBDEV_DEV_NORMAL;d->dev_len=sizeof(USBDEV_DEV_NORMAL);
	d->cfg=USBDEV_CFG_NORMAL;d->cfg_len=sizeof(USBDEV_CFG_NORMAL);
	d->lang=USBDEV_LANG;d->lang_len=sizeof(USBDEV_LANG);
	d->prod=USBDEV_PROD;d->prod_len=sizeof(USBDEV_PROD);
	m->answer=usbdev_answer;m->answer_cookie=d;
}
/* enum io over the same EHCI model clock: the serialization cell
 * is the DEVICE's own - never the EHCI core lock (the consumer
 * holds it across whole requests that themselves lock the core). */
static int __attribute__((unused)) usbdev_elock(void *c)
{struct i9100_usbdev *d=(struct i9100_usbdev *)c;
	if(d->elock)return -1;d->elock=1;return 0;}
static void __attribute__((unused)) usbdev_eunlock(void *c)
{((struct i9100_usbdev *)c)->elock=0;}
static uint64_t __attribute__((unused)) usbdev_now(void *c)
{return ((struct i9100_usbdev *)c)->m->h.ns;}
static void __attribute__((unused)) usbdev_delay(void *c,unsigned us)
{
	struct i9100_usbdev *d=(struct i9100_usbdev *)c;
	if(!d->skip_delay)d->m->h.ns+=(uint64_t)us*1000U;
	ehci_tick(d->m);
}
static void __attribute__((unused)) usbdev_io_make(struct i9100_usb_enum_io *io,
	struct i9100_usbdev *d)
{
	memset(io,0,sizeof(*io));
	io->cookie=d;io->lock=usbdev_elock;io->unlock=usbdev_eunlock;
	io->now_ns=usbdev_now;io->delay_us=usbdev_delay;
}
#endif
