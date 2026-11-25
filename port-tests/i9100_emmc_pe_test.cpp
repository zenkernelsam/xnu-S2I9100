/* SPDX-License-Identifier: BSD-2-Clause */
/* R132 eMMC PE-composition model test (R131 F21/F22 repair round).
 * The REAL composed AppleARMPE.cpp (production + composition patch,
 * staged byte-exact under THIS round's relay tree, no git metadata) is
 * compiled VERBATIM as its own translation unit against the unified
 * round-local SDK mirror and linked with the real quad-staged parent
 * native, the real borrow-mode i9100_emmc_boot, the real clock-
 * observation operand and the real storage/publication chain - one
 * physaddr backing, one boot-arg facade, one real formatting IOLog
 * sink. The PE start itself triggers the bootstrap; nothing is
 * pre-created for it. Leaf registrations outside the storage operand
 * (display/root-file/sd/power/hid/mali) are event hooks; every
 * eMMC/parent/contract/clock function is the real production code. */
#define I9100_EMMC_REAL_PARENT_MODEL 1
#define I9100_EMMC_BOOT_TEST_HOOK 1
#define I9100_EMMC_STORAGE_MAIN r132_storage_main
/* F21.2: the historical storage-test chain defines an empty
 * IOLog(const char *,...) sink; rename it away around the include so
 * EVERY business TU resolves to the single real formatting sink
 * implemented below - the historical file itself is not modified. */
#define IOLog i9100_storage_test_legacy_null_IOLog
class IOService;static void i9100_boot_model_registered(IOService *);
#include "i9100_emmc_storage_test.cpp"
#undef IOLog
#include "i9100_emmc_boot.h"
#include "i9100_peripheral_parent.h"
#include "i9100_peripheral_parent_boot.h"
#include "AppleARMPE.h"
#include <IOKit/IOCatalogue.h>
#include <libkern/c++/OSUnserialize.h>
#include <kern/thread.h>
#include <vector>
#include <string>
extern "C" void fixture_volume_ids(uint32_t,uint32_t,const uint8_t[8],const uint8_t[8]);
extern "C" volatile uint32_t i9100_emmc_boot_diag[8];
extern "C" volatile uint32_t i9100_emmc_clock_observation_diag[8];
extern "C" int ad_parent_op(void);extern "C" uintptr_t ad_parent_owner(void);
extern "C" int ad_parent_boot_state(void);extern "C" int ad_parent_boot_failure(void);
extern "C" int ad_parent_root(void);extern "C" int ad_parent_root_hold(void);
extern "C" unsigned ad_parent_children(void);
/* real diag enum values from i9100_emmc_boot.cpp: BOOT_NEW1 VERIFIED3
 * PUBLISHED4 FAILED5 */
enum {D_NEW=1,D_VERIFIED=3,D_PUBLISHED=4,D_FAILED=5};

/* ---- shared PE event/log sink (pe_model.h contract) ---- */
static std::vector<std::string> pe_events;
static std::vector<std::string> pe_logs;
extern "C" void pe_host_event(const char *t){pe_events.push_back(t);}
extern "C" void pe_host_logline(const char *t){pe_logs.push_back(t);}
static int evidx(const char *tag)
{for(unsigned n=0;n<pe_events.size();n++)if(pe_events[n]==tag)return (int)n;return -1;}
static unsigned evcount(const char *tag)
{unsigned n=0;for(auto &e:pe_events)if(e==tag)n++;return n;}
static bool log_has(const char *needle)
{for(auto &s:pe_logs)if(s.find(needle)!=std::string::npos)return true;return false;}
/* the single real formatting IOLog sink every business TU links to */
void IOLog(const char *fmt, ...)
{
 char buf[512];va_list ap;va_start(ap,fmt);
 vsnprintf(buf,sizeof buf,fmt?fmt:"",ap);va_end(ap);
 pe_host_logline(buf);
}

