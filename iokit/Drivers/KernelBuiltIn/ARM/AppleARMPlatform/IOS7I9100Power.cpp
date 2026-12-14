#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <pexpert/pexpert.h>
#include <pexpert/arm/boot.h>
#include <pexpert/device_tree.h>
/* Private shared header; object-only rebuilds do not export new headers. */
#include "../../../../../pexpert/arm/i9100_usb_stats.h"
#include "../../../../../pexpert/arm/i9100_cpu_hw_diag.h"
#include "i9100_power.h"
#include "i9100_rtc_time.h"
#include "i9100_power_shared.h"
#include "i9100_low_battery.h"
#include "i9100_charge_adopt.h"
#include "i9100_charge_epoch.h"
#include "i9100_charge_diag.h"
#include "i9100_cdc_log.h"
#include "i9100_power_budget_diag.h"
#include "IOS7LeoGraphicsState.h"
extern "C" {
#include <mach/mach_time.h>
#include <mach/processor_info.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#include <machine/machine_routines.h>
#include "../../../../../bsd/sys/reboot.h"
extern int boot(int,int,char *);
volatile uint32_t i9100_lpm_poweroff_ready,i9100_lpm_poweroff_request;
static thread_call_t i9100_lpm_poweroff_call;
static void i9100_lpm_poweroff_worker(thread_call_param_t unused0,thread_call_param_t unused1)
{
 (void)unused0;(void)unused1;
 int result=boot(0,RB_HALT,0);
 i9100_lpm_poweroff_request=result?4:3;
}
void _disable_preemption(void);
void _enable_preemption(void);
/* Read-only panel diagnostics; one power workloop is the sole writer. */
volatile uint32_t i9100_power_valid,i9100_power_percent,i9100_power_mv;
volatile uint32_t i9100_power_connected,i9100_power_charging;
volatile uint32_t i9100_power_stop_uncertain;
volatile uint32_t i9100_power_revision_value=0xffffffffU;
volatile int32_t i9100_power_temp;
volatile int32_t i9100_power_reason=I9100_POWER_IO;
volatile uint32_t i9100_power_policy[10];
/* One Power start owns this publication; no new USB, timer or MMIO reader. */
volatile uint32_t i9100_charge_adopt_diag[16]={2};
/* The host PageMap reader splits at 4KiB boundaries. Keep one 128-byte
 * epoch within one physical staging request as well as masking its writer. */
volatile uint32_t i9100_charge_epoch_live[I9100_CHARGE_EPOCH_WORDS] __attribute__((aligned(128)));
extern const uint32_t i9100_power_epoch_publication_version=3;
volatile uint32_t i9100_cdc_liveness_diag[I9100_CDC_LOG_DIAG_WORDS]={1,0,I9100_USB_STATS_WORDS};
volatile uint32_t i9100_low_battery_retreat_diag[18]={1};
extern processor_t master_processor;
extern uint32_t processor_avail_count;
extern uint32_t hz_tick_interval;
extern int precise_user_kernel_time;
extern kern_return_t processor_info(processor_t, processor_flavor_t, host_t *,
    processor_info_t, mach_msg_type_number_t *);
volatile uint32_t i9100_cpu_load_diag[I9100_POWER_BUDGET_WORDS] = {
    1, 0, I9100_POWER_BUDGET_STRIDE, I9100_POWER_BUDGET_CAPACITY
};
extern volatile struct I9100CpuHwDiag i9100_cpu_hw_diag;
}

static struct i9100_cdc_log_state i9100_cdc_log_state;
static void i9100_power_epoch_publish(const struct I9100ChargeEpoch *epoch)
{
 boolean_t prior=ml_set_interrupts_enabled(FALSE);
 i9100_charge_epoch_publish(i9100_charge_epoch_live,epoch);
 ml_set_interrupts_enabled(prior);
}

struct i9100_cpu_boost_ctx {
 struct i9100_power_hw *power_hw;
 volatile uint8_t *cmu_cpu;
};
static int i9100_boost_pmic_read(void *c, unsigned reg, uint8_t *val)
{ return i9100_power_pmic_read(((struct i9100_cpu_boost_ctx *)c)->power_hw, reg, val); }
static int i9100_boost_pmic_write(void *c, unsigned reg, uint8_t val)
{ return i9100_power_pmic_write(((struct i9100_cpu_boost_ctx *)c)->power_hw, reg, val); }
static uint32_t i9100_boost_cmu_read(void *c, unsigned off)
{
 __asm__ volatile("dsb sy" ::: "memory");
 uint32_t v = *(volatile uint32_t *)(((struct i9100_cpu_boost_ctx *)c)->cmu_cpu + off);
 __asm__ volatile("dsb sy" ::: "memory");
 return v;
}
static void i9100_boost_cmu_write(void *c, unsigned off, uint32_t v)
{
 *(volatile uint32_t *)(((struct i9100_cpu_boost_ctx *)c)->cmu_cpu + off) = v;
 __asm__ volatile("dsb sy" ::: "memory");
}
static void i9100_boost_delay_us(void *, unsigned us) { IODelay(us); }
static uint32_t i9100_boost_irq_disable(void *) { return (uint32_t)ml_set_interrupts_enabled(FALSE); }
static void i9100_boost_irq_restore(void *, uint32_t prev) { (void)ml_set_interrupts_enabled(prev ? TRUE : FALSE); }

