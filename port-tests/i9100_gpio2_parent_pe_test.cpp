/* SPDX-License-Identifier: BSD-2-Clause
 * R124 F15 host proof that the REAL staged AppleARMPE.cpp - the
 * unmodified production file plus the PE integration patch, staged
 * byte-exact under this round's staged/ dir and compiled VERBATIM as
 * its own translation unit against the pe-host stub mirror - calls
 * the real i9100_peripheral_parent_bootstrap BEFORE the SD
 * registration and every later peripheral registration inside
 * AppleARMPE::start, in every boot mode: missing arg, explicit 0,
 * full ON and a real construction failure. The native side is the
 * separate real-atomic model TU (facade + real quad-patched staged
 * native), linked like the kernel link - never a lookalike callee.
 * Every case is its own process because the boot decisions are
 * one-shot latches per boot. */
#include "i9100_gpio2_parent_pe_model.h"
#include "AppleARMPE.h"
#include "i9100_peripheral_parent_boot.h"
#include <vector>
#include <string>

/* ---- production rc literals (i9100_gpio_broker.h enum) ---- */
enum {PE_GPIO_ARGUMENT=-200,PE_GPIO_DISABLED=-201,PE_GPIO_BUSY=-202};
/* ---- staged-native control-state literals (work TU enums) ---- */
enum {PE_GB_NEW,PE_GB_DECIDING,PE_GB_OFF,PE_GB_ON,PE_GB_FAILED};
enum {PE_GSOP_FREE,PE_GSOP_CREATING,PE_GSOP_LIVE,PE_GSOP_RETIRING,
      PE_GSOP_BORROWING};

/* ---- native model TU accessors (extern "C" exports of the facade
 * state - declared in i9100_gpio2_parent_bootstrap_model.h) ---- */
extern "C" unsigned ad_model_alloc_calls(void);
extern "C" unsigned ad_model_active_allocations(void);
extern "C" unsigned ad_model_barriers(void);
extern "C" unsigned ad_model_parse_calls(void);
extern "C" void ad_model_set_fail_alloc(unsigned);
extern "C" void ad_model_set_bootargs(int,unsigned,int,unsigned,
                                      int,unsigned);
extern "C" int ad_model_boot_state(void);
extern "C" int ad_model_boot_failure(void);
extern "C" int ad_model_single_op(void);
extern "C" int ad_model_single_root(void);
extern "C" uintptr_t ad_model_owner(void);
extern "C" unsigned ad_model_root_children(void);

/* ---- shared event log ---- */
static std::vector<std::string> pe_events;
static std::vector<std::string> pe_logs;
extern "C" void pe_host_event(const char *t){pe_events.push_back(t);}
extern "C" void pe_host_logline(const char *t){pe_logs.push_back(t);}

/* ---- real extern hooks the staged PE TU calls, in its legacy
 * order: display -> root-file -> [bootstrap] -> sd -> power ->
 * hid -> mali ---- */
void ios7leo_register_display(IOService *){pe_host_event("register-display");}
void ios7leo_prepare_root_file(){pe_host_event("prepare-root-file");}
void ios7leo_register_hid_touch(IOService *){pe_host_event("register-hid-touch");}
void ios7i9100_register_sd(IOService *){pe_host_event("register-sd");}
void ios7i9100_register_power(IOService *){pe_host_event("register-power");}
void ios7i9100_register_mali(IOService *){pe_host_event("register-mali");}
extern "C" void ios7leo_prepare_log_reader(void){pe_host_event("prepare-log-reader");}
extern "C" void populate_model_name(char *name)
{ /* the real routine reads the DT model string INTO a kernel-side
   * buffer - never writes back through its argument (callers pass
   * string literals) */
 static char seen[128];
 pe_host_event("populate-model-name");
 if(name){strncpy(seen,name,sizeof seen-1);seen[sizeof seen-1]=0;
  pe_host_logline(seen);}}
const IORegistryPlane *gIODTPlane=0;
const char *gIODTModelKey="model";

static int evidx(const char *tag)
{for(unsigned n=0;n<pe_events.size();n++)
  if(pe_events[n]==tag)return (int)n;
 return -1;}
static void check_tail_order()
{ /* the whole legacy tail stays in production order regardless of
   * the bootstrap outcome */
 int d=evidx("register-display"),r=evidx("prepare-root-file"),
     s=evidx("register-sd"),p=evidx("register-power"),
     h=evidx("register-hid-touch"),m=evidx("register-mali");
 assert(d>=0&&d<r&&r<s&&s<p&&p<h&&h<m);
 /* the real bootstrap ran strictly before register_sd: its own
  * i9100parent parse is inside the bootstrap call frame */
 int pb=evidx("parse:i9100parent");
 assert(pb>=0&&pb<s);
}
static bool log_has(const char *needle)
{for(auto &s:pe_logs)if(s.find(needle)!=std::string::npos)return true;
 return false;}