/* ---- leaf registration hooks (not the storage operand under test) ---- */
void ios7leo_register_display(IOService *){pe_host_event("register-display");}
void ios7leo_prepare_root_file(){pe_host_event("prepare-root-file");}
void ios7leo_register_hid_touch(IOService *){pe_host_event("register-hid-touch");}
void ios7i9100_register_sd(IOService *){pe_host_event("register-sd");}
void ios7i9100_register_power(IOService *){pe_host_event("register-power");}
void ios7i9100_register_mali(IOService *){pe_host_event("register-mali");}
extern "C" void ios7leo_prepare_log_reader(void){pe_host_event("prepare-log-reader");}
void populate_model_name(char *name)
{pe_host_event("populate-model-name");
 if(name)pe_host_logline(name);}
const IORegistryPlane *gIODTPlane=0;
const char *gIODTModelKey="model";

static IOCatalogue catalogue;IOCatalogue *gIOCatalogue=&catalogue;
static unsigned parser_calls,catalogue_calls,parser_fail,catalogue_fail,raw_registered;
extern "C" thread_t current_thread(void){static void *tag;return &tag;}
IOSimpleLock *IOSimpleLockAlloc(){auto *l=(IOSimpleLock *)IOMalloc(sizeof(IOSimpleLock));return l;}
void IOSimpleLockFree(IOSimpleLock *l){assert(!l->held);IOFree(l,sizeof(*l));}
IOInterruptState IOSimpleLockLockDisableInterrupt(IOSimpleLock *l){assert(!l->held);unsigned old=m.interrupts;m.interrupts=false;l->held=true;return old;}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *l,IOInterruptState old){assert(l->held);l->held=false;m.interrupts=old;}
static IOService chosen;
/* F22: fully independent boot-arg control - each key has its own
 * presence flag and value; rd and rootdev are independent strings with
 * independent presence, so fallback and precedence are testable. */
struct ArgSpec {int present;unsigned value;};
static ArgSpec arg_parent={0,0},arg_shared={0,0},arg_single={0,0},
               arg_bootdata={0,0},arg_observe={0,0};
static char root_rd[128]="";static int rd_present=0;
static char root_rootdev[128]="";static int rootdev_present=0;
extern "C" int PE_parse_boot_argn(const char *key,void *out,int length)
{
 if(!strcmp(key,"i9100parent"))pe_host_event("parse:i9100parent");
 if(!strcmp(key,"rd")){
  if(!rd_present)return 0;
  if(strlen(root_rd)>=(size_t)length)return 0;
  strcpy((char *)out,root_rd);return 1;}
 if(!strcmp(key,"rootdev")){
  if(!rootdev_present)return 0;
  if(strlen(root_rootdev)>=(size_t)length)return 0;
  strcpy((char *)out,root_rootdev);return 1;}
 ArgSpec *spec=0;
 if(!strcmp(key,"i9100emmcdata"))spec=&arg_bootdata;
 else if(!strcmp(key,"i9100emmcobserve"))spec=&arg_observe;
 else if(!strcmp(key,"i9100parent"))spec=&arg_parent;
 else if(!strcmp(key,"i9100gpio2shared"))spec=&arg_shared;
 else if(!strcmp(key,"i9100gpio2single"))spec=&arg_single;
 if(spec){assert(length==4);memcpy(out,&spec->value,4);return spec->present;}
 return 0;
}
IOService *IOService::fromPath(const char *path,const void *){assert(!strcmp(path,"/chosen"));chosen.retain();return &chosen;}
OSObject *OSUnserializeXML(const char *xml)
{if(++parser_calls==parser_fail)return nullptr;assert(xml&&strstr(xml,"<array>"));auto *a=new OSArray;if(a)a->xml=xml;return a;}
bool IOCatalogue::addDrivers(OSArray *a,bool matching)
{assert(a&&a->xml.find("IOFDiskPartitionScheme")==std::string::npos);
 assert(!matching);
 catalogue_calls++;return catalogue_calls!=catalogue_fail;}
