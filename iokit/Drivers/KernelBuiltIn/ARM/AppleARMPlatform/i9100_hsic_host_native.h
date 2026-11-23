/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_HSIC_HOST_NATIVE_H
#define I9100_HSIC_HOST_NATIVE_H
#include "i9100_hsic_host.h"
#include "i9100_peripheral_native.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct i9100_hsic_host_native i9100_hsic_host_native;
/* Optional caller-supplied map windows; NULL means the adapter owns four
 * private physical maps (EHCI/PHY/PMU/GPIO2) itself.  Tests inject
 * memory-backed windows through this seam. */
struct i9100_hsic_host_maps {
	void *ehci,*phy,*pmu,*gpio2;
};
/* Explicit resource set for the adapter: shared-domain provider lease,
 * the CMU usbhost gate (EHCI), the usbotg PHY-access clock (shared PHY
 * register file - on 4210 the vendor exynos_usb_phy_clock_enable() uses
 * usbotg; it is shared with the CDC device path, a refcount-style lease
 * not exclusive ownership) and the IRQ-owner probe.  Production wiring
 * is deferred - the parent gate table has neither entry yet - so a NULL
 * res or missing members leaves the object open/observe-only with
 * enable() honestly reporting NOT_READY.  All callbacks follow the 0 =
 * success convention (clock_check/phy_check 0 = gate held and on,
 * irq_in_use 0 = no borrower).  `cookie` is handed to the usbhost/irq
 * callbacks, `phy_cookie` to the usbotg PHY-access clock callbacks,
 * `shared_cookie` to the provider ops. */
struct i9100_hsic_host_res {
	const struct i9100_hsic_shared_ops *shared; void *shared_cookie;
	int (*clock_acquire)(void *); int (*clock_check)(void *);
	int (*clock_release)(void *);
	int (*irq_in_use)(void *);
	void *cookie;
	int (*phy_acquire)(void *); int (*phy_check)(void *);
	int (*phy_release)(void *);
	/* phy_refs: usbotg-domain refs held by OTHER actors - the real
	 * "peer device running" fact the common CLKSEL admission needs. */
	int (*phy_refs)(void *);
	void *phy_cookie;
};
int i9100_hsic_host_native_open(int enabled,i9100_peripheral_native *parent,
	int verified,const struct i9100_hsic_host_maps *maps,
	const struct i9100_hsic_host_res *res,
	i9100_hsic_host_native **out);
int i9100_hsic_host_native_enable(i9100_hsic_host_native *);
int i9100_hsic_host_native_status(i9100_hsic_host_native *,
	struct i9100_hsic_host_status *);
int i9100_hsic_host_native_close(i9100_hsic_host_native **);
/* Borrow the embedded core object for a child module (the EHCI
 * schedule owner).  The returned pointer is valid while the native
 * object is reserved; the child must close before this object does -
 * the core itself refuses close() while a child is registered. */
struct i9100_hsic_host *i9100_hsic_host_native_core(i9100_hsic_host_native *);
/* Single controller, default OFF, opt-in only.  A live parent hold is kept
 * for the whole lifetime.  Resources arrive through `res`: with no
 * provider or no clock gate the object still opens (map/read-only) but
 * enable() reports NOT_READY and performs zero writes and zero
 * gated-domain reads.  Close proves the EHCI is HCHalted with
 * RUN/RESET/ASE/PSE cleared, ASYNC/PERIODIC status silent and no IRQ
 * owner borrowed, then restores every field it modified before
 * releasing shared power and both clock leases; a failed close retains
 * all resources for an explicit same-owner retry, and once the shared
 * domain is drained a retry only finishes the lease/clock handback -
 * it never re-qualifies the powered-down HC/PHY.  No IRQ arming, no
 * EHCI schedule run, no qH/qTD, no enumeration, no modem traffic. */
#ifdef __cplusplus
}
#endif
#endif
