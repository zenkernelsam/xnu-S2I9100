/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only composition of the real audio owner/board/PCM factories with the
 * real staged single-authority native parent.  The parent implementation is
 * compiled in the separate generated parent-model TU from the R124-canonical
 * staged bytes; this file supplies only the declared IOKit/MMIO/workloop
 * facade and test scenarios.  No second parent is constructed, no opaque
 * parent layout is copied here, and no provider/physical output qualification
 * is claimed. */
#include "i9100_audio_platform_owner.h"
#include "i9100_dma_native.h"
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

static volatile unsigned hook_mode,hook_entered,hook_release,hook_target=1;
extern "C" void i9100_audio_owner_model_hook(int point)
{
 if((unsigned)point!=hook_mode)return;
 unsigned old=__sync_fetch_and_add(&hook_entered,1U);
 if(old>=hook_target)return;
 while(!__sync_fetch_and_add(&hook_release,0))usleep(1000);
}

/* ---- host machine/model state ---- */
static std::atomic<unsigned> m_allocations{0},m_contexts{0},m_locks{0},m_simple_locks{0},m_descriptors{0},m_maps{0},m_barriers{0};
static std::atomic<unsigned> m_event_allocations{0},m_event_objects{0};
static std::atomic<uint64_t> model_ns{0};
static thread_local bool irq_enabled=true,in_irq=false;
static thread_local char thread_tag;
static unsigned fail_allocation;
static unsigned pause_parent_free;
static int retire_borrow_rc;
static unsigned retire_borrow_children;
static bool force_i2c_error;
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

/* ---- codec model behind the I2C6 controller.  This is a hardware/fixture
 * boundary: the production MC1N2 code still uses the real owned I2C6 lease
 * and the real Samsung controller byte protocol. ---- */
static uint8_t codec_regs[5][256],codec_addr[5];
static uint64_t vref_started;
static unsigned codec_reset_count;
static unsigned codec_bank(unsigned port){switch(port){case 1:return 1;case 12:return 2;case 14:return 3;case 16:return 4;default:return 0;}}
static void codec_reset_state()
{
 memset(codec_regs,0,sizeof(codec_regs));memset(codec_addr,0,sizeof(codec_addr));vref_started=0;
 codec_regs[0][8]=0x79;codec_regs[1][12]=0x5e;codec_regs[4][137]=0x4c;codec_regs[4][135]=0x20;codec_regs[3][78]=2;codec_regs[2][3]=0x3f;
}
static void codec_write(unsigned reg,uint8_t value)
{
 if(reg==0U&&value==1U){uint8_t id=codec_regs[0][8];memset(codec_regs,0,sizeof(codec_regs));codec_regs[0][8]=id;
  codec_regs[1][0]=0x10;codec_regs[1][1]=id==0x78U?7U:6U;codec_regs[1][3]=0x1f;codec_regs[3][15]=1;
  codec_regs[1][14]=id==0x78U?1U:0U;codec_regs[2][2]=15;codec_regs[2][3]=codec_regs[2][4]=0xff;codec_regs[3][78]=2;
  codec_regs[2][5]=id==0x78U?0x0fU:0x1fU;codec_reset_count++;}
 unsigned index=codec_bank(reg);
 if(index)codec_addr[index]=value;
 else if((index=codec_bank(reg-1U))){unsigned address=codec_addr[index];
  if(index==2U&&address==2U&&(codec_regs[2][2]&1U)&&!(value&1U))vref_started=model_ns.load();
  codec_regs[index][address]=value;
 }else codec_regs[0][reg]=value;
}
static uint8_t codec_read(unsigned reg)
{
 unsigned index=codec_bank(reg-1U);if(!index)return codec_regs[0][reg];
 if(index==2U&&codec_addr[index]==47U){uint8_t ready=0;
  if(!(codec_regs[2][2]&8U))ready|=0x80U;
  if(!(codec_regs[2][2]&1U)&&model_ns.load()>=vref_started+15000000ULL)ready|=0x40U;
  unsigned da=codec_regs[0][8]==0x78U?8U:0x18U;
  if((codec_regs[2][3]&0x3fU)==0x3fU&&(codec_regs[2][5]&da)==da)ready|=2U;
  return ready;}
 return codec_regs[index][codec_addr[index]];
}

