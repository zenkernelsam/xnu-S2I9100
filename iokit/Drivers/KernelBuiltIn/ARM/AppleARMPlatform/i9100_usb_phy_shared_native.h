/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_USB_PHY_SHARED_NATIVE_H
#define I9100_USB_PHY_SHARED_NATIVE_H
/* Native adapter for the shared USB-PHY provider: holds a real parent
 * reference, maps the Exynos4210 CMU block 0x10030000 itself and drives
 * ONLY the two FSYS gate bits (bit12 usbhost / bit13 usbotg) through
 * RMW readback - every other CMU bit is preserved exactly, including
 * firmware-inherited gate state which is sampled by the provider core
 * and restored on the last clock-lease release.  One IOLock supplies
 * the try-lock; mach_absolute_time supplies the clock.  The adapter
 * owns one provider root plus the two registered participant actors
 * (CDC + HSIC) and hands out production callbacks:
 *  - i9100_usb_phy_shared_native_hsic_res() fills a complete
 *    i9100_hsic_host_res (shared provider ops bridged to the HSIC lease
 *    ABI, usbhost gate, usbotg PHY-access clock, IRQ read-only
 *    admission) so the host path is a real bound participant, not a
 *    model.
 *  - i9100_usb_phy_shared_native_cdc() returns the CDC attach triple
 *    (txn ops, clock ops, actor) for the opt-in usbcdc registration.
 * Claimed gates are only the ones actually needed; a failed open/close
 * retains maps+parent; a write failure keeps ownership until the same
 * owner cleans up; the ordinary parent public manager ABI is
 * untouched.  usbotg is never turned off merely because HSIC closes -
 * the CDC hold keeps it alive. */
#include "i9100_usb_phy_shared.h"
#include "i9100_hsic_host_native.h"
#include "i9100_peripheral_native.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct i9100_usb_phy_shared_native i9100_usb_phy_shared_native;
/* Optional injected CMU window for tests; NULL maps the real block. */
int i9100_usb_phy_shared_native_open(int enabled,
	i9100_peripheral_native *parent,int verified,void *cmu_window,
	i9100_usb_phy_shared_native **out);
/* Production res for the HSIC host adapter (all callbacks real). */
void i9100_usb_phy_shared_native_hsic_res(i9100_usb_phy_shared_native *n,
	struct i9100_hsic_host_res *res);
/* CDC attach triple for the opt-in usbcdc registration. */
void i9100_usb_phy_shared_native_cdc(i9100_usb_phy_shared_native *n,
	const struct i9100_usb_phy_ops **txn,
	const struct i9100_usb_phy_clock_ops **clk,void **actor);
/* IRQ-owner read-only admission for the HSIC barrier: 0 = no borrower.
 * External binders record borrowers via irq_borrow (they never get
 * write access to the IRQ line here). */
void i9100_usb_phy_shared_native_irq_borrow(i9100_usb_phy_shared_native *n,
	int borrowed);
struct i9100_usb_phy_root *i9100_usb_phy_shared_native_root(
	i9100_usb_phy_shared_native *n);
/* Close: refuses while the provider still has holds/transactions/
 * actors; on success releases map + parent hold. */
int i9100_usb_phy_shared_native_close(i9100_usb_phy_shared_native **n);
#ifdef __cplusplus
}
#endif
#endif