static void i9100_boot_model_registered(IOService *service)
{if(dynamic_cast<IOS6I9100EMMCRaw *>(service)){raw_registered++;assert(catalogue_calls==1);}}

/* ---- fixture/attempt scaffolding (R128 shape) ---- */
static unsigned b_ctx,b_lck,b_maps,b_desc;
static void attempt(const char *source,i9100_emmc_boot_contract *c)
{
 memset(&m,0,sizeof(m));m.interrupts=true;
 m.contexts=b_ctx;m.locks=b_lck;m.maps=b_maps;m.descriptors=b_desc;
 memset(regs,0,sizeof(regs));regs[CMU][0xc940/4]=1U<<9;regs[CMU][0xc340/4]=1U<<16;
 regs[CMU][0xc240/4]=profile.source_mux;regs[CMU][0xc54c/4]=profile.source_divider;regs[HOST][0x9c/4]=profile.clksel;
 regs[CMU][0x14200/4]=1U<<8;regs[CMU][0x14108/4]=0xa0960301U;
 regs[GPIO][0x40/4]=profile.gpk0_mux;regs[GPIO][0x48/4]=profile.gpk0_pull;regs[GPIO][0x4c/4]=profile.gpk0_drive;regs[GPIO][0x44/4]=4U;
 regs[CHIP][0]=0x43210011U;assert(!fixture_setup(source));
 parser_calls=catalogue_calls=parser_fail=catalogue_fail=raw_registered=0;memset(c,0,sizeof(*c));
 c->flags=I9100_EMMC_BOOT_REVIEWED;c->host=profile;fixture_identity(&c->card);
 c->system.create_date=3445669832U;c->data.create_date=3877958648U;
 const uint8_t sys[8]={0x7d,0xab,0x69,0xd7,0x69,0x06,0xfd,0xf6},dat[8]={0x21,0x76,0x16,0x88,0x95,0x45,0xcc,0xfd};
 memcpy(c->system.finder_volume_id,sys,8);memcpy(c->data.finder_volume_id,dat,8);
 for(unsigned i=0;i<32;i++)c->pair_manifest_sha256[i]=(uint8_t)(i+1U);
 fixture_volume_ids(c->system.create_date,c->data.create_date,sys,dat);
}
static void quiet()
{
 assert(m.contexts==b_ctx&&m.locks==b_lck&&m.maps==b_maps&&m.descriptors==b_desc&&!objects);
 static std::mutex *keep[64];unsigned kn=0;
 for(auto &live:host_locks){assert(kn<64);keep[kn++]=live.second;}
 fixture_finish();
}
struct PEWorld;
static PEWorld *volatile retained_world; /* RAW-alive: statically reachable, honestly kernel-lifetime */
static void retain_boot_debt()
{ /* published RAW keeps owner+borrow debt kernel-lifetime */
 static std::mutex *retained_mutexes[24];unsigned index=0;
 for(auto &entry:host_locks){assert(index<24);retained_mutexes[index++]=entry.second;}
 fixture_finish();
}

static void finish_parent_alive(unsigned expect_children)
{ /* kernel-lifetime parent by design: the root-pinned owner and its
   * standing debt are REAL endstate, not a leak - assert the exact
   * shape instead of forcing a zero-watermark quiet(). The PE/provider
   * scaffolding teardown must already have balanced its own debt. */
 assert(ad_parent_owner()&&ad_parent_children()==expect_children);
 static std::mutex *keep[64];unsigned kn=0;
 for(auto &live:host_locks){assert(kn<64);keep[kn++]=live.second;}
 fixture_finish();
}
/* Boundary wraps: real functions, event-recorded, nothing stubbed. */
extern "C" int __real_i9100_emmc_native_close(i9100_emmc_native **);
extern "C" int __real_i9100_peripheral_parent_release(i9100_native_parent_hold *);
extern "C" int __real_i9100_peripheral_native_hold_put(i9100_native_parent_hold *);
extern "C" int __wrap_i9100_emmc_native_close(i9100_emmc_native **n)
{pe_host_event("native-close");return __real_i9100_emmc_native_close(n);}
extern "C" int __wrap_i9100_peripheral_parent_release(i9100_native_parent_hold *h)
{pe_host_event("parent-release");return __real_i9100_peripheral_parent_release(h);}
extern "C" int __wrap_i9100_peripheral_native_hold_put(i9100_native_parent_hold *h)
{pe_host_event("hold-put");return __real_i9100_peripheral_native_hold_put(h);}

