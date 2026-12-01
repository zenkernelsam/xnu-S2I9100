/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef _PEXPERT_ARM_I9100_BOOTARGS_CACHE_H_
#define _PEXPERT_ARM_I9100_BOOTARGS_CACHE_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Snapshot cache for hot-path i9100/ios7lab boot-args.
 * PE_parse_boot_argn() in pexpert/gen/bootargs.c scans the full boot-args
 * string without early break on every call. Hot paths (mach_msg, unix_syscall,
 * IOUserClient, vm_user, display present) call it tens of thousands of times
 * per second. Once PE_boot_args() is non-empty, the cache populates each key
 * once and serves subsequent lookups in O(1) without string scanning. */
enum {
	I9100_BA_XPCDIAG = 0,
	I9100_BA_LSUITIMEOUT = 1,
	I9100_BA_HIDABI = 2,
	I9100_BA_UICANVAS = 3,
	I9100_BA_SETUPNATIVE = 4,
	I9100_BA_HIDCADENCE = 5,
	I9100_BA_VMABI = 6,
	I9100_BA_PERF = 7,
	I9100_BA_VAFILEEVENTS = 8,
	I9100_BA_AUDIOLOCK = 9,
	I9100_BA_COUNT = 10
};

struct i9100_bootargs_cache_state {
	volatile uint32_t ready;
	uint32_t present_mask;
	int32_t values[I9100_BA_COUNT];
};

extern struct i9100_bootargs_cache_state i9100_bootargs_cache;

/* Fast direct queries for the hottest P0/P1 sites. Safe to call before or
 * after PE_init_SocSupport_stub: falls back to PE_parse_boot_argn until
 * PE_boot_args() is populated and the snapshot is latched. */
int i9100_bootargs_xpcdiag_enabled(void);
int i9100_bootargs_vmabi_enabled(void);
int i9100_bootargs_uicanvas_value(void);

#ifdef __cplusplus
}
#endif
#endif
