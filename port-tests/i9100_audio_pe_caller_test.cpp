/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only composition of the real audio owner/board/PCM factories with the
 * real staged single-authority native parent.  The parent implementation is
 * compiled in the separate generated parent-model TU from the R124-canonical
 * staged bytes; this file supplies only the declared IOKit/MMIO/workloop
 * facade and test scenarios.  No second parent is constructed, no opaque
 * parent layout is copied here, and no provider/physical output qualification
 * is claimed. */
#include "i9100_audio_platform_owner.h"
#include "i9100_audio_provider_bridge.h"
#include "i9100_dma_native.h"
#include "i9100_peripheral_parent.h"
#include "i9100_peripheral_parent_boot.h"
#include "i9100_model_iokit.h"
#include "IOKit/IOService.h"
#include "IOKit/IOUserClient.h"
#include "IOKit/i9100_model_events.h"
#include "AppleARMPE.h"
#include "kern/thread.h"
#include "libkern/OSAtomic.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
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


/* host-only bridge qualification controls compiled into the bridge TU only
 * when I9100_AUDIO_PROVIDER_BRIDGE_HOST_TEST=1; production has no these symbols. */
extern "C" int i9100_audio_provider_bridge_test_operation_enter(void);
extern "C" void i9100_audio_provider_bridge_test_operation_exit(void);
extern "C" unsigned i9100_audio_provider_bridge_test_operation_active(void);
extern "C" int i9100_audio_provider_bridge_test_set_next_generation(uint32_t);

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
static unsigned boot_audio_present,boot_audio_value;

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
 if(!strcmp(key,"i9100audio")){*(unsigned *)out=boot_audio_value;return boot_audio_present;}
 return 0;
}

/* ---- real AppleARMPE host facade ----
 * These definitions are test-fixture entry points only.  The platform expert
 * object itself is the unmodified staged production TU; the legacy display,
 * root-file, SD, power, HID and Mali calls are counted so their relative order
 * can be verified without pretending that those devices are implemented here. */
const char *gIODTModelKey=(const char *)"model";
const char *kIOPlatformMapperPresentKey=(const char *)"IOPlatformMapperPresent";
const IORegistryPlane *gIODTPlane=nullptr;
extern "C" void panic(const char *,...)
{
 assert(!"panic path reached in PE host fixture");
 abort();
}
static unsigned pe_log_welcome,pe_log_parent_rc_count,pe_log_audio_disabled,pe_log_audio_no_provider,pe_log_audio_rc_count;
static int pe_log_parent_rc,pe_log_audio_rc;
extern "C" void IOLog(const char *fmt,...)
{
 /* Diagnostics are intentionally not stdout: scenario stdout is reserved for
  * the exact PASS line.  Count the real PE diagnostic branches instead. */
 if(!fmt)return;
 if(strstr(fmt,"Welcome to the NeXT generation")){pe_log_welcome++;return;}
 va_list ap;va_start(ap,fmt);
 if(!strcmp(fmt,"i9100: parent bootstrap rc=%d\n")){pe_log_parent_rc_count++;pe_log_parent_rc=va_arg(ap,int);}
 else if(!strcmp(fmt,"i9100: audio bridge rc=%d\n")){pe_log_audio_rc_count++;pe_log_audio_rc=va_arg(ap,int);}
 va_end(ap);
 if(!strcmp(fmt,"i9100: audio bridge disabled\n"))pe_log_audio_disabled++;
 else if(!strcmp(fmt,"i9100: audio bridge no provider\n"))pe_log_audio_no_provider++;
}
extern "C" size_t strlcpy(char *dst,const char *src,size_t size)
{
 size_t len=strlen(src);
 if(size){size_t n=len<size-1?len:size-1;memcpy(dst,src,n);dst[n]=0;}
 return len;
}
enum {PE_LEGACY_DISPLAY=1,PE_LEGACY_ROOT=2,PE_LEGACY_SD=3,PE_LEGACY_POWER=4,PE_LEGACY_HID=5,PE_LEGACY_MALI=6};
static unsigned pe_legacy_count,pe_legacy_order[8],pe_legacy_mask;
static void pe_legacy_mark(unsigned id,IOService *platform)
{
 assert(platform&&IOService::getPlatform()==platform);
 assert(pe_legacy_count<sizeof(pe_legacy_order)/sizeof(pe_legacy_order[0]));
 pe_legacy_order[pe_legacy_count++]=id;pe_legacy_mask|=1U<<id;
}
void ios7leo_register_display(IOService *platform){pe_legacy_mark(PE_LEGACY_DISPLAY,platform);}
void ios7leo_prepare_root_file(){assert(pe_legacy_count<sizeof(pe_legacy_order)/sizeof(pe_legacy_order[0]));pe_legacy_order[pe_legacy_count++]=PE_LEGACY_ROOT;pe_legacy_mask|=1U<<PE_LEGACY_ROOT;}
void ios7i9100_register_sd(IOService *platform){pe_legacy_mark(PE_LEGACY_SD,platform);}
void ios7i9100_register_power(IOService *platform){pe_legacy_mark(PE_LEGACY_POWER,platform);}
void ios7leo_register_hid_touch(IOService *platform){pe_legacy_mark(PE_LEGACY_HID,platform);}
void ios7i9100_register_mali(IOService *platform){pe_legacy_mark(PE_LEGACY_MALI,platform);}

