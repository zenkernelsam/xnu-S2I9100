/* SPDX-License-Identifier: BSD-2-Clause */
/* Test facade for the SIPC4 transport: reuses the combined
 * enumeration+bulk fake USB device (EP0 answers enumeration, the
 * real cached XMM endpoints answer bulk) and adds a separate
 * serialization cell for the transport - three lock domains
 * (transport -> broker -> enum/ehci) stay distinct. */
#ifndef I9100_SIPC4_TRANSPORT_FACADE_H
#define I9100_SIPC4_TRANSPORT_FACADE_H
#include "i9100_sipc4_transport.h"
#include "i9100_usb_device_broker_facade.h"

struct i9100_s4t_link {
	struct i9100_usbdev_combo *c;
	unsigned block;               /* transport serialization cell */
};
static int s4t_block(void *p)
{struct i9100_s4t_link *l=(struct i9100_s4t_link *)p;
	if(l->block)return -1;l->block=1;return 0;}
static void s4t_bunlock(void *p)
{((struct i9100_s4t_link *)p)->block=0;}
static __attribute__((unused)) void s4t_io_make(
	struct i9100_sipc4_transport_io *io,struct i9100_s4t_link *l)
{
	memset(io,0,sizeof(*io));
	io->cookie=l;io->lock=s4t_block;io->unlock=s4t_bunlock;
}
#endif
