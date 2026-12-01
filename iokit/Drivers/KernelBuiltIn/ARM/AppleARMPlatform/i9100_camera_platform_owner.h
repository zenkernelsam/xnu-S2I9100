/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_CAMERA_PLATFORM_OWNER_H
#define I9100_CAMERA_PLATFORM_OWNER_H
#include <stdint.h>
#include "i9100_peripheral_parent.h"
#include "i9100_camera_native.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#else
typedef struct IOService IOService;
#endif

#define I9100_CAMERA_OWNER_ABI 1U
#define I9100_CAMERA_OWNER_CLAIMS_ABI 1U
#define I9100_CAMERA_OWNER_EVIDENCE_ABI 1U

enum {
 I9100_CAMERA_OWNER_ARGUMENT=-2700,
 I9100_CAMERA_OWNER_BUSY=-2701,
 I9100_CAMERA_OWNER_DISABLED=-2702,
 I9100_CAMERA_OWNER_IO=-2703,
 I9100_CAMERA_OWNER_OWNER=-2704,
 I9100_CAMERA_OWNER_PROVIDER=-2705,
 I9100_CAMERA_OWNER_REFUSED=-2706,
 I9100_CAMERA_OWNER_FAULT=-2707,
 I9100_CAMERA_OWNER_EXHAUSTED=-2708
};

enum {
 I9100_CAMERA_OWNER_PHASE_FREE=0,
 I9100_CAMERA_OWNER_PHASE_BUILDING=1,
 I9100_CAMERA_OWNER_PHASE_BOUND=2,
 I9100_CAMERA_OWNER_PHASE_LIVE=3,
 I9100_CAMERA_OWNER_PHASE_CLOSING=4,
 I9100_CAMERA_OWNER_PHASE_FAILED=5
};

/* Integrator-owned board/sensor/pipeline claims for R190 camera owner.
 * Never couples i9100_camera_protocol.h (I2C ID diagnostic) into open().
 * Geometry and MIPI CSI-2 parameters are explicitly claimed and checked
 * before any native MMIO/DMA contact: YUYV packed, width in [16,1920]
 * 8-aligned, height in [16,1080] 2-aligned, lanes in {1,2}, hs_settle<=31,
 * data_type==0x1e, csis_index<=1. */
struct i9100_camera_owner_claims {
 uint32_t abi,size;
 uint32_t board_data_reviewed;
 uint32_t sensor_identity_reviewed;
 uint32_t rails_clocks_reviewed;
 uint32_t eur_u1_verified;
 struct i9100_camera_native_config native_config;
};

struct i9100_camera_owner_evidence {
 uint32_t abi,size,ready;
 const struct i9100_camera_owner_claims *claims;
 struct i9100_camera_supply supply;
 void *cookie;
 int (*pin)(void *);
 int (*check)(void *,const struct i9100_camera_owner_claims *);
 int (*release)(void *);
};

struct i9100_camera_platform_owner;

struct i9100_camera_platform_owner_handle {
 uintptr_t self;
 struct i9100_camera_platform_owner *owner;
 uint32_t generation,owned;
};

struct i9100_camera_owner_status {
 uint32_t phase,generation;
 uint32_t evidence_pinned,parent_borrowed,native_owned;
 uint32_t close_stage;
 uint32_t csis_running,fimc_running,frame_ready,buffer_holds;
 int32_t error,cleanup_error,native_error,native_cleanup_error;
};

/* Default-OFF camera platform owner wrapping i9100_camera_native.
 * - open() stops at BOUND with zero MMIO/DMA/camera_native contact.
 * - start() opens and starts i9100_camera_native; if camera_native_open
 *   fails while leaving *out non-NULL (failed internal cleanup holding
 *   fimc0_reserved), the owner preserves native_owned=1 so explicit
 *   close() retries teardown instead of leaking fimc0_reserved.
 * - An outstanding borrowed frame (take_frame without release_frame)
 *   causes stop()/close() to propagate BUSY with debt intact.
 * - close() tears down in strict reverse order: camera_native_close BEFORE
 *   i9100_peripheral_parent_release BEFORE evidence.release BEFORE platform. */
int i9100_camera_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_camera_owner_evidence *,
 struct i9100_camera_platform_owner_handle *);
int i9100_camera_platform_owner_start(struct i9100_camera_platform_owner_handle *);
int i9100_camera_platform_owner_poll(struct i9100_camera_platform_owner_handle *);
int i9100_camera_platform_owner_take_frame(
 struct i9100_camera_platform_owner_handle *,struct i9100_camera_frame *);
int i9100_camera_platform_owner_release_frame(
 struct i9100_camera_platform_owner_handle *,struct i9100_camera_frame *);
int i9100_camera_platform_owner_status(
 struct i9100_camera_platform_owner_handle *,struct i9100_camera_owner_status *);
int i9100_camera_platform_owner_stop(struct i9100_camera_platform_owner_handle *);
int i9100_camera_platform_owner_close(struct i9100_camera_platform_owner_handle *);

#ifdef I9100_CAMERA_OWNER_MODEL_HOOK
void i9100_camera_owner_model_force_generation_exhausted(void);
#endif

#ifdef __cplusplus
}
#endif
#endif
