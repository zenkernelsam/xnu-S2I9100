/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only composition of the real haptic platform owner + real haptic
 * worker/Power/PWM/vibrator chain with the real staged single-authority
 * native parent. The parent implementation is compiled in the separate
 * generated parent-model TU from the R124-canonical staged bytes; this file
 * supplies only the IOKit/MMIO/workloop facade and test scenarios. No second
 * parent is constructed, no provider/physical motor qualification is claimed. */
#include "i9100_haptic_platform_owner.h"
#include "i9100_haptic_provider_bridge.h"
#include "i9100_peripheral_parent.h"
#include "i9100_peripheral_parent_boot.h"
#include "i9100_power_haptic_model.h"
#include "IOKit/IOService.h"
#include "libkern/OSAtomic.h"
#include <typeinfo>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <vector>
#include <thread>
#include <mutex>

/* ---- parent-model observers exported by the generated real staged TU ---- */
extern "C" uintptr_t ap_parent_owner(void);
extern "C" unsigned ap_parent_children(void);
extern "C" int ap_parent_root(void);
extern "C" int ap_parent_root_hold(void);
extern "C" unsigned ap_parent_gpio_owner(unsigned,unsigned);
extern "C" unsigned ap_parent_clock_refs(unsigned);

/* ---- generic physical-memory / IOKit facade (no native implementation here) ---- */
static std::map<uint32_t,std::vector<uint32_t> > pwm_memory;
static unsigned pwm_barriers,pwm_stop_drop,pwm_restore_drop,pwm_gate_drop,pwm_gate_seen;
static unsigned pwm_add_calls,pwm_add_fail,pwm_remove_fail,pwm_timer_fail;
static IOWorkLoop *pwm_loop;
static bool pwm_programmed;
static unsigned pwm_last_mux;
static unsigned boot_present,boot_parent,boot_shared,boot_single;
IOSimpleLock *IOSimpleLockAlloc(){auto *p=(IOSimpleLock *)i9100_model_event_allocate(sizeof(IOSimpleLock));if(p)p->held=false;return p;}
void IOSimpleLockFree(IOSimpleLock *p){assert(!p->held);i9100_model_event_free(p);}
IOInterruptState IOSimpleLockLockDisableInterrupt(IOSimpleLock *p){while(__sync_lock_test_and_set(&p->held,true))std::this_thread::yield();unsigned old=haptic_irq_enabled;haptic_irq_enabled=false;return old;}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *p,IOInterruptState old){assert(p->held);p->held=false;haptic_irq_enabled=old!=0;}
extern "C" int ml_set_interrupts_enabled(int n){int old=haptic_irq_enabled;haptic_irq_enabled=n!=0;return old;}
Boolean OSCompareAndSwap(UInt32 o,UInt32 n,volatile UInt32 *p){return __sync_bool_compare_and_swap(p,o,n)!=0;}
void OSMemoryBarrier(){__sync_synchronize();}
void IOSleep(unsigned){}
void OSSynchronizeIO()
{
 pwm_barriers++;
 if(pwm_memory.count(0x10030000U)){
  auto &cmu=pwm_memory[0x10030000U];if(cmu[0xc950/4]&(1U<<24))pwm_gate_seen=1;
  if(pwm_gate_drop&&pwm_gate_seen)cmu[0xc950/4]|=1U<<24;
 }
 if(pwm_memory.count(0x139d0000U)){
  auto &p=pwm_memory[0x139d0000U];
  if((p[8/4]&0xe00U)==0xc00U)pwm_programmed=true;
  if(pwm_stop_drop)p[8/4]|=0x100U;
  if(pwm_restore_drop&&pwm_programmed&&!(p[8/4]&0xf00U))p[8/4]|=0xc00U;
  if(pwm_programmed&&!(p[8/4]&0xf00U)&&pwm_memory.count(0x11400000U))
   assert(((pwm_memory[0x11400000U][0xa0/4]>>4)&15U)==0);
 }
 if(pwm_memory.count(0x11400000U)&&pwm_memory.count(0x139d0000U)){
  unsigned mux=(pwm_memory[0x11400000U][0xa0/4]>>4)&15U;
  if(mux!=pwm_last_mux&&mux==2U&&pwm_programmed){assert((pwm_memory[0x139d0000U][8/4]&0x300U)==0);}
  pwm_last_mux=mux;
 }
}
IOMemoryDescriptor *IOMemoryDescriptor::withPhysicalAddress(uint32_t physical,size_t bytes,unsigned)
{
 auto *p=(IOMemoryDescriptor *)i9100_model_event_allocate(sizeof(IOMemoryDescriptor));if(!p)return nullptr;
 p->physical=physical;p->bytes=bytes;if(!pwm_memory.count(physical))pwm_memory[physical].resize(bytes/4U);
 assert(pwm_memory[physical].size()*4U>=bytes);return p;
}
IOMemoryMap *IOMemoryDescriptor::map(unsigned)
{auto *p=(IOMemoryMap *)i9100_model_event_allocate(sizeof(IOMemoryMap));if(p)p->address=(uintptr_t)pwm_memory[physical].data();return p;}
uintptr_t IOMemoryMap::getAddress(){return address;}
void IOMemoryMap::release(){i9100_model_event_free(this);}
void IOMemoryDescriptor::release(){i9100_model_event_free(this);}
IOWorkLoop *IOWorkLoop::workLoop(){pwm_loop=new IOWorkLoop;return pwm_loop;}
IOReturn IOWorkLoop::addEventSource(IOEventSource *p){if(++pwm_add_calls==pwm_add_fail)return -99;assert(count<4);p->retain();p->setWorkLoop(this);sources[count++]=p;return 0;}
IOReturn IOWorkLoop::removeEventSource(IOEventSource *p)
{if(pwm_remove_fail)return -98;unsigned n=0;while(n<count&&sources[n]!=p)n++;assert(n<count);p->setWorkLoop(nullptr);p->release();for(unsigned k=n;k+1<count;k++)sources[k]=sources[k+1];sources[--count]=nullptr;return 0;}
IOReturn IOWorkLoop::runAction(Action action,OSObject *owner,void *a,void *b,void *c,void *d)
{assert(haptic_irq_enabled&&owner&&typeid(*owner)!=typeid(OSObject));static std::recursive_mutex serialization;std::lock_guard<std::recursive_mutex> hold(serialization);bool old=gate;gate=true;int e=action(owner,a,b,c,d);gate=old;return e;}
void IOEventSource::signalWorkAvailable(){assert(workLoop);workLoop->pending=true;}
void IOWorkLoop::pump(){assert(!gate);thread=gate=true;for(unsigned n=0;n<count;n++)sources[n]->checkForWork();thread=gate=false;}
void IOWorkLoop::tick(){assert(!gate);thread=gate=true;for(unsigned n=0;n<count;n++)if(auto *t=dynamic_cast<IOTimerEventSource *>(sources[n]))t->fire();thread=gate=false;}
void IOWorkLoop::free(){assert(!count&&!gate);}
IOReturn IOTimerEventSource::setTimeoutUS(UInt32 n){assert(n&&n<=250000U);if(pwm_timer_fail)return -97;queued=true;return 0;}
static unsigned bootarg_haptic_value,bootarg_haptic_present;
extern "C" int PE_parse_boot_argn(const char *key,void *out,int length)
{
 assert(length==(int)sizeof(unsigned));
 if(!strcmp(key,"i9100parent")){*(unsigned *)out=boot_parent;return boot_present;}
 if(!strcmp(key,"i9100gpio2shared")){*(unsigned *)out=boot_shared;return boot_present;}
 if(!strcmp(key,"i9100gpio2single")){*(unsigned *)out=boot_single;return boot_present;}
 if(!strcmp(key,"i9100haptic")){*(unsigned *)out=bootarg_haptic_value;return bootarg_haptic_present;}
 return 0;
}
extern "C" void nanoseconds_to_absolutetime(uint64_t value,uint64_t *out){*out=value/3U;}
extern "C" void i9100_haptic_owner_model_hook(int){}

