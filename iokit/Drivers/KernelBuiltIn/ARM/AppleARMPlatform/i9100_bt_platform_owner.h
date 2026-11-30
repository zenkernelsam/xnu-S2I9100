/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_BT_PLATFORM_OWNER_H
#define I9100_BT_PLATFORM_OWNER_H
#include <stdint.h>
#include "i9100_peripheral_parent.h"
#include "i9100_radio_share.h"
#include "i9100_bt_worker.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#else
typedef struct IOService IOService;
#endif
#define I9100_BT_OWNER_ABI 1U
enum {
 I9100_BT_OWNER_ARGUMENT=-2500,
 I9100_BT_OWNER_BUSY=-2501,
 I9100_BT_OWNER_DISABLED=-2502,
 I9100_BT_OWNER_IO=-2503,
 I9100_BT_OWNER_OWNER=-2504,
 I9100_BT_OWNER_PROVIDER=-2505,
 I9100_BT_OWNER_REFUSED=-2506,
 I9100_BT_OWNER_FAULT=-2507,
 I9100_BT_OWNER_EXHAUSTED=-2508
};
enum {
 I9100_BT_OWNER_PHASE_FREE=0,
 I9100_BT_OWNER_PHASE_BUILDING=1,
 I9100_BT_OWNER_PHASE_BOUND=2,
 I9100_BT_OWNER_PHASE_LIVE=3,
 I9100_BT_OWNER_PHASE_CLOSING=4,
 I9100_BT_OWNER_PHASE_FAILED=5
};
/* Integrator-owned board/controller claims. hcd_sha256 is the whole-file
 * digest validated against i9100_bcm_fw_kernel_sha256 by the integrator;
 * factory_bdaddr_hci is HCI wire order, never Ethernet MAC order. The
 * owner never derives baud, clock or LPO: missing declarations are a
 * bounded refusal, not an inference opportunity. */
struct i9100_bt_owner_claims {
 uint32_t abi,size;
 uint32_t board_data_reviewed;
 uint32_t lpo_declared;
 uint32_t verified_uart_clock_hz;
 uint32_t baud;
 uint32_t fraction;
 uint32_t ram_base,ram_bytes,launch_address,timeout_ms;
 uint32_t eur_u1_verified;
 /* expected controller versions pinned by the integrator: the boot contract
  * verifies the controller-reported versions against these exact claims, so
  * a firmware/board mismatch is a bounded refusal rather than a brick. */
 struct i9100_bt_version rom,patched;
 uint8_t hcd_sha256[32];
 uint8_t factory_bdaddr_hci[6];
 uint8_t pad[2];
};
#define I9100_BT_OWNER_CLAIMS_ABI 1U
/* Trusted external evidence descriptor. pin keeps cookie/callbacks/claim
 * storage valid until the matching release; check receives the owner's
 * private copies. hcd points at the reviewed controller firmware bytes
 * (the worker copies them privately); hcd_bytes must be within
 * I9100_BT_HCD_MAX. supply is forwarded to the shared radio domain. */
/* the WSA handle is integrator-owned: the platform layer opens the supply
 * arbiter once and lends the handle so the shared radio domain can take
 * its single WIRELESS lease. */
struct i9100_bt_owner_evidence {
 uint32_t abi,size,ready;
 const struct i9100_bt_owner_claims *claims;
 const uint8_t *hcd;
 uint32_t hcd_bytes;
 struct i9100_wireless_supply_arbiter_handle *wsa;
 struct i9100_radio_supply supply;
 void *cookie;
 int (*pin)(void *);
 int (*check)(void *,const struct i9100_bt_owner_claims *);
 int (*release)(void *);
};
struct i9100_bt_platform_owner_handle {
 uintptr_t self;
 struct i9100_bt_platform_owner *arbiter;
 uint32_t generation;
 uint32_t owned;
};
struct i9100_bt_owner_status {
 uint32_t phase,generation,radio_shared,worker_created,worker_started;
 uint32_t boot_ready,boot_fault,bt_address_valid;
 uint32_t bounded_refusals,missing_hcd_refusals,missing_baud_refusals,missing_lpo_refusals;
 int32_t error,cleanup_error;
 struct i9100_bt_worker_status worker;
};
/* Default OFF. open() binds evidence and claims only - zero GPIO, zero
 * MMIO, zero radio contact (BOUND). start() acquires the shared wireless
 * radio domain (which itself takes the single WSA WIRELESS lease), creates
 * the bt worker with privately copied HCD and begins the bootstrap. The
 * owner never powers rails, never infers LPO/baud/clock, never joins the
 * production BTServer path, and never calls worker synchronous or stream
 * interfaces while holding its own lock. close() tears down in strict
 * reverse debt order: worker stop -> worker destroy -> radio share
 * release -> evidence release -> platform release -> parent release. */
int i9100_bt_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_bt_owner_evidence *ev,struct i9100_bt_platform_owner_handle *out);
int i9100_bt_platform_owner_start(struct i9100_bt_platform_owner_handle *h);
int i9100_bt_platform_owner_stop(struct i9100_bt_platform_owner_handle *h);
int i9100_bt_platform_owner_status(struct i9100_bt_platform_owner_handle *h,struct i9100_bt_owner_status *s);
int i9100_bt_platform_owner_close(struct i9100_bt_platform_owner_handle *h);
#ifdef __cplusplus
}
#endif
#endif