/* Samsung I2C controller fixture.  It deliberately models only the byte-level
 * MC1N2 traffic needed by the real controller driver; control path, owned
 * lease, GPIO and clock are real production/native code. */
struct i2c_model {
 uint32_t shadow[5];bool active,rx,internal;unsigned con_writes,tx_count,cur_reg,read_reg,message_starts;
};
static i2c_model i2c1_state,i2c6_state,i2c7_state;
static void i2c_copy_shadow(i2c_model *s,uint32_t *r)
{for(unsigned n=0;n<5;n++)s->shadow[n]=r[n];}
static void i2c_set_pending(i2c_model *s,uint32_t *r)
{
 s->internal=true;r[0]|=0x10U;
 if(force_i2c_error)r[1]|=1U;else r[1]&=~1U;
 i2c_copy_shadow(s,r);s->internal=false;
}
static void i2c_sync_one(i2c_model *s,uint32_t *r)
{
 if(s->internal){i2c_copy_shadow(s,r);return;}
 /* STAT writes first: START captures the address byte already in DS; STOP
  * ends the byte sequence. */
 if(r[1]!=s->shadow[1]){
  uint32_t v=r[1];
  if(v&0x20U){
   s->active=true;s->rx=(v&0xc0U)==0x80U;s->con_writes=0;s->tx_count=0;s->message_starts++;
   if(s->rx)s->read_reg=s->cur_reg;
   i2c_set_pending(s,r);
  }else if(s->active&&!(v&0x20U)){
   s->active=false;s->rx=false;s->con_writes=0;s->tx_count=0;
  }
 }
 /* TX data bytes are register/value pairs after the address byte.  A lone
  * final register byte is the index for a following repeated-start read. */
 if(s->active&&!s->rx&&r[3]!=s->shadow[3]){
  uint8_t byte=(uint8_t)r[3];
  if((s->tx_count&1U)==0)s->cur_reg=byte>>1;
  else codec_write(s->cur_reg,byte);
  s->tx_count++;i2c_set_pending(s,r);
 }
 /* The real driver emits one control write immediately after a repeated
  * START before the first data-control write.  RX traffic in this fixture is
  * always such a repeated-start codec read, so the second control write is
  * the first byte request. */
 if(s->active&&r[0]!=s->shadow[0]){
  s->con_writes++;
  if(s->rx&&s->con_writes>=2U){
   uint8_t data=codec_read(s->read_reg);
   s->internal=true;r[3]=data;i2c_copy_shadow(s,r);s->internal=false;
  }
  i2c_set_pending(s,r);
 }
 i2c_copy_shadow(s,r);
}
static void power_and_hw_sync()
{
 /* Exynos4210 audio power sequencer: request at 3cc0, status at 3cc4 after
  * a bounded model delay.  No physical power claim is made. */
 static uint32_t previous_power;static uint64_t ready_at;
 uint32_t req=pmu_mem[0x3cc0/4];
 if(req!=previous_power){previous_power=req;ready_at=model_ns.load()+10000ULL;}
 if(model_ns.load()>=ready_at)pmu_mem[0x3cc4/4]=(pmu_mem[0x3cc4/4]&~7U)|(req&7U);
 /* PDMA memory-backed facade: W1C acknowledge and observed KILL completion. */
 if(pdma_mem[0x2c/4]){pdma_mem[0x24/4]&=~pdma_mem[0x2c/4];pdma_mem[0x2c/4]=0;}
 static uint32_t previous_debug;
 if(pdma_mem[0xd08/4]!=previous_debug){previous_debug=pdma_mem[0xd08/4];
  if(((previous_debug>>16)&255U)==1U)pdma_mem[0x100/4]=0;}
 i2c_sync_one(&i2c1_state,i2c1_mem);i2c_sync_one(&i2c6_state,i2c6_mem);i2c_sync_one(&i2c7_state,i2c7_mem);
}