class PEProvider : public IOService {
 OSData model;
public:
 using IOService::getProperty;
 PEProvider():model("GT-I9100",8){}
 OSData *getProperty(const char *key) override{return key&&!strcmp(key,gIODTModelKey)?&model:nullptr;}
};
static AppleARMPE *start_real_pe(PEProvider&root)
{
 AppleARMPE *pe=new AppleARMPE;
 assert(pe->attach(&root));
 assert(pe->init(nullptr));
 assert(pe->start(&root));
 assert(IOService::getPlatform()==pe);
 assert(pe->registered&&pe_log_welcome==1);
 return pe;
}
static void release_real_pe(AppleARMPE *pe)
{
 IOService *provider=pe->getProvider();
 assert(provider&&pe->ref_count()==1);
 pe->release();
 assert(provider->ref_count()==1);
 assert(!IOService::getPlatform());
}
static void expect_legacy_order()
{
 unsigned want[6]={PE_LEGACY_DISPLAY,PE_LEGACY_ROOT,PE_LEGACY_SD,PE_LEGACY_POWER,PE_LEGACY_HID,PE_LEGACY_MALI};
 assert(pe_legacy_count==6&&!memcmp(pe_legacy_order,want,sizeof(want)));
 assert(pe_legacy_mask==(2U|4U|8U|16U|32U|64U));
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
 pe_legacy_count=0;memset(pe_legacy_order,0,sizeof(pe_legacy_order));pe_legacy_mask=0;
 pe_log_welcome=pe_log_parent_rc_count=pe_log_audio_disabled=pe_log_audio_no_provider=pe_log_audio_rc_count=0;
 pe_log_parent_rc=pe_log_audio_rc=0;
 IOService::setPlatform(nullptr);
}
static void boot_args(unsigned present,unsigned parent,unsigned shared,unsigned single)
{boot_present=present;boot_parent=parent;boot_shared=shared;boot_single=single;boot_audio_present=0;boot_audio_value=0;}
static void boot_audio(unsigned present,unsigned value)
{boot_audio_present=present;boot_audio_value=value;}

/* ---- trusted provider registration fixture ---- */
static i9100_audio_board_profile provider_profile;
static i9100_audio_user_config provider_config;
static i9100_audio_provider_descriptor provider_desc;
static unsigned provider_retain_count,pin_count,check_count,evidence_release_count,provider_release_count;
static void *provider_retain_cookie,*pin_cookie,*check_cookie,*evidence_release_cookie,*provider_release_cookie;
static unsigned provider_revoked,mutate_check_output;
static unsigned evidence_release_failures,provider_release_failures;
static uint32_t check_rate,check_approval;
static i9100_audio_provider_registration *reentrant_handle;
static IOService *reentrant_platform;
static unsigned reentrant_probe;
static int reentrant_start_rc,reentrant_close_rc,reentrant_unregister_rc,reentrant_status_rc;
static unsigned register_reentrant_probe,register_barrier_probe;
static int rr_register_rc,rr_start_rc,rr_close_rc,rr_unregister_rc,rr_status_rc,rr_nested_owned;
static std::atomic<unsigned> register_barrier_entered{0},register_barrier_release{0};