static void run_start(IOService &prov)
{
 AppleARMPE pe;
 assert(pe.init(0));
 assert(pe.start(&prov));
}
static void s_pe_boot_missing()
{ /* i9100parent absent: strict DISABLED no-op - zero native
   * alloc/prepare/MMIO, register tail untouched */
 ad_model_set_bootargs(0,0,0,0,0,0);
 IOService prov;
 run_start(prov);
 check_tail_order();
 assert(!ad_model_alloc_calls());
 assert(!ad_model_active_allocations());
 assert(!ad_model_barriers());
 assert(!ad_model_owner());
 assert(ad_model_boot_state()==PE_GB_OFF);
 assert(ad_model_single_op()==PE_GSOP_FREE);
 printf("SCENARIO pe-boot-missing ok\n");
}
static void s_pe_boot_zero()
{ /* explicit 0: OFF latch, still zero alloc/prepare/MMIO */
 ad_model_set_bootargs(1,1,1,1,1,0);
 IOService prov;
 run_start(prov);
 check_tail_order();
 assert(!ad_model_alloc_calls());
 assert(!ad_model_active_allocations());
 assert(!ad_model_barriers());
 assert(!ad_model_owner());
 assert(ad_model_boot_state()==PE_GB_OFF);
 printf("SCENARIO pe-boot-zero ok\n");
}
static void s_pe_boot_on()
{ /* full ON: the real bootstrap constructs+pins+publishes the root
   * parent before register_sd - children debt already visible */
 ad_model_set_bootargs(1,1,1,1,1,1);
 IOService prov;
 run_start(prov);
 check_tail_order();
 assert(ad_model_boot_state()==PE_GB_ON);
 assert(ad_model_owner());
 assert(ad_model_single_root()==1);
 assert(ad_model_root_children()==1);   /* permanent root pin */
 assert(ad_model_single_op()==PE_GSOP_LIVE);
 assert(ad_model_active_allocations()>1); /* real parent lives on */
 printf("SCENARIO pe-boot-on ok\n");
}
static void s_pe_boot_failed_arg()
{ /* illegal value: deterministic FAILED - the diagnostic IOLog is
   * the only mark; no child init, no alloc, register order kept */
 ad_model_set_bootargs(1,1,1,1,1,7);
 IOService prov;
 run_start(prov);
 check_tail_order();
 assert(ad_model_boot_state()==PE_GB_FAILED);
 assert(ad_model_boot_failure()==PE_GPIO_ARGUMENT);
 assert(log_has("parent bootstrap rc=-200"));
 assert(!ad_model_owner()&&!ad_model_alloc_calls());
 printf("SCENARIO pe-boot-failed-arg ok\n");
}
static void s_pe_boot_failed_construct()
{ /* a REAL construction failure mid-start: FAILED recorded while
   * the reservation was still held, diagnostic only, no child init,
   * legacy register order preserved - and a second bootstrap replays
   * the identical recorded rc with zero new alloc */
 ad_model_set_bootargs(1,1,1,1,1,1);
 ad_model_set_fail_alloc(4);          /* inside real construction */
 IOService prov;
 run_start(prov);
 check_tail_order();
 assert(ad_model_boot_state()==PE_GB_FAILED);
 int rc=ad_model_boot_failure();
 assert(rc==PE_GPIO_BUSY);
 assert(log_has("parent bootstrap rc=-202"));
 assert(!ad_model_owner());
 assert(ad_model_single_op()==PE_GSOP_FREE);
 /* residual: only the common kernel gate's lifetime lock */
 assert(ad_model_active_allocations()==1);
 unsigned a=ad_model_alloc_calls();
 assert(i9100_peripheral_parent_bootstrap(0)==rc);
 assert(ad_model_alloc_calls()==a);   /* deterministic replay */
 printf("SCENARIO pe-boot-failed-construct ok\n");
}
int main(int argc,char **argv)
{
 if(argc<2){fprintf(stderr,"need case\n");return 2;}
 struct {const char *name;void (*fn)(void);} cases[]={
 {"pe-boot-missing",s_pe_boot_missing},
 {"pe-boot-zero",s_pe_boot_zero},
 {"pe-boot-on",s_pe_boot_on},
 {"pe-boot-failed-arg",s_pe_boot_failed_arg},
 {"pe-boot-failed-construct",s_pe_boot_failed_construct}};
 for(unsigned n=0;n<sizeof(cases)/sizeof(cases[0]);n++)
  if(!strcmp(argv[1],cases[n].name)){cases[n].fn();return 0;}
 fprintf(stderr,"unknown case %s\n",argv[1]);return 2;
}
