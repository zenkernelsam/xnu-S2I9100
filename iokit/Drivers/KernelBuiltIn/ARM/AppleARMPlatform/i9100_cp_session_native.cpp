/* SPDX-License-Identifier: BSD-2-Clause */
/* Native adapter for the no-action EN diagnostic snapshot: borrow
 * the live native enumerator, capture under the real EN io.lock via
 * the C helper, unborrow exactly once. Nothing is retained. Every
 * nonzero return leaves `out` completely untouched - the caller
 * must not consume it. */
#include "i9100_cp_session_native.h"
int i9100_cp_session_native_en_snapshot(int enabled,
	i9100_usb_enum_native *en_n,struct i9100_en_snapshot *out)
{
	struct i9100_usb_enum *core;
	int rc;
	if(enabled!=1)return I9100_CPS_DISABLED;
	if(!en_n||!out)return I9100_CPS_ARGUMENT;
	if((uintptr_t)out&(alignof(struct i9100_en_snapshot)-1))
		return I9100_CPS_ARGUMENT;
	/* The EN owner's own extent API bounds the REAL private object
	 * [n, n+sizeof(*n)) - prefix, core and the reserved/borrows
	 * tail - before any borrow attempt.  An out touching any byte
	 * of the true allocation is ARGUMENT; nothing is written and
	 * no borrow is taken. */
	if(i9100_usb_enum_native_output_separate(en_n,out,sizeof(*out)))
		return I9100_CPS_ARGUMENT;
	rc=i9100_usb_enum_native_borrow(en_n);
	if(rc)return rc;
	core=i9100_usb_enum_native_core(en_n);
	if(!core){i9100_usb_enum_native_unborrow(en_n);
		return I9100_ENUM_ARGUMENT;}
	rc=i9100_cp_session_en_snapshot(1,core,out);
	i9100_usb_enum_native_unborrow(en_n);
	return rc;
}
