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
/* en_snapshot flags: CMD-pipe qualification - the actual host-side
 * binding/probe qualification is never inferred and stays UNKNOWN
 * here (descriptor DECLARED is never ONLINE/submit evidence) -
 * the fourth ACM pair's declaration is reported in `cmd`, but
 * declaration is not a probe and not a bind, so this bit is a fixed
 * "actual CMD binding qualification unknown" report. */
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
/* CMD declaration dimension (read-only descriptor grammar evidence
 * over the COPIED cfg_raw - never a live dereference, never a host
 * probe/bind/TX, never 0x61, never ONLINE or submit qualification):
 * UNKNOWN is the zero state and is never truthy - insufficient or
 * unusable evidence stays UNKNOWN, ABSENT is published ONLY for a
 * complete structurally-valid NORMAL-profile configuration in which
 * neither interface 6 nor 7 is declared, MALFORMED marks a
 * one-sided or structurally illegal pair, DECLARED marks a fully
 * legal intf6(ACM 2/2/1 union->7)+intf7(0x0a data, bulk IN+OUT,
 * equal MPS 64/512) declaration.  `valid` means the dimension
 * output is defined (the reason field then explains UNKNOWN); the
 * actual CMD binding qualification is ALWAYS unknown - descriptor
 * declaration is not binding. */
enum i9100_cmd_state {
	I9100_CMD_UNKNOWN=0,
	I9100_CMD_ABSENT,
	I9100_CMD_MALFORMED,
	I9100_CMD_DECLARED,
};
enum i9100_cmd_reason {
	I9100_CMD_RSN_NONE=0,
	I9100_CMD_RSN_NO_CFG,        /* cfg_len==0 */
	I9100_CMD_RSN_CAP,           /* cfg_len>cap (defensive) */
	I9100_CMD_RSN_TRUNCATED,     /* cfg_len<9 or <wTotalLength */
	I9100_CMD_RSN_TOTAL_MISMATCH,/* wTotalLength!=cfg_len */
	I9100_CMD_RSN_BAD_HEADER,    /* cfg_raw[0]!=9||[1]!=2 */
	I9100_CMD_RSN_NON_NORMAL,    /* vid/pid/profile not XMM normal */
	I9100_CMD_RSN_NO_PAIR,       /* ABSENT detail */
	I9100_CMD_RSN_SINGLE_SIDE,   /* only one of intf6/7 declared */
	I9100_CMD_RSN_DESC_BOUND,    /* descriptor header/overrun */
	I9100_CMD_RSN_DUP_INTF,      /* duplicate (number,alt) */
	I9100_CMD_RSN_DUP_EP,        /* duplicate alt0 endpoint addr */
	I9100_CMD_RSN_BNUM,          /* distinct != bNumInterfaces */
	I9100_CMD_RSN_EP_COUNT,      /* actual != declared ep count */
	I9100_CMD_RSN_EP_SHAPE,     /* endpoint type/dir/mps/shape */
	I9100_CMD_RSN_UNION,         /* union missing/dup/self/target */
	I9100_CMD_RSN_CLASS,         /* intf6/7 class/sub/proto wrong */
	I9100_CMD_RSN_ALT,           /* nonzero alternate on pair3 */
};
#define I9100_CMD_F_SHIFT_DOWNGRADE (1U<<0) /* post-window seal/epoch
	* shift observed: descriptor state kept as history, live_binding
	* forced 0 - not a same-instant claim. */
struct i9100_cmd_dim {
	uint8_t state;        /* enum i9100_cmd_state */
	uint8_t valid;        /* dimension evaluated (reason explains) */
	uint8_t live_binding; /* captured binding valid AND no post-
	                       * window seal/epoch shift; 0 -> state is
	                       * historical descriptor diagnosis only */
	uint8_t flags;
	uint8_t reason;       /* enum i9100_cmd_reason */
	uint8_t master_intf;  /* 6 when evaluated */
	uint8_t slave_intf;   /* union bSlaveInterface0 of intf6 */
	uint8_t ctrl_notify;  /* interrupt-IN count on intf6 (policy
	                       * {0,1} is conservative engineering, not
	                       * a vendor hard limit) */
	uint8_t data_in_ep;   /* intf7 bulk IN endpoint (dir bit set) */
	uint8_t data_out_ep;  /* intf7 bulk OUT endpoint address */
	uint16_t mps;         /* common bulk MPS (DECLARED) */
	uint32_t source_epoch;/* device_epoch at capture (0 = none -
	                       * never a fake live identity) */
};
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
 struct i9100_cmd_dim cmd;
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
