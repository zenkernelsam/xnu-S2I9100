/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_CP_SESSION_NATIVE_H
#define I9100_CP_SESSION_NATIVE_H
#include "i9100_cp_session.h"
#include "i9100_usb_enumeration_native.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Temporary EN loan capture: enabled!=1 refuses BEFORE the native
 * pointer is dereferenced or borrowed. The caller (a live EN owner,
 * serialized externally) guarantees en_n cannot be closed/freed from
 * entry until borrow returns; the successful borrow then pins the
 * object for the core capture and the real native close reports
 * BUSY inside that window. The unborrow is void, never refuses and
 * pairs exactly once per borrow. An `out` overlapping ANY byte of
 * the real private object extent [n, n+sizeof(*n)) - the native
 * prefix, the whole core and the reserved/borrows tail - is refused
 * BEFORE the borrow via the EN owner's own
 * i9100_usb_enum_native_output_separate() check (a pure address
 * query: no borrow, no lock, no writes), and every nonzero return
 * writes nothing: the caller must not consume a failed out. No
 * parent pointer, CP handle or running-CP adoption is retained
 * anywhere. */
int i9100_cp_session_native_en_snapshot(int enabled,
	i9100_usb_enum_native *en_n,struct i9100_en_snapshot *out);
#ifdef __cplusplus
}
#endif
#endif