static int provider_retain_cb(void *cookie)
{
 provider_retain_count++;provider_retain_cookie=cookie;
 if(register_reentrant_probe){
  i9100_audio_provider_registration nested={};
  rr_register_rc=i9100_audio_provider_bridge_register(1,&provider_desc,&nested);
  rr_nested_owned=nested.owned;
  rr_start_rc=i9100_audio_provider_bridge_start(reentrant_handle,reentrant_platform);
  rr_close_rc=i9100_audio_provider_bridge_close(reentrant_handle);
  rr_unregister_rc=i9100_audio_provider_bridge_unregister(reentrant_handle);
  struct i9100_audio_provider_bridge_status st;
  rr_status_rc=i9100_audio_provider_bridge_status(reentrant_handle,&st);
 }
 if(register_barrier_probe){
  register_barrier_entered.fetch_add(1);
  while(!register_barrier_release.load())std::this_thread::yield();
 }
 return 0;
}
static int provider_pin_cb(void *cookie)
{
 pin_count++;pin_cookie=cookie;
 if(reentrant_probe){
  reentrant_start_rc=i9100_audio_provider_bridge_start(reentrant_handle,reentrant_platform);
  reentrant_close_rc=i9100_audio_provider_bridge_close(reentrant_handle);
  reentrant_unregister_rc=i9100_audio_provider_bridge_unregister(reentrant_handle);
  struct i9100_audio_provider_bridge_status st;
  reentrant_status_rc=i9100_audio_provider_bridge_status(reentrant_handle,&st);
 }
 return provider_revoked?I9100_AUDIO_OWNER_PROVIDER:0;
}
static int provider_check_cb(void *cookie,const i9100_audio_board_profile *bp,const i9100_audio_user_config *uc)
{
 check_count++;check_cookie=cookie;
 assert(bp&&uc&&bp!=&provider_profile&&uc!=&provider_config);
 check_rate=bp->sample_rate;check_approval=uc->approved_low_output;
 if(mutate_check_output)const_cast<i9100_audio_user_config *>(uc)->approved_low_output=1;
 return provider_revoked?I9100_AUDIO_OWNER_PROVIDER:0;
}
static int provider_evidence_release_cb(void *cookie)
{
 evidence_release_count++;evidence_release_cookie=cookie;
 if(evidence_release_failures){evidence_release_failures--;return I9100_AUDIO_OWNER_PROVIDER;}
 return 0;
}
static int provider_release_cb(void *cookie)
{
 provider_release_count++;provider_release_cookie=cookie;
 if(provider_release_failures){provider_release_failures--;return I9100_AUDIO_BRIDGE_PROVIDER;}
 return 0;
}
static i9100_audio_board_profile make_profile()
{
 i9100_audio_board_profile p;memset(&p,0,sizeof(p));p.verified_rates.xtal=24000000U;
 p.audss_config.main_source=p.audss_config.i2s_source=0;p.audss_config.rp_div=p.audss_config.bus_div=p.audss_config.i2s_div=1;
 p.use_config=1;p.verified_i2c6_pclk_hz=100000000;p.sample_rate=48000;p.period_frames=64;p.exclusive_u1_rails_clocks_verified=1;return p;
}
static void make_provider(unsigned use_irq)
{
 provider_profile=make_profile();memset(&provider_config,0,sizeof(provider_config));
 provider_config.sample_rate=48000;provider_config.period_frames=64;provider_config.measured_bclk=1536000;
 provider_config.poll_us=250;provider_config.approved_low_output=0;provider_config.use_irq=use_irq;provider_config.verified_dispatch_hook=use_irq?1:0;
 memset(&provider_desc,0,sizeof(provider_desc));provider_desc.abi=I9100_AUDIO_PROVIDER_BRIDGE_ABI;provider_desc.size=sizeof(provider_desc);
 provider_desc.type=I9100_AUDIO_PROVIDER_CONTRACT_RETAINED_PIN;provider_desc.ready=1;
 provider_desc.board_profile=&provider_profile;provider_desc.user_config=&provider_config;provider_desc.cookie=(void *)1;
 provider_desc.provider_retain=provider_retain_cb;provider_desc.evidence_pin=provider_pin_cb;
 provider_desc.evidence_check=provider_check_cb;provider_desc.evidence_release=provider_evidence_release_cb;
 provider_desc.provider_release=provider_release_cb;
 provider_retain_count=pin_count=check_count=evidence_release_count=provider_release_count=0;
 provider_retain_cookie=pin_cookie=check_cookie=evidence_release_cookie=provider_release_cookie=nullptr;
 provider_revoked=mutate_check_output=evidence_release_failures=provider_release_failures=0;
 check_rate=0;check_approval=999;reentrant_probe=0;
 register_reentrant_probe=register_barrier_probe=0;rr_register_rc=rr_start_rc=rr_close_rc=rr_unregister_rc=rr_status_rc=rr_nested_owned=0;
 register_barrier_entered.store(0);register_barrier_release.store(0);
 reentrant_start_rc=reentrant_close_rc=reentrant_unregister_rc=reentrant_status_rc=0;
}
static void pass(const char *name){printf("PASS audio-pe-caller %s\n",name);fflush(stdout);}
static void bootstrap_on(){boot_args(1,1,1,1);assert(!i9100_peripheral_parent_bootstrap(0));assert(ap_parent_owner());assert(ap_parent_root()==1&&ap_parent_root_hold()==1);assert(ap_parent_children()==1);}
static void register_clean(i9100_audio_provider_registration *h,unsigned use_irq=1)
{
 make_provider(use_irq);
 int e=i9100_audio_provider_bridge_register(1,&provider_desc,h);
 if(e)fprintf(stderr,"bridge-register-rc=%d\n",e);
 assert(!e&&h->owned);
 assert(provider_retain_count==1&&provider_retain_cookie==(void *)1);
}
static void unregister_expect(i9100_audio_provider_registration *h,unsigned children)
{
 int e=i9100_audio_provider_bridge_unregister(h);
 if(e)fprintf(stderr,"bridge-unregister-rc=%d\n",e);
 assert(!e&&!h->owned);
 assert(provider_release_count==1&&provider_release_cookie==(void *)1);
 assert(ap_parent_children()==children);
}
static void unregister_clean(i9100_audio_provider_registration *h)
{
 unregister_expect(h,1);
}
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