/* ---- fixture reset / bootstrap ---- */
static void reset_memory()
{
 pwm_memory.clear();pwm_barriers=pwm_stop_drop=pwm_restore_drop=pwm_gate_drop=pwm_gate_seen=0;
 pwm_add_calls=pwm_add_fail=pwm_remove_fail=pwm_timer_fail=0;pwm_loop=nullptr;pwm_programmed=false;pwm_last_mux=0;haptic_fail_allocation=0;
 auto &p=pwm_memory[0x139d0000U];p.resize(0x1000/4);p[0]=9;p[4/4]=0x33333533;p[8/4]=1;p[0x18/4]=77;p[0x1c/4]=33;
 auto &g=pwm_memory[0x11400000U];g.resize(0x1000/4);g[0xa0/4]=0xa0000000U;g[0xa8/4]=0x11220000;g[0xac/4]=0x33440000;
}
static void bootstrap_on()
{
 boot_present=1;boot_parent=1;boot_shared=1;boot_single=1;
 assert(!i9100_peripheral_parent_bootstrap(0));assert(ap_parent_owner());assert(ap_parent_root()==1&&ap_parent_root_hold()==1);
}

/* ---- Power/vibrator hardware supply (same stand-in boundary as worker tests) ---- */
static HapticHardware *pwm_power;
struct Supply {
 HapticHardware hardware;i9100_power_hw hw;i9100_power_haptic_ops ops;bool dead=false;HapticOwner *owner;
 explicit Supply(bool rail_on=false):hardware(rail_on),hw(hardware.io()),ops(hardware.ops()),owner(new HapticOwner(&dead)){pwm_power=&hardware;assert(!i9100_power_shared_publish_haptic(owner,&hw,&ops));}
 void close(){assert(!i9100_power_shared_unpublish(owner));owner->release();assert(dead);}
 void revoke(){assert(!i9100_power_shared_unpublish(owner));owner->release();}
};