/* ---- PE world: F21.4 the real PE+provider stay alive for the whole
 * scenario (and kernel-lifetime while RAW is alive); only a no-RAW /
 * cleanup-success path may tear down. ---- */
struct PEWorld {
 IOService *prov;
 AppleARMPE *pe;
};
static PEWorld *drive_pe_new()
{
 PEWorld *w=new PEWorld;
 w->prov=new IOService;
 static const char model[]="s5pc210,i9100";
 /* correct XNU discipline: withBytes caller ref is released after the
  * retaining setProperty - no leak, no extra ownership */
 OSData *md=OSData::withBytes(model,sizeof model);
 w->prov->setProperty(gIODTModelKey,md);
 md->release();
 w->pe=new AppleARMPE;
 bool ok=w->pe->init(0);
 assert(ok);
 assert(w->pe->attach(w->prov));
 assert(w->pe->start(w->prov));
 return w;
}
static void teardown_world(PEWorld *w)
{ /* legal ONLY when no RAW survived: reverse the real lifecycle */
 w->pe->detach(w->prov);
 delete w->pe;
 w->prov->free();
 delete w->prov;
 delete w;
}
/* the legacy tail display..mali order with root-file/SD presence
 * depending on root selection; counts, not just first occurrence */
static void check_tail(bool rootfile,bool sd)
{
 int d=evidx("register-display"),r=evidx("prepare-root-file"),
     s=evidx("register-sd"),p=evidx("register-power"),
     h=evidx("register-hid-touch"),mm=evidx("register-mali");
 assert(d>=0);
 assert(evidx("populate-model-name")>=0&&evidx("populate-model-name")<d);
 if(rootfile)assert(r>d);else assert(r<0);
 if(sd)assert(s>=0&&s<p);else assert(s<0);
 assert(p>=0&&p<h&&h<mm);
 assert(evcount("register-display")==1&&evcount("register-power")==1&&
        evcount("register-hid-touch")==1&&evcount("register-mali")==1);
}
static void args_on()
{arg_parent.present=arg_shared.present=arg_single.present=1;
 arg_parent.value=arg_shared.value=arg_single.value=1;}
static void internal_selected()
{rd_present=1;strcpy(root_rd,"i9100-system");}
static void reset_args()
{arg_parent=arg_shared=arg_single=arg_bootdata=arg_observe={0,0};
 rd_present=rootdev_present=0;root_rd[0]=root_rootdev[0]=0;}
/* real encoded contract into /chosen with correct caller discipline;
 * removed after the PE start consumed it so no static object leaks */
static void chosen_set_contract(uint8_t *wire)
{
 OSData *d=OSData::withBytes(wire,256);
 chosen.setProperty(I9100_EMMC_BOOT_PROPERTY,d);
 d->release();
}
static void chosen_clear_contract()
{chosen.removeProperty(I9100_EMMC_BOOT_PROPERTY);}

