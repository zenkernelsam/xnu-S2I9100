/* SPDX-License-Identifier: BSD-2-Clause */
/* Fake bulk-capable USB device for the EHCI packet engine: a bounded
 * per-(device,endpoint,direction) model - expected data-toggle,
 * halt flag, a canned IN byte queue and an OUT capture buffer.  It
 * answers through the facade's `answer`/`out_answer` hooks, decodes
 * the captured SETUP packet for CLEAR_FEATURE(ENDPOINT_HALT) (the
 * only standard request this model implements), and reports a real
 * data-toggle mismatch as a transaction error (-3), NAK as -2 and
 * STALL as -1 - exactly the hook protocol. */
#ifndef I9100_EHCI_BULK_FACADE_H
#define I9100_EHCI_BULK_FACADE_H
#include "i9100_ehci_host_facade.h"

#define USBDEV_MAX_EP 8
struct i9100_usbdev_bulk {
	struct i9100_ehci_model *m;
	unsigned devaddr;           /* effective device address */
	/* per (ep,dir): device-side truth the host must match */
	struct {
		unsigned valid;
		unsigned expect_dt;   /* toggle the device expects next */
		unsigned halt;        /* endpoint is halted */
		/* canned IN bytes (fifo the device returns) */
		uint8_t rx[4096];
		unsigned rx_len,rx_off;
		/* OUT capture: every ACKed packet appends here */
		uint8_t tx[8192];
		unsigned tx_len;
		unsigned packets;     /* ACKed packet count (dt parity) */
		unsigned nak;         /* NAK the next N packets */
	} ep[USBDEV_MAX_EP][2];
	unsigned clear_feat;        /* CLEAR_FEATURE requests seen */
	unsigned bad_setup;         /* setups it could not answer */
};

static __attribute__((unused)) void usbdev_bulk_init(
	struct i9100_usbdev_bulk *d,struct i9100_ehci_model *m,
	unsigned devaddr)
{
	memset(d,0,sizeof(*d));d->m=m;d->devaddr=devaddr;
}
static __attribute__((unused)) void usbdev_bulk_ep(
	struct i9100_usbdev_bulk *d,unsigned ep,unsigned dir)
{if(ep<USBDEV_MAX_EP)d->ep[ep][dir&1U].valid=1;}
/* Queue the device's next IN payload (copied). */
static __attribute__((unused)) void usbdev_bulk_rx_fill(
	struct i9100_usbdev_bulk *d,unsigned ep,const uint8_t *src,
	unsigned len)
{
	if(ep>=USBDEV_MAX_EP||len>sizeof(d->ep[ep][1].rx))return;
	memcpy(d->ep[ep][1].rx,src,len);
	d->ep[ep][1].rx_len=len;d->ep[ep][1].rx_off=0;
}
/* Device-side SETUP decode: CLEAR_FEATURE(ENDPOINT_HALT) is the one
 * request this model implements - it clears the endpoint's halt and
 * its own expected toggle (spec: clear-halt resets both sides to
 * DATA0).  It does NOT rewind the RX cursor: the spec resets pipe
 * state, not buffered data - bytes already ACKed are gone. */
static __attribute__((unused)) int usbdev_bulk_setup(
	struct i9100_usbdev_bulk *d,const uint8_t *req8)
{
	unsigned ep,dir;
	if(!req8)return -1;
	if(req8[0]==0x02&&req8[1]==0x01&&req8[6]==0&&req8[7]==0){
		d->clear_feat++;
		ep=req8[4]&0x0fU;dir=(req8[4]&0x80U)?1U:0U;
		if(ep<USBDEV_MAX_EP){
			d->ep[ep][dir].halt=0;
			d->ep[ep][dir].expect_dt=0;
		}
		return 0;
	}
	d->bad_setup++;return 0; /* answered, unimplemented */
}
/* IN packet supplier: returns bytes placed (may be 0 = ZLP, or <
 * cap = short), -1 STALL, -2 NAK, -3 data-toggle mismatch.  The
 * facade calls it once PER PACKET with the packet's real dt.
 * MODEL LIMIT: -3 is an injected transaction error used to prove
 * the host stops on wire-order violations - a real device would
 * silently re-send or drop a duplicate-DATA packet; duplicate-PID
 * and lost-ACK wire behaviours are NOT modelled. */
static __attribute__((unused)) int usbdev_bulk_in(void *cookie,
	unsigned devaddr,const uint8_t *req8,uint8_t *dst,unsigned cap)
{
	struct i9100_usbdev_bulk *d=(struct i9100_usbdev_bulk *)cookie;
	struct i9100_ehci_model *m=d->m;
	unsigned ep=m->act_ep,left,step;
	/* an EP0 token with a pending SETUP decodes it first; the
	 * control pipe's own status/data answers always ACK - this
	 * model tracks toggles on the bulk endpoints only */
	if(!ep){if(req8)usbdev_bulk_setup(d,req8);return 0;}
	if(devaddr!=d->devaddr||ep>=USBDEV_MAX_EP)return -1;
	if(d->ep[ep][1].nak){d->ep[ep][1].nak--;return -2;}
	if(d->ep[ep][1].halt)return -1;
	if(m->act_dt!=d->ep[ep][1].expect_dt)return -3;
	left=d->ep[ep][1].rx_len-d->ep[ep][1].rx_off;
	step=left<cap?left:cap;
	if(dst&&step)memcpy(dst,d->ep[ep][1].rx+d->ep[ep][1].rx_off,step);
	d->ep[ep][1].rx_off+=step;
	d->ep[ep][1].expect_dt^=1;
	d->ep[ep][1].packets++;
	return (int)step;
}
/* OUT packet sink: 0 ACK, -1 STALL, -2 NAK, -3 dt mismatch. */
static __attribute__((unused)) int usbdev_bulk_out(void *cookie,
	unsigned devaddr,const uint8_t *src,unsigned len)
{
	struct i9100_usbdev_bulk *d=(struct i9100_usbdev_bulk *)cookie;
	struct i9100_ehci_model *m=d->m;
	unsigned ep=m->act_ep;
	if(devaddr!=d->devaddr||ep>=USBDEV_MAX_EP)return -1;
	if(d->ep[ep][0].nak){d->ep[ep][0].nak--;return -2;}
	if(d->ep[ep][0].halt)return -1;
	if(m->act_dt!=d->ep[ep][0].expect_dt)return -3;
	if(src&&len&&d->ep[ep][0].tx_len+len<=sizeof(d->ep[ep][0].tx)){
		memcpy(d->ep[ep][0].tx+d->ep[ep][0].tx_len,src,len);
		d->ep[ep][0].tx_len+=len;
	}
	d->ep[ep][0].expect_dt^=1;
	d->ep[ep][0].packets++;
	return 0;
}
/* Wire both hooks onto the model. */
static __attribute__((unused)) void usbdev_bulk_attach(
	struct i9100_usbdev_bulk *d,struct i9100_ehci_model *m)
{
	m->answer=usbdev_bulk_in;m->answer_cookie=d;
	m->out_answer=usbdev_bulk_out;m->out_cookie=d;
}
#endif
