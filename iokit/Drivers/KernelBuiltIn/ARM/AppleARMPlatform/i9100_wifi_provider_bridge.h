/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_WIFI_PROVIDER_BRIDGE_H
#define I9100_WIFI_PROVIDER_BRIDGE_H
#include "i9100_wifi_platform_owner.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#else
typedef struct IOService IOService;
#endif

#define I9100_WIFI_PROVIDER_BRIDGE_ABI 1U

enum i9100_wifi_provider_bridge_error {
 I9100_WIFI_BRIDGE_ARGUMENT=-2300,
 I9100_WIFI_BRIDGE_DISABLED=-2301,
 I9100_WIFI_BRIDGE_BUSY=-2302,
 I9100_WIFI_BRIDGE_OWNER=-2303,
 I9100_WIFI_BRIDGE_PROVIDER=-2304,
 I9100_WIFI_BRIDGE_IO=-2305,
 I9100_WIFI_BRIDGE_NO_PROVIDER=-2306,
 I9100_WIFI_BRIDGE_BOOT_MALFORMED=-2307,
 I9100_WIFI_BRIDGE_GENERATION=-2308
};

enum i9100_wifi_provider_bridge_phase {
 I9100_WIFI_BRIDGE_PHASE_FREE=0,
 I9100_WIFI_BRIDGE_PHASE_REGISTERED=1,
 I9100_WIFI_BRIDGE_PHASE_STARTING=2,
 I9100_WIFI_BRIDGE_PHASE_LIVE=3,
 I9100_WIFI_BRIDGE_PHASE_FAILED=4,
 I9100_WIFI_BRIDGE_PHASE_CLOSING=5,
 I9100_WIFI_BRIDGE_PHASE_UNREGISTERING=6
};

/* Trusted external provider registration descriptor, aligned with R182/R186.
 * Registration is a capability source only: claims remain external reviewed
 * claims, never physical measurements made by this bridge. The bridge copies
 * the descriptor and claims at registration and pins r->descriptor.claims to
 * its private copy. provider_retain runs once at register; provider_release
 * runs only after the Wi-Fi platform owner has closed cleanly. */
struct i9100_wifi_provider_descriptor {
 uint32_t abi,size,type,ready;
 const struct i9100_wifi_owner_claims *claims;
 const uint8_t *firmware;
 const uint8_t *nvram;
 struct i9100_wireless_supply_arbiter_handle *wsa;
 struct i9100_radio_supply supply;
 void *cookie;
 int (*provider_retain)(void *cookie);
 int (*evidence_pin)(void *cookie);
 int (*evidence_check)(void *cookie,const struct i9100_wifi_owner_claims *);
 int (*evidence_release)(void *cookie);
 int (*provider_release)(void *cookie);
};

struct i9100_wifi_provider_bridge_registration;

/* Caller-owned fixed-address typed registration handle. */
struct i9100_wifi_provider_registration {
 uintptr_t self;
 struct i9100_wifi_provider_bridge_registration *registration;
 uint32_t generation,owned;
};

struct i9100_wifi_provider_bridge_status {
 uint32_t phase,generation;
 uint32_t provider_retained,owner_owned,owner_phase;
 uint32_t evidence_pinned,parent_borrowed,share_acquired;
 uint32_t powered,session_opened,boot_staged;
 uint32_t worker_created,worker_started,irq_opened,irq_enabled;
 int32_t last_error,owner_error,owner_cleanup_error,provider_release_error;
};

int i9100_wifi_provider_bridge_register(int enabled,
 const struct i9100_wifi_provider_descriptor *,
 struct i9100_wifi_provider_registration *);
int i9100_wifi_provider_bridge_start(struct i9100_wifi_provider_registration *,
 IOService *platform);
int i9100_wifi_provider_bridge_status(struct i9100_wifi_provider_registration *,
 struct i9100_wifi_provider_bridge_status *);
IOService *i9100_wifi_provider_bridge_service_retain(
 struct i9100_wifi_provider_registration *);
int i9100_wifi_provider_bridge_close(struct i9100_wifi_provider_registration *);
int i9100_wifi_provider_bridge_unregister(struct i9100_wifi_provider_registration *);

/* Explicit production boot entry. i9100wifi missing or 0 -> DISABLED with
 * zero allocation/callback/MMIO; 1 -> starts an already registered provider
 * or returns NO_PROVIDER when none exists; any other value -> BOOT_MALFORMED.
 * No implicit provider install, no scan, no RF authorization, no wpa hook. */
int i9100_wifi_provider_bridge_boot(IOService *platform);

#ifdef __cplusplus
}
#endif
#endif
