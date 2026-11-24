/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_CM3663_H
#define I9100_CM3663_H
#include "i9100_peripheral_io.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Default-OFF CM3663 ALS-only protocol core for the U1 source profile.
 * The physical chip on this device is UNKNOWN: the profile is an explicit
 * request to run the vendor CM3663 wire protocol, never a successful
 * identity probe - the part has no WHO_AM_I/identity register and this
 * module does not scan. DECLARED/open means a protocol session exists,
 * not that a CM3663 answered.
 *
 * ALS-only scope: no vled/proximity power, no PS_THD/PS_CMD/PS_DATA access,
 * no IRQ/GPX claim or wake, no brightness/blackout/HID wiring. This module
 * only guarantees it adds no PS/LED actions itself; it cannot claim any
 * pre-existing PS/LED state is off.
 *
 * Raw 8-bit register ids carry the R/W bit; the wire 7-bit is raw>>1.
 * ALS reads are single-byte bare reads LSB(7-bit 0x11) then MSB(0x10) in
 * one claim window; there is no register-prefix/write-read sub-address.
 * Caller owns the live struct and serializes all entry points on one
 * process thread; i9100_cm3663_sample is not ISR-safe. Every callback is
 * bounded; a callback that hangs is outside this layer's guarantee.
 * Callbacks are invoked on the caller's thread and must never
 * synchronously reenter this module: callbacks fired inside a
 * claim-held bus window (transfer, owner_check, owner_release, and the
 * claim/release pair framing it) would try to take the already-held
 * bus lock. Every public entry still raises a busy flag before its
 * first external callback, so any such reentry is deflected - a nested
 * enable/sample/close returns I9100_CM3663_BUSY without touching state
 * and i9100_cm3663_status returns BUSY during an in-flight operation
 * instead of a torn snapshot. BUSY is a guard, not a contract the
 * caller may rely on for recursion.
 * Published data is raw16 plus the uncalibrated vendor estimate raw*5 -
 * never a calibrated lux.
 *
 * Owner contract: owner_check is called ONLY inside a claim-held bus
 * window and only the canonical value 1 qualifies this module for a
 * transfer; 0, negative or any other value means not qualified - zero
 * new I/O, owner_release is never invoked on a foreign owner, and the
 * module keeps its owner debt in CLEANUP_PENDING until a later close
 * verifies qualification again.
 *
 * Parent extent: callers that share a context object with other state
 * declare it via parent_base/parent_bytes (the byte range containing
 * cookie, void* aligned, non-wrapping). Output pointers overlapping the
 * device OR the declared parent range are rejected before any typed
 * read or callback. cookie==NULL requires both fields zero. */
#define I9100_CM3663_SCHEMA 0x434d3336U
#define I9100_CM3663_U1_PROFILE 1U
enum i9100_cm3663_error {I9100_CM3663_ARGUMENT=-560,I9100_CM3663_DISABLED=-561,
 I9100_CM3663_BUSY=-562,I9100_CM3663_IO=-563,I9100_CM3663_CLOCK=-564,
 I9100_CM3663_PENDING=-565,I9100_CM3663_STATE=-566,I9100_CM3663_OVERFLOW=-567};
enum i9100_cm3663_state {I9100_CM3663_OFF=0,I9100_CM3663_RUNNING=1,
 I9100_CM3663_FAULT=2,I9100_CM3663_CLEANUP_PENDING=3,I9100_CM3663_CLOSED=4};
#define I9100_CM3663_SAMPLE_VALID 1U
struct i9100_cm3663_io {
 void *cookie;
 int (*transfer)(void *,const struct i9100_i2c_message *,unsigned,unsigned *completed);
 int (*claim)(void *); void (*release)(void *); /* bus window mutex; no recursion */
 uint64_t (*now_ns)(void *); int (*delay_us)(void *,uint32_t);
 int (*owner_acquire)(void *); /* 0=parent bus owner granted */
 int (*owner_release)(void *); /* 0=returned; nonzero keeps this module's debt */
 int (*owner_check)(void *); /* claim window only; canonical 1=qualified */
 uintptr_t parent_base;    /* caller-declared extent covering cookie */
 uint32_t parent_bytes;    /* 0/0 only when cookie is NULL */
};
struct i9100_cm3663_profile { uint32_t schema,variant; };
struct i9100_cm3663_sample {
 uint64_t timestamp_ns;
 uint32_t sequence,status;
 uint16_t raw16; uint32_t vendor_estimate; /* raw16*5, uncalibrated */
};
struct i9100_cm3663_status {
 uint32_t state,enabled,owner,sequence,samples,faults,transactions,frozen,closed;
 int32_t last_error;       /* first operational failure, preserved */
 int32_t cleanup_error;    /* latest cleanup/debt failure, separate */
};
struct i9100_cm3663 {
 struct i9100_cm3663_io io;
 struct i9100_cm3663_profile profile;
 uint64_t last_now,next_deadline;
 uint32_t initialized,state,enabled,owner,sequence,samples,faults,
          transactions,frozen,busy,closed;
 int32_t last_error,cleanup_error;
};
int i9100_cm3663_init(struct i9100_cm3663 *,const struct i9100_cm3663_io *,const struct i9100_cm3663_profile *);
int i9100_cm3663_enable(struct i9100_cm3663 *,int enabled); /* exact 0/1 */
int i9100_cm3663_sample(struct i9100_cm3663 *,struct i9100_cm3663_sample *);
int i9100_cm3663_status(const struct i9100_cm3663 *,struct i9100_cm3663_status *);
int i9100_cm3663_close(struct i9100_cm3663 *); /* idempotent; never fake-releases */
#ifdef __cplusplus
}
#endif
#endif
