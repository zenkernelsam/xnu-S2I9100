/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_ALS_NATIVE_H
#define I9100_ALS_NATIVE_H
#include "i9100_peripheral_native.h"
#include "i9100_i2c_gpio_split.h"
#include "i9100_cm3663_bus.h"
#include "i9100_als_poll.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Non-ISR caller-serialized native ALS composition layer. One opaque
 * object composes the real chain parent hold -> gpio view export ->
 * split-bank bitbang -> CM3663 bus bridge -> ALS poll core, all on the
 * caller's thread with interrupts enabled. It never registers an
 * IOService/IOWorkLoop/IOTimer/IOUserClient, claims no IRQ, touches no
 * PS/vled/LED path and performs no auto-brightness - the caller drives
 * every sample with step(). enabled=1 create only allocates, takes the
 * parent hold, exports the public view and runs the three pure inits to
 * BOUND: zero GPIO, zero device bytes, zero start. A real-board
 * start(1) reaches the actual GPK2 claim and reports the reserved -204
 * composition honestly as FAULTED with the split/bridge/poll debts kept
 * for status/stop/destroy - never a constructor-faked READY.
 *
 * Extent discipline: every borrowed callback parent names only its own
 * complete field - the A-window serial cookie covers only the small
 * serial object (its opaque IOLock is a member pointer, never an
 * extent parent), the exported bridge io declares only the complete
 * bridge field, and the split broker/io/cookie extents are the public
 * view's exact whole-c extents. The opaque context is never sized or
 * probed by this TU; status.parent_children is always
 * I9100_ALSN_UNKNOWN because a private field cannot be read here.
 *
 * Shutdown is fixed-order and never force-frees: poll_stop (whenever
 * the owned poll is not yet closed, regardless of sched_on) ->
 * bus_close -> split close/destroy -> poll_destroy -> no callbacks ->
 * hold_put -> lock free -> IOFree -> *owner=0. A failed stage STOPS the
 * chain there - the parent hold and the A lock are released only after
 * every protocol debt is actually settled, so a retried destroy resumes
 * at the failed stage and never runs downstream of a surviving debt.
 * A failure keeps the object, its phase, first cleanup receipt (sticky,
 * never overwritten) and *owner; a negative result is never
 * re-published as success and a debt is never silently dropped. */
#define I9100_ALS_NATIVE_SCHEMA 0x414c534eU /* "ALSN" */
#define I9100_ALSN_UNKNOWN    0xffffffffU  /* private value, not readable here */
enum i9100_als_native_error { I9100_ALSN_ARGUMENT=-580, I9100_ALSN_BUSY=-581,
 I9100_ALSN_STATE=-582, I9100_ALSN_IO=-583, I9100_ALSN_CLOSED=-584,
 I9100_ALSN_DISABLED=-585, I9100_ALSN_EXHAUSTED=-586 };
enum i9100_als_native_state { I9100_ALSN_S_UNBOUND=0, I9100_ALSN_S_BOUND=1,
 I9100_ALSN_S_RUNNING=2, I9100_ALSN_S_FAULTED=3, I9100_ALSN_S_CLOSED=4 };
enum i9100_als_native_phase { I9100_ALSN_P_NONE=0, I9100_ALSN_P_ALLOC=1,
 I9100_ALSN_P_HOLD=2, I9100_ALSN_P_VIEW=3, I9100_ALSN_P_LOCK=4,
 I9100_ALSN_P_SPLIT=5, I9100_ALSN_P_BUS=6, I9100_ALSN_P_POLL=7,
 I9100_ALSN_P_BOUND=8, I9100_ALSN_P_RUNNING=9 };
struct i9100_als_native_config {
 uint32_t schema;                     /* must be I9100_ALS_NATIVE_SCHEMA */
 struct i9100_i2c_split_pins pins;    /* board wiring, e.g. GPK2.2/GPK3.2 */
 uint32_t half_us,poll_bound;
 uint64_t stretch_ns,transfer_ns;     /* explicit bounded timing numbers */
 struct i9100_cm3663_profile profile; /* I9100_CM3663_U1_PROFILE only */
 struct i9100_als_poll_config poll;
};
struct i9100_als_native_status {
 uint32_t state,phase,busy,hold_owned,parent_children; /* children=UNKNOWN */
 struct i9100_i2c_split_status split;
 struct i9100_cm3663_bus_status bus;
 struct i9100_als_poll_status poll;
 int32_t  last_error,cleanup_error;
};
struct i9100_als_native;
/* create: enabled=0 -> DISABLED, zero allocation/hold/MMIO, *out
 * untouched. enabled=1 validates everything purely AND proves the
 * out/cfg spans lie outside the real parent domain (preflight against
 * the native TU's true sizeof) BEFORE any allocation or hold can create
 * debt - an illegal alias returns ARGUMENT with zero hold, zero
 * allocation and the parent's bytes untouched. out must be a valid
 * independent pointer whose target is NULL. A cleanup-pending object is
 * then always published FAULTED and reachable; it is only usable with
 * status/stop/destroy. */
int i9100_als_native_create(int enabled,struct i9100_peripheral_native *,
      const struct i9100_als_native_config *,struct i9100_als_native **);
/* start: enabled must be 1 (0 -> DISABLED after the same gates, zero
 * IO). BOUND -> poll_start: success RUNNING, any failure FAULTED with
 * real debts kept. FAULTED/CLOSED cannot revive. */
int i9100_als_native_start(struct i9100_als_native *,int enabled);
/* step: RUNNING only -> one real poll step. PENDING maps to success 0
 * (bounded no-op), poll BUSY -> BUSY, IO/STALL/clock -> FAULTED. */
int i9100_als_native_step(struct i9100_als_native *);
/* read/status: span/align/end/alias checks cover the object, the view's
 * whole-c extent and outputs before any call; an invalid input leaves
 * output and queue bytes unchanged. status snapshots sub-statuses into
 * a local copy first, so a failure never touches caller bytes. */
int i9100_als_native_read(struct i9100_als_native *,
      struct i9100_cm3663_sample *,uint32_t capacity,uint32_t *received);
int i9100_als_native_status(struct i9100_als_native *,
      struct i9100_als_native_status *);
/* stop: BOUND/RUNNING/FAULTED all run schedule-off + one real poll
 * close -> CLOSED (never back to BOUND); a failure keeps the actual
 * debt and first cleanup receipt. CLOSED is idempotent 0. */
int i9100_als_native_stop(struct i9100_als_native *);
/* destroy(owner**): owner itself must be a naturally aligned,
 * non-wrapping live slot before *owner is read; *owner NULL, an
 * owner inside the object or inside the exported parent domain ->
 * ARGUMENT with no callback, no output and no queue/object change.
 * Runs the fixed teardown; every incomplete stage is attempted at most
 * once per call. Success frees and clears *owner; failure keeps
 * n/phase/debts and *owner. */
int i9100_als_native_destroy(struct i9100_als_native **);
#ifdef __cplusplus
}
#endif
#endif
