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
#define devfs_make_link legacy_storage_devfs_make_link
class IOService;static void i9100_boot_model_registered(IOService *);
#include "scaffold/i9100_emmc_storage_test.cpp"
#undef devfs_make_link
#undef IOLog
#include "i9100_emmc_rootchain_model.h"
#include "bsd-fixture.h"
#include "i9100_emmc_boot.h"
#include "i9100_peripheral_parent.h"
#include "i9100_peripheral_parent_boot.h"
#include "AppleARMPE.h"
#include <IOKit/IOCatalogue.h>
#include <libkern/c++/OSUnserialize.h>
#include <kern/thread.h>
#include <vector>
#include <unistd.h>
#include <string>
extern "C" void fixture_volume_ids(uint32_t,uint32_t,const uint8_t[8],const uint8_t[8]);
extern "C" volatile uint32_t i9100_emmc_boot_diag[8];
extern "C" volatile uint32_t i9100_emmc_clock_observation_diag[8];
extern "C" IOS6I9100EMMCBlockDriver *r145_new_block_driver();
extern "C" IOMedia *r145_block_driver_create_whole(IOS6I9100EMMCBlockDriver *,UInt64);
extern "C" IOService *r145_new_bsd_client();
extern "C" int i9100_test_minor_id_of(IOMedia *);
extern "C" int ad_parent_op(void);extern "C" uintptr_t ad_parent_owner(void);
extern "C" int ad_parent_boot_state(void);extern "C" int ad_parent_boot_failure(void);
extern "C" int ad_parent_root(void);extern "C" int ad_parent_root_hold(void);
extern "C" unsigned ad_parent_children(void);
extern "C" int __lsan_do_recoverable_leak_check(void);
extern "C" uintptr_t r146_native_parent(i9100_emmc_native *);
extern "C" uintptr_t r146_native_parent_hold_context(i9100_emmc_native *);
extern "C" uintptr_t r146_native_parent_hold_self(i9100_emmc_native *);
extern "C" uintptr_t r146_native_parent_hold_address(i9100_emmc_native *);
extern "C" unsigned r146_native_parent_hold_owned(i9100_emmc_native *);
extern "C" unsigned r146_native_consumer_count(i9100_emmc_native *);
extern "C" uintptr_t r146_native_consumer(i9100_emmc_native *,unsigned);
extern "C" unsigned r146_native_phase(i9100_emmc_native *);
extern "C" unsigned r146_native_map_count(i9100_emmc_native *);
extern "C" uintptr_t r146_boot_retained_self(void);
extern "C" uintptr_t r146_boot_native(void);
extern "C" uintptr_t r146_boot_raw(void);
extern "C" uintptr_t r146_boot_parent_context(void);
extern "C" uintptr_t r146_boot_parent_self(void);
extern "C" uintptr_t r146_boot_parent_address(void);
extern "C" unsigned r146_boot_parent_owned(void);
extern "C" unsigned r146_boot_phase(void);
extern "C" uintptr_t r146_storage_native(void *);
extern "C" uintptr_t r146_storage_worker(void *);
extern "C" uintptr_t r146_storage_media(void *,unsigned);
extern "C" unsigned r146_storage_held(void *);
extern "C" uintptr_t r146_raw_native(void *);
extern "C" uintptr_t r146_raw_worker(void *);
extern "C" unsigned r146_raw_held(void *);
extern "C" uintptr_t r146_worker_native(void *);
extern "C" unsigned r146_worker_held(void *);
/* real diag enum values from i9100_emmc_boot.cpp: BOOT_NEW1 VERIFIED3
 * PUBLISHED4 FAILED5 */
enum {D_NEW=1,D_VERIFIED=3,D_PUBLISHED=4,D_FAILED=5};

/* ---- shared PE event/log sink (pe_model.h contract) ---- */
static std::vector<std::string> pe_events;
static std::vector<std::string> pe_logs;
extern "C" void pe_host_event(const char *t){
 pe_events.push_back(t);
 if(const char *path=getenv("I9100_PE_EVENT_DUMP")){
  FILE *f=fopen(path,"ab");if(f){fprintf(f,"EV %s\n",t?t:"<null>");fclose(f);}
 }
}
extern "C" void pe_host_logline(const char *t){pe_logs.push_back(t);}
static int evidx(const char *tag)
{for(unsigned n=0;n<pe_events.size();n++)if(pe_events[n]==tag)return (int)n;return -1;}
static unsigned evcount(const char *tag)
{unsigned n=0;for(auto &e:pe_events)if(e==tag)n++;return n;}
static bool log_has(const char *needle)
{for(auto &s:pe_logs)if(s.find(needle)!=std::string::npos)return true;return false;}

/* Unified service operation boundary: default is the real path; failures are
 * injected only by explicit scenario ordinals and recorded in order. */
static unsigned r144_operation_calls=0,r144_operation_fail=0;
bool g_r143_iomalloc_fail=false;
static bool r144_fail_block_attach=false,r144_fail_storage_attach=false;
bool i9100_emmc_model_operation(IOService *service,const char *operation)
{
 ++r144_operation_calls;
 pe_host_event((std::string("op:")+operation).c_str());
 if(r144_fail_block_attach&&!strcmp(operation,"attach")&&dynamic_cast<IOS6I9100EMMCBlockDriver *>(service))return false;
 if(r144_fail_storage_attach&&!strcmp(operation,"attach")&&dynamic_cast<IOS6I9100EMMCStorage *>(service))return false;
 return r144_operation_fail!=0&&r144_operation_calls==r144_operation_fail?false:true;
}

