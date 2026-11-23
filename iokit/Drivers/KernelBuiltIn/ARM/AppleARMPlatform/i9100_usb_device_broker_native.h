/* SPDX-License-Identifier: BSD-2-Clause */
/* Native (IOKit/IOLock/IOMalloc) adapter for the USB device
 * broker.  Borrows an open i9100_usb_enum_native - a real native
 * borrow pins the parent EN against close/dispose BEFORE its raw
 * core is ever read; once the broker core's own EN child hold
 * has landed, the temporary construction loan is discharged and
 * the child hold remains the real guard.  Default OFF, opt-in
 * only, no self-registration. */
#ifndef I9100_USB_DEVICE_BROKER_NATIVE_H
#define I9100_USB_DEVICE_BROKER_NATIVE_H
#include "i9100_usb_device_broker.h"
#include "i9100_usb_enumeration_native.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct i9100_usb_device_broker_native
	i9100_usb_device_broker_native;
/* Open on an already-opened enumeration native: fails
 * I9100_EHCI_DISABLED unless enabled==1, ARGUMENT on a dead
 * parent, BUSY on a global lease conflict, and propagates the
 * broker core's binding/registration refusal unchanged.  Only
 * one instance exists at a time (global lease). */
int i9100_usb_device_broker_native_open(int enabled,
	i9100_usb_enum_native *en,
	i9100_usb_device_broker_native **out);
int i9100_usb_device_broker_native_reserve(
	i9100_usb_device_broker_native *,uintptr_t owner,uint64_t *);
uint8_t *i9100_usb_device_broker_native_payload(
	i9100_usb_device_broker_native *,uint64_t token,unsigned *cap);
int i9100_usb_device_broker_native_submit(
	i9100_usb_device_broker_native *,uint64_t token,
	unsigned pipe,unsigned dir,unsigned data_len,
	unsigned flags,unsigned timeout_us);
int i9100_usb_device_broker_native_clear_halt(
	i9100_usb_device_broker_native *,uint64_t token,
	unsigned pipe,unsigned dir,unsigned timeout_us);
int i9100_usb_device_broker_native_poll(
	i9100_usb_device_broker_native *);
int i9100_usb_device_broker_native_cancel(
	i9100_usb_device_broker_native *,uint64_t token);
int i9100_usb_device_broker_native_collect(
	i9100_usb_device_broker_native *,uint64_t token,
	struct i9100_usb_broker_result *,uint8_t *dst,
	unsigned cap,unsigned *n);
int i9100_usb_device_broker_native_status(
	i9100_usb_device_broker_native *,unsigned pipe,unsigned dir,
	struct i9100_ehci_ep_status *);
int i9100_usb_device_broker_native_invalidate(
	i9100_usb_device_broker_native *);
/* Borrowed core for in-process consumers: DIAGNOSTIC ONLY, never
 * a lifetime guarantee - take a real borrow first so a
 * concurrent close() reports BUSY instead of freeing. */
struct i9100_usb_device_broker *i9100_usb_device_broker_native_core(
	i9100_usb_device_broker_native *);
int i9100_usb_device_broker_native_borrow(
	i9100_usb_device_broker_native *);
void i9100_usb_device_broker_native_unborrow(
	i9100_usb_device_broker_native *);
/* Close: endpoint unbind + EN child-hold release.  BUSY keeps
 * the object for the same owner to retry; borrows pin it. */
int i9100_usb_device_broker_native_close(
	i9100_usb_device_broker_native **);
#ifdef __cplusplus
}
#endif
#endif