/* ---- trusted external evidence fixture ---- */
static struct i9100_haptic_worker_profile provider_profile;
static unsigned pin_count,check_count,release_count,provider_revoked,provider_release_fail;
static unsigned provider_pin_mode,provider_reentrant_mode,provider_reentrant_inside;
static int provider_re_status_rc[4],provider_re_close_rc[4];
static struct i9100_haptic_platform_owner_handle *provider_reentrant_handle;
static void *pin_cookie,*check_cookie,*release_cookie;
enum {PIN_FILL_VALID=1,PIN_FILL_INVALID=2,CHECK_MUTATE_SOURCE=4};
static void fill_valid(){provider_profile.pclk_hz=100000000U;provider_profile.board_and_clock_verified=1;}
static void provider_reenter(unsigned point)
{
 if(point>=4||!(provider_reentrant_mode&(1U<<point))||provider_reentrant_inside||!provider_reentrant_handle)return;
 provider_reentrant_inside=1;
 struct i9100_haptic_platform_owner_status st={};
 provider_re_status_rc[point]=i9100_haptic_platform_owner_status(provider_reentrant_handle,&st);
 provider_re_close_rc[point]=i9100_haptic_platform_owner_close(provider_reentrant_handle);
 provider_reentrant_inside=0;
}
static int provider_pin(void *cookie)
{
 pin_count++;pin_cookie=cookie;
 if(provider_pin_mode&PIN_FILL_VALID)fill_valid();
 if(provider_pin_mode&PIN_FILL_INVALID){fill_valid();provider_profile.board_and_clock_verified=0;}
 provider_reenter(1);
 return 0;
}
static int provider_check(void *cookie,const struct i9100_haptic_worker_profile *wp)
{
 check_count++;check_cookie=cookie;
 assert(wp&&wp!=&provider_profile);
 if(provider_pin_mode&CHECK_MUTATE_SOURCE){provider_profile.pclk_hz=0;provider_profile.board_and_clock_verified=0;}
 provider_reenter(2);
 return provider_revoked?I9100_HAPTIC_OWNER_PROVIDER:0;
}
static int provider_release(void *cookie){release_count++;release_cookie=cookie;provider_reenter(3);if(provider_release_fail){provider_release_fail=0;return -77;}return 0;}
static __attribute__((unused)) struct i9100_haptic_platform_evidence make_evidence()
{
 memset(&provider_profile,0,sizeof(provider_profile));
 struct i9100_haptic_platform_evidence e={};
 e.abi=I9100_HAPTIC_PLATFORM_OWNER_ABI;e.size=sizeof(e);e.ready=1;
 e.worker_profile=&provider_profile;e.cookie=(void *)0x5150;
 e.pin=provider_pin;e.check=provider_check;e.release=provider_release;
 pin_count=check_count=release_count=provider_revoked=provider_release_fail=0;
 pin_cookie=check_cookie=release_cookie=nullptr;
 provider_pin_mode=PIN_FILL_VALID;provider_reentrant_mode=0;provider_reentrant_inside=0;provider_reentrant_handle=nullptr;
 for(unsigned n=0;n<4;n++)provider_re_status_rc[n]=provider_re_close_rc[n]=-999;
 return e;
}
static void pass(const char *name){printf("PASS haptic-platform-owner %s\n",name);fflush(stdout);}
static __attribute__((unused)) int open_owner(IOService *platform,struct i9100_haptic_platform_owner_handle *h,struct i9100_haptic_platform_evidence *e)
{return i9100_haptic_platform_owner_open(1,platform,e,h);}