static bool allocation_fails();
/* Host DMA allocation facade: contiguous model buffers, never an engine start. */
struct i9100_dma_native {i9100_dma_buffer buffer;unsigned index,locked;void *engine;int (*idle)(void *);};
static uint8_t dma_mem[4][16384] __attribute__((aligned(4096)));
static unsigned dma_inuse;
static int dma_lock(void *c){i9100_dma_native *n=(i9100_dma_native *)c;if(n->locked)return -1;n->locked=1;return 0;}
static void dma_unlock(void *c){i9100_dma_native *n=(i9100_dma_native *)c;assert(n->locked);n->locked=0;}
static int dma_idle(void *c){i9100_dma_native *n=(i9100_dma_native *)c;return n->idle(n->engine);}
static int dma_sync(void *c,uintptr_t cpu,uint32_t pa,uint32_t bytes,unsigned action)
{i9100_dma_native *n=(i9100_dma_native *)c;assert(n->locked&&cpu==n->buffer.cpu&&pa==n->buffer.physical&&bytes==n->buffer.bytes&&action>=1&&action<=4);return 0;}
static void dma_release_cb(void *c,uintptr_t,uint32_t,uint32_t){(void)c;}
extern "C" int i9100_dma_native_allocate(int enabled,uint32_t bytes,void *engine,int (*idle)(void *),i9100_dma_native **out)
{
 if(enabled!=1||bytes<4096||bytes>16384||!out||*out)return I9100_DMA_ARGUMENT;
 unsigned index=4;for(unsigned n=0;n<4;n++)if(!((dma_inuse>>n)&1U)){index=n;break;}
 if(index==4||allocation_fails())return I9100_DMA_IO;
 i9100_dma_native *a=new i9100_dma_native{};a->index=index;a->engine=engine;a->idle=idle;dma_inuse|=1U<<index;
 i9100_dma_io io={a,dma_lock,dma_unlock,dma_sync,dma_idle,dma_release_cb};
 int e=i9100_dma_bind(&a->buffer,&io,(uintptr_t)dma_mem[index],0x41000000U+index*0x10000U,bytes);
 if(e){dma_inuse&=~(1U<<index);delete a;return e;}*out=a;return 0;
}
extern "C" int i9100_dma_native_allocate_aligned(int enabled,uint32_t bytes,uint32_t alignment,void *engine,int (*idle)(void *),i9100_dma_native **out)
{if(alignment&&alignment>16384)return I9100_DMA_ARGUMENT;return i9100_dma_native_allocate(enabled,bytes,engine,idle,out);}
extern "C" i9100_dma_buffer *i9100_dma_native_buffer(i9100_dma_native *a){return a?&a->buffer:0;}
extern "C" int i9100_dma_native_destroy(i9100_dma_native **owner)
{if(!owner||!*owner)return I9100_DMA_ARGUMENT;int e=i9100_dma_release(&(*owner)->buffer);if(e)return e;dma_inuse&=~(1U<<(*owner)->index);delete *owner;*owner=0;return 0;}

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
IOWorkLoop *IOWorkLoop::workLoop(){return new IOWorkLoop;}
IOReturn IOWorkLoop::addEventSource(IOEventSource *s)
{if(count>=4)return -99;s->retain();s->setWorkLoop(this);sources[count++]=s;return 0;}
IOReturn IOWorkLoop::removeEventSource(IOEventSource *s)
{unsigned n=0;while(n<count&&sources[n]!=s)n++;if(n==count)return -1;s->setWorkLoop(nullptr);s->release();
 for(unsigned k=n;k+1<count;k++)sources[k]=sources[k+1];sources[--count]=nullptr;return 0;}
IOReturn IOWorkLoop::runAction(Action action,OSObject *owner,void *a,void *b,void *c,void *d)
{bool old=gate;gate=true;IOReturn rc=action(owner,a,b,c,d);gate=old;return rc;}
void IOEventSource::signalWorkAvailable(){if(workLoop)workLoop->pending=true;}
void IOWorkLoop::pump()
{assert(!gate&&ml_get_interrupts_enabled());thread=gate=true;pending=false;for(unsigned n=0;n<count;n++)sources[n]->checkForWork();thread=gate=false;}
void IOWorkLoop::tick()
{assert(!gate&&ml_get_interrupts_enabled());thread=gate=true;for(unsigned n=0;n<count;n++)if(auto *t=dynamic_cast<IOTimerEventSource *>(sources[n]))t->fire();thread=gate=false;}
void IOWorkLoop::free(){assert(!count&&!gate);}
IOReturn IOTimerEventSource::setTimeoutUS(UInt32 us){assert(us>=50&&us<=2000);queued=true;return 0;}

