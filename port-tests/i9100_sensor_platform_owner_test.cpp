/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only composition of the real sensor platform owner/worker/HID/service
 * factories with the real staged single-authority native parent.  The parent implementation is
 * compiled in the separate generated parent-model TU from the R124-canonical
 * staged bytes; this file supplies only the declared IOKit/MMIO/workloop
 * facade and test scenarios.  No second parent is constructed, no opaque
 * parent layout is copied here, and no provider/physical output qualification
 * is claimed. */
#include "i9100_sensor_platform_owner.h"
#include "offline-native-sdk/IOKit/IOBufferMemoryDescriptor.h"
#include "offline-native-sdk/mach/message.h"
#include "i9100_peripheral_parent.h"
#include "i9100_peripheral_parent_boot.h"
#include "i9100_model_iokit.h"
#include "IOKit/IOService.h"
#include "IOKit/IOUserClient.h"
#include "IOKit/i9100_model_events.h"
#include "kern/thread.h"
#include "libkern/OSAtomic.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>
#include <map>
#include <thread>
#include <mutex>
#include <vector>
#include <unistd.h>

/* ---- parent-model observers exported by the generated real staged TU ---- */
extern "C" uintptr_t ap_parent_owner(void);
extern "C" unsigned ap_parent_children(void);
extern "C" int ap_parent_root(void);
extern "C" int ap_parent_root_hold(void);
extern "C" int ap_parent_boot_state(void);
extern "C" int ap_parent_op(void);
extern "C" uintptr_t ap_parent_reg(unsigned);
extern "C" uintptr_t ap_parent_irqs(void);
extern "C" unsigned ap_parent_gpio_owner(unsigned,unsigned);
extern "C" unsigned ap_parent_clock_refs(unsigned);
extern "C" unsigned ap_parent_i2c_live(unsigned);
extern "C" unsigned ap_parent_i2c_owner_kind(unsigned);
extern "C" unsigned ap_parent_i2c_bus_enabled(unsigned);

/* ---- host machine/model state ---- */
static std::atomic<unsigned> m_allocations{0},m_contexts{0},m_locks{0},m_simple_locks{0},m_descriptors{0},m_maps{0},m_barriers{0};
static std::atomic<unsigned> m_event_allocations{0},m_event_objects{0};
static std::atomic<uint64_t> model_ns{0};
static thread_local bool irq_enabled=true,in_irq=false;
static thread_local char thread_tag;
static unsigned fail_allocation;
static unsigned fail_timer_set;
static unsigned fail_remove_source;
static unsigned pause_parent_free;
static int retire_borrow_rc;
static unsigned retire_borrow_children;
static bool force_i2c_error __attribute__((unused));
static unsigned boot_present,boot_parent,boot_shared,boot_single;

static uint32_t gpio0_mem[1024] __attribute__((aligned(4096)));
static uint32_t gpio1_mem[1024] __attribute__((aligned(4096)));
static uint32_t gpz_mem[1024] __attribute__((aligned(4096)));
static uint32_t cmu_mem[16384] __attribute__((aligned(4096)));
static uint32_t gic_mem[1024] __attribute__((aligned(4096)));
static uint32_t i2c1_mem[1024] __attribute__((aligned(4096)));
static uint32_t i2c6_mem[1024] __attribute__((aligned(4096)));
static uint32_t i2c7_mem[1024] __attribute__((aligned(4096)));
static uint32_t uart0_mem[1024] __attribute__((aligned(4096)));
static uint32_t sdio3_mem[1024] __attribute__((aligned(4096)));
static uint32_t pmu_mem[4096] __attribute__((aligned(4096)));
static uint32_t chip_mem[1024] __attribute__((aligned(4096)));
static uint32_t audss_mem[1024] __attribute__((aligned(4096)));
static uint32_t i2s_mem[1024] __attribute__((aligned(4096)));
static uint32_t pdma_mem[1024] __attribute__((aligned(4096)));

static void *backing(uint32_t physical,size_t bytes)
{
 switch(physical){
 case 0x11400000U:return bytes<=4096?gpio0_mem:nullptr;
 case 0x11000000U:return bytes<=4096?gpio1_mem:nullptr;
 case 0x03860000U:return bytes<=4096?gpz_mem:nullptr;
 case 0x10030000U:return bytes<=65536?cmu_mem:nullptr;
 case 0x10490000U:return bytes<=4096?gic_mem:nullptr;
 case 0x13870000U:return bytes<=4096?i2c1_mem:nullptr;
 case 0x138c0000U:return bytes<=4096?i2c6_mem:nullptr;
 case 0x138d0000U:return bytes<=4096?i2c7_mem:nullptr;
 case 0x13800000U:return bytes<=4096?uart0_mem:nullptr;
 case 0x12540000U:return bytes<=4096?sdio3_mem:nullptr;
 case 0x10020000U:return bytes<=16384?pmu_mem:nullptr;
 case 0x10000000U:return bytes<=4096?chip_mem:nullptr;
 case 0x03810000U:return bytes<=4096?audss_mem:nullptr;
 case 0x03830000U:return bytes<=4096?i2s_mem:nullptr;
 case 0x12680000U:return bytes<=4096?pdma_mem:nullptr;
 default:return nullptr;
 }
}

static std::vector<IOWorkLoop*> all_loops;

/* Sensor slave/register cards behind the real Samsung I2C controller. Only
 * the electrical slave boundary is modeled; controller/clock/GPIO/lease and
 * all sensor logic are production code. */
