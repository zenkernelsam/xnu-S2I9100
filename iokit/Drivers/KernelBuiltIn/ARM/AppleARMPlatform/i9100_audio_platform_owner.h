/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_AUDIO_PLATFORM_OWNER_H
#define I9100_AUDIO_PLATFORM_OWNER_H
#include "i9100_audio_board_native.h"
#include "IOS6I9100AudioPCM.h"
#ifdef __cplusplus
extern "C" {
#endif

#define I9100_AUDIO_PLATFORM_OWNER_ABI 2U

enum i9100_audio_platform_owner_error {
 I9100_AUDIO_OWNER_ARGUMENT=-1400,
 I9100_AUDIO_OWNER_DISABLED=-1401,
 I9100_AUDIO_OWNER_BUSY=-1402,
 I9100_AUDIO_OWNER_OWNER=-1403,
 I9100_AUDIO_OWNER_PROVIDER=-1404,
 I9100_AUDIO_OWNER_IO=-1405
};

enum i9100_audio_platform_owner_phase {
 I9100_AUDIO_OWNER_PHASE_FREE=0,
 I9100_AUDIO_OWNER_PHASE_BUILDING=1,
 I9100_AUDIO_OWNER_PHASE_LIVE=2,
 I9100_AUDIO_OWNER_PHASE_CLOSING=3,
 I9100_AUDIO_OWNER_PHASE_FAILED=4
};

/* Trusted external evidence provider. Values remain trusted platform
 * claims, never physical measurements. The owner captures cookie and all
 * three callback identities once, uses that captured identity for pin,
 * check and every cleanup release, and copies both profiles into owner
 * storage immediately after a successful pin. pin() must keep the captured
 * cookie/callback identity valid until the matching release() succeeds.
 * Revocation may reject new check/use but must not prevent old cleanup. */
struct i9100_audio_platform_evidence {
 uint32_t abi,size,ready;
 const struct i9100_audio_board_profile *board_profile;
 const struct i9100_audio_user_config *user_config;
 void *cookie;
 int (*pin)(void *cookie);
 int (*check)(void *cookie,const struct i9100_audio_board_profile *,
              const struct i9100_audio_user_config *);
 int (*release)(void *cookie);
};

/* Caller-owned typed handle. The caller zero-initializes this storage,
 * keeps it until close succeeds, and must not mutate or reuse live fields
 * outside this API. self must name this exact storage, owner must be the
 * currently reserved owner, and generation must match the current nonzero
 * generation; a byte copy therefore names the wrong self, and an old
 * generation cannot close a same-address replacement owner. Generation zero
 * is invalid. If the nonzero generation space would wrap, creation fails
 * rather than reusing a generation. The module inspects handle members only
 * after taking the applicable creation/admission/cleanup domain. */
struct i9100_audio_platform_owner_handle {
 uintptr_t self;
 struct i9100_audio_platform_owner *owner;
 uint32_t generation,owned;
};

struct i9100_audio_platform_owner_status {
 uint32_t phase,generation;
 uint32_t platform_retained,evidence_pinned,parent_borrowed,board_owned,user_device_owned;
 uint32_t service_registered,close_stage;
 uint32_t sample_rate,period_frames,measured_bclk,poll_us,use_irq,approved_low_output;
 int32_t error,cleanup_error;
};

struct i9100_audio_platform_owner;

int i9100_audio_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_audio_platform_evidence *,struct i9100_audio_platform_owner_handle *);
int i9100_audio_platform_owner_status(struct i9100_audio_platform_owner_handle *,
 struct i9100_audio_platform_owner_status *);
int i9100_audio_platform_owner_close(struct i9100_audio_platform_owner_handle *);

/* Returns a retained IOService borrow while holding the owner admission
 * domain, or null. The caller owns that retain and must call release() even
 * after owner close. A closed service remains a valid object and rejects new
 * user clients by its real closing/quarantine state. This is not a raw
 * owner-pointer escape and does not authorize board access. */
IOService *i9100_audio_platform_owner_service_retain(struct i9100_audio_platform_owner_handle *);

/* Default OFF explicit owner factory. No automatic registration, boot hook
 * or built-in clock/rail profile. enabled=0 performs no allocation, provider
 * callback, parent borrow, MMIO or transport operation and takes no creation
 * reservation. Enabled open takes the FREE-to-BUILDING reservation before
 * inspecting or writing output-handle members; a dirty output handle returns
 * BUSY after releasing that reservation. Exactly one creation reservation
 * covers BUILDING/LIVE/CLOSING/FAILED debt. Output approval is fixed at
 * zero. Close order is user device, board, parent, evidence, platform. A
 * cleanup failure preserves remaining debts and the reservation for explicit
 * later close; copies/stale-generation handles are rejected. */
#ifdef __cplusplus
}
#endif
#endif