/* ---- fixture reset ---- */
static void clear_memory()
{
 memset(gpio0_mem,0,sizeof(gpio0_mem));memset(gpio1_mem,0,sizeof(gpio1_mem));memset(gpz_mem,0,sizeof(gpz_mem));
 memset(cmu_mem,0,sizeof(cmu_mem));memset(gic_mem,0,sizeof(gic_mem));memset(i2c1_mem,0,sizeof(i2c1_mem));
 memset(i2c6_mem,0,sizeof(i2c6_mem));memset(i2c7_mem,0,sizeof(i2c7_mem));memset(uart0_mem,0,sizeof(uart0_mem));
 memset(sdio3_mem,0,sizeof(sdio3_mem));memset(pmu_mem,0,sizeof(pmu_mem));memset(chip_mem,0,sizeof(chip_mem));
 memset(audss_mem,0,sizeof(audss_mem));memset(i2s_mem,0,sizeof(i2s_mem));memset(pdma_mem,0,sizeof(pdma_mem));
 i2c1_state=i2c6_state=i2c7_state=i2c_model{};
 chip_mem[0]=0x43210010U;pmu_mem[0xa00/4]=0x12340001U;cmu_mem[0xc940/4]=1U<<8; /* foreign external-SD clock survives */
 const uint32_t id[2]={0x41330,0xb105f00d};
 for(unsigned which=0;which<2;which++)for(unsigned n=0;n<4;n++)pdma_mem[((which?0xff0:0xfe0)+4*n)/4]=(id[which]>>(8*n))&255U;
 pdma_mem[0xe00/4]=1U|(7U<<4)|(31U<<12)|(31U<<17);
 codec_reset_state();model_ns=0;force_i2c_error=false;fail_allocation=0;
 irq_enabled=true;in_irq=false;
}
static void boot_args(unsigned present,unsigned parent,unsigned shared,unsigned single)
{boot_present=present;boot_parent=parent;boot_shared=shared;boot_single=single;}