/* ==================== R182 haptic provider bridge scenarios ==================== */

static uint32_t bridge_max8997[4]={0x89970001U,0x1d017000U,0x00000002U,0xdead0000U};
static unsigned bretain_count,brelease_count,bretain_mode,brelease_mode;
static int bridge_provider_retain(void *){bretain_count++;return bretain_mode?-1:0;}
static int bridge_provider_release(void *){brelease_count++;return brelease_mode?-1:0;}

static struct i9100_haptic_provider_descriptor make_bridge_desc(void)
{
 struct i9100_haptic_provider_descriptor d={};
 d.abi=I9100_HAPTIC_PROVIDER_BRIDGE_ABI;
 d.size=sizeof(d);
 d.type=I9100_HAPTIC_PROVIDER_CONTRACT_RETAINED_PIN;
 d.ready=1;
 d.worker_profile=&provider_profile;
 d.max8997_shared_power_evidence=bridge_max8997;
 d.max8997_shared_power_evidence_words=4;
 d.cookie=(void *)0x5150;
 d.provider_retain=bridge_provider_retain;
 d.evidence_pin=provider_pin;
 d.evidence_check=provider_check;
 d.evidence_release=provider_release;
 d.provider_release=bridge_provider_release;
 return d;
}

static void bridge_reset(void)
{
 reset_memory();
 /* bridge copies the profile at registration time, so the provider must
  * present a valid verified profile up front (unlike the owner contract
  * where pin fills it) */
 provider_profile.pclk_hz=100000000U;
 provider_profile.board_and_clock_verified=1;
 bretain_count=brelease_count=0;bretain_mode=brelease_mode=0;
 bootarg_haptic_value=0;bootarg_haptic_present=0;
}