/* R144 unified registry/event surface required by the R143-extended SDK. */
static std::vector<IOService *> r144_registry_vector;
std::vector<IOService *> *IOService::registry(){return &r144_registry_vector;}
extern void r141_event(int kind,long ordinal,const char *text,void *ptr);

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
extern const IORegistryPlane *gIODTPlane;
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

/* R144 rootwait/matching runtime. waitForService consumes one matching
 * reference and returns an unretained service, exactly as the XNU KPI. */
uint64_t g_r143_sim_time_ms=0;unsigned g_r143_wait_calls=0;
unsigned g_r143_wait_timeout_seconds[128];unsigned g_r143_usb_state_count=0;
void (*g_r143_wait_hook)(const char *,IOService *)=nullptr;
extern "C" void IOSleep(unsigned ms){g_r143_sim_time_ms+=ms;}
extern "C" void i9100_usbcdc_set_root_state(unsigned int state){(void)state;g_r143_usb_state_count++;}
static bool r144_value_equal(OSObject *a,OSObject *b){return a&&b&&a->isEqualTo(b);}
static bool r144_service_matches(IOService *svc,OSDictionary *mat){
 if(!svc||!mat||svc->isInactive())return false;
 for(auto &ent:mat->values){
  const std::string &key=ent.first;OSObject *val=ent.second;
  if(key=="IOProviderClass"){
   auto *want=dynamic_cast<OSString *>(val);if(!want)return false;
   const char *w=want->getCStringNoCopy();
   if(!strcmp(w,"IOService"))continue;
   if(!strcmp(w,"IOResources")){if(svc!=IOService::getResourceService())return false;continue;}
   if(strcmp(svc->className(),w))return false;continue;
  }
  if(key=="IOResourceMatch"){
   auto *rn=dynamic_cast<OSString *>(val);
   if(!rn||svc!=IOService::getResourceService()||!svc->getProperty(rn->getCStringNoCopy()))return false;continue;
  }
  if(!r144_value_equal(svc->getProperty(key.c_str()),val))return false;
 }
 return true;
}
static IOService *r144_scan_matching(OSDictionary *mat){
 IOService *res=IOService::getResourceService();
 if(r144_service_matches(res,mat))return res;
 for(IOService *svc:r144_registry_vector)if(r144_service_matches(svc,mat))return svc;
 return nullptr;
}
IOService *IOService::waitForService(OSDictionary *matching,mach_timespec_t *timeout){
 if(g_r143_wait_calls<128)g_r143_wait_timeout_seconds[g_r143_wait_calls]=timeout?timeout->tv_sec:0;
 g_r143_wait_calls++;
 if(g_r143_wait_hook)g_r143_wait_hook("before",nullptr);
 IOService *svc=r144_scan_matching(matching);
 if(!svc){
  if(g_r143_wait_hook)g_r143_wait_hook("miss",nullptr);
  svc=r144_scan_matching(matching);
  if(!svc&&timeout)g_r143_sim_time_ms+=(uint64_t)timeout->tv_sec*1000+timeout->tv_nsec/1000000;
 }
 if(svc&&g_r143_wait_hook)g_r143_wait_hook("match",svc);
 if(matching)matching->release();
 return svc;
}
extern "C" void di_root_ramfile(IORegistryEntry *){}
extern "C" uint64_t ml_static_ptovirt(uint64_t x){return x;}
extern "C" dev_t mdevadd(int,uint64_t base,unsigned size,int flags){(void)base;(void)size;(void)flags;return r141_makedev(1,0);}
extern "C" dev_t mdevlookup(int id){return id==0?r141_makedev(1,0):(dev_t)-1;}
extern "C" void ios7leo_root_file_selected(const char *,unsigned,unsigned){}
extern "C" int IORegisterNetworkInterface(IOService *){return 1;}
extern "C" void IOPrintPlane(const void *){}
extern "C" void IOPrintMemory(void){}

IOService *IOService::fromPath(const char *path,const void *){
 if(!strcmp(path,"/chosen")){chosen.retain();return &chosen;}
 if(!strcmp(path,"/chosen/memory-map")){static IOService memory_map;memory_map.retain();return &memory_map;}
 assert(!"unsupported IORegistryEntry::fromPath");return nullptr;
}
/* Exact-subset XML property parser for the production personalities. It is
 * a host OSUnserialize boundary, but the input bytes are the verbatim
 * production XML and the resulting objects are real OSArray/OSDictionary/
 * OSString/OSNumber/OSBoolean instances with normal retain ownership. */
