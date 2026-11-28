/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_SENSOR_PLATFORM_OWNER_H
#define I9100_SENSOR_PLATFORM_OWNER_H
#include "i9100_sensor_hid_service.h"
#include "i9100_peripheral_parent.h"
#ifdef __cplusplus
extern "C" {
#endif

#define I9100_SENSOR_PLATFORM_OWNER_ABI 1U

enum i9100_sensor_platform_owner_error {
 I9100_SENSOR_OWNER_ARGUMENT=-1500,
 I9100_SENSOR_OWNER_DISABLED=-1501,
 I9100_SENSOR_OWNER_BUSY=-1502,
 I9100_SENSOR_OWNER_OWNER=-1503,
 I9100_SENSOR_OWNER_PROVIDER=-1504,
 I9100_SENSOR_OWNER_IO=-1505
};

enum i9100_sensor_platform_owner_phase {
 I9100_SENSOR_OWNER_PHASE_FREE=0,
 I9100_SENSOR_OWNER_PHASE_BUILDING=1,
 I9100_SENSOR_OWNER_PHASE_LIVE=2,
 I9100_SENSOR_OWNER_PHASE_CLOSING=3,
 I9100_SENSOR_OWNER_PHASE_FAILED=4
};

/* Trusted external evidence descriptor. ready/board_and_clock_verified are
 * external claims, never owner physical measurements. pin() must keep the
 * captured cookie/callback/profile storage valid until the matching release
 * succeeds. The owner copies both profiles immediately after pin and never
 * follows the caller's mutable profile pointers again. */
struct i9100_sensor_platform_evidence {
 uint32_t abi,size,ready;
 const struct i9100_sensor_worker_profile *worker_profile;
 const struct i9100_sensor_hid_profile *hid_profile;
 void *cookie;
 int (*pin)(void *cookie);
 int (*check)(void *cookie,const struct i9100_sensor_worker_profile *,
              const struct i9100_sensor_hid_profile *);
 int (*release)(void *cookie);
};

/* Exact-address/self/generation caller handle. Copying the bytes names the
 * wrong self; an old generation cannot close a same-address replacement. */
struct i9100_sensor_platform_owner_handle {
 uintptr_t self;
 struct i9100_sensor_platform_owner *owner;
 uint32_t generation,owned;
};

struct i9100_sensor_platform_owner_status {
 uint32_t phase,generation;
 uint32_t platform_retained,evidence_pinned,parent_borrowed;
 uint32_t worker_owned,hid_owned,service_owned,collector_running;
 uint32_t published_mask,mask,poll_us,close_stage;
 uint32_t worker_ready,worker_running,worker_closed,worker_fault;
 uint32_t hid_ready,hid_running,hid_closed,hid_fault,service_hid_owned;
 uint32_t bus_owned,worker_holds,device_holds,consumer_owned;
 uint32_t sensor_active[3],sensor_fault[3],sensor_sequence[3],sensor_id[3];
 uint64_t worker_produced,hid_produced;
 int32_t error,cleanup_error,worker_error,hid_error;
};

struct i9100_sensor_platform_owner;

int i9100_sensor_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_sensor_platform_evidence *,struct i9100_sensor_platform_owner_handle *);
int i9100_sensor_platform_owner_status(struct i9100_sensor_platform_owner_handle *,
 struct i9100_sensor_platform_owner_status *);
int i9100_sensor_platform_owner_close(struct i9100_sensor_platform_owner_handle *);
/* Explicit recovery variant for a prior faulted close. It may call the real
 * HID recover-and-stop once before service teardown; it never restarts the
 * worker/collector and never retries in the background. */
int i9100_sensor_platform_owner_recover_and_close(struct i9100_sensor_platform_owner_handle *);

/* Default OFF explicit owner factory. No automatic registration, boot hook,
 * built-in orientation/clock profile, CoreMotion claim or physical evidence.
 * enabled=0 performs no allocation, evidence callback, parent borrow, pin,
 * MMIO or transport operation and takes no creation reservation. Creation,
 * access and cleanup inspect handle/owner members only inside the common
 * admission/operation domain. Close order is service, collector, worker,
 * parent borrow, evidence and platform. Cleanup failure preserves the typed
 * handle and all remaining debt for explicit later close/recover-close. */
#ifdef __cplusplus
}
#endif
#endif
