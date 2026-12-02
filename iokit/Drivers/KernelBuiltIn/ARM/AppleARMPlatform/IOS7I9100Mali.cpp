#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOLib.h>
#include <pexpert/pexpert.h>
#include <pexpert/arm/boot.h>
#include "i9100_mali.h"
#include "i9100_mali_v2.h"
#include "i9100_mali_pm.h"
#include "i9100_mali_quad.h"
#include "i9100_mali_f32int.h"
#include "i9100_mali_user_v2.h"
#include "i9100_mali_display_bridge.h"
#include "IOS7LeoDisplayBackend.h"
#include "i9100_power.h"
extern "C" {
#include <kern/clock.h>
#include <vm/pmap.h>
/* Built-in board driver; this ARM internal is deliberately not a public KPI. */
vm_offset_t pmap_pte(pmap_t,vm_offset_t);
void pmap_set_cache_attributes(ppnum_t,unsigned int);
}
extern "C" void _disable_preemption(void);
extern "C" void _enable_preemption(void);

class IOS7I9100Mali : public IOService {
 OSDeclareDefaultStructors(IOS7I9100Mali)
 IOMemoryDescriptor *device[4]; IOMemoryMap *mapping[4];
 volatile uint8_t *regs[4];
 IOBufferMemoryDescriptor *arena;
 IOWorkLoop *loop; IOTimerEventSource *timer;
 i9100_power_hw pmic;
 IOLock *submitLock; bool usable; unsigned submissions;
 bool v2Enabled; bool v2Ready;
 IOBufferMemoryDescriptor *v2PageTableArena;
 struct i9100_mali_vm v2Vm;
 struct i9100_mali_bo_table v2BoTable;
 i9100_mali_pm_t v2Pm;
 struct i9100_mali_display_bridge v2Bridge;
 IOBufferMemoryDescriptor *v2BoDescs[I9100_MALI_MAX_BOS];
 uint32_t v2BoHandles[I9100_MALI_MAX_BOS];
 uint32_t v2BoWidths[I9100_MALI_MAX_BOS];
 uint32_t v2BoHeights[I9100_MALI_MAX_BOS];
 uint32_t v2BoStrides[I9100_MALI_MAX_BOS];
 uint32_t v2BoPhys[I9100_MALI_MAX_BOS];
 uint32_t v2NextGpuVa;
 static uint32_t read(void *,unsigned,unsigned);
 static void write(void *,unsigned,unsigned,uint32_t);
 static uint32_t busRead(void *,unsigned,unsigned);
 static void busWrite(void *,unsigned,unsigned,uint32_t);
 static int pmicRead(void *,unsigned,uint8_t *);
 static int pmicWrite(void *,unsigned,uint8_t);
 static void delay(void *,unsigned);
 static void barrier(void *);
 static void enter(void *);static void leave(void *);
 static int pmPowerOn(void *);
 static int pmStopBus(void *);
 static int pmPowerOff(void *);
 static int pmWaitInflight(void *,uint32_t);
 static uint64_t bridgeNowTicks(void *);
 static void bridgeYield(void *);
 static void tick(OSObject *,IOTimerEventSource *);
 void run(void);
 void initV2Locked(void);
 int findV2BoSlotLocked(uint32_t handle) const;
public:
 virtual bool init(void);
 virtual bool start(IOService *);
 virtual void free(void);
 virtual IOReturn newUserClient(task_t,void *,UInt32,OSDictionary *,IOUserClient **);
 IOReturn draw(const i9100_mali_request *,i9100_mali_reply *);
 bool isV2Enabled(void) const { return v2Enabled; }
 IOReturn handleV2BoOp(const i9100_mali_v2_bo_req_t *,i9100_mali_v2_bo_reply_t *);
 IOReturn handleV2Submit(const i9100_mali_v2_submit_req_t *,i9100_mali_v2_submit_reply_t *);
 IOReturn handleV2QueryFence(const i9100_mali_v2_query_fence_req_t *,i9100_mali_v2_query_fence_reply_t *);
};
OSDefineMetaClassAndStructors(IOS7I9100Mali,IOService)
bool IOS7I9100Mali::init(void)
{
 if(!IOService::init())return false;
 bzero(device,sizeof(device));bzero(mapping,sizeof(mapping));bzero(regs,sizeof(regs));
 bzero(&pmic,sizeof(pmic));arena=0;loop=0;timer=0;usable=false;submissions=0;
 v2Enabled=false;v2Ready=false;v2PageTableArena=0;v2NextGpuVa=0x02000000U;
 bzero(&v2Vm,sizeof(v2Vm));bzero(&v2BoTable,sizeof(v2BoTable));
 bzero(&v2Pm,sizeof(v2Pm));bzero(&v2Bridge,sizeof(v2Bridge));
 bzero(v2BoDescs,sizeof(v2BoDescs));bzero(v2BoHandles,sizeof(v2BoHandles));
 bzero(v2BoWidths,sizeof(v2BoWidths));bzero(v2BoHeights,sizeof(v2BoHeights));
 bzero(v2BoStrides,sizeof(v2BoStrides));bzero(v2BoPhys,sizeof(v2BoPhys));
 submitLock=IOLockAlloc();return submitLock!=0;
}
uint32_t IOS7I9100Mali::read(void *cookie,unsigned region,unsigned offset)
{
 IOS7I9100Mali *s=(IOS7I9100Mali *)cookie;
 unsigned bytes=region==1?0x18000U:region==3?0x1000U:0x10000U;
 if(region>=4 || !s->regs[region] || (offset&3) || offset>=bytes)return 0xffffffffU;
 __asm__ volatile("dsb sy" ::: "memory");
 uint32_t value=*(volatile uint32_t *)(s->regs[region]+offset);
 __asm__ volatile("dsb sy" ::: "memory");return value;
}
void IOS7I9100Mali::write(void *cookie,unsigned region,unsigned offset,uint32_t value)
{
 IOS7I9100Mali *s=(IOS7I9100Mali *)cookie;
 unsigned bytes=region==1?0x18000U:region==3?0x1000U:0x10000U;
 if(region>=4 || !s->regs[region] || (offset&3) || offset>=bytes)return;
 *(volatile uint32_t *)(s->regs[region]+offset)=value;
 __asm__ volatile("dsb sy" ::: "memory");
}
uint32_t IOS7I9100Mali::busRead(void *c,unsigned r,unsigned o)
{return r==0?read(c,3,o):0xffffffffU;}
void IOS7I9100Mali::busWrite(void *c,unsigned r,unsigned o,uint32_t v)
{if(r==0)write(c,3,o,v);}
int IOS7I9100Mali::pmicRead(void *c,unsigned r,uint8_t *v)
{return i9100_power_pmic_read(&((IOS7I9100Mali *)c)->pmic,r,v);}
int IOS7I9100Mali::pmicWrite(void *c,unsigned r,uint8_t v)
{return i9100_power_pmic_write(&((IOS7I9100Mali *)c)->pmic,r,v);}
void IOS7I9100Mali::delay(void *,unsigned us){IODelay(us);}
void IOS7I9100Mali::barrier(void *){__asm__ volatile("dsb sy" ::: "memory");}
/* Same UP exclusion as the existing MAX8997 driver: GPIO transactions cannot
 * interleave with its power workloop, and IRQ state remains unchanged. */