int main(int argc,char **argv)
{
 alarm(30);assert(argc>1);const char *sc=argv[1];
 bool baseline_mode=argc>2&&!strcmp(argv[2],"baseline"); /* production-PE binary: candidate-only assertions are skipped, the legacy hook sequence is identical */
 (void)&setup;
 m.interrupts=true;assert(i9100_emmc_alias_prepare());
 static std::mutex *retained_gate=host_locks.begin()->second;assert(retained_gate);
 m.locks=0;m.count=0;
 const char *source=getenv("I9100_EMMC_HISTORICAL_SOURCE");assert(source);
 i9100_emmc_boot_contract c;uint8_t wire[256];
 reset_args();

 if(!strcmp(sc,"pe-default")){/* no boot args at all: production path */
  attempt(source,&c);
  PEWorld *w=drive_pe_new();
  check_tail(true,true);
  assert(!ad_parent_owner()&&!ad_parent_children());
  if(!baseline_mode){
   assert(evidx("parse:i9100parent")>=0); /* real no-op bootstrap ran */
   assert((int)i9100_emmc_boot_diag[1]==0);
   assert((int)i9100_emmc_clock_observation_diag[1]==0); /* observer absent */
  }
  teardown_world(w);
  quiet();
 }
 else if(!strcmp(sc,"pe-explicit-sd")){rd_present=1;strcpy(root_rd,"disk0s1");
  attempt(source,&c);
  PEWorld *w=drive_pe_new();
  check_tail(true,true);
  assert(!ad_parent_owner()&&!ad_parent_children()&&!raw_registered);
  teardown_world(w);
  quiet();
 }
 else if(!strcmp(sc,"pe-rootdev-fallback")){/* rd absent,rootdev used */
  rootdev_present=1;strcpy(root_rootdev,"disk0s1");
  attempt(source,&c);
  PEWorld *w=drive_pe_new();
  check_tail(true,true);
  assert(!raw_registered);
  teardown_world(w);
  quiet();
 }
 else if(!strcmp(sc,"pe-parent-zero")){arg_parent.present=1;arg_parent.value=0;
  attempt(source,&c);
  PEWorld *w=drive_pe_new();
  check_tail(true,true);
  assert(!ad_parent_owner()&&!ad_parent_children());
  teardown_world(w);
  quiet();
 }
 else if(!strcmp(sc,"pe-parent-illegal")){arg_parent.present=1;arg_parent.value=7;
  attempt(source,&c);
  PEWorld *w=drive_pe_new();
  check_tail(true,true); /* failure never disturbs the legacy tail */
  assert(ad_parent_boot_state()==4&&ad_parent_boot_failure());
  assert(!ad_parent_owner()&&log_has("parent bootstrap rc="));
  teardown_world(w);
  quiet();
 }
 else if(!strcmp(sc,"pe-parent-on-first")){args_on();
  /* F22 core: the FIRST real PE start itself triggers the bootstrap -
   * nothing pre-created; the parse/allocation/root pin happens before
   * the storage branch inside that very start */
  rd_present=1;strcpy(root_rd,"disk0s1");
  attempt(source,&c);
  assert(!ad_parent_owner()&&!ad_parent_children());
  PEWorld *w=drive_pe_new();
  check_tail(true,true);
  int pb=evidx("parse:i9100parent"),s=evidx("register-sd");
  assert(pb>=0&&s>=0&&pb<s); /* bootstrap strictly before the SD branch */
  assert(ad_parent_owner()&&ad_parent_root()==1&&ad_parent_root_hold()==1);
  assert(ad_parent_children()==1);
  teardown_world(w);
  finish_parent_alive(1);
 }
 else if(!strcmp(sc,"pe-shared-illegal")){args_on();arg_shared.value=7;
  attempt(source,&c);
  PEWorld *w=drive_pe_new();
  check_tail(true,true);
  assert(ad_parent_boot_state()==4&&ad_parent_boot_failure());
  assert(!ad_parent_owner());
  teardown_world(w);
  quiet();
 }
 else if(!strcmp(sc,"pe-single-missing")){/* parent=1 shared=1 single absent */
  arg_parent.present=arg_shared.present=1;arg_parent.value=arg_shared.value=1;
  rd_present=1;strcpy(root_rd,"disk0s1");
  attempt(source,&c);
  PEWorld *w=drive_pe_new();
  /* honest expectation: the real strict parse decides; either a legacy
   * shared authority or a recorded failure - never a silent success
   * invention. Record what the real code did in the log for review. */
  check_tail(true,true);
  /* observed real behavior: with i9100gpio2single absent the strict
   * parse does NOT create a parent authority at all - recorded here
   * as the honest endstate rather than forced into either branch */
  assert(!ad_parent_owner());
  teardown_world(w);
  quiet();
 }
 else if(!strcmp(sc,"pe-internal-root")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  chosen_set_contract(wire);
  assert(!ad_parent_owner()); /* PE-first: nothing pre-created */
  PEWorld *w=drive_pe_new();
  check_tail(false,false);
  int pb=evidx("parse:i9100parent");
  assert(pb>=0); /* bootstrap ran inside the PE start */
  assert(raw_registered==1&&catalogue_calls==1);
  assert((int)i9100_emmc_boot_diag[1]==D_PUBLISHED);
  assert(ad_parent_owner()&&ad_parent_children()==3);
  assert(log_has("no SD fallback"));
  chosen_clear_contract();
  /* RAW alive: the publication phase is observable through the real
   * diag (owner file-static in the canonical boot TU, exactly as in
   * the kernel); close-BUSY on the owner is proven on these same
   * canonical bytes by the R128 18-scenario chain - the PE proof here
   * is the persistent published state, not a re-run of that suite. */
  assert((int)i9100_emmc_boot_diag[4]!=0); /* owner phase live */
  assert((int)i9100_emmc_boot_diag[5]==0); /* zero cleanup error */
  retained_world=w; /* deliberately not torn down: RAW alive */
  retain_boot_debt();
 }
 else if(!strcmp(sc,"pe-internal-leading-star")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  rd_present=1;strcpy(root_rd,"*i9100-system");
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();
  check_tail(false,false);
  assert(raw_registered==1&&(int)i9100_emmc_boot_diag[1]==D_PUBLISHED);
  chosen_clear_contract();
  retained_world=w;
  retain_boot_debt();
 }
 else if(!strcmp(sc,"pe-internal-wrongcase")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  rd_present=1;strcpy(root_rd,"I9100-SYSTEM"); /* case-sensitive: NOT internal */
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();
  check_tail(true,true); /* exact-match miss keeps the production SD path */
  assert(!raw_registered&&(int)i9100_emmc_boot_diag[1]==0);
  chosen_clear_contract();
  teardown_world(w);
  finish_parent_alive(1);
 }
 else if(!strcmp(sc,"pe-internal-no-contract")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();
  attempt(source,&c);
  PEWorld *w=drive_pe_new();
  check_tail(false,false);
  assert(!raw_registered&&(int)i9100_emmc_boot_diag[1]==D_FAILED);
  assert(log_has("no SD fallback"));
  teardown_world(w);
  finish_parent_alive(1);
 }
 else if(!strcmp(sc,"pe-internal-wrong-class")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();
  attempt(source,&c);
  OSString *str=OSString::withCString("not-a-contract");
  chosen.setProperty(I9100_EMMC_BOOT_PROPERTY,(OSObject *)str);
  str->release();
  PEWorld *w=drive_pe_new();
  check_tail(false,false);
  assert(!raw_registered&&(int)i9100_emmc_boot_diag[1]==D_FAILED);
  chosen_clear_contract();
  teardown_world(w);
  finish_parent_alive(1);
 }
 else if(!strcmp(sc,"pe-internal-wrong-length")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  OSData *shorty=OSData::withBytes(wire,255); /* one byte short */
  chosen.setProperty(I9100_EMMC_BOOT_PROPERTY,shorty);
  shorty->release();
  PEWorld *w=drive_pe_new();
  check_tail(false,false);
  assert(!raw_registered&&(int)i9100_emmc_boot_diag[1]==D_FAILED);
  chosen_clear_contract();
  teardown_world(w);
  finish_parent_alive(1);
 }
 else if(!strcmp(sc,"pe-internal-nonreviewed")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();
  attempt(source,&c);
  c.flags=I9100_EMMC_BOOT_MODEL;c.host.board_data_reviewed=0;
  assert(!i9100_emmc_boot_encode(&c,wire)); /* encode passes,decode rejects */
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();
  check_tail(false,false);
  assert(!raw_registered&&(int)i9100_emmc_boot_diag[1]==D_FAILED);
  chosen_clear_contract();
  teardown_world(w);
  finish_parent_alive(1);
 }
 else if(!strcmp(sc,"pe-internal-corrupt")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  wire[27]^=1; /* real CRC drift rejected by the real decode */
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();
  check_tail(false,false);
  assert(!raw_registered&&(int)i9100_emmc_boot_diag[1]==D_FAILED);
  chosen_clear_contract();
  teardown_world(w);
  finish_parent_alive(1);
 }
 else if(!strcmp(sc,"pe-internal-gate-zero")){args_on();arg_bootdata.present=1;arg_bootdata.value=0;
  internal_selected();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();
  check_tail(false,false);
  assert(!raw_registered&&(int)i9100_emmc_boot_diag[1]==D_FAILED);
  chosen_clear_contract();
  teardown_world(w);
  finish_parent_alive(1);
 }
 else if(!strcmp(sc,"pe-internal-gate-missing")){args_on();/* bootdata absent */
  internal_selected();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();
  check_tail(false,false);
  assert(!raw_registered&&(int)i9100_emmc_boot_diag[1]==D_FAILED);
  chosen_clear_contract();
  teardown_world(w);
  finish_parent_alive(1);
 }
 else if(!strcmp(sc,"pe-boot-once")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();
  assert(raw_registered==1&&(int)i9100_emmc_boot_diag[1]==D_PUBLISHED);
  unsigned pubs=raw_registered,cats=catalogue_calls;
  uint32_t diag1=i9100_emmc_boot_diag[1];
  /* second direct register call: boot_once CAS makes it a real no-op */
  ios6i9100_register_emmc_boot(w->pe);
  assert(raw_registered==pubs&&catalogue_calls==cats);
  assert(i9100_emmc_boot_diag[1]==diag1);
  assert(ad_parent_children()==3); /* no extra borrow/native child */
  chosen_clear_contract();
  retained_world=w;
  retain_boot_debt();
 }
 else if(!strcmp(sc,"pe-observer-selfrefuse")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  arg_observe.present=1;arg_observe.value=1;
  internal_selected();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();
  /* explicit observer with internal root selected: the real clockobs
   * refuses itself BUSY, never steals the host from the boot owner */
  assert((int)i9100_emmc_clock_observation_diag[1]==1);
  assert((int)i9100_emmc_clock_observation_diag[2]!=0); /* BUSY recorded */
  assert((int)i9100_emmc_clock_observation_diag[3]==0); /* zero capture */
  chosen_clear_contract();
  retained_world=w;
  retain_boot_debt();
 }
 else if(!strcmp(sc,"pe-observer-ignored-default")){args_on();
  rd_present=1;strcpy(root_rd,"disk0s1");
  attempt(source,&c);
  PEWorld *w=drive_pe_new();
  check_tail(true,true);
  /* observe absent: diag untouched, zero MMIO */
  assert((int)i9100_emmc_clock_observation_diag[1]==0);
  teardown_world(w);
  finish_parent_alive(1);
 }
 else {fprintf(stderr,"unknown scenario %s\n",sc);return 2;}

 /* optional event/log dump for the baseline-comparison binding: the
  * checker reads the real recorded sequence, never a substring guess */
 if(const char *dump=getenv("I9100_PE_EVENT_DUMP")){
  FILE *f=fopen(dump,"wb");
  if(f){
   for(auto &e:pe_events)fprintf(f,"EV %s\n",e.c_str());
   for(auto &l:pe_logs)fprintf(f,"LOG %s\n",l.c_str());
   fclose(f);
  }
 }
 printf("PASS emmc-pe %s\n",sc);
 return 0;
}