/* ---- trusted evidence provider fixture ---- */
static i9100_audio_board_profile owner_profile;
static i9100_audio_user_config owner_config;
static i9100_audio_platform_evidence owner_evidence;
static unsigned pin_count,check_count,release_count,provider_revoked;
static void *pin_cookie,*check_cookie,*release_cookie;
static int provider_pin(void *cookie){pin_count++;pin_cookie=cookie;return provider_revoked?I9100_AUDIO_OWNER_PROVIDER:0;}
static int provider_check(void *cookie,const i9100_audio_board_profile *bp,const i9100_audio_user_config *uc)
{check_count++;check_cookie=cookie;assert(bp&&uc&&bp!=&owner_profile&&uc!=&owner_config);return provider_revoked?I9100_AUDIO_OWNER_PROVIDER:0;}
static int provider_release(void *cookie){release_count++;release_cookie=cookie;return 0;}
static i9100_audio_board_profile make_profile()
{
 i9100_audio_board_profile p;memset(&p,0,sizeof(p));p.verified_rates.xtal=24000000U;
 p.audss_config.main_source=p.audss_config.i2s_source=0;p.audss_config.rp_div=p.audss_config.bus_div=p.audss_config.i2s_div=1;
 p.use_config=1;p.verified_i2c6_pclk_hz=100000000;p.sample_rate=48000;p.period_frames=64;p.exclusive_u1_rails_clocks_verified=1;return p;
}
static void make_evidence(unsigned use_irq)
{
 owner_profile=make_profile();memset(&owner_config,0,sizeof(owner_config));
 owner_config.sample_rate=48000;owner_config.period_frames=64;owner_config.measured_bclk=1536000;
 owner_config.poll_us=250;owner_config.approved_low_output=0;owner_config.use_irq=use_irq;owner_config.verified_dispatch_hook=use_irq?1:0;
 memset(&owner_evidence,0,sizeof(owner_evidence));owner_evidence.abi=I9100_AUDIO_PLATFORM_OWNER_ABI;owner_evidence.size=sizeof(owner_evidence);
 owner_evidence.ready=1;owner_evidence.board_profile=&owner_profile;owner_evidence.user_config=&owner_config;owner_evidence.cookie=(void *)1;
 owner_evidence.pin=provider_pin;owner_evidence.check=provider_check;owner_evidence.release=provider_release;
 pin_count=check_count=release_count=provider_revoked=0;pin_cookie=check_cookie=release_cookie=nullptr;
}
static void pass(const char *name){printf("PASS audio-owner-parent %s\n",name);fflush(stdout);}
static void bootstrap_on(){boot_args(1,1,1,1);assert(!i9100_peripheral_parent_bootstrap(0));assert(ap_parent_owner());assert(ap_parent_root()==1&&ap_parent_root_hold()==1);assert(ap_parent_children()==1);}
static int open_owner(IOService *platform,i9100_audio_platform_owner_handle *h,unsigned use_irq=1)
{make_evidence(use_irq);int e=i9100_audio_platform_owner_open(1,platform,&owner_evidence,h);if(e)fprintf(stderr,"owner-open-rc=%d\n",e);return e;}
static void close_owner_clean(i9100_audio_platform_owner_handle *h)
{assert(!i9100_audio_platform_owner_close(h)&&!h->owned);assert(ap_parent_children()==1);assert(pin_cookie==(void *)1&&check_cookie==(void *)1&&release_cookie==(void *)1);}
/* user-client helpers: real IOS6I9100AudioPCM externalMethod boundary */
static struct {i9100_audio_user_request q;int16_t samples[1024];} user_packet;
static uint32_t user_session,user_sequence;
static IOReturn user_method(IOUserClient *client,i9100_audio_user_reply *reply,uint32_t bytes=32)
{
 IOExternalMethodArguments a={};a.structureInput=&user_packet;a.structureInputSize=bytes;
 a.structureOutput=reply;a.structureOutputSize=sizeof(*reply);
 return client->externalMethod(0,&a,nullptr,nullptr,nullptr);
}
static i9100_audio_user_reply user_command(IOUserClient *client,uint32_t op,uint32_t a=0,uint32_t b=0,uint32_t frames=0)
{
 user_packet.q={1,op,op?user_session:0,op?user_sequence++:0,frames,a,b,0};i9100_audio_user_reply reply={};
 assert(user_method(client,&reply,32+frames*4U)==0);if(!op){user_session=reply.session;user_sequence=1;}return reply;
}
static void release_client(IOUserClient *client,IOService *service)
{client->stop(service);client->detach(service);client->release();}