void IOS7I9100Mali::enter(void *){_disable_preemption();}
void IOS7I9100Mali::leave(void *){_enable_preemption();}
int IOS7I9100Mali::pmPowerOn(void *){return I9100_MALI_PM_OK;}
int IOS7I9100Mali::pmStopBus(void *){return I9100_MALI_PM_OK;}
int IOS7I9100Mali::pmPowerOff(void *){return I9100_MALI_PM_OK;}
int IOS7I9100Mali::pmWaitInflight(void *,uint32_t){return I9100_MALI_PM_OK;}
uint64_t IOS7I9100Mali::bridgeNowTicks(void *)
{
 clock_sec_t secs=0; clock_usec_t usecs=0;
 clock_get_system_microtime(&secs,&usecs);
 return (uint64_t)secs*1000ULL+(uint64_t)((uint32_t)usecs/1000U);
}
void IOS7I9100Mali::bridgeYield(void *){IODelay(100);}
int IOS7I9100Mali::findV2BoSlotLocked(uint32_t handle) const
{
 if(!handle)return -1;
 for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
  if(v2BoHandles[i]==handle && v2BoDescs[i])return (int)i;
 }
 return -1;
}
bool IOS7I9100Mali::start(IOService *provider)
{
 if(!IOService::start(provider))return false;
 boot_args *args=(boot_args *)PE_state.bootArgs;
 if(!args || args->machineType!=0xdc4U)return false;
 unsigned enabled=1;
 PE_parse_boot_argn("i9100gpu",&enabled,sizeof(enabled));
 unsigned v2=0;
 PE_parse_boot_argn("mali_v2",&v2,sizeof(v2));
 v2Enabled=(v2==1U);
 setName("IOS7I9100Mali");
 setProperty("GPUModel","ARM Mali-400 MP4");
 setProperty("DriverStage","bounded userspace16x16 draws + boot4PP test; no iOS GL backend");
 setProperty("MaliV2Enabled",v2Enabled);
 setProperty("UserABIV2",(unsigned long long)I9100_MALI_ABI_V2_VERSION,32);
 if(!enabled) { setProperty("SelfTestEnabled",false);registerService();return true; }
 i9100_mali_observation.phase=1;
 const uint32_t address[4]={0x13000000U,0x10030000U,0x10020000U,0x11400000U};
 const unsigned length[4]={0x10000U,0x18000U,0x10000U,0x1000U};
 for(unsigned n=0;n<4;n++) {
  device[n]=IOMemoryDescriptor::withPhysicalAddress(address[n],length[n],kIODirectionInOut);
  mapping[n]=device[n]?device[n]->map(kIOMapInhibitCache):0;
  if(!mapping[n] || !mapping[n]->getAddress()) { i9100_mali_observation.error=-1;return false; }
  regs[n]=(volatile uint8_t *)mapping[n]->getAddress();
 }
 pmic.cookie=this;pmic.read32=busRead;pmic.write32=busWrite;
 pmic.delay_us=delay;pmic.enter=enter;pmic.leave=leave;
 loop=IOWorkLoop::workLoop();timer=IOTimerEventSource::timerEventSource(this,tick);
 if(!loop || !timer || loop->addEventSource(timer)!=kIOReturnSuccess) {
  i9100_mali_observation.error=-1;return false;
 }
 setProperty("SelfTestEnabled",true);registerService();
 timer->setTimeoutMS(20);return true;
}
void IOS7I9100Mali::tick(OSObject *owner,IOTimerEventSource *)
{((IOS7I9100Mali *)owner)->run();}
void IOS7I9100Mali::run(void)
{
 IOLockLock(submitLock);
 /* NC attributes on all CPU aliases are set by the existing pmap/IOKit path.
  * No user mapping, scanout allocation, shader compiler or global cache trap. */
 arena=IOBufferMemoryDescriptor::withOptions(kIODirectionInOut|
        kIOMemoryPhysicallyContiguous|kIOMapInhibitCache,I9100_MALI_BYTES,4096);
 bool prepared=arena && arena->prepare(kIODirectionInOut)==kIOReturnSuccess;
 IOByteCount bytes=0;
 addr64_t pa=prepared?arena->getPhysicalSegment(0,&bytes):0;
 void *memory=arena?arena->getBytesNoCopy():0;
 int error=-1;
 if(memory && pa && pa<=0xffffffffULL && bytes>=I9100_MALI_BYTES) {
  bool nc=true;
  for(unsigned off=0;off<I9100_MALI_BYTES;off+=4096) {
   /* Explicitly set and verify Normal-NC CPU aliases. The named-memory entry
    * alone is not used as proof of DMA coherence on this port. */
   pmap_set_cache_attributes((ppnum_t)((pa+off)>>12),
       VM_MEM_COHERENT|VM_MEM_NOT_CACHEABLE|VM_MEM_GUARDED);
   vm_offset_t ptep=pmap_pte(kernel_pmap,(vm_offset_t)memory+off);
   unsigned value=ptep?*(volatile unsigned *)ptep:0;
   if(!(value&2U) || (value&0xfffff000U)!=(uint32_t)(pa+off) || (value&0x1ccU)!=0x40U)nc=false;
  }
  if(nc) {
   i9100_mali_io io;
   io.cookie=this;io.read=read;io.write=write;io.delay_us=delay;
   io.barrier=barrier;io.pmic_read=pmicRead;io.pmic_write=pmicWrite;
   error=i9100_mali_selftest(&io,(volatile uint32_t *)memory,(uint32_t)pa,
                            I9100_MALI_BYTES,&i9100_mali_observation);
  } else error=-16;
 }
 i9100_mali_observation.error=error;
 usable=error==0 && i9100_mali_observation.restore==1;
 setProperty("UserABI",(unsigned long long)I9100_MALI_USER_ABI,32);
 setProperty("UserFixedRenderReady",usable);
 setProperty("SelfTestResult",(unsigned long long)(uint32_t)error,32);
 setProperty("VerifiedPixels",(unsigned long long)i9100_mali_observation.pixels,32);
 setProperty("VerifiedVertices",(unsigned long long)i9100_mali_observation.vertices,32);
 setProperty("VerifiedTriangles",(unsigned long long)i9100_mali_observation.triangles,32);
 setProperty("VerifiedTexturePasses",(unsigned long long)i9100_mali_observation.textures,32);
 setProperty("VerifiedBlendPasses",(unsigned long long)i9100_mali_observation.blends,32);
 setProperty("RenderedPPMask",(unsigned long long)i9100_mali_observation.render_mask,32);
 setProperty("GPVersion",(unsigned long long)i9100_mali_observation.gp_version,32);
 setProperty("PPVersion",(unsigned long long)i9100_mali_observation.pp_version,32);
 setProperty("PPMask",(unsigned long long)i9100_mali_observation.pp_mask,32);
 IOLog("I9100 Mali GPU31 phase=%u error=%d restore=%u GP=%08x PP=%08x cores=%x verified=%u/4096 guards=%u vertices=%u triangles=%u trial=%u textures=%u blends=%u rendered=%x\n",
  i9100_mali_observation.phase,error,i9100_mali_observation.restore,
  i9100_mali_observation.gp_version,i9100_mali_observation.pp_version,
  i9100_mali_observation.pp_mask,i9100_mali_observation.pixels,i9100_mali_observation.guard,
  i9100_mali_observation.vertices,i9100_mali_observation.triangles,i9100_mali_observation.trial,
  i9100_mali_observation.textures,i9100_mali_observation.blends,i9100_mali_observation.render_mask);
 if(usable && v2Enabled)initV2Locked();
 IOLockUnlock(submitLock);
}
void IOS7I9100Mali::initV2Locked(void)
{
 const unsigned kPtSlots=16U;
 const unsigned kArenaBytes=(1U+kPtSlots)*I9100_MALI_PAGE_SIZE;
 v2PageTableArena=IOBufferMemoryDescriptor::withOptions(
  kIODirectionInOut|kIOMemoryPhysicallyContiguous|kIOMapInhibitCache,
  kArenaBytes,I9100_MALI_PAGE_SIZE);
 if(!v2PageTableArena || v2PageTableArena->prepare(kIODirectionInOut)!=kIOReturnSuccess)return;
 IOByteCount bytes=0;
 addr64_t pa=v2PageTableArena->getPhysicalSegment(0,&bytes);
 uint8_t *base=(uint8_t *)v2PageTableArena->getBytesNoCopy();
 if(!base || !pa || pa>0xffffffffULL || bytes<kArenaBytes)return;
 for(unsigned off=0;off<kArenaBytes;off+=I9100_MALI_PAGE_SIZE){
  pmap_set_cache_attributes((ppnum_t)((pa+off)>>12),
   VM_MEM_COHERENT|VM_MEM_NOT_CACHEABLE|VM_MEM_GUARDED);
 }
 volatile uint32_t *ptCpus[16];
 uint32_t ptPas[16];
 for(unsigned i=0;i<kPtSlots;i++){
  ptCpus[i]=(volatile uint32_t *)(base+(1U+i)*I9100_MALI_PAGE_SIZE);
  ptPas[i]=(uint32_t)(pa+(1U+i)*I9100_MALI_PAGE_SIZE);
 }
 if(i9100_mali_vm_init(&v2Vm,(volatile uint32_t *)base,(uint32_t)pa,ptCpus,ptPas,kPtSlots)!=I9100_MALI_OK)return;
 i9100_mali_bo_table_init(&v2BoTable);
 i9100_mali_pm_hw_ops_t pmOps={pmPowerOn,pmStopBus,pmPowerOff,pmWaitInflight};
 if(i9100_mali_pm_init(&v2Pm,&pmOps,this,I9100_MALI_PM_DEFAULT_IDLE_TIMEOUT_MS)!=I9100_MALI_PM_OK)return;
 unsigned bridgeReady=0U;
 if(ios7i9100_display_zc_enabled()){
  struct i9100_mali_bridge_config bcfg;
  bzero(&bcfg,sizeof(bcfg));
  bcfg.bo_table=&v2BoTable;
  bcfg.vm=&v2Vm;
  bcfg.cookie=this;
  bcfg.now_ticks=bridgeNowTicks;
  bcfg.ticks_per_ms=1ULL;
  bcfg.yield_cb=bridgeYield;
  bcfg.set_surface_zc=ios7i9100_display_set_surface_zc;
  bcfg.register_fence_hooks=ios7i9100_display_register_fence_hooks;
  if(i9100_mali_bridge_init(&v2Bridge,&bcfg)==I9100_MALI_BRIDGE_OK)bridgeReady=1U;
 }
 v2Ready=true;
 setProperty("MaliV2Ready",true);
 setProperty("MaliV2DisplayBridge",bridgeReady!=0U);
 IOLog("I9100 Mali v2 ready pt_slots=%u display_bridge=%u\n",kPtSlots,bridgeReady);
}
void IOS7I9100Mali::free(void)
{
 if(v2Bridge.initialized)i9100_mali_bridge_detach(&v2Bridge);
 if(!v2BoTable.quarantined && !i9100_mali_pm_is_quarantined(&v2Pm)){
  for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
   if(v2BoDescs[i]){v2BoDescs[i]->complete(kIODirectionInOut);v2BoDescs[i]->release();v2BoDescs[i]=0;}
  }
  if(v2PageTableArena){
   v2PageTableArena->complete(kIODirectionInOut);
   v2PageTableArena->release();
   v2PageTableArena=0;
  }
 }
 if(timer) { timer->cancelTimeout();if(loop)loop->removeEventSource(timer);timer->release(); }
 if(loop)loop->release();
 if(submitLock)IOLockFree(submitLock);
 /* The isolated64KiB arena is deliberately retained for the boot lifetime.
  * A failed GPU reset/power transition must never turn into DMA-after-free. */
 for(unsigned n=0;n<4;n++) { if(mapping[n])mapping[n]->release();if(device[n])device[n]->release(); }
 IOService::free();
}
/* The userspace ABI contains values only, never a GPU VA/PA or command stream.
 * Serialize with boot tests and quarantine the retained arena after any error. */
