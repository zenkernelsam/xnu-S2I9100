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
#include "i9100_mali_shaders.h"
#include "i9100_mali_quad.h"
#include "i9100_mali_f32int.h"
#include "i9100_mali_user_v2.h"
#include "i9100_mali_user_v3.h"
#include "i9100_mali_display_bridge.h"
#include "i9100_mali_zerocopy_wb.h"
#include "i9100_mali_watchdog.h"
#include "IOS7LeoDisplayBackend.h"
#include "i9100_power.h"
extern "C" {
#include <kern/clock.h>
#include <vm/pmap.h>
#include <machine/machine_routines.h>
/* Built-in board driver; this ARM internal is deliberately not a public KPI. */
vm_offset_t pmap_pte(pmap_t,vm_offset_t);
void pmap_set_cache_attributes(ppnum_t,unsigned int);
void clean_dcache_region(vm_offset_t,vm_size_t);
}
extern "C" void _disable_preemption(void);
extern "C" void _enable_preemption(void);
extern "C" unsigned ios7i9100_display_refresh_blocked(void);

class IOS7I9100Mali : public IOService {
 OSDeclareDefaultStructors(IOS7I9100Mali)
 IOMemoryDescriptor *device[4]; IOMemoryMap *mapping[4];
 volatile uint8_t *regs[4];
 IOBufferMemoryDescriptor *arena;
 IOWorkLoop *loop; IOTimerEventSource *timer;
 i9100_power_hw pmic;
 IOLock *submitLock; bool usable; unsigned submissions;
 unsigned activeClients;
 bool v2Enabled; bool v2Ready;
 IOBufferMemoryDescriptor *v2PageTableArena;
 IOBufferMemoryDescriptor *v2CmdArena;
 uint32_t v2CmdArenaPa;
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
 uint32_t v2BoGpuVas[I9100_MALI_MAX_BOS];
 uint32_t v2BoSurfaceIds[I9100_MALI_MAX_BOS];
 uint32_t v2BoAllocBytes[I9100_MALI_MAX_BOS];
 bool v2BoImported[I9100_MALI_MAX_BOS];
 bool v2BoScanoutNc[I9100_MALI_MAX_BOS];
 uint32_t v2BoImportRefs[I9100_MALI_MAX_BOS];
 uint32_t v2BoTexOffsets[I9100_MALI_MAX_BOS];
 IOMemoryDescriptor *v2BoSrcDescs[I9100_MALI_MAX_BOS];
 uint32_t v2BoSrcCopyBytes[I9100_MALI_MAX_BOS];
 uint32_t v2BoSrcInPageOff[I9100_MALI_MAX_BOS];
 uint32_t v2BoSrcPageCount[I9100_MALI_MAX_BOS];
 uint32_t *v2BoSrcPagePas[I9100_MALI_MAX_BOS];
 uint32_t v2NextGpuVa;
 bool v2FimdFbMapped;
 uint32_t v2FimdFbPa[2];
 void *v2FimdFbKva[2];
 IOBufferMemoryDescriptor *v2FimdFb1Desc;
 uint32_t v2FimdBackIdx;
 bool v2FimdDoubleBuf;
 struct i9100_mali_zc_state v2ZcState;
 struct i9100_mali_watchdog v2Wd;
 static mali_wd_u32_t wdRead32(void *c, mali_wd_u32_t off) { return read(c, I9100_MALI_GPU, off); }
 static void wdWrite32(void *c, mali_wd_u32_t off, mali_wd_u32_t val) { write(c, I9100_MALI_GPU, off, val); }
 static void wdDelayUs(void *c, mali_wd_u32_t us) { delay(c, us); }
 static void wdBarrier(void *c) { barrier(c); }
 bool bootRunDone;
 struct i9100_mali_v2_warm_state v2Warm;
 static const uint32_t kV3MaxShaders = 64U;
 i9100_mali_v3_shader_info_t v3Shaders[64];
 uint32_t v3ShaderCount;
 uint32_t v3NextShaderId;
 i9100_mali_v3_bo_info_t v3ScratchBos[I9100_MALI_MAX_BOS];
 i9100_mali_v3_emit_out_t v3ScratchEmit;
 uint32_t v3SubmitCount;
 uint32_t v3SubmitOkCount;
 uint32_t v3SubmitFailCount;
 int32_t v3LastHwErr;
 uint32_t v3ShaderCreateCount;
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
 static void bridgeRegisterFenceHooks(ios7i9100_mali_fence_wait_fn,
                                      ios7i9100_mali_quarantine_fn,
                                      ios7i9100_display_release_fn);
 static void bridgeOnDisplayRelease(uint32_t surfaceId,uint64_t releaseFence);
 static void tick(OSObject *,IOTimerEventSource *);
 void run(void);
 void initV2Locked(void);
 uint32_t allocV2GpuVaLocked(uint32_t allocBytes);
 int findV2BoSlotLocked(uint32_t handle) const;
 bool isV2BoLiveLocked(uint32_t handle) const;
 void reapDeadV2BoSlotsLocked(void);
 void cleanV2BoDcacheLocked(int slot);
public:
 virtual bool init(void);
 virtual bool start(IOService *);
 virtual void free(void);
 virtual IOReturn newUserClient(task_t,void *,UInt32,OSDictionary *,IOUserClient **);
 IOReturn draw(const i9100_mali_request *,i9100_mali_reply *);
 bool isV2Enabled(void) const { return v2Enabled; }
 void handleClientClose(void);
 IOReturn handleV2BoOp(const i9100_mali_v2_bo_req_t *,i9100_mali_v2_bo_reply_t *);
 IOReturn handleV2Submit(const i9100_mali_v2_submit_req_t *,i9100_mali_v2_submit_reply_t *);
 IOReturn handleV2QueryFence(const i9100_mali_v2_query_fence_req_t *,i9100_mali_v2_query_fence_reply_t *);
 IOReturn handleV2BindScanout(const i9100_mali_v2_bind_scanout_req_t *,i9100_mali_v2_bind_scanout_reply_t *);
 IOReturn handleV2GlProbe(const i9100_mali_v2_gl_probe_req_t *,i9100_mali_v2_gl_probe_reply_t *);
 IOReturn handleV2GeomDiag(const i9100_mali_v2_geom_diag_req_t *,i9100_mali_v2_geom_diag_reply_t *);
 IOReturn handleV2BoUpload(const i9100_mali_v2_bo_upload_req_t *,i9100_mali_v2_bo_upload_reply_t *);
 IOReturn handleV2DropDiag(const i9100_mali_v2_drop_diag_req_t *,i9100_mali_v2_drop_diag_reply_t *);
 IOReturn handleV3CreateShader(const i9100_mali_v3_shader_req_t *,i9100_mali_v3_shader_reply_t *);
 IOReturn handleV3Submit3D(const i9100_mali_v3_submit_3d_req_t *,i9100_mali_v3_submit_3d_reply_t *);
 int scalePresentToFimd(uint32_t srcPhys,uint32_t srcW,uint32_t srcH,uint32_t srcStride,
                        uint32_t *outFbPhys,void **outFbKva);
 void onDisplayBlank(void);
};
OSDefineMetaClassAndStructors(IOS7I9100Mali,IOService)
static IOS7I9100Mali *gI9100MaliInstance=0;
bool IOS7I9100Mali::init(void)
{
 if(!IOService::init())return false;
 bzero(device,sizeof(device));bzero(mapping,sizeof(mapping));bzero(regs,sizeof(regs));
 bzero(&pmic,sizeof(pmic));arena=0;loop=0;timer=0;usable=false;submissions=0;activeClients=0;
 v2Enabled=false;v2Ready=false;v2PageTableArena=0;v2CmdArena=0;v2CmdArenaPa=0;v2NextGpuVa=0x02000000U;
 v2FimdFbMapped=false;v2FimdFbPa[0]=0U;v2FimdFbPa[1]=0U;v2FimdFbKva[0]=0;v2FimdFbKva[1]=0;
 v2FimdFb1Desc=0;v2FimdBackIdx=0U;v2FimdDoubleBuf=false;
 i9100_mali_zc_init(&v2ZcState,0U);
 {
  struct i9100_mali_wd_io wdio={this,wdRead32,wdWrite32,wdDelayUs,wdBarrier};
  (void)i9100_mali_wd_init(&v2Wd,&wdio,0);
 }
 bootRunDone=false;
 bzero(&v2Warm,sizeof(v2Warm));
 bzero(v3Shaders,sizeof(v3Shaders));v3ShaderCount=0U;v3NextShaderId=1U;
 bzero(v3ScratchBos,sizeof(v3ScratchBos));bzero(&v3ScratchEmit,sizeof(v3ScratchEmit));
 v3SubmitCount=0U;v3SubmitOkCount=0U;v3SubmitFailCount=0U;
 v3LastHwErr=0;v3ShaderCreateCount=0U;
 bzero(&v2Vm,sizeof(v2Vm));bzero(&v2BoTable,sizeof(v2BoTable));
 bzero(&v2Pm,sizeof(v2Pm));bzero(&v2Bridge,sizeof(v2Bridge));
 bzero(v2BoDescs,sizeof(v2BoDescs));bzero(v2BoHandles,sizeof(v2BoHandles));
 bzero(v2BoWidths,sizeof(v2BoWidths));bzero(v2BoHeights,sizeof(v2BoHeights));
 bzero(v2BoStrides,sizeof(v2BoStrides));bzero(v2BoPhys,sizeof(v2BoPhys));
 bzero(v2BoGpuVas,sizeof(v2BoGpuVas));bzero(v2BoSurfaceIds,sizeof(v2BoSurfaceIds));
 bzero(v2BoAllocBytes,sizeof(v2BoAllocBytes));
 bzero(v2BoImported,sizeof(v2BoImported));
 bzero(v2BoScanoutNc,sizeof(v2BoScanoutNc));
 bzero(v2BoImportRefs,sizeof(v2BoImportRefs));
 bzero(v2BoTexOffsets,sizeof(v2BoTexOffsets));
 bzero(v2BoSrcDescs,sizeof(v2BoSrcDescs));
 bzero(v2BoSrcCopyBytes,sizeof(v2BoSrcCopyBytes));
 bzero(v2BoSrcInPageOff,sizeof(v2BoSrcInPageOff));
 bzero(v2BoSrcPageCount,sizeof(v2BoSrcPageCount));
 bzero(v2BoSrcPagePas,sizeof(v2BoSrcPagePas));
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
uint32_t IOS7I9100Mali::allocV2GpuVaLocked(uint32_t allocBytes)
{
 const uint32_t kVaBase=0x02000000U;
 const uint32_t kVaLimit=0x09800000U; /* 30 PT slots * 4 MiB = 120 MiB (slot 38 reserved for FIMD FB) */
 uint32_t span=allocBytes+I9100_MALI_PAGE_SIZE;
 if(v2NextGpuVa+span<=kVaLimit){
  uint32_t va=v2NextGpuVa;
  v2NextGpuVa=va+span;
  return va;
 }
 uint32_t cand=kVaBase;
 for(unsigned pass=0;pass<I9100_MALI_MAX_BOS+1U;pass++){
  bool conflict=false;
  for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
   if(!v2BoHandles[i] || !v2BoGpuVas[i] || !v2BoAllocBytes[i])continue;
   uint32_t s=v2BoGpuVas[i];
   uint32_t e=s+v2BoAllocBytes[i]+I9100_MALI_PAGE_SIZE;
   if(cand<e && (cand+span)>s){
    cand=e;
    conflict=true;
   }
  }
  if(!conflict)break;
 }
 if(cand+span>kVaLimit)return 0U;
 return cand;
}
int IOS7I9100Mali::findV2BoSlotLocked(uint32_t handle) const
{
 if(!handle)return -1;
 for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
  if(v2BoHandles[i]==handle && (v2BoDescs[i] || v2BoImported[i]))return (int)i;
 }
 return -1;
}
bool IOS7I9100Mali::isV2BoLiveLocked(uint32_t handle) const
{
 if(!handle)return false;
 for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
  const struct i9100_mali_bo_entry *bo=&v2BoTable.bos[i];
  if(bo->in_use && bo->handle==handle)
   return (!bo->user_released && !bo->quarantined);
 }
 return false;
}
/* Wave 118C: Track last presented scanout BO slot so partial dirty-rect redraws on
 * the alternate double-buffer swapchain BO reload from the latest presented frame
 * instead of the alternate buffer's stale pixels (eliminates ping-pong flicker). */
static int g_v2_last_presented_slot = -1;
static int g_v2_last_rendered_slot  = -1;

void IOS7I9100Mali::reapDeadV2BoSlotsLocked(void)
{
 for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
  uint32_t h=v2BoHandles[i];
  if(!h)continue;
  bool inTable=false;
  for(unsigned j=0;j<I9100_MALI_MAX_BOS;j++){
   if(v2BoTable.bos[j].in_use && v2BoTable.bos[j].handle==h){
    inTable=true;
    break;
   }
  }
  if(!inTable){
   if((int)i==g_v2_last_presented_slot)g_v2_last_presented_slot=-1;
   if((int)i==g_v2_last_rendered_slot)g_v2_last_rendered_slot=-1;
   if(v2BoDescs[i]){
    v2BoDescs[i]->complete(kIODirectionInOut);
    v2BoDescs[i]->release();
    v2BoDescs[i]=0;
   }
   if(v2BoSrcDescs[i]){
    v2BoSrcDescs[i]->complete(kIODirectionInOut);
    v2BoSrcDescs[i]->release();
    v2BoSrcDescs[i]=0;
   }
   if(v2BoSrcPagePas[i]){
    IOFree(v2BoSrcPagePas[i],v2BoSrcPageCount[i]*sizeof(uint32_t));
    v2BoSrcPagePas[i]=0;
   }
   v2BoSrcPageCount[i]=0;v2BoSrcInPageOff[i]=0;v2BoSrcCopyBytes[i]=0;
   v2BoHandles[i]=0;v2BoWidths[i]=0;v2BoHeights[i]=0;
   v2BoStrides[i]=0;v2BoPhys[i]=0;v2BoGpuVas[i]=0;
   v2BoTexOffsets[i]=0;
   v2BoSurfaceIds[i]=0;v2BoAllocBytes[i]=0;
   v2BoImported[i]=false;v2BoScanoutNc[i]=false;
   v2BoImportRefs[i]=0;
  }
 }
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
 unsigned glShim=0;
 PE_parse_boot_argn("mali_gl_shim",&glShim,sizeof(glShim));
 v2Enabled=(v2==1U || glShim==1U);
 unsigned mali267=0;
 PE_parse_boot_argn("i9100mali267",&mali267,sizeof(mali267));
 i9100_mali_267_enabled=(mali267==1U)?1U:0U;
#ifndef I9100_MALI_ZC_FB_DEFAULT
#define I9100_MALI_ZC_FB_DEFAULT 0U
#endif
 unsigned maliZcFb=I9100_MALI_ZC_FB_DEFAULT;
 PE_parse_boot_argn("i9100_mali_zc_fb",&maliZcFb,sizeof(maliZcFb));
 i9100_mali_zc_init(&v2ZcState,(maliZcFb==1U)?1U:0U);
 setName("IOS7I9100Mali");
 setProperty("GPUModel","ARM Mali-400 MP4");
 setProperty("DriverStage","bounded userspace16x16 draws + boot4PP test; no iOS GL backend");
 setProperty("MaliV2Enabled",v2Enabled);
 setProperty("Mali267Enabled",i9100_mali_267_enabled!=0U);
 setProperty("MaliZeroCopyFbEnabled",v2ZcState.enabled!=0U);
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
{
 IOS7I9100Mali *self=(IOS7I9100Mali *)owner;
 if(!self->bootRunDone){self->bootRunDone=true;self->run();}
}
/* Wave 120A: Zero-overhead 60 Hz GPU Blackbox Flight Recorder (64 frames x 64 B = 4 KiB).
 * Exported as _i9100_gpu_flight_ring for instant forensic readout over COM12 without slow frame2. */
#define I9100_GPU_FLIGHT_CAP 64U
struct i9100_gpu_flight_entry {
 uint32_t seq;
 uint32_t ts_us;
 uint32_t surface_id;
 uint32_t fb_pa;
 uint32_t sub_delta;
 uint32_t bnd_delta;
 uint32_t quad_delta;
 uint32_t copy_us;
 uint32_t mali_exec_us; /* Wave 121A: Mali 4xPP hardware spin-wait us accumulated in this frame */
 uint32_t flags;
 uint32_t top_hash;
 uint32_t bot_hash;
 uint16_t srch_luma;
 uint16_t lock_luma;
 uint16_t bat_luma;
 uint16_t knob_luma;
 uint16_t text_luma;
 uint16_t reserved;
 uint32_t last_dst_bo;
 uint32_t last_flags;
};
struct i9100_gpu_flight_ring {
 uint32_t magic;              /* 0x47464C52 ("GFLR") */
 uint32_t version;            /* 2 (Wave 121A: mali_exec_us latency replacing dead I80 fields) */
 uint32_t head;               /* total frames recorded (index = head & 63) */
 uint32_t mali_exec_us_max;   /* max single Mali 4xPP exec spin-wait in us */
 uint32_t submit_lock_us_max; /* max submitLock hold time in us */
 uint32_t warm_hits;          /* total warm Mali jobs */
 uint32_t cold_hits;          /* total cold power-up Mali jobs */
 uint32_t idle_offs;          /* total idle auto-powerdown cycles */
 struct i9100_gpu_flight_entry entries[I9100_GPU_FLIGHT_CAP];
};
extern "C" volatile struct i9100_gpu_flight_ring i9100_gpu_flight_ring = {
 0x47464C52U, 2U, 0U, 0U, 0U, 0U, 0U, 0U, {}
};
extern "C" volatile struct i9100_mali_v2_drop_diag_req i9100_mali_drop_diag = {};
static volatile uint32_t g_drop_diag_reports = 0U;
static volatile uint32_t g_flight_quad_total = 0U;
static volatile uint32_t g_flight_mali_exec_us_total = 0U;
static volatile uint32_t g_flight_prev_exec_us = 0U;
static volatile uint32_t g_flight_last_dst_bo = 0U;
static volatile uint32_t g_flight_last_batch_flags = 0U;
static volatile uint32_t g_flight_prev_sub = 0U;
static volatile uint32_t g_flight_prev_bnd = 0U;
static volatile uint32_t g_flight_prev_quad = 0U;

static uint32_t flight_row_hash_and_luma(const uint8_t *row,
                                         uint32_t x0, uint32_t x1, uint16_t *out_luma)
{
 uint32_t sum = 0U, cnt = 0U;
 for (uint32_t x = x0; x < x1; x++) {
  const uint8_t *p = row + x * 4U;
  sum += (uint32_t)p[0] + (uint32_t)p[1] + (uint32_t)p[2];
  cnt += 3U;
 }
 if (out_luma) *out_luma = cnt ? (uint16_t)((sum * 10U) / cnt) : 0U;
 return sum;
}