static void s_bootstrap_missing()
{
 clear_memory();boot_args(0,0,0,0);make_evidence(1);
 unsigned a=m_allocations.load(),maps=m_maps.load();
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_DISABLED);
 assert(m_allocations.load()==a&&m_maps.load()==maps&&!ap_parent_owner()&&!ap_parent_children());
 IOService platform;i9100_audio_platform_owner_handle h={};
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)!=0&&!h.owned);
 pass("bootstrap-missing");
}
static void s_bootstrap_zero()
{
 clear_memory();boot_args(1,0,1,1);make_evidence(1);
 unsigned a=m_allocations.load(),maps=m_maps.load();
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_DISABLED);
 assert(m_allocations.load()==a&&m_maps.load()==maps&&!ap_parent_owner()&&!ap_parent_children());
 IOService platform;i9100_audio_platform_owner_handle h={};
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)!=0&&!h.owned);
 pass("bootstrap-zero");
}
static void s_live_close()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,1)&&h.owned);
 assert(ap_parent_children()==3); /* permanent root + owner borrow + board hold */
 assert(ap_parent_irqs()&&ap_parent_i2c_live(1)&&ap_parent_i2c_owner_kind(1)==I9100_NATIVE_I2C6&&ap_parent_i2c_bus_enabled(1));
 struct i9100_audio_platform_owner_status st;assert(!i9100_audio_platform_owner_status(&h,&st));
 assert(st.phase==I9100_AUDIO_OWNER_PHASE_LIVE&&st.parent_borrowed&&st.board_owned&&st.user_device_owned&&!st.approved_low_output);
 close_owner_clean(&h);
 assert(!ap_parent_gpio_owner(I9100_GPZ,0)&&!ap_parent_gpio_owner(I9100_GPZ,6));
 pass("live-close");
}
static void s_transport_gpz()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,1));
 assert(ap_parent_i2c_live(1)&&ap_parent_i2c_owner_kind(1)==I9100_NATIVE_I2C6);
 assert(ap_parent_clock_refs(I9100_GATE_I2C6)==1);
 for(unsigned n=0;n<7;n++)assert(ap_parent_gpio_owner(I9100_GPZ,n)!=0);
 assert((gpz_mem[0]&0x0fffffffU)==0); /* all seven GPZ pins driven input before codec cold init */
 close_owner_clean(&h);
 pass("transport-gpz");
}
static void s_second_owner_parent_reject()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_platform_owner_handle h={},second={};
 assert(!open_owner(&platform,&h,1));
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&second)==I9100_AUDIO_OWNER_BUSY&&!second.owned);
 i9100_peripheral_native *other=nullptr;unsigned a=m_allocations.load();
 assert(i9100_peripheral_native_create(1,&other)==I9100_GPIO_BUSY&&!other);
 assert(m_allocations.load()==a); /* no second parent construction */
 close_owner_clean(&h);
 pass("second-owner-parent-reject");
}
static void s_close_failure_retry()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_platform_owner_handle h={},second={};
 assert(!open_owner(&platform,&h,1));assert(ap_parent_children()==3);
 force_i2c_error=true;
 assert(i9100_audio_platform_owner_close(&h)!=0&&h.owned);
 struct i9100_audio_platform_owner_status st;assert(!i9100_audio_platform_owner_status(&h,&st));
 assert(st.phase==I9100_AUDIO_OWNER_PHASE_FAILED&&st.parent_borrowed&&st.board_owned);
 assert(ap_parent_children()==3&&ap_parent_i2c_live(1)); /* failed cleanup retains owner borrow + board hold + owned I2C6 lease */
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&second)==I9100_AUDIO_OWNER_BUSY&&!second.owned);
 force_i2c_error=false;
 close_owner_clean(&h);
 pass("close-failure-retry");
}
static void s_revocation_cleanup()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,1));provider_revoked=1;
 close_owner_clean(&h);assert(release_count==1);
 pass("revocation-cleanup");
}
static void s_user_close_failure_retry()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_platform_owner_handle h={},second={};
 assert(!open_owner(&platform,&h,1));
 IOService *service=i9100_audio_platform_owner_service_retain(&h);assert(service);
 IOUserClient *client=nullptr;assert(!service->newUserClient((task_t)1,nullptr,0,nullptr,&client)&&client);
 auto info=user_command(client,I9100_AU_INFO);assert(!info.error);
 auto prep=user_command(client,I9100_AU_PREPARE,48000,64);assert(!prep.error&&(prep.flags&I9100_AU_READY));
 assert(ap_parent_children()==3);
 force_i2c_error=true;
 assert(client->clientClose()==kIOReturnIOError);
 release_client(client,service);
 assert(i9100_audio_platform_owner_close(&h)!=0&&h.owned);
 struct i9100_audio_platform_owner_status st;assert(!i9100_audio_platform_owner_status(&h,&st));
 assert(st.phase==I9100_AUDIO_OWNER_PHASE_FAILED&&st.close_stage==1&&st.user_device_owned&&st.board_owned&&st.parent_borrowed);
 assert(ap_parent_children()==3&&ap_parent_i2c_live(1));
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&second)==I9100_AUDIO_OWNER_BUSY&&!second.owned);
 force_i2c_error=false;
 close_owner_clean(&h);service->release();
 pass("user-close-failure-retry");
}
static void s_root_destroy_busy()
{
 clear_memory();bootstrap_on();
 i9100_peripheral_native *root=(i9100_peripheral_native *)ap_parent_owner();
 assert(i9100_peripheral_native_destroy(&root)==I9100_GPIO_BUSY);
 assert(root==(i9100_peripheral_native *)ap_parent_owner()&&ap_parent_children()==1);
 pass("root-destroy-busy");
}
static void s_constructor_failure()
{
 clear_memory();boot_args(1,1,1,1);fail_allocation=1;
 int e=i9100_peripheral_parent_bootstrap(0);
 assert(e!=0&&!ap_parent_owner()&&!ap_parent_children());
 unsigned after_fail=m_allocations.load();int replay=i9100_peripheral_parent_bootstrap(0);
 assert(replay==e&&m_allocations.load()==after_fail&&!ap_parent_owner());
 i9100_native_parent_hold borrow={};assert(i9100_peripheral_parent_borrow(&borrow)!=0&&!borrow.owned);
 IOService platform;make_evidence(1);i9100_audio_platform_owner_handle h={};
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)!=0&&!h.owned);
 pass("constructor-failure");
}
static void s_retiring_borrow_reject()
{
 clear_memory();boot_args(1,0,1,1); /* parent bootstrap OFF, but the real shared+single gate is ON */
 i9100_peripheral_native *p=0;
 assert(!i9100_peripheral_native_create(1,&p)&&p);
 assert((uintptr_t)p==ap_parent_owner()&&!ap_parent_root()&&!ap_parent_children());
 pause_parent_free=1;retire_borrow_rc=99;retire_borrow_children=999;
 assert(!i9100_peripheral_native_destroy(&p)&&!p);
 assert(retire_borrow_rc==I9100_GPIO_BUSY); /* the probe ran inside real RETIRING dispose */
 assert(!retire_borrow_children); /* no borrow debt was created while retiring */
 assert(!ap_parent_owner()&&!ap_parent_children());
 pass("retiring-borrow-reject");
}
struct close_race_ctx{i9100_audio_platform_owner_handle *h;int rc;};
static i9100_audio_platform_owner_handle *race_handle;
static int race_status_rc;
static IOService *race_service;
static void status_worker(){struct i9100_audio_platform_owner_status st;race_status_rc=i9100_audio_platform_owner_status(race_handle,&st);}
static void service_worker(){race_service=i9100_audio_platform_owner_service_retain(race_handle);}
static void close_worker(close_race_ctx *c){c->rc=i9100_audio_platform_owner_close(c->h);}
static void s_threads()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_platform_owner_handle h={};
 assert(!open_owner(&platform,&h,1));race_handle=&h;race_service=nullptr;race_status_rc=99;
 std::thread a(status_worker),b(service_worker);a.join();b.join();
 assert(race_status_rc==0);assert(race_service);race_service->release();
 close_race_ctx ca{&h,99},cb{&h,99};
 hook_mode=4;hook_entered=0;hook_release=0;hook_target=2; /* both closers admitted+qualified before either CAS */
 std::thread c(close_worker,&ca);
 while(!__sync_fetch_and_add(&hook_entered,0))std::this_thread::yield();
 std::thread d(close_worker,&cb);
 while(__sync_fetch_and_add(&hook_entered,0)<2U)std::this_thread::yield();
 __sync_lock_test_and_set(&hook_release,1U);hook_mode=0;
 c.join();d.join();
 int winners=(ca.rc==0)+(cb.rc==0);assert(winners<=1);
 assert((ca.rc==I9100_AUDIO_OWNER_BUSY||ca.rc==0)&&(cb.rc==I9100_AUDIO_OWNER_BUSY||cb.rc==0));
 if(h.owned)assert(!i9100_audio_platform_owner_close(&h)); /* transient double-BUSY is safe, never a double retire */
 assert(!h.owned&&ap_parent_children()==1);
 pass("threads");
}

int main(int argc,char **argv)
{
 alarm(30);assert(argc==2);const char *s=argv[1];
 if(!strcmp(s,"bootstrap-missing"))s_bootstrap_missing();
 else if(!strcmp(s,"bootstrap-zero"))s_bootstrap_zero();
 else if(!strcmp(s,"live-close"))s_live_close();
 else if(!strcmp(s,"transport-gpz"))s_transport_gpz();
 else if(!strcmp(s,"second-owner-parent-reject"))s_second_owner_parent_reject();
 else if(!strcmp(s,"close-failure-retry"))s_close_failure_retry();
 else if(!strcmp(s,"user-close-failure-retry"))s_user_close_failure_retry();
 else if(!strcmp(s,"revocation-cleanup"))s_revocation_cleanup();
 else if(!strcmp(s,"root-destroy-busy"))s_root_destroy_busy();
 else if(!strcmp(s,"constructor-failure"))s_constructor_failure();
 else if(!strcmp(s,"retiring-borrow-reject"))s_retiring_borrow_reject();
 else if(!strcmp(s,"threads"))s_threads();
 else return 2;
 return 0;
}
