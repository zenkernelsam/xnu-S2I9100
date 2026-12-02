/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_HAPTIC_PLATFORM_OWNER_H
#define I9100_HAPTIC_PLATFORM_OWNER_H
#include <stdint.h>
#include "i9100_peripheral_parent.h"
#include "i9100_haptic_worker.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#else
typedef struct IOService IOService;
#endif
#define I9100_HAPTIC_PLATFORM_OWNER_ABI 1U
enum {
 I9100_HAPTIC_OWNER_ARGUMENT=-1600,
 I9100_HAPTIC_OWNER_BUSY=-1601,
 I9100_HAPTIC_OWNER_DISABLED=-1602,
 I9100_HAPTIC_OWNER_IO=-1603,
 I9100_HAPTIC_OWNER_OWNER=-1604,
 I9100_HAPTIC_OWNER_PROVIDER=-1605
};
enum {
 I9100_HAPTIC_OWNER_PHASE_FREE=0,
 I9100_HAPTIC_OWNER_PHASE_BUILDING=1,
 I9100_HAPTIC_OWNER_PHASE_LIVE=2,
 I9100_HAPTIC_OWNER_PHASE_CLOSING=3,
 I9100_HAPTIC_OWNER_PHASE_FAILED=4
};
struct i9100_haptic_platform_owner;
/* Trusted external evidence descriptor. The provider owns the physical
 * board/PCLK verification claim: the owner never derives, probes or fills
 * board_and_clock_verified itself - it only copies the provider profile
 * bytes strictly after a successful pin, validates their shape and asks the
 * provider to check the copies it will actually use. pin must keep cookie,
 * callbacks and profile storage valid until the matching release; check
 * receives the owner's private copies, never the provider storage;
 * release is the exact teardown and is debt-tracked on failure. */
struct i9100_haptic_platform_evidence {
 uint32_t abi,size,ready;
 const struct i9100_haptic_worker_profile *worker_profile;
 void *cookie;
 int (*pin)(void *);
 int (*check)(void *,const struct i9100_haptic_worker_profile *);
 int (*release)(void *);
};
struct i9100_haptic_platform_owner_handle {
 uintptr_t self;
 struct i9100_haptic_platform_owner *owner;
 uint32_t generation,owned;
};
struct i9100_haptic_platform_owner_status {
 uint32_t phase,generation;
 uint32_t platform_retained,evidence_pinned,parent_borrowed,worker_owned;
 uint32_t close_stage;
 int32_t error,cleanup_error;
 uint32_t worker_ready,stopping,closed,fault,active,pwm_prepared,pwm_running,pwm_fault;
 uint32_t parent_held,pin_owned,clock_owned,power_owned,power_held;
 uint32_t period_ns,duty_ns,timer_events,pulses;uint64_t deadline_ns;
 int32_t worker_error,worker_cleanup_error;
};
/* Default-OFF host composable haptic platform owner. Creation requires
 * enabled==1, interrupts enabled, a live single-authority parent borrow and
 * a trusted evidence descriptor; enabled!=1 is a plain DISABLED no-op with
 * zero allocation, zero callbacks, zero borrow, zero pin and zero MMIO.
 * The typed handle is exact-address/self/generation qualified inside one
 * common admission domain shared by open/pulse/cancel/status/close; copied
 * bytes name the wrong self and an old generation cannot close or pulse a
 * same-address replacement. pulse/cancel forward to the real worker;
 * a worker fault is never restarted or retried by the owner. close tears
 * down in reverse debt order worker -> parent borrow -> evidence release ->
 * platform; any cleanup failure preserves the typed handle and the
 * remaining debt for an explicit later close or bounded recover-close.
 * This is not a vibration/pattern provider installation, not a PE hook,
 * not a hardware qualification and not a physical motor claim. */
int i9100_haptic_platform_owner_open(int enabled,IOService *,
 const struct i9100_haptic_platform_evidence *,
 struct i9100_haptic_platform_owner_handle *);
int i9100_haptic_platform_owner_pulse(struct i9100_haptic_platform_owner_handle *,uint32_t milliseconds,unsigned amplitude_permille);
int i9100_haptic_platform_owner_cancel(struct i9100_haptic_platform_owner_handle *);
int i9100_haptic_platform_owner_status(struct i9100_haptic_platform_owner_handle *,
 struct i9100_haptic_platform_owner_status *);
int i9100_haptic_platform_owner_close(struct i9100_haptic_platform_owner_handle *);
int i9100_haptic_platform_owner_recover_and_close(struct i9100_haptic_platform_owner_handle *);
#ifdef __cplusplus
}
#endif
#endif