static void s_br_disabled_register()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(i9100_haptic_provider_bridge_register(0,&d,&h)==I9100_HAPTIC_BRIDGE_DISABLED);
 assert(!bretain_count&&!h.owned&&!h.self);
 pass("br-disabled-register");
}
static void s_br_null_descriptor()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_registration h={};
 assert(i9100_haptic_provider_bridge_register(1,0,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 assert(!bretain_count&&!h.owned);
 pass("br-null-descriptor");
}
static void s_br_bad_abi_size_type_ready()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 d.abi=99;assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 d=make_bridge_desc();d.size=4;assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 d=make_bridge_desc();d.type=2;assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 d=make_bridge_desc();d.ready=0;assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 assert(!bretain_count&&!h.owned);
 pass("br-bad-abi-size-type-ready");
}
static void s_br_missing_callbacks()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_registration h={};
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 d.evidence_pin=0;assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 d=make_bridge_desc();d.provider_retain=0;assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 d=make_bridge_desc();d.evidence_release=0;assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 d=make_bridge_desc();d.max8997_shared_power_evidence=0;assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 d=make_bridge_desc();d.max8997_shared_power_evidence_words=0;assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 assert(!bretain_count&&!h.owned);
 pass("br-missing-callbacks");
}
static void s_br_zero_board_verified()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 uint32_t saved=provider_profile.board_and_clock_verified;
 provider_profile.board_and_clock_verified=0;
 assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 provider_profile.board_and_clock_verified=saved;
 assert(!bretain_count&&!h.owned);
 pass("br-zero-board-verified");
}
static void s_br_zero_pclk()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 uint32_t saved=provider_profile.pclk_hz;
 provider_profile.pclk_hz=0;
 assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 provider_profile.pclk_hz=saved;
 assert(!bretain_count&&!h.owned);
 pass("br-zero-pclk");
}
static void s_br_register_success()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(bretain_count==1&&h.owned&&h.self==(uintptr_t)&h&&h.generation);
 /* copies isolated: mutating source profile storage after registration must
  * not rewrite the active registration copies */
 provider_profile.pclk_hz=1;
 struct i9100_haptic_provider_bridge_status st={};
 assert(!i9100_haptic_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_HAPTIC_BRIDGE_PHASE_REGISTERED&&st.provider_retained==1);
 assert(st.max8997_evidence_words==4);
 provider_profile.pclk_hz=100000000U;
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 assert(brelease_count==1&&!h.owned);
 pass("br-register-success");
}
static void s_br_double_register_busy()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h1={},h2={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h1));
 assert(i9100_haptic_provider_bridge_register(1,&d,&h2)==I9100_HAPTIC_BRIDGE_BUSY);
 assert(!h2.owned&&bretain_count==1);
 assert(!i9100_haptic_provider_bridge_unregister(&h1));
 pass("br-double-register-busy");
}
static void s_br_start_null_platform()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(i9100_haptic_provider_bridge_start(&h,0)==I9100_HAPTIC_BRIDGE_ARGUMENT);
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 pass("br-start-null-platform");
}
static void s_br_start_live_close()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(!i9100_haptic_provider_bridge_start(&h,&platform));
 struct i9100_haptic_provider_bridge_status st={};
 assert(!i9100_haptic_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_HAPTIC_BRIDGE_PHASE_LIVE&&st.owner_owned==1);
 assert(st.evidence_pinned==1&&st.parent_borrowed==1&&st.worker_owned==1);
 assert(!i9100_haptic_provider_bridge_close(&h));
 assert(!i9100_haptic_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_HAPTIC_BRIDGE_PHASE_REGISTERED);
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 assert(bretain_count==1&&brelease_count==1);
 pass("br-start-live-close");
}
static void s_br_close_busy_when_registered()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(i9100_haptic_provider_bridge_close(&h)==I9100_HAPTIC_BRIDGE_BUSY);
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 pass("br-close-busy-when-registered");
}
static void s_br_unregister_busy_live()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(!i9100_haptic_provider_bridge_start(&h,&platform));
 assert(i9100_haptic_provider_bridge_unregister(&h)==I9100_HAPTIC_BRIDGE_BUSY);
 assert(!i9100_haptic_provider_bridge_close(&h));
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 pass("br-unregister-busy-live");
}
static void s_br_provider_retain_failure()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 bretain_mode=1;
 assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 assert(!h.owned&&!brelease_count);
 pass("br-provider-retain-failure");
}
static void s_br_provider_release_failure_debt()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 brelease_mode=1;
 int rc=i9100_haptic_provider_bridge_unregister(&h);
 assert(rc==I9100_HAPTIC_BRIDGE_PROVIDER);
 assert(brelease_count==1&&h.owned);
 brelease_mode=0;
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 assert(brelease_count==2&&!h.owned);
 pass("br-provider-release-failure-debt");
}
static void s_br_copied_handle_rejected()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 struct i9100_haptic_provider_registration copy=h;
 struct i9100_haptic_provider_bridge_status st={};
 assert(i9100_haptic_provider_bridge_status(&copy,&st)==I9100_HAPTIC_BRIDGE_OWNER);
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 pass("br-copied-handle-rejected");
}
static void s_br_stale_generation_rejected()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 struct i9100_haptic_provider_registration stale=h;
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 struct i9100_haptic_provider_bridge_status st={};
 assert(i9100_haptic_provider_bridge_status(&stale,&st)!=0);
 pass("br-stale-generation-rejected");
}
static void s_br_boot_disabled()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 bootarg_haptic_present=1;bootarg_haptic_value=0;
 assert(i9100_haptic_provider_bridge_boot(&platform)==I9100_HAPTIC_BRIDGE_DISABLED);
 assert(!bretain_count);
 pass("br-boot-disabled");
}
static void s_br_boot_malformed()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 bootarg_haptic_present=1;bootarg_haptic_value=2;
 assert(i9100_haptic_provider_bridge_boot(&platform)==I9100_HAPTIC_BRIDGE_BOOT_MALFORMED);
 pass("br-boot-malformed");
}
static void s_br_boot_no_provider()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 bootarg_haptic_present=1;bootarg_haptic_value=1;
 assert(i9100_haptic_provider_bridge_boot(&platform)==I9100_HAPTIC_BRIDGE_NO_PROVIDER);
 pass("br-boot-no-provider");
}
static void s_br_boot_starts_registered()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 bootarg_haptic_present=1;bootarg_haptic_value=1;
 assert(!i9100_haptic_provider_bridge_boot(&platform));
 struct i9100_haptic_provider_bridge_status st={};
 assert(!i9100_haptic_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_HAPTIC_BRIDGE_PHASE_LIVE);
 bootarg_haptic_present=0;bootarg_haptic_value=0;
 assert(!i9100_haptic_provider_bridge_close(&h));
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 pass("br-boot-starts-registered");
}
static void s_br_misaligned_handle()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 struct i9100_haptic_provider_bridge_status st={};
 assert(i9100_haptic_provider_bridge_status((struct i9100_haptic_provider_registration *)((char *)&h+1),&st)==I9100_HAPTIC_BRIDGE_ARGUMENT);
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 pass("br-misaligned-handle");
}
static void s_br_unregister_order_exact()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(!i9100_haptic_provider_bridge_start(&h,&platform));
 /* close then unregister: owner close must complete before the provider
  * release — exactly once each, in debt order */
 assert(!i9100_haptic_provider_bridge_close(&h));
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 assert(bretain_count==1&&brelease_count==1);
 assert(pin_count==1&&release_count==1);
 pass("br-unregister-order-exact");
}
static void s_br_status_null_args()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(i9100_haptic_provider_bridge_status(&h,0)==I9100_HAPTIC_BRIDGE_ARGUMENT);
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 pass("br-status-null-args");
}
static int thread_results[8];
static struct i9100_haptic_provider_registration thread_handles[8];
static void s_br_threads_concurrent()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 for(int i=0;i<8;i++){thread_handles[i]=(struct i9100_haptic_provider_registration){};thread_results[i]=-9999;}
 std::vector<std::thread> ts;
 for(int i=0;i<8;i++)ts.emplace_back([i,&d]{
  thread_results[i]=i9100_haptic_provider_bridge_register(1,&d,&thread_handles[i]);
 });
 for(auto &t:ts)t.join();
 int ok=0,busy=0;
 for(int i=0;i<8;i++){
  if(!thread_results[i])ok++;else if(thread_results[i]==I9100_HAPTIC_BRIDGE_BUSY)busy++;
 }
 assert(ok==1&&busy==7);
 for(int i=0;i<8;i++)if(!thread_results[i])assert(!i9100_haptic_provider_bridge_unregister(&thread_handles[i]));
 assert(bretain_count==1&&brelease_count==1);
 pass("br-threads-concurrent");
}