static void s_disabled_zero_actions()
{
 clear_memory();boot_args(0,0,0,0);make_provider(1);
 IOService platform;
 unsigned a=m_allocations.load(),maps=m_maps.load(),events=m_event_allocations.load();
 i9100_audio_provider_registration h={};
 assert(i9100_audio_provider_bridge_register(0,&provider_desc,&h)==I9100_AUDIO_BRIDGE_DISABLED&&!h.owned);
 boot_audio(0,0);assert(i9100_audio_provider_bridge_boot(&platform)==I9100_AUDIO_BRIDGE_DISABLED);
 boot_audio(1,0);assert(i9100_audio_provider_bridge_boot(&platform)==I9100_AUDIO_BRIDGE_DISABLED);
 boot_audio(1,2);assert(i9100_audio_provider_bridge_boot(&platform)==I9100_AUDIO_BRIDGE_BOOT_MALFORMED);
 assert(!provider_retain_count&&!pin_count&&!check_count&&!evidence_release_count&&!provider_release_count);
 assert(m_allocations.load()==a&&m_maps.load()==maps&&m_event_allocations.load()==events);
 pass("disabled-zero-actions");
}
static void s_missing_provider_boot()
{
 clear_memory();bootstrap_on();
 IOService platform;
 unsigned a=m_allocations.load(),maps=m_maps.load(),events=m_event_allocations.load();
 boot_audio(0,0);assert(i9100_audio_provider_bridge_boot(&platform)==I9100_AUDIO_BRIDGE_DISABLED);
 boot_audio(1,0);assert(i9100_audio_provider_bridge_boot(&platform)==I9100_AUDIO_BRIDGE_DISABLED);
 boot_audio(1,1);assert(i9100_audio_provider_bridge_boot(&platform)==I9100_AUDIO_BRIDGE_NO_PROVIDER);
 boot_audio(1,2);assert(i9100_audio_provider_bridge_boot(&platform)==I9100_AUDIO_BRIDGE_BOOT_MALFORMED);
 assert(!provider_retain_count&&!pin_count&&!check_count&&!evidence_release_count&&!provider_release_count);
 assert(m_allocations.load()==a&&m_maps.load()==maps&&m_event_allocations.load()==events);
 assert(ap_parent_children()==1);
 pass("missing-provider-boot");
}
static void s_malformed_descriptor()
{
 clear_memory();bootstrap_on();make_provider(1);
 unsigned a=m_allocations.load(),events=m_event_allocations.load();
 i9100_audio_provider_registration h={};
 i9100_audio_provider_descriptor d=provider_desc;
 d.abi=0;assert(i9100_audio_provider_bridge_register(1,&d,&h)==I9100_AUDIO_BRIDGE_PROVIDER&&!h.owned);
 d=provider_desc;d.size=4;assert(i9100_audio_provider_bridge_register(1,&d,&h)==I9100_AUDIO_BRIDGE_PROVIDER&&!h.owned);
 d=provider_desc;d.type=2;assert(i9100_audio_provider_bridge_register(1,&d,&h)==I9100_AUDIO_BRIDGE_PROVIDER&&!h.owned);
 d=provider_desc;d.ready=0;assert(i9100_audio_provider_bridge_register(1,&d,&h)==I9100_AUDIO_BRIDGE_PROVIDER&&!h.owned);
 d=provider_desc;d.evidence_pin=nullptr;assert(i9100_audio_provider_bridge_register(1,&d,&h)==I9100_AUDIO_BRIDGE_PROVIDER&&!h.owned);
 d=provider_desc;d.provider_release=nullptr;assert(i9100_audio_provider_bridge_register(1,&d,&h)==I9100_AUDIO_BRIDGE_PROVIDER&&!h.owned);
 assert(i9100_audio_provider_bridge_register(1,nullptr,&h)==I9100_AUDIO_BRIDGE_PROVIDER&&!h.owned);
 assert(!provider_retain_count&&!pin_count&&m_allocations.load()==a&&m_event_allocations.load()==events);
 pass("malformed-descriptor");
}
static void s_output_request_reject()
{
 clear_memory();bootstrap_on();make_provider(1);
 provider_config.approved_low_output=1;
 unsigned a=m_allocations.load();
 i9100_audio_provider_registration h={};
 assert(i9100_audio_provider_bridge_register(1,&provider_desc,&h)==I9100_AUDIO_BRIDGE_PROVIDER&&!h.owned);
 assert(!provider_retain_count&&!pin_count&&m_allocations.load()==a);
 pass("output-request-reject");
}
static void s_register_start_close_unregister()
{
 clear_memory();bootstrap_on();
 unsigned base_contexts=m_contexts.load(),base_events=m_event_objects.load();
 IOService platform;i9100_audio_provider_registration h={};
 register_clean(&h,1);
 assert(ap_parent_children()==1); /* registration itself borrows no parent and touches no board */
 assert(!i9100_audio_provider_bridge_start(&h,&platform));
 assert(pin_count==1&&check_count==1&&!evidence_release_count&&!provider_release_count);
 assert(pin_cookie==(void *)1&&check_cookie==(void *)1);
 assert(ap_parent_children()==3);
 struct i9100_audio_provider_bridge_status st;assert(!i9100_audio_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_AUDIO_BRIDGE_PHASE_LIVE&&st.provider_retained&&st.owner_owned);
 assert(st.evidence_pinned&&st.parent_borrowed&&st.board_owned&&st.user_device_owned&&!st.approved_low_output);
 IOService *service=i9100_audio_provider_bridge_service_retain(&h);assert(service);
 assert(!i9100_audio_provider_bridge_close(&h));
 assert(evidence_release_count==1&&evidence_release_cookie==(void *)1);
 assert(ap_parent_children()==1);
 service->release();
 unregister_clean(&h);
 assert(m_contexts.load()==base_contexts&&m_event_objects.load()==base_events);
 pass("register-start-close-unregister");
}
static void s_boot_hook_valid()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_provider_registration h={};
 register_clean(&h,1);
 boot_audio(1,0);assert(i9100_audio_provider_bridge_boot(&platform)==I9100_AUDIO_BRIDGE_DISABLED&&!pin_count);
 boot_audio(1,2);assert(i9100_audio_provider_bridge_boot(&platform)==I9100_AUDIO_BRIDGE_BOOT_MALFORMED&&!pin_count);
 boot_audio(1,1);assert(!i9100_audio_provider_bridge_boot(&platform));
 assert(pin_count==1&&check_count==1&&ap_parent_children()==3);
 assert(!i9100_audio_provider_bridge_boot(&platform));
 assert(pin_count==1); /* already live is idempotent, never a second owner */
 unregister_clean(&h);
 pass("boot-hook-valid");
}
static void s_reentrant_start()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_provider_registration h={};
 register_clean(&h,1);reentrant_handle=&h;reentrant_platform=&platform;reentrant_probe=1;
 assert(!i9100_audio_provider_bridge_start(&h,&platform));
 assert(reentrant_start_rc==I9100_AUDIO_BRIDGE_BUSY);
 assert(reentrant_close_rc==I9100_AUDIO_BRIDGE_BUSY);
 assert(reentrant_unregister_rc==I9100_AUDIO_BRIDGE_BUSY);
 assert(reentrant_status_rc==I9100_AUDIO_BRIDGE_BUSY);
 assert(h.owned&&ap_parent_children()==3);
 reentrant_probe=0;
 unregister_clean(&h);
 pass("reentrant-start");
}
struct bridge_start_ctx{i9100_audio_provider_registration *h;IOService *platform;int rc;};
static i9100_audio_provider_registration *bridge_race_handle;
static IOService *bridge_race_platform;
static int bridge_status_rc;
static IOService *bridge_race_service;
static void bridge_status_worker(){struct i9100_audio_provider_bridge_status st;bridge_status_rc=i9100_audio_provider_bridge_status(bridge_race_handle,&st);}
static void bridge_service_worker(){bridge_race_service=i9100_audio_provider_bridge_service_retain(bridge_race_handle);}
static void bridge_start_worker(bridge_start_ctx *c){c->rc=i9100_audio_provider_bridge_start(c->h,c->platform);}
static void bridge_close_worker(bridge_start_ctx *c){c->rc=i9100_audio_provider_bridge_close(c->h);}
static void bridge_unregister_worker(bridge_start_ctx *c){c->rc=i9100_audio_provider_bridge_unregister(c->h);}
static void s_threads()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_provider_registration h={};
 register_clean(&h,1);bridge_race_handle=&h;bridge_race_platform=&platform;bridge_race_service=nullptr;bridge_status_rc=99;
 bridge_start_ctx sa{&h,&platform,99},sb{&h,&platform,99};
 std::thread ta(bridge_start_worker,&sa),tb(bridge_start_worker,&sb);ta.join();tb.join();
 assert((sa.rc==0)!=(sb.rc==0));assert((sa.rc==0||sa.rc==I9100_AUDIO_BRIDGE_BUSY)&&(sb.rc==0||sb.rc==I9100_AUDIO_BRIDGE_BUSY));
 assert(ap_parent_children()==3);
 std::thread st(bridge_status_worker),sv(bridge_service_worker);st.join();sv.join();
 assert(bridge_status_rc==0&&bridge_race_service);bridge_race_service->release();
 bridge_start_ctx ca{&h,&platform,99},cb{&h,&platform,99};
 std::thread tc(bridge_close_worker,&ca),td(bridge_unregister_worker,&cb);tc.join();td.join();
 assert((ca.rc==0||ca.rc==I9100_AUDIO_BRIDGE_BUSY||ca.rc==I9100_AUDIO_BRIDGE_OWNER));
 assert((cb.rc==0||cb.rc==I9100_AUDIO_BRIDGE_BUSY||cb.rc==I9100_AUDIO_BRIDGE_OWNER));
 if(h.owned)unregister_clean(&h);
 assert(!h.owned&&ap_parent_children()==1);
 pass("threads");
}
static void s_stale_copy_handle()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_provider_registration h={};
 register_clean(&h,1);
 i9100_audio_provider_registration copy=h;
 struct i9100_audio_provider_bridge_status st;
 assert(i9100_audio_provider_bridge_status(&copy,&st)==I9100_AUDIO_BRIDGE_OWNER);
 assert(i9100_audio_provider_bridge_start(&copy,&platform)==I9100_AUDIO_BRIDGE_OWNER);
 assert(!i9100_audio_provider_bridge_start(&h,&platform));
 i9100_audio_provider_registration stale=h,current={};
 assert(!i9100_audio_provider_bridge_close(&h));
 unregister_clean(&h);
 register_clean(&h,1);current=h;
 h=stale;assert(i9100_audio_provider_bridge_status(&h,&st)==I9100_AUDIO_BRIDGE_OWNER);
 assert(i9100_audio_provider_bridge_start(&h,&platform)==I9100_AUDIO_BRIDGE_OWNER);
 h=current;unregister_clean(&h);
 pass("stale-copy-handle");
}
static void s_provider_revocation_profile()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_provider_registration h={};
 register_clean(&h,1);
 provider_profile.sample_rate=44100;provider_config.sample_rate=44100; /* source mutation cannot rewrite captured claims */
 provider_revoked=1;
 assert(i9100_audio_provider_bridge_start(&h,&platform)!=0);
 assert(pin_count==1&&!check_count&&!evidence_release_count);
 assert(ap_parent_children()==1&&!ap_parent_i2c_live(1));
 provider_revoked=0;
 assert(!i9100_audio_provider_bridge_start(&h,&platform));
 assert(check_count==1&&check_rate==48000&&check_approval==0);
 assert(ap_parent_children()==3);
 unregister_clean(&h);
 pass("provider-revocation-profile");
}
static void s_unsafe_evidence_reject()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_provider_registration h={};
 register_clean(&h,1);mutate_check_output=1;
 assert(i9100_audio_provider_bridge_start(&h,&platform)!=0);
 assert(pin_count==1&&check_count==1&&evidence_release_count==1);
 assert(ap_parent_children()==1&&!ap_parent_i2c_live(1));
 struct i9100_audio_provider_bridge_status st;assert(!i9100_audio_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_AUDIO_BRIDGE_PHASE_REGISTERED&&!st.owner_owned&&!st.approved_low_output);
 unregister_clean(&h);
 pass("unsafe-evidence-reject");
}
static void s_board_close_debt()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_provider_registration h={};
 register_clean(&h,1);assert(!i9100_audio_provider_bridge_start(&h,&platform));
 force_i2c_error=true;
 assert(i9100_audio_provider_bridge_unregister(&h)!=0&&h.owned);
 assert(!provider_release_count);
 struct i9100_audio_provider_bridge_status st;assert(!i9100_audio_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_AUDIO_BRIDGE_PHASE_FAILED&&st.owner_owned);
 assert(st.parent_borrowed||st.board_owned||st.user_device_owned);
 assert(ap_parent_children()==3&&ap_parent_i2c_live(1));
 force_i2c_error=false;
 unregister_clean(&h);
 assert(evidence_release_count==1);
 pass("board-close-debt");
}
static void s_evidence_release_debt()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_provider_registration h={};
 register_clean(&h,1);assert(!i9100_audio_provider_bridge_start(&h,&platform));
 evidence_release_failures=1;
 assert(i9100_audio_provider_bridge_unregister(&h)!=0&&h.owned);
 assert(!provider_release_count);
 struct i9100_audio_provider_bridge_status st;assert(!i9100_audio_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_AUDIO_BRIDGE_PHASE_FAILED&&st.owner_close_stage==4&&st.evidence_pinned);
 assert(!st.parent_borrowed&&!st.board_owned&&ap_parent_children()==1);
 unregister_clean(&h);
 assert(evidence_release_count==2&&provider_release_count==1);
 pass("evidence-release-debt");
}
static void s_user_close_debt()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_provider_registration h={};
 register_clean(&h,1);assert(!i9100_audio_provider_bridge_start(&h,&platform));
 IOService *service=i9100_audio_provider_bridge_service_retain(&h);assert(service);
 IOUserClient *client=nullptr;assert(!service->newUserClient((task_t)1,nullptr,0,nullptr,&client)&&client);
 auto info=user_command(client,I9100_AU_INFO);assert(!info.error);
 auto prep=user_command(client,I9100_AU_PREPARE,48000,64);assert(!prep.error&&(prep.flags&I9100_AU_READY));
 force_i2c_error=true;
 assert(client->clientClose()==kIOReturnIOError);
 release_client(client,service);
 assert(i9100_audio_provider_bridge_unregister(&h)!=0&&h.owned);
 assert(!provider_release_count);
 struct i9100_audio_provider_bridge_status st;assert(!i9100_audio_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_AUDIO_BRIDGE_PHASE_FAILED&&st.owner_close_stage==1&&st.user_device_owned&&st.board_owned&&st.parent_borrowed);
 assert(ap_parent_children()==3&&ap_parent_i2c_live(1));
 force_i2c_error=false;
 unregister_clean(&h);service->release();
 assert(evidence_release_count==1&&provider_release_count==1);
 pass("user-close-debt");
}


