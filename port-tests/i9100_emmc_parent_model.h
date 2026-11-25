/* SPDX-License-Identifier: BSD-2-Clause */
/* R125 eMMC parent-borrow model facade. This header is compiled as the
 * single native-parent model TU: it literally includes the R124-canonical
 * staged i9100_peripheral_native.cpp (4 unapplied delta patches: gpio2
 * shared gate + atomic single-owner reservation + safe borrow/release +
 * kernel-lifetime bootstrap) via the checker-bound
 * I9100_EMMC_PARENT_STAGED macro, then exposes extern "C" observers for
 * the file-static authority cells so the eMMC boot model can prove real
 * children counts, reservation op and root pin without touching them.
 * Host services (IOMalloc/IOLock/IOSimpleLock/IOMemoryDescriptor map
 * backing/PE_parse/ml interrupt facade/fixture clock) come from the real eMMC
 * storage/native model chain at link time - the parent's 0x11400000/
 * 0x11000000/0x03860000/0x10030000/0x10490000/0x13870000/0x138c0000/
 * 0x138d0000/0x13800000/0x12540000 maps resolve through the SAME
 * physaddr->backing table the eMMC native maps 0x12550000/0x10030000/
 * 0x11000000/0x10490000/0x10000000 through, so CMU/GPIO/GIC are one
 * shared register memory, not two. No mock borrower, no duplicated
 * control path: borrow/release/hold/native open/close are the real
 * staged TU functions. Nothing here is a production callback. */
#ifndef I9100_EMMC_PARENT_MODEL_H
#define I9100_EMMC_PARENT_MODEL_H
#include I9100_EMMC_PARENT_STAGED
extern "C" int ad_parent_op(void)
{return (int)__sync_fetch_and_add(&single_op,0);}
extern "C" uintptr_t ad_parent_owner(void)
{return (uintptr_t)__sync_fetch_and_add(&single_owner,0);}
extern "C" uintptr_t ad_parent_build(void)
{return (uintptr_t)__sync_fetch_and_add(&single_build,0);}
extern "C" int ad_parent_state(void)
{return (int)__sync_fetch_and_add(&single_state,0);}
extern "C" int ad_parent_boot_state(void)
{return (int)__sync_fetch_and_add(&boot_state,0);}
extern "C" int ad_parent_boot_failure(void)
{return __sync_fetch_and_add(&boot_failure,0);}
extern "C" int ad_parent_root(void)
{return (int)__sync_fetch_and_add(&single_root,0);}
extern "C" int ad_parent_root_hold(void)
{return (int)__sync_fetch_and_add(&single_root_hold.owned,0);}
extern "C" unsigned ad_parent_children(void)
{i9100_peripheral_native *o=(i9100_peripheral_native *)
  __sync_fetch_and_add(&single_owner,0);
 return o?__sync_fetch_and_add(&o->children,0):0U;}
extern "C" uintptr_t ad_parent_reg(unsigned index)
{i9100_peripheral_native *o=(i9100_peripheral_native *)
  __sync_fetch_and_add(&single_owner,0);
 return o&&index<MAP_COUNT?(uintptr_t)o->regs[index]:0;}
#endif
