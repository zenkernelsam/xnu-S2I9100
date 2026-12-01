/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_MODEM_PLATFORM_OWNER_H
#define I9100_MODEM_PLATFORM_OWNER_H
#include <stdint.h>
#include "i9100_peripheral_parent.h"
#include "i9100_usb_phy_shared_native.h"
#include "i9100_hsic_host_native.h"
#include "i9100_ehci_host_native.h"
#include "i9100_usb_enumeration_native.h"
#include "i9100_usb_device_broker_native.h"
#include "i9100_sipc4_transport_native.h"
#include "i9100_modem_cp_native.h"
#include "i9100_cp_session.h"
#ifdef __cplusplus
class IOService;
extern "C" {
#else
typedef struct IOService IOService;
#endif

#define I9100_MODEM_OWNER_ABI 1U
#define I9100_MODEM_OWNER_CLAIMS_ABI 1U
#define I9100_MODEM_OWNER_EVIDENCE_ABI 1U
#define I9100_MODEM_OWNER_HSIC_PORT 1U

enum {
 I9100_MODEM_OWNER_ARGUMENT=-2900,
 I9100_MODEM_OWNER_BUSY=-2901,
 I9100_MODEM_OWNER_DISABLED=-2902,
 I9100_MODEM_OWNER_IO=-2903,
 I9100_MODEM_OWNER_OWNER=-2904,
 I9100_MODEM_OWNER_PROVIDER=-2905,
 I9100_MODEM_OWNER_REFUSED=-2906,
 I9100_MODEM_OWNER_FAULT=-2907,
 I9100_MODEM_OWNER_EXHAUSTED=-2908
};

enum {
 I9100_MODEM_OWNER_PHASE_FREE=0,
 I9100_MODEM_OWNER_PHASE_BUILDING=1,
 I9100_MODEM_OWNER_PHASE_BOUND=2,
 I9100_MODEM_OWNER_PHASE_LIVE=3,
 I9100_MODEM_OWNER_PHASE_CLOSING=4,
 I9100_MODEM_OWNER_PHASE_FAILED=5
};

/* Integrator-owned board/HSIC/SIPC4 claims for R192 modem platform owner.
 * - hsic_port must be 1 (GT-I9100 XMM6260 HSIC0/EHCI port2).
 * - sipc4_version must be 40, 41 or 42; sipc4_aligned must be 0 or 1.
 * - usbotg (bit13) is shared with CDC via i9100_usb_phy_shared_native and
 *   is never force-gated off by HSIC teardown.
 * - Boot ROM (058b:0041) and maintenance CDC (0525:a4a7) are explicitly
 *   refused; zero fabricated AT/SIM/cellular/ONLINE replies are ever emitted;
 *   I9100_CMD_DECLARED in EN snapshots is descriptor syntax-only. */
struct i9100_modem_owner_claims {
 uint32_t abi,size;
 uint32_t board_data_reviewed;
 uint32_t hsic_wiring_reviewed;
 uint32_t usbotg_shared_reviewed;
 uint32_t eur_u1_verified;
 uint32_t hsic_port;
 uint32_t sipc4_version;
 uint32_t sipc4_aligned;
 uint32_t enum_deadline_us;
};

struct i9100_modem_owner_evidence {
 uint32_t abi,size,ready;
 const struct i9100_modem_owner_claims *claims;
 void *cmu_window;
 const struct i9100_hsic_host_maps *hsic_maps;
 int (*irq_status)(void *cookie);
 void *irq_cookie;
 void *cookie;
 int (*pin)(void *);
 int (*check)(void *,const struct i9100_modem_owner_claims *);
 int (*release)(void *);
};

struct i9100_modem_platform_owner;

struct i9100_modem_platform_owner_handle {
 uintptr_t self;
 struct i9100_modem_platform_owner *owner;
 uint32_t generation,owned;
};

struct i9100_modem_owner_status {
 uint32_t phase,generation;
 uint32_t evidence_pinned,parent_borrowed;
 uint32_t phy_open,hsic_res_held,hsic_open,ehci_open;
 uint32_t enum_open,broker_open,sipc4_open,cp_open;
 uint32_t close_stage;
 uint16_t enum_vid,enum_pid;
 int32_t error,cleanup_error;
};

/* Default-OFF R192 Modem / HSIC platform owner composing the 7-layer real
 * native chain: usb_phy_shared_native -> hsic_host_native -> ehci_host_native
 * -> usb_enum_native -> usb_device_broker_native -> sipc4_transport_native
 * + modem_cp_native + diagnostic cp_session_en_snapshot.
 * Strict reverse teardown: hsic_host_native_close MUST succeed before
 * i9100_usb_phy_shared_native_hsic_put, and hsic_put before phy_close. */
int i9100_modem_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_modem_owner_evidence *,
 struct i9100_modem_platform_owner_handle *);
int i9100_modem_platform_owner_start(struct i9100_modem_platform_owner_handle *);
int i9100_modem_platform_owner_en_snapshot(
 struct i9100_modem_platform_owner_handle *,struct i9100_en_snapshot *);
int i9100_modem_platform_owner_status(
 struct i9100_modem_platform_owner_handle *,struct i9100_modem_owner_status *);
int i9100_modem_platform_owner_stop(struct i9100_modem_platform_owner_handle *);
int i9100_modem_platform_owner_close(struct i9100_modem_platform_owner_handle *);

#ifdef I9100_MODEM_OWNER_MODEL_HOOK
void i9100_modem_owner_model_force_generation_exhausted(void);
#endif

#ifdef __cplusplus
}
#endif
#endif
