/* SPDX-License-Identifier: BSD-2-Clause */
/* Combined fake USB device for the device-broker tests: ONE
 * physical port carries the enumeration-answer device on EP0 AND
 * the bulk endpoint model on the six data endpoints.  The model's
 * act_ep selects which engine answers - EP0 always goes to the
 * enumeration device (with the bulk device's SETUP decoder still
 * watching CLEAR_FEATURE), data endpoints go to the bulk model. */
#ifndef I9100_USB_DEVICE_BROKER_FACADE_H
#define I9100_USB_DEVICE_BROKER_FACADE_H
#include "i9100_usb_device_broker.h"
#include "i9100_usb_enumeration_facade.h"
#include "i9100_ehci_bulk_facade.h"

struct i9100_usbdev_combo {
	struct i9100_usbdev ed;       /* EP0: descriptors/enum answers */
	struct i9100_usbdev_bulk bd;  /* EPn: bulk endpoints + CLR */
	struct i9100_ehci_model *m;
	unsigned block;               /* broker serialization cell */
};
static __attribute__((unused)) int combo_answer(void *c,
	unsigned devaddr,const uint8_t *req8,uint8_t *dst,unsigned cap)
{
	struct i9100_usbdev_combo *d=(struct i9100_usbdev_combo *)c;
	if(!d->m->act_ep){
		/* EP0: let the bulk decoder see CLEAR_FEATURE, then
		 * the enumeration device answers the real request. */
		if(req8)usbdev_bulk_setup(&d->bd,req8);
		return usbdev_answer(&d->ed,devaddr,req8,dst,cap);
	}
	return usbdev_bulk_in(&d->bd,devaddr,req8,dst,cap);
}
static __attribute__((unused)) int combo_out(void *c,
	unsigned devaddr,const uint8_t *src,unsigned len)
{
	struct i9100_usbdev_combo *d=(struct i9100_usbdev_combo *)c;
	if(!d->m->act_ep)return 0;    /* EP0 status/data OUT: ack */
	return usbdev_bulk_out(&d->bd,devaddr,src,len);
}
static __attribute__((unused)) void combo_cold(
	struct i9100_usbdev_combo *d,struct i9100_ehci_model *m)
{
	memset(d,0,sizeof(*d));d->m=m;
	usbdev_cold(&d->ed,m);
	usbdev_bulk_init(&d->bd,m,6); /* bound post-enum address */
	m->answer=combo_answer;m->answer_cookie=d;
	m->out_answer=combo_out;m->out_cookie=d;
}
/* broker io over the same EHCI model clock: its own cell - the
 * enum consumer lock and the broker lock are separate domains. */
static int __attribute__((unused)) combo_block(void *c)
{struct i9100_usbdev_combo *d=(struct i9100_usbdev_combo *)c;
	if(d->block)return -1;d->block=1;return 0;}
static void __attribute__((unused)) combo_bunlock(void *c)
{((struct i9100_usbdev_combo *)c)->block=0;}
static uint64_t __attribute__((unused)) combo_now(void *c)
{return ((struct i9100_usbdev_combo *)c)->m->h.ns;}
static void __attribute__((unused)) combo_delay(void *c,unsigned us)
{
	struct i9100_usbdev_combo *d=(struct i9100_usbdev_combo *)c;
	d->m->h.ns+=(uint64_t)us*1000U;
	ehci_tick(d->m);
}
static void __attribute__((unused)) combo_bio_make(
	struct i9100_usb_broker_io *io,struct i9100_usbdev_combo *d)
{
	memset(io,0,sizeof(*io));
	io->cookie=d;io->lock=combo_block;io->unlock=combo_bunlock;
	io->now_ns=combo_now;io->delay_us=combo_delay;
}
#endif