IOReturn IOS7I9100Mali::draw(const i9100_mali_request *request,i9100_mali_reply *reply)
{
 if(!i9100_mali_request_valid(request) || !reply)return kIOReturnBadArgument;
 IOLockLock(submitLock);
 if(!usable){IOLockUnlock(submitLock);return kIOReturnNotReady;}
 bzero(reply,sizeof(*reply));reply->version=I9100_MALI_USER_ABI;
 IOByteCount bytes=0;addr64_t pa=arena->getPhysicalSegment(0,&bytes);
 if(!pa || pa>0xffffffffULL || bytes<I9100_MALI_BYTES){
  reply->error=-1;i9100_mali_user_error=-1;usable=false;
  setProperty("UserFixedRenderReady",false);IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 i9100_mali_status status;bzero(&status,sizeof(status));
 i9100_mali_io io={this,read,write,delay,barrier,pmicRead,pmicWrite};
 int error=i9100_mali_render_request(&io,(volatile uint32_t *)arena->getBytesNoCopy(),
  (uint32_t)pa,(unsigned)bytes,&status,request);
 if(!error && (status.restore!=1 || status.guard!=1 || status.pixels!=256))error=-19;
 reply->error=error;reply->restore=status.restore;reply->pixels=status.pixels;
 i9100_mali_user_error=error;
 if(!error && status.restore==1 && status.guard==1){
  volatile uint32_t *pixels=(volatile uint32_t *)arena->getBytesNoCopy()+0x8080/4;
  for(unsigned n=0;n<256;n++)reply->output[n]=pixels[n];
  i9100_mali_user_completed=++submissions;
  setProperty("UserCompletedSubmissions",(unsigned long long)submissions,32);
 }else{
  usable=false;setProperty("UserFixedRenderReady",false);
 }
 IOLockUnlock(submitLock);
 return kIOReturnSuccess; /* Device error is explicit in reply, not hidden. */
}
IOReturn IOS7I9100Mali::handleV2BoOp(const i9100_mali_v2_bo_req_t *req,i9100_mali_v2_bo_reply_t *rep)
{
 if(!req || !rep)return kIOReturnBadArgument;
 bzero(rep,sizeof(*rep));
 rep->version=I9100_MALI_ABI_V2_VERSION;
 uint64_t resolvedBytes=0;
 int vrc=i9100_mali_v2_validate_bo_req(req,&resolvedBytes);
 if(vrc!=I9100_MALI_V2_OK){rep->status=vrc;return kIOReturnSuccess;}
 IOLockLock(submitLock);
 if(!v2Ready){rep->status=I9100_MALI_V2_ERR_HW_FAIL;IOLockUnlock(submitLock);return kIOReturnSuccess;}
 if(v2BoTable.quarantined || i9100_mali_pm_is_quarantined(&v2Pm)){
  rep->status=I9100_MALI_V2_ERR_QUARANTINED;IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 if(req->op==I9100_MALI_BO_OP_CREATE){
  int slot=-1;
  for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
   if(!v2BoDescs[i]){slot=(int)i;break;}
  }
  if(slot<0){rep->status=I9100_MALI_V2_ERR_TOO_LARGE;IOLockUnlock(submitLock);return kIOReturnSuccess;}
  uint32_t allocBytes=(uint32_t)((resolvedBytes+I9100_MALI_PAGE_SIZE-1U)&~(uint64_t)(I9100_MALI_PAGE_SIZE-1U));
  uint32_t pageCount=allocBytes/I9100_MALI_PAGE_SIZE;
  if(pageCount==0U || pageCount>4096U){rep->status=I9100_MALI_V2_ERR_TOO_LARGE;IOLockUnlock(submitLock);return kIOReturnSuccess;}
  IOBufferMemoryDescriptor *desc=IOBufferMemoryDescriptor::withOptions(
   kIODirectionInOut|kIOMemoryPhysicallyContiguous|kIOMapInhibitCache,allocBytes,I9100_MALI_PAGE_SIZE);
  if(!desc || desc->prepare(kIODirectionInOut)!=kIOReturnSuccess){
   if(desc)desc->release();
   rep->status=I9100_MALI_V2_ERR_HW_FAIL;IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  IOByteCount segLen=0;
  addr64_t pa=desc->getPhysicalSegment(0,&segLen);
  if(!pa || pa>0xffffffffULL || segLen<allocBytes){
   desc->complete(kIODirectionInOut);desc->release();
   rep->status=I9100_MALI_V2_ERR_HW_FAIL;IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  uint32_t *pagePas=(uint32_t *)IOMalloc(pageCount*sizeof(uint32_t));
  if(!pagePas){
   desc->complete(kIODirectionInOut);desc->release();
   rep->status=I9100_MALI_V2_ERR_HW_FAIL;IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  for(uint32_t p=0;p<pageCount;p++){
   uint32_t pagePa=(uint32_t)(pa+p*I9100_MALI_PAGE_SIZE);
   pmap_set_cache_attributes((ppnum_t)(pagePa>>12),VM_MEM_COHERENT|VM_MEM_NOT_CACHEABLE|VM_MEM_GUARDED);
   pagePas[p]=pagePa;
  }
  uint32_t gpuVa=v2NextGpuVa;
  uint32_t handle=0;
  int rc=i9100_mali_bo_register(&v2BoTable,&v2Vm,gpuVa,pagePas,pageCount,I9100_MALI_VM_RW_UNCACHED,&handle);
  IOFree(pagePas,pageCount*sizeof(uint32_t));
  if(rc!=I9100_MALI_OK){
   desc->complete(kIODirectionInOut);desc->release();
   rep->status=I9100_MALI_V2_ERR_HW_FAIL;IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  v2NextGpuVa=gpuVa+allocBytes+I9100_MALI_PAGE_SIZE;
  v2BoDescs[slot]=desc;v2BoHandles[slot]=handle;
  v2BoWidths[slot]=req->width;v2BoHeights[slot]=req->height;
  v2BoStrides[slot]=req->stride;v2BoPhys[slot]=(uint32_t)pa;
  rep->status=I9100_MALI_V2_OK;rep->bo_handle=handle;
  rep->stride=req->stride;rep->size_bytes=allocBytes;
 }else{
  int slot=findV2BoSlotLocked(req->bo_handle);
  if(slot<0){rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;IOLockUnlock(submitLock);return kIOReturnSuccess;}
  int freedNow=0;
  int rc=i9100_mali_bo_release(&v2BoTable,&v2Vm,req->bo_handle,&freedNow);
  if(rc!=I9100_MALI_OK){rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;IOLockUnlock(submitLock);return kIOReturnSuccess;}
  if(freedNow && v2BoDescs[slot]){
   v2BoDescs[slot]->complete(kIODirectionInOut);
   v2BoDescs[slot]->release();
   v2BoDescs[slot]=0;v2BoHandles[slot]=0;v2BoWidths[slot]=0;
   v2BoHeights[slot]=0;v2BoStrides[slot]=0;v2BoPhys[slot]=0;
  }
  rep->status=I9100_MALI_V2_OK;rep->bo_handle=req->bo_handle;
 }
 IOLockUnlock(submitLock);
 return kIOReturnSuccess;
}
IOReturn IOS7I9100Mali::handleV2Submit(const i9100_mali_v2_submit_req_t *req,i9100_mali_v2_submit_reply_t *rep)
{
 if(!req || !rep)return kIOReturnBadArgument;
 bzero(rep,sizeof(*rep));
 rep->version=I9100_MALI_ABI_V2_VERSION;
 int vrc=i9100_mali_v2_validate_submit_req(req);
 if(vrc!=I9100_MALI_V2_OK){rep->status=vrc;return kIOReturnSuccess;}
 IOLockLock(submitLock);
 if(!v2Ready){rep->status=I9100_MALI_V2_ERR_HW_FAIL;IOLockUnlock(submitLock);return kIOReturnSuccess;}
 uint64_t nowMs=bridgeNowTicks(this);
 int pmrc=i9100_mali_pm_acquire_job(&v2Pm,nowMs);
 if(pmrc!=I9100_MALI_PM_OK){
  rep->status=(pmrc==I9100_MALI_PM_ERR_QUARANTINED)?I9100_MALI_V2_ERR_QUARANTINED:I9100_MALI_V2_ERR_SUSPENDED;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 int dstSlot=findV2BoSlotLocked(req->dst_bo_handle);
 if(dstSlot<0){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 struct i9100_mali_fb_info fb;
 if(i9100_mali_calc_fb_info(v2BoWidths[dstSlot],v2BoHeights[dstSlot],v2BoStrides[dstSlot],
                            I9100_MALI_PLB_MAX_BLK,&fb)!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_BAD_DIM;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 uint32_t jobHandles[I9100_MALI_MAX_JOB_BOS];
 uint32_t jobCount=0;
 jobHandles[jobCount++]=req->dst_bo_handle;
 for(uint32_t i=0;i<req->quad_count;i++){
  int s=findV2BoSlotLocked(req->quads[i].src_bo_handle);
  if(s<0){
   i9100_mali_pm_release_job(&v2Pm,nowMs);
   rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;
   rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
   IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  if(jobCount<I9100_MALI_MAX_JOB_BOS)jobHandles[jobCount++]=req->quads[i].src_bo_handle;
 }
 if(req->quad_count>0U){
  struct i9100_mali_tex_params tp;
  uint32_t texDesc[16];
  uint32_t rsw[16];
  int s0=findV2BoSlotLocked(req->quads[0].src_bo_handle);
  tp.width=v2BoWidths[s0];tp.height=v2BoHeights[s0];tp.stride=v2BoStrides[s0];
  tp.texel_va=0x0100b400U;tp.filter=I9100_MALI_TEX_FILTER_NEAREST;
  tp.unnorm_coords=0;tp.wrap_s=I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE;tp.wrap_t=I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE;
  (void)i9100_mali_pack_tex_desc_bgra8888(&tp,texDesc);
  (void)i9100_mali_pack_rsw_quad(0x0100b000U,0x0100b200U,0x0100b300U,
                                 req->quads[0].blend_mode!=I9100_MALI_BLEND_SRC_COPY?1U:0U,rsw);
  struct i9100_mali_quad_desc qd;
  bzero(&qd,sizeof(qd));
  {union{float f;uint32_t u;}cx,cy,cw,ch;
   cx.u=u32_to_f32_bits(req->quads[0].dst_rect.x);cy.u=u32_to_f32_bits(req->quads[0].dst_rect.y);
   cw.u=u32_to_f32_bits(req->quads[0].dst_rect.w);ch.u=u32_to_f32_bits(req->quads[0].dst_rect.h);
   qd.dst_x=cx.f;qd.dst_y=cy.f;qd.dst_w=cw.f;qd.dst_h=ch.f;}
  qd.u0=0.0f;qd.v0=0.0f;qd.u1=1.0f;qd.v1=1.0f;qd.rsw_va=0x0100b100U;
  struct i9100_mali_quad_batch_addrs addrs={0x0100a000U,0x0100a100U,0x0100a200U,0x0100a400U,
                                            0x0100a600U,0x0100a800U,0x0100aa00U,0x0100ab00U};
  float *scratch=(float *)IOMalloc(48*sizeof(float)+64*sizeof(uint32_t));
  if(scratch){
   struct i9100_mali_quad_batch_out qout;
   bzero(&qout,sizeof(qout));
   qout.pos_in=scratch;qout.pos_in_cap=24U;
   qout.uv_in=scratch+24;qout.uv_in_cap=24U;
   qout.vs_cmd=(uint32_t *)(scratch+48);qout.vs_cmd_cap=24U;
   qout.plbu_cmd=(uint32_t *)(scratch+48)+24;qout.plbu_cmd_cap=40U;
   (void)i9100_mali_emit_quad_batch(fb.width,fb.height,&qd,1U,&addrs,&qout);
   IOFree(scratch,48*sizeof(float)+64*sizeof(uint32_t));
  }
 }
 uint64_t fenceSeq=0;
 int rc=i9100_mali_job_begin(&v2BoTable,jobHandles,jobCount,&fenceSeq);
 if(rc!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_HW_FAIL;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 uint32_t freedCount=0;
 (void)i9100_mali_job_complete(&v2BoTable,&v2Vm,fenceSeq,0,&freedCount);
 i9100_mali_pm_release_job(&v2Pm,nowMs);
 rep->status=I9100_MALI_V2_OK;
 rep->fence_seq=fenceSeq;
 rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
 IOLockUnlock(submitLock);
 return kIOReturnSuccess;
}
IOReturn IOS7I9100Mali::handleV2QueryFence(const i9100_mali_v2_query_fence_req_t *req,i9100_mali_v2_query_fence_reply_t *rep)
{
 if(!req || !rep)return kIOReturnBadArgument;
 bzero(rep,sizeof(*rep));
 rep->version=I9100_MALI_ABI_V2_VERSION;
 int vrc=i9100_mali_v2_validate_query_fence_req(req);
 if(vrc!=I9100_MALI_V2_OK){rep->status=vrc;return kIOReturnSuccess;}
 IOLockLock(submitLock);
 rep->status=I9100_MALI_V2_OK;
 rep->completed_fence=v2BoTable.completed_fence;
 rep->signaled=(req->fence_seq<=v2BoTable.completed_fence)?1U:0U;
 rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
 rep->quarantined=(v2BoTable.quarantined || i9100_mali_pm_is_quarantined(&v2Pm))?1U:0U;
 rep->error_count=v2Pm.error_count;
 IOLockUnlock(submitLock);
 return kIOReturnSuccess;
}
class IOS7I9100MaliClient : public IOUserClient {
 OSDeclareDefaultStructors(IOS7I9100MaliClient)
public:
 virtual IOReturn clientClose(void){terminate();return kIOReturnSuccess;}
 virtual IOReturn externalMethod(uint32_t selector,IOExternalMethodArguments *args,
   IOExternalMethodDispatch *,OSObject *,void *);
};
OSDefineMetaClassAndStructors(IOS7I9100MaliClient,IOUserClient)
IOReturn IOS7I9100MaliClient::externalMethod(uint32_t selector,IOExternalMethodArguments *a,
 IOExternalMethodDispatch *,OSObject *,void *)
{
 if(!a)return kIOReturnBadArgument;
 IOS7I9100Mali *gpu=OSDynamicCast(IOS7I9100Mali,getProvider());
 if(!gpu)return kIOReturnNotAttached;
 if(selector==I9100_MALI_SELECTOR_V1_LEGACY){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_request) ||
     a->structureOutputSize!=sizeof(i9100_mali_reply))return kIOReturnBadArgument;
  i9100_mali_request request;memcpy(&request,a->structureInput,sizeof(request));
  if(!i9100_mali_request_valid(&request))return kIOReturnBadArgument;
  return gpu->draw(&request,(i9100_mali_reply *)a->structureOutput);
 }
 if(!gpu->isV2Enabled())return kIOReturnUnsupported;
 if(selector==I9100_MALI_SELECTOR_BO_OP){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_v2_bo_req_t) ||
     a->structureOutputSize!=sizeof(i9100_mali_v2_bo_reply_t))return kIOReturnBadArgument;
  return gpu->handleV2BoOp((const i9100_mali_v2_bo_req_t *)a->structureInput,
                           (i9100_mali_v2_bo_reply_t *)a->structureOutput);
 }
 if(selector==I9100_MALI_SELECTOR_SUBMIT_BATCH){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_v2_submit_req_t) ||
     a->structureOutputSize!=sizeof(i9100_mali_v2_submit_reply_t))return kIOReturnBadArgument;
  return gpu->handleV2Submit((const i9100_mali_v2_submit_req_t *)a->structureInput,
                             (i9100_mali_v2_submit_reply_t *)a->structureOutput);
 }
 if(selector==I9100_MALI_SELECTOR_QUERY_FENCE){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_v2_query_fence_req_t) ||
     a->structureOutputSize!=sizeof(i9100_mali_v2_query_fence_reply_t))return kIOReturnBadArgument;
  return gpu->handleV2QueryFence((const i9100_mali_v2_query_fence_req_t *)a->structureInput,
                                 (i9100_mali_v2_query_fence_reply_t *)a->structureOutput);
 }
 return kIOReturnUnsupported;
}
IOReturn IOS7I9100Mali::newUserClient(task_t task,void *security,UInt32 type,
 OSDictionary *properties,IOUserClient **handler)
{
 if(!task || !handler || type)return kIOReturnBadArgument;
 *handler=0;
 IOS7I9100MaliClient *client=new IOS7I9100MaliClient;
 if(!client)return kIOReturnNoMemory;
 if(!client->initWithTask(task,security,type,properties)){client->release();return kIOReturnError;}
 if(!client->attach(this)){client->release();return kIOReturnError;}
 if(!client->start(this)){client->detach(this);client->release();return kIOReturnError;}
 *handler=client;return kIOReturnSuccess;
}
void ios7i9100_register_mali(IOService *platform)
{
 IOS7I9100Mali *gpu=new IOS7I9100Mali;
 if(gpu && (!gpu->init() || !gpu->attach(platform) || !gpu->start(platform)))gpu->release();
}
#endif