static bool xml_at(const std::string &x,size_t &pos,const char *tag)
{size_t n=strlen(tag);if(x.compare(pos,n,tag)!=0)return false;pos+=n;return true;}
static std::string xml_text(const std::string &x,size_t &pos,const char *close)
{size_t end=x.find(close,pos);assert(end!=std::string::npos);std::string v=x.substr(pos,end-pos);pos=end+strlen(close);return v;}
static OSObject *xml_value(const std::string &x,size_t &pos);
static OSDictionary *xml_dict(const std::string &x,size_t &pos)
{
 if(!xml_at(x,pos,"<dict>"))return nullptr;
 auto *d=OSDictionary::withCapacity(8);if(!d)return nullptr;
 while(x.compare(pos,7,"</dict>")!=0){
  if(!xml_at(x,pos,"<key>")){d->release();return nullptr;}
  std::string key=xml_text(x,pos,"</key>");
  OSObject *v=xml_value(x,pos);
  if(!v||!d->setObject(key.c_str(),v)){if(v)v->release();d->release();return nullptr;}
  v->release();
 }
 pos+=7;return d;
}
static OSObject *xml_value(const std::string &x,size_t &pos)
{
 if(x.compare(pos,6,"<dict>")==0)return xml_dict(x,pos);
 if(xml_at(x,pos,"<string>")){std::string v=xml_text(x,pos,"</string>");return OSString::withCString(v.c_str());}
 if(xml_at(x,pos,"<integer>")){std::string v=xml_text(x,pos,"</integer>");return OSNumber::withNumber(strtoull(v.c_str(),nullptr,0),32);}
 if(xml_at(x,pos,"<true/>"))return OSBoolean::withBoolean(true);
 if(xml_at(x,pos,"<false/>"))return OSBoolean::withBoolean(false);
 return nullptr;
}
OSObject *OSUnserializeXML(const char *xml)
{
 if(++parser_calls==parser_fail)return nullptr;
 if(!xml)return nullptr;std::string x(xml);size_t pos=0;
 if(!xml_at(x,pos,"<array>"))return nullptr;
 auto *a=new OSArray;if(!a)return nullptr;a->xml=x;
 while(x.compare(pos,8,"</array>")!=0){
  OSObject *v=xml_value(x,pos);
  if(!v||!a->addObject(v)){if(v)v->release();a->release();return nullptr;}
  v->release();
 }
 pos+=8;if(pos!=x.size()){a->release();return nullptr;}
 return a;
}
static std::vector<OSDictionary *> r144_catalogue;
bool IOCatalogue::addDrivers(OSArray *a,bool matching)
{
 assert(a&&a->xml.find("IOFDiskPartitionScheme")==std::string::npos);
 assert(!matching);
 catalogue_calls++;if(catalogue_calls==catalogue_fail)return false;
 for(unsigned i=0;i<a->getCount();i++){
  auto *d=OSDynamicCast(OSDictionary,a->getObject(i));if(!d)return false;
  d->retain();r144_catalogue.push_back(d);
 }
 return true;
}

/* ---- registry scheduler: personalities decide, real family match/probe gates
 * every instantiation. The factory is only the classloader facade; no service
 * is created before its verbatim production personality matches. ---- */
