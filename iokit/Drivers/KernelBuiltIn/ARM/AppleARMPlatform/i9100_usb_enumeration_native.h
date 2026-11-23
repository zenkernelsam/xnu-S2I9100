/* SPDX-License-Identifier: BSD-2-Clause */
/* Native (IOKit/IOLock) adapter for the USB enumeration consumer.
 * Borrows an open i9100_ehci_host_native (its core object is
 * stable for the adapter lifetime); the consumer lease lives on
 * the EHCI core - controller close refuses while this object is
 * open.  Default OFF, no self-registration. */
#ifndef I9100_USB_ENUMERATION_NATIVE_H
#define I9100_USB_ENUMERATION_NATIVE_H
#include "i9100_usb_enumeration.h"
#include "i9100_ehci_host_native.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct i9100_usb_enum_native i9100_usb_enum_native;
/* Open on an already-enabled EHCI native.  Fails with
 * I9100_EHCI_DISABLED unless enabled==1 and the EHCI core is
 * ready; only one instance exists at a time (global lease). */
int i9100_usb_enum_native_open(int enabled,
	i9100_ehci_host_native *ehci,i9100_usb_enum_native **out);
int i9100_usb_enum_native_enumerate(i9100_usb_enum_native *,
	unsigned port,unsigned deadline_us);
int i9100_usb_enum_native_cancel(i9100_usb_enum_native *);
/* Copy the latched result (stable when not running). */
int i9100_usb_enum_native_result(i9100_usb_enum_native *,
	struct i9100_usb_enum_result *out);
/* Close: own-transfer cancel + consumer-lease release; the EHCI
 * controller can then close normally.  Idempotent. */
int i9100_usb_enum_native_close(i9100_usb_enum_native **);
#ifdef __cplusplus
}
#endif
#endif