extern "C" void ios7i9100_gpu_flight_record(uint32_t surface_id, uint32_t fb_pa,
                                            const uint8_t *fb_kva, uint32_t copy_us,
                                            uint32_t flags)
{
 uint32_t idx = i9100_gpu_flight_ring.head & (I9100_GPU_FLIGHT_CAP - 1U);
 struct i9100_gpu_flight_entry e;
 bzero(&e, sizeof(e));
 e.seq = i9100_gpu_flight_ring.head + 1U;
 e.ts_us = (uint32_t)(ios7i9100_display_timebase() / 24ULL);
 e.surface_id = surface_id;
 e.fb_pa = fb_pa;
 uint32_t cur_sub = i9100_mali_gl_shim_diag.submit_ok;
 uint32_t cur_bnd = i9100_mali_gl_shim_diag.bind_ok;
 uint32_t cur_quad = g_flight_quad_total;
 uint32_t cur_exec = g_flight_mali_exec_us_total;
 e.sub_delta = cur_sub - g_flight_prev_sub;
 e.bnd_delta = cur_bnd - g_flight_prev_bnd;
 e.quad_delta = cur_quad - g_flight_prev_quad;
 e.mali_exec_us = cur_exec - g_flight_prev_exec_us;
 g_flight_prev_sub = cur_sub;
 g_flight_prev_bnd = cur_bnd;
 g_flight_prev_quad = cur_quad;
 g_flight_prev_exec_us = cur_exec;
 e.copy_us = copy_us;
 e.flags = flags;
 e.last_dst_bo = g_flight_last_dst_bo;
 e.last_flags = g_flight_last_batch_flags;
 if (fb_kva) {
  const uint8_t *r_top = fb_kva + 12U * 1920U;
  const uint8_t *r_bot = fb_kva + 735U * 1920U;
  uint32_t ht = 2166136261U, hb = 2166136261U;
  const uint32_t *wt = (const uint32_t *)r_top;
  const uint32_t *wb = (const uint32_t *)r_bot;
  for (uint32_t x = 0U; x < 480U; x += 2U) {
   ht = (ht ^ wt[x]) * 16777619U;
   hb = (hb ^ wb[x]) * 16777619U;
  }
  e.top_hash = ht;
  e.bot_hash = hb;
  (void)flight_row_hash_and_luma(r_top, 5U, 115U, &e.srch_luma);
  (void)flight_row_hash_and_luma(r_top, 225U, 255U, &e.lock_luma);
  (void)flight_row_hash_and_luma(r_top, 435U, 475U, &e.bat_luma);
  (void)flight_row_hash_and_luma(r_bot, 65U, 130U, &e.knob_luma);
  (void)flight_row_hash_and_luma(r_bot, 160U, 360U, &e.text_luma);
 }
 volatile uint32_t *dst = (volatile uint32_t *)&i9100_gpu_flight_ring.entries[idx];
 const uint32_t *src = (const uint32_t *)&e;
 for (uint32_t w = 0U; w < sizeof(e) / 4U; w++) dst[w] = src[w];
 __asm__ volatile("dsb sy" ::: "memory");
 i9100_gpu_flight_ring.head = e.seq;
}

/* Wave 120C: Synchronous Mali warm power-down on display blank (replaces racy
 * off-workloop 500ms IOTimerEventSource idlePowerDownTick that caused intermittent
 * 15s hardware WDT resets to Download Mode after sleep). */
void IOS7I9100Mali::onDisplayBlank(void)
{
 if(!submitLock)return;
 if(ml_at_interrupt_context() || !ml_get_interrupts_enabled())return;
 IOLockLock(submitLock);
 if(v2Warm.powered){
  i9100_mali_io io={this,read,write,delay,barrier,pmicRead,pmicWrite};
  uint32_t sbFail=0U;
  (void)i9100_mali_v2_power_down(&io,&v2Warm,&sbFail);
  i9100_gpu_flight_ring.idle_offs++;
  if(sbFail)v2BoTable.quarantined=1U;
 }
 IOLockUnlock(submitLock);
}
extern "C" void ios7i9100_mali_on_display_blank(void)
{
 if(gI9100MaliInstance)gI9100MaliInstance->onDisplayBlank();
}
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
 setProperty("ClockMHz",(unsigned long long)i9100_mali_observation.clock_mhz,32);
 IOLog("I9100 Mali GPU31 phase=%u error=%d restore=%u clk=%uMHz GP=%08x PP=%08x cores=%x verified=%u/4096 guards=%u vertices=%u triangles=%u trial=%u textures=%u blends=%u rendered=%x\n",
  i9100_mali_observation.phase,error,i9100_mali_observation.restore,
  i9100_mali_observation.clock_mhz,
  i9100_mali_observation.gp_version,i9100_mali_observation.pp_version,
  i9100_mali_observation.pp_mask,i9100_mali_observation.pixels,i9100_mali_observation.guard,
  i9100_mali_observation.vertices,i9100_mali_observation.triangles,i9100_mali_observation.trial,
  i9100_mali_observation.textures,i9100_mali_observation.blends,i9100_mali_observation.render_mask);
 if(usable && v2Enabled)initV2Locked();
 IOLockUnlock(submitLock);
}
#define V2_CMD_ARENA_VA     0x01000000U
#define V2_FIMD_FB0_VA      0x09800000U /* PT slot 38 [0..374]: FB0 = i9100_fb_physical */
#define V2_FIMD_FB1_VA      0x09A00000U /* PT slot 38 [512..886]: FB1 = double-buffered back FB */
#define V2_CMD_ARENA_BYTES  0x00080000U /* 512 KiB (128 pages) */
#define V2_OFF_CLEAR_RSW    0x00000U
#define V2_OFF_CLEAR_SHADER 0x00040U
#define V2_OFF_VS_UV_SHADER 0x00080U
#define V2_OFF_FS_TEX_SHADER 0x000C0U
#define V2_OFF_UNIF_ZERO    0x00100U
#define V2_OFF_ATTR_IN      0x00140U
#define V2_OFF_ATTR_OUT     0x00160U
#define V2_OFF_TEX_LIST     0x00200U
/* Wave 73B: 32 quads * 64B = 2 KiB each; place in unused tail [0x70000..0x71800) < 0x80000. */
#define V2_OFF_TEX_DESCS    0x70000U
#define V2_OFF_QUAD_RSWS    0x71000U
/* Wave 117A-r3: 33 quads * 192B (64B-aligned, 12 verts) = 6336 B -> 8 KiB each in [0x72000..0x7A000) < 0x80000. */
#define V2_OFF_POS_IN       0x72000U /* 8 KiB */
#define V2_OFF_UV_IN        0x74000U /* 8 KiB */
#define V2_OFF_POS_OUT      0x76000U /* 8 KiB */
#define V2_OFF_UV_OUT       0x78000U /* 8 KiB */
#define V2_OFF_VS_CMD       0x05000U /* 512 B */
#define V2_OFF_PLBU_CMD     0x05200U /* 3.5 KiB */
#define V2_OFF_PP_STREAMS   0x06000U /* 64 KiB: up to 720x1200 4-PP Hilbert */
#define V2_OFF_GP_STREAM    0x16000U /* 16 KiB: up to 512 PLB ptrs */
#define V2_OFF_GP_HEAP      0x1A000U /* 64 KiB */
#define V2_OFF_PP_STACK0    0x2A000U /* 4 * 4 KiB = 16 KiB */
#define V2_OFF_PLB_BASE     0x2E000U /* 256 KiB: 512 * 512B (ends at 0x6E000 < 0x80000) */
/* Track A: Dedicated V3 3D scratch in unused [0x7A000..0x80000) tail of v2CmdArena */
#define V3_OFF_RSW          0x7A000U /* 64 B (64B-aligned) */
#define V3_OFF_TEX_LIST     0x7A040U /* 64 B (64B-aligned) */
#define V3_OFF_TEX_DESCS    0x7A100U /* 4 * 64 B = 256 B */
#define V3_OFF_ATTR_IN      0x7A200U /* 64 B */
#define V3_OFF_ATTR_OUT     0x7A240U /* 64 B */
#define V3_OFF_POS_OUT      0x7B000U /* 8 KiB (512 verts * 16 B, 64B-aligned) */
#define V3_OFF_VARYING_OUT  0x7D000U /* 12 KiB (768 verts * 16 B, 64B-aligned) */
#define V3_MAX_SCRATCH_VERTS 512U

