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
/* Production res for the HSIC host adapter (all callbacks real).  The
 * exported res borrows the HSIC actor under an exact export lease:
 * ONE live export at a time (a second export while live answers BUSY
 * and leaves the caller's still-live res UNTOUCHED), the exported res
 * pointer is the owner token, and every get/put/close runs through the
 * same atomic gate.  hsic_put() must hand back the exact exported res
 * - a wrong, copied or stale token is refused OWNER and cannot retire
 * someone else's borrow.  The provider refuses to close until the
 * export is retired.
 * Lifecycle contract (strictly caller-owned):
 *   hsic_res(get) -> hsic_host_native_open -> ... host teardown ...
 *   hsic_host_native_close -> hsic_put(retire) -> provider close.
 * A put while the host context still lives is a caller contract
 * violation: the res is borrowed state, so an early put retires the
 * export and makes the still-open host's callbacks foreign-owned.
 * The provider does not police host lifetime; integration notes must
 * document this ordering. */
int i9100_usb_phy_shared_native_hsic_res(i9100_usb_phy_shared_native *n,
	struct i9100_hsic_host_res *res);
int i9100_usb_phy_shared_native_hsic_put(i9100_usb_phy_shared_native *n,
	struct i9100_hsic_host_res *res);
/* CDC attach triple for the opt-in usbcdc registration.  Same export
 * rules: one live export, the caller's actor slot address is the owner
 * token, BUSY on repeat export or while closing - and a refused get
 * never writes the caller's txn/clk/actor outputs. */
int i9100_usb_phy_shared_native_cdc(i9100_usb_phy_shared_native *n,
	const struct i9100_usb_phy_ops **txn,
	const struct i9100_usb_phy_clock_ops **clk,void **actor);
/* Lifecycle hook pair to register with i9100_usb_phy_bind_hooks().  The
 * detached hook only REQUESTS retirement of the CDC export (serviced at
 * the next gated operation) so it can never dereference a freed
 * provider.  cdc_put() retires the export with the exact owner token. */
void i9100_usb_phy_shared_native_cdc_hooks(void (**attached)(void),
	void (**detached)(void));
int i9100_usb_phy_shared_native_cdc_put(i9100_usb_phy_shared_native *n,
	void **actor);
/* Optional read-only GIC/registry admission for the EHCI line:
 * 0 = quiet, >0 = busy/foreign, <0 = unreadable (the exact code is
 * propagated to the caller, never remapped).  Until bound, the res IRQ
 * admission answers NOT_READY instead of claiming silence.  Unbinding
 * (status == NULL) requires the binding cookie and is refused BUSY
 * while a borrower holds the line. */
int i9100_usb_phy_shared_native_irq_status(i9100_usb_phy_shared_native *n,
	int (*status)(void *cookie),void *cookie);
/* IRQ admission owner token: a borrower registers its exact token
 * (nonzero), a second borrower answers BUSY, and only the same token
 * may release it - a foreign put cannot clear another's hold.  The
 * borrower never gets write access to the IRQ line here. */
int i9100_usb_phy_shared_native_irq_borrow(i9100_usb_phy_shared_native *n,
	uintptr_t owner);
int i9100_usb_phy_shared_native_irq_unborrow(i9100_usb_phy_shared_native *n,
	uintptr_t owner);
struct i9100_usb_phy_root *i9100_usb_phy_shared_native_root(
	i9100_usb_phy_shared_native *n);
/* Close: refuses while the provider still has holds/transactions/
 * actors; on success releases map + parent hold. */
int i9100_usb_phy_shared_native_close(i9100_usb_phy_shared_native **n);
#ifdef __cplusplus
}
#endif
#endif