struct sensor_i2c_host {
 uint32_t shadow[5];bool active=false,started=false,rx=false,internal=false;
 unsigned con_writes=0,tx_count=0,pointer=0,address=0,starts=0,stops=0;
 bool have_tx=false;uint8_t pending_tx=0;
 uint8_t data[128][256]={};
};
static sensor_i2c_host sensor_hosts[3];
static void sensor_reset_cards()
{
 memset(sensor_hosts,0,sizeof(sensor_hosts));
 for(unsigned n=0;n<3;n++){
  sensor_hosts[n].shadow[0]=0x82;sensor_hosts[n].shadow[1]=0x80;sensor_hosts[n].shadow[2]=0x5a;sensor_hosts[n].shadow[4]=3;
  sensor_hosts[n].data[0x19][0x0f]=0x33;sensor_hosts[n].data[0x69][0x0f]=0xd3;
  sensor_hosts[n].data[0x0c][0]=0x48;
  sensor_hosts[n].data[0x0c][0x10]=sensor_hosts[n].data[0x0c][0x11]=sensor_hosts[n].data[0x0c][0x12]=128;
 }
}
static void sensor_i2c_pending(sensor_i2c_host *s,uint32_t *r)
{s->internal=true;r[0]|=0x10U;for(unsigned n=0;n<5;n++)s->shadow[n]=r[n];s->internal=false;}
static void sensor_i2c_sync(sensor_i2c_host *s,uint32_t *r)
{
 if(s->internal){for(unsigned n=0;n<5;n++)s->shadow[n]=r[n];return;}
 if(r[1]!=s->shadow[1]){
  uint32_t v=r[1];
  if(v&0x20U){
   s->active=true;s->started=true;s->rx=(v&0xc0U)==0x80U;s->con_writes=0;s->tx_count=0;s->have_tx=false;
   s->address=(r[3]>>1)&0x7fU;s->starts++;sensor_i2c_pending(s,r);
  }else if(s->active){s->started=false;}
 }
 if(s->active&&!s->rx&&r[3]!=s->shadow[3]){s->pending_tx=(uint8_t)r[3];s->have_tx=true;}
 if(s->active&&!s->started&&!(r[0]&0x10U)){s->active=false;s->rx=false;s->stops++;}
 if(s->active&&s->started&&r[0]!=s->shadow[0]){
  s->con_writes++;
  if(!s->rx&&s->have_tx){
   uint8_t byte=s->pending_tx;s->have_tx=false;
   if((s->tx_count&1U)==0)s->pointer=byte;
   else{s->data[s->address][s->pointer]=byte;if(s->address==0x0c&&s->pointer==0x0a)s->data[0x0c][2]=0;}
   s->tx_count++;
  }else if(s->rx&&s->con_writes>=2U){
   uint8_t pointer=(uint8_t)s->pointer++;uint8_t value=s->data[s->address][pointer];
   if((s->address==0x19||s->address==0x69)&&pointer==0x2d)s->data[s->address][0x27]&=~0x88U;
   if(s->address==0x0c&&pointer==9){s->data[0x0c][2]=0;s->data[0x0c][0x0a]=0;}
   s->internal=true;r[3]=value;for(unsigned n=0;n<5;n++)s->shadow[n]=r[n];s->internal=false;
  }
  sensor_i2c_pending(s,r);
 }
 for(unsigned n=0;n<5;n++)s->shadow[n]=r[n];
}
static void power_and_hw_sync()
{
 sensor_i2c_sync(&sensor_hosts[0],i2c1_mem);
 sensor_i2c_sync(&sensor_hosts[1],i2c6_mem);
 sensor_i2c_sync(&sensor_hosts[2],i2c7_mem);
}

static bool allocation_fails();
/* ---- IOKit/libkern facade ---- */
static bool allocation_fails(){return ++m_allocations==fail_allocation;}
void *IOMalloc(size_t bytes){if(allocation_fails())return nullptr;m_contexts++;return calloc(1,bytes);}
void IOFree(void *p,size_t){
 if(p&&pause_parent_free&&p==(void *)ap_parent_owner()){
  pause_parent_free=0;
  i9100_native_parent_hold probe={};
  retire_borrow_rc=i9100_peripheral_parent_borrow(&probe);
  retire_borrow_children=ap_parent_children();
  assert(!probe.owned); /* RETIRING must reject before any new debt */
 }
 if(p){assert(m_contexts);m_contexts--;free(p);}
}
IOLock *IOLockAlloc(){if(allocation_fails())return nullptr;m_locks++;return new IOLock{false};}
void IOLockFree(IOLock *p){assert(p&&!p->held&&m_locks);m_locks--;delete p;}
bool IOLockTryLock(IOLock *p){assert(p);return __sync_bool_compare_and_swap(&p->held,false,true);}
void IOLockUnlock(IOLock *p){assert(p&&p->held);__sync_lock_release(&p->held);}
void IOLockLock(IOLock *p){while(!IOLockTryLock(p))std::this_thread::yield();}
IOSimpleLock *IOSimpleLockAlloc(){if(allocation_fails())return nullptr;m_simple_locks++;return new IOSimpleLock{false};}
void IOSimpleLockFree(IOSimpleLock *p){assert(p&&!p->held&&m_simple_locks);m_simple_locks--;delete p;}
IOInterruptState IOSimpleLockLockDisableInterrupt(IOSimpleLock *p)
{assert(p);while(__sync_lock_test_and_set(&p->held,true))std::this_thread::yield();unsigned saved=irq_enabled;irq_enabled=false;return saved;}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *p,IOInterruptState saved)
{assert(p&&p->held);__sync_lock_release(&p->held);irq_enabled=saved!=0;}
Boolean OSCompareAndSwap(UInt32 o,UInt32 n,volatile UInt32 *p){return __sync_bool_compare_and_swap(p,o,n)!=0;}
void OSMemoryBarrier(){__sync_synchronize();}
void IOSleep(unsigned){}
void OSSynchronizeIO(){m_barriers++;power_and_hw_sync();}
void IODelay(unsigned us){model_ns+=(uint64_t)us*1000U;power_and_hw_sync();}
extern "C" int ml_get_interrupts_enabled(void){return irq_enabled?1:0;}
extern "C" int ml_set_interrupts_enabled(int enabled){int old=irq_enabled;irq_enabled=enabled!=0;return old;}
extern "C" int ml_at_interrupt_context(void){return in_irq?1:0;}
extern "C" uint64_t mach_absolute_time(void){return model_ns.load();}
extern "C" void absolutetime_to_nanoseconds(uint64_t value,uint64_t *out){*out=value;}
extern "C" thread_t current_thread(void){return &thread_tag;}
extern "C" int PE_parse_boot_argn(const char *key,void *out,int length)
{
 assert(length==(int)sizeof(unsigned));
 if(!strcmp(key,"i9100parent")){*(unsigned *)out=boot_parent;return boot_present;}
 if(!strcmp(key,"i9100gpio2shared")){*(unsigned *)out=boot_shared;return boot_present;}
 if(!strcmp(key,"i9100gpio2single")){*(unsigned *)out=boot_single;return boot_present;}
 return 0;
}
IOMemoryDescriptor *IOMemoryDescriptor::withPhysicalAddress(uint32_t pa,size_t bytes,unsigned direction)
{
 assert(direction==kIODirectionInOut);if(allocation_fails())return nullptr;
 if(!backing(pa,bytes))return nullptr;m_descriptors++;return new IOMemoryDescriptor{pa,bytes};
}
IOMemoryMap *IOMemoryDescriptor::map(unsigned flags)
{
 assert(flags==kIOMapInhibitCache);if(allocation_fails())return nullptr;
 void *base=backing(physical,bytes);assert(base);m_maps++;return new IOMemoryMap{(uintptr_t)base};
}
void IOMemoryDescriptor::release(){assert(m_descriptors);m_descriptors--;delete this;}
uintptr_t IOMemoryMap::getAddress(){return address;}
void IOMemoryMap::release(){assert(m_maps);m_maps--;delete this;}