static IOLock *g_i9100_dvfs_lock = 0;
static struct i9100_power_hw *g_i9100_dvfs_hw = 0;
static IOMemoryDescriptor *g_i9100_dvfs_cmu_desc = 0;
static IOMemoryMap *g_i9100_dvfs_cmu_map = 0;
static volatile uint8_t *g_i9100_dvfs_cmu_base = 0;
static volatile uint32_t g_i9100_dvfs_ready = 0U;
static volatile uint32_t g_i9100_dvfs_faulted = 0U;

/* Wave 125F: MAX8997 RTC <-> XNU wall clock & USBCTL bridge. */
static IOLock *g_i9100_rtc_lock = 0;
static struct i9100_power_hw *g_i9100_rtc_hw = 0;
static thread_call_t g_i9100_rtc_set_call = 0;
static volatile uint32_t g_i9100_rtc_wall_synced = 0U;
extern "C" {
volatile uint32_t i9100_rtc_last_unix_secs = 0U;
volatile uint32_t i9100_rtc_last_valid = 0U;
volatile uint32_t i9100_rtc_pending_set_unix = 0U;
volatile uint32_t i9100_rtc_set_status = 0U; /* 0=idle 1=ok 2=fail 3=pending */

int i9100_rtc_get_unix_seconds(uint64_t *out_unix)
{
 if (!out_unix) return 0;
 if (!g_i9100_rtc_hw || !g_i9100_rtc_lock || ml_at_interrupt_context()) {
  if (i9100_rtc_last_valid && i9100_rtc_last_unix_secs >= (uint32_t)I9100_RTC_UNIX_EPOCH_2000) {
   *out_unix = (uint64_t)i9100_rtc_last_unix_secs;
   return 1;
  }
  return 0;
 }
 IOLockLock(g_i9100_rtc_lock);
 uint64_t s2000 = 0;
 int ok = g_i9100_rtc_hw ? i9100_power_rtc_seconds(g_i9100_rtc_hw, &s2000) : 0;
 IOLockUnlock(g_i9100_rtc_lock);
 if (!ok) return 0;
 uint64_t u = s2000 + I9100_RTC_UNIX_EPOCH_2000;
 *out_unix = u;
 i9100_rtc_last_unix_secs = (uint32_t)u;
 i9100_rtc_last_valid = 1U;
 return 1;
}

int i9100_rtc_write_hw_unix_seconds(uint32_t unix_secs)
{
 if (unix_secs < (uint32_t)I9100_RTC_UNIX_EPOCH_2000) return 0;
 if (!g_i9100_rtc_hw || !g_i9100_rtc_lock || ml_at_interrupt_context()) return 0;
 uint64_t s2000 = (uint64_t)unix_secs - I9100_RTC_UNIX_EPOCH_2000;
 IOLockLock(g_i9100_rtc_lock);
 int ok = g_i9100_rtc_hw ? i9100_power_rtc_write_seconds(g_i9100_rtc_hw, s2000) : 0;
 IOLockUnlock(g_i9100_rtc_lock);
 if (ok) {
  i9100_rtc_last_unix_secs = unix_secs;
  i9100_rtc_last_valid = 1U;
  g_i9100_rtc_wall_synced = 1U;
  IOLog("I9100 RTC: persisted MAX8997 unix=%u\n", unix_secs);
 }
 return ok;
}

static void i9100_rtc_set_worker(thread_call_param_t unused0, thread_call_param_t unused1)
{
 (void)unused0; (void)unused1;
 uint32_t target = i9100_rtc_pending_set_unix;
 if (target < (uint32_t)I9100_RTC_UNIX_EPOCH_2000) {
  i9100_rtc_set_status = 2U;
  return;
 }
 int ok = i9100_rtc_write_hw_unix_seconds(target);
 if (ok) {
  clock_set_calendar_microtime((clock_sec_t)target, 0);
  i9100_rtc_set_status = 1U;
 } else {
  i9100_rtc_set_status = 2U;
 }
}

int i9100_rtc_request_set_unix(uint32_t unix_secs)
{
 if (unix_secs < (uint32_t)I9100_RTC_UNIX_EPOCH_2000 || !g_i9100_rtc_set_call || !g_i9100_rtc_hw)
  return 0;
 i9100_rtc_pending_set_unix = unix_secs;
 i9100_rtc_set_status = 3U;
 __sync_synchronize();
 thread_call_enter(g_i9100_rtc_set_call);
 return 1;
}
}

