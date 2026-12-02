/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_HAPTIC_PROVIDER_BRIDGE_H
#define I9100_HAPTIC_PROVIDER_BRIDGE_H
#include "i9100_haptic_platform_owner.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#endif

#define I9100_HAPTIC_PROVIDER_BRIDGE_ABI 1U
#define I9100_HAPTIC_PROVIDER_CONTRACT_RETAINED_PIN 1U

enum i9100_haptic_provider_bridge_error {
 I9100_HAPTIC_BRIDGE_ARGUMENT=-1700,
 I9100_HAPTIC_BRIDGE_DISABLED=-1701,
 I9100_HAPTIC_BRIDGE_BUSY=-1702,
 I9100_HAPTIC_BRIDGE_OWNER=-1703,
 I9100_HAPTIC_BRIDGE_PROVIDER=-1704,
 I9100_HAPTIC_BRIDGE_IO=-1705,
 I9100_HAPTIC_BRIDGE_NO_PROVIDER=-1706,
 I9100_HAPTIC_BRIDGE_BOOT_MALFORMED=-1707,
 I9100_HAPTIC_BRIDGE_GENERATION=-1708
};

enum i9100_haptic_provider_bridge_phase {
 I9100_HAPTIC_BRIDGE_PHASE_FREE=0,
 I9100_HAPTIC_BRIDGE_PHASE_REGISTERED=1,
 I9100_HAPTIC_BRIDGE_PHASE_STARTING=2,
 I9100_HAPTIC_BRIDGE_PHASE_LIVE=3,
 I9100_HAPTIC_BRIDGE_PHASE_FAILED=4,
 I9100_HAPTIC_BRIDGE_PHASE_CLOSING=5,
 I9100_HAPTIC_BRIDGE_PHASE_UNREGISTERING=6
};

/* Trusted external provider registration descriptor. Registration is a
 * capability source only: the profile values remain external trusted claims,
 * never physical measurements made by this bridge. The bridge never derives,
 * probes or fills the MAX8997 shared-power evidence or the board/PCLK
 * verification claim itself; a type-1 provider must supply one real
 * registration-lifetime contract and one evidence-pin contract over the same
 * cookie:
 * - provider_retain is called exactly once by a successful register and the
 *   matching provider_release is called only after the haptic owner (and
 *   therefore every evidence callback) has been closed successfully;
 * - evidence_pin/evidence_check/evidence_release are the owner evidence
 *   primitives. evidence_pin must keep the cookie/callback identity valid
 *   until the matching evidence_release succeeds, including after revocation
 *   of new use;
 * - the bridge copies the worker profile, the MAX8997 shared-power evidence
 *   and the board/PCLK claim at registration and exposes only those copies.
 *   The provider must keep the claims truthful for the whole pin window; a
 *   later source-descriptor mutation cannot rewrite an active registration;
 * - board_and_clock_verified inside the copied worker profile must be an
 *   external verified claim supplied by the provider; the bridge rejects a
 *   zero claim before any retain/pin/owner construction because a haptic
 *   owner cannot run on unverified board/PCLK.
 * All callback identities and the cookie are captured once at registration.
 * Null or mismatched ABI/size/type/ready/callback/profile fields are not a
 * provider and perform no allocation, retain, pin, MMIO or transport work. */
struct i9100_haptic_provider_descriptor {
 uint32_t abi,size,type,ready;
 const struct i9100_haptic_worker_profile *worker_profile;
 const uint32_t *max8997_shared_power_evidence;
 uint32_t max8997_shared_power_evidence_words;
 void *cookie;
 int (*provider_retain)(void *cookie);
 int (*evidence_pin)(void *cookie);
 int (*evidence_check)(void *cookie,const struct i9100_haptic_worker_profile *);
 int (*evidence_release)(void *cookie);
 int (*provider_release)(void *cookie);
};

/* Caller-owned typed registration handle. The caller zero-initializes this
 * storage and keeps it until unregister succeeds. self must name this exact
 * storage, registration must be the currently published registration and
 * generation must match its nonzero generation. A byte copy names the wrong
 * self; a stale generation cannot close a same-address replacement. The
 * bridge inspects handle members only after entering its registration
 * admission/operation domain. Generation exhaustion rejects registration
 * rather than reusing a value. */
struct i9100_haptic_provider_registration {
 uintptr_t self;
 struct i9100_haptic_provider_bridge_registration *registration;
 uint32_t generation,owned;
};

struct i9100_haptic_provider_bridge_status {
 uint32_t phase,generation;
 uint32_t provider_retained,owner_owned,owner_phase;
 uint32_t evidence_pinned,parent_borrowed,worker_owned;
 uint32_t service_registered,owner_close_stage;
 int32_t last_error,owner_error,owner_cleanup_error,provider_release_error;
 uint32_t max8997_evidence_words;
};

struct i9100_haptic_provider_bridge_registration;

int i9100_haptic_provider_bridge_register(int enabled,
 const struct i9100_haptic_provider_descriptor *,
 struct i9100_haptic_provider_registration *);
int i9100_haptic_provider_bridge_start(struct i9100_haptic_provider_registration *,
 IOService *platform);
int i9100_haptic_provider_bridge_status(struct i9100_haptic_provider_registration *,
 struct i9100_haptic_provider_bridge_status *);
IOService *i9100_haptic_provider_bridge_service_retain(
 struct i9100_haptic_provider_registration *);
int i9100_haptic_provider_bridge_close(struct i9100_haptic_provider_registration *);
int i9100_haptic_provider_bridge_unregister(struct i9100_haptic_provider_registration *);

/* Explicit production boot entry. i9100haptic missing or 0 is the default-OFF
 * DISABLED result with zero allocation/callback/MMIO/transport; 1 starts an
 * already registered idle provider or returns NO_PROVIDER when none exists;
 * any other value is BOOT_MALFORMED. There is no implicit provider install,
 * no automatic hardware retry and no success mapping for Disabled/NoProvider.
 * The native parent bootstrap remains a separate earlier prerequisite. */
int i9100_haptic_provider_bridge_boot(IOService *platform);

/* Default OFF singleton bridge. Register performs no owner/parent/worker/PWM
 * work. Start is explicit and calls only the audited
 * i9100_haptic_platform_owner_open with the captured evidence wrapper; it
 * never creates a second native parent and never falls back to a private
 * parent. Close/unregister use the owner close order first. Cleanup failure
 * preserves owner/provider debts and the registration for explicit retry;
 * the provider registration lifetime is not released while evidence or owner
 * callbacks may still be live. The bridge does not install a vibration or
 * pattern provider and does not claim physical motor readiness. */
#ifdef __cplusplus
}
#endif
#endif
