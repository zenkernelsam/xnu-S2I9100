/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_ALS_PLATFORM_OWNER_H
#define I9100_ALS_PLATFORM_OWNER_H
#include <stdint.h>
#include "i9100_peripheral_parent.h"
#include "i9100_als_native.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#else
typedef struct IOService IOService;
#endif
#define I9100_ALS_PLATFORM_OWNER_ABI 1U
enum {
 I9100_ALS_OWNER_ARGUMENT=-1700,
 I9100_ALS_OWNER_BUSY=-1701,
 I9100_ALS_OWNER_DISABLED=-1702,
 I9100_ALS_OWNER_IO=-1703,
 I9100_ALS_OWNER_OWNER=-1704,
 I9100_ALS_OWNER_PROVIDER=-1705,
 I9100_ALS_OWNER_GPIO2=-1706
};
enum {
 I9100_ALS_OWNER_PHASE_FREE=0,
 I9100_ALS_OWNER_PHASE_BUILDING=1,
 I9100_ALS_OWNER_PHASE_BOUND=2,
 I9100_ALS_OWNER_PHASE_LIVE=3,
 I9100_ALS_OWNER_PHASE_CLOSING=4,
 I9100_ALS_OWNER_PHASE_FAILED=5
};
struct i9100_als_platform_owner;
/* Trusted external evidence descriptor, same discipline as the haptic
 * owner: the integrator owns the physical board/GPIO2 verification claim.
 * The owner never derives, probes or fills board state itself - it copies
 * the integrator config bytes strictly after a successful pin, validates
 * their shape, and asks the integrator to check the copies it will
 * actually use.
 *
 * gpio2_precheck is the shared-domain gate: before the native chain may
 * reach the real GPK2 claim the owner calls it exactly once per start
 * attempt with the copied wiring pins. It must return 0 only when the
 * fixed GT-I9100 writer contract allows the ALS pin-2 bitbang alongside
 * the external-SD writers in the caller's serialization domain, with
 * GPK2 pin 7 (bank reserved, contract mask 0x7f covering pins 0..6
 * excluding nothing - pin 7 itself is never in any writer mask) left
 * untouched. Any nonzero return is a bounded refusal: zero native start,
 * zero GPIO writes, zero neighbor-bit mutation, phase FAILED with the
 * refusal receipt kept for status. The owner never writes a GPIO field
 * itself - the precheck is a pure verdict, not a write path.
 *
 * pin must keep cookie, callbacks and config storage valid until the
 * matching release; check receives the owner's private copies, never the
 * integrator storage; release is the exact teardown and is debt-tracked
 * on failure. */
struct i9100_als_platform_evidence {
 uint32_t abi,size,ready;
 const struct i9100_als_native_config *native_config;
 void *cookie;
 int (*pin)(void *);
 int (*check)(void *,const struct i9100_als_native_config *);
 int (*gpio2_precheck)(void *,const struct i9100_i2c_split_pins *);
 int (*release)(void *);
};
struct i9100_als_platform_owner_handle {
 uintptr_t self;
 struct i9100_als_platform_owner *owner;
 uint32_t generation,owned;
};
struct i9100_als_platform_owner_status {
 uint32_t phase,generation;
 uint32_t platform_retained,evidence_pinned,parent_borrowed,native_owned;
 uint32_t close_stage;
 int32_t error,cleanup_error;
 uint32_t native_state,native_phase,native_busy,native_hold;
 int32_t native_error,native_cleanup_error;
 uint32_t precheck_calls,precheck_refusals,steps,reads,samples;
};
/* Default-OFF host composable ALS platform owner wrapping the real
 * i9100_als_native composition (parent hold -> gpio view -> split bitbang
 * -> CM3663 bus -> poll core). Creation requires enabled==1, interrupts
 * enabled, a live single-authority parent borrow and a trusted evidence
 * descriptor; enabled!=1 is a plain DISABLED no-op with zero allocation,
 * zero callbacks, zero borrow, zero pin and zero MMIO. The typed handle
 * is exact-address/self/generation qualified inside one common admission
 * domain shared by open/start/step/read/status/stop/close; copied bytes
 * name the wrong self and an old generation cannot drive a same-address
 * replacement. start runs the GPIO2 shared-domain precheck before any
 * native start; a refusal is terminal for that attempt and never writes
 * a neighboring bit. step/read forward to the real native chain; a
 * native fault is never restarted or retried by the owner. close tears
 * down in reverse debt order native -> parent borrow -> evidence release
 * -> platform; any cleanup failure preserves the typed handle and the
 * remaining debt for an explicit later close. This is not an
 * auto-brightness installation, not a PE hook, not a hardware
 * qualification and not a physical light-sensor claim. Production
 * coverage UNKNOWN; GPK2 pin 7 reserved. */
int i9100_als_platform_owner_open(int enabled,IOService *,
 const struct i9100_als_platform_evidence *,
 struct i9100_als_platform_owner_handle *);
int i9100_als_platform_owner_start(struct i9100_als_platform_owner_handle *,int enabled);
int i9100_als_platform_owner_step(struct i9100_als_platform_owner_handle *);
int i9100_als_platform_owner_read(struct i9100_als_platform_owner_handle *,
 struct i9100_cm3663_sample *,uint32_t capacity,uint32_t *received);
int i9100_als_platform_owner_status(struct i9100_als_platform_owner_handle *,
 struct i9100_als_platform_owner_status *);
int i9100_als_platform_owner_stop(struct i9100_als_platform_owner_handle *);
int i9100_als_platform_owner_close(struct i9100_als_platform_owner_handle *);
#ifdef __cplusplus
}
#endif
#endif