extern "C" void i9100_cpu_dvfs_on_display_blank(uint32_t blanked)
{
 if (!g_i9100_dvfs_ready || g_i9100_dvfs_faulted || !g_i9100_dvfs_lock ||
     !g_i9100_dvfs_hw || !g_i9100_dvfs_cmu_base)
  return;
 IOLockLock(g_i9100_dvfs_lock);
 if (g_i9100_dvfs_ready && !g_i9100_dvfs_faulted) {
  struct i9100_cpu_boost_ctx ctx = { g_i9100_dvfs_hw, g_i9100_dvfs_cmu_base };
  struct I9100CpuBoostIo io = {
   &ctx,
   i9100_boost_pmic_read, i9100_boost_pmic_write,
   i9100_boost_cmu_read, i9100_boost_cmu_write,
   i9100_boost_delay_us,
   i9100_boost_irq_disable, i9100_boost_irq_restore,
   I9100_CPU_BOOST_POLL_LIMIT
  };
  int rc = i9100_cpu_dvfs_set_mode_exec(&io, &i9100_cpu_hw_diag, blanked ? 1U : 0U);
  if (rc != (int)I9100_CPU_BOOST_RC_OK) {
   g_i9100_dvfs_faulted = 1U;
   IOLog("i9100 CPU DVFS fault rc=%d (blanked=%u) -> disabled\n", rc, blanked);
  }
 }
 IOLockUnlock(g_i9100_dvfs_lock);
}

extern "C" int i9100_cpu_boost_1200mhz(struct i9100_power_hw *power_hw)
{
 unsigned enable = 0U;
 if (!PE_parse_boot_argn("i9100cpu1200", &enable, sizeof(enable)) || enable == 0U) {
  i9100_cpu_hw_diag.boost_enabled = 0U;
  return 0;
 }
 i9100_cpu_hw_diag.boost_enabled = 1U;
 if (!power_hw) {
  i9100_cpu_hw_diag.boost_stage = I9100_CPU_BOOST_STAGE_MAP;
  i9100_cpu_hw_diag.boost_rc = I9100_CPU_BOOST_RC_BAD_ARG;
  return (int)I9100_CPU_BOOST_RC_BAD_ARG;
 }
 IOMemoryDescriptor *cmu_desc = IOMemoryDescriptor::withPhysicalAddress(
  I9100_CMU_CPU_PA, 0x1000U, kIODirectionInOut);
 IOMemoryMap *cmu_map = cmu_desc ? cmu_desc->map(kIOMapInhibitCache) : 0;
 if (!cmu_map || !cmu_map->getAddress()) {
  if (cmu_map) cmu_map->release();
  if (cmu_desc) cmu_desc->release();
  i9100_cpu_hw_diag.boost_stage = I9100_CPU_BOOST_STAGE_MAP;
  i9100_cpu_hw_diag.boost_rc = I9100_CPU_BOOST_RC_CMU_MAP_FAIL;
  return (int)I9100_CPU_BOOST_RC_CMU_MAP_FAIL;
 }
 struct i9100_cpu_boost_ctx ctx = { power_hw, (volatile uint8_t *)cmu_map->getAddress() };
 struct I9100CpuBoostIo io = {
  &ctx,
  i9100_boost_pmic_read, i9100_boost_pmic_write,
  i9100_boost_cmu_read, i9100_boost_cmu_write,
  i9100_boost_delay_us,
  i9100_boost_irq_disable, i9100_boost_irq_restore,
  I9100_CPU_BOOST_POLL_LIMIT
 };
 int rc = i9100_cpu_boost_1200mhz_exec(&io, &i9100_cpu_hw_diag);
 unsigned dvfs_en = 1U;
 (void)PE_parse_boot_argn("i9100dvfs", &dvfs_en, sizeof(dvfs_en));
 if (rc == (int)I9100_CPU_BOOST_RC_OK && dvfs_en != 0U && !g_i9100_dvfs_ready) {
  if (!g_i9100_dvfs_lock) g_i9100_dvfs_lock = IOLockAlloc();
  if (g_i9100_dvfs_lock) {
   g_i9100_dvfs_hw = power_hw;
   g_i9100_dvfs_cmu_desc = cmu_desc;
   g_i9100_dvfs_cmu_map = cmu_map;
   g_i9100_dvfs_cmu_base = (volatile uint8_t *)cmu_map->getAddress();
   __sync_synchronize();
   g_i9100_dvfs_ready = 1U;
  } else {
   cmu_map->release();
   cmu_desc->release();
  }
 } else {
  cmu_map->release();
  cmu_desc->release();
 }
 IOLog("i9100 CPU boost1200: stage=%u rc=%u buck1=%02x->%02x apll=%08x div0=%08x div1=%08x armclk=%u MHz dvfs=%u\n",
  i9100_cpu_hw_diag.boost_stage, i9100_cpu_hw_diag.boost_rc,
  i9100_cpu_hw_diag.buck1_before, i9100_cpu_hw_diag.buck1_after,
  i9100_cpu_hw_diag.apll_after, i9100_cpu_hw_diag.div0_after,
  i9100_cpu_hw_diag.div1_after, i9100_cpu_hw_diag.armclk_after_mhz,
  g_i9100_dvfs_ready);
 return rc;
}
static void i9100_power_cdc_report(void)
{
 unsigned s[I9100_USB_STATS_WORDS];i9100_usbcdc_stats(s);
 uint64_t sampled=mach_absolute_time();
 unsigned reason=i9100_cdc_log_decide(&i9100_cdc_log_state,s,sampled);
 i9100_cdc_log_publish(i9100_cdc_liveness_diag,&i9100_cdc_log_state,s,sampled,reason);
 /* Wave 35A-1: silence routine periodic/state-flap CDC heartbeats in normal/fast-ui
  * mode so animations are not stalled by 180B serial IOLog bursts; keep first/fault/diag. */
 int xpcdiag=0;(void)PE_parse_boot_argn("i9100xpcdiag",&xpcdiag,sizeof(xpcdiag));
 if((reason&(I9CL_FIRST|I9CL_FAULT)) || (reason && xpcdiag==1))
  IOLog("I9100 CDC m=%u in=%u p=%u st=%x rl=%u rx=%u tx=%u b=%u cf=%u h=%u f=%u ul=%u nc=%u gs=%x da=%x dc=%x rc=%u ls=%u oc=%x os=%x ra=%u us=%u ia=%u ig=%x oa=%u re=%u tb=%u\n",
   s[0],s[1],s[2],s[3],s[4],s[5],s[6],s[7],s[8],s[9],s[10],s[11],s[12],s[13],s[14],s[15],s[16],s[17],s[18],s[19],s[20],s[21],s[22],s[23],s[24],s[25],s[26]);
}

