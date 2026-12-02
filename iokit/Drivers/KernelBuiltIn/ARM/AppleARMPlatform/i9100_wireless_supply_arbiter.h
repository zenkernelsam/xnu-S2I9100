/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_WIRELESS_SUPPLY_ARBITER_H
#define I9100_WIRELESS_SUPPLY_ARBITER_H
#include <stdint.h>
#include "i9100_peripheral_parent.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#else
typedef struct IOService IOService;
#endif
#define I9100_WSA_ABI 1U
enum {
 I9100_WSA_ARGUMENT=-1800,
 I9100_WSA_BUSY=-1801,
 I9100_WSA_DISABLED=-1802,
 I9100_WSA_IO=-1803,
 I9100_WSA_OWNER=-1804,
 I9100_WSA_PROVIDER=-1805,
 I9100_WSA_REFUSED=-1806,
 I9100_WSA_DEFERRED=-1807,
 I9100_WSA_EXHAUSTED=-1808
};
enum {
 I9100_WSA_PHASE_FREE=0,
 I9100_WSA_PHASE_BUILDING=1,
 I9100_WSA_PHASE_BOUND=2,
 I9100_WSA_PHASE_LIVE=3,
 I9100_WSA_PHASE_CLOSING=4,
 I9100_WSA_PHASE_FAILED=5
};
/* lease classes on the shared MAX8997 LDO17 / VTF 2.8V rail. The external
 * SD rootfs host (sdhci2) and the wireless host (sdhci3, BCM4330 Wi-Fi /
 * BT clients) are electrically tied to the same regulator; the arbiter
 * only ever borrows or holds it and never derives board state itself. */
enum {
 I9100_WSA_LEASE_EXTERNAL_SD=1,
 I9100_WSA_LEASE_WIRELESS=2
};
/* release causes. stop/crash/revoke/force_close are the wireless teardown
 * paths named by the hard invariant: while any external-SD lease is
 * outstanding, none of them may increment the power-off count. */
enum {
 I9100_WSA_CAUSE_NORMAL=0,
 I9100_WSA_CAUSE_STOP=1,
 I9100_WSA_CAUSE_CRASH=2,
 I9100_WSA_CAUSE_REVOKE=3,
 I9100_WSA_CAUSE_FORCE_CLOSE=4
};
/* Integrator-owned claims about the board, copied once at open and
 * validated for shape only. The arbiter NEVER treats programmed selector
 * or millivolt values as electrical proof: wiring_verified and
 * electrical_verified are hardwired to 0 in every status the arbiter
 * publishes, because the evidence base (WIRELESS-SUPPLY-EVIDENCE-20261116)
 * only documents programmed register values, not measured power. */
struct i9100_wsa_claims {
 uint32_t abi,size;
 uint32_t external_sd_present;
 uint32_t lpo_declared;
 uint32_t ldo17_selector;
 uint32_t ldo17_mv;
};
#define I9100_WSA_CLAIMS_ABI 1U
/* Trusted external evidence descriptor, same discipline as the ALS and
 * haptic owners: the integrator owns the physical board claims. power_off
 * is the ONLY power-down path the arbiter knows; it is invoked at most
 * once per live cycle and strictly only after every external-SD and
 * wireless lease has returned to zero. A closing or closed arbiter never
 * invokes it - abandoning a pending request is the safe side. pin/check/
 * release follow the established evidence discipline: pin keeps cookie,
 * callbacks and claim storage valid until the matching release; check
 * receives the arbiter's private copies; release is debt-tracked. */
struct i9100_wsa_evidence {
 uint32_t abi,size,ready;
 const struct i9100_wsa_claims *claims;
 void *cookie;
 int (*pin)(void *);
 int (*check)(void *,const struct i9100_wsa_claims *);
 int (*power_off)(void *);
 int (*release)(void *);
};
struct i9100_wireless_supply_arbiter_handle {
 uintptr_t self;
 struct i9100_wireless_supply_arbiter *arbiter;
 uint32_t generation,owned;
};
/* generation-qualified lease token: a copied or stale token cannot
 * double-release or drive a same-address replacement. */
struct i9100_wsa_lease_token {
 uintptr_t self;
 struct i9100_wireless_supply_arbiter *arbiter;
 uint32_t lease_id,arbiter_generation,lease_class,live;
};
struct i9100_wsa_status {
 uint32_t phase,generation;
 uint32_t platform_retained,evidence_pinned,parent_borrowed;
 uint32_t close_stage;
 int32_t error,cleanup_error;
 uint32_t external_sd_leases,wireless_leases,total_leases;
 uint32_t lease_high_water,leases_acquired,leases_released;
 uint32_t wireless_stop_releases,wireless_crash_releases;
 uint32_t wireless_revoke_releases,wireless_force_close_releases;
 uint32_t poweroff_requests,poweroff_pending,poweroff_count;
 uint32_t bounded_refusals,missing_lpo_refusals,missing_external_refusals;
 uint32_t wiring_verified,electrical_verified;
 uint32_t generation_exhausted;
};
/* Default-OFF host composable wireless shared-supply arbiter for the
 * MAX8997 LDO17 / VTF 2.8V rail shared by the external-SD host (sdhci2)
 * and the wireless host (sdhci3). Creation requires enabled==1, a live
 * single-authority parent borrow and a trusted evidence descriptor;
 * enabled!=1 is a plain DISABLED no-op with zero allocation, zero
 * callbacks, zero borrow, zero pin and zero MMIO. The typed handle is
 * exact-address/self/generation qualified inside one common admission
 * domain shared by open/acquire/release/poweroff_request/status/close.
 *
 * HARD INVARIANT: while any external-SD lease is outstanding, wireless
 * stop, crash, revoke or force-close paths produce a power-off count of
 * exactly zero. power_off is invoked only on a transition to zero total
 * leases with a pending request, at most once per live cycle. Wireless
 * lease acquisition is a bounded refusal when the integrator claims lack
 * the external-SD presence declaration or the LPO declaration; the
 * arbiter never implicitly derives either. close tears down in reverse
 * debt order and never invokes power_off. This is not a regulator driver,
 * not a PE hook, not an electrical verification and not a production
 * power claim: wiring_verified and electrical_verified stay 0 by
 * construction. Production coverage UNKNOWN. */
int i9100_wireless_supply_arbiter_open(int enabled,IOService *,
 const struct i9100_wsa_evidence *,
 struct i9100_wireless_supply_arbiter_handle *);
int i9100_wireless_supply_arbiter_acquire(struct i9100_wireless_supply_arbiter_handle *,
 int lease_class,struct i9100_wsa_lease_token *);
int i9100_wireless_supply_arbiter_release(struct i9100_wireless_supply_arbiter_handle *,
 struct i9100_wsa_lease_token *,int cause);
int i9100_wireless_supply_arbiter_poweroff_request(struct i9100_wireless_supply_arbiter_handle *);
int i9100_wireless_supply_arbiter_status(struct i9100_wireless_supply_arbiter_handle *,
 struct i9100_wsa_status *);
int i9100_wireless_supply_arbiter_close(struct i9100_wireless_supply_arbiter_handle *);
#ifdef __cplusplus
}
#endif
#endif
