/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_BT_PROVIDER_BRIDGE_H
#define I9100_BT_PROVIDER_BRIDGE_H
#include "i9100_bt_platform_owner.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#endif

#define I9100_BT_PROVIDER_BRIDGE_ABI 1U

enum i9100_bt_provider_bridge_error {
 I9100_BT_BRIDGE_ARGUMENT=-2200,
 I9100_BT_BRIDGE_DISABLED=-2201,
 I9100_BT_BRIDGE_BUSY=-2202,
 I9100_BT_BRIDGE_OWNER=-2203,
 I9100_BT_BRIDGE_PROVIDER=-2204,
 I9100_BT_BRIDGE_IO=-2205,
 I9100_BT_BRIDGE_NO_PROVIDER=-2206,
 I9100_BT_BRIDGE_BOOT_MALFORMED=-2207,
 I9100_BT_BRIDGE_GENERATION=-2208
};

enum i9100_bt_provider_bridge_phase {
 I9100_BT_BRIDGE_PHASE_FREE=0,
 I9100_BT_BRIDGE_PHASE_REGISTERED=1,
 I9100_BT_BRIDGE_PHASE_STARTING=2,
 I9100_BT_BRIDGE_PHASE_LIVE=3,
 I9100_BT_BRIDGE_PHASE_FAILED=4,
 I9100_BT_BRIDGE_PHASE_CLOSING=5,
 I9100_BT_BRIDGE_PHASE_UNREGISTERING=6
};

/* Trusted external provider registration descriptor, mirroring the R182
 * haptic bridge contract shape. Registration is a capability source only:
 * the claims remain external trusted claims, never physical measurements
 * made by this bridge. The bridge never derives HCD bytes, baud, clock or
 * LPO itself; a type-1 provider must supply one real registration-lifetime
 * contract and one evidence-pin contract over the same cookie:
 * - provider_retain is called exactly once by a successful register and the
 *   matching provider_release is called only after the BT owner (and
 *   therefore every evidence callback) has been closed successfully;
 * - evidence_pin/evidence_check/evidence_release are the owner evidence
 *   primitives; evidence_pin must keep the cookie/callback identity valid
 *   until the matching evidence_release succeeds, including after
 *   revocation of new use;
 * - the bridge copies the claims, the HCD reference and the supply
 *   descriptor at registration and exposes only those copies; a later
 *   source-descriptor mutation cannot rewrite an active registration;
 * - board_data_reviewed inside the copied claims must be an external
 *   verified claim supplied by the provider; the bridge rejects a zero
 *   claim before any retain/pin/owner construction because a BT controller
 *   cannot boot on unreviewed firmware.
 * All callback identities and the cookie are captured once at registration.
 * Null or mismatched ABI/size/type/ready/callback fields are not a provider
 * and perform no allocation, retain, pin, MMIO or transport work. */
struct i9100_bt_provider_descriptor {
 uint32_t abi,size,type,ready;
 const struct i9100_bt_owner_claims *claims;
 const uint8_t *hcd;
 uint32_t hcd_bytes;
 struct i9100_wireless_supply_arbiter_handle *wsa;
 struct i9100_radio_supply supply;
 void *cookie;
 int (*provider_retain)(void *cookie);
 int (*evidence_pin)(void *cookie);
 int (*evidence_check)(void *cookie,const struct i9100_bt_owner_claims *);
 int (*evidence_release)(void *cookie);
 int (*provider_release)(void *cookie);
};

/* Caller-owned typed registration handle, same discipline as the haptic
 * bridge: self names this exact storage, generation is nonzero and matches
 * the published registration; a byte copy names the wrong self and a stale
 * generation cannot close a same-address replacement. */
struct i9100_bt_provider_registration {
 uintptr_t self;
 struct i9100_bt_provider_bridge_registration *registration;
 uint32_t generation,owned;
};

struct i9100_bt_provider_bridge_status {
 uint32_t phase,generation;
 uint32_t provider_retained,owner_owned,owner_phase;
 uint32_t evidence_pinned,parent_borrowed,share_acquired;
 uint32_t worker_created,owner_close_stage;
 int32_t last_error,owner_error,owner_cleanup_error,provider_release_error;
};

struct i9100_bt_provider_bridge_registration;

int i9100_bt_provider_bridge_register(int enabled,
 const struct i9100_bt_provider_descriptor *,
 struct i9100_bt_provider_registration *);
int i9100_bt_provider_bridge_start(struct i9100_bt_provider_registration *,
 IOService *platform);
int i9100_bt_provider_bridge_status(struct i9100_bt_provider_registration *,
 struct i9100_bt_provider_bridge_status *);
IOService *i9100_bt_provider_bridge_service_retain(
 struct i9100_bt_provider_registration *);
int i9100_bt_provider_bridge_close(struct i9100_bt_provider_registration *);
int i9100_bt_provider_bridge_unregister(struct i9100_bt_provider_registration *);

/* Explicit production boot entry. i9100bt missing or 0 is the default-OFF
 * DISABLED result with zero allocation/callback/MMIO/transport; 1 starts an
 * already registered idle provider or returns NO_PROVIDER when none exists;
 * any other value is BOOT_MALFORMED. There is no implicit provider install,
 * no automatic hardware retry, no production BTServer integration and no
 * success mapping for Disabled/NoProvider. */
int i9100_bt_provider_bridge_boot(IOService *platform);

/* Default OFF singleton bridge. Register performs no owner/parent/worker
 * work. Start is explicit and calls only the audited
 * i9100_bt_platform_owner_open/start with the captured evidence wrapper; it
 * never creates a second radio domain and never falls back to a private
 * one. Close/unregister use the owner close order first. Cleanup failure
 * preserves owner/provider debts and the registration for explicit retry;
 * the provider registration lifetime is not released while evidence or
 * owner callbacks may still be live. The bridge does not install an HCI
 * service and does not claim physical controller readiness. */
#ifdef __cplusplus
}
#endif
#endif