/* ---- event/workloop facade ---- */
void *i9100_model_event_allocate(size_t bytes){m_event_allocations++;m_event_objects++;return calloc(1,bytes);}
void i9100_model_event_free(void *p){assert(m_event_objects);m_event_objects--;free(p);}
IOWorkLoop *IOWorkLoop::workLoop(){auto *w=new IOWorkLoop;all_loops.push_back(w);return w;}
IOReturn IOWorkLoop::addEventSource(IOEventSource *s)
{if(count>=4)return -99;s->retain();s->setWorkLoop(this);sources[count++]=s;return 0;}
IOReturn IOWorkLoop::removeEventSource(IOEventSource *s)
{unsigned n=0;while(n<count&&sources[n]!=s)n++;if(n==count)return -1;if(fail_remove_source){fail_remove_source--;return -1;}s->setWorkLoop(nullptr);s->release();
 for(unsigned k=n;k+1<count;k++)sources[k]=sources[k+1];sources[--count]=nullptr;return 0;}
IOReturn IOWorkLoop::runAction(Action action,OSObject *owner,void *a,void *b,void *c,void *d)
{bool old=gate;gate=true;IOReturn rc=action(owner,a,b,c,d);gate=old;return rc;}
void IOEventSource::signalWorkAvailable(){if(workLoop)workLoop->pending=true;}
void IOWorkLoop::pump()
{assert(!gate&&ml_get_interrupts_enabled());thread=gate=true;pending=false;for(unsigned n=0;n<count;n++)sources[n]->checkForWork();thread=gate=false;}
void IOWorkLoop::tick()
{assert(!gate&&ml_get_interrupts_enabled());thread=gate=true;for(unsigned n=0;n<count;n++)if(auto *t=dynamic_cast<IOTimerEventSource *>(sources[n]))t->fire();thread=gate=false;}
void IOWorkLoop::free(){assert(!count&&!gate);}
IOReturn IOTimerEventSource::setTimeoutUS(UInt32 us){assert(us>=1000&&us<=20000);if(fail_timer_set){fail_timer_set--;return -1;}queued=true;return 0;}

/* endpoint memory/notification facade */
static unsigned endpoint_notifications,endpoint_buffers;
static kern_return_t endpoint_notification_result;
IOBufferMemoryDescriptor *IOBufferMemoryDescriptor::withCapacity(size_t size,unsigned direction,bool)
{
 assert(size==8192&&direction==kIODirectionInOut);if(allocation_fails())return nullptr;
 auto *p=new IOBufferMemoryDescriptor;p->refs=1;p->bytes=size;p->data=calloc(1,size);assert(p->data);endpoint_buffers++;return p;
}
void IOBufferMemoryDescriptor::release()
{assert(refs);if(!--refs){free(data);assert(endpoint_buffers);endpoint_buffers--;delete this;}}
extern "C" kern_return_t mach_msg_send_from_kernel_proper(mach_msg_header_t *p,uint32_t size)
{assert(p->msgh_bits==19&&size==24&&p->msgh_size==24);endpoint_notifications++;return endpoint_notification_result;}
extern "C" void nanoseconds_to_absolutetime(uint64_t value,uint64_t *out){*out=value/3U;}
static i9100_sensor_platform_owner_handle *hook_handle;
static unsigned hook_mode;static int hook_status_rc=-999,hook_close_rc=-999;static bool hook_inside;
extern "C" void i9100_sensor_owner_model_force_generation_exhausted(void);
extern "C" void i9100_sensor_owner_model_hook(int point)
{
 if(hook_inside||!hook_handle)return;
 if(point==3&&(hook_mode&1U)){hook_inside=true;struct i9100_sensor_platform_owner_status st={};hook_status_rc=i9100_sensor_platform_owner_status(hook_handle,&st);hook_inside=false;}
 if(point==4&&(hook_mode&2U)){hook_inside=true;hook_close_rc=i9100_sensor_platform_owner_close(hook_handle);hook_inside=false;}
}

