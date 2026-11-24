/* SPDX-License-Identifier: BSD-2-Clause
 * Bridge between the CM3663 ALS protocol core and the split-bank
 * GPIO-I2C bitbang. The bridge is a BORROWER: the caller owns the live
 * split object and the serial (A) lock and keeps both alive, unmodified
 * and un-rebuilt for the whole borrow. Export produces exactly one
 * i9100_cm3663_io callback set bound to this bridge; it is meant to
 * serve a single controlled i9100_cm3663 device.
 *
 * Export discipline: i9100_cm3663_bus_init never returns &b->io - the
 * io struct is copied into caller-provided independent storage
 * (out_io). The caller pre-fills out_io->parent_base/parent_bytes with
 * a declared extent that must cover the WHOLE bridge object; the io
 * object itself must not overlap that extent or the bridge would be
 * rejected by i9100_cm3663_init's alias checks.
 *
 * Lock model: the serial callbacks are the caller's real independent A
 * lock (the CM3663 claim window). The broker owns its own B lock
 * internally; a window callback must never try to retake B while B is
 * held, and cookie equality is NOT evidence either way - A!=B is a
 * caller obligation the bridge cannot prove.
 *
 * window_held vs busy: a successful claim thunk marks window_held and
 * the window may span many transfers; busy is a per-callback guard set
 * before the first external call of every thunk and cleared on exit -
 * it is not sticky across the window, so the next legal callback is
 * never blocked. Direct-scope entries (init, bus_close) are refused
 * while a window is held or a callback is in flight.
 *
 * Borrowed-generation qualification: a successful owner_acquire
 * snapshots the split pointer, each held lease's public fields
 * (broker/generation/bank/mask/active), the need mask and bumps a
 * bounded session high-water. owner_check/transfer/owner_release
 * re-verify the full snapshot on EVERY call - a same-address
 * destroy/reinit/open under another owner changes generation/active
 * and is never mistaken for our borrow. Public lease fields only;
 * no private owner-array layout is copied.
 *
 * Debt rules: a failed owner_acquire that leaves held!=0 records an
 * independent ACQUIRE_DEBT with the ORIGINAL partial generation
 * snapshot - a host-only bus_close may settle it, but only toward the
 * recorded generation. OWNED refuses bus_close regardless of held; a
 * zero held there is an anomaly that still keeps protocol debt, never
 * proof of a returned owner. RETURNED is reached only by this bridge's
 * own owner_release returning success with held==0 under the recorded
 * generation. PENDING (host FAULT, lost owner, ALS_OFF undeliverable,
 * failed release or failed debt settle) keeps the debt visible and is
 * terminal this stage: no automatic close/reopen/recover and no
 * re-qualification under the old snapshot.
 *
 * Serial-caller contract: one caller thread serializes every entry
 * point; the bridge does not claim detection of UAF or ABA across
 * unsynchronized owners. Caller-owned objects must be zeroed before
 * init. Reuses i9100_i2c_* error codes. */
#ifndef I9100_CM3663_BUS_H
#define I9100_CM3663_BUS_H
#include "i9100_cm3663.h"
#include "i9100_i2c_gpio_split.h"
#ifdef __cplusplus
extern "C" {
#endif
enum i9100_cm3663_bus_state {
 I9100_CBUS_UNBOUND=0,      /* init not done or fully closed */
 I9100_CBUS_BOUND=1,        /* bound, no owner, no debt */
 I9100_CBUS_ACQUIRE_DEBT=2, /* owner_acquire failed with held!=0; no device commands */
 I9100_CBUS_OWNED=3,        /* owner_acquire granted; protocol session live */
 I9100_CBUS_RETURNED=4,     /* owner_release returned the borrow cleanly */
 I9100_CBUS_PENDING=5       /* debt kept: host FAULT/lost owner/undeliverable/failed settle */
};
struct i9100_cm3663_bus_serial {
 void *cookie;
 int (*lock)(void *);        /* 0 = A window acquired */
 void (*unlock)(void *);
 uintptr_t parent_base;      /* declared extent covering cookie */
 uint32_t parent_bytes;      /* 0/0 only when cookie is NULL */
};
struct i9100_cm3663_bus_gen {
 struct i9100_gpio_broker *broker;
 const struct i9100_gpio_lease *lease; /* &split->lease[i] at snapshot */
 uint32_t generation;
 unsigned bank,mask,active;
};
struct i9100_cm3663_bus {
 struct i9100_i2c_gpio_split *split;
 struct i9100_cm3663_bus_serial serial;
 struct i9100_i2c_timing timing;
 struct i9100_i2c_split_extent sextent; /* split's three parent extents, snapshot */
 uintptr_t io_base;                    /* exported io's declared parent extent  */
 uint32_t io_bytes;
 uintptr_t self;
 unsigned state,busy,window_held;
 unsigned device_session,host_debt;
 uint32_t session,gen_session;
 struct i9100_cm3663_bus_gen gen[2];
 unsigned gen_need;
 int last_error,cleanup_error;
};
struct i9100_cm3663_bus_status {
 unsigned state,busy,window_held,device_session,host_debt,gen_need;
 uint32_t session,gen_session;
 struct i9100_cm3663_bus_gen gen[2];
 int last_error,cleanup_error;
};
int i9100_cm3663_bus_init(struct i9100_cm3663_bus *,struct i9100_i2c_gpio_split *,
        const struct i9100_cm3663_bus_serial *,const struct i9100_i2c_timing *,
        struct i9100_cm3663_io *out_io);
int i9100_cm3663_bus_close(struct i9100_cm3663_bus *);
int i9100_cm3663_bus_status(const struct i9100_cm3663_bus *,
        struct i9100_cm3663_bus_status *);
#ifdef __cplusplus
}
#endif
#endif