/* Ask the native CPU accounting API, including its current-idle adjustment.
 * Do not read private struct offsets or equate a timer IRQ count with load.
 * This reports the master CPU only, with available count retained explicitly. */
static void i9100_cpu_budget_sample(unsigned polls)
{
 processor_t processor=master_processor;
 processor_cpu_load_info_data_t load={0};
 mach_msg_type_number_t count=PROCESSOR_CPU_LOAD_INFO_COUNT;
 host_t host=0;
 kern_return_t result=KERN_FAILURE;
 uint32_t tick=hz_tick_interval,available=processor_avail_count;
 if(processor && tick && available && available<=32)
  result=processor_info(processor,PROCESSOR_CPU_LOAD_INFO,&host,
   (processor_info_t)&load,&count);
 uint64_t now=mach_absolute_time();
 uint32_t words[I9100_POWER_BUDGET_STRIDE-1U]={0};
 words[0]=(uint32_t)now;words[1]=(uint32_t)(now>>32);words[2]=polls;
 words[3]=result==KERN_SUCCESS && count==PROCESSOR_CPU_LOAD_INFO_COUNT;
 words[4]=(uint32_t)result;words[5]=count;words[6]=available;
 words[7]=load.cpu_ticks[CPU_STATE_USER];words[8]=load.cpu_ticks[CPU_STATE_SYSTEM];
 words[9]=load.cpu_ticks[CPU_STATE_IDLE];words[10]=load.cpu_ticks[CPU_STATE_NICE];
 words[11]=tick;words[12]=precise_user_kernel_time!=0;
 words[13]=(uint32_t)(uintptr_t)processor;
 LeoGraphicsState graphics={0};
 if(ios7leo_graphics_snapshot(&graphics)){
  words[14]=1;words[15]=graphics.last_client;
  words[16]=graphics.send_calls;words[17]=graphics.send_success;
  words[18]=(graphics.requested?1U:0U)|(graphics.enabled?2U:0U)|
   (graphics.closed?4U:0U)|(graphics.port_present?8U:0U)|(graphics.callback_present?16U:0U);
 }
 i9100_power_budget_publish(i9100_cpu_load_diag,words);
}