extern "C" void sp_sensor_reset_cards(void);
extern "C" unsigned sp_sensor_wrapped_inits(void);
extern "C" unsigned sp_sensor_host_stat(unsigned,unsigned);
extern "C" void sp_sensor_put(unsigned,unsigned,unsigned,unsigned);
extern "C" void sp_sensor_slave_drop(unsigned,unsigned,unsigned,unsigned);
extern "C" void sp_sensor_arm_stop_stall(unsigned,unsigned);
extern "C" void sp_sensor_set_stalled(unsigned,unsigned);
extern "C" unsigned sp_service_count(void);
extern "C" int sp_claim_service(unsigned,void *);
extern "C" int sp_unclaim_service(unsigned,void *);
extern "C" int sp_open_service(unsigned,void *);
extern "C" unsigned sp_service_registered(unsigned);
extern "C" uint64_t sp_service_forwarded(unsigned);
extern "C" int sp_claim_service(unsigned,void *);
extern "C" int sp_unclaim_service(unsigned,void *);
/* ---- fixture reset ---- */
static void clear_memory()
{
 memset(gpio0_mem,0,sizeof(gpio0_mem));memset(gpio1_mem,0,sizeof(gpio1_mem));memset(gpz_mem,0,sizeof(gpz_mem));
 memset(cmu_mem,0,sizeof(cmu_mem));memset(gic_mem,0,sizeof(gic_mem));memset(i2c1_mem,0,sizeof(i2c1_mem));
 memset(i2c6_mem,0,sizeof(i2c6_mem));memset(i2c7_mem,0,sizeof(i2c7_mem));memset(uart0_mem,0,sizeof(uart0_mem));
 memset(sdio3_mem,0,sizeof(sdio3_mem));memset(pmu_mem,0,sizeof(pmu_mem));memset(chip_mem,0,sizeof(chip_mem));
 memset(audss_mem,0,sizeof(audss_mem));memset(i2s_mem,0,sizeof(i2s_mem));memset(pdma_mem,0,sizeof(pdma_mem));
 chip_mem[0]=0x43210010U;pmu_mem[0xa00/4]=0x12340001U;cmu_mem[0xc940/4]=1U<<8;
 gpio0_mem[(0x84U)/4]|=(1U<<3)|(1U<<4);gpio0_mem[(0xa4U)/4]|=(1U<<2)|(1U<<3);gpio0_mem[(0xc4U)/4]|=(1U<<2)|(1U<<3);
 sensor_reset_cards();sp_sensor_reset_cards();all_loops.clear();model_ns=0;fail_allocation=0;fail_timer_set=0;fail_remove_source=0;irq_enabled=true;in_irq=false;
}
static void boot_args(unsigned present,unsigned parent,unsigned shared,unsigned single)
{boot_present=present;boot_parent=parent;boot_shared=shared;boot_single=single;}