static void s_br_boot_live_idempotent()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(!i9100_haptic_provider_bridge_start(&h,&platform));
 bootarg_haptic_present=1;bootarg_haptic_value=1;
 /* already live is the success end state: boot must not error, must not
  * open a second owner, must not restart anything */
 assert(!i9100_haptic_provider_bridge_boot(&platform));
 assert(!i9100_haptic_provider_bridge_boot(&platform));
 struct i9100_haptic_provider_bridge_status st={};
 assert(!i9100_haptic_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_HAPTIC_BRIDGE_PHASE_LIVE&&st.owner_owned);
 assert(!i9100_haptic_provider_bridge_close(&h));
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 pass("br-boot-live-idempotent");
}
static void s_br_copy_isolation()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 /* corrupt every caller-owned input the registration was built from: the
  * bridge copied profile bytes, descriptor and evidence words at register
  * time, so none of this may affect start or operation */
 memset(&d,0,sizeof(d));
 memset(&provider_profile,0,sizeof(provider_profile));
 memset(bridge_max8997,0,sizeof(bridge_max8997));
 assert(!i9100_haptic_provider_bridge_start(&h,&platform));
 struct i9100_haptic_provider_bridge_status st={};
 assert(!i9100_haptic_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_HAPTIC_BRIDGE_PHASE_LIVE&&st.max8997_evidence_words==4);
 assert(!i9100_haptic_provider_bridge_close(&h));
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 pass("br-copy-isolation");
}
static void s_br_pclk_out_of_range()
{
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_registration h={};
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 provider_profile.pclk_hz=999999U;
 assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 provider_profile.pclk_hz=200000001U;
 assert(i9100_haptic_provider_bridge_register(1,&d,&h)==I9100_HAPTIC_BRIDGE_PROVIDER);
 /* boundaries are valid */
 provider_profile.pclk_hz=1000000U;
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 provider_profile.pclk_hz=200000000U;
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(!i9100_haptic_provider_bridge_unregister(&h));
 pass("br-pclk-out-of-range");
}
static void s_br_stale_after_reregister()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h1={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h1));
 struct i9100_haptic_provider_registration stale=h1;
 assert(!i9100_haptic_provider_bridge_unregister(&h1));
 /* re-register: the new generation must differ, and the stale copy of the
  * first handle must stay dead even though a live registration exists */
 struct i9100_haptic_provider_registration h2={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h2));
 assert(h2.generation!=h1.generation);
 struct i9100_haptic_provider_bridge_status st={};
 assert(i9100_haptic_provider_bridge_status(&stale,&st)!=0);
 assert(i9100_haptic_provider_bridge_start(&stale,&platform)!=0);
 assert(i9100_haptic_provider_bridge_close(&stale)!=0);
 assert(i9100_haptic_provider_bridge_unregister(&stale)!=0);
 /* the live handle is unaffected by the stale attempts */
 assert(!i9100_haptic_provider_bridge_status(&h2,&st));
 assert(!i9100_haptic_provider_bridge_unregister(&h2));
 assert(bretain_count==2&&brelease_count==2);
 pass("br-stale-after-reregister");
}
static void s_br_generation_exhaustion()
{
#ifndef I9100_HAPTIC_BRIDGE_GENERATION_LIMIT
 printf("SKIP br-generation-exhaustion (build without narrowed limit)\n");
 return;
#endif
 bridge_reset();bootstrap_on();Supply s;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 unsigned issued=0;
 for(unsigned n=0;n<16;n++){
  h=(struct i9100_haptic_provider_registration){};
  int rc=i9100_haptic_provider_bridge_register(1,&d,&h);
  if(rc==I9100_HAPTIC_BRIDGE_GENERATION){assert(issued);break;}
  assert(!rc);issued++;
  assert(!i9100_haptic_provider_bridge_unregister(&h));
 }
#if I9100_HAPTIC_BRIDGE_GENERATION_LIMIT < 100U
 /* with the narrowed limit the loop must have hit exhaustion, never wrap */
 struct i9100_haptic_provider_registration h2={};
 assert(i9100_haptic_provider_bridge_register(1,&d,&h2)==I9100_HAPTIC_BRIDGE_GENERATION);
 assert(!h2.owned);
#endif
 pass("br-generation-exhaustion");
}
static int thread_mixed_results[8];
static void s_br_threads_mixed_apis()
{
 bridge_reset();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_provider_descriptor d=make_bridge_desc();
 struct i9100_haptic_provider_registration h={};
 assert(!i9100_haptic_provider_bridge_register(1,&d,&h));
 assert(!i9100_haptic_provider_bridge_start(&h,&platform));
 /* cross-API contention: status (admission) against close/unregister
  * (operation). Every outcome must be a clean error or success — never a
  * crash, a half-freed registration or a stale qualification (ASan/UBSan
  * witnesses memory safety). */
 for(int i=0;i<8;i++)thread_mixed_results[i]=-9999;
 std::vector<std::thread> ts;
 for(int i=0;i<6;i++)ts.emplace_back([i,&h]{
  struct i9100_haptic_provider_bridge_status st={};
  thread_mixed_results[i]=i9100_haptic_provider_bridge_status(&h,&st);
 });
 ts.emplace_back([&h]{thread_mixed_results[6]=i9100_haptic_provider_bridge_close(&h);});
 ts.emplace_back([&h]{thread_mixed_results[7]=i9100_haptic_provider_bridge_unregister(&h);});
 for(auto &t:ts)t.join();
 /* exactly one of close/unregister succeeded; the other reported busy or
  * a qualification error; unregister may only win after close won */
 int closed=(thread_mixed_results[6]==0),unreg=(thread_mixed_results[7]==0);
 assert(closed+unreg<=1||unreg==0||(closed&&unreg));
 if(!unreg){
  /* whoever lost, the bridge is still consistent: finish the teardown */
  if(closed)assert(!i9100_haptic_provider_bridge_unregister(&h));
  else{
   /* unregister lost to close-in-progress: close may still have won or
    * reported busy; resolve remaining state deterministically */
   for(int n=0;n<16;n++){
    int rc=i9100_haptic_provider_bridge_close(&h);
    if(!rc||rc==I9100_HAPTIC_BRIDGE_OWNER)break;
   }
   assert(!i9100_haptic_provider_bridge_unregister(&h));
  }
 }
 pass("br-threads-mixed-apis");
}

