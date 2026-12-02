/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_CAMERA_PROVIDER_BRIDGE_H
#define I9100_CAMERA_PROVIDER_BRIDGE_H
#include "i9100_camera_platform_owner.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#else
typedef struct IOService IOService;
#endif

#define I9100_CAMERA_PROVIDER_BRIDGE_ABI 1U

enum i9100_camera_provider_bridge_error {
 I9100_CAMERA_BRIDGE_ARGUMENT=-2800,
 I9100_CAMERA_BRIDGE_DISABLED=-2801,
 I9100_CAMERA_BRIDGE_BUSY=-2802,
 I9100_CAMERA_BRIDGE_OWNER=-2803,
 I9100_CAMERA_BRIDGE_PROVIDER=-2804,
 I9100_CAMERA_BRIDGE_IO=-2805,
 I9100_CAMERA_BRIDGE_NO_PROVIDER=-2806,
 I9100_CAMERA_BRIDGE_BOOT_MALFORMED=-2807,
 I9100_CAMERA_BRIDGE_GENERATION=-2808
};

enum i9100_camera_provider_bridge_phase {
 I9100_CAMERA_BRIDGE_PHASE_FREE=0,
 I9100_CAMERA_BRIDGE_PHASE_REGISTERED=1,
 I9100_CAMERA_BRIDGE_PHASE_STARTING=2,
 I9100_CAMERA_BRIDGE_PHASE_LIVE=3,
 I9100_CAMERA_BRIDGE_PHASE_FAILED=4,
 I9100_CAMERA_BRIDGE_PHASE_CLOSING=5,
 I9100_CAMERA_BRIDGE_PHASE_UNREGISTERING=6
};

/* Trusted external provider registration descriptor for R191 camera bridge.
 * Wraps R190 i9100_camera_platform_owner; never couples camera_protocol I2C
 * diagnostic probes into open/boot. provider_retain runs once at register;
 * provider_release runs only after camera_platform_owner_close succeeds. */
struct i9100_camera_provider_descriptor {
 uint32_t abi,size,type,ready;
 const struct i9100_camera_owner_claims *claims;
 struct i9100_camera_supply supply;
 void *cookie;
 int (*provider_retain)(void *cookie);
 int (*evidence_pin)(void *cookie);
 int (*evidence_check)(void *cookie,const struct i9100_camera_owner_claims *);
 int (*evidence_release)(void *cookie);
 int (*provider_release)(void *cookie);
};

struct i9100_camera_provider_bridge_registration;

struct i9100_camera_provider_registration {
 uintptr_t self;
 struct i9100_camera_provider_bridge_registration *registration;
 uint32_t generation,owned;
};

struct i9100_camera_provider_bridge_status {
 uint32_t phase,generation;
 uint32_t provider_retained,owner_owned,owner_phase;
 uint32_t evidence_pinned,parent_borrowed,native_owned;
 uint32_t owner_close_stage,csis_running,fimc_running,frame_ready,buffer_holds;
 int32_t last_error,owner_error,owner_cleanup_error,provider_release_error;
};

int i9100_camera_provider_bridge_register(int enabled,
 const struct i9100_camera_provider_descriptor *,
 struct i9100_camera_provider_registration *);
int i9100_camera_provider_bridge_start(struct i9100_camera_provider_registration *,
 IOService *platform);
int i9100_camera_provider_bridge_status(struct i9100_camera_provider_registration *,
 struct i9100_camera_provider_bridge_status *);
IOService *i9100_camera_provider_bridge_service_retain(
 struct i9100_camera_provider_registration *);
int i9100_camera_provider_bridge_close(struct i9100_camera_provider_registration *);
int i9100_camera_provider_bridge_unregister(struct i9100_camera_provider_registration *);

/* Explicit production boot entry. i9100camera missing or 0 -> DISABLED;
 * 1 -> starts an already registered provider or returns NO_PROVIDER;
 * any other value -> BOOT_MALFORMED. No implicit provider install. */
int i9100_camera_provider_bridge_boot(IOService *platform);

#ifdef I9100_CAMERA_OWNER_MODEL_HOOK
void i9100_camera_bridge_model_force_generation_exhausted(void);
#endif

#ifdef __cplusplus
}
#endif
#endif
