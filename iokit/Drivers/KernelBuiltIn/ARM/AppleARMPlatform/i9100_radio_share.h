/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_RADIO_SHARE_H
#define I9100_RADIO_SHARE_H
#include <stdint.h>
#include "i9100_radio_native.h"
#include "i9100_wireless_supply_arbiter.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Shared wireless radio coordination domain: exactly one i9100_radio_native
 * instance is ever open on this board, because open binds uart+sdio and
 * claims all four wireless GPIOs at once. BT (R185) and Wi-Fi (R187) owners
 * must therefore NEVER call i9100_radio_native_open independently; they
 * acquire a share handle here. The first acquirer takes the single WSA
 * WIRELESS lease for the domain and opens the native radio with the
 * integrator supply; later acquirers share the same instance under an
 * atomic refcount. The last release closes the native radio and only then
 * releases the WSA lease, so the shared rail stays borrowed for exactly
 * as long as any wireless client survives. Default OFF, generation-typed
 * handles, CAS-managed lifetime, reverse debt ordering on teardown. */
enum {
 I9100_RADIO_SHARE_ARGUMENT=-2400,
 I9100_RADIO_SHARE_BUSY=-2401,
 I9100_RADIO_SHARE_DISABLED=-2402,
 I9100_RADIO_SHARE_IO=-2403,
 I9100_RADIO_SHARE_OWNER=-2404,
 I9100_RADIO_SHARE_PROVIDER=-2405,
 I9100_RADIO_SHARE_REFUSED=-2406
};
struct i9100_radio_share;
struct i9100_radio_share_status {
 uint32_t open,refcount,generation,radio_open,lease_live,closing;
 int32_t error,cleanup_error;
};
int i9100_radio_share_acquire(int enabled,struct i9100_peripheral_native *parent,
 const struct i9100_radio_supply *supply,int eur_u1_verified,
 struct i9100_wireless_supply_arbiter_handle *wsa,struct i9100_radio_share **out);
/* borrow the shared native radio instance; the borrow is valid only while
 * the share handle is alive. Never closes or reopens the domain. */
int i9100_radio_share_radio(struct i9100_radio_share *,struct i9100_radio_native **out);
int i9100_radio_share_status(struct i9100_radio_share *,struct i9100_radio_share_status *);
int i9100_radio_share_release(struct i9100_radio_share **);
#ifdef __cplusplus
}
#endif
#endif
