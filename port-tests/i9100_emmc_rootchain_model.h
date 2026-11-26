/* SPDX-License-Identifier: BSD-2-Clause
 * R145 unified rootchain host boundary. One panic/strlcpy API comes from
 * the already-reviewed PE facade; one dev_t/BSD ABI comes from the R141
 * fixture facade. Root discovery control flow itself remains verbatim.
 * The harness owns registry delivery, simulated time, boot-args, logging,
 * allocation injection and documented MMIO/threading facades only. */
#ifndef I9100_EMMC_ROOTCHAIN_MODEL_H
#define I9100_EMMC_ROOTCHAIN_MODEL_H
#include "i9100_emmc_bsd_alias_model.h"
#include "i9100_emmc_pe_model.h"
#include <sys/types.h>

typedef int kern_return_t;
#ifndef u_int32_t
typedef uint32_t u_int32_t;
#endif

extern "C" void IOSleep(unsigned);
extern "C" void i9100_usbcdc_set_root_state(unsigned int);
extern "C" int PE_parse_boot_argn(const char *,void *,int);
extern "C" void di_root_ramfile(IORegistryEntry *);
extern "C" uint64_t ml_static_ptovirt(uint64_t);
extern "C" dev_t mdevadd(int,uint64_t,unsigned,int);
extern "C" dev_t mdevlookup(int);
extern "C" void ios7leo_root_file_status(void);
extern "C" void ios7leo_root_file_selected(const char *,unsigned,unsigned);
extern "C" void PE_display_icon(unsigned,const char *);
extern "C" int IORegisterNetworkInterface(IOService *);
extern "C" void IOPrintPlane(const void *);
extern "C" void IOPrintMemory(void);
OSObject *OSUnserializeXML(const char *);

kern_return_t IOFindBSDRoot(char *,unsigned int,dev_t *,u_int32_t *);

extern uint64_t g_r143_sim_time_ms;
extern unsigned g_r143_wait_calls;
extern unsigned g_r143_wait_timeout_seconds[128];
extern unsigned g_r143_usb_state_count;
extern void (*g_r143_wait_hook)(const char *,IOService *);
extern bool g_r143_osalloc_fail;
extern bool g_r143_iomalloc_fail;
extern "C" const char *r143_iolog();
extern "C" void r143_iolog_clear();
extern "C" void r143_boot_args_clear();
extern "C" void r143_boot_arg_set(const char *,const char *);

#define R145_STATE_BOOTING 0U
#define R145_STATE_WAITING 1U
#define R145_STATE_MISSING 2U
#define R145_STATE_MEDIA_FOUND 3U
#endif