/* ---- trusted external evidence fixture ---- */
static i9100_sensor_worker_profile owner_worker_profile;
static i9100_sensor_hid_profile owner_hid_profile;
static i9100_sensor_platform_evidence owner_evidence;
static unsigned pin_count,check_count,release_count,provider_revoked,provider_release_fail;
static unsigned provider_pin_mode,provider_profile_mask,provider_reentrant_mode,provider_reentrant_inside;
static int provider_re_status_rc[4],provider_re_close_rc[4];
static i9100_sensor_platform_owner_handle *provider_reentrant_handle;
static void *pin_cookie,*check_cookie,*release_cookie;
enum {PIN_FILL_VALID=1,PIN_FILL_INVALID=2,CHECK_MUTATE_SOURCE=4};
static int owner_clock(void *,uint64_t ns,uint64_t *out){if(!ns||!out)return -1;*out=ns/3U;return *out?0:-1;}
static void fill_profiles(unsigned mask)
{
 memset(&owner_worker_profile,0,sizeof(owner_worker_profile));owner_worker_profile.mask=mask;
 owner_worker_profile.pclk_hz[0]=owner_worker_profile.pclk_hz[1]=100000000U;owner_worker_profile.poll_us=10000U;
 owner_worker_profile.board_and_clock_verified=1;
 for(unsigned n=0;n<3;n++){owner_worker_profile.sensor[n].kind=(i9100_sensor_kind)(n+1);for(unsigned axis=0;axis<3;axis++)owner_worker_profile.sensor[n].axis[axis][axis]=1;}
 memset(&owner_hid_profile,0,sizeof(owner_hid_profile));owner_hid_profile.poll_us=10000U;
 owner_hid_profile.sender[0]=71;owner_hid_profile.sender[1]=72;owner_hid_profile.sender[2]=73;
 owner_hid_profile.clock.cookie=nullptr;owner_hid_profile.clock.absolute_ticks=owner_clock;
}
static void provider_reenter(unsigned point)
{
 if(point>=4||!(provider_reentrant_mode&(1U<<point))||provider_reentrant_inside||!provider_reentrant_handle)return;
 provider_reentrant_inside=1;
 struct i9100_sensor_platform_owner_status st={};
 provider_re_status_rc[point]=i9100_sensor_platform_owner_status(provider_reentrant_handle,&st);
 provider_re_close_rc[point]=i9100_sensor_platform_owner_close(provider_reentrant_handle);
 provider_reentrant_inside=0;
}
static int provider_pin(void *cookie)
{
 pin_count++;pin_cookie=cookie;
 if(provider_pin_mode&PIN_FILL_VALID)fill_profiles(provider_profile_mask);
 if(provider_pin_mode&PIN_FILL_INVALID){fill_profiles(provider_profile_mask);owner_worker_profile.board_and_clock_verified=0;}
 provider_reenter(1);
 return provider_revoked?I9100_SENSOR_OWNER_PROVIDER:0;
}
static int provider_check(void *cookie,const i9100_sensor_worker_profile *wp,const i9100_sensor_hid_profile *hp)
{
 check_count++;check_cookie=cookie;assert(wp&&hp&&wp!=&owner_worker_profile&&hp!=&owner_hid_profile);
 if(provider_pin_mode&CHECK_MUTATE_SOURCE){owner_worker_profile.mask=0;owner_hid_profile.sender[0]=0;}
 provider_reenter(2);
 return provider_revoked?I9100_SENSOR_OWNER_PROVIDER:0;
}
static int provider_release(void *cookie){release_count++;release_cookie=cookie;provider_reenter(3);if(provider_release_fail){provider_release_fail=0;return -77;}return 0;}
static void make_evidence(unsigned mask=7)
{
 fill_profiles(mask);
 memset(&owner_evidence,0,sizeof(owner_evidence));owner_evidence.abi=I9100_SENSOR_PLATFORM_OWNER_ABI;
 owner_evidence.size=sizeof(owner_evidence);owner_evidence.ready=1;owner_evidence.worker_profile=&owner_worker_profile;
 owner_evidence.hid_profile=&owner_hid_profile;owner_evidence.cookie=(void *)0x5150;
 owner_evidence.pin=provider_pin;owner_evidence.check=provider_check;owner_evidence.release=provider_release;
 pin_count=check_count=release_count=provider_revoked=provider_release_fail=0;pin_cookie=check_cookie=release_cookie=nullptr;
 provider_pin_mode=0;provider_profile_mask=mask;provider_reentrant_mode=0;provider_reentrant_inside=0;provider_reentrant_handle=nullptr;
 for(unsigned n=0;n<4;n++)provider_re_status_rc[n]=provider_re_close_rc[n]=-999;
}
static void pass(const char *name){printf("PASS sensor-platform-owner %s\n",name);fflush(stdout);}
static void bootstrap_on(){boot_args(1,1,1,1);assert(!i9100_peripheral_parent_bootstrap(0));assert(ap_parent_owner());assert(ap_parent_root()==1&&ap_parent_root_hold()==1);}
static int open_owner(IOService *platform,i9100_sensor_platform_owner_handle *h,unsigned mask=7)
{make_evidence(mask);int e=i9100_sensor_platform_owner_open(1,platform,&owner_evidence,h);if(e)fprintf(stderr,"owner-open-rc=%d\n",e);return e;}
static void tick_all(unsigned rounds=4)
{
 for(unsigned n=0;n<rounds;n++){
  model_ns+=10000000ULL;
  size_t count=all_loops.size();
  for(size_t k=0;k<count;k++)all_loops[k]->tick();
 }
}
static void card_put(unsigned host,unsigned address,unsigned reg,int value)
{sp_sensor_put(host,address,reg,(unsigned)value&255U);sp_sensor_put(host,address,reg+1U,((unsigned)value>>8)&255U);}
static void st_data(unsigned kind,int value,unsigned status=8)
{
 unsigned address=kind==1?0x19:0x69;sp_sensor_put(0,address,0x27,status);
 card_put(0,address,0x28,kind==1?value*16:value);card_put(0,address,0x2a,kind==1?-value*16:-value);card_put(0,address,0x2c,0);
}
static void mag_data()
{
 sp_sensor_put(2,0x0c,2,1);card_put(2,0x0c,3,100);card_put(2,0x0c,5,-200);card_put(2,0x0c,7,300);sp_sensor_put(2,0x0c,9,0);
}

