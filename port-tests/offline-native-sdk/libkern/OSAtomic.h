/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only OSAtomic facade declarations for the native shared-gate
 * model. The real implementation lives in the model TU and is a real
 * __sync compare-and-swap - never a volatile pretend mutex. */
#ifndef I9100_MODEL_OSATOMIC_H
#define I9100_MODEL_OSATOMIC_H
#include <stdint.h>
typedef uint32_t UInt32;
typedef unsigned char Boolean;
#ifdef __cplusplus
extern "C" {
#endif
Boolean OSCompareAndSwap(UInt32 oldValue,UInt32 newValue,
                         volatile UInt32 *address);
#ifdef __cplusplus
}
#endif
#endif