struct R145Chain {
 IOS6I9100EMMCRaw *raw=nullptr;
 IOS6I9100EMMCBlockDriver *driver=nullptr;
 IOMedia *whole=nullptr;
 IOS6I9100EMMCStorage *storage=nullptr;
 std::vector<IOMedia *> slices;
 std::vector<IOService *> bsd_clients;
 std::vector<IOMedia *> deferred_bsd;
 bool failed=false;
 const char *failure=nullptr;
};
static R145Chain chain;
static bool r145_defer_bsd=false,r145_bsd_release=false;
static void chain_fail(const char *why){chain.failed=true;chain.failure=why;pe_host_event((std::string("chain-fail:")+why).c_str());}
static OSObject *dict_obj(OSDictionary *d,const char *k){return d?d->getObject(k):nullptr;}
static OSDictionary *personality_for(const char *class_name)
{
 for(auto *d:r144_catalogue){
  auto *s=OSDynamicCast(OSString,dict_obj(d,"IOClass"));
  if(s&&s->isEqualTo(class_name))return d;
 }
 return nullptr;
}
static bool resource_prereq_met(OSDictionary *personality)
{
 auto *rn=OSDynamicCast(OSString,dict_obj(personality,"IOResourceMatch"));
 if(!rn)return true;
 return IOService::getResourceService()&&IOService::getResourceService()->getProperty(rn->getCStringNoCopy());
}
static void debug_whole_match(OSDictionary *personality)
{
 if(!chain.whole||!personality)return;
 auto *copy=OSDictionary::withCapacity(personality->getCount());
 for(auto &ent:personality->values)if(ent.first!="IOResourceMatch")copy->setObject(ent.first.c_str(),ent.second);
 uint32_t done=0;bool mi=chain.whole->matchInternal(copy,0,&done);
 SInt32 score=0;bool fam=chain.whole->matchPropertyTable(copy,&score);
 auto *pm=OSDynamicCast(OSDictionary,copy->getObject("IOPropertyMatch"));
 bool propwhole=false,propwrite=false;
 if(pm){
  auto *w=OSDynamicCast(OSBoolean,pm->getObject("Whole"));auto *wp=OSDynamicCast(OSBoolean,pm->getObject("Writable"));
  auto *dw=OSDynamicCast(OSDictionary,chain.whole->dictionaryWithProperties());
  if(dw){
   auto *aw=OSDynamicCast(OSBoolean,dw->getObject("Whole"));auto *awp=OSDynamicCast(OSBoolean,dw->getObject("Writable"));
   propwhole=w&&aw&&w->isEqualTo(aw);propwrite=wp&&awp&&wp->isEqualTo(awp);
   pe_host_event((std::string("dbg whole-actual W=")+(aw&&aw->value?"1":"0")+" RW="+(awp&&awp->value?"1":"0")).c_str());
   dw->release();
  }
 }
 bool parent=false;auto *pt=OSDynamicCast(OSDictionary,copy->getObject("IOParentMatch"));
 if(pt&&chain.driver)parent=chain.driver->matchPassive(pt,0);
 pe_host_event((std::string("dbg whole-match mi=")+(mi?"1":"0")+" fam="+(fam?"1":"0")+" done="+std::to_string(done)+" propW="+(propwhole?"1":"0")+" propRW="+(propwrite?"1":"0")+" parent="+(parent?"1":"0")).c_str());
 copy->release();
}
static bool personality_matches(IOService *service,OSDictionary *personality)
{
 if(!service||!personality||!resource_prereq_met(personality))return false;
 auto *copy=OSDictionary::withCapacity(personality->getCount());if(!copy)return false;
 for(auto &ent:personality->values){
  /* IOResourceMatch is an IOKit scheduling prerequisite consumed by the
   * catalogue/resource plane, not a provider-property key. It has been
   * checked above and is deliberately not passed into matchPassive. */
  if(ent.first=="IOResourceMatch")continue;
  copy->setObject(ent.first.c_str(),ent.second);
 }
 bool ok=service->matchPassive(copy,0);
 copy->release();
 return ok;
}
static OSDictionary *personality_with_class(OSDictionary *base,const char *cls)
{
 auto *copy=OSDictionary::withCapacity(base?base->getCount():1);if(!copy)return nullptr;
 for(auto &ent:base->values)copy->setObject(ent.first.c_str(),ent.second);
 auto *str=OSString::withCString(cls);copy->setObject("IOClass",str);str->release();
 return copy;
}
static bool personality_matches_exact(IOService *service,OSDictionary *personality)
{return personality_matches(service,personality);}
static void ensure_io_bsd_resource()
{
 static bool done=false;if(done)return;done=true;
 OSBoolean *on=OSBoolean::withBoolean(true);
 IOService::publishResource("IOBSD",on);
 if(on)on->release();
}
static void chain_start_block_driver()
{
 if(chain.failed||chain.driver||!chain.raw)return;
 OSDictionary *personality=personality_for("IOS6I9100EMMCBlockDriver");
 if(!personality||!personality_matches(chain.raw,personality))return chain_fail("raw-personality-match");
 IOS6I9100EMMCBlockDriver *driver=r145_new_block_driver();
 if(!driver)return chain_fail("blockdriver-alloc");
 bool attached=false,started=false;
 SInt32 score=0;
 if(driver->init(nullptr)&&driver->attach(chain.raw)){
  attached=true;
  if(driver->probe(chain.raw,&score)==driver&&driver->start(chain.raw))started=true;
 }
 if(!started){
  if(attached)driver->detach(chain.raw);
  driver->release();return chain_fail("blockdriver-probe-start");
 }
 chain.driver=driver;pe_host_event("chain-blockdriver-started");
 UInt64 maxBlock=0,blockSize=0;
 if(chain.raw->reportMaxValidBlock(&maxBlock)||chain.raw->reportBlockSize(&blockSize)||!blockSize)return chain_fail("raw-geometry");
 IOMedia *whole=r145_block_driver_create_whole(driver,(maxBlock+1)*blockSize);
 if(!whole)return chain_fail("instantiate-whole");
 if(!whole->attach(driver)){whole->release();return chain_fail("whole-attach");}
 chain.whole=whole;pe_host_event("chain-whole-created");
 whole->registerService();
}
static void chain_start_storage()
{
 if(chain.failed||chain.storage||!chain.whole)return;
 OSDictionary *personality=personality_for("IOS6I9100EMMCStorage");
 if(!personality||!personality_matches(chain.whole,personality)){debug_whole_match(personality);return chain_fail("whole-personality-match");}
 auto *storage=new IOS6I9100EMMCStorage;
 if(!storage)return chain_fail("storage-alloc");
 bool attached=false,started=false;SInt32 score=0;
 if(storage->init()&&storage->attach(chain.whole)){
  attached=true;
  if(storage->probe(chain.whole,&score)==storage&&storage->start(chain.whole))started=true;
 }
 if(!started){
  if(attached)storage->detach(chain.whole);
  storage->release();return chain_fail("storage-probe-start");
 }
 chain.storage=storage;pe_host_event("chain-storage-started");
}
static bool bsd_client_for(IOMedia *media)
{
 for(auto *c:chain.bsd_clients)if(c->getProvider()==media)return true;
 return false;
}
static void chain_start_bsd_clients()
{
 if(chain.failed||!chain.storage)return;
 OSDictionary *personality=personality_for("IOMediaBSDClient");
 if(!personality)return chain_fail("bsd-personality-missing");
 for(IOService *svc:std::vector<IOService *>(r144_registry_vector)){
  auto *media=OSDynamicCast(IOS6I9100EMMCMedia,svc);
  if(!media||media==chain.whole||media->getProvider()!=chain.storage||bsd_client_for(media))continue;
  if(std::find(chain.slices.begin(),chain.slices.end(),media)==chain.slices.end())chain.slices.push_back(media);
  if(!personality_matches(media,personality))continue;
  if(r145_defer_bsd&&!r145_bsd_release){
   if(std::find(chain.deferred_bsd.begin(),chain.deferred_bsd.end(),media)==chain.deferred_bsd.end()){
    chain.deferred_bsd.push_back(media);pe_host_event("chain-bsd-deferred");
   }
   continue;
  }
  IOService *client=r145_new_bsd_client();
  if(!client)return chain_fail("bsdclient-alloc");
  bool attached=false,started=false;SInt32 score=0;
  if(client->init(nullptr)&&client->attach(media)){
   attached=true;
   if(client->probe(media,&score)==client&&client->start(media))started=true;
  }
  if(!started){
   if(attached)client->detach(media);
   client->release();return chain_fail("bsdclient-start");
  }
  chain.bsd_clients.push_back(client);
  pe_host_event(media->getLocation()&&!strcmp(media->getLocation(),"9")?"chain-bsd-system-started":"chain-bsd-data-started");
 }
}
static void pump_registry()
{
 ensure_io_bsd_resource();
 for(unsigned pass=0;pass<6;pass++){
  chain_start_block_driver();
  chain_start_storage();
  chain_start_bsd_clients();
  if(chain.failed)break;
 }
}
static void chain_release_delayed_bsd()
{
 r145_bsd_release=true;
 pe_host_event("chain-bsd-release");
 pump_registry();
}