class IOS7I9100Power : public IOPMPowerSource {
 OSDeclareDefaultStructors(IOS7I9100Power)
 IOMemoryDescriptor *device[4];IOMemoryMap *mapping[4];
 volatile uint8_t *regs[4];
 IOWorkLoop *loop;IOTimerEventSource *timer;
 i9100_power_hw hw;i9100_power_state battery;
 unsigned polls;int lastReason;unsigned lastConnected,lastCharging;
 unsigned chargeProbe,chargeTest,chargeTestDone;
 bool supervisionStopped;
 struct i9100_low_battery_state lowBattery;
 uint64_t lastPowerSample;
 static void probeSleep(unsigned ms){IOSleep(ms);}
 static uint32_t read32(void *,unsigned,unsigned);
 static void write32(void *,unsigned,unsigned,uint32_t);
 static void delay(void *,unsigned);
 static void enter(void *);static void leave(void *);
 static uint64_t now(void *);
 static void tick(OSObject *,IOTimerEventSource *);
 void sample(void);
 void stopSupervision(const char *,bool);
 void observeLowBattery(void);
public:
 virtual bool init(void);
 virtual bool start(IOService *);
 virtual void stop(IOService *);
 static IOReturn stopShared(OSObject *,void *,void *,void *,void *);
 virtual void free(void);
};
OSDefineMetaClassAndStructors(IOS7I9100Power,IOPMPowerSource)
bool IOS7I9100Power::init(void)
{
 if(!IOPMPowerSource::init())return false;
 bzero(device,sizeof(device));bzero(mapping,sizeof(mapping));bzero(regs,sizeof(regs));
 bzero(&battery,sizeof(battery));loop=0;timer=0;polls=0;
 lastReason=999;lastConnected=lastCharging=0xffffffffU;
 chargeProbe=chargeTest=chargeTestDone=0;
 supervisionStopped=false;
 lowBattery=(struct i9100_low_battery_state){0};
 lastPowerSample=0;
 hw.cookie=this;hw.read32=read32;hw.write32=write32;hw.delay_us=delay;
 hw.enter=enter;hw.leave=leave;return true;
}
uint32_t IOS7I9100Power::read32(void *cookie,unsigned region,unsigned off)
{
 IOS7I9100Power *s=(IOS7I9100Power *)cookie;
 if(region>=4 || !s->regs[region] || (off&3U) || off>=(region==2?0x10000U:4096U))return 0xffffffffU;
 __asm__ volatile("dsb sy" ::: "memory");
 uint32_t value=*(volatile uint32_t *)(s->regs[region]+off);
 __asm__ volatile("dsb sy" ::: "memory");return value;
}
void IOS7I9100Power::write32(void *cookie,unsigned region,unsigned off,uint32_t value)
{
 IOS7I9100Power *s=(IOS7I9100Power *)cookie;
 if(region>=4 || !s->regs[region] || (off&3U) || off>=(region==2?0x10000U:4096U))return;
 *(volatile uint32_t *)(s->regs[region]+off)=value;
 __asm__ volatile("dsb sy" ::: "memory");
}
void IOS7I9100Power::delay(void *,unsigned us){IODelay(us);}
void IOS7I9100Power::enter(void *){_disable_preemption();}
void IOS7I9100Power::leave(void *){_enable_preemption();}
uint64_t IOS7I9100Power::now(void *){return mach_absolute_time();}
bool IOS7I9100Power::start(IOService *provider)
{
 if(!IOPMPowerSource::start(provider))return false;
 boot_args *args=(boot_args *)PE_state.bootArgs;
 if(!args || args->machineType!=0xdc4U)return false;
 /* Exynos4210 ADC is 0x13910000, NOT Exynos4412's 0x126c0000. */
 const uint32_t address[4]={0x11400000U,0x11000000U,0x10030000U,0x13910000U};
 for(unsigned n=0;n<4;n++){
  device[n]=IOMemoryDescriptor::withPhysicalAddress(address[n],n==2?0x10000U:4096U,kIODirectionInOut);
  mapping[n]=device[n]?device[n]->map(kIOMapInhibitCache):0;
  if(!mapping[n] || !mapping[n]->getAddress())return false;
  regs[n]=(volatile uint8_t *)mapping[n]->getAddress();
 }
 unsigned revision=0xffffffffU;
 if(!PE_parse_boot_argn("i9100rev",&revision,sizeof(revision)))revision=i9100_power_revision(&hw);
 i9100_power_revision_value=revision;
 PE_parse_boot_argn("i9100chargediag",&chargeProbe,sizeof(chargeProbe));
 PE_parse_boot_argn("i9100chargeprobe",&chargeTest,sizeof(chargeTest));
 i9100_power_io io;
 io.cookie=&hw;io.pmic_read=i9100_power_pmic_read;io.pmic_write=i9100_power_pmic_write;
 io.muic_read=i9100_power_muic_read;io.muic_write=i9100_power_muic_write;
 io.fuel_read=i9100_power_fuel_read;io.adc_read=i9100_power_adc_read;
 io.sub_read=i9100_power_sub_read;io.sub_enable=i9100_power_sub_enable;io.now_ns=now;
 int result=i9100_power_init(&battery,&io,revision);
 i9100_power_reason=result;
 IOLog("I9100 POWER rev=%u controller=%s init=%d (USB rate, thermal ADC%u)\n",
  revision,battery.use_sub?"MAX8922":"MAX8997",result,battery.use_sub?7:6);
 if(result)return false;
 (void)i9100_cpu_boost_1200mhz(&hw);
 /* Preserve the same insertion's protected elapsed period across a supervised
  * loader boot. The handoff is evidence, never a substitute for sample(). */
 unsigned adopted=I9100_CHARGE_ADOPT_NONE;
 int lpm_handoff=0;
 if(PE_parse_boot_argn("i9100lpmloader",&lpm_handoff,sizeof(lpm_handoff)) && lpm_handoff==1){
  DTEntry chosen=0;void *record=0;unsigned record_bytes=0;
  if(DTLookupEntry(0,"/chosen",&chosen)==kSuccess &&
     DTGetProperty(chosen,I9100_CHARGE_HANDOFF_PROPERTY,&record,&record_bytes)==kSuccess)
   adopted=i9100_charge_adopt(&battery,record,record_bytes,now(0));
 }
 i9100_charge_adopt_diag[1]=adopted;i9100_charge_adopt_diag[2]=revision;
 i9100_charge_adopt_diag[3]=(uint32_t)battery.charge_start;
 i9100_charge_adopt_diag[4]=(uint32_t)(battery.charge_start>>32);
 i9100_charge_adopt_diag[5]=battery.full;i9100_charge_adopt_diag[6]=battery.timeout;
 i9100_charge_adopt_diag[7]=battery.recharging;
 uint64_t adopted_now=now(0);
 i9100_charge_adopt_diag[8]=(uint32_t)adopted_now;
 i9100_charge_adopt_diag[9]=(uint32_t)(adopted_now>>32);
 i9100_charge_adopt_diag[10]=battery.enabled;
 i9100_charge_adopt_diag[11]=(uint32_t)battery.charge_elapsed_base;
 i9100_charge_adopt_diag[12]=(uint32_t)(battery.charge_elapsed_base>>32);
 __sync_synchronize();i9100_charge_adopt_diag[15]=1;
 if(adopted!=I9100_CHARGE_ADOPT_NONE)
  IOLog("I9100 POWER handoff=%u inherited_full=%u inherited_timeout=%u recharge=%u\n",
   adopted,battery.full,battery.timeout,battery.recharging);
 loop=IOWorkLoop::workLoop();timer=IOTimerEventSource::timerEventSource(this,tick);
 if(!loop || !timer || loop->addEventSource(timer)!=kIOReturnSuccess)return false;
 setName("IOS7I9100Battery");setProperty("Built-In",true);
 setProperty("BatteryHardwareRevision",revision,32);
 setProperty("ChargerController",battery.use_sub?"MAX8922":"MAX8997");
 setProperty("FuelGauge","MAX17042");setProperty("ChargingPolicy","USB rate; 4.2V; thermistor and voltage checks");
 setMaxCapacity(100);setTimeRemaining(-1);
 if(!g_i9100_rtc_lock)g_i9100_rtc_lock=IOLockAlloc();
 if(!g_i9100_rtc_set_call)g_i9100_rtc_set_call=thread_call_allocate(i9100_rtc_set_worker,0);
 g_i9100_rtc_hw=&hw;
 __sync_synchronize();
 sample();
 if(timer->setTimeoutMS(5000)!=kIOReturnSuccess){
  stopSupervision("initial timer arm failed",true);return false;
 }
 int lpm_supported=0;
 if(PE_parse_boot_argn("i9100lpmloader",&lpm_supported,4) && lpm_supported==1){
  if(!i9100_lpm_poweroff_call)
   i9100_lpm_poweroff_call=thread_call_allocate(i9100_lpm_poweroff_worker,0);
  __sync_synchronize();i9100_lpm_poweroff_ready=i9100_lpm_poweroff_call!=0;
  lowBattery.enabled=1;
 }
 observeLowBattery();
 const i9100_power_haptic_ops haptic={i9100_power_haptic_config_read,i9100_power_haptic_config_write,1};
 return !i9100_power_shared_enabled()||!i9100_power_shared_publish_haptic(this,&hw,&haptic);
}
void IOS7I9100Power::observeLowBattery(void)
{
 uint64_t measured=mach_absolute_time();
 const struct i9100_power_state *fresh=lastPowerSample && measured>=lastPowerSample &&
  measured-lastPowerSample<=7500000000ULL?&battery:0;
 i9100_low_battery_update(&lowBattery,fresh,lastPowerSample);
 if(lowBattery.admitted && !lowBattery.submitted && i9100_lpm_poweroff_ready &&
    OSCompareAndSwap(0,2,&i9100_lpm_poweroff_request)){
  lowBattery.submitted=1;lowBattery.submitted_ns=measured;
  lowBattery.trigger_percent=battery.percent;lowBattery.trigger_mv=battery.millivolts;
  /* Revoke new maintenance halts during this already queued shutdown.
   * An older USB ACK may still finish, but cannot schedule a second worker. */
  i9100_lpm_poweroff_ready=0;
  IOLog("I9100 POWER low battery reserve: soc=%u mv=%u route=NORMAL_HALT\n",
   battery.percent,battery.millivolts);
  /* Use the successful maintenance poweroff path. BSD sync/unmount remains
   * ordinary; connected USB routes its final halt to standalone charging. */
  thread_call_enter(i9100_lpm_poweroff_call);
 }
 i9100_low_battery_publish(i9100_low_battery_retreat_diag,&lowBattery,&battery,
  i9100_lpm_poweroff_request);
}
void IOS7I9100Power::sample(void)
{
 if(i9100_lpm_poweroff_ready && OSCompareAndSwap(1,2,&i9100_lpm_poweroff_request))
  thread_call_enter(i9100_lpm_poweroff_call);
 (void)i9100_power_poll(&battery);polls++;
 lastPowerSample=mach_absolute_time();
 /* Preserve exact policy clocks for a normal halt into the same cable's
  * charger. The final PE hook seals this stable publication without IO. */
 struct I9100ChargeEpoch epoch;
 uint64_t rtc_seconds=0,rtc_began=mach_absolute_time();
 unsigned rtc_valid=i9100_power_rtc_seconds(&hw,&rtc_seconds);
 uint64_t rtc_finished=mach_absolute_time();
 rtc_valid=rtc_valid && rtc_finished>=rtc_began && rtc_finished-rtc_began<=500000000ULL;
 if(rtc_valid){
  uint64_t unix_now=rtc_seconds+I9100_RTC_UNIX_EPOCH_2000;
  i9100_rtc_last_unix_secs=(uint32_t)unix_now;
  i9100_rtc_last_valid=1U;
  /* Wave 125F: Sync XNU wall clock once on boot if MAX8997 holds a valid post-2000 time. */
  if(!g_i9100_rtc_wall_synced && rtc_seconds>0ULL){
   g_i9100_rtc_wall_synced=1U;
   clock_set_calendar_microtime((clock_sec_t)unix_now,0);
   IOLog("I9100 RTC: synced wall clock from MAX8997 unix=%u\n",(uint32_t)unix_now);
  }
 }
 i9100_charge_epoch_encode(&epoch,&battery,rtc_finished,polls,rtc_valid,rtc_seconds);
 i9100_power_epoch_publish(&epoch);
 if(chargeProbe==1 && chargeTest==1 && !chargeTestDone && polls>=90){
  chargeTestDone=1;
  i9100_charge_probe(&battery,&hw,polls,probeSleep);
 }
 if(chargeProbe==1 && (polls==1 || polls%30==0)){
  i9100_charge_snapshot(&battery,&hw,polls,mach_absolute_time());
  i9100_cpu_budget_sample(polls);
 }
 i9100_power_valid=battery.valid;i9100_power_percent=battery.percent;
 i9100_power_mv=battery.millivolts;i9100_power_connected=battery.connected;
 i9100_power_charging=battery.charging;i9100_power_temp=battery.temperature_deci_c;
 i9100_power_reason=battery.reason;
 i9100_power_stop_uncertain=battery.stop_uncertain;
 i9100_power_policy[0]=1;i9100_power_policy[1]=battery.enabled;
 i9100_power_policy[2]=battery.full;i9100_power_policy[3]=battery.timeout;
 i9100_power_policy[4]=battery.recharging;i9100_power_policy[5]=battery.recharge_low_count;
 i9100_power_policy[6]=(uint32_t)battery.charge_start;i9100_power_policy[7]=(uint32_t)(battery.charge_start>>32);
 i9100_power_policy[8]=(uint32_t)battery.charge_refresh;i9100_power_policy[9]=(uint32_t)(battery.charge_refresh>>32);
 setExternalChargeCapable(battery.valid && battery.connected && battery.present);
 setIsCharging(battery.valid && battery.charging);
 if(battery.valid){
  setExternalConnected(battery.connected);setBatteryInstalled(battery.present);
  setCurrentCapacity(battery.percent);setVoltage(battery.millivolts);
  setAtWarnLevel(battery.percent<=15);setAtCriticalLevel(battery.percent<=5);
 }
 setProperty("MeasurementsValid",battery.valid!=0);
 setProperty("TemperatureDeciC",(uint32_t)battery.temperature_deci_c,32);
 setProperty("ThermistorADC",battery.adc,32);
 setProperty("ChargingControlEnabled",battery.enabled!=0);
 setProperty("ChargingStopReason",(uint32_t)battery.reason,32);
 updateStatus();
 if(polls==1 || battery.reason!=lastReason || battery.connected!=lastConnected ||
  battery.charging!=lastCharging || polls%60==0){
  IOLog("I9100 POWER valid=%u soc=%u mv=%u temp=%d adc=%u cable=%u ct=%u en=%u charging=%u reason=%d errors=%u\n",
   battery.valid,battery.percent,battery.millivolts,battery.temperature_deci_c,battery.adc,
   battery.connected,battery.cable_type,battery.enabled,battery.charging,battery.reason,battery.errors);
  lastReason=battery.reason;lastConnected=battery.connected;lastCharging=battery.charging;
 }
 /* Keep a full RAM snapshot each sample without logging ordinary traffic
  * progress every second. Connection/fault transitions remain immediate. */
 i9100_power_cdc_report();
}
void IOS7I9100Power::stopSupervision(const char *cause,bool notify)
{
 /* Failed start, timer and departing source revoke the same live evidence.
  * Preserve the first hardware stop result, including uncertain readback,
  * so immediate teardown cannot silently turn it into success. */
 if(supervisionStopped)return;
 supervisionStopped=true;
 (void)i9100_power_stop(&battery);
 battery.valid=0;battery.reason=I9100_POWER_IO;
 i9100_power_valid=0;i9100_power_charging=0;i9100_power_reason=I9100_POWER_IO;
 i9100_power_stop_uncertain=battery.stop_uncertain;i9100_lpm_poweroff_ready=0;
 struct I9100ChargeEpoch epoch;
 i9100_charge_epoch_encode(&epoch,&battery,mach_absolute_time(),polls,0,0);
 i9100_power_epoch_publish(&epoch);
 if(notify){setIsCharging(false);setProperty("MeasurementsValid",false);updateStatus();}
 IOLog("I9100 POWER supervision ended (%s); stop_confirmed=%u, charger supervision unavailable\n",
  cause,battery.stop_uncertain?0U:1U);
}
void IOS7I9100Power::tick(OSObject *owner,IOTimerEventSource *timer)
{
 IOS7I9100Power *s=OSDynamicCast(IOS7I9100Power,owner);
 if(!s || s->supervisionStopped)return;
 s->sample();
 if(timer->setTimeoutMS(5000)!=kIOReturnSuccess){
  s->stopSupervision("timer rearm failed",true);
 }else s->observeLowBattery();
}
IOReturn IOS7I9100Power::stopShared(OSObject *owner,void *,void *,void *,void *)
{
 IOS7I9100Power *s=(IOS7I9100Power *)owner;
 if(s->timer){s->timer->disable();s->timer->cancelTimeout();}
 if(s->battery.ready)s->stopSupervision("shared provider stopped",true);
 return kIOReturnSuccess;
}
void IOS7I9100Power::stop(IOService *provider)
{
 g_i9100_rtc_hw=0;
 __sync_synchronize();
 int revoked=i9100_power_shared_unpublish(this);
 if(revoked&&revoked!=I9100_SHARED_DISABLED)IOLog("I9100 shared power cleanup retained: %d\n",revoked);
 if(loop)(void)loop->runAction(stopShared,this);else (void)stopShared(this,0,0,0,0);
 IOPMPowerSource::stop(provider);
}
void IOS7I9100Power::free(void)
{
 (void)i9100_power_shared_unpublish(this);
 if(timer)timer->cancelTimeout();if(loop && timer)loop->removeEventSource(timer);
 if(battery.ready)stopSupervision("power source removed",false);
 if(timer)timer->release();if(loop)loop->release();
 for(unsigned n=0;n<4;n++){if(mapping[n])mapping[n]->release();if(device[n])device[n]->release();}
 IOPMPowerSource::free();
}
void ios7i9100_register_power(IOService *platform)
{
 int enabled=1;
 (void)PE_parse_boot_argn("i9100power",&enabled,sizeof(enabled));
 if(!enabled){IOLog("I9100 POWER disabled by boot argument; no kernel charger control\n");return;}
 IOS7I9100Power *s=new IOS7I9100Power;if(!s)return;
 bool attached=s->init() && s->attach(platform);
 if(attached && s->start(platform)){s->registerService();IOLog("I9100 POWER published IOPMPowerSource\n");}
 else if(attached){s->detach(platform);IOLog("I9100 POWER unavailable; check revision/bus diagnostics\n");}
 s->release();
}
#endif