static void s_register_reentrant_busy()
{
 clear_memory();bootstrap_on();IOService platform;i9100_audio_provider_registration h={};
 make_provider(1);register_reentrant_probe=1;reentrant_handle=&h;reentrant_platform=&platform;
 unsigned a=m_allocations.load();
 assert(!i9100_audio_provider_bridge_register(1,&provider_desc,&h)&&h.owned);
 assert(rr_register_rc==I9100_AUDIO_BRIDGE_BUSY&&rr_start_rc==I9100_AUDIO_BRIDGE_BUSY);
 assert(rr_close_rc==I9100_AUDIO_BRIDGE_BUSY&&rr_unregister_rc==I9100_AUDIO_BRIDGE_BUSY&&rr_status_rc==I9100_AUDIO_BRIDGE_BUSY);
 assert(!rr_nested_owned&&provider_retain_count==1);
 assert(m_allocations.load()==a+1); /* only the outer registration allocation */
 register_reentrant_probe=0;
 unregister_clean(&h);
 pass("register-reentrant-busy");
}
static void s_register_operation_held()
{
 clear_memory();bootstrap_on();make_provider(1);
 assert(!i9100_audio_provider_bridge_test_operation_enter());
 assert(i9100_audio_provider_bridge_test_operation_active()==1);
 i9100_audio_provider_registration h;
 memset(&h,0xa5,sizeof(h));unsigned char before[sizeof(h)];memcpy(before,&h,sizeof(h));
 unsigned a=m_allocations.load();
 assert(i9100_audio_provider_bridge_register(1,&provider_desc,&h)==I9100_AUDIO_BRIDGE_BUSY);
 assert(!memcmp(before,&h,sizeof(h))&&!provider_retain_count&&m_allocations.load()==a);
 assert(i9100_audio_provider_bridge_test_operation_active()==1);
 i9100_audio_provider_bridge_test_operation_exit();
 assert(!i9100_audio_provider_bridge_test_operation_active());
 pass("register-operation-held");
}
static void s_register_unregister_race()
{
 clear_memory();bootstrap_on();i9100_audio_provider_registration h={};
 make_provider(1);register_barrier_probe=1;int register_rc=99,unregister_rc=99;
 std::thread rg([&](){register_rc=i9100_audio_provider_bridge_register(1,&provider_desc,&h);});
 while(!register_barrier_entered.load())std::this_thread::yield();
 std::thread ug([&](){unregister_rc=i9100_audio_provider_bridge_unregister(&h);});
 ug.join();
 register_barrier_release.store(1);
 rg.join();
 assert(unregister_rc==I9100_AUDIO_BRIDGE_BUSY); /* operation admission precedes handle member access */
 assert(register_rc==0&&h.owned&&provider_retain_count==1);
 register_barrier_probe=0;
 unregister_clean(&h);
 pass("register-unregister-race");
}
static void s_generation_limit()
{
 clear_memory();bootstrap_on();
 assert(!i9100_audio_provider_bridge_test_set_next_generation(0xfffffffeU));
 i9100_audio_provider_registration h={};
 register_clean(&h,1);
 assert(h.generation==0xffffffffU);
 unregister_clean(&h);
 make_provider(1);unsigned a=m_allocations.load();
 i9100_audio_provider_registration h2={};
 assert(i9100_audio_provider_bridge_register(1,&provider_desc,&h2)==I9100_AUDIO_BRIDGE_GENERATION);
 assert(!h2.self&&!h2.registration&&!h2.generation&&!h2.owned);
 assert(!provider_retain_count&&m_allocations.load()==a);
 pass("generation-limit");
}
static void s_provider_release_debt()
{
 clear_memory();bootstrap_on();i9100_audio_provider_registration h={};
 register_clean(&h,1);provider_release_failures=1;
 assert(i9100_audio_provider_bridge_unregister(&h)!=0&&h.owned);
 assert(provider_release_count==1);
 struct i9100_audio_provider_bridge_status st;assert(!i9100_audio_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_AUDIO_BRIDGE_PHASE_FAILED&&st.provider_retained&&!st.owner_owned);
 i9100_audio_provider_registration h2={};
 assert(i9100_audio_provider_bridge_register(1,&provider_desc,&h2)==I9100_AUDIO_BRIDGE_BUSY&&!h2.owned);
 assert(provider_retain_count==1);
 assert(!i9100_audio_provider_bridge_unregister(&h)&&!h.owned);
 assert(provider_release_count==2&&provider_release_cookie==(void *)1);
 assert(ap_parent_children()==1);
 pass("provider-release-debt");
}