void IOS7I9100Mali::initV2Locked(void)
{
 const unsigned kPtSlots=I9100_MALI_MAX_PT_SLOTS;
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
 volatile uint32_t *ptCpus[I9100_MALI_MAX_PT_SLOTS];
 uint32_t ptPas[I9100_MALI_MAX_PT_SLOTS];
 for(unsigned i=0;i<kPtSlots;i++){
  ptCpus[i]=(volatile uint32_t *)(base+(1U+i)*I9100_MALI_PAGE_SIZE);
  ptPas[i]=(uint32_t)(pa+(1U+i)*I9100_MALI_PAGE_SIZE);
 }
 if(i9100_mali_vm_init(&v2Vm,(volatile uint32_t *)base,(uint32_t)pa,ptCpus,ptPas,kPtSlots)!=I9100_MALI_OK)return;
 v2CmdArena=IOBufferMemoryDescriptor::withOptions(
  kIODirectionInOut|kIOMemoryPhysicallyContiguous|kIOMapInhibitCache,
  V2_CMD_ARENA_BYTES,I9100_MALI_PAGE_SIZE);
 if(!v2CmdArena || v2CmdArena->prepare(kIODirectionInOut)!=kIOReturnSuccess)return;
 IOByteCount cmdBytes=0;
 addr64_t cmdPa=v2CmdArena->getPhysicalSegment(0,&cmdBytes);
 uint8_t *cmdBase=(uint8_t *)v2CmdArena->getBytesNoCopy();
 if(!cmdBase || !cmdPa || cmdPa>0xffffffffULL || cmdBytes<V2_CMD_ARENA_BYTES)return;
 bzero(cmdBase,V2_CMD_ARENA_BYTES);
 uint32_t cmdPageCount=V2_CMD_ARENA_BYTES/I9100_MALI_PAGE_SIZE;
 uint32_t *cmdPagePas=(uint32_t *)IOMalloc(cmdPageCount*sizeof(uint32_t));
 if(!cmdPagePas)return;
 for(uint32_t p=0;p<cmdPageCount;p++){
  uint32_t pPa=(uint32_t)(cmdPa+(uint64_t)p*I9100_MALI_PAGE_SIZE);
  pmap_set_cache_attributes((ppnum_t)(pPa>>12),VM_MEM_COHERENT|VM_MEM_NOT_CACHEABLE|VM_MEM_GUARDED);
  cmdPagePas[p]=pPa;
 }
 int mrc=i9100_mali_vm_map_pages(&v2Vm,V2_CMD_ARENA_VA,cmdPagePas,cmdPageCount,I9100_MALI_VM_RW_UNCACHED);
 IOFree(cmdPagePas,cmdPageCount*sizeof(uint32_t));
 if(mrc!=I9100_MALI_OK)return;
 v2CmdArenaPa=(uint32_t)cmdPa;
 /* Populate static shaders and clear RSW into v2CmdArena */
 static const uint32_t kClearShader[8]={0x00020425U,0x0000000cU,0x01e007cfU,0xb0000000U,0x000005f5U,0U,0U,0U};
 memcpy(cmdBase+V2_OFF_CLEAR_SHADER,kClearShader,sizeof(kClearShader));
 memcpy(cmdBase+V2_OFF_VS_UV_SHADER,gpu30_vs_uv,sizeof(gpu30_vs_uv));
 memcpy(cmdBase+V2_OFF_FS_TEX_SHADER,gpu30_fs_texture,sizeof(gpu30_fs_texture));
 (void)i9100_mali_pack_rsw_clear(V2_CMD_ARENA_VA+V2_OFF_CLEAR_SHADER,(uint32_t *)(cmdBase+V2_OFF_CLEAR_RSW));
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
  bcfg.register_fence_hooks=bridgeRegisterFenceHooks;
  gI9100MaliInstance=this;
  if(i9100_mali_bridge_init(&v2Bridge,&bcfg)==I9100_MALI_BRIDGE_OK)bridgeReady=1U;
 }
 v2Ready=true;
 setProperty("MaliV2Ready",true);
 setProperty("MaliV2DisplayBridge",bridgeReady!=0U);
 IOLog("I9100 Mali v2 ready pt_slots=%u display_bridge=%u\n",kPtSlots,bridgeReady);
}
void IOS7I9100Mali::bridgeRegisterFenceHooks(ios7i9100_mali_fence_wait_fn waitFn,
                                             ios7i9100_mali_quarantine_fn quarantineFn,
                                             ios7i9100_display_release_fn releaseFn)
{
 ios7i9100_display_register_fence_hooks(waitFn,quarantineFn,
                                        releaseFn?bridgeOnDisplayRelease:0);
}
void IOS7I9100Mali::bridgeOnDisplayRelease(uint32_t surfaceId,uint64_t releaseFence)
{
 IOS7I9100Mali *self=gI9100MaliInstance;
 if(!self || !self->submitLock)return;
 IOLockLock(self->submitLock);
 if(self->v2Bridge.initialized){
  i9100_mali_bridge_on_display_release(surfaceId,releaseFence);
  /* Wave 120D: Immediately reap any BOs unmapped by bridge release so stale
   * v2BoGpuVas/v2BoPhys/g_v2_last_presented_slot can NEVER cause PP MMU faults! */
  self->reapDeadV2BoSlotsLocked();
 }
 IOLockUnlock(self->submitLock);
}
void IOS7I9100Mali::handleClientClose(void)
{
 if(!submitLock)return;
 IOLockLock(submitLock);
 if(activeClients>0U)activeClients--;
 if(activeClients==0U){
  if(v2Warm.powered){
   i9100_mali_io io={this,read,write,delay,barrier,pmicRead,pmicWrite};
   uint32_t sbFail=0U;
   (void)i9100_mali_v2_power_down(&io,&v2Warm,&sbFail);
   if(sbFail)v2BoTable.quarantined=1U;
  }
  if(v2Bridge.initialized)(void)i9100_mali_bridge_release_all_scanout(&v2Bridge);
  /* Wave 74B: Release lingering BOs & unmap Mali MMU when last client exits. */
  if(!v2BoTable.quarantined && !i9100_mali_pm_is_quarantined(&v2Pm)){
   for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
    if(!v2BoHandles[i])continue;
    int freedNow=0;
    if(i9100_mali_bo_release(&v2BoTable,&v2Vm,v2BoHandles[i],&freedNow)==I9100_MALI_OK && freedNow){
     if(v2BoDescs[i]){
      v2BoDescs[i]->complete(kIODirectionInOut);
      v2BoDescs[i]->release();
      v2BoDescs[i]=0;
     }
     if(v2BoSrcDescs[i]){
      v2BoSrcDescs[i]->complete(kIODirectionInOut);
      v2BoSrcDescs[i]->release();
      v2BoSrcDescs[i]=0;
     }
     if(v2BoSrcPagePas[i]){
      IOFree(v2BoSrcPagePas[i],v2BoSrcPageCount[i]*sizeof(uint32_t));
      v2BoSrcPagePas[i]=0;
     }
     v2BoSrcPageCount[i]=0;v2BoSrcInPageOff[i]=0;v2BoSrcCopyBytes[i]=0;
     v2BoHandles[i]=0;v2BoWidths[i]=0;v2BoHeights[i]=0;
     v2BoStrides[i]=0;v2BoPhys[i]=0;v2BoGpuVas[i]=0;
     v2BoSurfaceIds[i]=0;v2BoAllocBytes[i]=0;
     v2BoImported[i]=false;v2BoScanoutNc[i]=false;
     v2BoImportRefs[i]=0;v2BoTexOffsets[i]=0;
    }
   }
  }
 }
 IOLockUnlock(submitLock);
}
void IOS7I9100Mali::free(void)
{
 if(gI9100MaliInstance==this)gI9100MaliInstance=0;
 if(v2Bridge.initialized)i9100_mali_bridge_detach(&v2Bridge);
 if(!v2BoTable.quarantined && !i9100_mali_pm_is_quarantined(&v2Pm)){
  for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
   if(v2BoDescs[i]){
    v2BoDescs[i]->complete(kIODirectionInOut);
    v2BoDescs[i]->release();
    v2BoDescs[i]=0;
   }
   if(v2BoSrcDescs[i]){
    v2BoSrcDescs[i]->complete(kIODirectionInOut);
    v2BoSrcDescs[i]->release();
    v2BoSrcDescs[i]=0;
   }
   if(v2BoSrcPagePas[i]){
    IOFree(v2BoSrcPagePas[i],v2BoSrcPageCount[i]*sizeof(uint32_t));
    v2BoSrcPagePas[i]=0;
   }
   v2BoSrcPageCount[i]=0;v2BoSrcInPageOff[i]=0;v2BoSrcCopyBytes[i]=0;
   v2BoImported[i]=false;v2BoHandles[i]=0;v2BoSurfaceIds[i]=0;v2BoImportRefs[i]=0;v2BoTexOffsets[i]=0;
  }
  if(v2FimdFb1Desc){
   v2FimdFb1Desc->complete(kIODirectionInOut);
   v2FimdFb1Desc->release();
   v2FimdFb1Desc=0;
   v2FimdFbPa[1]=0U;
   v2FimdFbKva[1]=0;
   v2FimdDoubleBuf=false;
   i9100_mali_zc_unregister_fb(&v2ZcState,1U);
  }
  if(v2CmdArena){
   v2CmdArena->complete(kIODirectionInOut);
   v2CmdArena->release();
   v2CmdArena=0;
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
  reapDeadV2BoSlotsLocked();
  int slot=-1;
  for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
   if(!v2BoHandles[i]){slot=(int)i;break;}
  }
  if(slot<0){rep->status=I9100_MALI_V2_ERR_TOO_LARGE;IOLockUnlock(submitLock);return kIOReturnSuccess;}
  uint32_t allocBytes=(uint32_t)((resolvedBytes+I9100_MALI_PAGE_SIZE-1U)&~(uint64_t)(I9100_MALI_PAGE_SIZE-1U));
  uint32_t pageCount=allocBytes/I9100_MALI_PAGE_SIZE;
  if(pageCount==0U || pageCount>4096U){rep->status=I9100_MALI_V2_ERR_TOO_LARGE;IOLockUnlock(submitLock);return kIOReturnSuccess;}
  /* Wave 110A: Mali-400 has a full 2-level 4KB-page MMU (v2Vm); do NOT require
   * kIOMemoryPhysicallyContiguous for BO_OP_CREATE so large CPU textures
   * (e.g. 720x1200 wallpaper = 3.45 MiB) allocate reliably under fragmented RAM. */
  IOBufferMemoryDescriptor *desc=IOBufferMemoryDescriptor::withOptions(
   kIODirectionInOut|kIOMapInhibitCache,allocBytes,I9100_MALI_PAGE_SIZE);
  if(!desc || desc->prepare(kIODirectionInOut)!=kIOReturnSuccess){
   if(desc)desc->release();
   rep->status=I9100_MALI_V2_ERR_HW_FAIL;IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  uint32_t *pagePas=(uint32_t *)IOMalloc(pageCount*sizeof(uint32_t));
  if(!pagePas){
   desc->complete(kIODirectionInOut);desc->release();
   rep->status=I9100_MALI_V2_ERR_HW_FAIL;IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  uint32_t pIdx=0;
  IOByteCount walkOff=0;
  bool walkOk=true;
  while(pIdx<pageCount){
   IOByteCount segLen=0;
   addr64_t segPa=desc->getPhysicalSegment(walkOff,&segLen);
   if(!segPa || segPa>0xffffffffULL || segLen<I9100_MALI_PAGE_SIZE || (segPa&(I9100_MALI_PAGE_SIZE-1U))!=0U){
    walkOk=false;break;
   }
   uint32_t segPages=(uint32_t)(segLen/I9100_MALI_PAGE_SIZE);
   for(uint32_t sp=0;sp<segPages && pIdx<pageCount;sp++){
    uint32_t pagePa=(uint32_t)(segPa+(addr64_t)sp*I9100_MALI_PAGE_SIZE);
    pmap_set_cache_attributes((ppnum_t)(pagePa>>12),VM_MEM_COHERENT|VM_MEM_NOT_CACHEABLE|VM_MEM_GUARDED);
    pagePas[pIdx++]=pagePa;
   }
   walkOff+=(IOByteCount)segPages*I9100_MALI_PAGE_SIZE;
  }
  if(!walkOk || pIdx!=pageCount){
   IOFree(pagePas,pageCount*sizeof(uint32_t));
   desc->complete(kIODirectionInOut);desc->release();
   rep->status=I9100_MALI_V2_ERR_HW_FAIL;IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  uint32_t firstPa=pagePas[0];
  uint32_t gpuVa=allocV2GpuVaLocked(allocBytes);
  uint32_t handle=0;
  int rc=gpuVa?i9100_mali_bo_register(&v2BoTable,&v2Vm,gpuVa,pagePas,pageCount,I9100_MALI_VM_RW_UNCACHED,&handle):I9100_MALI_ERR_NOMEM;
  IOFree(pagePas,pageCount*sizeof(uint32_t));
  if(rc!=I9100_MALI_OK){
   desc->complete(kIODirectionInOut);desc->release();
   rep->status=I9100_MALI_V2_ERR_HW_FAIL;IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  v2BoDescs[slot]=desc;v2BoHandles[slot]=handle;
  v2BoWidths[slot]=req->width;v2BoHeights[slot]=req->height;
  v2BoStrides[slot]=req->stride;v2BoPhys[slot]=firstPa;v2BoGpuVas[slot]=gpuVa;
  v2BoSurfaceIds[slot]=0U;v2BoAllocBytes[slot]=allocBytes;
  v2BoImported[slot]=false;v2BoScanoutNc[slot]=false;
  v2BoImportRefs[slot]=1U;v2BoTexOffsets[slot]=0U;
  v2BoSrcDescs[slot]=0;v2BoSrcCopyBytes[slot]=0U;
  v2BoSrcInPageOff[slot]=0U;v2BoSrcPageCount[slot]=0U;v2BoSrcPagePas[slot]=0;
  rep->status=I9100_MALI_V2_OK;rep->bo_handle=handle;
  i9100_mali_gl_shim_diag.bo_create_ok++;
  rep->stride=req->stride;rep->size_bytes=allocBytes;
 }else if(req->op==I9100_MALI_BO_OP_IMPORT_IOSURFACE){
  reapDeadV2BoSlotsLocked();
  /* Wave 77B: Allow userspace post-destroy recovery to import the kernel's live
   * active scanout surface without guessing stale IOSurfaceIDs. */
  bool isActiveScanoutReq=(req->bo_handle==I9100_MALI_SURFACE_ID_ACTIVE_SCANOUT);
  uint32_t targetSid=req->bo_handle;
  uint32_t targetW=req->width,targetH=req->height,targetStride=req->stride;
  uint64_t targetResolvedBytes=resolvedBytes;
  if(isActiveScanoutReq){
   uint32_t aw=0,ah=0,as=0;
   targetSid=ios7i9100_display_active_scanout_surface_id(&aw,&ah,&as);
   if(!targetSid){
    rep->status=I9100_MALI_V2_ERR_BAD_SURFACE_ID;
    i9100_mali_gl_shim_diag.bo_import_last_err=rep->status;
    i9100_mali_gl_shim_diag.recover_fail++;
    IOLockUnlock(submitLock);return kIOReturnSuccess;
   }
   if(aw && ah && as){
    targetW=aw;targetH=ah;targetStride=as;
    targetResolvedBytes=(uint64_t)as*(uint64_t)ah;
   }
  }
  /* Reuse already-imported IOSurface BO slot to avoid exhausting the 64-BO table
   * across double/triple-buffered frames.
   * Wave 81B: Never reuse a zombie BO whose v2BoTable entry is user_released or
   * quarantined (e.g. scanout BO still pinned in v2Bridge after sleep teardown),
   * which otherwise causes handleV2BindScanout / i9100_mali_job_begin to fail -7! */
  for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
   if(v2BoImported[i] && v2BoHandles[i] && v2BoSurfaceIds[i]==targetSid &&
      v2BoWidths[i]==targetW && v2BoHeights[i]==targetH && v2BoStrides[i]==targetStride &&
      isV2BoLiveLocked(v2BoHandles[i])){
    if((req->flags & I9100_MALI_BO_FLAG_IOSURFACE_SCANOUT) && !v2BoScanoutNc[i]){
     const uint32_t kMaxTmp=4096U;
     uint32_t *tmpPas=(uint32_t *)IOMalloc(kMaxTmp*sizeof(uint32_t));
     bool upgraded=false;
     int lookupRc=0;
     if(tmpPas){
      uint32_t pc=0,sw=0,sh=0,ss=0,sb=0,pb=0;
      lookupRc=ios7i9100_display_lookup_surface_pages(targetSid,1U,tmpPas,kMaxTmp,&pc,&sw,&sh,&ss,&sb,&pb,0);
      if(lookupRc>0 &&
         pc==v2BoAllocBytes[i]/I9100_MALI_PAGE_SIZE){
       if(i9100_mali_vm_unmap_pages(&v2Vm,v2BoGpuVas[i],pc)==I9100_MALI_OK &&
          i9100_mali_vm_map_pages(&v2Vm,v2BoGpuVas[i],tmpPas,pc,I9100_MALI_VM_RW_UNCACHED)==I9100_MALI_OK){
        v2BoScanoutNc[i]=true;
        upgraded=true;
       }
      }
      IOFree(tmpPas,kMaxTmp*sizeof(uint32_t));
     }
     if(!upgraded){
      if(isActiveScanoutReq){
       continue;
      }
      rep->status=I9100_MALI_V2_ERR_BAD_SURFACE_ID;
      /* Wave 77B: Do not poison bo_import_last_err when rejecting a preparedUserBuffer
       * client image from RW scanout upgrade (intentional Wave 74B safety guard). */
      if(lookupRc>=0)i9100_mali_gl_shim_diag.bo_import_last_err=rep->status;
      IOLockUnlock(submitLock);
      return kIOReturnSuccess;
     }
    }
    /* Wave 76B: Track shared import refcount so destroying one alias never kills active BOs. */
    v2BoImportRefs[i]++;
    i9100_mali_gl_shim_diag.import_ok++;
    if(isActiveScanoutReq)i9100_mali_gl_shim_diag.recover_ok++;
    rep->status=I9100_MALI_V2_OK;rep->bo_handle=v2BoHandles[i];
    rep->stride=v2BoStrides[i];rep->size_bytes=targetResolvedBytes;
    rep->reserved0=(uint64_t)v2BoPhys[i];
    IOLockUnlock(submitLock);
    return kIOReturnSuccess;
   }
  }
  int slot=-1;
  for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
   if(!v2BoHandles[i]){slot=(int)i;break;}
  }
  if(slot<0){rep->status=I9100_MALI_V2_ERR_TOO_LARGE;i9100_mali_gl_shim_diag.bo_import_last_err=rep->status;if(isActiveScanoutReq)i9100_mali_gl_shim_diag.recover_fail++;IOLockUnlock(submitLock);return kIOReturnSuccess;}
  const uint32_t kMaxImportPages=4096U;
  uint32_t *pagePas=(uint32_t *)IOMalloc(kMaxImportPages*sizeof(uint32_t));
  if(!pagePas){rep->status=I9100_MALI_V2_ERR_HW_FAIL;i9100_mali_gl_shim_diag.bo_import_last_err=rep->status;if(isActiveScanoutReq)i9100_mali_gl_shim_diag.recover_fail++;IOLockUnlock(submitLock);return kIOReturnSuccess;}
  uint32_t pageCount=0,surfW=0,surfH=0,surfStride=0,surfBytes=0,physBase=0;
  void *retainedDesc=0;
  uint32_t markScanoutNc=(req->flags & I9100_MALI_BO_FLAG_IOSURFACE_SCANOUT)?1U:0U;
  int found=ios7i9100_display_lookup_surface_pages(targetSid,markScanoutNc,
   pagePas,kMaxImportPages,&pageCount,&surfW,&surfH,&surfStride,&surfBytes,&physBase,&retainedDesc);
  /* Wave 78B: If ACTIVE_SCANOUT lookup missed (e.g. concurrent offscreen release),
   * fall back directly to sentinel 0xFFFFFFFFu -> primarySurfaceID (0x43e00000). */
  if(isActiveScanoutReq && (found<=0 || pageCount==0U)){
   pageCount=0;surfW=0;surfH=0;surfStride=0;surfBytes=0;physBase=0;retainedDesc=0;
   found=ios7i9100_display_lookup_surface_pages(I9100_MALI_SURFACE_ID_ACTIVE_SCANOUT,1U,
    pagePas,kMaxImportPages,&pageCount,&surfW,&surfH,&surfStride,&surfBytes,&physBase,&retainedDesc);
   if(found>0 && pageCount>0U){
    targetSid=1U;
    if(surfW && surfH && surfStride){
     targetW=surfW;targetH=surfH;targetStride=surfStride;
     targetResolvedBytes=(uint64_t)surfStride*(uint64_t)surfH;
    }
   }
  }
  if(found<=0 || pageCount==0U){
   IOFree(pagePas,kMaxImportPages*sizeof(uint32_t));
   rep->status=I9100_MALI_V2_ERR_BAD_SURFACE_ID;
   if(found>=0)i9100_mali_gl_shim_diag.bo_import_last_err=rep->status;
   if(isActiveScanoutReq)i9100_mali_gl_shim_diag.recover_fail++;
   IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  uint32_t inPageOff=physBase&(I9100_MALI_PAGE_SIZE-1U);
  uint32_t basePagePa=physBase&~(I9100_MALI_PAGE_SIZE-1U);
  uint32_t texOff=inPageOff;
  uint32_t allocBytes=pageCount*I9100_MALI_PAGE_SIZE;
  if((uint64_t)allocBytes<(uint64_t)inPageOff+targetResolvedBytes){
   IOFree(pagePas,kMaxImportPages*sizeof(uint32_t));
   if(retainedDesc){
    ((IOMemoryDescriptor *)retainedDesc)->complete(kIODirectionInOut);
    ((IOMemoryDescriptor *)retainedDesc)->release();
   }
   rep->status=I9100_MALI_V2_ERR_BAD_SIZE;i9100_mali_gl_shim_diag.bo_import_last_err=rep->status;IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  /* Wave 73B: For read-only non-scanout source textures, clean CPU D-cache to PoC. */
  if(!markScanoutNc){
   for(uint32_t p=0;p<pageCount;p++){
    vm_offset_t kva=ml_static_ptovirt((vm_offset_t)pagePas[p]);
    if(kva)
     clean_dcache_region(kva,I9100_MALI_PAGE_SIZE);
   }
  }
  /* Wave 122A: Mali-400 PP lima_tex_desc.va0 is 64B-aligned. When a userBuffer
   * IOSurface begins at a sub-64B intra-page offset (e.g. 0x10/0x20/0x30 from
   * 16B-aligned malloc), stage a 64B-aligned copy so every row starts at byte 0
   * with zero horizontal shift or right-edge wrap. 64B-aligned offsets stay zero-copy! */
  IOMemoryDescriptor *origSrcDesc=0;
  uint32_t origCopyBytes=0U;
  uint32_t origInPageOff=0U;
  uint32_t origPageCount=0U;
  uint32_t *origPagePas=0;
  if(inPageOff!=0U && !markScanoutNc && (inPageOff&63U)!=0U &&
     targetResolvedBytes>0ULL && targetResolvedBytes<=(uint64_t)kMaxImportPages*I9100_MALI_PAGE_SIZE){
   uint32_t copyBytes=(uint32_t)targetResolvedBytes;
   uint32_t stgBytes=(copyBytes+I9100_MALI_PAGE_SIZE-1U)&~(I9100_MALI_PAGE_SIZE-1U);
   uint32_t stgPages=stgBytes/I9100_MALI_PAGE_SIZE;
   IOBufferMemoryDescriptor *stgDesc=IOBufferMemoryDescriptor::inTaskWithOptions(
    kernel_task,kIODirectionInOut,stgBytes,I9100_MALI_PAGE_SIZE);
   if(stgDesc && stgDesc->prepare(kIODirectionInOut)==kIOReturnSuccess && stgDesc->getBytesNoCopy()){
    uint8_t *dst=(uint8_t *)stgDesc->getBytesNoCopy();
    uint32_t rem=copyBytes,srcOff=inPageOff,dstOff=0U;
    for(uint32_t p=0;p<pageCount && rem>0U;p++){
     vm_offset_t kva=ml_static_ptovirt((vm_offset_t)pagePas[p]);
     uint32_t take=I9100_MALI_PAGE_SIZE-srcOff;
     if(take>rem)take=rem;
     if(kva)memcpy(dst+dstOff,(const uint8_t *)kva+srcOff,take);
     dstOff+=take;rem-=take;srcOff=0U;
    }
    clean_dcache_region((vm_offset_t)dst,stgBytes);
    uint32_t *savedSrcPas=(pageCount<=64U)?(uint32_t *)IOMalloc(pageCount*sizeof(uint32_t)):0;
    if(savedSrcPas)memcpy(savedSrcPas,pagePas,pageCount*sizeof(uint32_t));
    uint32_t savedSrcCount=pageCount;
    uint32_t spIdx=0U;
    IOByteCount swOff=0;
    bool swOk=true;
    while(spIdx<stgPages){
     IOByteCount segLen=0;
     addr64_t segPa=stgDesc->getPhysicalSegment(swOff,&segLen);
     if(!segPa || segPa>0xffffffffULL || segLen<I9100_MALI_PAGE_SIZE || (segPa&(I9100_MALI_PAGE_SIZE-1U))!=0U){
      swOk=false;break;
     }
     uint32_t nSeg=(uint32_t)(segLen/I9100_MALI_PAGE_SIZE);
     for(uint32_t k=0;k<nSeg && spIdx<stgPages;k++)
      pagePas[spIdx++]=(uint32_t)(segPa+(addr64_t)k*I9100_MALI_PAGE_SIZE);
     swOff+=(IOByteCount)nSeg*I9100_MALI_PAGE_SIZE;
    }
    if(swOk && spIdx==stgPages){
     /* Wave 124A: Retain exact source page PAs + inPageOff so live refresh uses the
      * exact same byte-offset copy as initial import (zero Settings navbar shift). */
     if(savedSrcPas && retainedDesc){
      origSrcDesc=(IOMemoryDescriptor *)retainedDesc;
      origCopyBytes=copyBytes;
      origInPageOff=inPageOff;
      origPageCount=savedSrcCount;
      origPagePas=savedSrcPas;
     }else{
      if(savedSrcPas)IOFree(savedSrcPas,savedSrcCount*sizeof(uint32_t));
      if(retainedDesc){
       ((IOMemoryDescriptor *)retainedDesc)->complete(kIODirectionInOut);
       ((IOMemoryDescriptor *)retainedDesc)->release();
      }
     }
     retainedDesc=stgDesc;
     pageCount=stgPages;
     allocBytes=stgBytes;
     basePagePa=pagePas[0];
     texOff=0U;
    }else{
     if(savedSrcPas)IOFree(savedSrcPas,savedSrcCount*sizeof(uint32_t));
     stgDesc->complete(kIODirectionInOut);
     stgDesc->release();
     texOff=inPageOff&~63U;
    }
   }else{
    if(stgDesc)stgDesc->release();
    texOff=inPageOff&~63U;
   }
  }
  uint32_t gpuVa=allocV2GpuVaLocked(allocBytes);
  uint32_t handle=0;
  /* Wave 74B: Map non-scanout source textures READ-ONLY in Mali-400 hardware MMU. */
  uint32_t vmFlags=markScanoutNc?I9100_MALI_VM_RW_UNCACHED:I9100_MALI_VM_RO_UNCACHED;
  int rc=gpuVa?i9100_mali_bo_register(&v2BoTable,&v2Vm,gpuVa,pagePas,pageCount,vmFlags,&handle):I9100_MALI_ERR_NOMEM;
  IOFree(pagePas,kMaxImportPages*sizeof(uint32_t));
  if(rc!=I9100_MALI_OK){
   if(retainedDesc){
    ((IOMemoryDescriptor *)retainedDesc)->complete(kIODirectionInOut);
    ((IOMemoryDescriptor *)retainedDesc)->release();
   }
   if(origSrcDesc){
    origSrcDesc->complete(kIODirectionInOut);
    origSrcDesc->release();
   }
   if(origPagePas)IOFree(origPagePas,origPageCount*sizeof(uint32_t));
   rep->status=I9100_MALI_V2_ERR_HW_FAIL;i9100_mali_gl_shim_diag.bo_import_last_err=rep->status;IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  v2BoDescs[slot]=(IOBufferMemoryDescriptor *)retainedDesc;
  v2BoSrcDescs[slot]=origSrcDesc;
  v2BoSrcCopyBytes[slot]=origCopyBytes;
  v2BoSrcInPageOff[slot]=origInPageOff;
  v2BoSrcPageCount[slot]=origPageCount;
  v2BoSrcPagePas[slot]=origPagePas;
  v2BoHandles[slot]=handle;
  v2BoWidths[slot]=targetW;v2BoHeights[slot]=targetH;
  v2BoStrides[slot]=targetStride;v2BoPhys[slot]=basePagePa;v2BoGpuVas[slot]=gpuVa;
  v2BoSurfaceIds[slot]=targetSid;v2BoAllocBytes[slot]=allocBytes;
  v2BoImported[slot]=true;v2BoScanoutNc[slot]=(markScanoutNc!=0U);
  v2BoImportRefs[slot]=1U;v2BoTexOffsets[slot]=texOff;
  i9100_mali_gl_shim_diag.import_ok++;
  if(isActiveScanoutReq)i9100_mali_gl_shim_diag.recover_ok++;
  rep->status=I9100_MALI_V2_OK;rep->bo_handle=handle;
  rep->stride=targetStride;rep->size_bytes=allocBytes;
  rep->reserved0=(uint64_t)basePagePa;
 }else{
  int slot=findV2BoSlotLocked(req->bo_handle);
  if(slot<0){rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;IOLockUnlock(submitLock);return kIOReturnSuccess;}
  /* Wave 76B: Keep shared imported IOSurface BO alive while other owners hold references. */
  if(v2BoImported[slot] && v2BoImportRefs[slot]>1U){
   v2BoImportRefs[slot]--;
   rep->status=I9100_MALI_V2_OK;rep->bo_handle=req->bo_handle;
   rep->reserved0=(uint64_t)v2BoImportRefs[slot];
   IOLockUnlock(submitLock);
   return kIOReturnSuccess;
  }
  int freedNow=0;
  int rc=i9100_mali_bo_release(&v2BoTable,&v2Vm,req->bo_handle,&freedNow);
  if(rc!=I9100_MALI_OK){rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;IOLockUnlock(submitLock);return kIOReturnSuccess;}
  if(freedNow){
   if(slot==g_v2_last_presented_slot)g_v2_last_presented_slot=-1;
   if(slot==g_v2_last_rendered_slot)g_v2_last_rendered_slot=-1;
   if(v2BoDescs[slot]){
    v2BoDescs[slot]->complete(kIODirectionInOut);
    v2BoDescs[slot]->release();
    v2BoDescs[slot]=0;
   }
   /* Wave 125B (P0-K1): Release Wave 122A/124A staging descriptor & page-PA array on
    * BO_OP_DESTROY hot path to prevent permanent user-page pinning & kernel heap leak. */
   if(v2BoSrcDescs[slot]){
    v2BoSrcDescs[slot]->complete(kIODirectionInOut);
    v2BoSrcDescs[slot]->release();
    v2BoSrcDescs[slot]=0;
   }
   if(v2BoSrcPagePas[slot]){
    IOFree(v2BoSrcPagePas[slot],v2BoSrcPageCount[slot]*sizeof(uint32_t));
    v2BoSrcPagePas[slot]=0;
   }
   v2BoSrcPageCount[slot]=0;v2BoSrcInPageOff[slot]=0;v2BoSrcCopyBytes[slot]=0;
   v2BoHandles[slot]=0;v2BoWidths[slot]=0;v2BoHeights[slot]=0;
   v2BoStrides[slot]=0;v2BoPhys[slot]=0;v2BoGpuVas[slot]=0;
   v2BoTexOffsets[slot]=0;
   v2BoSurfaceIds[slot]=0;v2BoAllocBytes[slot]=0;
   v2BoImported[slot]=false;v2BoScanoutNc[slot]=false;
   v2BoImportRefs[slot]=0;
  }
  rep->status=I9100_MALI_V2_OK;rep->bo_handle=req->bo_handle;
  rep->reserved0=0ULL;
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
 if(vrc!=I9100_MALI_V2_OK){rep->status=vrc;i9100_mali_gl_shim_diag.submit_last_err=vrc;return kIOReturnSuccess;}
 IOLockLock(submitLock);
 if(!v2Ready){rep->status=I9100_MALI_V2_ERR_HW_FAIL;i9100_mali_gl_shim_diag.submit_last_err=rep->status;IOLockUnlock(submitLock);return kIOReturnSuccess;}
 reapDeadV2BoSlotsLocked();
 uint64_t nowMs=bridgeNowTicks(this);
 int pmrc=i9100_mali_pm_acquire_job(&v2Pm,nowMs);
 if(pmrc!=I9100_MALI_PM_OK){
  rep->status=(pmrc==I9100_MALI_PM_ERR_QUARANTINED)?I9100_MALI_V2_ERR_QUARANTINED:I9100_MALI_V2_ERR_SUSPENDED;
  i9100_mali_gl_shim_diag.submit_last_err=rep->status;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 int dstSlot=findV2BoSlotLocked(req->dst_bo_handle);
 /* Wave 74B: Never allow Mali PP writeback to target a read-only non-scanout imported texture. */
 if(dstSlot<0 || (v2BoImported[dstSlot] && !v2BoScanoutNc[dstSlot])){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;
  i9100_mali_gl_shim_diag.submit_last_err=rep->status;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 struct i9100_mali_fb_info fb;
 if(i9100_mali_calc_fb_info(v2BoWidths[dstSlot],v2BoHeights[dstSlot],v2BoStrides[dstSlot],
                            I9100_MALI_PLB_MAX_BLK,&fb)!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_BAD_DIM;
  i9100_mali_gl_shim_diag.submit_last_err=rep->status;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 if(v2BoAllocBytes[dstSlot] && (uint64_t)fb.stride*(uint64_t)fb.height>(uint64_t)v2BoAllocBytes[dstSlot]){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_BAD_SIZE;
  i9100_mali_gl_shim_diag.submit_last_err=rep->status;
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
   i9100_mali_gl_shim_diag.submit_last_err=rep->status;
   rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
   IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  if(jobCount<I9100_MALI_MAX_JOB_BOS)jobHandles[jobCount++]=req->quads[i].src_bo_handle;
 }
 if(!v2CmdArena || !v2CmdArena->getBytesNoCopy()){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_HW_FAIL;
  i9100_mali_gl_shim_diag.submit_last_err=rep->status;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 uint8_t *cmdBase=(uint8_t *)v2CmdArena->getBytesNoCopy();
 /* Build GP PLB pointer table & 4-PP Hilbert tile streams */
 uint32_t *gpStream=(uint32_t *)(cmdBase+V2_OFF_GP_STREAM);
 for(uint32_t b=0;b<fb.block_num;b++)
  gpStream[b]=V2_CMD_ARENA_VA+V2_OFF_PLB_BASE+b*I9100_MALI_PLB_BLK_SIZE;
 bzero(cmdBase+V2_OFF_PLB_BASE,fb.plb_bytes);
 /* Wave 128C: Resolve cross-buffer reload target upfront so in-place partial updates
  * (reloadSlot == dstSlot) can use God-Mode #2 Dirty-Tile PLBU culling (up to 95% PP
  * tile reduction), while cross-buffer swaps & unscissored full clears stay full-screen. */
 bool doReload=(((req->flags & I9100_MALI_BATCH_FLAG_CLEAR)==0U) ||
                ((req->flags & I9100_MALI_BATCH_FLAG_SCISSOR)!=0U)) &&
               (req->quad_count>0U) &&
               ((fb.stride & 63U)==0U) &&
               (fb.width>=I9100_MALI_QUAD_MIN_TEX_DIM) &&
               (fb.height>=I9100_MALI_QUAD_MIN_TEX_DIM) &&
               (v2BoGpuVas[dstSlot]!=0U) &&
               ((v2BoGpuVas[dstSlot] & 63U)==0U);
 int reloadSlot=dstSlot;
 if(doReload && v2BoScanoutNc[dstSlot] &&
    g_v2_last_presented_slot>=0 &&
    (unsigned)g_v2_last_presented_slot<I9100_MALI_MAX_BOS &&
    v2BoHandles[g_v2_last_presented_slot]!=0U &&
    v2BoScanoutNc[g_v2_last_presented_slot] &&
    g_v2_last_presented_slot!=dstSlot &&
    g_v2_last_rendered_slot!=dstSlot &&
    v2BoGpuVas[g_v2_last_presented_slot]!=0U &&
    ((v2BoGpuVas[g_v2_last_presented_slot] & 63U)==0U) &&
    v2BoWidths[g_v2_last_presented_slot]==fb.width &&
    v2BoHeights[g_v2_last_presented_slot]==fb.height &&
    v2BoStrides[g_v2_last_presented_slot]==fb.stride){
  uint32_t rPa0=0U,rPa1=0U;
  uint32_t rSpan=(fb.stride*fb.height>0U)?((fb.stride*fb.height-1U)&~4095U):0U;
  if(i9100_mali_vm_translate(&v2Vm,v2BoGpuVas[g_v2_last_presented_slot],&rPa0,0)==I9100_MALI_OK &&
     i9100_mali_vm_translate(&v2Vm,v2BoGpuVas[g_v2_last_presented_slot]+rSpan,&rPa1,0)==I9100_MALI_OK){
   reloadSlot=g_v2_last_presented_slot;
  }else{
   g_v2_last_presented_slot=-1;
  }
 }
 uint32_t ppOffsets[I9100_MALI_MAX_PP]={0};
 uint32_t ppWords[I9100_MALI_MAX_PP]={0};
 bool usedDirtyPp=false;
 if(req->quad_count>0U && reloadSlot==dstSlot &&
    (((req->flags & I9100_MALI_BATCH_FLAG_CLEAR)==0U) ||
     ((req->flags & I9100_MALI_BATCH_FLAG_SCISSOR)!=0U))){
  struct i9100_mali_dirty_fb_geom dgeom;
  dgeom.width=fb.width;dgeom.height=fb.height;
  dgeom.tiled_w=fb.tiled_w;dgeom.tiled_h=fb.tiled_h;
  dgeom.shift_w=fb.shift_w;dgeom.shift_h=fb.shift_h;
  dgeom.block_w=fb.block_w;dgeom.block_h=fb.block_h;
  struct i9100_mali_dirty_rect qRects[I9100_MALI_V2_MAX_QUADS];
  for(uint32_t i=0;i<req->quad_count;i++){
   qRects[i].x0=(int32_t)req->quads[i].dst_rect.x;
   qRects[i].y0=(int32_t)req->quads[i].dst_rect.y;
   qRects[i].x1=(int32_t)(req->quads[i].dst_rect.x+req->quads[i].dst_rect.w);
   qRects[i].y1=(int32_t)(req->quads[i].dst_rect.y+req->quads[i].dst_rect.h);
  }
  struct i9100_mali_dirty_rect scRect;
  const struct i9100_mali_dirty_rect *scPtr=0;
  if(req->flags & I9100_MALI_BATCH_FLAG_SCISSOR){
   scRect.x0=(int32_t)req->scissor.x;
   scRect.y0=(int32_t)req->scissor.y;
   scRect.x1=(int32_t)(req->scissor.x+req->scissor.w);
   scRect.y1=(int32_t)(req->scissor.y+req->scissor.h);
   scPtr=&scRect;
  }
  struct i9100_mali_dirty_tile_box dbox;
  struct i9100_mali_dirty_pp_telemetry dtel;
  if(i9100_mali_quad_emit_dirty_pp_streams(&dgeom,qRects,req->quad_count,scPtr,0U,
                                           I9100_MALI_MAX_PP,V2_CMD_ARENA_VA+V2_OFF_PLB_BASE,
                                           (uint32_t *)(cmdBase+V2_OFF_PP_STREAMS),0x10000U,
                                           ppOffsets,ppWords,&dbox,&dtel)==I9100_MALI_DT_OK &&
     !dbox.is_empty && dbox.tiles_dirty>0U){
   usedDirtyPp=true;
  }
 }
 if(!usedDirtyPp &&
    i9100_mali_build_pp_streams(&fb,I9100_MALI_MAX_PP,V2_CMD_ARENA_VA+V2_OFF_PLB_BASE,
                                (uint32_t *)(cmdBase+V2_OFF_PP_STREAMS),0x10000U,
                                ppOffsets,ppWords)!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_TOO_LARGE;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 uint32_t *plbuCmd=(uint32_t *)(cmdBase+V2_OFF_PLBU_CMD);
 uint32_t plbuHeadWords=0;
 if(i9100_mali_build_plbu_head(&fb,V2_CMD_ARENA_VA+V2_OFF_GP_STREAM,
                               plbuCmd,16U,&plbuHeadWords)!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_HW_FAIL;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 uint32_t vsCmdWords=0U;
 uint32_t plbuTotalWords=plbuHeadWords;
 if(req->quad_count>0U){
  struct i9100_mali_quad_desc qds[I9100_MALI_V2_MAX_QUADS+1U];
  bzero(qds,sizeof(qds));
  uint64_t cleanedSlotMask[4]={0ULL,0ULL,0ULL,0ULL};
  uint32_t qBase=0U;
  if(doReload){
   if(!v2BoScanoutNc[reloadSlot] && reloadSlot>=0 && (unsigned)reloadSlot<I9100_MALI_MAX_BOS){
    cleanedSlotMask[(unsigned)reloadSlot>>6]|=(1ULL<<((unsigned)reloadSlot&63U));
    uint32_t dpages=v2BoAllocBytes[reloadSlot]/I9100_MALI_PAGE_SIZE;
    for(uint32_t p=0;p<dpages;p++){
     uint32_t pagePa=0;
     if(i9100_mali_vm_translate(&v2Vm,v2BoGpuVas[reloadSlot]+p*I9100_MALI_PAGE_SIZE,&pagePa,0)==I9100_MALI_OK){
      vm_offset_t kva=ml_static_ptovirt((vm_offset_t)pagePa);
      if(kva)clean_dcache_region(kva,I9100_MALI_PAGE_SIZE);
     }
    }
   }
   struct i9100_mali_tex_params rtp;
   rtp.width=fb.width;rtp.height=fb.height;rtp.stride=fb.stride;
   rtp.texel_va=v2BoGpuVas[reloadSlot];rtp.filter=I9100_MALI_TEX_FILTER_NEAREST;
   rtp.unnorm_coords=0;rtp.wrap_s=I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE;rtp.wrap_t=I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE;
   uint32_t *rTexDesc=(uint32_t *)(cmdBase+V2_OFF_TEX_DESCS);
   uint32_t *rTexList=(uint32_t *)(cmdBase+V2_OFF_TEX_LIST);
   uint32_t *rRsw=(uint32_t *)(cmdBase+V2_OFF_QUAD_RSWS);
   if(i9100_mali_pack_tex_desc_bgra8888(&rtp,rTexDesc)==I9100_MALI_QUAD_OK){
    *rTexList=V2_CMD_ARENA_VA+V2_OFF_TEX_DESCS;
    (void)i9100_mali_pack_rsw_quad(V2_CMD_ARENA_VA+V2_OFF_FS_TEX_SHADER,
                                   V2_CMD_ARENA_VA+V2_OFF_TEX_LIST,
                                   V2_CMD_ARENA_VA+V2_OFF_UV_OUT,0U,rRsw);
    union{float f;uint32_t u;}rz,rw,rh;
    rz.u=u32_to_f32_bits(0U);rw.u=u32_to_f32_bits(fb.width);rh.u=u32_to_f32_bits(fb.height);
    qds[0].dst_x=rz.f;qds[0].dst_y=rz.f;qds[0].dst_w=rw.f;qds[0].dst_h=rh.f;
    qds[0].u0=rz.f;qds[0].v0=rz.f;qds[0].u1=rw.f;qds[0].v1=rh.f;
    qds[0].tex_width=fb.width;qds[0].tex_height=fb.height;
    qds[0].uv_in_pixels=1U;qds[0].rsw_va=V2_CMD_ARENA_VA+V2_OFF_QUAD_RSWS;
    qBase=1U;
   }
  }
  /* Wave 120C: Only track scanout BOs in g_v2_last_rendered_slot so intermediate
   * RTT offscreen draws never break cross-buffer reload on the active scanout BO. */
  if(v2BoScanoutNc[dstSlot])g_v2_last_rendered_slot=dstSlot;
  for(uint32_t i=0;i<req->quad_count;i++){
   uint32_t qi=qBase+i;
   int s=findV2BoSlotLocked(req->quads[i].src_bo_handle);
   struct i9100_mali_tex_params tp;
   uint32_t texOff=v2BoTexOffsets[s];
   tp.width=v2BoWidths[s];tp.height=v2BoHeights[s];tp.stride=v2BoStrides[s];
   if(v2BoAllocBytes[s] && (uint64_t)texOff+(uint64_t)tp.stride*(uint64_t)tp.height>(uint64_t)v2BoAllocBytes[s]){
    i9100_mali_pm_release_job(&v2Pm,nowMs);
    rep->status=I9100_MALI_V2_ERR_BAD_SIZE;
    rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
    IOLockUnlock(submitLock);return kIOReturnSuccess;
   }
   /* Wave 73B: Clean CPU D-cache for cached source textures before Mali DMA read. */
   /* Wave 122A: Cover all 256 BO slots (I9100_MALI_MAX_BOS=256) via cleanedSlotMask[4]. */
   if(!v2BoScanoutNc[s] && s>=0 && (unsigned)s<I9100_MALI_MAX_BOS &&
      !(cleanedSlotMask[(unsigned)s>>6]&(1ULL<<((unsigned)s&63U)))){
    cleanedSlotMask[(unsigned)s>>6]|=(1ULL<<((unsigned)s&63U));
    if(v2BoSrcCopyBytes[s]>0U && v2BoDescs[s] && v2BoSrcPagePas[s] && v2BoDescs[s]->getBytesNoCopy()){
     /* Wave 124B: Only memcpy + clean_dcache when source pixels actually changed
      * (eliminates redundant per-frame copy & cache flush for static UI icons/labels
      * during Home Screen swipes while keeping dynamic glint animations 100% live). */
     uint8_t *stgDst=(uint8_t *)v2BoDescs[s]->getBytesNoCopy();
     uint32_t rem=v2BoSrcCopyBytes[s],srcOff=v2BoSrcInPageOff[s],dstOff=0U;
     bool changed=false;
     for(uint32_t p=0;p<v2BoSrcPageCount[s] && rem>0U;p++){
      vm_offset_t kva=ml_static_ptovirt((vm_offset_t)v2BoSrcPagePas[s][p]);
      uint32_t take=I9100_MALI_PAGE_SIZE-srcOff;
      if(take>rem)take=rem;
      if(kva && memcmp(stgDst+dstOff,(const uint8_t *)kva+srcOff,take)!=0){
       memcpy(stgDst+dstOff,(const uint8_t *)kva+srcOff,take);
       changed=true;
      }
      dstOff+=take;rem-=take;srcOff=0U;
     }
     if(changed)
      clean_dcache_region((vm_offset_t)stgDst,v2BoSrcCopyBytes[s]);
    }else{
     uint32_t pages=v2BoAllocBytes[s]/I9100_MALI_PAGE_SIZE;
     for(uint32_t p=0;p<pages;p++){
      uint32_t pagePa=0;
      if(i9100_mali_vm_translate(&v2Vm,v2BoGpuVas[s]+p*I9100_MALI_PAGE_SIZE,&pagePa,0)==I9100_MALI_OK){
       vm_offset_t kva=ml_static_ptovirt((vm_offset_t)pagePa);
       if(kva)
        clean_dcache_region(kva,I9100_MALI_PAGE_SIZE);
      }
     }
    }
   }
   tp.texel_va=v2BoGpuVas[s]+texOff;
   uint32_t rawBlend=req->quads[i].blend_mode;
   uint32_t blendMode=rawBlend & I9100_MALI_BLEND_MODE_MASK;
   uint32_t quadFlags=rawBlend & I9100_MALI_QUAD_FLAGS_MASK;
   /* Wave 128D (Mesa Lima lima_texture.c:199-219): Use hardware bilinear filtering
    * for scaled quads (e.g. 320x480 Classic apps, zoom animations, photos) while
    * preserving razor-sharp NEAREST for 1:1 blits and 1-2px 9-slice stretch strips. */
   bool isScaled=((req->quads[i].src_rect.w!=req->quads[i].dst_rect.w) ||
                  (req->quads[i].src_rect.h!=req->quads[i].dst_rect.h)) &&
                 (req->quads[i].src_rect.w>2U) && (req->quads[i].src_rect.h>2U);
   tp.filter=isScaled?I9100_MALI_TEX_FILTER_LINEAR:I9100_MALI_TEX_FILTER_NEAREST;
   tp.unnorm_coords=0;
   tp.wrap_s=(quadFlags & I9100_MALI_QUAD_FLAG_REPEAT_S)?I9100_MALI_TEX_WRAP_REPEAT:I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE;
   tp.wrap_t=(quadFlags & I9100_MALI_QUAD_FLAG_REPEAT_T)?I9100_MALI_TEX_WRAP_REPEAT:I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE;
   uint32_t *texDesc=(uint32_t *)(cmdBase+V2_OFF_TEX_DESCS+qi*64U);
   uint32_t *texList=(uint32_t *)(cmdBase+V2_OFF_TEX_LIST+qi*64U);
   uint32_t *rsw=(uint32_t *)(cmdBase+V2_OFF_QUAD_RSWS+qi*64U);
   if(i9100_mali_pack_tex_desc_bgra8888(&tp,texDesc)!=I9100_MALI_QUAD_OK){
    i9100_mali_pm_release_job(&v2Pm,nowMs);
    rep->status=I9100_MALI_V2_ERR_BAD_STRIDE;
    rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
    IOLockUnlock(submitLock);return kIOReturnSuccess;
   }
   *texList=V2_CMD_ARENA_VA+V2_OFF_TEX_DESCS+qi*64U;
   (void)i9100_mali_pack_rsw_quad_blend(V2_CMD_ARENA_VA+V2_OFF_FS_TEX_SHADER,
                                        V2_CMD_ARENA_VA+V2_OFF_TEX_LIST+qi*64U,
                                        V2_CMD_ARENA_VA+V2_OFF_UV_OUT+qi*I9100_MALI_QUAD_STRIDE_BYTES,
                                        blendMode,rsw);
   union{float f;uint32_t u;}cx,cy,cw,ch,cu0,cv0,cu1,cv1;
   cx.u=u32_to_f32_bits(req->quads[i].dst_rect.x);cy.u=u32_to_f32_bits(req->quads[i].dst_rect.y);
   cw.u=u32_to_f32_bits(req->quads[i].dst_rect.w);ch.u=u32_to_f32_bits(req->quads[i].dst_rect.h);
   cu0.u=u32_to_f32_bits(req->quads[i].src_rect.x);cv0.u=u32_to_f32_bits(req->quads[i].src_rect.y);
   cu1.u=u32_to_f32_bits(req->quads[i].src_rect.x+req->quads[i].src_rect.w);
   cv1.u=u32_to_f32_bits(req->quads[i].src_rect.y+req->quads[i].src_rect.h);
   qds[qi].dst_x=cx.f;qds[qi].dst_y=cy.f;qds[qi].dst_w=cw.f;qds[qi].dst_h=ch.f;
   qds[qi].u0=(quadFlags & I9100_MALI_QUAD_FLAG_FLIP_X)?cu1.f:cu0.f;
   qds[qi].u1=(quadFlags & I9100_MALI_QUAD_FLAG_FLIP_X)?cu0.f:cu1.f;
   qds[qi].v0=(quadFlags & I9100_MALI_QUAD_FLAG_FLIP_Y)?cv1.f:cv0.f;
   qds[qi].v1=(quadFlags & I9100_MALI_QUAD_FLAG_FLIP_Y)?cv0.f:cv1.f;
   qds[qi].tex_width=v2BoWidths[s];qds[qi].tex_height=v2BoHeights[s];
   qds[qi].uv_in_pixels=1U;
   qds[qi].rsw_va=V2_CMD_ARENA_VA+V2_OFF_QUAD_RSWS+qi*64U;
   if(req->flags & I9100_MALI_BATCH_FLAG_SCISSOR){
    qds[qi].has_scissor=1U;
    qds[qi].scissor_minx=req->scissor.x;qds[qi].scissor_miny=req->scissor.y;
    qds[qi].scissor_maxx=req->scissor.x+req->scissor.w;
    qds[qi].scissor_maxy=req->scissor.y+req->scissor.h;
   }
  }
  struct i9100_mali_quad_batch_addrs addrs={
   V2_CMD_ARENA_VA+V2_OFF_UNIF_ZERO,V2_CMD_ARENA_VA+V2_OFF_VS_UV_SHADER,
   V2_CMD_ARENA_VA+V2_OFF_POS_IN,V2_CMD_ARENA_VA+V2_OFF_UV_IN,
   V2_CMD_ARENA_VA+V2_OFF_POS_OUT,V2_CMD_ARENA_VA+V2_OFF_UV_OUT,
   V2_CMD_ARENA_VA+V2_OFF_ATTR_IN,V2_CMD_ARENA_VA+V2_OFF_ATTR_OUT
  };
  struct i9100_mali_quad_batch_out qout;
  bzero(&qout,sizeof(qout));
  qout.pos_in=(float *)(cmdBase+V2_OFF_POS_IN);qout.pos_in_cap=(I9100_MALI_V2_MAX_QUADS+1U)*I9100_MALI_QUAD_FLOATS_PER_QUAD;
  qout.uv_in=(float *)(cmdBase+V2_OFF_UV_IN);qout.uv_in_cap=(I9100_MALI_V2_MAX_QUADS+1U)*I9100_MALI_QUAD_FLOATS_PER_QUAD;
  qout.attr_in=(uint32_t *)(cmdBase+V2_OFF_ATTR_IN);
  qout.attr_out=(uint32_t *)(cmdBase+V2_OFF_ATTR_OUT);
  qout.vs_cmd=(uint32_t *)(cmdBase+V2_OFF_VS_CMD);qout.vs_cmd_cap=64U;
  qout.plbu_cmd=plbuCmd+plbuHeadWords;qout.plbu_cmd_cap=900U;
  if(i9100_mali_emit_quad_batch(fb.width,fb.height,qds,qBase+req->quad_count,&addrs,&qout)!=I9100_MALI_QUAD_OK){
   i9100_mali_pm_release_job(&v2Pm,nowMs);
   rep->status=I9100_MALI_V2_ERR_BAD_RECT;
   rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
   IOLockUnlock(submitLock);return kIOReturnSuccess;
  }
  vsCmdWords=qout.vs_cmd_words;
  plbuTotalWords=plbuHeadWords+qout.plbu_cmd_words;
 }else{
  plbuCmd[plbuTotalWords++]=0U;
  plbuCmd[plbuTotalWords++]=0x50000000U;
 }
 uint64_t fenceSeq=0;
 int rc=i9100_mali_job_begin(&v2BoTable,jobHandles,jobCount,&fenceSeq);
 if(rc!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_HW_FAIL;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 struct i9100_mali_v2_exec_params ep;
 bzero(&ep,sizeof(ep));
 ep.pd_pa=v2Vm.pd_pa;
 ep.has_vs=(req->quad_count>0U)?1U:0U;
 ep.vs_start_va=V2_CMD_ARENA_VA+V2_OFF_VS_CMD;
 ep.vs_end_va=ep.vs_start_va+vsCmdWords*4U;
 ep.plbu_start_va=V2_CMD_ARENA_VA+V2_OFF_PLBU_CMD;
 ep.plbu_end_va=ep.plbu_start_va+plbuTotalWords*4U;
 ep.heap_start_va=V2_CMD_ARENA_VA+V2_OFF_GP_HEAP;
 ep.heap_end_va=ep.heap_start_va+0x10000U;
 for(unsigned c=0;c<I9100_MALI_MAX_PP;c++){
  ep.pp_stream_va[c]=V2_CMD_ARENA_VA+V2_OFF_PP_STREAMS+ppOffsets[c];
  ep.pp_stack_va[c]=V2_CMD_ARENA_VA+V2_OFF_PP_STACK0+c*I9100_MALI_PAGE_SIZE;
 }
 ep.clear_rsw_va=V2_CMD_ARENA_VA+V2_OFF_CLEAR_RSW;
 ep.pp_stack_size=I9100_MALI_PAGE_SIZE;
 ep.clear_bgra=(req->flags & I9100_MALI_BATCH_FLAG_CLEAR)?req->clear_bgra:0xFF000000U;
 ep.target_va=v2BoGpuVas[dstSlot];
 struct i9100_mali_zc_decision zcDec;
 bzero(&zcDec,sizeof(zcDec));
 if(v2ZcState.enabled && v2FimdFbMapped){
  struct i9100_mali_zc_target_req zcReq;
  zcReq.width=fb.width;
  zcReq.height=fb.height;
  zcReq.stride_bytes=fb.stride;
  zcReq.pixel_format=I9100_MALI_ZC_PIXFMT_BGRA8888;
  zcReq.is_scanout=v2BoScanoutNc[dstSlot]?1U:0U;
  zcReq.enable_dither=0U;
  zcReq.fallback_va=v2BoGpuVas[dstSlot];
  if(i9100_mali_zc_prepare_target(&v2ZcState,&zcReq,&zcDec)==I9100_MALI_ZC_OK && zcDec.use_zerocopy)
   ep.target_va=zcDec.target_va;
 }
 ep.use_267_mhz=i9100_mali_267_enabled;
 ep.fb=fb;
 i9100_mali_io io={this,read,write,delay,barrier,pmicRead,pmicWrite};
 struct i9100_mali_v2_exec_result eres;
 bool wasWarmPre=(v2Warm.powered!=0U);
 uint64_t execT0=ios7i9100_display_timebase();
 int hwErr=i9100_mali_v2_exec_4pp_warm(&io,&v2Warm,&ep,&eres);
 uint64_t execT1=ios7i9100_display_timebase();
 uint32_t execUs=(execT1>=execT0)?(uint32_t)((execT1-execT0)/24ULL):0U;
 g_flight_mali_exec_us_total+=execUs;
 if(execUs>i9100_gpu_flight_ring.mali_exec_us_max)i9100_gpu_flight_ring.mali_exec_us_max=execUs;
 if(wasWarmPre)i9100_gpu_flight_ring.warm_hits++;else i9100_gpu_flight_ring.cold_hits++;
 if(eres.gp_irq)i9100_mali_observation.gp_irq++;
 if(eres.pp_done_mask)i9100_mali_observation.pp_irq++;
 if(eres.mmu_fault_mask)i9100_mali_observation.mmu_fault|=eres.mmu_fault_mask;
 uint32_t freedCount=0;
 (void)i9100_mali_job_complete(&v2BoTable,&v2Vm,fenceSeq,eres.stop_bus_failed?1:0,&freedCount);
 i9100_mali_pm_release_job(&v2Pm,nowMs);
 if(hwErr==I9100_MALI_OK){
  if(zcDec.use_zerocopy){
   uint32_t zcFrontPa=0U;
   (void)i9100_mali_zc_commit_swap(&v2ZcState,zcDec.buf_idx,&zcFrontPa);
  }
  i9100_mali_gl_shim_diag.submit_ok++;
  i9100_mali_user_completed=++submissions;
  g_flight_quad_total+=req->quad_count;
  if(v2BoScanoutNc[dstSlot]){
   g_flight_last_dst_bo=req->dst_bo_handle;
   g_flight_last_batch_flags=req->flags | ((req->quad_count>0U && (((req->flags & I9100_MALI_BATCH_FLAG_CLEAR)==0U) || ((req->flags & I9100_MALI_BATCH_FLAG_SCISSOR)!=0U)))?0x100U:0U);
  }
  rep->status=I9100_MALI_V2_OK;
  rep->fence_seq=fenceSeq;
  /* Wave 120F: If a late GL submit arrived while display is already blanked, power Mali
   * back down immediately so BUCK2 + 267MHz G3D can NEVER remain hot/draining during sleep! */
  if(v2Warm.powered && ios7i9100_display_refresh_blocked()){
   uint32_t sbFail=0U;
   (void)i9100_mali_v2_power_down(&io,&v2Warm,&sbFail);
   i9100_gpu_flight_ring.idle_offs++;
   if(sbFail)v2BoTable.quarantined=1U;
  }
 }else{
  i9100_mali_user_error=hwErr;
  i9100_mali_observation.trial=eres.pp_err_diag;
  i9100_mali_observation.blends=eres.pp_err_iter;
  /* Wave 128D (AppCompat #3): Execute bounded Utgard soft-reset + IRQ clear +
   * MMU_CMD_ZAP_CACHE + L2 flush on any GP/PP timeout or MMU fault so a single
   * rogue app error never leaves Mali-400 stuck for SpringBoard. */
  if(v2Warm.powered && (hwErr==-11 || hwErr==-12 || eres.mmu_fault_mask!=0U)){
   (void)i9100_mali_wd_reset_cores(&v2Wd,I9100_MALI_WD_MASK_ALL_CORES);
  }
  rep->status=eres.stop_bus_failed?I9100_MALI_V2_ERR_QUARANTINED:
              (hwErr==-11 || hwErr==-12)?I9100_MALI_V2_ERR_TIMEOUT:I9100_MALI_V2_ERR_HW_FAIL;
  i9100_mali_gl_shim_diag.submit_last_err=rep->status;
  rep->fence_seq=0ULL;
 }
 rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
 IOLockUnlock(submitLock);
 return kIOReturnSuccess;
}

/* Wave 119A + Wave 120A: Double-buffered hardware Mali-400 MP4 4xPP bilinear downsample
 * 720x1200 -> 480x800 into alternating FB0 (0x09800000) <-> FB1 (0x09A00000) so FIMD I80
 * NEVER scans out a buffer while Mali-400 PP is clearing/rendering it! */
int IOS7I9100Mali::scalePresentToFimd(uint32_t srcPhys,uint32_t srcW,uint32_t srcH,uint32_t srcStride,
                                      uint32_t *outFbPhys,void **outFbKva)
{
 if(outFbPhys)*outFbPhys=0U;
 if(outFbKva)*outFbKva=0;
 if(!srcPhys || srcW<2U || srcH<2U || srcW>I9100_MALI_V2_MAX_DIM || srcH>I9100_MALI_V2_MAX_DIM)return 0;
 if((srcStride & 63U)!=0U || srcStride<srcW*4U)return 0;
 IOLockLock(submitLock);
 if(!v2Ready || v2BoTable.quarantined || i9100_mali_pm_is_quarantined(&v2Pm) ||
    !v2CmdArena || !v2CmdArena->getBytesNoCopy()){
  IOLockUnlock(submitLock);return 0;
 }
 reapDeadV2BoSlotsLocked();
 if(!v2FimdFbMapped){
  uint32_t fbPa=ios7i9100_display_fb_physical();
  if(!fbPa || (fbPa & 0xFFFU)!=0U){IOLockUnlock(submitLock);return 0;}
  const uint32_t kFbPages=375U; /* 480 * 800 * 4 = 1,536,000 B = 375 * 4096 */
  uint32_t *fbPas=(uint32_t *)IOMalloc(kFbPages*sizeof(uint32_t));
  if(!fbPas){IOLockUnlock(submitLock);return 0;}
  for(uint32_t p=0;p<kFbPages;p++)fbPas[p]=fbPa+p*I9100_MALI_PAGE_SIZE;
  int mrc=i9100_mali_vm_map_pages(&v2Vm,V2_FIMD_FB0_VA,fbPas,kFbPages,I9100_MALI_VM_RW_UNCACHED);
  if(mrc!=I9100_MALI_OK){IOFree(fbPas,kFbPages*sizeof(uint32_t));IOLockUnlock(submitLock);return 0;}
  v2FimdFbPa[0]=fbPa;
  v2FimdFbKva[0]=ios7i9100_display_fb_kva();
  (void)i9100_mali_zc_register_fb(&v2ZcState,0U,V2_FIMD_FB0_VA,fbPa,kFbPages*I9100_MALI_PAGE_SIZE);
  /* OracleDiff-G1 P0-K2: Allocate contiguous uncached FB1 backbuffer for ping-pong
   * FIMD double-buffering so Mali-400 PP never overwrites the active I80 scanout FB.
   * Gracefully falls back to single-buffer FB0 if allocation/mapping fails. */
  v2FimdDoubleBuf=false;
  v2FimdBackIdx=0U;
  if(!v2FimdFb1Desc){
   const uint32_t kFbBytes=kFbPages*I9100_MALI_PAGE_SIZE;
   IOBufferMemoryDescriptor *fb1Desc=IOBufferMemoryDescriptor::withOptions(
    kIODirectionInOut|kIOMemoryPhysicallyContiguous|kIOMapInhibitCache,
    kFbBytes,I9100_MALI_PAGE_SIZE);
   if(fb1Desc && fb1Desc->prepare(kIODirectionInOut)==kIOReturnSuccess){
    IOByteCount fb1Len=0;
    addr64_t fb1Pa=fb1Desc->getPhysicalSegment(0,&fb1Len);
    void *fb1Kva=fb1Desc->getBytesNoCopy();
    if(fb1Kva && fb1Pa && fb1Pa<=0xffffffffULL && (fb1Pa & 0xFFFULL)==0ULL && fb1Len>=kFbBytes){
     for(uint32_t p=0;p<kFbPages;p++){
      uint32_t pPa=(uint32_t)(fb1Pa+(uint64_t)p*I9100_MALI_PAGE_SIZE);
      pmap_set_cache_attributes((ppnum_t)(pPa>>12),
       VM_MEM_COHERENT|VM_MEM_NOT_CACHEABLE|VM_MEM_GUARDED);
      fbPas[p]=pPa;
     }
     if(i9100_mali_vm_map_pages(&v2Vm,V2_FIMD_FB1_VA,fbPas,kFbPages,I9100_MALI_VM_RW_UNCACHED)==I9100_MALI_OK){
      bzero(fb1Kva,kFbBytes);
      v2FimdFb1Desc=fb1Desc;
      v2FimdFbPa[1]=(uint32_t)fb1Pa;
      v2FimdFbKva[1]=fb1Kva;
      v2FimdBackIdx=1U; /* First HW-scaled frame renders into FB1 while FB0 is live */
      v2FimdDoubleBuf=true;
      (void)i9100_mali_zc_register_fb(&v2ZcState,1U,V2_FIMD_FB1_VA,(uint32_t)fb1Pa,kFbBytes);
      IOLog("I9100 Mali P0-K2: FIMD double-buffer enabled fb0=0x%08x fb1=0x%08x\n",
            v2FimdFbPa[0],v2FimdFbPa[1]);
     } else {
      fb1Desc->complete(kIODirectionInOut);
      fb1Desc->release();
     }
    } else {
     fb1Desc->complete(kIODirectionInOut);
     fb1Desc->release();
    }
   } else if(fb1Desc){
    fb1Desc->release();
   }
  }
  v2FimdFbMapped=true;
  IOFree(fbPas,kFbPages*sizeof(uint32_t));
 }
 uint32_t useIdx=v2FimdDoubleBuf?(v2FimdBackIdx & 1U):0U;
 uint32_t targetVa=(useIdx==1U)?V2_FIMD_FB1_VA:V2_FIMD_FB0_VA;
 int srcSlot=-1;
 uint32_t srcSpan=(srcStride*srcH>0U)?((srcStride*srcH-1U)&~4095U):0U;
 for(unsigned i=0;i<I9100_MALI_MAX_BOS;i++){
  if(v2BoHandles[i] && v2BoScanoutNc[i] && v2BoPhys[i]==srcPhys && v2BoGpuVas[i]!=0U &&
     ((v2BoGpuVas[i] & 63U)==0U) &&
     v2BoWidths[i]==srcW && v2BoHeights[i]==srcH && v2BoStrides[i]==srcStride &&
     (uint64_t)v2BoAllocBytes[i]>=(uint64_t)srcStride*(uint64_t)srcH){
   uint32_t p0=0U,pLast=0U;
   if(i9100_mali_vm_translate(&v2Vm,v2BoGpuVas[i],&p0,0)==I9100_MALI_OK &&
      p0==srcPhys &&
      i9100_mali_vm_translate(&v2Vm,v2BoGpuVas[i]+srcSpan,&pLast,0)==I9100_MALI_OK){
    srcSlot=(int)i;
    break;
   }
  }
 }
 if(srcSlot<0){IOLockUnlock(submitLock);return 0;}
 {
  uint32_t tp0=0U,tpLast=0U;
  if(i9100_mali_vm_translate(&v2Vm,targetVa,&tp0,0)!=I9100_MALI_OK ||
     i9100_mali_vm_translate(&v2Vm,targetVa+374U*I9100_MALI_PAGE_SIZE,&tpLast,0)!=I9100_MALI_OK){
   IOLockUnlock(submitLock);return 0;
  }
 }
 uint64_t nowMs=bridgeNowTicks(this);
 if(i9100_mali_pm_acquire_job(&v2Pm,nowMs)!=I9100_MALI_PM_OK){
  IOLockUnlock(submitLock);return 0;
 }
 struct i9100_mali_fb_info fb;
 if(i9100_mali_calc_fb_info(480U,800U,1920U,I9100_MALI_PLB_MAX_BLK,&fb)!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  IOLockUnlock(submitLock);return 0;
 }
 uint8_t *cmdBase=(uint8_t *)v2CmdArena->getBytesNoCopy();
 uint32_t *gpStream=(uint32_t *)(cmdBase+V2_OFF_GP_STREAM);
 for(uint32_t b=0;b<fb.block_num;b++)
  gpStream[b]=V2_CMD_ARENA_VA+V2_OFF_PLB_BASE+b*I9100_MALI_PLB_BLK_SIZE;
 bzero(cmdBase+V2_OFF_PLB_BASE,fb.plb_bytes);
 uint32_t ppOffsets[I9100_MALI_MAX_PP]={0};
 uint32_t ppWords[I9100_MALI_MAX_PP]={0};
 if(i9100_mali_build_pp_streams(&fb,I9100_MALI_MAX_PP,V2_CMD_ARENA_VA+V2_OFF_PLB_BASE,
                                (uint32_t *)(cmdBase+V2_OFF_PP_STREAMS),0x10000U,
                                ppOffsets,ppWords)!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  IOLockUnlock(submitLock);return 0;
 }
 uint32_t *plbuCmd=(uint32_t *)(cmdBase+V2_OFF_PLBU_CMD);
 uint32_t plbuHeadWords=0;
 if(i9100_mali_build_plbu_head(&fb,V2_CMD_ARENA_VA+V2_OFF_GP_STREAM,
                               plbuCmd,16U,&plbuHeadWords)!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  IOLockUnlock(submitLock);return 0;
 }
 struct i9100_mali_tex_params tp;
 tp.width=srcW;tp.height=srcH;tp.stride=srcStride;
 tp.texel_va=v2BoGpuVas[srcSlot];
 tp.filter=I9100_MALI_TEX_FILTER_LINEAR;
 tp.unnorm_coords=0;
 tp.wrap_s=I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE;
 tp.wrap_t=I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE;
 uint32_t *texDesc=(uint32_t *)(cmdBase+V2_OFF_TEX_DESCS);
 uint32_t *texList=(uint32_t *)(cmdBase+V2_OFF_TEX_LIST);
 uint32_t *rsw=(uint32_t *)(cmdBase+V2_OFF_QUAD_RSWS);
 if(i9100_mali_pack_tex_desc_bgra8888(&tp,texDesc)!=I9100_MALI_QUAD_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  IOLockUnlock(submitLock);return 0;
 }
 *texList=V2_CMD_ARENA_VA+V2_OFF_TEX_DESCS;
 (void)i9100_mali_pack_rsw_quad(V2_CMD_ARENA_VA+V2_OFF_FS_TEX_SHADER,
                                V2_CMD_ARENA_VA+V2_OFF_TEX_LIST,
                                V2_CMD_ARENA_VA+V2_OFF_UV_OUT,0U,rsw);
 struct i9100_mali_quad_desc qd;
 bzero(&qd,sizeof(qd));
 union{float f;uint32_t u;}fz,fw,fh,fsw,fsh;
 fz.u=u32_to_f32_bits(0U);fw.u=u32_to_f32_bits(480U);fh.u=u32_to_f32_bits(800U);
 fsw.u=u32_to_f32_bits(srcW);fsh.u=u32_to_f32_bits(srcH);
 qd.dst_x=fz.f;qd.dst_y=fz.f;qd.dst_w=fw.f;qd.dst_h=fh.f;
 qd.u0=fz.f;qd.v0=fz.f;qd.u1=fsw.f;qd.v1=fsh.f;
 qd.tex_width=srcW;qd.tex_height=srcH;
 qd.uv_in_pixels=1U;qd.rsw_va=V2_CMD_ARENA_VA+V2_OFF_QUAD_RSWS;
 struct i9100_mali_quad_batch_addrs addrs={
  V2_CMD_ARENA_VA+V2_OFF_UNIF_ZERO,V2_CMD_ARENA_VA+V2_OFF_VS_UV_SHADER,
  V2_CMD_ARENA_VA+V2_OFF_POS_IN,V2_CMD_ARENA_VA+V2_OFF_UV_IN,
  V2_CMD_ARENA_VA+V2_OFF_POS_OUT,V2_CMD_ARENA_VA+V2_OFF_UV_OUT,
  V2_CMD_ARENA_VA+V2_OFF_ATTR_IN,V2_CMD_ARENA_VA+V2_OFF_ATTR_OUT
 };
 struct i9100_mali_quad_batch_out qout;
 bzero(&qout,sizeof(qout));
 qout.pos_in=(float *)(cmdBase+V2_OFF_POS_IN);qout.pos_in_cap=I9100_MALI_QUAD_FLOATS_PER_QUAD*2U;
 qout.uv_in=(float *)(cmdBase+V2_OFF_UV_IN);qout.uv_in_cap=I9100_MALI_QUAD_FLOATS_PER_QUAD*2U;
 qout.attr_in=(uint32_t *)(cmdBase+V2_OFF_ATTR_IN);
 qout.attr_out=(uint32_t *)(cmdBase+V2_OFF_ATTR_OUT);
 qout.vs_cmd=(uint32_t *)(cmdBase+V2_OFF_VS_CMD);qout.vs_cmd_cap=64U;
 qout.plbu_cmd=plbuCmd+plbuHeadWords;qout.plbu_cmd_cap=900U;
 if(i9100_mali_emit_quad_batch(480U,800U,&qd,1U,&addrs,&qout)!=I9100_MALI_QUAD_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  IOLockUnlock(submitLock);return 0;
 }
 struct i9100_mali_v2_exec_params ep;
 bzero(&ep,sizeof(ep));
 ep.pd_pa=v2Vm.pd_pa;
 ep.has_vs=1U;
 ep.vs_start_va=V2_CMD_ARENA_VA+V2_OFF_VS_CMD;
 ep.vs_end_va=ep.vs_start_va+qout.vs_cmd_words*4U;
 ep.plbu_start_va=V2_CMD_ARENA_VA+V2_OFF_PLBU_CMD;
 ep.plbu_end_va=ep.plbu_start_va+(plbuHeadWords+qout.plbu_cmd_words)*4U;
 ep.heap_start_va=V2_CMD_ARENA_VA+V2_OFF_GP_HEAP;
 ep.heap_end_va=ep.heap_start_va+0x10000U;
 for(unsigned c=0;c<I9100_MALI_MAX_PP;c++){
  ep.pp_stream_va[c]=V2_CMD_ARENA_VA+V2_OFF_PP_STREAMS+ppOffsets[c];
  ep.pp_stack_va[c]=V2_CMD_ARENA_VA+V2_OFF_PP_STACK0+c*I9100_MALI_PAGE_SIZE;
 }
 ep.clear_rsw_va=V2_CMD_ARENA_VA+V2_OFF_CLEAR_RSW;
 ep.pp_stack_size=I9100_MALI_PAGE_SIZE;
 ep.clear_bgra=0xFF000000U;
 ep.target_va=targetVa;
 ep.use_267_mhz=i9100_mali_267_enabled;
 ep.fb=fb;
 i9100_mali_io io={this,read,write,delay,barrier,pmicRead,pmicWrite};
 struct i9100_mali_v2_exec_result eres;
 bool wasWarmPre=(v2Warm.powered!=0U);
 uint64_t execT0=ios7i9100_display_timebase();
 int hwErr=i9100_mali_v2_exec_4pp_warm(&io,&v2Warm,&ep,&eres);
 uint64_t execT1=ios7i9100_display_timebase();
 uint32_t execUs=(execT1>=execT0)?(uint32_t)((execT1-execT0)/24ULL):0U;
 g_flight_mali_exec_us_total+=execUs;
 if(execUs>i9100_gpu_flight_ring.mali_exec_us_max)i9100_gpu_flight_ring.mali_exec_us_max=execUs;
 if(wasWarmPre)i9100_gpu_flight_ring.warm_hits++;else i9100_gpu_flight_ring.cold_hits++;
 if(eres.gp_irq)i9100_mali_observation.gp_irq++;
 if(eres.pp_done_mask)i9100_mali_observation.pp_irq++;
 if(eres.mmu_fault_mask)i9100_mali_observation.mmu_fault|=eres.mmu_fault_mask;
 i9100_mali_pm_release_job(&v2Pm,nowMs);
 if(hwErr!=0){
  i9100_mali_user_error=hwErr;
  i9100_mali_observation.bad_offset=v2BoGpuVas[srcSlot];
  i9100_mali_observation.actual=srcPhys;
  if(eres.stop_bus_failed)v2BoTable.quarantined=1U;
  IOLockUnlock(submitLock);return 0;
 }
 if(outFbPhys)*outFbPhys=v2FimdFbPa[useIdx];
 if(outFbKva)*outFbKva=v2FimdFbKva[useIdx];
 if(v2FimdDoubleBuf)v2FimdBackIdx=useIdx^1U;
 IOLockUnlock(submitLock);
 return 1;
}

extern "C" int ios7i9100_mali_scale_present_to_fimd(uint32_t src_phys,uint32_t src_w,
                                                    uint32_t src_h,uint32_t src_stride,
                                                    uint32_t *out_fb_phys,void **out_fb_kva)
{
 if(!gI9100MaliInstance)return 0;
 return gI9100MaliInstance->scalePresentToFimd(src_phys,src_w,src_h,src_stride,out_fb_phys,out_fb_kva);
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
IOReturn IOS7I9100Mali::handleV2BindScanout(const i9100_mali_v2_bind_scanout_req_t *req,
                                            i9100_mali_v2_bind_scanout_reply_t *rep)
{
 if(!req || !rep)return kIOReturnBadArgument;
 bzero(rep,sizeof(*rep));
 rep->version=I9100_MALI_ABI_V2_VERSION;
 int vrc=i9100_mali_v2_validate_bind_scanout_req(req);
 if(vrc!=I9100_MALI_V2_OK){rep->status=vrc;i9100_mali_gl_shim_diag.bind_last_err=vrc;return kIOReturnSuccess;}
 IOLockLock(submitLock);
 if(!v2Ready || !v2Bridge.initialized){
  rep->status=I9100_MALI_V2_ERR_HW_FAIL;
  i9100_mali_gl_shim_diag.bind_last_err=rep->status;
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 int dstSlot=findV2BoSlotLocked(req->dst_bo_handle);
 if(dstSlot<0){
  rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;
  i9100_mali_gl_shim_diag.bind_last_err=rep->status;
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 uint32_t bindSid=(req->surface_id==I9100_MALI_SURFACE_ID_ACTIVE_SCANOUT)?v2BoSurfaceIds[dstSlot]:req->surface_id;
 if(!bindSid){
  rep->status=I9100_MALI_V2_ERR_BAD_SURFACE_ID;
  i9100_mali_gl_shim_diag.bind_last_err=rep->status;
  IOLockUnlock(submitLock);return kIOReturnSuccess;
 }
 uint32_t phys=v2BoPhys[dstSlot];
 uint32_t isNc=(req->flags & I9100_MALI_BIND_SCANOUT_FLAG_NONCACHEABLE)?1U:0U;
 int brc=i9100_mali_bridge_bind_scanout(&v2Bridge,bindSid,req->dst_bo_handle,
                                        phys,req->acquire_fence,req->acquire_fence,isNc);
 if(brc==I9100_MALI_BRIDGE_OK){
  i9100_mali_gl_shim_diag.bind_ok++;
  rep->status=I9100_MALI_V2_OK;
  rep->bound_phys=(uint64_t)phys;
  if(v2BoScanoutNc[dstSlot]){
   g_v2_last_presented_slot=dstSlot;
   g_v2_last_rendered_slot=-1;
  }
 }else if(brc==I9100_MALI_BRIDGE_ERR_QUARANTINED){
  rep->status=I9100_MALI_V2_ERR_QUARANTINED;
 }else if(brc==I9100_MALI_BRIDGE_ERR_NOT_FOUND){
  rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;
 }else{
  rep->status=I9100_MALI_V2_ERR_HW_FAIL;
 }
 if(rep->status!=I9100_MALI_V2_OK)i9100_mali_gl_shim_diag.bind_last_err=rep->status;
 IOLockUnlock(submitLock);
 return kIOReturnSuccess;
}
IOReturn IOS7I9100Mali::handleV2GlProbe(const i9100_mali_v2_gl_probe_req_t *req,
                                        i9100_mali_v2_gl_probe_reply_t *rep)
{
 if(!req || !rep)return kIOReturnBadArgument;
 bzero(rep,sizeof(*rep));
 rep->version=I9100_MALI_ABI_V2_VERSION;
 if(req->version!=I9100_MALI_ABI_V2_VERSION){
  rep->status=I9100_MALI_V2_ERR_BAD_VERSION;
  return kIOReturnSuccess;
 }
 i9100_mali_gl_shim_diag.probe_calls++;
 i9100_mali_gl_shim_diag.probe_flags |= req->flags;
 if(req->create_dev_hits>i9100_mali_gl_shim_diag.probe_create_dev)i9100_mali_gl_shim_diag.probe_create_dev=req->create_dev_hits;
 if(req->create_ctx_hits>i9100_mali_gl_shim_diag.probe_create_ctx)i9100_mali_gl_shim_diag.probe_create_ctx=req->create_ctx_hits;
 if(req->load_tex_hits>i9100_mali_gl_shim_diag.probe_load_tex)i9100_mali_gl_shim_diag.probe_load_tex=req->load_tex_hits;
 if(req->load_fb_hits>i9100_mali_gl_shim_diag.probe_load_fb)i9100_mali_gl_shim_diag.probe_load_fb=req->load_fb_hits;
 if(req->set_int_707_hits>i9100_mali_gl_shim_diag.probe_set_int_707)i9100_mali_gl_shim_diag.probe_set_int_707=req->set_int_707_hits;
 if(req->set_int_910_hits>i9100_mali_gl_shim_diag.probe_set_int_910)i9100_mali_gl_shim_diag.probe_set_int_910=req->set_int_910_hits;
 if(req->flush_hits>i9100_mali_gl_shim_diag.probe_flush)i9100_mali_gl_shim_diag.probe_flush=req->flush_hits;
 if(req->draw_hits>i9100_mali_gl_shim_diag.probe_draw)i9100_mali_gl_shim_diag.probe_draw=req->draw_hits;
 if(req->last_set_int_pname)i9100_mali_gl_shim_diag.probe_last_pname=req->last_set_int_pname;
 if(req->last_surf_id)i9100_mali_gl_shim_diag.probe_last_surf_id=req->last_surf_id;
 i9100_mali_gl_shim_diag.probe_open_kr=req->open_kr;
 if(req->first_unknown_get_int_pname && !i9100_mali_gl_shim_diag.probe_get_int_unknown_pname){
  i9100_mali_gl_shim_diag.probe_get_int_unknown_pname=req->first_unknown_get_int_pname;
  i9100_mali_gl_shim_diag.probe_get_int_fail_rc=req->get_int_fail_rc;
 }
 if(req->last_call_trace)i9100_mali_gl_shim_diag.probe_last_call_trace=req->last_call_trace;
 if((req->flags & I9100_MALI_GL_PROBE_SKIP_NO_DST)!=0U)i9100_mali_gl_shim_diag.skip_no_dst++;
 if((req->flags & I9100_MALI_GL_PROBE_SKIP_NOT_DIRTY)!=0U)i9100_mali_gl_shim_diag.skip_not_dirty++;
 rep->status=I9100_MALI_V2_OK;
 rep->probe_calls=i9100_mali_gl_shim_diag.probe_calls;
 return kIOReturnSuccess;
}
IOReturn IOS7I9100Mali::handleV2GeomDiag(const i9100_mali_v2_geom_diag_req_t *req,
                                         i9100_mali_v2_geom_diag_reply_t *rep)
{
 if(!req || !rep)return kIOReturnBadArgument;
 bzero(rep,sizeof(*rep));
 rep->version=I9100_MALI_ABI_V2_VERSION;
 if(req->version!=I9100_MALI_ABI_V2_VERSION){
  rep->status=I9100_MALI_V2_ERR_BAD_VERSION;
  return kIOReturnSuccess;
 }
 i9100_mali_geom_diag.report_calls++;
 if(req->es2_draw_calls>i9100_mali_geom_diag.es2_draw_calls)i9100_mali_geom_diag.es2_draw_calls=req->es2_draw_calls;
 if(req->va_draw_calls>i9100_mali_geom_diag.va_draw_calls)i9100_mali_geom_diag.va_draw_calls=req->va_draw_calls;
 if(req->prim_draw_calls>i9100_mali_geom_diag.prim_draw_calls)i9100_mali_geom_diag.prim_draw_calls=req->prim_draw_calls;
 if(req->geom_ok_calls>i9100_mali_geom_diag.geom_ok_calls)i9100_mali_geom_diag.geom_ok_calls=req->geom_ok_calls;
 if(req->scissor_culled_calls>i9100_mali_geom_diag.scissor_culled_calls)i9100_mali_geom_diag.scissor_culled_calls=req->scissor_culled_calls;
 i9100_mali_geom_diag.geom_reject_mask |= req->geom_reject_mask;
 if(req->first_reject_reason!=0xFFFFFFFFU && i9100_mali_geom_diag.first_reject_reason==0xFFFFFFFFU){
  i9100_mali_geom_diag.first_reject_reason=req->first_reject_reason;
  i9100_mali_geom_diag.snap_is_indexed=req->snap_is_indexed;
  i9100_mali_geom_diag.snap_mode=req->snap_mode;
  i9100_mali_geom_diag.snap_first=req->snap_first;
  i9100_mali_geom_diag.snap_count=req->snap_count;
  i9100_mali_geom_diag.snap_es2_enabled_mask=req->snap_es2_enabled_mask;
  i9100_mali_geom_diag.snap_vp_w_bits=req->snap_vp_w_bits;
  i9100_mali_geom_diag.snap_vp_h_bits=req->snap_vp_h_bits;
  i9100_mali_geom_diag.snap_uniform_count=req->snap_uniform_count;
  i9100_mali_geom_diag.snap_flags=req->snap_flags;
  i9100_mali_geom_diag.snap_mat4_slot=req->snap_mat4_slot;
  i9100_mali_geom_diag.snap_pos_pf=req->snap_pos_pf;
  i9100_mali_geom_diag.snap_pos_stride=req->snap_pos_stride;
  i9100_mali_geom_diag.snap_pos_pointer=req->snap_pos_pointer;
  i9100_mali_geom_diag.snap_vbo0_byte_size=req->snap_vbo0_byte_size;
  i9100_mali_geom_diag.snap_index_type=req->snap_index_type;
  i9100_mali_geom_diag.snap_indices_lo=req->snap_indices_lo;
  i9100_mali_geom_diag.snap_ibo_byte_size=req->snap_ibo_byte_size;
  i9100_mali_geom_diag.snap_gl_ctx_lo=req->snap_gl_ctx_lo;
  i9100_mali_geom_diag.snap_vao_lo=req->snap_vao_lo;
  i9100_mali_geom_diag.snap_prog_lo=req->snap_prog_lo;
  i9100_mali_geom_diag.snap_subcode=req->snap_subcode;
  i9100_mali_geom_diag.snap_fb_wh=req->snap_fb_wh;
  i9100_mali_geom_diag.snap_src_bo_and_quads=req->snap_src_bo_and_quads;
  i9100_mali_geom_diag.snap_quad_diag=req->snap_quad_diag;
 }
 for(uint32_t qi=0;qi<4;++qi){
  for(uint32_t cj=0;cj<4;++cj){
   i9100_mali_geom_diag.ok_dst_rects[qi][cj]=req->ok_dst_rects[qi][cj];
   i9100_mali_geom_diag.ok_src_rects[qi][cj]=req->ok_src_rects[qi][cj];
   i9100_mali_geom_diag.ok_quad_meta[qi][cj]=req->ok_quad_meta[qi][cj];
  }
 }
 if(req->cpu_upload_ok>i9100_mali_geom_diag.cpu_upload_ok)
  i9100_mali_geom_diag.cpu_upload_ok=req->cpu_upload_ok;
 i9100_mali_geom_diag.cpu_upload_fail_mask |= req->cpu_upload_fail_mask;
 if(req->cpu_upload_last_err!=0)
  i9100_mali_geom_diag.cpu_upload_last_err=req->cpu_upload_last_err;
 if(req->cpu_upload_fail_mask!=0U && i9100_mali_geom_diag.cpu_fail_w_h_flags_fmt[0]==0U &&
    i9100_mali_geom_diag.cpu_fail_w_h_flags_fmt[3]==0U){
  for(uint32_t k=0;k<4;++k)
   i9100_mali_geom_diag.cpu_fail_w_h_flags_fmt[k]=req->cpu_fail_w_h_flags_fmt[k];
 }
 if(req->black_clear_guarded>i9100_mali_geom_diag.black_clear_guarded)
  i9100_mali_geom_diag.black_clear_guarded=req->black_clear_guarded;
 rep->status=I9100_MALI_V2_OK;
 rep->report_calls=i9100_mali_geom_diag.report_calls;
 return kIOReturnSuccess;
}
IOReturn IOS7I9100Mali::handleV2BoUpload(const i9100_mali_v2_bo_upload_req_t *req,
                                         i9100_mali_v2_bo_upload_reply_t *rep)
{
 if(!req || !rep)return kIOReturnBadArgument;
 bzero(rep,sizeof(*rep));
 rep->version=I9100_MALI_ABI_V2_VERSION;
 int vrc=i9100_mali_v2_validate_bo_upload_req(req);
 if(vrc!=I9100_MALI_V2_OK){rep->status=vrc;return kIOReturnSuccess;}
 IOLockLock(submitLock);
 if(!v2Ready || v2BoTable.quarantined || i9100_mali_pm_is_quarantined(&v2Pm)){
  rep->status=I9100_MALI_V2_ERR_QUARANTINED;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 int slot=findV2BoSlotLocked(req->bo_handle);
 if(slot<0 || v2BoImported[slot] || !v2BoDescs[slot] || !isV2BoLiveLocked(req->bo_handle)){
  rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 if(req->dst_stride!=v2BoStrides[slot] || req->width>v2BoWidths[slot] || req->height>v2BoHeights[slot]){
  rep->status=I9100_MALI_V2_ERR_BAD_DIM;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 uint64_t dstNeed=(uint64_t)req->dst_offset+(uint64_t)req->height*(uint64_t)req->dst_stride;
 if(dstNeed>(uint64_t)v2BoAllocBytes[slot]){
  rep->status=I9100_MALI_V2_ERR_BAD_SIZE;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 uint8_t *dstBase=(uint8_t *)v2BoDescs[slot]->getBytesNoCopy();
 if(!dstBase){
  rep->status=I9100_MALI_V2_ERR_HW_FAIL;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 uint32_t rowBytes=req->width*4U;
 int copyErr=0;
 if(req->src_stride==req->dst_stride){
  copyErr=copyin((user_addr_t)req->src_user_va,dstBase+req->dst_offset,(vm_size_t)(req->height*req->dst_stride));
 }else{
  for(uint32_t r=0;r<req->height && !copyErr;r++){
   copyErr=copyin((user_addr_t)(req->src_user_va+(uint64_t)r*(uint64_t)req->src_stride),
                  dstBase+req->dst_offset+(uint64_t)r*(uint64_t)req->dst_stride,(vm_size_t)rowBytes);
  }
 }
 asm volatile("dsb" ::: "memory");
 IOLockUnlock(submitLock);
 if(copyErr!=0){rep->status=I9100_MALI_V2_ERR_NULL_PTR;return kIOReturnSuccess;}
 rep->status=I9100_MALI_V2_OK;
 rep->bytes_copied=rowBytes*req->height;
 return kIOReturnSuccess;
}
IOReturn IOS7I9100Mali::handleV2DropDiag(const i9100_mali_v2_drop_diag_req_t *req,
                                         i9100_mali_v2_drop_diag_reply_t *rep)
{
 if(!req || !rep)return kIOReturnBadArgument;
 bzero(rep,sizeof(*rep));
 rep->version=I9100_MALI_ABI_V2_VERSION;
 if(req->version!=I9100_MALI_ABI_V2_VERSION){
  rep->status=I9100_MALI_V2_ERR_BAD_VERSION;
  return kIOReturnSuccess;
 }
 g_drop_diag_reports++;
 i9100_mali_drop_diag.version=req->version;
 for(uint32_t i=0;i<8U;++i){
  if(req->drop_counts[i]>i9100_mali_drop_diag.drop_counts[i])
   i9100_mali_drop_diag.drop_counts[i]=req->drop_counts[i];
 }
 if(req->ok_solid_vcolor>i9100_mali_drop_diag.ok_solid_vcolor)
  i9100_mali_drop_diag.ok_solid_vcolor=req->ok_solid_vcolor;
 if(req->ok_alpha_mask_vcol>i9100_mali_drop_diag.ok_alpha_mask_vcol)
  i9100_mali_drop_diag.ok_alpha_mask_vcol=req->ok_alpha_mask_vcol;
 if(req->ok_alpha_mask_novc>i9100_mali_drop_diag.ok_alpha_mask_novc)
  i9100_mali_drop_diag.ok_alpha_mask_novc=req->ok_alpha_mask_novc;
 if(req->ok_rgba_with_vcol>i9100_mali_drop_diag.ok_rgba_with_vcol)
  i9100_mali_drop_diag.ok_rgba_with_vcol=req->ok_rgba_with_vcol;
 uint32_t sc=(req->sample_count<=8U)?req->sample_count:8U;
 if(sc>i9100_mali_drop_diag.sample_count){
  for(uint32_t s=i9100_mali_drop_diag.sample_count;s<sc;++s){
   const uint32_t *src=(const uint32_t *)&req->samples[s];
   volatile uint32_t *dst=(volatile uint32_t *)&i9100_mali_drop_diag.samples[s];
   for(uint32_t w=0;w<sizeof(i9100_mali_drop_sample_t)/4U;++w)dst[w]=src[w];
  }
  i9100_mali_drop_diag.sample_count=sc;
 }
 i9100_mali_drop_diag.reserved0=g_drop_diag_reports;
 rep->status=I9100_MALI_V2_OK;
 rep->report_calls=g_drop_diag_reports;
 return kIOReturnSuccess;
}
class IOS7I9100MaliClient : public IOUserClient {
 OSDeclareDefaultStructors(IOS7I9100MaliClient)
public:
 virtual IOReturn clientClose(void){
  IOS7I9100Mali *gpu=OSDynamicCast(IOS7I9100Mali,getProvider());
  if(gpu)gpu->handleClientClose();
  terminate();return kIOReturnSuccess;
 }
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
 if(selector==I9100_MALI_SELECTOR_BIND_SCANOUT){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_v2_bind_scanout_req_t) ||
     a->structureOutputSize!=sizeof(i9100_mali_v2_bind_scanout_reply_t))return kIOReturnBadArgument;
  return gpu->handleV2BindScanout((const i9100_mali_v2_bind_scanout_req_t *)a->structureInput,
                                  (i9100_mali_v2_bind_scanout_reply_t *)a->structureOutput);
 }
 if(selector==I9100_MALI_SELECTOR_GL_PROBE){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_v2_gl_probe_req_t) ||
     a->structureOutputSize!=sizeof(i9100_mali_v2_gl_probe_reply_t))return kIOReturnBadArgument;
  return gpu->handleV2GlProbe((const i9100_mali_v2_gl_probe_req_t *)a->structureInput,
                              (i9100_mali_v2_gl_probe_reply_t *)a->structureOutput);
 }
 if(selector==I9100_MALI_SELECTOR_GEOM_DIAG){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_v2_geom_diag_req_t) ||
     a->structureOutputSize!=sizeof(i9100_mali_v2_geom_diag_reply_t))return kIOReturnBadArgument;
  return gpu->handleV2GeomDiag((const i9100_mali_v2_geom_diag_req_t *)a->structureInput,
                               (i9100_mali_v2_geom_diag_reply_t *)a->structureOutput);
 }
 if(selector==I9100_MALI_SELECTOR_BO_UPLOAD){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_v2_bo_upload_req_t) ||
     a->structureOutputSize!=sizeof(i9100_mali_v2_bo_upload_reply_t))return kIOReturnBadArgument;
  return gpu->handleV2BoUpload((const i9100_mali_v2_bo_upload_req_t *)a->structureInput,
                               (i9100_mali_v2_bo_upload_reply_t *)a->structureOutput);
 }
 if(selector==I9100_MALI_SELECTOR_DROP_DIAG){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_v2_drop_diag_req_t) ||
     a->structureOutputSize!=sizeof(i9100_mali_v2_drop_diag_reply_t))return kIOReturnBadArgument;
  return gpu->handleV2DropDiag((const i9100_mali_v2_drop_diag_req_t *)a->structureInput,
                               (i9100_mali_v2_drop_diag_reply_t *)a->structureOutput);
 }
 if(selector==I9100_MALI_SELECTOR_SUBMIT_3D_DRAW){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_v3_submit_3d_req_t) ||
     a->structureOutputSize!=sizeof(i9100_mali_v3_submit_3d_reply_t))return kIOReturnBadArgument;
  return gpu->handleV3Submit3D((const i9100_mali_v3_submit_3d_req_t *)a->structureInput,
                               (i9100_mali_v3_submit_3d_reply_t *)a->structureOutput);
 }
 if(selector==I9100_MALI_SELECTOR_CREATE_SHADER){
  if(a->scalarInputCount || a->scalarOutputCount ||
     a->structureInputDescriptor || a->structureOutputDescriptor ||
     !a->structureInput || !a->structureOutput)return kIOReturnBadArgument;
  if(a->structureInputSize!=sizeof(i9100_mali_v3_shader_req_t) ||
     a->structureOutputSize!=sizeof(i9100_mali_v3_shader_reply_t))return kIOReturnBadArgument;
  return gpu->handleV3CreateShader((const i9100_mali_v3_shader_req_t *)a->structureInput,
                                   (i9100_mali_v3_shader_reply_t *)a->structureOutput);
 }
 return kIOReturnUnsupported;
}

IOReturn IOS7I9100Mali::handleV3CreateShader(const i9100_mali_v3_shader_req_t *req,
                                             i9100_mali_v3_shader_reply_t *rep)
{
 if(!req || !rep)return kIOReturnBadArgument;
 bzero(rep,sizeof(*rep));
 rep->version=I9100_MALI_ABI_V3_VERSION;
 if(!submitLock || !v2Ready){
  rep->status=I9100_MALI_V3_ERR_BAD_HANDLE;
  return kIOReturnSuccess;
 }
 IOLockLock(submitLock);
 uint32_t boCount=0U;
 for(uint32_t i=0U;i<I9100_MALI_MAX_BOS;i++){
  if(v2BoHandles[i] && v2BoGpuVas[i] && v2BoAllocBytes[i]){
   v3ScratchBos[boCount].handle=v2BoHandles[i];
   v3ScratchBos[boCount].gpu_va=v2BoGpuVas[i];
   v3ScratchBos[boCount].size_bytes=(uint64_t)v2BoAllocBytes[i];
   boCount++;
  }
 }
 i9100_mali_v3_lookup_ctx_t lctx;
 bzero(&lctx,sizeof(lctx));
 lctx.bos=v3ScratchBos;
 lctx.bo_count=boCount;
 lctx.shaders=v3Shaders;
 lctx.shader_count=v3ShaderCount;
 uint32_t codeVa=0U;
 int32_t rc=i9100_mali_v3_validate_shader_req(req,&lctx,&codeVa);
 if(rc!=I9100_MALI_V3_OK){
  rep->status=rc;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 uint32_t slot=(v3ShaderCount<kV3MaxShaders)?v3ShaderCount++:(v3ShaderCreateCount % kV3MaxShaders);
 uint32_t sid=v3NextShaderId++;
 if(!sid)sid=v3NextShaderId++;
 v3Shaders[slot].shader_id=sid;
 v3Shaders[slot].stage=req->stage;
 v3Shaders[slot].code_va=codeVa;
 v3Shaders[slot].code_bytes=req->code_bytes;
 v3Shaders[slot].first_inst_len=(uint8_t)req->first_inst_len;
 v3ShaderCreateCount++;
 rep->status=I9100_MALI_V3_OK;
 rep->shader_id=sid;
 IOLockUnlock(submitLock);
 return kIOReturnSuccess;
}

void IOS7I9100Mali::cleanV2BoDcacheLocked(int slot)
{
 if(slot<0 || (unsigned)slot>=I9100_MALI_MAX_BOS || v2BoScanoutNc[slot])return;
 if(!v2BoGpuVas[slot] || !v2BoAllocBytes[slot])return;
 uint32_t pages=v2BoAllocBytes[slot]>>I9100_MALI_PAGE_SHIFT;
 for(uint32_t p=0U;p<pages;p++){
  uint32_t pagePa=0U;
  if(i9100_mali_vm_translate(&v2Vm,
     v2BoGpuVas[slot]+(p<<I9100_MALI_PAGE_SHIFT),&pagePa,0)==I9100_MALI_OK){
   vm_offset_t kva=ml_static_ptovirt((vm_offset_t)pagePa);
   if(kva)clean_dcache_region(kva,I9100_MALI_PAGE_SIZE);
  }
 }
}

IOReturn IOS7I9100Mali::handleV3Submit3D(const i9100_mali_v3_submit_3d_req_t *req,
                                         i9100_mali_v3_submit_3d_reply_t *rep)
{
 if(!req || !rep)return kIOReturnBadArgument;
 bzero(rep,sizeof(*rep));
 rep->version=I9100_MALI_ABI_V3_VERSION;
 if(!submitLock || !v2Ready){
  rep->status=I9100_MALI_V3_ERR_BAD_HANDLE;
  return kIOReturnSuccess;
 }
 IOLockLock(submitLock);
 reapDeadV2BoSlotsLocked();
 if(!v2CmdArena || !v2CmdArena->getBytesNoCopy()){
  rep->status=I9100_MALI_V3_ERR_EMIT_FAIL;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  v3SubmitFailCount++;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 uint64_t nowMs=bridgeNowTicks(this);
 int pmrc=i9100_mali_pm_acquire_job(&v2Pm,nowMs);
 if(pmrc!=I9100_MALI_PM_OK){
  rep->status=(pmrc==I9100_MALI_PM_ERR_QUARANTINED)?I9100_MALI_V2_ERR_QUARANTINED:I9100_MALI_V2_ERR_SUSPENDED;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  v3SubmitFailCount++;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 uint32_t boCount=0U;
 for(uint32_t i=0U;i<I9100_MALI_MAX_BOS;i++){
  if(v2BoHandles[i] && v2BoGpuVas[i] && v2BoAllocBytes[i]){
   v3ScratchBos[boCount].handle=v2BoHandles[i];
   v3ScratchBos[boCount].gpu_va=v2BoGpuVas[i];
   v3ScratchBos[boCount].size_bytes=(uint64_t)v2BoAllocBytes[i];
   boCount++;
  }
 }
 i9100_mali_v3_lookup_ctx_t lctx;
 bzero(&lctx,sizeof(lctx));
 lctx.bos=v3ScratchBos;
 lctx.bo_count=boCount;
 lctx.shaders=v3Shaders;
 lctx.shader_count=v3ShaderCount;
 lctx.rsw_va=V2_CMD_ARENA_VA+V3_OFF_RSW;
 lctx.pos_out_va=V2_CMD_ARENA_VA+V3_OFF_POS_OUT;
 lctx.varying_va=V2_CMD_ARENA_VA+V3_OFF_VARYING_OUT;
 lctx.tex_list_va=V2_CMD_ARENA_VA+V3_OFF_TEX_LIST;
 int32_t rc=i9100_mali_v3_validate_and_emit_3d(req,&lctx,&v3ScratchEmit);
 if(rc!=I9100_MALI_V3_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=rc;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  v3SubmitFailCount++;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 int dstSlot=findV2BoSlotLocked(req->dst_color_bo);
 int vboSlot=findV2BoSlotLocked(req->vbo_bo);
 if(dstSlot<0 || vboSlot<0 || (v2BoImported[dstSlot] && !v2BoScanoutNc[dstSlot])){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V3_ERR_BAD_HANDLE;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  v3SubmitFailCount++;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 uint32_t vsVerts=req->ibo_bo?req->vertex_count:(req->vertex_start+req->vertex_count);
 if(vsVerts==0U || vsVerts>V3_MAX_SCRATCH_VERTS){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V3_ERR_BO_BOUNDS;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  v3SubmitFailCount++;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 const i9100_mali_v3_shader_info_t *vsShader=0;
 const i9100_mali_v3_shader_info_t *fsShader=0;
 for(uint32_t si=0U;si<v3ShaderCount;si++){
  if(v3Shaders[si].shader_id==req->vs_shader_id)vsShader=&v3Shaders[si];
  if(v3Shaders[si].shader_id==req->fs_shader_id)fsShader=&v3Shaders[si];
 }
 if(!vsShader || !fsShader || (vsShader->code_bytes>>4)==0U){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V3_ERR_BAD_SHADER;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  v3SubmitFailCount++;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 uint32_t colorStride=v2BoStrides[dstSlot]?v2BoStrides[dstSlot]:(req->fb_w<<2);
 struct i9100_mali_fb_info fb;
 if(i9100_mali_calc_fb_info(req->fb_w,req->fb_h,colorStride,
                            I9100_MALI_PLB_MAX_BLK,&fb)!=I9100_MALI_OK ||
    (uint64_t)fb.stride*(uint64_t)fb.height>(uint64_t)v2BoAllocBytes[dstSlot]){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V3_ERR_BAD_DIM;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  v3SubmitFailCount++;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 /* Collect job BOs and clean CPU D-cache for all cached input, shader, and target BOs */
 uint32_t jobHandles[I9100_MALI_MAX_JOB_BOS];
 uint32_t jobCount=0U;
 uint64_t cleanedMask[4]={0ULL,0ULL,0ULL,0ULL};
 int depthSlot=req->dst_depth_bo?findV2BoSlotLocked(req->dst_depth_bo):-1;
 int iboSlot=req->ibo_bo?findV2BoSlotLocked(req->ibo_bo):-1;
 int vsUboSlot=req->vs_uniform_bo?findV2BoSlotLocked(req->vs_uniform_bo):-1;
 int fsUboSlot=req->fs_uniform_bo?findV2BoSlotLocked(req->fs_uniform_bo):-1;
 int refSlots[10]={dstSlot,depthSlot,vboSlot,iboSlot,vsUboSlot,fsUboSlot,-1,-1,-1,-1};
 for(uint32_t t=0U;t<I9100_MALI_V3_MAX_TEX_UNITS;t++)
  refSlots[6U+t]=req->tex_bo[t]?findV2BoSlotLocked(req->tex_bo[t]):-1;
 for(uint32_t r=0U;r<10U;r++){
  int s=refSlots[r];
  if(s>=0 && (unsigned)s<I9100_MALI_MAX_BOS){
   if(jobCount<I9100_MALI_MAX_JOB_BOS)jobHandles[jobCount++]=v2BoHandles[s];
   if(!(cleanedMask[(unsigned)s>>6]&(1ULL<<((unsigned)s&63U)))){
    cleanedMask[(unsigned)s>>6]|=(1ULL<<((unsigned)s&63U));
    cleanV2BoDcacheLocked(s);
   }
  }
 }
 for(uint32_t i=0U;i<I9100_MALI_MAX_BOS;i++){
  if(!v2BoHandles[i] || !v2BoGpuVas[i] || !v2BoAllocBytes[i])continue;
  uint64_t bStart=(uint64_t)v2BoGpuVas[i];
  uint64_t bEnd=bStart+(uint64_t)v2BoAllocBytes[i];
  bool isShaderBo=((uint64_t)vsShader->code_va>=bStart && (uint64_t)vsShader->code_va<bEnd) ||
                  ((uint64_t)fsShader->code_va>=bStart && (uint64_t)fsShader->code_va<bEnd);
  if(isShaderBo){
   if(jobCount<I9100_MALI_MAX_JOB_BOS)jobHandles[jobCount++]=v2BoHandles[i];
   if(!(cleanedMask[i>>6]&(1ULL<<(i&63U)))){
    cleanedMask[i>>6]|=(1ULL<<(i&63U));
    cleanV2BoDcacheLocked((int)i);
   }
  }
 }
 /* Populate uncached v2CmdArena descriptors, PLB pointer table, and 4-PP Hilbert streams */
 uint8_t *cmdBase=(uint8_t *)v2CmdArena->getBytesNoCopy();
 memcpy(cmdBase+V3_OFF_RSW,v3ScratchEmit.rsw,sizeof(v3ScratchEmit.rsw));
 uint32_t *texList=(uint32_t *)(cmdBase+V3_OFF_TEX_LIST);
 bzero(texList,64U);
 for(uint32_t t=0U;t<I9100_MALI_V3_MAX_TEX_UNITS;t++){
  int ts=refSlots[6U+t];
  if(ts>=0){
   struct i9100_mali_tex_params tp;
   tp.width=v2BoWidths[ts];tp.height=v2BoHeights[ts];tp.stride=v2BoStrides[ts];
   tp.texel_va=v2BoGpuVas[ts]+v2BoTexOffsets[ts];
   tp.filter=I9100_MALI_TEX_FILTER_NEAREST;
   tp.unnorm_coords=0;
   tp.wrap_s=I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE;
   tp.wrap_t=I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE;
   uint32_t *td=(uint32_t *)(cmdBase+V3_OFF_TEX_DESCS+(t<<6));
   if(i9100_mali_pack_tex_desc_bgra8888(&tp,td)==I9100_MALI_QUAD_OK)
    texList[t]=V2_CMD_ARENA_VA+V3_OFF_TEX_DESCS+(t<<6);
  }
 }
 uint32_t *gpStream=(uint32_t *)(cmdBase+V2_OFF_GP_STREAM);
 for(uint32_t b=0U;b<fb.block_num;b++)
  gpStream[b]=V2_CMD_ARENA_VA+V2_OFF_PLB_BASE+b*I9100_MALI_PLB_BLK_SIZE;
 bzero(cmdBase+V2_OFF_PLB_BASE,fb.plb_bytes);
 uint32_t ppOffsets[I9100_MALI_MAX_PP]={0};
 uint32_t ppWords[I9100_MALI_MAX_PP]={0};
 if(i9100_mali_build_pp_streams(&fb,I9100_MALI_MAX_PP,V2_CMD_ARENA_VA+V2_OFF_PLB_BASE,
                                (uint32_t *)(cmdBase+V2_OFF_PP_STREAMS),0x10000U,
                                ppOffsets,ppWords)!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V3_ERR_EMIT_FAIL;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  v3SubmitFailCount++;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 uint32_t *plbuCmd=(uint32_t *)(cmdBase+V2_OFF_PLBU_CMD);
 uint32_t plbuHeadWords=0U;
 if(i9100_mali_build_plbu_head(&fb,V2_CMD_ARENA_VA+V2_OFF_GP_STREAM,
                               plbuCmd,16U,&plbuHeadWords)!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V3_ERR_EMIT_FAIL;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  v3SubmitFailCount++;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 memcpy(plbuCmd+plbuHeadWords,v3ScratchEmit.plbu_cmd,v3ScratchEmit.plbu_words<<2);
 uint32_t plbuTotalWords=plbuHeadWords+v3ScratchEmit.plbu_words;
 /* Build GP VS attribute descriptors and VS command stream */
 uint32_t vboVa=v2BoGpuVas[vboSlot]+req->vbo_offset;
 uint32_t vsUnifVa=(vsUboSlot>=0)?v2BoGpuVas[vsUboSlot]:(V2_CMD_ARENA_VA+V2_OFF_UNIF_ZERO);
 uint32_t *attrIn=(uint32_t *)(cmdBase+V3_OFF_ATTR_IN);
 uint32_t *attrOut=(uint32_t *)(cmdBase+V3_OFF_ATTR_OUT);
 attrIn[0]=vboVa;attrIn[1]=0x00008003U;
 attrIn[2]=(req->vbo_stride>=32U)?(vboVa+16U):vboVa;attrIn[3]=0x00008003U;
 attrOut[0]=V2_CMD_ARENA_VA+V3_OFF_POS_OUT;attrOut[1]=0x00008020U;
 attrOut[2]=V2_CMD_ARENA_VA+V3_OFF_VARYING_OUT;attrOut[3]=0x00008003U;
 uint32_t vsInstCount=(vsShader->code_bytes>>4)&0x3FFU;
 uint32_t lastInst=(vsInstCount>1U)?(vsInstCount-1U):0U;
 uint32_t *vsCmd=(uint32_t *)(cmdBase+V2_OFF_VS_CMD);
 uint32_t vi=0U;
 vsCmd[vi++]=0x00028000U;vsCmd[vi++]=0x50000000U;
 vsCmd[vi++]=0x00000001U;vsCmd[vi++]=0x50000000U;
 vsCmd[vi++]=vsUnifVa;vsCmd[vi++]=0x30020000U;
 vsCmd[vi++]=vsShader->code_va;vsCmd[vi++]=0x40000000U|(vsInstCount<<16);
 vsCmd[vi++]=(lastInst<<20)|(lastInst<<10);vsCmd[vi++]=0x10000040U;
 vsCmd[vi++]=0x01000100U;vsCmd[vi++]=0x10000042U;
 vsCmd[vi++]=0x00000003U;vsCmd[vi++]=0x10000041U;
 vsCmd[vi++]=V2_CMD_ARENA_VA+V3_OFF_ATTR_IN;vsCmd[vi++]=0x20040000U;
 vsCmd[vi++]=V2_CMD_ARENA_VA+V3_OFF_ATTR_OUT;vsCmd[vi++]=0x20040008U;
 vsCmd[vi++]=(vsVerts<<24);vsCmd[vi++]=(vsVerts>>8);
 vsCmd[vi++]=0x00000000U;vsCmd[vi++]=0x60000000U;
 vsCmd[vi++]=0x00000000U;vsCmd[vi++]=0x50000000U;
 uint64_t fenceSeq=0ULL;
 if(i9100_mali_job_begin(&v2BoTable,jobHandles,jobCount,&fenceSeq)!=I9100_MALI_OK){
  i9100_mali_pm_release_job(&v2Pm,nowMs);
  rep->status=I9100_MALI_V2_ERR_HW_FAIL;
  rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
  v3SubmitFailCount++;
  IOLockUnlock(submitLock);
  return kIOReturnSuccess;
 }
 struct i9100_mali_v2_exec_params ep;
 bzero(&ep,sizeof(ep));
 ep.pd_pa=v2Vm.pd_pa;
 ep.has_vs=1U;
 ep.vs_start_va=V2_CMD_ARENA_VA+V2_OFF_VS_CMD;
 ep.vs_end_va=ep.vs_start_va+(vi<<2);
 ep.plbu_start_va=V2_CMD_ARENA_VA+V2_OFF_PLBU_CMD;
 ep.plbu_end_va=ep.plbu_start_va+(plbuTotalWords<<2);
 ep.heap_start_va=V2_CMD_ARENA_VA+V2_OFF_GP_HEAP;
 ep.heap_end_va=ep.heap_start_va+0x10000U;
 for(unsigned c=0U;c<I9100_MALI_MAX_PP;c++){
  ep.pp_stream_va[c]=V2_CMD_ARENA_VA+V2_OFF_PP_STREAMS+ppOffsets[c];
  ep.pp_stack_va[c]=V2_CMD_ARENA_VA+V2_OFF_PP_STACK0+(c<<I9100_MALI_PAGE_SHIFT);
 }
 ep.clear_rsw_va=V2_CMD_ARENA_VA+V2_OFF_CLEAR_RSW;
 ep.pp_stack_size=I9100_MALI_PAGE_SIZE;
 ep.clear_bgra=(req->clear_flags & I9100_MALI_V3_CLEAR_COLOR)?req->clear_bgra:0xFF000000U;
 ep.target_va=v2BoGpuVas[dstSlot];
 ep.use_267_mhz=i9100_mali_267_enabled;
 ep.fb=fb;
 i9100_mali_io io={this,read,write,delay,barrier,pmicRead,pmicWrite};
 struct i9100_mali_v2_exec_result eres;
 bool wasWarmPre=(v2Warm.powered!=0U);
 int hwErr=i9100_mali_v2_exec_4pp_warm(&io,&v2Warm,&ep,&eres);
 if(wasWarmPre)i9100_gpu_flight_ring.warm_hits++;else i9100_gpu_flight_ring.cold_hits++;
 if(eres.gp_irq)i9100_mali_observation.gp_irq++;
 if(eres.pp_done_mask)i9100_mali_observation.pp_irq++;
 if(eres.mmu_fault_mask)i9100_mali_observation.mmu_fault|=eres.mmu_fault_mask;
 uint32_t freedCount=0U;
 (void)i9100_mali_job_complete(&v2BoTable,&v2Vm,fenceSeq,eres.stop_bus_failed?1:0,&freedCount);
 i9100_mali_pm_release_job(&v2Pm,nowMs);
 v3SubmitCount++;
 if(hwErr==I9100_MALI_OK){
  cleanV2BoDcacheLocked(dstSlot);
  if(depthSlot>=0)cleanV2BoDcacheLocked(depthSlot);
  barrier(this);
  v3SubmitOkCount++;
  v3LastHwErr=0;
  i9100_mali_user_completed=++submissions;
  rep->status=I9100_MALI_V3_OK;
  rep->fence_seq=fenceSeq;
  if(v2Warm.powered && ios7i9100_display_refresh_blocked()){
   uint32_t sbFail=0U;
   (void)i9100_mali_v2_power_down(&io,&v2Warm,&sbFail);
   i9100_gpu_flight_ring.idle_offs++;
   if(sbFail)v2BoTable.quarantined=1U;
  }
 }else{
  v3SubmitFailCount++;
  v3LastHwErr=hwErr;
  i9100_mali_user_error=hwErr;
  i9100_mali_observation.trial=eres.pp_err_diag;
  i9100_mali_observation.blends=eres.pp_err_iter;
  rep->status=eres.stop_bus_failed?I9100_MALI_V2_ERR_QUARANTINED:
              ((hwErr==-11 || hwErr==-12)?I9100_MALI_V2_ERR_TIMEOUT:I9100_MALI_V2_ERR_HW_FAIL);
  rep->fence_seq=0ULL;
 }
 rep->pm_state=(uint32_t)i9100_mali_pm_get_state(&v2Pm);
 IOLockUnlock(submitLock);
 return kIOReturnSuccess;
}
IOReturn IOS7I9100Mali::newUserClient(task_t task,void *security,UInt32 type,
 OSDictionary *properties,IOUserClient **handler)
{
 if(!task || !handler || type){
  i9100_mali_gl_shim_diag.uc_open_fail++;
  return kIOReturnBadArgument;
 }
 *handler=0;
 IOS7I9100MaliClient *client=new IOS7I9100MaliClient;
 if(!client){i9100_mali_gl_shim_diag.uc_open_fail++;return kIOReturnNoMemory;}
 if(!client->initWithTask(task,security,type,properties)){client->release();i9100_mali_gl_shim_diag.uc_open_fail++;return kIOReturnError;}
 if(!client->attach(this)){client->release();i9100_mali_gl_shim_diag.uc_open_fail++;return kIOReturnError;}
 if(!client->start(this)){client->detach(this);client->release();i9100_mali_gl_shim_diag.uc_open_fail++;return kIOReturnError;}
 *handler=client;
 if(submitLock){
  IOLockLock(submitLock);activeClients++;IOLockUnlock(submitLock);
 }
 i9100_mali_gl_shim_diag.uc_open_ok++;
 if(i9100_mali_gl_shim_diag.uc_open_ok<=4U){
  IOLog("IOS7I9100Mali: newUserClient ok=%u v2Enabled=%u v2Ready=%u\n",
        (unsigned)i9100_mali_gl_shim_diag.uc_open_ok,(unsigned)v2Enabled,(unsigned)v2Ready);
 }
 return kIOReturnSuccess;
}
void ios7i9100_register_mali(IOService *platform)
{
 IOS7I9100Mali *gpu=new IOS7I9100Mali;
 if(gpu && (!gpu->init() || !gpu->attach(platform) || !gpu->start(platform)))gpu->release();
}
#endif
