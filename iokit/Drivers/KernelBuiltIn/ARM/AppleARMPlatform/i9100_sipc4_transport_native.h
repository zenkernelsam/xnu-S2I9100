/* SPDX-License-Identifier: BSD-2-Clause */
/* Native (IOKit/IOLock/IOMalloc) adapter for the bounded SIPC4
 * transport.  Borrows an open i9100_usb_device_broker_native - a
 * real native borrow pins the broker against close/dispose
 * BEFORE its raw core is ever read; once the transport core's
 * own broker child hold has landed, the temporary construction
 * loan is discharged and the child hold remains the real guard.
 * Default OFF, opt-in only, no self-registration - no modem
 * power/reset/firmware/RIL/RIL service. */
#ifndef I9100_SIPC4_TRANSPORT_NATIVE_H
#define I9100_SIPC4_TRANSPORT_NATIVE_H
#include "i9100_sipc4_transport.h"
#include "i9100_usb_device_broker_native.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct i9100_sipc4_transport_native
	i9100_sipc4_transport_native;
/* Open on an already-opened broker native: fails
 * I9100_EHCI_DISABLED unless enabled==1, ARGUMENT on a dead
 * parent, BUSY on the global lease conflict, and propagates the
 * transport core's pin/config refusal unchanged.  Only one
 * instance exists at a time (global lease).  `version` must be
 * the reviewed 40/41/42 and `aligned` 0/1; `consumer` is the
 * single principal allowed to collect messages. */
int i9100_sipc4_transport_native_open(int enabled,
	i9100_usb_device_broker_native *bk,unsigned version,
	int aligned,uintptr_t consumer,
	i9100_sipc4_transport_native **out);
int i9100_sipc4_transport_native_send(
	i9100_sipc4_transport_native *,uintptr_t owner,
	unsigned pipe,unsigned channel,unsigned control,
	const uint8_t *payload,unsigned length,uint64_t *job);
int i9100_sipc4_transport_native_tx_cancel(
	i9100_sipc4_transport_native *,uint64_t job,uintptr_t owner);
int i9100_sipc4_transport_native_tx_collect(
	i9100_sipc4_transport_native *,uint64_t job,uintptr_t owner,
	struct i9100_s4t_tx_result *);
int i9100_sipc4_transport_native_pump(
	i9100_sipc4_transport_native *,unsigned budget);
int i9100_sipc4_transport_native_recv(
	i9100_sipc4_transport_native *,uintptr_t consumer,
	unsigned pipe,struct i9100_s4t_message *,uint8_t *dst,
	unsigned cap,unsigned *n);
int i9100_sipc4_transport_native_invalidate(
	i9100_sipc4_transport_native *);
/* Borrowed core for in-process consumers: DIAGNOSTIC ONLY, never
 * a lifetime guarantee - take a real borrow first so a
 * concurrent close() reports BUSY instead of freeing. */
struct i9100_sipc4_transport *i9100_sipc4_transport_native_core(
	i9100_sipc4_transport_native *);
int i9100_sipc4_transport_native_borrow(
	i9100_sipc4_transport_native *);
void i9100_sipc4_transport_native_unborrow(
	i9100_sipc4_transport_native *);
/* Close: releases the broker child pin last.  BUSY keeps the
 * object for the same owner to retry; borrows pin it. */
int i9100_sipc4_transport_native_close(
	i9100_sipc4_transport_native **);
#ifdef __cplusplus
}
#endif
#endif