static void s_disabled_missing_invalid()
{
 clear_memory();boot_args(1,1,1,1);assert(!i9100_peripheral_parent_bootstrap(0));IOService platform;
 i9100_sensor_platform_owner_handle h={};make_evidence();
 unsigned a=m_contexts.load(),pins=pin_count;
 assert(i9100_sensor_platform_owner_open(0,&platform,&owner_evidence,&h)==I9100_SENSOR_OWNER_DISABLED);
 assert(!h.owned&&m_contexts.load()==a&&pin_count==pins);
 assert(i9100_sensor_platform_owner_open(1,&platform,nullptr,&h)==I9100_SENSOR_OWNER_PROVIDER&&!h.owned);
 owner_evidence.ready=0;assert(i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h)==I9100_SENSOR_OWNER_PROVIDER&&!h.owned);
 make_evidence();owner_worker_profile.board_and_clock_verified=0;
 assert(i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h)==I9100_SENSOR_OWNER_PROVIDER&&!h.owned);
 pass("disabled-missing-invalid");
}
static void s_missing_parent()
{
 clear_memory();boot_args(0,0,0,0);assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_DISABLED);
 IOService platform;i9100_sensor_platform_owner_handle h={};make_evidence();
 int e=i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h);
 if(!(e!=0&&!h.owned&&pin_count==1&&release_count==1))fprintf(stderr,"e=%d owned=%u pin=%u release=%u\n",e,h.owned,pin_count,release_count);
 assert(e!=0&&!h.owned&&pin_count==1&&release_count==1);
 pass("missing-parent");
}
static void s_live_allmask_samples_close()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,7)&&h.owned);
 struct i9100_sensor_platform_owner_status st={};assert(!i9100_sensor_platform_owner_status(&h,&st));
 assert(st.phase==I9100_SENSOR_OWNER_PHASE_LIVE&&st.published_mask==7&&st.mask==7&&st.collector_running);
 assert(st.worker_running&&st.hid_running&&st.bus_owned==3&&st.worker_holds==3&&st.device_holds==7&&st.consumer_owned);
 assert(sp_service_count()==3&&sp_service_registered(0)&&sp_service_registered(1)&&sp_service_registered(2));
 owner_worker_profile.mask=1;owner_hid_profile.sender[0]=1; /* source mutation cannot alter the pinned snapshot */
 void *clients[3]={(void *)0x7100,(void *)0x7200,(void *)0x7300};
 for(unsigned n=0;n<3;n++){assert(!sp_claim_service(n,clients[n]));assert(!sp_open_service(n,clients[n]));}
 tick_all(1);st_data(1,100);st_data(2,100);mag_data();tick_all(2);
 assert(!i9100_sensor_platform_owner_status(&h,&st)&&st.mask==7);
 if(!(st.worker_error==0&&st.hid_error==0))fprintf(stderr,"worker_error=%d hid_error=%d seq=%u/%u/%u sf=%u/%u/%u act=%u/%u/%u produced=%llu/%llu wraps=%u",st.worker_error,st.hid_error,st.sensor_sequence[0],st.sensor_sequence[1],st.sensor_sequence[2],st.sensor_fault[0],st.sensor_fault[1],st.sensor_fault[2],st.sensor_active[0],st.sensor_active[1],st.sensor_active[2],(unsigned long long)st.worker_produced,(unsigned long long)st.hid_produced,sp_sensor_wrapped_inits());
 assert(st.worker_error==0&&st.hid_error==0);
 assert(sp_service_forwarded(0)>0&&sp_service_forwarded(1)>0&&sp_service_forwarded(2)>0);
 for(unsigned n=0;n<3;n++)assert(!sp_unclaim_service(n,clients[n]));
 assert(!i9100_sensor_platform_owner_close(&h)&&!h.owned);
 assert(pin_count==1&&check_count==1&&release_count==1&&release_cookie==(void *)0x5150);
 pass("live-allmask-samples-close");
}
static void s_pin_window_valid()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 make_evidence(7);memset(&owner_worker_profile,0,sizeof(owner_worker_profile));memset(&owner_hid_profile,0,sizeof(owner_hid_profile));
 provider_pin_mode=PIN_FILL_VALID|CHECK_MUTATE_SOURCE;provider_profile_mask=7;
 provider_reentrant_mode=1U<<1;provider_reentrant_handle=&h;
 assert(!i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h)&&h.owned);
 assert(pin_count==1&&check_count==1&&release_count==0);
 assert(provider_re_status_rc[1]==I9100_SENSOR_OWNER_BUSY&&provider_re_close_rc[1]==I9100_SENSOR_OWNER_BUSY);
 assert(!owner_worker_profile.mask&&!owner_hid_profile.sender[0]);
 struct i9100_sensor_platform_owner_status st={};assert(!i9100_sensor_platform_owner_status(&h,&st));
 assert(st.phase==I9100_SENSOR_OWNER_PHASE_LIVE&&st.mask==7&&st.published_mask==7);
 assert(!i9100_sensor_platform_owner_close(&h)&&!h.owned&&release_count==1);
 pass("pin-window-valid");
}
static void s_pin_invalid_release_debt()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 unsigned contexts0=m_contexts.load(),children0=ap_parent_children();
 make_evidence(7);memset(&owner_worker_profile,0,sizeof(owner_worker_profile));memset(&owner_hid_profile,0,sizeof(owner_hid_profile));
 provider_pin_mode=PIN_FILL_INVALID;provider_profile_mask=7;
 int e=i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h);
 assert(e==I9100_SENSOR_OWNER_PROVIDER&&!h.owned);
 assert(pin_count==1&&check_count==0&&release_count==1);
 assert(!ap_parent_i2c_live(0)&&!ap_parent_i2c_live(1)&&!ap_parent_i2c_live(2));
 assert(ap_parent_children()==children0&&m_contexts.load()==contexts0);
 make_evidence(7);memset(&owner_worker_profile,0,sizeof(owner_worker_profile));memset(&owner_hid_profile,0,sizeof(owner_hid_profile));
 provider_pin_mode=PIN_FILL_INVALID;provider_profile_mask=7;provider_release_fail=1;
 e=i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h);
 assert(e==I9100_SENSOR_OWNER_PROVIDER&&h.owned);
 struct i9100_sensor_platform_owner_status st={};assert(!i9100_sensor_platform_owner_status(&h,&st));
 assert(st.phase==I9100_SENSOR_OWNER_PHASE_FAILED&&st.close_stage==5&&st.evidence_pinned&&st.platform_retained&&!st.parent_borrowed);
 i9100_sensor_platform_owner_handle h2={};assert(i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h2)==I9100_SENSOR_OWNER_BUSY&&!h2.owned);
 assert(!i9100_sensor_platform_owner_close(&h)&&!h.owned&&release_count==2);
 assert(ap_parent_children()==children0&&m_contexts.load()==contexts0);
 pass("pin-invalid-release-debt");
}
static void s_worker_partial_recover()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 unsigned contexts0=m_contexts.load(),children0=ap_parent_children();
 make_evidence(1);sp_sensor_slave_drop(0,0x19,0x23,0x88);sp_sensor_arm_stop_stall(0,1);
 int e=i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h);
 if(e!=I9100_SENSOR_IO||!h.owned)fprintf(stderr,"worker-partial e=%d owned=%u\n",e,h.owned);
 assert(e==I9100_SENSOR_IO&&h.owned);
 struct i9100_sensor_platform_owner_status st={};assert(!i9100_sensor_platform_owner_status(&h,&st));
 assert(st.phase==I9100_SENSOR_OWNER_PHASE_FAILED&&st.worker_owned&&!st.hid_owned&&!st.service_owned);
 assert(st.evidence_pinned&&st.parent_borrowed&&st.platform_retained&&st.worker_fault);
 assert((st.bus_owned&1U)&&(st.worker_holds&1U)&&(st.device_holds&1U));
 i9100_sensor_platform_owner_handle h2={};assert(i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h2)==I9100_SENSOR_OWNER_BUSY&&!h2.owned);
 int ordinary=i9100_sensor_platform_owner_close(&h);
 assert(ordinary!=0&&h.owned&&release_count==0);
 int rc=i9100_sensor_platform_owner_recover_and_close(&h);
 assert(rc!=0&&h.owned&&release_count==0);
 assert(!i9100_sensor_platform_owner_status(&h,&st)&&st.worker_owned&&st.evidence_pinned&&st.parent_borrowed);
 sp_sensor_arm_stop_stall(0,0);sp_sensor_set_stalled(0,0);
 int final_rc=i9100_sensor_platform_owner_recover_and_close(&h);
 if(final_rc||h.owned){
  struct i9100_sensor_platform_owner_status ds={};int src=i9100_sensor_platform_owner_status(&h,&ds);
  fprintf(stderr,"worker-final rc=%d owned=%u status=%d worker_error=%d bus=%x wh=%x dh=%x close=%u cleanup=%d\n",final_rc,h.owned,src,ds.worker_error,ds.bus_owned,ds.worker_holds,ds.device_holds,ds.close_stage,ds.cleanup_error);
 }
 assert(!final_rc&&!h.owned);
 assert(pin_count==1&&check_count==1&&release_count==1);
 assert(ap_parent_children()==children0&&m_contexts.load()==contexts0);
 assert(!ap_parent_i2c_live(0)&&ap_parent_root()==1&&ap_parent_root_hold()==1);
 pass("worker-partial-recover");
}
static void s_hid_partial_recover()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 unsigned contexts0=m_contexts.load(),children0=ap_parent_children();
 make_evidence(1);sp_sensor_arm_stop_stall(0,1);fail_allocation=m_allocations.load()+2U;
 int e=i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h);
 if(e!=I9100_SH_FAULT||!h.owned)fprintf(stderr,"hid-partial e=%d owned=%u\n",e,h.owned);
 assert(e==I9100_SH_FAULT&&h.owned);
 struct i9100_sensor_platform_owner_status st={};assert(!i9100_sensor_platform_owner_status(&h,&st));
 assert(st.phase==I9100_SENSOR_OWNER_PHASE_FAILED&&st.worker_owned&&st.hid_owned&&!st.service_owned);
 assert(st.evidence_pinned&&st.parent_borrowed&&st.platform_retained&&st.worker_fault&&st.hid_fault);
 int ordinary=i9100_sensor_platform_owner_close(&h);
 assert(ordinary!=0&&h.owned&&release_count==0);
 int rc=i9100_sensor_platform_owner_recover_and_close(&h);
 assert(rc!=0&&h.owned&&release_count==0);
 assert(!i9100_sensor_platform_owner_status(&h,&st)&&st.worker_owned&&st.hid_owned&&st.evidence_pinned&&st.parent_borrowed);
 sp_sensor_arm_stop_stall(0,0);sp_sensor_set_stalled(0,0);
 assert(!i9100_sensor_platform_owner_recover_and_close(&h)&&!h.owned);
 assert(pin_count==1&&check_count==1&&release_count==1);
 assert(ap_parent_children()==children0&&m_contexts.load()==contexts0);
 assert(!ap_parent_i2c_live(0)&&ap_parent_root()==1&&ap_parent_root_hold()==1);
 pass("hid-partial-recover");
}
static void s_collector_start_fault_cleanup()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 unsigned contexts0=m_contexts.load(),children0=ap_parent_children();
 make_evidence(1);fail_timer_set=1;
 int e=i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h);
 assert(e!=0&&!h.owned);
 assert(pin_count==1&&check_count==1&&release_count==1);
 assert(ap_parent_children()==children0&&m_contexts.load()==contexts0);
 assert(!ap_parent_i2c_live(0)&&ap_parent_root()==1&&ap_parent_root_hold()==1);
 pass("collector-start-fault-cleanup");
}
static void s_endpoint_stop_failure_debt()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 unsigned contexts0=m_contexts.load(),children0=ap_parent_children();
 assert(!open_owner(&platform,&h,1));
 fail_remove_source=1;
 int e=i9100_sensor_platform_owner_close(&h);assert(e!=0&&h.owned);
 struct i9100_sensor_platform_owner_status st={};assert(!i9100_sensor_platform_owner_status(&h,&st));
 assert(st.phase==I9100_SENSOR_OWNER_PHASE_FAILED&&st.close_stage==1&&st.service_owned);
 assert(!i9100_sensor_platform_owner_close(&h)&&!h.owned);
 assert(pin_count==1&&check_count==1&&release_count==1);
 assert(ap_parent_children()==children0&&m_contexts.load()==contexts0);
 pass("endpoint-stop-failure-debt");
}
static void s_copy_stale_reject()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,1));auto copy=h;
 struct i9100_sensor_platform_owner_status tmp={};
 assert(i9100_sensor_platform_owner_status(&copy,&tmp)==I9100_SENSOR_OWNER_OWNER);
 assert(i9100_sensor_platform_owner_close(&copy)==I9100_SENSOR_OWNER_OWNER&&h.owned);
 copy=h;copy.generation++;assert(i9100_sensor_platform_owner_close(&copy)==I9100_SENSOR_OWNER_OWNER);
 assert(!i9100_sensor_platform_owner_close(&h)&&!h.owned);
 pass("copy-stale-reject");
}
static void s_release_failure_debt()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,1));provider_release_fail=1;
 int e=i9100_sensor_platform_owner_close(&h);assert(e==-77&&h.owned);
 struct i9100_sensor_platform_owner_status st={};assert(!i9100_sensor_platform_owner_status(&h,&st));
 assert(st.phase==I9100_SENSOR_OWNER_PHASE_FAILED&&st.close_stage==5&&st.evidence_pinned&&!st.worker_owned&&!st.hid_owned&&!st.service_owned);
 assert(!i9100_sensor_platform_owner_close(&h)&&!h.owned&&release_count==2);
 pass("release-failure-debt");
}
static void s_client_busy_close_retry()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,1));void *client=(void *)0x1234;
 assert(!sp_claim_service(0,client));
 int e=i9100_sensor_platform_owner_close(&h);assert(e==I9100_SH_BUSY&&h.owned);
 struct i9100_sensor_platform_owner_status st={};assert(!i9100_sensor_platform_owner_status(&h,&st));
 assert(st.service_owned&&st.close_stage==1);
 assert(!sp_unclaim_service(0,client));assert(!i9100_sensor_platform_owner_close(&h)&&!h.owned);
 pass("client-busy-close-retry");
}
static void s_threads()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,1));
 std::atomic<int> close1{99},close2{99};
 std::thread b([&]{close1=i9100_sensor_platform_owner_close(&h);});
 std::thread c([&]{close2=i9100_sensor_platform_owner_close(&h);});
 b.join();c.join();
 int winners=(close1==0)+(close2==0);assert(winners<=1);
 if(h.owned)assert(!i9100_sensor_platform_owner_close(&h));
 assert(!h.owned);
 pass("threads");
}
static void s_callback_reentrant()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,1));
 hook_handle=&h;hook_mode=3;hook_status_rc=hook_close_rc=-999;
 int e=i9100_sensor_platform_owner_close(&h);
 assert(e==0&&!h.owned);
 assert(hook_status_rc==0);assert(hook_close_rc==I9100_SENSOR_OWNER_BUSY);
 hook_handle=nullptr;hook_mode=0;
 pass("callback-reentrant");
}
static void s_threads_open_status_close()
{
 clear_memory();bootstrap_on();IOService platform;make_evidence(1);
 i9100_sensor_platform_owner_handle h1={},h2={};std::atomic<int> eo1{99},eo2{99};
 std::thread t1([&]{eo1=i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h1);});
 std::thread t2([&]{eo2=i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h2);});
 t1.join();t2.join();
 int winners=(eo1==0)+(eo2==0);assert(winners==1);
 i9100_sensor_platform_owner_handle *h=eo1==0?&h1:&h2;
 std::atomic<int> cs{99},ss{99};
 std::thread tc([&]{cs=i9100_sensor_platform_owner_close(h);});
 std::thread ts([&]{struct i9100_sensor_platform_owner_status st={};ss=i9100_sensor_platform_owner_status(h,&st);});
 tc.join();ts.join();
 assert(cs==0||cs==I9100_SENSOR_OWNER_BUSY);
 assert(ss==0||ss==I9100_SENSOR_OWNER_BUSY||ss==I9100_SENSOR_OWNER_OWNER);
 if(h->owned)assert(!i9100_sensor_platform_owner_close(h));
 assert(!h->owned);
 pass("threads-open-status-close");
}
static void s_wrong_identity_cleanup()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};make_evidence(1);
 sp_sensor_put(0,0x19,0x0f,0x32);
 int e=i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h);
 if(e!=I9100_SENSOR_ID||h.owned)fprintf(stderr,"wrong-id e=%d owned=%u pin=%u release=%u",e,h.owned,pin_count,release_count);
 assert(e==I9100_SENSOR_ID&&!h.owned);
 assert(pin_count==1&&check_count==1&&release_count==1);
 assert(ap_parent_root()==1&&ap_parent_root_hold()==1);
 pass("wrong-identity-cleanup");
}
static void s_same_address_generation()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,1));auto stale=h;assert(!i9100_sensor_platform_owner_close(&h)&&!h.owned);
 i9100_sensor_platform_owner_handle replacement={};assert(!open_owner(&platform,&replacement,1));
 assert(stale.owner==replacement.owner&&stale.generation!=replacement.generation);
 assert(i9100_sensor_platform_owner_close(&stale)==I9100_SENSOR_OWNER_OWNER&&replacement.owned);
 assert(!i9100_sensor_platform_owner_close(&replacement)&&!replacement.owned);
 pass("same-address-generation");
}
static void s_generation_limit()
{
 clear_memory();bootstrap_on();IOService platform;i9100_sensor_platform_owner_handle h={};make_evidence(1);
 i9100_sensor_owner_model_force_generation_exhausted();
 int e=i9100_sensor_platform_owner_open(1,&platform,&owner_evidence,&h);
 assert(e==I9100_SENSOR_OWNER_IO&&!h.owned&&pin_count==0&&release_count==0);
 pass("generation-limit");
}
int main(int argc,char **argv)
{
 alarm(30);assert(argc==2);const char *s=argv[1];
 if(!strcmp(s,"disabled-missing-invalid"))s_disabled_missing_invalid();
 else if(!strcmp(s,"missing-parent"))s_missing_parent();
 else if(!strcmp(s,"live-allmask-samples-close"))s_live_allmask_samples_close();
 else if(!strcmp(s,"pin-window-valid"))s_pin_window_valid();
 else if(!strcmp(s,"pin-invalid-release-debt"))s_pin_invalid_release_debt();
 else if(!strcmp(s,"worker-partial-recover"))s_worker_partial_recover();
 else if(!strcmp(s,"hid-partial-recover"))s_hid_partial_recover();
 else if(!strcmp(s,"collector-start-fault-cleanup"))s_collector_start_fault_cleanup();
 else if(!strcmp(s,"endpoint-stop-failure-debt"))s_endpoint_stop_failure_debt();
 else if(!strcmp(s,"copy-stale-reject"))s_copy_stale_reject();
 else if(!strcmp(s,"release-failure-debt"))s_release_failure_debt();
 else if(!strcmp(s,"client-busy-close-retry"))s_client_busy_close_retry();
 else if(!strcmp(s,"threads"))s_threads();
 else if(!strcmp(s,"callback-reentrant"))s_callback_reentrant();
 else if(!strcmp(s,"threads-open-status-close"))s_threads_open_status_close();
 else if(!strcmp(s,"wrong-identity-cleanup"))s_wrong_identity_cleanup();
 else if(!strcmp(s,"same-address-generation"))s_same_address_generation();
 else if(!strcmp(s,"generation-limit"))s_generation_limit();
 else return 2;
 return 0;
}
