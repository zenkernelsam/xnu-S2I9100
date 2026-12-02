/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_WIFI_PLATFORM_OWNER_H
#define I9100_WIFI_PLATFORM_OWNER_H
#include <stdint.h>
#include "i9100_peripheral_parent.h"
#include "i9100_radio_share.h"
#include "i9100_bcm_worker.h"
#include "i9100_bcm_irq.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#else
typedef struct IOService IOService;
#endif
#define I9100_WIFI_OWNER_ABI 1U
enum {
 I9100_WIFI_OWNER_ARGUMENT=-2400,
 I9100_WIFI_OWNER_BUSY=-2401,
 I9100_WIFI_OWNER_DISABLED=-2402,
 I9100_WIFI_OWNER_IO=-2403,
 I9100_WIFI_OWNER_OWNER=-2404,
 I9100_WIFI_OWNER_PROVIDER=-2405,
 I9100_WIFI_OWNER_REFUSED=-2406,
 I9100_WIFI_OWNER_FAULT=-2407,
 I9100_WIFI_OWNER_EXHAUSTED=-2408
};
enum {
 I9100_WIFI_OWNER_PHASE_FREE=0,
 I9100_WIFI_OWNER_PHASE_BUILDING=1,
 I9100_WIFI_OWNER_PHASE_BOUND=2,
 I9100_WIFI_OWNER_PHASE_LIVE=3,
 I9100_WIFI_OWNER_PHASE_CLOSING=4,
 I9100_WIFI_OWNER_PHASE_FAILED=5
};
/* HWAKE trigger form enumeration. The EUR U1 board wires BCM4330 host-wake
 * to GPX2.5 as a falling-edge source; the mainline reference design uses a
 * level-high form. The owner never guesses: a claim that does not match the
 * reviewed board reality is a bounded refusal. For U1_LOWEDGE, start() opens
 * the masked GPX2.5/EINT21/GIC64 bcm_irq composition without calling
 * irq_enable (irq_opened=1, irq_enabled=0). */
enum {
 I9100_WIFI_HWAKE_UNDECLARED=0,
 I9100_WIFI_HWAKE_U1_LOWEDGE=1,
 I9100_WIFI_HWAKE_MAINLINE_LEVEL_HIGH=2
};
/* Integrator-owned board/controller claims. The owner never derives clock,
 * firmware identity or wake wiring: missing declarations are a bounded
 * refusal, not an inference opportunity. fw_sha256/nvram_sha256 pin the
 * externally reviewed firmware staging artifacts; firmware_bytes/nvram_bytes
 * declare exact staging sizes. */
struct i9100_wifi_owner_claims {
 uint32_t abi,size;
 uint32_t board_data_reviewed;
 uint32_t lpo_declared;
 uint32_t verified_sclk_mmc3_hz;
 uint32_t hwake_form;
 uint32_t eur_u1_verified;
 uint32_t firmware_bytes,nvram_bytes;
 uint32_t poll_us;
 /* expected chip revision pinned by the integrator: the probed controller
  * must match exactly, so a board/firmware mismatch is a bounded refusal.
  * verified_factory_mac pins the nvram factory MAC in Ethernet order. */
 uint32_t chip_revision;
 uint8_t verified_factory_mac[6];
 uint8_t fw_sha256[32];
 uint8_t nvram_sha256[32];
 uint8_t pad[6];
};
#define I9100_WIFI_OWNER_CLAIMS_ABI 1U
/* Trusted external evidence descriptor. pin keeps cookie/callbacks/claim
 * storage valid until the matching release; check receives the owner's
 * private copies. firmware/nvram point at reviewed staging bytes (the owner
 * copies them privately through the firmware chain). supply is forwarded to
 * the shared radio domain. The WSA handle is integrator-owned: the platform
 * layer opens the supply arbiter once and lends the handle so the shared
 * radio domain can take its single WIRELESS lease. */
struct i9100_wifi_owner_evidence {
 uint32_t abi,size,ready;
 const struct i9100_wifi_owner_claims *claims;
 const uint8_t *firmware;
 const uint8_t *nvram;
 struct i9100_wireless_supply_arbiter_handle *wsa;
 struct i9100_radio_supply supply;
 void *cookie;
 int (*pin)(void *);
 int (*check)(void *,const struct i9100_wifi_owner_claims *);
 int (*release)(void *);
};
#define I9100_WIFI_OWNER_EVIDENCE_ABI 1U
struct i9100_wifi_platform_owner_handle {
 uintptr_t self;
 struct i9100_wifi_platform_owner *arbiter;
 uint32_t generation;
 uint32_t owned;
};
struct i9100_wifi_owner_status {
 uint32_t phase,generation;
 uint32_t evidence_pinned,parent_borrowed,share_acquired,powered,session_opened;
 uint32_t boot_staged,worker_created,worker_started,irq_opened,irq_enabled;
 int32_t error,cleanup_error;
};
/* Lifecycle discipline, mirroring the R185 BT owner with the deeper Wi-Fi
 * chain. open: validate evidence, pin+check claims, borrow the peripheral
 * parent, acquire the shared radio domain WIRELESS lease, power the Wi-Fi
 * domain, open the SDIO3 native session, stage firmware through the bcm boot
 * chain and create the worker - the handle is BOUND, nothing is running.
 * start: start the worker; the HWAKE IRQ composition opens only when the
 * claimed trigger form is implemented and matches the reviewed board.
 * stop: full quiesce in strict reverse order - bcm_irq_close, worker
 * disconnect/abort, worker_destroy, power off, share release; a restart
 * crosses a new power generation because the SDIO session is
 * single-generation. close: complete reverse teardown, parent release,
 * evidence release. No firmware scan, no RF transmission authorization, no
 * production wpa supplicant integration. */
int i9100_wifi_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_wifi_owner_evidence *,struct i9100_wifi_platform_owner_handle *);
int i9100_wifi_platform_owner_start(struct i9100_wifi_platform_owner_handle *);
int i9100_wifi_platform_owner_stop(struct i9100_wifi_platform_owner_handle *);
int i9100_wifi_platform_owner_status(struct i9100_wifi_platform_owner_handle *,
 struct i9100_wifi_owner_status *);
int i9100_wifi_platform_owner_close(struct i9100_wifi_platform_owner_handle *);
#ifdef __cplusplus
}
#endif
#endif
