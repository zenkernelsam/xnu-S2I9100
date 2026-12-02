/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only composition of the real haptic platform owner + real haptic
 * worker/Power/PWM/vibrator chain with the real staged single-authority
 * native parent. The parent implementation is compiled in the separate
 * generated parent-model TU from the R124-canonical staged bytes; this file
 * supplies only the IOKit/MMIO/workloop facade and test scenarios. No second
 * parent is constructed, no provider/physical motor qualification is claimed. */
#include "i9100_haptic_platform_owner.h"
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
extern "C" int PE_parse_boot_argn(const char *key,void *out,int length)
{
 assert(length==(int)sizeof(unsigned));
 if(!strcmp(key,"i9100parent")){*(unsigned *)out=boot_parent;return boot_present;}
 if(!strcmp(key,"i9100gpio2shared")){*(unsigned *)out=boot_shared;return boot_present;}
 if(!strcmp(key,"i9100gpio2single")){*(unsigned *)out=boot_single;return boot_present;}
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
static struct i9100_haptic_platform_evidence make_evidence()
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
static int open_owner(IOService *platform,struct i9100_haptic_platform_owner_handle *h,struct i9100_haptic_platform_evidence *e)
{return i9100_haptic_platform_owner_open(1,platform,e,h);}

/* ---- scenarios ---- */
static void s_disabled_missing_invalid()
{
 reset_memory();Supply s;IOService platform;
 unsigned before=haptic_allocations;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();fill_valid();
 assert(i9100_haptic_platform_owner_open(0,&platform,&e,&h)==I9100_HAPTIC_OWNER_DISABLED);
 assert(haptic_allocations==before&&!pin_count&&!check_count&&!release_count&&!h.self);
 assert(i9100_haptic_platform_owner_open(1,&platform,0,&h)==I9100_HAPTIC_OWNER_PROVIDER);
 e.abi=0;assert(i9100_haptic_platform_owner_open(1,&platform,&e,&h)==I9100_HAPTIC_OWNER_PROVIDER);
 e=make_evidence();e.ready=0;assert(i9100_haptic_platform_owner_open(1,&platform,&e,&h)==I9100_HAPTIC_OWNER_PROVIDER);
 e=make_evidence();e.worker_profile=0;assert(i9100_haptic_platform_owner_open(1,&platform,&e,&h)==I9100_HAPTIC_OWNER_PROVIDER);
 e=make_evidence();e.check=0;assert(i9100_haptic_platform_owner_open(1,&platform,&e,&h)==I9100_HAPTIC_OWNER_PROVIDER);
 e=make_evidence();assert(i9100_haptic_platform_owner_open(1,0,&e,&h)==I9100_HAPTIC_OWNER_ARGUMENT);
 assert(i9100_haptic_platform_owner_open(1,&platform,&e,0)==I9100_HAPTIC_OWNER_ARGUMENT);
 assert(haptic_allocations==before&&!pin_count&&!release_count);
 pass("disabled-missing-invalid");
}
static void s_missing_parent()
{
 reset_memory();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 int rc=open_owner(&platform,&h,&e);
 assert(rc==I9100_GPIO_OWNER);
 assert(pin_count==1&&check_count==1&&release_count==1);
 assert(!h.self&&!h.owned);assert(!ap_parent_children());
 pass("missing-parent");
}
static void s_live_pulse_cancel_close()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 assert(!open_owner(&platform,&h,&e));
 assert(pin_count==1&&check_count==1&&!release_count);
 assert(pin_cookie==(void *)0x5150&&check_cookie==(void *)0x5150);
 struct i9100_haptic_platform_owner_status st={};
 assert(!i9100_haptic_platform_owner_status(&h,&st));
 assert(st.phase==I9100_HAPTIC_OWNER_PHASE_LIVE&&st.generation==h.generation);
 assert(st.platform_retained&&st.evidence_pinned&&st.parent_borrowed&&st.worker_owned);
 assert(st.worker_ready&&st.parent_held&&st.power_held&&st.pin_owned&&st.clock_owned&&!st.active);
 assert(!i9100_haptic_platform_owner_pulse(&h,50,10));
 assert(!i9100_haptic_platform_owner_status(&h,&st));
 assert(st.active&&st.pwm_running&&st.pulses==1&&st.deadline_ns);
 assert(s.hardware.gpio.hapticMemory[2]==0xc3);
 assert(!i9100_haptic_platform_owner_cancel(&h));
 assert(!i9100_haptic_platform_owner_status(&h,&st));
 assert(!st.active&&!st.pwm_running);
 assert(!i9100_haptic_platform_owner_pulse(&h,40,10));
 assert(!i9100_haptic_platform_owner_status(&h,&st));
 assert(st.active&&st.pulses==2);
 assert(!i9100_haptic_platform_owner_close(&h));
 assert(!h.self&&!h.owned&&release_count==1);
 assert(s.hardware.gpio.hapticMemory[2]==0x83&&s.hardware.gpio.memory[0x48]==0x28);
 pass("live-pulse-cancel-close");
}
static void s_pin_window_valid()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 /* profile storage is zero until pin fills it: a copy taken before the pin
  * would fail validation, so a LIVE open proves the post-pin copy window. */
 assert(!open_owner(&platform,&h,&e));
 assert(provider_profile.pclk_hz==100000000U);
 assert(!i9100_haptic_platform_owner_close(&h));
 pass("pin-window-valid");
}
static void s_pin_invalid_release_debt()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 provider_pin_mode=PIN_FILL_VALID|PIN_FILL_INVALID;
 int rc=open_owner(&platform,&h,&e);
 assert(rc==I9100_HAPTIC_OWNER_PROVIDER);
 assert(pin_count==1&&release_count==1&&!check_count);
 assert(!h.self&&release_cookie==(void *)0x5150);
 pass("pin-invalid-release-debt");
}
static void s_provider_revoked_check()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 provider_revoked=1;
 int rc=open_owner(&platform,&h,&e);
 assert(rc==I9100_HAPTIC_OWNER_PROVIDER);
 assert(pin_count==1&&release_count==1);
 assert(!h.self);
 pass("provider-revoked-check");
}
static void s_check_copy_isolated()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 provider_pin_mode=PIN_FILL_VALID|CHECK_MUTATE_SOURCE;
 /* check corrupts the provider storage; the owner must have copied bytes
  * before check and must validate/use its private copy, so open stays live. */
 assert(!open_owner(&platform,&h,&e));
 assert(!provider_profile.pclk_hz&&!provider_profile.board_and_clock_verified);
 assert(!i9100_haptic_platform_owner_pulse(&h,30,10));
 assert(!i9100_haptic_platform_owner_close(&h));
 pass("check-copy-isolated");
}
static void s_worker_create_failure_cleanup()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 pwm_memory[0x139d0000U][8/4]|=0x100U;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 int rc=open_owner(&platform,&h,&e);
 assert(rc==I9100_PWM_BUSY);
 assert(pin_count==1&&check_count==1&&release_count==1);
 assert(!h.self);
 pwm_memory[0x139d0000U][8/4]&=~0x100U;
 struct i9100_haptic_platform_evidence e2=make_evidence();
 assert(!open_owner(&platform,&h,&e2));
 assert(!i9100_haptic_platform_owner_close(&h));
 pass("worker-create-failure-cleanup");
}
static void s_destroy_failure_debt_retry()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 assert(!open_owner(&platform,&h,&e));
 assert(!i9100_haptic_platform_owner_pulse(&h,50,10));
 pwm_stop_drop=1;
 int rc=i9100_haptic_platform_owner_close(&h);
 assert(rc&&h.self==(uintptr_t)&h&&h.owned);
 struct i9100_haptic_platform_owner_status st={};
 assert(!i9100_haptic_platform_owner_status(&h,&st));
 assert(st.phase==I9100_HAPTIC_OWNER_PHASE_FAILED&&st.cleanup_error&&st.worker_owned&&!release_count);
 pwm_stop_drop=0;
 assert(!i9100_haptic_platform_owner_close(&h));
 assert(!h.self&&release_count==1);
 pass("destroy-failure-debt-retry");
}
static void s_release_failure_debt()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 assert(!open_owner(&platform,&h,&e));
 provider_release_fail=1;
 int rc=i9100_haptic_platform_owner_close(&h);
 assert(rc==-77&&h.self==(uintptr_t)&h);
 struct i9100_haptic_platform_owner_status st={};
 assert(!i9100_haptic_platform_owner_status(&h,&st));
 assert(st.phase==I9100_HAPTIC_OWNER_PHASE_FAILED&&st.evidence_pinned&&!st.worker_owned&&!st.parent_borrowed);
 assert(release_count==1);
 assert(!i9100_haptic_platform_owner_close(&h));
 assert(!h.self&&release_count==2);
 pass("release-failure-debt");
}
static void s_revoked_repulse_no_restart()
{
 reset_memory();bootstrap_on();Supply s(true);IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 assert(!open_owner(&platform,&h,&e));
 assert(!i9100_haptic_platform_owner_pulse(&h,50,10));
 s.revoke();
 int first=i9100_haptic_platform_owner_pulse(&h,50,10);
 int second=i9100_haptic_platform_owner_pulse(&h,50,10);
 assert(first==I9100_SHARED_NOT_READY&&second==I9100_VIB_DISABLED);
 struct i9100_haptic_platform_owner_status st={};
 assert(!i9100_haptic_platform_owner_status(&h,&st));
 assert(st.fault&&!st.active&&!st.pwm_running);
 assert(!i9100_haptic_platform_owner_close(&h));
 assert(!h.self&&s.hardware.gpio.hapticMemory[2]==0x83);
 pass("revoked-repulse-no-restart");
}
static void s_copy_stale_reject()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={},copy={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 assert(!open_owner(&platform,&h,&e));
 memcpy(&copy,&h,sizeof(copy));
 struct i9100_haptic_platform_owner_status st={};
 assert(i9100_haptic_platform_owner_status(&copy,&st)==I9100_HAPTIC_OWNER_OWNER);
 assert(i9100_haptic_platform_owner_pulse(&copy,30,10)==I9100_HAPTIC_OWNER_OWNER);
 assert(i9100_haptic_platform_owner_close(&copy)==I9100_HAPTIC_OWNER_OWNER);
 assert(copy.owner==h.owner);
 assert(!i9100_haptic_platform_owner_close(&h));
 assert(i9100_haptic_platform_owner_status(&copy,&st)==I9100_HAPTIC_OWNER_OWNER);
 assert(i9100_haptic_platform_owner_close(&copy)==I9100_HAPTIC_OWNER_OWNER);
 pass("copy-stale-reject");
}
static void s_same_address_generation()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={},stale={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 assert(!open_owner(&platform,&h,&e));
 uint32_t g1=h.generation;memcpy(&stale,&h,sizeof(stale));
 assert(!i9100_haptic_platform_owner_close(&h));
 struct i9100_haptic_platform_evidence e2=make_evidence();
 assert(!open_owner(&platform,&h,&e2));
 assert(h.generation!=g1);
 assert(i9100_haptic_platform_owner_close(&stale)==I9100_HAPTIC_OWNER_OWNER);
 struct i9100_haptic_platform_owner_status st={};
 assert(i9100_haptic_platform_owner_status(&stale,&st)==I9100_HAPTIC_OWNER_OWNER);
 assert(!i9100_haptic_platform_owner_close(&h));
 pass("same-address-generation");
}
extern "C" void i9100_haptic_owner_model_force_generation_exhausted(void);
static void s_generation_limit()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 i9100_haptic_owner_model_force_generation_exhausted();
 unsigned before=haptic_allocations;
 assert(i9100_haptic_platform_owner_open(1,&platform,&e,&h)==I9100_HAPTIC_OWNER_IO);
 assert(haptic_allocations==before&&!pin_count&&!h.self);
 pass("generation-limit");
}
static void s_threads()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 assert(!open_owner(&platform,&h,&e));
 std::atomic<unsigned> done(0);
 std::thread ts[4];
 for(unsigned n=0;n<4;n++)ts[n]=std::thread([&h,&done,n]{
  struct i9100_haptic_platform_owner_status st={};
  for(unsigned k=0;k<60;k++){
   i9100_haptic_platform_owner_status(&h,&st);
   if((k+n)%3==0)i9100_haptic_platform_owner_pulse(&h,20,10);
   else if((k+n)%3==1)i9100_haptic_platform_owner_cancel(&h);
  }
  done++;
 });
 for(unsigned n=0;n<4;n++)ts[n].join();
 assert(done==4);
 assert(!i9100_haptic_platform_owner_close(&h));
 pass("threads");
}
static void s_callback_reentrant()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 provider_reentrant_handle=&h;provider_reentrant_mode=1U<<1;
 assert(!open_owner(&platform,&h,&e));
 assert(provider_re_status_rc[1]==I9100_HAPTIC_OWNER_BUSY&&provider_re_close_rc[1]==I9100_HAPTIC_OWNER_BUSY);
 provider_reentrant_mode=1U<<3;
 assert(!i9100_haptic_platform_owner_close(&h));
 assert(provider_re_status_rc[3]==I9100_HAPTIC_OWNER_BUSY&&provider_re_close_rc[3]==I9100_HAPTIC_OWNER_BUSY);
 pass("callback-reentrant");
}
static void s_status_overlap_protect()
{
 reset_memory();bootstrap_on();Supply s;IOService platform;
 struct i9100_haptic_platform_owner_handle h={},before={};
 struct i9100_haptic_platform_evidence e=make_evidence();
 assert(!open_owner(&platform,&h,&e));
 memcpy(&before,&h,sizeof(h));
 assert(i9100_haptic_platform_owner_status(&h,(struct i9100_haptic_platform_owner_status *)&h)==I9100_HAPTIC_OWNER_ARGUMENT);
 assert(!memcmp(&before,&h,sizeof(h)));
 assert(i9100_haptic_platform_owner_status(0,(struct i9100_haptic_platform_owner_status *)&h)==I9100_HAPTIC_OWNER_ARGUMENT);
 struct i9100_haptic_platform_owner_status st={};
 assert(!i9100_haptic_platform_owner_status(&h,&st)&&st.phase==I9100_HAPTIC_OWNER_PHASE_LIVE);
 assert(!i9100_haptic_platform_owner_close(&h));
 pass("status-overlap-protect");
}
static int scenario(const char *name)
{
 if(!strcmp(name,"disabled-missing-invalid")){s_disabled_missing_invalid();return 0;}
 if(!strcmp(name,"missing-parent")){s_missing_parent();return 0;}
 if(!strcmp(name,"live-pulse-cancel-close")){s_live_pulse_cancel_close();return 0;}
 if(!strcmp(name,"pin-window-valid")){s_pin_window_valid();return 0;}
 if(!strcmp(name,"pin-invalid-release-debt")){s_pin_invalid_release_debt();return 0;}
 if(!strcmp(name,"provider-revoked-check")){s_provider_revoked_check();return 0;}
 if(!strcmp(name,"check-copy-isolated")){s_check_copy_isolated();return 0;}
 if(!strcmp(name,"worker-create-failure-cleanup")){s_worker_create_failure_cleanup();return 0;}
 if(!strcmp(name,"destroy-failure-debt-retry")){s_destroy_failure_debt_retry();return 0;}
 if(!strcmp(name,"release-failure-debt")){s_release_failure_debt();return 0;}
 if(!strcmp(name,"revoked-repulse-no-restart")){s_revoked_repulse_no_restart();return 0;}
 if(!strcmp(name,"copy-stale-reject")){s_copy_stale_reject();return 0;}
 if(!strcmp(name,"same-address-generation")){s_same_address_generation();return 0;}
 if(!strcmp(name,"generation-limit")){s_generation_limit();return 0;}
 if(!strcmp(name,"threads")){s_threads();return 0;}
 if(!strcmp(name,"callback-reentrant")){s_callback_reentrant();return 0;}
 if(!strcmp(name,"status-overlap-protect")){s_status_overlap_protect();return 0;}
 return 2;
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
