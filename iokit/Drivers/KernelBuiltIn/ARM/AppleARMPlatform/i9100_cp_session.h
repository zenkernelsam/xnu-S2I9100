/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_CP_SESSION_H
#define I9100_CP_SESSION_H
#include <stdint.h>
#include "i9100_modem_cp.h"
#include "i9100_usb_enumeration.h"
#ifdef __cplusplus
extern "C" {
#endif
enum i9100_cps_error { I9100_CPS_ARGUMENT=-950,I9100_CPS_DISABLED=-951,
 I9100_CPS_BUSY=-952,I9100_CPS_STATE=-953,I9100_CPS_SATURATED=-954,
 I9100_CPS_CP_UNAVAILABLE=-955,I9100_CPS_EN_ABSENT=-956,
 I9100_CPS_TIME_REVERSED=-957,I9100_CPS_EN_IO_BUSY=-958,
 I9100_CPS_EN_RUNNING=-959 };
/* en_snapshot flags: CMD-pipe qualification is never inferred here -
 * the fourth ACM pair is not parsed and cfg_raw presence alone never
 * proves a CMD bind, so this bit is a fixed UNKNOWN report. */
#define I9100_EN_SNAP_SEAL_SHIFTED  (1U<<0)
#define I9100_EN_SNAP_CMD_UNKNOWN   (1U<<1)
#define I9100_EN_SNAP_EPOCH_SHIFTED (1U<<2)
#define I9100_EN_SNAP_CLOCK_ANOMALY (1U<<3)
/* diag_valid bits: each captured diagnostic group reports its own
 * truth - seal before/after, epoch before/at/after, the sampling
 * clock window and the in-lock lifecycle pack are proven reads,
 * independent of whether the mutable payload could be copied. */
#define I9100_EN_SNAP_DV_SEAL         (1U<<0)
#define I9100_EN_SNAP_DV_EPOCH_BEFORE (1U<<1)
#define I9100_EN_SNAP_DV_EPOCH_AT     (1U<<2)
#define I9100_EN_SNAP_DV_EPOCH_AFTER  (1U<<3)
#define I9100_EN_SNAP_DV_TIME         (1U<<4)
#define I9100_EN_SNAP_DV_LIFECYCLE    (1U<<5)
/* observation flags */
#define I9100_CPS_OBS_CLOCK_ANOMALY (1U<<0)
#define I9100_CPS_OBS_PARTIAL       (1U<<1)
#define I9100_CPS_OBS_SEAL_SHIFTED  (1U<<2)
#define I9100_CPS_OBS_EPOCH_SHIFTED (1U<<3)
/* lifecycle_bits packing for the EN snapshot */
#define I9100_EN_LC_INITIALIZED (1U<<0)
#define I9100_EN_LC_CLOSED      (1U<<1)
#define I9100_EN_LC_CLOSING     (1U<<2)
#define I9100_EN_LC_VALID       (1U<<3)
#define I9100_EN_LC_HELD        (1U<<4)
#define I9100_EN_LC_RUNNING     (1U<<5)
#define I9100_EN_LC_CHILDREN    (1U<<6)
#define I9100_EN_LC_ENABLED     (1U<<7)
/* EN diagnostic snapshot. `valid` covers ONLY the mutable payload
 * (result+binding copied under the real EN io.lock); refused captures
 * publish valid=0+error with zeroed payload but keep every proven
 * diagnostic - seal_before/after, epoch_before/at/after, the
 * start/end clock window and lifecycle_bits each carry their own
 * diag_valid bit because they are NOT same-instant coherent with the
 * payload: seal and epoch are read on both sides of the lock and a
 * concurrent seal/re-enum marks SEAL_SHIFTED/EPOCH_SHIFTED while a
 * rewound clock marks CLOCK_ANOMALY. A snapshot is diagnostic only,
 * never a submit/binding qualification and never a claim of modem
 * ONLINE. */
struct i9100_en_snapshot {
 unsigned valid;int error;
 uint32_t seal_before,seal_after,flags,lifecycle_bits,diag_valid;
 uint32_t epoch_before,epoch_at,epoch_after;
 uint64_t start_ns,end_ns;
 struct i9100_usb_enum_binding binding;
 struct i9100_usb_enum_result result;
};
/* CP evidence is OWNER-SUPPLIED copies only - the caller already
 * holds a live CP owner and fills each window inside its own short
 * call. pins/status windows may differ; each keeps its own
 * valid/error/start_ns/end_ns. A dimension is publishable ONLY for
 * a canonical valid==1 + error==0 + legal window (end>=start): a
 * failed receipt keeps its error with zeroed payload, and a
 * non-canonical valid (anything !=1) is never truthy. Late level
 * tuples are observed_levels, never a boot phase; pins.seq is the
 * raw value, not an identity. */
struct i9100_cp_session_cp_view {
 struct { unsigned valid;int error;uint64_t start_ns,end_ns;
   struct i9100_modem_cp_pins pins; } pins;
 struct { unsigned valid;int error;uint64_t start_ns,end_ns;
   struct i9100_modem_cp_status status; } status;
};
struct i9100_cp_session_sources {
 struct i9100_cp_session_cp_view cp;
 unsigned en_present;           /* owner claim, copied verbatim */
 struct i9100_en_snapshot en;
};
struct i9100_cp_session_observation {
 uint32_t obs_gen;uint64_t taken_ns;unsigned flags;
 struct i9100_cp_session_sources dims;
};
struct i9100_cp_session_io {
 void *cookie;
 int (*lock)(void *);void (*unlock)(void *);
 uint64_t (*now_ns)(void *);
};
/* self is bound to THIS object's address at init - a byte-copied
 * struct fails validation because self no longer names its own
 * address. This is a copy guard, not a UAF detector: caller
 * lifetime is guaranteed by the outer owner. self, io, enabled and
 * initialized are construction-fixed and never written again, so a
 * racing entry's pre-lock read is race-free; closed, obs_gen,
 * prev_taken_ns and has_prev are written ONLY under the object's
 * own io lock. Re-init or concurrent init of a live observer is the
 * caller's external exclusion, never a new contract here. */
struct i9100_cp_session {
 struct i9100_cp_session_io io;
 uintptr_t self;
 unsigned initialized,enabled,closed,has_prev;
 uint32_t obs_gen;
 uint64_t prev_taken_ns;
};
/* enabled==1 is the ONLY enabled value - every other value builds a
 * disabled observer that performs zero io access (a useless io may
 * be NULL). For the enabled form the io range must be provably
 * separate from the object BEFORE anything is written - an aliased
 * io argument is ARGUMENT and leaves the object untouched. Re-init
 * of a live observer is STATE. */
int i9100_cp_session_init(struct i9100_cp_session *,int enabled,
 const struct i9100_cp_session_io *);
/* sample serializes on the object's own io lock; a lock refusal
 * propagates. Every legal publish (including PARTIAL) advances
 * obs_gen; saturation refuses. nonzero returns leave out unchanged
 * and consume no seq. */
int i9100_cp_session_sample(struct i9100_cp_session *,
 const struct i9100_cp_session_sources *,
 struct i9100_cp_session_observation *);
/* enabled close serializes on the same io lock as sample (a lock
 * refusal propagates unchanged) and is idempotent under it - the
 * second and later calls by the same owner return 0. initialized
 * stays immutable after construction; closed is the only
 * post-construction flag and lives under io.lock exclusively.
 * disabled close performs zero io and stays idempotent. Close only
 * marks this object - never any owner resource. */
int i9100_cp_session_close(struct i9100_cp_session *);
/* EN capture helper: enabled!=1 refuses BEFORE any parent
 * dereference/borrow/lock/clock. The caller guarantees `en` is live
 * for the whole call (native borrow or an equivalent owner hold) -
 * the entry then still proves the object is a real EN instance
 * (self names its own address, initialized, live io callbacks)
 * before any state read. start_ns comes from the real
 * en->io.now_ns, seal/epoch are __atomic reads taken before and
 * after the io.lock attempt, epoch_at and lifecycle_bits are read
 * inside the lock, and each group's truth is reported by diag_valid
 * - a refused io.lock still publishes the before/after diagnostics
 * it could prove. running publishes EN_RUNNING + valid=0 with the
 * in-lock lifecycle/epoch captures but never a mutable r copy, and
 * never spins. The binding predicate is evaluated inline under the
 * same lock (never by re-entering i9100_usb_enum_binding). The
 * snapshot changes nothing in the parent and grants no submit
 * qualification. */
int i9100_cp_session_en_snapshot(int enabled,struct i9100_usb_enum *,
 struct i9100_en_snapshot *);
/* Default OFF no-action observer. Holds NO parent pointers, borrows
 * no CP, never opens/resets hardware, creates no broker lease, HC
 * job, RX consumer or seal change, and never emits ONLINE/READY/
 * IPC_STARTED summary fields. obs_gen counts successful publishes
 * (including legal PARTIAL ones), saturates then refuses, and is
 * independent of the clock: a frozen or rewound clock still
 * publishes a new seq with CLOCK_ANOMALY, while the first sample is
 * never marked. Per-dimension windows require end>=start - a
 * reversed window invalidates only that dimension. Output is a
 * by-value copy; NULL/unprovable-range/overlap with the observer,
 * the sources or the live EN core refuse ARGUMENT without writing.
 * Readability contract: every refusable argument (NULL, misaligned,
 * overflowing or overlapping range) is proven BEFORE the first
 * typed dereference - a misaligned pointer is refused, never read.
 * Pointers that still require caller-owned readable storage of the
 * full object size: `s` at init/close/sample (init also writes it),
 * `out` at sample/en_snapshot (written on success), `src` at sample,
 * `io` at init, and `en` at en_snapshot (a live EN instance under
 * the caller's borrow/owner hold). Pure address queries need none. */
#ifdef __cplusplus
}
#endif
#endif
