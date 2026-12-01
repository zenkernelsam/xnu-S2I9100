/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_ALS_PROVIDER_BRIDGE_H
#define I9100_ALS_PROVIDER_BRIDGE_H
#include "i9100_als_platform_owner.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#else
typedef struct IOService IOService;
#endif

#define I9100_ALS_PROVIDER_BRIDGE_ABI 1U

enum i9100_als_provider_bridge_error {
 I9100_ALS_BRIDGE_ARGUMENT=-2600,
 I9100_ALS_BRIDGE_DISABLED=-2601,
 I9100_ALS_BRIDGE_BUSY=-2602,
 I9100_ALS_BRIDGE_OWNER=-2603,
 I9100_ALS_BRIDGE_PROVIDER=-2604,
 I9100_ALS_BRIDGE_IO=-2605,
 I9100_ALS_BRIDGE_NO_PROVIDER=-2606,
 I9100_ALS_BRIDGE_BOOT_MALFORMED=-2607,
 I9100_ALS_BRIDGE_GENERATION=-2608
};

enum i9100_als_provider_bridge_phase {
 I9100_ALS_BRIDGE_PHASE_FREE=0,
 I9100_ALS_BRIDGE_PHASE_REGISTERED=1,
 I9100_ALS_BRIDGE_PHASE_STARTING=2,
 I9100_ALS_BRIDGE_PHASE_LIVE=3,
 I9100_ALS_BRIDGE_PHASE_FAILED=4,
 I9100_ALS_BRIDGE_PHASE_CLOSING=5,
 I9100_ALS_BRIDGE_PHASE_UNREGISTERING=6
};

/* Trusted external provider registration descriptor for R189 ALS bridge.
 * Wraps R183 i9100_als_platform_owner: open() stops at BOUND with zero
 * GPIO/MMIO contact, and start(1) runs gpio2_precheck (GPK2 pin 7 untouched,
 * mask 0x7f, sda_pin==2 && scl_pin==2). Any nonzero gpio2_precheck returns
 * I9100_ALS_OWNER_GPIO2 (-1706); the bridge enters FAILED and retains owner
 * debt with zero retry and zero GPIO writes. */
struct i9100_als_provider_descriptor {
 uint32_t abi,size,type,ready;
 const struct i9100_als_native_config *native_config;
 void *cookie;
 int (*provider_retain)(void *cookie);
 int (*evidence_pin)(void *cookie);
 int (*evidence_check)(void *cookie,const struct i9100_als_native_config *);
 int (*gpio2_precheck)(void *cookie,const struct i9100_i2c_split_pins *);
 int (*evidence_release)(void *cookie);
 int (*provider_release)(void *cookie);
};

struct i9100_als_provider_bridge_registration;

/* Caller-owned fixed-address typed registration handle. */
struct i9100_als_provider_registration {
 uintptr_t self;
 struct i9100_als_provider_bridge_registration *registration;
 uint32_t generation,owned;
};

struct i9100_als_provider_bridge_status {
 uint32_t phase,generation;
 uint32_t provider_retained,owner_owned,owner_phase;
 uint32_t evidence_pinned,parent_borrowed,native_owned;
 uint32_t owner_close_stage,precheck_calls,precheck_refusals;
 int32_t last_error,owner_error,owner_cleanup_error,provider_release_error;
};

int i9100_als_provider_bridge_register(int enabled,
 const struct i9100_als_provider_descriptor *,
 struct i9100_als_provider_registration *);
int i9100_als_provider_bridge_start(struct i9100_als_provider_registration *,
 IOService *platform);
int i9100_als_provider_bridge_status(struct i9100_als_provider_registration *,
 struct i9100_als_provider_bridge_status *);
IOService *i9100_als_provider_bridge_service_retain(
 struct i9100_als_provider_registration *);
int i9100_als_provider_bridge_close(struct i9100_als_provider_registration *);
int i9100_als_provider_bridge_unregister(struct i9100_als_provider_registration *);

/* Explicit production boot entry. i9100als missing or 0 -> DISABLED with
 * zero allocation/callback/MMIO; 1 -> starts an already registered provider
 * or returns NO_PROVIDER when none exists; any other value -> BOOT_MALFORMED.
 * No implicit provider install, no auto-brightness hook, GPK2 pin 7 untouched. */
int i9100_als_provider_bridge_boot(IOService *platform);

#ifdef __cplusplus
}
#endif
#endif
