/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_ALS_POLL_H
#define I9100_ALS_POLL_H
#include "i9100_cm3663.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Default-OFF ALS periodic sampler: a non-ISR, caller-serialized core that
 * owns one internal i9100_cm3663 protocol object and a fixed 16-entry
 * copied raw FIFO. The caller supplies the already-verified external
 * i9100_cm3663_io (exported by a live i9100_cm3663_bus bridge) plus an
 * explicit profile/config; the module can later be driven by an
 * IOWorkLoop/IOTimer without knowing IOKit exists.
 *
 * No second deadline: the 300ms/200ms schedule lives only inside
 * i9100_cm3663 (its PENDING result is the single gate). Each step calls
 * the device at most once, never catches up late periods and never
 * retries ADDRESS_NACK ahead of the device. Only a successful sample is
 * enqueued - PENDING/BUSY/fault publish nothing.
 *
 * Host view is honest: the poll never observes the bridge's host debt.
 * status.host_state is always I9100_ALS_POLL_HOST_UNKNOWN and
 * host_owned_by_poll stays 0 - the caller must query i9100_cm3663_bus
 * status itself for host-side settlement.
 *
 * Retired lifecycle: destroy only marks state=UNBOUND; self stays valid
 * so a second destroy is idempotent (returns 0) and read/status keep the
 * queue, last_error and device evidence readable. A retired object is
 * reinitialized only by a fresh init that again passes every lifecycle
 * gate (UNBOUND, no sched, no owner, not busy). A cold/never-bound object
 * reports state UNBOUND through status but is not a bound object.
 *
 * Callback/busy discipline: every public entry raises busy before its
 * first external call and reentry is deflected with BUSY; an object
 * carrying live self + busy/window/debt is never rewritten by init.
 * init performs pure validation plus a callback-free i9100_cm3663_init -
 * zero GPIO, zero io callbacks. */
#define I9100_ALS_POLL_SCHEMA   0x414c5350U /* "ALSP" */
#define I9100_ALS_POLL_CAPACITY 16U
#define I9100_ALS_POLL_STALL_DEFAULT 8U
#define I9100_ALS_POLL_STALL_MAX     1024U
#define I9100_ALS_POLL_HOST_UNKNOWN  0xffffffffU
enum i9100_als_poll_error {I9100_ALS_POLL_ARGUMENT=-570,
 I9100_ALS_POLL_BUSY=-571,I9100_ALS_POLL_STATE=-572,
 I9100_ALS_POLL_IO=-573,I9100_ALS_POLL_CLOSED=-574,
 I9100_ALS_POLL_DISABLED=-575,I9100_ALS_POLL_STALL=-576,
 I9100_ALS_POLL_PENDING=-577};
enum i9100_als_poll_state {I9100_ALS_POLL_S_UNBOUND=0,
 I9100_ALS_POLL_S_BOUND=1,I9100_ALS_POLL_S_RUNNING=2,
 I9100_ALS_POLL_S_FAULTED=3,I9100_ALS_POLL_S_CLOSED=4};
struct i9100_als_poll_config {
 uint32_t schema;    /* must be I9100_ALS_POLL_SCHEMA */
 uint32_t stall_max; /* 1..1024 explicit, 0 selects the default 8 */
 uint64_t stall_ns;  /* extra BUSY persistence bound via io.now_ns, 0=off */
};
struct i9100_als_poll_status {
 uint32_t state,busy,sched_on,stalled,stall_count;
 uint32_t queue_depth,enqueued,dropped;
 uint32_t host_state;        /* always I9100_ALS_POLL_HOST_UNKNOWN */
 uint32_t host_owned_by_poll;/* always 0: poll holds no host resource */
 uint32_t device_state,device_enabled,device_owner,device_sequence;
 int32_t  device_last_error,device_cleanup_error;
 int32_t  last_error;        /* first poll-layer failure, preserved */
};
struct i9100_als_poll {
 struct i9100_cm3663 dev;    /* owned protocol object */
 struct i9100_cm3663_io io;  /* caller io, copied at init */
 struct i9100_als_poll_config cfg;
 struct i9100_cm3663_sample queue[I9100_ALS_POLL_CAPACITY];
 uintptr_t self;
 uint32_t state,busy,sched_on,stalled,stall_count;
 uint32_t qhead,qcount,enqueued,dropped; /* saturating counters */
 uint64_t stalled_since,stall_last;
 uint32_t initialized,closed;
 int32_t last_error;
};
int      i9100_als_poll_init(struct i9100_als_poll *,
                             const struct i9100_cm3663_io *,
                             const struct i9100_cm3663_profile *,
                             const struct i9100_als_poll_config *);
int      i9100_als_poll_start(struct i9100_als_poll *,int enabled);
int      i9100_als_poll_step(struct i9100_als_poll *);
int      i9100_als_poll_read(struct i9100_als_poll *,
                             struct i9100_cm3663_sample *,uint32_t capacity,
                             uint32_t *received);
int      i9100_als_poll_status(const struct i9100_als_poll *,
                               struct i9100_als_poll_status *);
int      i9100_als_poll_stop(struct i9100_als_poll *);
int      i9100_als_poll_destroy(struct i9100_als_poll *);
#ifdef __cplusplus
}
#endif
#endif
