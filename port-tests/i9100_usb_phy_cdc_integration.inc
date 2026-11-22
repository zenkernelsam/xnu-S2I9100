/* Shared USB-PHY domain integration for the CDC device path.
 * Inserted into pexpert/arm/i9100_usbcdc.c by the (unapplied)
 * i9100_hsic_shared_integration.patch - an OPT-IN binding: until
 * i9100_usb_phy_attach() is called with the real provider's participant
 * ops + registered CDC actor, every helper degrades to "unbound" and
 * the device path keeps its unconditional behaviour.
 *
 * Semantics against the REAL provider (i9100_usb_phy_shared.c):
 *  - claim/validate/release are try-only; this code is reachable from
 *    MCT/IRQ-adjacent contexts, so a refused claim NEVER sleeps, never
 *    waits on a lock and never spins - it bumps the externally visible
 *    i9100_usb_phy_deferred counter and the caller retries through the
 *    existing bounded MCT/progress path.
 *  - A logical transaction spans the whole shared-write sequence:
 *    grant -> per-write admission -> last shared write all run under
 *    the SAME held lease; only then is mode/config allowed to advance.
 *  - Detach first blocks new users, then reports BUSY while any
 *    in-flight user holds the domain; it never frees a live root. */
#ifdef I9100_PHY_TEST_MODEL
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_usb_phy_shared.h"
#else
#include "../../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_usb_phy_shared.h"
#endif

static const struct i9100_usb_phy_ops *i9100_usb_phy_txn;
static const struct i9100_usb_phy_clock_ops *i9100_usb_phy_clk;
static void *i9100_usb_phy_actor;                 /* registered CDC actor */
static struct i9100_usb_phy_lease i9100_usb_phy_cdc_lease;
unsigned i9100_usb_phy_deferred;                  /* visible defer count */
static unsigned i9100_usb_phy_closing,i9100_usb_phy_users;
static unsigned i9100_usb_phy_otg_held;

/* Opt-in registration performed by platform glue once the shared
 * provider root + a CDC actor exist.  All three handles are required;
 * a partial attach is refused and leaves the path unbound. */
int i9100_usb_phy_attach(const struct i9100_usb_phy_ops *txn,
	const struct i9100_usb_phy_clock_ops *clk,void *actor)
{
	if(i9100_usb_phy_actor)return I9100_HSIC_BUSY;
	if(!txn||!txn->claim||!txn->validate||!txn->release||
		!clk||!clk->acquire||!clk->check||!clk->release||!actor)
		return I9100_HSIC_ARGUMENT;
	i9100_usb_phy_txn=txn;i9100_usb_phy_clk=clk;
	i9100_usb_phy_actor=actor;
	return 0;
}

/* Detach: block new users immediately; BUSY while any transaction is
 * in flight (the caller retries from its bounded loop); only when all
 * users retired does the binding drop - the provider root object stays
 * owned by its registrar, never freed here. */
int i9100_usb_phy_detach(void)
{
	i9100_usb_phy_closing=1;
	if(i9100_usb_phy_users||i9100_usb_phy_otg_held)
		return I9100_HSIC_BUSY;
	i9100_usb_phy_actor=0;i9100_usb_phy_txn=0;i9100_usb_phy_clk=0;
	i9100_usb_phy_closing=0;
	return 0;
}

/* Begin a shared-domain transaction: clock lease first (the usbotg
 * access clock is what makes the shared PHY file reachable), then the
 * serializing claim into the long-lived CDC slot.  Any refusal unwinds
 * what was taken and returns the provider's code; BUSY means "retry
 * later", OWNER means a stale/foreign lease - both are real status,
 * never hidden by the void caller. */
static int i9100_usb_shared_begin(void)
{
	int e;
	if(!i9100_usb_phy_actor||i9100_usb_phy_closing)return 0;
	if(i9100_usb_phy_users>=0xffffU)return I9100_HSIC_BUSY;
	i9100_usb_phy_users++;
	e=i9100_usb_phy_clk->acquire(i9100_usb_phy_actor,I9100_UPHY_CLK_USBOTG);
	if(e)goto out;
	i9100_usb_phy_otg_held=1;
	e=i9100_usb_phy_clk->check(i9100_usb_phy_actor,I9100_UPHY_CLK_USBOTG);
	if(e)goto out_clk;
	e=i9100_usb_phy_txn->claim(i9100_usb_phy_actor,&i9100_usb_phy_cdc_lease);
	if(e)goto out_clk;
	return 0;
out_clk:
	i9100_usb_phy_clk->release(i9100_usb_phy_actor,I9100_UPHY_CLK_USBOTG);
	i9100_usb_phy_otg_held=0;
out:
	i9100_usb_phy_users--;
	return e;
}

/* End the transaction in reverse order: lease first (stop shared IO),
 * then the clock lease.  A release refusal keeps the held object live
 * for a later same-owner retry - the caller reports it, we keep the
 * real qualification state instead of dropping the lease silently. */
static int i9100_usb_shared_end(void)
{
	int e=0;
	if(i9100_usb_phy_cdc_lease.active&&i9100_usb_phy_actor)
		e=i9100_usb_phy_txn->release(i9100_usb_phy_actor,
			&i9100_usb_phy_cdc_lease);
	if(i9100_usb_phy_otg_held){
		int ce=i9100_usb_phy_clk->release(i9100_usb_phy_actor,
			I9100_UPHY_CLK_USBOTG);
		if(!ce)i9100_usb_phy_otg_held=0;else if(!e)e=ce;
	}
	if(i9100_usb_phy_users)i9100_usb_phy_users--;
	return e;
}
