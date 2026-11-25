/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_PERIPHERAL_PARENT_BOOT_H
#define I9100_PERIPHERAL_PARENT_BOOT_H
struct i9100_peripheral_native;
#ifdef __cplusplus
extern "C" {
#endif
/* Kernel-lifetime parent bootstrap API (the R123 unapplied delta
 * patch's default-OFF provider). This is an OPT-IN, currently
 * UNAPPLIED contract: it is declared for the fourth unapplied delta
 * patch and the unapplied PE integration patch, has no production
 * caller yet, and this header alone authorizes nothing.
 *
 * i9100_peripheral_parent_bootstrap is the ONLY path that may
 * publish the single-authority native parent as a kernel-lifetime
 * object. It requires the explicit i9100parent=1 boot arg AND the
 * strict shared=1/single=1 decision with the real GPIO2 gate ON; a
 * missing or 0 i9100parent is a plain DISABLED no-op with zero
 * allocations, zero prepare and zero MMIO - never a silent default
 * ON, and never a lockless fallback.
 *
 * The indestructibility qualification is established BEFORE the
 * owner is ever published: under the same FREE->CREATING atomic
 * reservation as a normal create, and only after every allocation,
 * lock, map and gate init succeeded, the bootstrap winner takes a
 * REAL permanent typed hold (children debt) into a kernel-private
 * cell that is never exposed and can never be returned through
 * i9100_peripheral_parent_release, then atomically publishes the
 * owner. A root-pinned parent therefore keeps children>=1 forever:
 * every legal destroy, including a caller holding the owner alias,
 * meets BUSY; there is no unload and no force-free path.
 *
 * Concurrency and reentry take exactly one winner: a concurrent
 * create/destroy/borrow/bootstrap meets BUSY, a construction
 * rollback leaves no pin and no map debt, and a repeated identical
 * legal bootstrap is idempotent - it returns the already-acquired
 * same parent, never a second instance. A parent published by a
 * normal (non-bootstrap) create is never retrofitted: bootstrap on
 * an unpinned LIVE owner returns BUSY. A deterministic FAILED
 * decision record rejects future bootstraps but never erases the
 * authority lifecycle of an already registered owner.
 *
 * `out` is optional: NULL still performs the bootstrap; a provided
 * slot receives the registered owner pointer and is qualified before
 * its first dereference (alignment, exclusive end, no control-cell
 * alias, no parent-domain overlap, must be empty). This function
 * allocates/maps/parses boot args on the construction path only;
 * it is not a GPIO pin claim, not a second broker and not a verified
 * bool self-authorization - reserved banks and coverage UNKNOWN are
 * unchanged. */
int i9100_peripheral_parent_bootstrap(struct i9100_peripheral_native **out);
#ifdef __cplusplus
}
#endif
#endif