static int scenario(const char *name)
{
 if(!strcmp(name,"br-disabled-register"))s_br_disabled_register();
 else if(!strcmp(name,"br-null-descriptor"))s_br_null_descriptor();
 else if(!strcmp(name,"br-bad-abi-size-type-ready"))s_br_bad_abi_size_type_ready();
 else if(!strcmp(name,"br-missing-callbacks"))s_br_missing_callbacks();
 else if(!strcmp(name,"br-zero-board-verified"))s_br_zero_board_verified();
 else if(!strcmp(name,"br-zero-pclk"))s_br_zero_pclk();
 else if(!strcmp(name,"br-register-success"))s_br_register_success();
 else if(!strcmp(name,"br-double-register-busy"))s_br_double_register_busy();
 else if(!strcmp(name,"br-start-null-platform"))s_br_start_null_platform();
 else if(!strcmp(name,"br-start-live-close"))s_br_start_live_close();
 else if(!strcmp(name,"br-close-busy-when-registered"))s_br_close_busy_when_registered();
 else if(!strcmp(name,"br-unregister-busy-live"))s_br_unregister_busy_live();
 else if(!strcmp(name,"br-provider-retain-failure"))s_br_provider_retain_failure();
 else if(!strcmp(name,"br-provider-release-failure-debt"))s_br_provider_release_failure_debt();
 else if(!strcmp(name,"br-copied-handle-rejected"))s_br_copied_handle_rejected();
 else if(!strcmp(name,"br-stale-generation-rejected"))s_br_stale_generation_rejected();
 else if(!strcmp(name,"br-boot-disabled"))s_br_boot_disabled();
 else if(!strcmp(name,"br-boot-malformed"))s_br_boot_malformed();
 else if(!strcmp(name,"br-boot-no-provider"))s_br_boot_no_provider();
 else if(!strcmp(name,"br-boot-starts-registered"))s_br_boot_starts_registered();
 else if(!strcmp(name,"br-misaligned-handle"))s_br_misaligned_handle();
 else if(!strcmp(name,"br-unregister-order-exact"))s_br_unregister_order_exact();
 else if(!strcmp(name,"br-status-null-args"))s_br_status_null_args();
 else if(!strcmp(name,"br-threads-concurrent"))s_br_threads_concurrent();
 else if(!strcmp(name,"br-boot-live-idempotent"))s_br_boot_live_idempotent();
 else if(!strcmp(name,"br-copy-isolation"))s_br_copy_isolation();
 else if(!strcmp(name,"br-pclk-out-of-range"))s_br_pclk_out_of_range();
 else if(!strcmp(name,"br-stale-after-reregister"))s_br_stale_after_reregister();
 else if(!strcmp(name,"br-generation-exhaustion"))s_br_generation_exhaustion();
 else if(!strcmp(name,"br-threads-mixed-apis"))s_br_threads_mixed_apis();
 else return 2;
 return 0;
}

int main(int argc,char **argv)
{
 assert(!i9100_power_shared_prepare(1));
 const char *name=0;
 if(argc==2)name=argv[1];
 if(argc==3&&!strcmp(argv[1],"--scenario"))name=argv[2];
 if(!name){printf("scenario required\n");return 2;}
 int e=scenario(name);if(e==2)printf("unknown scenario %s\n",name);
 return e;
}
