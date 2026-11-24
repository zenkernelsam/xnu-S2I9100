/* SPDX-License-Identifier: BSD-2-Clause */
/* GPIO2 shared common-lock gate: one kernel-lifetime common IOLock
 * decided exactly once per boot for the future co-serializing adapters
 * (two native parents and the SD2 direct setup path). Default OFF - the
 * module performs no MMIO, mapping, PMU or supply action and never
 * returns a replaceable opaque lock pointer.
 *
 * Boot-time decision (phase is a real atomic word, written only by
 * bounded __sync CAS under the global admission gate; every published
 * step pairs an explicit OSMemoryBarrier so the ARM weak-order model
 * sees the IOLock pointer before ON and the owner registration before
 * the next caller):
 *   NEW -> PREPARING -> ON        prepare(1) CAS in NEW only
 *                   \-> FAILED    common IOLockAlloc failed - terminal,
 *                                 never degrades to an unlocked path
 *   NEW -> LEGACY_OFF             prepare(0) or the first opt-in enter
 *                                 pins legacy for this whole boot
 *   PREPARING                     every enter returns BUSY and may not
 *                                 follow the legacy path
 *   LEGACY_OFF                    enter returns +1 legacy-bypass with
 *                                 zero allocation and zero io callbacks;
 *                                 it does NOT provide mutual exclusion
 *   ON                            prepare(1) is idempotent; prepare(0),
 *                                 lock teardown and lock release are
 *                                 rejected - ON is irreversible
 *
 * One global admission word gates every public entry from first
 * validation to last callback return: a call re-entered inside any
 * callback window (IOLockAlloc/IOLockTryLock/IOLockUnlock) returns BUSY
 * with no second callback and no byte written. A successful enter
 * KEEPS the admission reservation for the whole ticket lifetime, so
 * every other enter/prepare is BUSY until the ticket retires - the
 * hold is a serialization window, not a lock to contend. enter yields
 * a typed ticket: 0 guarded (common IOLock held and the ticket
 * registered as the live owner), +1 legacy-bypass, or a negative
 * error. A live owner occupies its whole ticket span - a new ticket
 * intersecting any byte of it is ARGUMENT - and stays registered
 * until the outer IOLockUnlock returned and its bytes were cleared;
 * no next owner can be published early. The owner and its thread_t
 * are published/revoked as atomic words (thread first on publish,
 * owner first on revoke): leave validates that registration before
 * any ticket byte, so caller-forged self/magic bytes or a live
 * wrong-thread call can never release someone else's lock, and the
 * legal owner never waits behind another caller's admission - it can
 * always feed a void-returning unlock. The ticket binds its own
 * address (self - a copied ticket can never validate),
 * current_thread, mode and ownership; the caller must zero it first
 * and use it on one thread until leave. IRQ-off or interrupt-context
 * rejects prepare/enter/leave with zero callbacks. Guarded contention
 * is a single bounded IOLockTryLock - no sleep, loop or retry, and a
 * BUSY waiter never steals the owner's hold or pollutes owner bytes.
 *
 * Adapter order contract (documented here, enforced by the adapters in
 * a later patch): a native parent acquires its private GPIO owner lock
 * first, then this common gate; release is the reverse order (common
 * first, private last). The SD2 setup path uses the common gate alone.
 * No caller may take a parent lock, A-lock or supply lock while holding
 * the common gate.
 *
 * Coverage: opting in does NOT prove any legacy writer is serialized -
 * production coverage stays UNKNOWN until the actual adapters land. */
#ifndef I9100_GPIO2_SHARED_H
#define I9100_GPIO2_SHARED_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum {
 I9100_GSH_ARGUMENT=-620,
 I9100_GSH_BUSY=-621,
 I9100_GSH_STATE=-622,
 I9100_GSH_IO=-623,
 I9100_GSH_UNKNOWN=-624
};
enum {
 I9100_GSH_NEW=0,
 I9100_GSH_PREPARING=1,
 I9100_GSH_LEGACY_OFF=2,
 I9100_GSH_ON=3,
 I9100_GSH_FAILED=4
};
enum {
 I9100_GSH_MODE_PARENT=1,   /* caller already holds its private owner lock */
 I9100_GSH_MODE_SD_ONLY=2   /* SD2 direct setup: common gate only */
};
struct i9100_gpio2_shared_ticket {
 struct i9100_gpio2_shared_ticket *self;
 void *thread;
 unsigned mode,participant;
 unsigned held,busy;
 uint32_t magic;
};
/* One-shot boot decision. enable>1 is ARGUMENT. IRQ-off/ISR rejects
 * with BUSY before any callback. Returns 0 when the decision is
 * accepted (including idempotent prepare(1) on ON and prepare(0) on
 * LEGACY_OFF), BUSY while a decision is in flight, STATE on FAILED and
 * for irreversible asks (enable after LEGACY_OFF, disable on ON). */
int i9100_gpio2_shared_prepare(unsigned enable);
/* Pure scalar phase snapshot - one aligned atomic-word read, no output
 * pointer and no callbacks. */
int i9100_gpio2_shared_state(void);
/* ticket must satisfy its real type align/exclusive-end span and must
 * not intersect the module control domain; it must be caller-zeroed
 * (a live ticket's magic is nonzero). mode must be a declared
 * I9100_GSH_MODE_*. Returns 0 guarded (ticket published, admission
 * kept for the whole hold), +1 legacy-bypass (ticket untouched, zero
 * callbacks), BUSY on PREPARING, while any ticket is held, contention
 * or IRQ-off/ISR, STATE on FAILED, ARGUMENT on bad spans, aliases,
 * unknown mode or a ticket already in use. */
int i9100_gpio2_shared_enter(struct i9100_gpio2_shared_ticket *ticket,
                            unsigned mode,unsigned participant);
/* Validates the live registration (atomic owner == ticket, atomic
 * owner_thread == caller) before any ticket byte is read, then the
 * live ticket (magic/self/held/calling thread) before the callback;
 * a ticket mid-unlock returns BUSY. The common lock is released
 * exactly once via IOLockUnlock and the ticket bytes are only
 * cleared after that callback returned - a re-entered leave during
 * the unlock can neither re-unlock nor tear the ticket. The legal
 * owner never competes for admission: only IRQ-off/ISR returns BUSY.
 * Returns ARGUMENT on stale, copied, wrong-thread, not-held or
 * aliased tickets. */
int i9100_gpio2_shared_leave(struct i9100_gpio2_shared_ticket *ticket);
#ifdef __cplusplus
}
#endif
#endif
