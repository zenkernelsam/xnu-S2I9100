/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_PERIPHERAL_PARENT_H
#define I9100_PERIPHERAL_PARENT_H
#include "i9100_peripheral_native.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Safe-borrow API for the single-authority native parent (the
 * R119 unapplied delta patch's atomic owner reservation). This is an
 * OPT-IN, currently UNAPPLIED, default-OFF contract: it is declared
 * for the third unapplied delta patch and has no production caller
 * and no self-registration path yet - a boot-gated provider
 * bootstrap is a separate later decision, and this header alone
 * authorizes nothing.
 *
 * i9100_peripheral_parent_borrow performs the global owner lookup
 * under a REAL lifecycle interlock: before the owner pointee is ever
 * dereferenced it CASes the authority reservation LIVE->BORROWING, so
 * a racing create/destroy/borrow sees a plain BUSY with zero
 * callbacks and zero object touches. Only the window winner then
 * reads the registered owner and runs the REAL
 * i9100_peripheral_native_hold_get, which makes the typed children
 * debt visible before the window returns to LIVE - the debt is
 * therefore registered strictly before any destroy can re-inspect
 * liveness. A hold_get failure rolls back to LIVE with no debt and
 * the output untouched.
 *
 * Result contract: no authority (FREE/OFF/LEGACY) -> I9100_GPIO_OWNER;
 * reservation held (CREATING/BORROWING/RETIRING) -> I9100_GPIO_BUSY;
 * hold_get exhausted -> its real error with the window restored;
 * argument violations -> I9100_GPIO_ARGUMENT with output bytes
 * unchanged. A FAILED config record never demotes an actually-LIVE
 * owner (F11): borrow still works there.
 *
 * i9100_peripheral_parent_release is the matching return: it runs
 * the REAL hold_put after the same output qualification and never
 * treats a copy/misalignment/double return or IRQ-off/ISR call as a
 * successful drop; the owned debt is preserved on every error.
 *
 * The existing i9100_peripheral_native_hold_get/hold_put stay the
 * caller-serialized primitive contract for code that already owns
 * the parent pointer; only the global lookup gains the destroy-race
 * interlock here. Neither function allocates, maps, parses boot args
 * or touches MMIO, and neither is a GPIO pin claim or a verified
 * self-authorization - reserved banks and coverage UNKNOWN are
 * unchanged. */
int i9100_peripheral_parent_borrow(struct i9100_native_parent_hold *);
int i9100_peripheral_parent_release(struct i9100_native_parent_hold *);
#ifdef __cplusplus
}
#endif
#endif