static void i9100_boot_model_registered(IOService *service)
{
 if(service&&std::find(r144_registry_vector.begin(),r144_registry_vector.end(),service)==r144_registry_vector.end())r144_registry_vector.push_back(service);
 if(dynamic_cast<IOS6I9100EMMCRaw *>(service)){
  raw_registered++;assert(catalogue_calls==1);
  if(!chain.raw)chain.raw=dynamic_cast<IOS6I9100EMMCRaw *>(service);
  pe_host_event("chain-raw-registered");
 }
}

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


static IOMedia *chain_role_media(const char *loc)
{
 for(auto *m:chain.slices)if(m->getLocation()&&!strcmp(m->getLocation(),loc))return m;
 return nullptr;
}
static OSString *chain_string_prop(IOService *svc,const char *key)
{return svc?OSDynamicCast(OSString,svc->getProperty(key)):nullptr;}
static uint64_t prop_number(IOService *svc,const char *key)
{
 auto *n=svc?OSDynamicCast(OSNumber,svc->getProperty(key)):nullptr;
 return n?n->unsigned64BitValue():UINT64_MAX;
}
static void require_chain_complete()
{
 assert(!chain.failed&&chain.raw&&chain.driver&&chain.whole&&chain.storage);
 assert(chain.slices.size()==2&&chain.bsd_clients.size()==2);
 IOMedia *sys=chain_role_media("9"),*dat=chain_role_media("10");
 assert(sys&&dat&&sys!=dat);
 OSString *sn=chain_string_prop(sys,"BSD Name"),*dn=chain_string_prop(dat,"BSD Name");
 assert(sn&&dn&&sn->isEqualTo("disk0s9")&&dn->isEqualTo("disk0s10"));
 pe_host_event((std::string("dbg-bsd-props sysmaj=")+std::to_string(prop_number(sys,"BSD Major"))+" sysmin="+std::to_string(prop_number(sys,"BSD Minor"))+" sysunit="+std::to_string(prop_number(sys,"BSD Unit"))+" datmaj="+std::to_string(prop_number(dat,"BSD Major"))+" datmin="+std::to_string(prop_number(dat,"BSD Minor"))+" datunit="+std::to_string(prop_number(dat,"BSD Unit"))).c_str());
 int sysminor=i9100_test_minor_id_of(sys),datminor=i9100_test_minor_id_of(dat);assert(sysminor>=0&&datminor>=0&&sysminor!=datminor);
 assert(prop_number(sys,"BSD Major")==14&&prop_number(sys,"BSD Minor")==(uint64_t)sysminor);
 assert(prop_number(dat,"BSD Major")==14&&prop_number(dat,"BSD Minor")==(uint64_t)datminor);
 assert(IOService::getResourceService()->getProperty("i9100-system-media")==sys);
 assert(IOService::getResourceService()->getProperty("i9100-data-media")==dat);
 IOMedia *pin=i9100_emmc_alias_copy_root();assert(pin==sys);pin->release();
}
static bool consumer_has(i9100_emmc_native *n,uintptr_t who)
{
 if(!n||!who)return false;
 for(unsigned i=0;i<4;i++)if(r146_native_consumer(n,i)==who)return true;
 return false;
}
static void require_worker_hold_peek(void *w,i9100_emmc_native *native)
{
 assert(w&&native);
 assert(r146_worker_held(w)==1);
 assert(r146_worker_native(w)==(uintptr_t)native);
 i9100_emmc_worker_status st;
 assert(i9100_emmc_worker_snapshot((i9100_emmc_worker *)w,&st)==0);
 assert(st.held==1&&st.closed==0&&st.fault==0&&st.quarantined==0);
}
static void require_exact_parent_identity()
{
 uintptr_t parent=ad_parent_owner();
 uintptr_t bootself=r146_boot_retained_self();
 i9100_emmc_native *native=(i9100_emmc_native *)r146_boot_native();
 assert(parent&&bootself&&native);
 /* Authority/reservation and permanent root pin are exact live values. */
 assert(ad_parent_op()==2); /* I9100_GSOP_LIVE in the verbatim parent TU */
 assert(ad_parent_root()==1&&ad_parent_root_hold()==1);
 assert(ad_parent_children()==3); /* permanent root + boot borrow + native hold */
 /* Typed boot/native parent holds: valid owner, self-pin and identical context. */
 assert(r146_boot_parent_owned()==1);
 assert(r146_boot_parent_self()==r146_boot_parent_address());
 assert(r146_boot_parent_context()==parent);
 assert(r146_native_parent(native)==parent);
 assert(r146_native_parent_hold_owned(native)==1);
 assert(r146_native_parent_hold_self(native)==r146_native_parent_hold_address(native));
 assert(r146_native_parent_hold_context(native)==parent);
 assert(r146_native_phase(native)==2&&r146_native_map_count(native)==5); /* EN_READY / EN_MAPS */
 assert(r146_boot_raw()==(uintptr_t)chain.raw);
 assert(r146_raw_native(chain.raw)==(uintptr_t)native);
 assert(r146_raw_held(chain.raw)==1);
 assert(r146_storage_native(chain.storage)==(uintptr_t)native);
 assert(r146_storage_held(chain.storage)==1);
 assert(chain.raw->nativeContext()==native);
}
static void require_exact_consumer_media_ledger()
{
 i9100_emmc_native *native=(i9100_emmc_native *)r146_boot_native();
 assert(native);
 uintptr_t rawp=(uintptr_t)chain.raw,storagep=(uintptr_t)chain.storage;
 uintptr_t rawworker=r146_raw_worker(chain.raw),storageworker=r146_storage_worker(chain.storage);
 assert(rawworker&&storageworker&&rawworker!=storageworker);
 require_worker_hold_peek((void *)rawworker,native);
 require_worker_hold_peek((void *)storageworker,native);
 /* Production truth in this chain is four mechanical native consumer slots:
  * RAW service, RAW worker, storage service and storage worker. The worker
  * holds are real holds, not hidden bookkeeping; no fifth or foreign slot. */
 assert(r146_native_consumer_count(native)==4);
 assert(consumer_has(native,rawp)&&consumer_has(native,rawworker));
 assert(consumer_has(native,storagep)&&consumer_has(native,storageworker));
 uintptr_t seen[4]={0,0,0,0};unsigned count=0;
 for(unsigned i=0;i<4;i++)if(r146_native_consumer(native,i)){
  for(unsigned j=0;j<count;j++)assert(seen[j]!=r146_native_consumer(native,i));
  seen[count++]=r146_native_consumer(native,i);
 }
 assert(count==4);
 /* Exact provider chain and both media geometry/access roles. */
 IOMedia *sys=chain_role_media("9"),*dat=chain_role_media("10");
 assert(sys&&dat);
 assert(r146_storage_media(chain.storage,1)==(uintptr_t)sys);
 assert(r146_storage_media(chain.storage,2)==(uintptr_t)dat);
 assert(sys->getProvider()==chain.storage&&dat->getProvider()==chain.storage);
 assert(chain.storage->getProvider()==chain.whole);
 assert(chain.whole->getProvider()==chain.driver);
 assert(chain.driver->getProvider()==chain.raw);
 struct i9100_emmc_native_snapshot observed;
 assert(i9100_emmc_boot_snapshot((i9100_emmc_boot_owner *)r146_boot_retained_self(),&observed)==0);
 assert(sys->getBase()==observed.system.start_lba*512ULL&&sys->getSize()==observed.system.sectors*512ULL&&!sys->isWritable());
 assert(dat->getBase()==observed.data.start_lba*512ULL&&dat->getSize()==observed.data.sectors*512ULL&&dat->isWritable());
}
static void require_native_close_busy_unchanged()
{
 i9100_emmc_native *native=(i9100_emmc_native *)r146_boot_native();
 assert(native);
 uintptr_t before[4];unsigned beforecount=r146_native_consumer_count(native);
 for(unsigned i=0;i<4;i++)before[i]=r146_native_consumer(native,i);
 uintptr_t parentbefore=ad_parent_owner();unsigned childrenbefore=ad_parent_children();
 uintptr_t bootnativebefore=r146_boot_native();
 i9100_emmc_native *owner=native;
 int rc=i9100_emmc_native_close(&owner);
 assert(rc==I9100_EMMC_BUSY&&owner==native);
 assert(r146_boot_native()==bootnativebefore);
 assert(ad_parent_owner()==parentbefore&&ad_parent_children()==childrenbefore);
 assert(r146_native_consumer_count(native)==beforecount);
 for(unsigned i=0;i<4;i++)assert(r146_native_consumer(native,i)==before[i]);
 assert(r146_native_map_count(native)==5);
 pe_host_event("chain-native-close-busy-ledger-verified");
}
static void require_rootfind_system(const char *name,dev_t dev,u_int32_t flags)
{
 assert(!strcmp(name,"disk0s9"));
 assert(flags==0);
 int sysminor=i9100_test_minor_id_of(chain_role_media("9"));assert((unsigned)r141_major(dev)==14&&(unsigned)r141_minor(dev)==(unsigned)sysminor);
 IOMedia *pin=i9100_emmc_alias_copy_root();assert(pin==chain_role_media("9"));pin->release();
}
static unsigned chain_wait_misses=0;
static void chain_delay_hook(const char *phase,IOService *)
{
 if(!strcmp(phase,"miss")){
  chain_wait_misses++;
  if(chain_wait_misses>6&&r145_defer_bsd&&!r145_bsd_release)chain_release_delayed_bsd();
 }
}
static void reset_chain_state()
{
 chain=R145Chain();
 r145_defer_bsd=r145_bsd_release=false;chain_wait_misses=0;r144_fail_block_attach=r144_fail_storage_attach=false;g_devfs_fail_after=-1;g_alloc_fail_after=-1;g_r143_iomalloc_fail=false;
 g_r143_sim_time_ms=0;g_r143_wait_calls=0;g_r143_usb_state_count=0;g_r143_wait_hook=nullptr;
 memset((void *)g_r143_wait_timeout_seconds,0,sizeof(g_r143_wait_timeout_seconds));
}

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
 reset_chain_state();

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

 else if(!strcmp(sc,"chain-internal-root")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();reset_chain_state();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();
  check_tail(false,false);
  assert(raw_registered==1&&(int)i9100_emmc_boot_diag[1]==D_PUBLISHED);
  pump_registry();
  require_chain_complete();
  require_exact_parent_identity();
  require_exact_consumer_media_ledger();
  require_native_close_busy_unchanged();
  char name[128]={0};dev_t dev=0;u_int32_t flags=0;
  IOMedia *sys=chain_role_media("9");unsigned before=sys->getRetainCount();
  kern_return_t rc=IOFindBSDRoot(name,sizeof(name),&dev,&flags);
  assert(rc==kIOReturnSuccess);
  require_rootfind_system(name,dev,flags);
  assert(sys->getRetainCount()==before); /* copy_root pin balanced by iofrootx */
  assert(ad_parent_children()==3); /* two rootfind pins are balanced, no parent debt */
  assert(g_r143_wait_calls==1&&g_r143_wait_timeout_seconds[0]==5);
  chosen_clear_contract();
  retained_world=w;
  retain_boot_debt();
 }
 else if(!strcmp(sc,"chain-delayed-root")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();reset_chain_state();r145_defer_bsd=true;
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();
  pump_registry();
  assert(chain.storage&&chain.slices.size()==2&&chain.bsd_clients.empty()&&chain.deferred_bsd.size()==2);
  assert(!IOService::getResourceService()->getProperty("i9100-system-media"));
  g_r143_wait_hook=chain_delay_hook;
  char name[128]={0};dev_t dev=0;u_int32_t flags=0;
  kern_return_t rc=IOFindBSDRoot(name,sizeof(name),&dev,&flags);
  assert(rc==kIOReturnSuccess);
  require_rootfind_system(name,dev,flags);
  require_chain_complete();
  require_exact_parent_identity();
  require_exact_consumer_media_ledger();
  assert(ad_parent_children()==3);
  assert(g_r143_wait_calls>=7);
  for(unsigned i=0;i<7&&i<g_r143_wait_calls;i++)assert(g_r143_wait_timeout_seconds[i]==5);
  assert(g_r143_usb_state_count==3); /* WAITING, sixth-miss NO_ROOT, MEDIA_FOUND */
  chosen_clear_contract();
  retained_world=w;
  retain_boot_debt();
 }


 else if(!strcmp(sc,"chain-driver-attach-fail")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();reset_chain_state();r144_fail_block_attach=true;
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();pump_registry();
  assert(chain.failed&&chain.failure&&!strcmp(chain.failure,"blockdriver-probe-start"));
  assert(!chain.driver&&!chain.whole&&!chain.storage);
  assert(!IOService::getResourceService()->getProperty("i9100-system-media"));
  assert(evcount("chain-blockdriver-started")==0);
  {
   i9100_emmc_native *native=(i9100_emmc_native *)r146_boot_native();
   uintptr_t rawworker=r146_raw_worker(chain.raw);
   assert(native&&r146_boot_parent_context()==ad_parent_owner());
   assert(r146_native_parent(native)==ad_parent_owner());
   assert(r146_native_consumer_count(native)==2); /* RAW service + its real worker hold */
   assert(consumer_has(native,(uintptr_t)chain.raw)&&consumer_has(native,rawworker));
   assert(!r146_storage_native(chain.storage));
   pe_host_event("chain-driver-failure-consumer-ledger-verified");
  }
  pe_host_event("chain-driver-attach-rollback-verified");
  chosen_clear_contract();retained_world=w;retain_boot_debt();
 }
 else if(!strcmp(sc,"chain-storage-attach-fail")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();reset_chain_state();r144_fail_storage_attach=true;
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();pump_registry();
  assert(chain.failed&&chain.failure&&!strcmp(chain.failure,"storage-probe-start"));
  assert(chain.driver&&chain.whole&&!chain.storage);
  assert(!IOService::getResourceService()->getProperty("i9100-system-media"));
  {
   i9100_emmc_native *native=(i9100_emmc_native *)r146_boot_native();
   uintptr_t rawworker=r146_raw_worker(chain.raw);
   assert(native&&r146_native_consumer_count(native)==2); /* still RAW service + RAW worker only */
   assert(consumer_has(native,(uintptr_t)chain.raw)&&consumer_has(native,rawworker));
   pe_host_event("chain-storage-failure-consumer-ledger-verified");
  }
  pe_host_event("chain-storage-attach-rollback-verified");
  chosen_clear_contract();retained_world=w;retain_boot_debt();
 }
 else if(!strcmp(sc,"chain-devfs-node-fail")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();reset_chain_state();g_devfs_fail_after=1; /* second devfs operation: first media char node */
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();pump_registry();
  assert(chain.failed&&chain.failure&&!strcmp(chain.failure,"bsdclient-start"));
  assert(chain.storage&&chain.bsd_clients.empty());
  assert(!IOService::getResourceService()->getProperty("i9100-system-media"));
  assert(!IOService::getResourceService()->getProperty("i9100-data-media"));
  unsigned removals=0;for(int ei=0;ei<g_devfs_count;ei++)if(g_devfs_log[ei].op==2)removals++;
  assert(removals>=1); /* real MinorTable rollback removed the partial original node */
  {
   i9100_emmc_native *native=(i9100_emmc_native *)r146_boot_native();
   uintptr_t rawworker=r146_raw_worker(chain.raw),storageworker=r146_storage_worker(chain.storage);
   assert(native&&r146_native_consumer_count(native)==4);
   assert(consumer_has(native,(uintptr_t)chain.raw)&&consumer_has(native,rawworker));
   assert(consumer_has(native,(uintptr_t)chain.storage)&&consumer_has(native,storageworker));
   assert(r146_raw_native(chain.raw)==(uintptr_t)native&&r146_storage_native(chain.storage)==(uintptr_t)native);
   assert(r146_boot_parent_context()==ad_parent_owner());
   pe_host_event("chain-devfs-failure-consumer-ledger-verified");
  }
  pe_host_event("chain-devfs-rollback-verified");
  chosen_clear_contract();retained_world=w;retain_boot_debt();
 }

 else if(!strcmp(sc,"chain-revoke-stale-ticket")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();reset_chain_state();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();pump_registry();require_chain_complete();
  IOMedia *sys=chain_role_media("9"),*dat=chain_role_media("10");
  uint64_t systicket=i9100_emmc_alias_ticket(sys),datticket=i9100_emmc_alias_ticket(dat);
  assert(systicket&&datticket&&systicket!=datticket);
  /* Production invalidate is the exact pre-removal revocation operation used
   * by storage terminate/stop. Readiness for the pair disappears atomically. */
  i9100_emmc_alias_invalidate(sys);
  assert(!IOService::getResourceService()->getProperty("i9100-system-media"));
  assert(!IOService::getResourceService()->getProperty("i9100-data-media"));
  assert(i9100_emmc_alias_copy_root()==nullptr);
  /* A stale creation ticket cannot recommit or resurrect root readiness. */
  i9100_emmc_alias_commit(sys,systicket);
  assert(!IOService::getResourceService()->getProperty("i9100-system-media"));
  assert(!IOService::getResourceService()->getProperty("i9100-data-media"));
  assert(i9100_emmc_alias_copy_root()==nullptr);
  i9100_emmc_alias_invalidate(dat);
  assert(i9100_emmc_alias_copy_root()==nullptr);
  pe_host_event("chain-revoke-stale-ticket-verified");
  chosen_clear_contract();retained_world=w;retain_boot_debt();
 }
 else if(!strcmp(sc,"chain-duplicate-publish-rejected")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();reset_chain_state();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();pump_registry();require_chain_complete();
  IOMedia *sys=chain_role_media("9");
  uint64_t original=i9100_emmc_alias_ticket(sys),stolen=0;int fakeb=0,fakec=0;
  int rc=i9100_emmc_alias_publish(sys,&fakeb,&fakec,&stolen);
  assert(rc==-1&&stolen==0);
  assert(i9100_emmc_alias_ticket(sys)==original);
  IOMedia *pin=i9100_emmc_alias_copy_root();assert(pin==sys);pin->release();
  pe_host_event("chain-duplicate-publish-rejected-verified");
  chosen_clear_contract();retained_world=w;retain_boot_debt();
 }
 else if(!strcmp(sc,"chain-iomalloc-failure")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();reset_chain_state();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();pump_registry();require_chain_complete();
  g_r143_iomalloc_fail=true;
  char name[128];memset(name,'X',sizeof(name));dev_t dev=(dev_t)0x5a5a5a5a;u_int32_t flags=0xa5a5a5a5;
  kern_return_t rc=IOFindBSDRoot(name,sizeof(name),&dev,&flags);
  assert(rc==kIOReturnNoMemory);
  for(unsigned i=0;i<sizeof(name);i++)assert(name[i]=='X');
  assert((uint32_t)dev==0x5a5a5a5a&&flags==0xa5a5a5a5);
  assert(g_r143_wait_calls==0&&g_r143_usb_state_count==0);
  pe_host_event("chain-iomalloc-sentinel-verified");
  chosen_clear_contract();retained_world=w;retain_boot_debt();
 }
 else if(!strcmp(sc,"chain-negative-matrix")){args_on();arg_bootdata.present=1;arg_bootdata.value=1;
  internal_selected();reset_chain_state();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  chosen_set_contract(wire);
  PEWorld *w=drive_pe_new();pump_registry();require_chain_complete();
  OSDictionary *rawp=personality_for("IOS6I9100EMMCBlockDriver");
  OSDictionary *storep=personality_for("IOS6I9100EMMCStorage");
  OSDictionary *bsdp=personality_for("IOMediaBSDClient");
  assert(rawp&&storep&&bsdp);
  /* RAW family match rejects generic block and both partition-scheme drivers. */
  for(const char *bad:{"IOBlockStorageDriver","IOFDiskPartitionScheme","IODOSPartitionScheme"}){
   OSDictionary *neg=personality_with_class(rawp,bad);
   assert(!personality_matches_exact(chain.raw,neg));neg->release();
  }
  /* Whole accepts only the storage personality; undefined/generic partition
   * schemes are rejected by the verbatim production IOMedia family match. */
  assert(personality_matches_exact(chain.whole,storep));
  for(const char *bad:{"IOFDiskPartitionScheme","IODOSPartitionScheme","IOApplePartitionScheme","IOBlockStorageDriver"}){
   OSDictionary *neg=personality_with_class(storep,bad);
   assert(!personality_matches_exact(chain.whole,neg));neg->release();
  }
  IOMedia *sys=chain_role_media("9"),*dat=chain_role_media("10");
  /* Slices allow the real BSD client, but neither writable nor readonly slice
   * may steal the storage personality a second time. */
  assert(personality_matches_exact(sys,bsdp)&&personality_matches_exact(dat,bsdp));
  assert(!personality_matches_exact(sys,storep)&&!personality_matches_exact(dat,storep));
  /* Media with no defined partition/scheme content also fails every non-BSD
   * non-storage class query rather than being claimed generically. */
  OSDictionary *undef=personality_with_class(storep,"IOUndefinedPartitionScheme");
  assert(!personality_matches_exact(chain.whole,undef));undef->release();
  pe_host_event("chain-negative-matrix-verified");
  chosen_clear_contract();retained_world=w;retain_boot_debt();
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
 else if(!strcmp(sc,"chain-lsan-negative-control")){
  /* Real negative control: this allocation is unreachable at the explicit
   * recoverable scan below, so LSan must report it and the process must fail. */
  (void)IOMalloc(4096);
  pe_host_event("chain-lsan-negative-control-armed");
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
 if(strcmp(sc,"chain-lsan-negative-control"))printf("PASS emmc-pe %s\n",sc);
 int r146_lsan_leaks=__lsan_do_recoverable_leak_check();
 fprintf(stderr,"R146_EXPLICIT_LSAN=%d\n",r146_lsan_leaks);
 fflush(stdout);fflush(stderr);_exit(r146_lsan_leaks?86:0); /* kernel-lifetime registry boundary */
}