/* ---- scenarios whose first audio/parent action is the real staged AppleARMPE start ---- */
static void pe_valid_boot_args(){boot_args(1,1,1,1);boot_audio(1,1);}
static void s_pe_disabled_zero_actions()
{
 clear_memory();PEProvider root;
 unsigned base_alloc=m_allocations.load(),base_desc=m_descriptors.load(),base_maps=m_maps.load();
 AppleARMPE *pe=start_real_pe(root);
 expect_legacy_order();
 assert(m_allocations.load()==base_alloc&&m_descriptors.load()==base_desc&&m_maps.load()==base_maps);
 assert(!ap_parent_owner()&&!ap_parent_root()&&!ap_parent_children());
 assert(!provider_retain_count&&!pin_count&&!check_count&&!evidence_release_count&&!provider_release_count);
 assert(pe_log_audio_disabled==1&&!pe_log_audio_no_provider&&!pe_log_audio_rc_count);
 assert(pe_log_parent_rc_count==1&&pe_log_parent_rc==I9100_GPIO_DISABLED);
 release_real_pe(pe);
 pass("pe-disabled-zero-actions");
}
static void s_pe_audio_no_provider()
{
 clear_memory();PEProvider root;pe_valid_boot_args();
 AppleARMPE *pe=start_real_pe(root);
 expect_legacy_order();
 assert(ap_parent_owner()&&ap_parent_root()==1&&ap_parent_root_hold()==1&&ap_parent_children()==1);
 assert(!provider_retain_count&&!pin_count&&!check_count&&!evidence_release_count&&!provider_release_count);
 assert(pe_log_audio_no_provider==1&&!pe_log_audio_disabled&&!pe_log_audio_rc_count);
 release_real_pe(pe);
 pass("pe-audio-no-provider");
}
static void s_pe_parent_audio_zero()
{
 clear_memory();PEProvider root;i9100_audio_provider_registration h={};
 register_clean(&h,1);boot_args(1,1,1,1);boot_audio(1,0);
 AppleARMPE *pe=start_real_pe(root);
 expect_legacy_order();
 assert(ap_parent_owner()&&ap_parent_children()==1);
 assert(provider_retain_count==1&&!pin_count&&!check_count&&!evidence_release_count&&!provider_release_count);
 assert(pe_log_audio_disabled==1&&!pe_log_audio_no_provider&&!pe_log_audio_rc_count);
 release_real_pe(pe);
 unregister_clean(&h);
 pass("pe-parent-audio-zero");
}
static void s_pe_audio_malformed()
{
 clear_memory();PEProvider root;i9100_audio_provider_registration h={};
 register_clean(&h,1);boot_args(1,1,1,1);boot_audio(1,2);
 AppleARMPE *pe=start_real_pe(root);
 expect_legacy_order();
 assert(ap_parent_owner()&&ap_parent_children()==1);
 assert(provider_retain_count==1&&!pin_count&&!check_count&&!evidence_release_count&&!provider_release_count);
 struct i9100_audio_provider_bridge_status st;assert(!i9100_audio_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_AUDIO_BRIDGE_PHASE_REGISTERED&&st.provider_retained&&!st.owner_owned);
 assert(pe_log_audio_rc_count==1&&pe_log_audio_rc==I9100_AUDIO_BRIDGE_BOOT_MALFORMED);
 assert(!pe_log_audio_disabled&&!pe_log_audio_no_provider);
 release_real_pe(pe);
 unregister_clean(&h);
 pass("pe-audio-malformed");
}
static void s_pe_valid_chain()
{
 clear_memory();PEProvider root;i9100_audio_provider_registration h={};
 register_clean(&h,1);pe_valid_boot_args();
 unsigned base_events=m_event_objects.load();
 AppleARMPE *pe=start_real_pe(root);
 expect_legacy_order();
 assert(IOService::getPlatform()==pe);
 assert(pe->ref_count()==3); /* creation reference + owner platform lease + PCM attach lease */
 assert(ap_parent_owner()&&ap_parent_root()==1&&ap_parent_root_hold()==1&&ap_parent_children()==3);
 assert(pin_count==1&&check_count==1&&pin_cookie==(void *)1&&check_cookie==(void *)1);
 assert(!evidence_release_count&&!provider_release_count);
 struct i9100_audio_provider_bridge_status st;assert(!i9100_audio_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_AUDIO_BRIDGE_PHASE_LIVE&&st.provider_retained&&st.owner_owned);
 assert(st.evidence_pinned&&st.parent_borrowed&&st.board_owned&&st.user_device_owned&&!st.approved_low_output);
 assert(!pe_log_audio_disabled&&!pe_log_audio_no_provider&&!pe_log_audio_rc_count&&!pe_log_parent_rc_count);
 IOService *service=i9100_audio_provider_bridge_service_retain(&h);assert(service);
 assert(!i9100_audio_provider_bridge_close(&h));
 assert(evidence_release_count==1&&ap_parent_children()==1&&pe->ref_count()==1);
 unregister_clean(&h);
 service->release();
 release_real_pe(pe);
 assert(m_event_objects.load()==base_events);
 pass("pe-valid-chain");
}
static void pe_parent_failure_common(unsigned mode,const char *name)
{
 clear_memory();PEProvider root;i9100_audio_provider_registration h={};
 register_clean(&h,1);
 if(mode==0){boot_audio(1,1);} /* no i9100parent key at all */
 else if(mode==1){boot_args(1,2,1,1);boot_audio(1,1);} /* malformed parent selector */
 else{boot_args(1,1,1,1);boot_audio(1,1);fail_allocation=m_allocations.load()+1;} /* first parent allocation fails */
 AppleARMPE *pe=start_real_pe(root);
 expect_legacy_order();
 assert(!ap_parent_owner()&&!ap_parent_root()&&!ap_parent_children());
 assert(provider_retain_count==1&&pin_count==1&&check_count==1&&evidence_release_count==1);
 assert(!provider_release_count);
 struct i9100_audio_provider_bridge_status st;assert(!i9100_audio_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_AUDIO_BRIDGE_PHASE_REGISTERED&&st.provider_retained&&!st.owner_owned);
 assert(pe_log_audio_rc_count==1&&pe_log_audio_rc!=0);
 assert(pe_log_parent_rc_count==1&&pe_log_parent_rc!=0);
 if(mode==0)assert(pe_log_parent_rc==I9100_GPIO_DISABLED);
 if(mode==1)assert(pe_log_parent_rc==I9100_GPIO_ARGUMENT);
 release_real_pe(pe);
 unregister_expect(&h,0);
 pass(name);
}
static void s_pe_parent_missing_audio(){pe_parent_failure_common(0,"pe-parent-missing-audio");}
static void s_pe_parent_invalid_audio(){pe_parent_failure_common(1,"pe-parent-invalid-audio");}
static void s_pe_parent_failed_audio(){pe_parent_failure_common(2,"pe-parent-failed-audio");}
static void s_pe_close_failure_retry()
{
 clear_memory();PEProvider root;i9100_audio_provider_registration h={};
 register_clean(&h,1);pe_valid_boot_args();
 AppleARMPE *pe=start_real_pe(root);
 expect_legacy_order();
 assert(ap_parent_children()==3&&pin_count==1&&check_count==1);
 IOService *service=i9100_audio_provider_bridge_service_retain(&h);assert(service);
 evidence_release_failures=1;
 assert(i9100_audio_provider_bridge_unregister(&h)!=0&&h.owned);
 assert(!provider_release_count&&evidence_release_count==1);
 struct i9100_audio_provider_bridge_status st;assert(!i9100_audio_provider_bridge_status(&h,&st));
 assert(st.phase==I9100_AUDIO_BRIDGE_PHASE_FAILED&&st.owner_close_stage==4&&st.evidence_pinned);
 assert(!st.parent_borrowed&&!st.board_owned&&ap_parent_children()==1);
 assert(pe->ref_count()==2); /* failed evidence release leaves the owner platform lease open */
 unregister_clean(&h);
 service->release();
 release_real_pe(pe);
 assert(evidence_release_count==2&&provider_release_count==1);
 pass("pe-close-failure-retry");
}

int main(int argc,char **argv)
{
 alarm(30);assert(argc==2);const char *s=argv[1];
 if(!strcmp(s,"disabled-zero-actions"))s_disabled_zero_actions();
 else if(!strcmp(s,"missing-provider-boot"))s_missing_provider_boot();
 else if(!strcmp(s,"malformed-descriptor"))s_malformed_descriptor();
 else if(!strcmp(s,"output-request-reject"))s_output_request_reject();
 else if(!strcmp(s,"register-start-close-unregister"))s_register_start_close_unregister();
 else if(!strcmp(s,"boot-hook-valid"))s_boot_hook_valid();
 else if(!strcmp(s,"reentrant-start"))s_reentrant_start();
 else if(!strcmp(s,"threads"))s_threads();
 else if(!strcmp(s,"stale-copy-handle"))s_stale_copy_handle();
 else if(!strcmp(s,"provider-revocation-profile"))s_provider_revocation_profile();
 else if(!strcmp(s,"unsafe-evidence-reject"))s_unsafe_evidence_reject();
 else if(!strcmp(s,"board-close-debt"))s_board_close_debt();
 else if(!strcmp(s,"evidence-release-debt"))s_evidence_release_debt();
 else if(!strcmp(s,"user-close-debt"))s_user_close_debt();
 else if(!strcmp(s,"register-reentrant-busy"))s_register_reentrant_busy();
 else if(!strcmp(s,"register-operation-held"))s_register_operation_held();
 else if(!strcmp(s,"register-unregister-race"))s_register_unregister_race();
 else if(!strcmp(s,"generation-limit"))s_generation_limit();
 else if(!strcmp(s,"provider-release-debt"))s_provider_release_debt();
 else if(!strcmp(s,"pe-disabled-zero-actions"))s_pe_disabled_zero_actions();
 else if(!strcmp(s,"pe-audio-no-provider"))s_pe_audio_no_provider();
 else if(!strcmp(s,"pe-parent-audio-zero"))s_pe_parent_audio_zero();
 else if(!strcmp(s,"pe-audio-malformed"))s_pe_audio_malformed();
 else if(!strcmp(s,"pe-valid-chain"))s_pe_valid_chain();
 else if(!strcmp(s,"pe-parent-missing-audio"))s_pe_parent_missing_audio();
 else if(!strcmp(s,"pe-parent-invalid-audio"))s_pe_parent_invalid_audio();
 else if(!strcmp(s,"pe-parent-failed-audio"))s_pe_parent_failed_audio();
 else if(!strcmp(s,"pe-close-failure-retry"))s_pe_close_failure_retry();
 else return 2;
 return 0;
}
