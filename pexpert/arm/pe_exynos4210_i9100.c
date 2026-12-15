/* i9100 Exynos4210 PE (Galaxy S2 GT-I9100). HD2-architecture adaptation.
 * Validates loader handoff, maps FB/UART, installs GIC/MCT dispatch,
 * provides direct-FB display backend and fatal reporter.
 * Numeric addresses are factual Exynos 4210 hardware data. */
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
#include <mach/mach_types.h>
#include <mach/host_info.h>
#include <pexpert/pexpert.h>
#include <pexpert/device_tree.h>
#include <pexpert/arm/boot.h>
#include <pexpert/arm/protos.h>
#include <pexpert/arm/i9100_handoff.h>
#include <pexpert/arm/i9100_entry.h>
#include <IOKit/IOPlatformExpert.h>
#include "i9100_timer.h"
#include "i9100_pmu_reset.h"
#include "i9100_wdt_reset.h"
#include "i9100_framebuffer_copy.h"
#include "i9100_scaled_frame.h"
#include "i9100_irq_pc_sample.h"
#include "../../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_home_observation.h"
#include "../../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_touch_observation.h"
#include <machine/machine_routines.h>
#include "i9100_panic_context.h"
#include "i9100_previous_boot.h"
#include "i9100_previous_charge_usb.h"
#include "i9100_previous_charge_clock.h"
#include "i9100_boot_source.h"
#include "i9100_cpu_hw_diag.h"
#include "../../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_charge_epoch.h"
#include <kern/debug.h>
#include <kern/clock.h>
#include <mach/vm_param.h>

extern int switch_to_serial_console(void);
extern host_t host_self(void);
extern kern_return_t host_statistics64(host_t host, host_flavor_t flavor,
                                       host_info64_t info,
                                       mach_msg_type_number_t *count);
extern uint64_t sane_size;
extern unsigned int vm_page_free_count,vm_page_free_reserved,vm_page_free_target;
#include <vm/pmap.h>
extern vm_offset_t io_map_spec(vm_map_offset_t phys_addr, vm_size_t size, unsigned int flags);
extern void bcopy(const void *src, void *dest, size_t len);
extern int snprintf(char *buffer, size_t size, const char *format, ...);
#include "i9100_process_observation.h"
#include "../../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_mali.h"
#define I9100_ABORT_IMPLEMENTATION 1
#include "i9100_abort_observation.h"
#include "i9100_irq_snapshot.h"
extern vm_offset_t pmap_pte(pmap_t map, vm_offset_t address);

#ifndef VM_WIMG_WTHRU
#define VM_WIMG_WTHRU         (VM_MEM_WRITE_THROUGH | VM_MEM_COHERENT | VM_MEM_GUARDED)
#endif

static volatile unsigned int *i9100_pixels;
static vm_offset_t i9100_fb_map;
static vm_offset_t i9100_fimd_map;
#include "i9100_display_power.h"
#include "i9100_panel_spi.h"
#include "i9100_panel_sleep.h"
#include "i9100_panel_brightness.h"
#include "i9100_gps.h"
volatile struct i9100_gps_diag i9100_gps_diag = { I9100_GPS_DIAG_MAGIC, I9100_GPS_DIAG_VERSION };
extern void IODelay(unsigned);
extern void IOSleep(unsigned);
extern unsigned int processor_avail_count;
static vm_offset_t i9100_panel_gpio;
static unsigned i9100_panel_sleep_enabled;
static struct i9100_panel_spi i9100_panel_spi;
static struct i9100_panel_sleep i9100_panel_sleep;
static struct i9100_panel_brightness i9100_panel_bl;
volatile uint32_t i9100_panel_sleep_diag[20]={2};
volatile uint32_t i9100_panel_brightness_diag[16]={I9100_PANEL_BL_MAGIC, 1U};
static volatile uint32_t i9100_gpy4_spin=0U;
static volatile uint32_t i9100_panel_bl_guard=0U;
unsigned i9100_gpy4_bank_enter(void)
{
 unsigned prev=(unsigned)ml_set_interrupts_enabled(FALSE);
 while(!__sync_bool_compare_and_swap(&i9100_gpy4_spin,0U,1U))
  __asm__ volatile("yield" ::: "memory");
 __asm__ volatile("dmb sy" ::: "memory");
 return prev;
}
void i9100_gpy4_bank_leave(unsigned prev)
{
 __asm__ volatile("dmb sy" ::: "memory");
 i9100_gpy4_spin=0U;
 __asm__ volatile("dsb sy" ::: "memory");
 (void)ml_set_interrupts_enabled((boolean_t)prev);
}
static uint32_t i9100_panel_gpio_read(void *cookie,unsigned off)
{__asm__ volatile("dsb sy" ::: "memory");return *(volatile uint32_t *)((vm_offset_t)cookie+off);}
static void i9100_panel_gpio_write(void *cookie,unsigned off,uint32_t value)
{*(volatile uint32_t *)((vm_offset_t)cookie+off)=value;__asm__ volatile("dsb sy" ::: "memory");}
static void i9100_panel_delay(void *cookie,unsigned us){(void)cookie;IODelay(us);}
static unsigned i9100_panel_enter(void *cookie)
{(void)cookie;return i9100_gpy4_bank_enter();}
static void i9100_panel_leave(void *cookie,unsigned enabled)
{(void)cookie;i9100_gpy4_bank_leave(enabled);}
static int i9100_panel_read_byte(void *cookie,unsigned command,uint8_t *value)
{return i9100_panel_spi_read_byte(cookie,command,value);}
static int i9100_panel_command(void *cookie,unsigned command)
{return i9100_panel_spi_word(cookie,command);}
static void i9100_panel_bl_diag_publish(void)
{
 i9100_panel_brightness_diag[2]=i9100_panel_bl.qualified;
 i9100_panel_brightness_diag[3]=i9100_panel_bl.panel_type;
 i9100_panel_brightness_diag[4]=((uint32_t)i9100_panel_bl.id[0]<<16)|
  ((uint32_t)i9100_panel_bl.id[1]<<8)|(uint32_t)i9100_panel_bl.id[2];
 i9100_panel_brightness_diag[5]=i9100_panel_bl.mode;
 i9100_panel_brightness_diag[6]=i9100_panel_bl.applied?i9100_panel_bl.current_brightness:255U;
 i9100_panel_brightness_diag[7]=i9100_panel_bl.current_bl;
 i9100_panel_brightness_diag[8]=i9100_panel_bl.requests;
 i9100_panel_brightness_diag[9]=i9100_panel_bl.writes;
 i9100_panel_brightness_diag[10]=i9100_panel_bl.errors;
 i9100_panel_brightness_diag[11]=i9100_panel_bl.applied;
 __sync_synchronize();
}
int ios7i9100_display_probe_panel_brightness(void)
{
 if(!i9100_panel_gpio || ml_at_interrupt_context() || !ml_get_interrupts_enabled())return 0;
 if(!__sync_bool_compare_and_swap(&i9100_panel_bl_guard,0U,1U))return 0;
 int ok=i9100_panel_brightness_probe(&i9100_panel_bl);
 i9100_panel_bl_diag_publish();
 __sync_synchronize();
 i9100_panel_bl_guard=0U;
 return ok;
}
int ios7i9100_display_set_brightness(uint32_t level)
{
 if(!i9100_panel_gpio || ml_at_interrupt_context() || !ml_get_interrupts_enabled())return 0;
 if(!__sync_bool_compare_and_swap(&i9100_panel_bl_guard,0U,1U))return 0;
 int ok=i9100_panel_brightness_apply(&i9100_panel_bl,level,0);
 i9100_panel_bl_diag_publish();
 __sync_synchronize();
 i9100_panel_bl_guard=0U;
 return ok;
}
uint32_t ios7i9100_display_get_brightness(void)
{
 return i9100_panel_bl.applied?i9100_panel_bl.current_brightness:255U;
}
static uint32_t i9100_panel_scan_read(void *cookie)
{(void)cookie;return *(volatile uint32_t *)i9100_fimd_map;}
static void i9100_panel_scan_write(void *cookie,uint32_t value)
{(void)cookie;*(volatile uint32_t *)i9100_fimd_map=value;__asm__ volatile("dsb sy" ::: "memory");}
static void i9100_panel_wait(void *cookie,unsigned ms){(void)cookie;IOSleep(ms);}
static void i9100_panel_diag_publish(void)
{
 uint32_t fields[18]={i9100_panel_sleep_enabled,i9100_panel_sleep.qualified,i9100_panel_sleep.stage,
  i9100_panel_sleep.error,i9100_panel_sleep.cleanup_error,i9100_panel_sleep.mode,
  i9100_panel_sleep.commands,i9100_panel_sleep.requests,i9100_panel_sleep.saved_scanout,
  i9100_panel_sleep.owned_scanout,i9100_panel_sleep.id[0],i9100_panel_sleep.id[1],i9100_panel_sleep.id[2],i9100_panel_sleep.identity_reads,
  i9100_panel_sleep.recovery_attempts,i9100_panel_sleep.recovery_commands,
  i9100_fimd_map?i9100_panel_scan_read(0):0xffffffffU,0};
 ++i9100_panel_sleep_diag[1];__sync_synchronize();
 for(unsigned n=0;n<18;n++)i9100_panel_sleep_diag[n+2]=fields[n];
 __sync_synchronize();++i9100_panel_sleep_diag[1];__sync_synchronize();
}
volatile uint32_t i9100_display_power_diag[12]={1};
static struct i9100_display_power_state i9100_display_power_state;
static volatile uint32_t i9100_display_power_guard;
static uint32_t i9100_display_map_read(void *cookie)
{return *(volatile uint32_t *)cookie;}
static void i9100_display_map_write(void *cookie,uint32_t value)
{*(volatile uint32_t *)cookie=value;}
static void i9100_display_map_sync(void *cookie)
{
 /* This private callback's cookie is WIN0MAP (FIMD+0x180). I80 keeps its
  * last submitted image until TRIGCON at FIMD+0x1a4 receives its trigger;
  * a barrier and a successful WINMAP readback do not blank or wake it. */
 __asm__ volatile("dsb sy" ::: "memory");
 *(volatile uint32_t *)((volatile uint8_t *)cookie+0x24U)=3;
 __asm__ volatile("dsb sy" ::: "memory");
}
unsigned ios7i9100_display_refresh_blocked(void)
{
 /* Queried under the physical display's shared workloop gate after the
  * hardware request completes. A failed transition can already have
  * blanked or faulted the panel; pacing must remain paused in that case. */
 __sync_synchronize();
 return i9100_display_power_state.blanked ||
  (i9100_panel_sleep_enabled==1 && i9100_panel_sleep.qualified && i9100_panel_sleep.stage==I9P_FAULT);
}
int ios7leo_display_power(uint32_t state)
{
 if(state>2 || !i9100_fimd_map)return 1;
 if(!__sync_bool_compare_and_swap(&i9100_display_power_guard,0,1))return 2;
 struct i9100_display_power_io io={(void *)(i9100_fimd_map+0x180),
  i9100_display_map_read,i9100_display_map_write,i9100_display_map_sync};
 uint32_t before=io.read(io.cookie);
 int result=0;
 if(i9100_panel_sleep_enabled==1){
  /* Same-core GPIO transactions are excluded for each tiny SPI word, and
   * waits remain ordinary thread sleeps. Never attempt this in IRQ/fatal
   * context or after SMP enable without a common bank ownership gate.
   * Wave 82B: When SMP is active (processor_avail_count > 1) in normal
   * thread context, fall back cleanly to FIMD WIN0MAP blank/unblank instead
   * of returning result=1 (kIOReturnNotReady) for every RequestPowerChange,
   * which left backboardd/SpringBoard stuck in isDimmed=1 on sleep/wake. */
  if(ml_at_interrupt_context() || !ml_get_interrupts_enabled()){
   result=1;
  }else if(processor_avail_count!=1){
   result=i9100_display_power_change(&i9100_display_power_state,&io,state);
  }else{
   if(!i9100_panel_gpio){
    result=1;
   }else if(i9100_panel_sleep.stage==I9P_UNQUALIFIED){
    if(i9100_panel_sleep.error || i9100_panel_probe(&i9100_panel_sleep))result=1;
   }
   if(!result){
    if(!state){
     result=i9100_display_power_change(&i9100_display_power_state,&io,0);
     if(!result && i9100_panel_sleep_change(&i9100_panel_sleep,0))result=1;
    }else{
     if(i9100_panel_sleep_change(&i9100_panel_sleep,1))result=1;
     if(!result)result=i9100_display_power_change(&i9100_display_power_state,&io,state);
    }
   }
  }
  i9100_panel_diag_publish();
 }else result=i9100_display_power_change(&i9100_display_power_state,&io,state);
 i9100_display_power_diag[2]=state;i9100_display_power_diag[3]=result;
 i9100_display_power_diag[4]=before;i9100_display_power_diag[5]=io.read(io.cookie);
 i9100_display_power_diag[6]=i9100_display_power_state.blanked;
 i9100_display_power_diag[7]=i9100_display_power_state.saved_map;
 __sync_synchronize();i9100_display_power_diag[1]++;
 __sync_synchronize();i9100_display_power_guard=0;
#ifdef KERNEL
 {
  extern void i9100_cpu_dvfs_on_display_blank(uint32_t blanked);
  i9100_cpu_dvfs_on_display_blank(i9100_display_power_state.blanked);
 }
#endif
 return result;
}
unsigned int i9100_fb_physical;
volatile struct I9100CpuHwDiag i9100_cpu_hw_diag = {
    I9100_CPU_HW_DIAG_MAGIC, I9100_CPU_HW_DIAG_VERSION,
    0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U,
    0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U,
    0U, 0U, 0U, 0U
};
static void i9100_cpu_hw_diag_sample(vm_offset_t pmu_base)
{
    uint32_t err = 0U, valid = 0U;
    vm_offset_t cmu_cpu = ml_io_map(0x10044000U, 0x1000U);
    if (cmu_cpu) {
        __asm__ volatile("dsb sy" ::: "memory");
        uint32_t apll = *(volatile uint32_t *)(cmu_cpu + 0x100U);
        uint32_t src  = *(volatile uint32_t *)(cmu_cpu + 0x200U);
        uint32_t div0 = *(volatile uint32_t *)(cmu_cpu + 0x500U);
        uint32_t apll_mhz = 0U, armclk_mhz = 0U;
        i9100_cpu_hw_calc_clocks(apll, src, div0, &apll_mhz, &armclk_mhz);
        i9100_cpu_hw_diag.apll_con0 = apll;
        i9100_cpu_hw_diag.clk_src_cpu = src;
        i9100_cpu_hw_diag.clk_div_cpu0 = div0;
        i9100_cpu_hw_diag.apll_fout_mhz = apll_mhz;
        i9100_cpu_hw_diag.armclk_mhz = armclk_mhz;
        valid |= I9100_CPU_HW_OK_CMU;
    } else {
        err |= I9100_CPU_HW_ERR_CMU_MAP;
    }
    if (pmu_base) {
        __asm__ volatile("dsb sy" ::: "memory");
        i9100_cpu_hw_diag.arm_core1_status = *(volatile uint32_t *)(pmu_base + 0x2084U);
        valid |= I9100_CPU_HW_OK_PMU;
    } else {
        err |= I9100_CPU_HW_ERR_PMU_MAP;
    }
    vm_offset_t scu = ml_io_map(0x10500000U, 0x1000U);
    if (scu) {
        __asm__ volatile("dsb sy" ::: "memory");
        i9100_cpu_hw_diag.scu_ctrl = *(volatile uint32_t *)(scu + 0x000U);
        i9100_cpu_hw_diag.scu_config = *(volatile uint32_t *)(scu + 0x004U);
        valid |= I9100_CPU_HW_OK_SCU;
    } else {
        err |= I9100_CPU_HW_ERR_SCU_MAP;
    }
    vm_offset_t pl310 = ml_io_map(0x10502000U, 0x1000U);
    if (pl310) {
        __asm__ volatile("dsb sy" ::: "memory");
        i9100_cpu_hw_diag.pl310_cache_id = *(volatile uint32_t *)(pl310 + 0x000U);
        i9100_cpu_hw_diag.pl310_ctrl = *(volatile uint32_t *)(pl310 + 0x100U);
        i9100_cpu_hw_diag.pl310_aux_ctrl = *(volatile uint32_t *)(pl310 + 0x104U);
        valid |= I9100_CPU_HW_OK_PL310;
    } else {
        err |= I9100_CPU_HW_ERR_PL310_MAP;
    }
    __asm__ volatile("dsb sy" ::: "memory");
    i9100_cpu_hw_diag.error_mask = err;
    i9100_cpu_hw_diag.valid_mask = valid;
    __asm__ volatile("dsb sy" ::: "memory");
}
/* Opt-in zero-copy scanout state (display_zc=0 by default: 100% legacy bcopy). */
static unsigned int i9100_display_zc_enabled;
static unsigned int i9100_scanout_pa;
static unsigned int i9100_scanout_stride = 1920U;
static volatile unsigned int i9100_zc_quarantined;
static volatile unsigned int i9100_zc_presents;
static volatile unsigned int i9100_zc_fallbacks;
static volatile unsigned int i9100_zc_timeouts;

static void i9100_fimd_program_win0_unlocked(uint32_t phys_addr, uint32_t stride)
{
 uint32_t offsize = (stride > 1920U) ? (stride - 1920U) : 0U;
 *(volatile unsigned int *)(i9100_fimd_map + 0x34) = (1U << 10) | 1U;
 *(volatile unsigned int *)(i9100_fimd_map + 0xA0) = phys_addr;
 *(volatile unsigned int *)(i9100_fimd_map + 0xD0) = phys_addr + stride * 800U;
 *(volatile unsigned int *)(i9100_fimd_map + 0x100) = 1920U | ((offsize & 0x1FFFU) << 13);
 __asm__ volatile("dsb sy" ::: "memory");
 *(volatile unsigned int *)(i9100_fimd_map + 0x34) = 1U;
 __asm__ volatile("dsb sy" ::: "memory");
 i9100_scanout_pa = phys_addr;
 i9100_scanout_stride = stride;
}

static void i9100_fimd_restore_fb_locked(void)
{
 if (!i9100_fimd_map || !i9100_fb_physical) return;
 if (i9100_scanout_pa == i9100_fb_physical && i9100_scanout_stride == 1920U) return;
 boolean_t irq = ml_set_interrupts_enabled(FALSE);
 i9100_fimd_program_win0_unlocked(i9100_fb_physical, 1920U);
 ml_set_interrupts_enabled(irq);
}
static volatile unsigned int i9100_graphics_owner, i9100_fatal_active;
static unsigned int i9100_stage;
static volatile unsigned int i9100_console_count;
static volatile unsigned int i9100_fatal_category;
static volatile unsigned int i9100_fatal_state[8];
static unsigned int i9100f_cx, i9100f_cy;
static int i9100f_remapped, i9100f_wiped;
volatile int i9100_panel_console_enabled = 1;
static unsigned int i9100_panic_text_mode;
static unsigned int i9100_panic_header_frozen, i9100_fatal_callsite;
static unsigned int i9100_panic_text_len, i9100_panic_text_truncated;
static unsigned int i9100_panic_reason, i9100_panic_reason_known;
static char i9100_panic_text[768];

void ios7i9100_fast_putc(char c);
void ios7i9100_panic_text_putc(char c);
void i9100_usbcdc_putc(char c);
void i9100_usbcdc_setmap(void);
static void i9100_puts(const char *s);
static void i9100_puthex(unsigned int v);

/* Independent of USB/printf: PMU INFORM6/7 and a reserved top-DRAM
 * record survive a warm reset. Map once while VM services are usable;
 * fatal paths only write existing mappings and never allocate. */
static vm_offset_t i9100_trace_pmu, i9100_trace_cell;
uint32_t i9100_previous_charge_usb_diag[I9100_PREVIOUS_CHARGE_USB_WORDS]={1};
uint32_t i9100_previous_charge_clock_diag[I9100_PREVIOUS_CHARGE_CLOCK_WORDS]={1};
/* Keep the complete bounded publication distinct from the rest of PE init.
 * It uses only the already mapped page and BSS, never USB/clock/fault recovery. */
static void __attribute__((noinline)) i9100_capture_charge_clock_boot(void)
{
    i9100_previous_charge_clock_capture(i9100_previous_charge_clock_diag,
        (const volatile uint32_t *)i9100_trace_cell);
}
struct I9100PreviousBoot i9100_previous_boot;
struct I9100BootSource i9100_boot_source;
volatile unsigned i9100_copypv_last[8];
void ios7i9100_copypv_observe(unsigned source_low,unsigned source_high,
    unsigned sink_low,unsigned sink_high,unsigned bytes,unsigned flags,unsigned caller)
{
    unsigned mask;
    __asm__ volatile("mrs %0,cpsr\n\tcpsid if" : "=r"(mask) :: "memory");
    unsigned next=i9100_copypv_last[0]+1U;
    i9100_copypv_last[0]=0;
    i9100_copypv_last[1]=source_low;i9100_copypv_last[2]=source_high;
    i9100_copypv_last[3]=sink_low;i9100_copypv_last[4]=sink_high;
    i9100_copypv_last[5]=bytes;i9100_copypv_last[6]=flags;i9100_copypv_last[7]=caller;
    i9100_copypv_last[0]=next ? next : 1U;
    __asm__ volatile("msr cpsr_c,%0" :: "r"(mask) : "memory");
}
static unsigned i9100_panic_recovery_enabled, i9100_recovery_started;
static unsigned i9100_recovery_inside, i9100_recovery_reset;
static uint64_t i9100_recovery_begin_ticks;
void i9100_usbcdc_panic_begin(unsigned,unsigned,unsigned,unsigned,unsigned,
    unsigned,unsigned,unsigned,uint64_t);
void i9100_usbcdc_panic_poll(void);
void i9100_usbcdc_panic_disable(void);
static void i9100_panic_prepare(unsigned category,unsigned callsite,
    unsigned pc,unsigned lr,unsigned far,unsigned fsr,unsigned cpsr)
{
    if (i9100_recovery_started) return;
    i9100_recovery_started = 1;
    i9100_recovery_begin_ticks = I9100_panic_ticks();
    /* Route before formatting, so a later fault/reset cannot warm-boot back
     * into the failed kernel. These are the already validated S-Boot words. */
    if (i9100_panic_recovery_enabled && i9100_trace_pmu) {
        *(volatile unsigned *)(i9100_trace_pmu+0x808) = 0x12345678U;
        *(volatile unsigned *)(i9100_trace_pmu+0x80c) = 0x12345671U;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    i9100_usbcdc_panic_begin(category,callsite,pc,lr,far,fsr,cpsr,
        i9100_panic_recovery_enabled ? 180U : 0U,i9100_recovery_begin_ticks);
}
unsigned ios7i9100_panic_seconds_remaining(void)
{
    if (!i9100_panic_recovery_enabled || !i9100_recovery_begin_ticks) return 0;
    uint64_t now = I9100_panic_ticks();
    uint64_t elapsed = now-i9100_recovery_begin_ticks;
    uint64_t limit = (uint64_t)I9100_MCT_HZ*180U;
    return elapsed >= limit ? 0U : 180U-(unsigned)(elapsed/I9100_MCT_HZ);
}
void ios7i9100_wdt_live_kick(uint32_t tick);
void __attribute__((noreturn)) ios7i9100_panic_recovery_wait(void)
{
    __asm__ volatile("cpsid if" ::: "memory");
    i9100_recovery_inside = 1;
    uint64_t last_wdt_kick = I9100_panic_ticks();
    for (;;) {
        uint64_t now_ticks = I9100_panic_ticks();
        if (now_ticks - last_wdt_kick >= I9100_MCT_HZ) {
            ios7i9100_wdt_live_kick((uint32_t)now_ticks);
            last_wdt_kick = now_ticks;
        }
        if (i9100_panic_recovery_enabled && i9100_trace_pmu &&
            (!i9100_recovery_begin_ticks || !ios7i9100_panic_seconds_remaining())) {
            if (!i9100_recovery_reset) {
                i9100_recovery_reset = 1;
                i9100_pmu_reset_registers(i9100_trace_pmu,1);
            }
            for (;;) __asm__ volatile("nop");
        }
        i9100_usbcdc_panic_poll();
        for (unsigned n=0;n<128;n++) __asm__ volatile("nop");
    }
}
void ios7i9100_panic_safe_putc(char c)
{
    ios7i9100_panic_text_putc(c);
    i9100_usbcdc_putc(c);
    ios7i9100_fast_putc(c);
}
/* Raw frames only. Never symbolic pmap lookup, process locks or Debugger. */
void __attribute__((noreturn)) ios7i9100_panic_finish(void *frame)
{
    unsigned fp = (unsigned)(uintptr_t)frame;
    i9100_puts("\nI9100 PANIC BACKTRACE (raw, no locks)\n");
    for (unsigned n=0;fp && n<24;n++) {
        unsigned words[2];
        if ((fp&3U) || !i9100_irq_snapshot_read((const void *)(uintptr_t)fp,
            words,sizeof(words))) break;
        i9100_puthex(fp); i9100_puts(" : "); i9100_puthex(words[1]); i9100_puts("\n");
        if (words[0]<=fp || words[0]-fp>65536U) break;
        fp=words[0];
    }
    i9100_puts(i9100_panic_recovery_enabled ?
        "I9100 PANIC_WAIT seconds=180 route=DOWNLOAD\n" :
        "I9100 PANIC_WAIT reset=disabled\n");
    ios7i9100_panic_recovery_wait();
}
void __attribute__((noreturn)) ios7i9100_recovery_test_panic(void)
{
    panic("I9100 controlled panic: verify retained log and 180-second Download route");
    ios7i9100_panic_recovery_wait();
}
static int i9100_os_reboot_download;
static int i9100_wdt_reboot_test;
static vm_offset_t i9100_reboot_wdt, i9100_reboot_cmu;
/* version, opt-in, mapped, attempted, arm-result, first/last count, polls.
 * A runtime arm/fallback is also sealed in the existing PMU boot trace. */
volatile uint32_t i9100_wdt_reboot_diag[8]={1};
/* Wave 31A-1 (Elden P1): Runtime hardware WDT watchdog diagnostic (i9100wdtlive=1). */
struct I9100WdtLiveDiag {
    uint32_t enabled;
    uint32_t kicks;
    uint32_t timeout_reload;
    uint32_t last_kick_tick;
};
volatile struct I9100WdtLiveDiag i9100_wdt_live_diag;
void ios7i9100_wdt_live_kick(uint32_t tick)
{
    if (!i9100_wdt_live_diag.enabled || !i9100_reboot_wdt) return;
    *(volatile uint32_t *)(i9100_reboot_wdt + 8U) = i9100_wdt_live_diag.timeout_reload;
    __asm__ volatile("dsb sy" ::: "memory");
    i9100_wdt_live_diag.kicks++;
    i9100_wdt_live_diag.last_kick_tick = tick;
}
static int i9100_lpm_loader_supported;
static vm_offset_t i9100_lpm_gpio;
extern volatile uint32_t i9100_power_connected;
extern volatile uint32_t i9100_charge_epoch_live[I9100_CHARGE_EPOCH_WORDS];
static void i9100_trace(unsigned int stage, unsigned int reason,
    unsigned int pc, unsigned int lr, unsigned int far, unsigned int fsr);
int ios7i9100_wdt_download_test(void);
static int i9100_halt_restart(unsigned int action)
{
    /* OS callers arrive after BSD shutdown/sync. The explicit serial test
     * wrapper reaches only restart after the existing USB ACK grace; it
     * does not introduce syscall/filesystem work in the USB IRQ context. */
    if(!i9100_trace_pmu)return -1;
    if(action==kPEHaltCPU && i9100_lpm_loader_supported){
        (void)ml_set_interrupts_enabled(FALSE);
        if (i9100_wdt_live_diag.enabled && i9100_reboot_wdt) {
            *(volatile uint32_t *)(i9100_reboot_wdt + 0U) = I9100_WDT_CONTROL & ~0x25U;
            __asm__ volatile("dsb sy" ::: "memory");
            i9100_wdt_live_diag.enabled = 0U;
        }
        for(;;){
            unsigned cable=i9100_lpm_gpio?
                !(*(volatile uint32_t*)(i9100_lpm_gpio+0x104)&(1U<<5)):i9100_power_connected;
            if(cable){
                if(i9100_trace_cell){
                    uint32_t checksum=i9100_charge_epoch_seal(
                        (volatile uint32_t *)(i9100_trace_cell+I9100_CHARGE_EPOCH_OFFSET),
                        i9100_charge_epoch_live,mach_absolute_time());
                    *(volatile uint32_t*)(i9100_trace_pmu+0x818)=I9100_CHARGE_EPOCH_MARKER;
                    *(volatile uint32_t*)(i9100_trace_pmu+0x81c)=checksum;
                    __asm__ volatile("dsb sy" ::: "memory");
                }
                *(volatile uint32_t*)(i9100_trace_pmu+0x808)=0;
                *(volatile uint32_t*)(i9100_trace_pmu+0x80c)=0;
                __asm__ volatile("dsb sy" ::: "memory");
                *(volatile uint32_t*)(i9100_trace_pmu+0x400)=1;
                for(;;)__asm__ volatile("wfi");
            }
            if(!i9100_lpm_gpio || (*(volatile uint32_t*)(i9100_lpm_gpio+0xc44)&(1U<<7))){
                *(volatile uint32_t*)(i9100_trace_pmu+0x330c)&=~256U;
                __asm__ volatile("dsb sy" ::: "memory");
            }
            __asm__ volatile("wfi");
        }
    }
    if (action != kPERestartCPU) return -1;
    (void)ml_set_interrupts_enabled(FALSE);
    i9100_trace(0x0d00U | (action & 0xffU), 0x48414c54U,
                (uint32_t)(uintptr_t)__builtin_return_address(0), 0, 0, 0);
    if (i9100_wdt_reboot_test && i9100_os_reboot_download) {
        unsigned result;
        i9100_wdt_reboot_diag[3]=1;
        *(volatile uint32_t *)(i9100_trace_pmu+0x818)=0x77660000U | I9100_WDT_PENDING_STAGE;
        *(volatile uint32_t *)(i9100_trace_pmu+0x81c)=0x574454ffU;
        __asm__ volatile("dsb sy" ::: "memory");
        result=i9100_wdt_download_arm(i9100_trace_pmu,
            i9100_reboot_cmu,i9100_reboot_wdt,&i9100_wdt_reboot_diag[5]);
        i9100_wdt_reboot_diag[4]=result;
        *(volatile uint32_t *)(i9100_trace_pmu+0x818)=0x77660000U |
            (result ? I9100_WDT_FAILED_STAGE : I9100_WDT_ARMED_STAGE);
        *(volatile uint32_t *)(i9100_trace_pmu+0x81c)=0x57445400U | result;
        __asm__ volatile("dsb sy" ::: "memory");
        if (!result) {
            /* Real hardware should reset while this independent, bounded
             * counter monitor runs. Never claim the software fallback as
             * evidence that the watchdog reset route worked. */
            result=0x80U | i9100_wdt_wait_reset(i9100_reboot_wdt);
            i9100_wdt_reboot_diag[4]=result;
            *(volatile uint32_t *)(i9100_reboot_wdt+0)=I9100_WDT_CONTROL & ~0x25U;
            *(volatile uint32_t *)(i9100_trace_pmu+0x818)=0x77660000U | I9100_WDT_NO_RESET_STAGE;
            *(volatile uint32_t *)(i9100_trace_pmu+0x81c)=0x57445400U | result;
            __asm__ volatile("dsb sy" ::: "memory");
        }
    }
    i9100_pmu_reset_registers(i9100_trace_pmu, i9100_os_reboot_download);
    for (;;) __asm__ volatile("wfi");
}
int ios7i9100_wdt_download_test(void)
{
    /* Serial reboot-download normally resets directly, bypassing the PE
     * OS callback. Use the same qualified opt-in terminal reset body only
     * for that download action; default and normal serial resets retain
     * their established PMU path. An enabled test does not return. */
    if (!i9100_wdt_reboot_test || !i9100_os_reboot_download || !i9100_trace_pmu) return 0;
    (void)i9100_halt_restart(kPERestartCPU);
    return 0;
}
static void i9100_trace(unsigned int stage, unsigned int reason,
    unsigned int pc, unsigned int lr, unsigned int far, unsigned int fsr)
{
    if (i9100_trace_pmu) {
        *(volatile unsigned int *)(i9100_trace_pmu + 0x818) = 0x77660000U | stage;
        *(volatile unsigned int *)(i9100_trace_pmu + 0x81c) = reason;
    }
    if (i9100_trace_cell) {
        volatile unsigned int *cell = (volatile unsigned int *)i9100_trace_cell;
        cell[0] = 0;
        cell[1] = stage; cell[2] = reason; cell[3] = pc;
        cell[4] = lr; cell[5] = far; cell[6] = fsr;
        cell[11]=0;
        if (reason && i9100_copypv_last[0]) {
            /* Last copy arguments, not an attribution unless PC/LR also
             * identify copypv. Keep its flags/caller across Download. */
            cell[7]=i9100_copypv_last[6];cell[8]=i9100_copypv_last[7];
            cell[9]=i9100_copypv_last[1];cell[10]=i9100_copypv_last[3];
            cell[11]=0x43505931U;
        }
        __asm__ volatile("dsb sy" ::: "memory");
        cell[0] = 0xcafebabeU;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

/* A fault in the panic/debugger path must not re-enter VM, printf or Debugger.
 * Keep the primary header and show the first secondary fault below it. Even
 * the emergency output may fault, so close the gate before touching it. */
void ios7i9100_abort_during_fatal(unsigned int pc,unsigned int lr,
    unsigned int far,unsigned int fsr,unsigned int psr,unsigned int type)
{
    static volatile unsigned int entered;
    if(!i9100_fatal_active)return;
    __asm__ volatile("cpsid if" ::: "memory");
    if(!entered){
        entered=1;
        if(i9100_recovery_inside) {
            i9100_usbcdc_panic_disable();
            i9100_pixels=0;
        }
        i9100_puts("\nSECONDARY ABORT; panic output stopped\nPC=");i9100_puthex(pc);
        i9100_puts(" LR=");i9100_puthex(lr);i9100_puts(" TYPE=");i9100_puthex(type);
        i9100_puts("\nFAR=");i9100_puthex(far);i9100_puts(" FSR=");i9100_puthex(fsr);
        i9100_puts(" PSR=");i9100_puthex(psr);i9100_puts("\n");
    }
    ios7i9100_panic_recovery_wait();
}

void __attribute__((noreturn)) ios7i9100_nested_panic_stop(void)
{
    static volatile unsigned int entered;
    __asm__ volatile("cpsid if" ::: "memory");
    if(!entered){
        entered=1;
        i9100_puts("\nSECONDARY PANIC; panic output stopped\n");
    }
    ios7i9100_panic_recovery_wait();
}

void ios7i9100_stage(unsigned int n)
{
    (void)n;
}

static unsigned int i9100_callsite(void *r){ return (((unsigned int)r)&~1U)-4U; }

int ios7i9100_fatal_report(unsigned int cat, unsigned int cs,
    unsigned int pc, unsigned int lr, unsigned int far, unsigned int fsr,
    unsigned int mask, const char *msg)
{
    if(i9100_fatal_active) return 0;
    i9100_fatal_active=1;
    unsigned fatal_mask;
    __asm__ volatile("mrs %0,cpsr\n\tcpsid if" : "=r"(fatal_mask) :: "memory");
    i9100_panic_prepare(cat,cs,pc,lr,far,fsr,pc ? mask : fatal_mask);
    i9100_trace(0x8000U | (i9100_stage & 0xffU), cat, pc ? pc : cs, lr, far, fsr);
    i9100_fatal_callsite=cs;
    /* Reclaim an existing framebuffer before panic_prologue can take locks.
     * No IO mapping, allocation, timebase or IOKit calls on this path. */
    i9100_panel_console_enabled=1;
    i9100f_cx=i9100f_cy=0;i9100f_wiped=1;
    if(i9100_pixels)
        for(unsigned int n=0;n<480U*800U;n++)i9100_pixels[n]=0xff000000U;
    /* Fatal formatting uses the direct panel/USB sinks below. The normal
     * console switch can acquire a lock held by the interrupted context. */
    i9100_fatal_category=cat;
    i9100_fatal_state[0]=cat; i9100_fatal_state[1]=i9100_stage;
    i9100_fatal_state[2]=mask&15U; i9100_fatal_state[3]=pc;
    i9100_fatal_state[4]=lr; i9100_fatal_state[5]=far; i9100_fatal_state[6]=fsr;

    i9100_puts("\n\n*** KERNEL FATAL: ");
    if (msg) i9100_puts(msg);
    i9100_puts(" ***\nCAT="); i9100_puthex(cat);
    i9100_puts(" CALL="); i9100_puthex(cs);
    i9100_puts(" STAGE="); i9100_puthex(i9100_stage);
    i9100_puts(" PC="); i9100_puthex(pc);
    i9100_puts(" LR="); i9100_puthex(lr);
    i9100_puts(" FAR="); i9100_puthex(far);
    i9100_puts(" FSR="); i9100_puthex(fsr);
    i9100_puts("\n");
    if (i9100_fimd_map && i9100_fb_physical && i9100_scanout_pa != i9100_fb_physical) {
        i9100_fimd_program_win0_unlocked(i9100_fb_physical, 1920U);
    }
    if (i9100_fimd_map) *(volatile unsigned int *)(i9100_fimd_map + 0x1A4) = 3;

    return 1;
}

int ios7i9100_fatal_context(unsigned callsite, const void *context, const char *message)
{
    struct I9100PanicContext registers;
    /* ARM trap.c supplies this exact layout. Test the current translation
     * first; an invalid context still records the known callsite/message. */
    if (context && i9100_irq_snapshot_read(context, &registers, sizeof(registers)))
        return ios7i9100_fatal_report(0xf103U,callsite,registers.pc,registers.lr,
            registers.far,registers.fsr,registers.cpsr,message);
    return ios7i9100_fatal_report(0xf103U,callsite,0,0,0,0,0,message);
}

void ios7i9100_panic_fault_registers(const void *context)
{
    struct I9100PanicContext registers;
    static const char *const names[13] = {"r0=","r1=","r2=","r3=","r4=","r5=",
        "r6=","r7=","r8=","r9=","r10=","r11=","r12="};
    if (!context || !i9100_irq_snapshot_read(context,&registers,sizeof(registers))) {
        i9100_puts("\nFAULT REGISTERS unavailable\n");
        return;
    }
    i9100_puts("\nFAULT REGISTERS\n");
    for (unsigned n=0;n<13;n++) {
        i9100_puts(names[n]);i9100_puthex(registers.r[n]);
        i9100_puts((n&3U)==3U ? "\n" : " ");
    }
    i9100_puts("sp=");i9100_puthex(registers.sp);
    i9100_puts(" lr=");i9100_puthex(registers.lr);
    i9100_puts(" pc=");i9100_puthex(registers.pc);
    i9100_puts("\ncpsr=");i9100_puthex(registers.cpsr);
    i9100_puts(" fsr=");i9100_puthex(registers.fsr);
    i9100_puts(" far=");i9100_puthex(registers.far);i9100_puts("\n");
}

void __attribute__((noreturn)) ios7i9100_final_boundary(unsigned int reason)
{
    i9100_puts("\n*** FINAL BOUNDARY: reason=");
    i9100_puthex(reason);
    i9100_puts(" ***\n");
    if (i9100_fimd_map) *(volatile unsigned int *)(i9100_fimd_map + 0x1A4) = 3;
    if(reason) ios7i9100_fatal_report(0xf000U|(reason&0xfffU),
        i9100_callsite(__builtin_return_address(0)),0,0,0,0,0,"ENTRY GUARD");
    __asm__ volatile("cpsid if" ::: "memory");
    ios7i9100_panic_recovery_wait();
}

void ios7i9100_forget_early_maps(void){ i9100_pixels=0; i9100_fb_map=0; }

/* UART S3C: UART2 @0x13820000 (Micro-USB), UART0 @0x13800000 (QEMU / console). */
#define I9100_UART2_PA 0x13820000U
#define I9100_UART0_PA 0x13800000U
static vm_offset_t i9100_uart2_map;
static vm_offset_t i9100_uart0_map;
static int i9100_uart_mode = 0; /* 1 = UART0 (QEMU), 2 = UART2 (Micro-USB) */

static void i9100_check_uart_mode(void)
{
    if (i9100_uart_mode == 0) {
        boot_args *args = (boot_args *)PE_state.bootArgs;
        if (args && args->machineType != 0) {
            i9100_uart_mode = 2; /* Real hardware: always UART2 (Micro-USB) */
            return;
        }
        if (args && args->CommandLine[0]) {
            const char *cmd = args->CommandLine;
            for (const char *p = cmd; *p; p++) {
                if (p[0] == 'i' && p[1] == '9' && p[2] == '1' && p[3] == '0' && p[4] == '0' &&
                    p[5] == 'u' && p[6] == 'a' && p[7] == 'r' && p[8] == 't' && p[9] == '=') {
                    if (p[10] == '2') i9100_uart_mode = 2;
                    else i9100_uart_mode = 1;
                    return;
                }
            }
        }
        i9100_uart_mode = 1; /* Default to UART0 for QEMU */
    }
}

static void i9100_uart_putc_phys(char c)
{
    i9100_check_uart_mode();
    if (i9100_uart_mode == 2) {
        volatile unsigned int *stat = (volatile unsigned int *)(I9100_UART2_PA + 0x10);
        if (!(*stat & 2)) return;
        volatile unsigned int *utxh2 = (volatile unsigned int *)(I9100_UART2_PA + 0x20);
        *utxh2 = (unsigned int)(unsigned char)c;
    } else {
        volatile unsigned int *utxh0 = (volatile unsigned int *)(I9100_UART0_PA + 0x20);
        *utxh0 = (unsigned int)(unsigned char)c;
    }
}

static void i9100_uart_putc_raw(char c)
{
    i9100_check_uart_mode();
    if (i9100_uart_mode == 2) {
        if (i9100_uart2_map >= 0x80000000U) {
            volatile unsigned int *stat = (volatile unsigned int *)(i9100_uart2_map + 0x10);
            if (!(*stat & 2)) return;
            volatile unsigned int *utxh2 = (volatile unsigned int *)(i9100_uart2_map + 0x20);
            *utxh2 = (unsigned int)(unsigned char)c;
        }
    } else {
        if (i9100_uart0_map >= 0x80000000U) {
            volatile unsigned int *utxh0 = (volatile unsigned int *)(i9100_uart0_map + 0x20);
            *utxh0 = (unsigned int)(unsigned char)c;
        }
    }
}

void ios7i9100_debug_putc(char c)
{
    if (i9100_fatal_active) { i9100_usbcdc_putc(c); return; }
    if(i9100_console_count < 1024) i9100_console_count++;
    if((i9100_uart2_map >= 0x80000000U) || (i9100_uart0_map >= 0x80000000U))
        i9100_uart_putc_raw(c);
    else
        i9100_uart_putc_phys(c);
    i9100_usbcdc_putc(c);
}

static void i9100_puts(const char *s)
{
    while(*s) {
        ios7i9100_debug_putc(*s);
        ios7i9100_fast_putc(*s);
        s++;
    }
}

static void i9100_puthex(unsigned int v)
{
    int i; char h[8];
    for(i=0;i<8;i++){ unsigned int n=(v>>((7-i)*4))&15U; h[i]=(char)(n<10?('0'+n):('a'+n-10)); }
    for(i=0;i<8;i++) {
        ios7i9100_debug_putc(h[i]);
        ios7i9100_fast_putc(h[i]);
    }
}

static int i9100_getc(void){ return -1; }
static void i9100_uart_init(void){ }
void ios7i9100_kernel_continuing(void){ }
void ios7i9100_timer_observe(unsigned int t,unsigned int c,unsigned int pc,unsigned int cpsr);
int ios7i9100_panic_text_begin(unsigned int reason,unsigned int known,unsigned int primary)
{
    if(!primary || !i9100_fatal_active || i9100_panic_text_mode)return 0;
    i9100_panic_text_mode=1;i9100_panic_reason=reason;
    i9100_panic_reason_known=known;return 1;
}
void ios7i9100_panic_text_putc(char c)
{
    if(i9100_panic_text_mode!=1)return;
    if(i9100_panic_text_len<sizeof(i9100_panic_text))
        i9100_panic_text[i9100_panic_text_len++]=c;
    else i9100_panic_text_truncated=1;
}
void ios7i9100_panic_text_end(void)
{
    if(i9100_panic_text_mode!=1)return;
    i9100_panic_text_mode=2;
    if(!i9100_pixels)return;
    /* Preserve the primary cause while the normal debugger dumps many pages.
     * The top 256 rows are reserved; only the remaining body may scroll. */
    for(unsigned int n=0;n<480U*256U;n++)i9100_pixels[n]=0xff000000U;
    i9100f_cx=i9100f_cy=0;
    i9100_puts("MALI33 CALL=");i9100_puthex(i9100_fatal_callsite);
    i9100_puts(" CAT=");i9100_puthex(i9100_fatal_category);
    i9100_puts("\nFORMATTED PANIC");
    if(i9100_panic_reason_known){
        i9100_puts(" REASON=");i9100_puthex(i9100_panic_reason);
    }
    i9100_puts("\n");
    unsigned int n;
    for(n=0;n<i9100_panic_text_len && i9100f_cy<224U;n++)
        ios7i9100_fast_putc(i9100_panic_text[n]);
    if(n<i9100_panic_text_len || i9100_panic_text_truncated){
        i9100f_cx=0;i9100f_cy=224U;
        i9100_puts("[message truncated; full output on serial]");
    }
    i9100_panic_header_frozen=1;
    i9100f_cx=0;i9100f_cy=256U;
    __asm__ volatile("dsb sy" ::: "memory");
    if(i9100_fimd_map)*(volatile unsigned int *)(i9100_fimd_map+0x1a4)=3;
}

/* Compact runtime overlay for GPU, BAT and LIVE IRQ. Enable with i9100perf=1.
 * Keep RAM observations and the working trace/input path independently of
 * what is displayed. Fatal reporting still owns its separate console. */
extern unsigned char iso_font[];
extern volatile uint32_t i9100_perf_sd_kib, i9100_perf_sd_ms;
extern volatile uint32_t i9100_perf_sd_div, i9100_perf_sd_errors;
extern volatile uint32_t i9100_power_valid,i9100_power_percent,i9100_power_mv;
extern volatile uint32_t i9100_power_connected,i9100_power_charging,i9100_power_revision_value;
extern volatile int32_t i9100_power_temp,i9100_power_reason;
static int i9100_perf_strip = 0;
static uint64_t i9100_perf_last_ticks;
static volatile uint32_t i9100_irq_frame_tick,i9100_irq_frame_seen;
static uint32_t i9100_perf_last_irqs;
static volatile uint32_t i9100_live_irq_count, i9100_live_irq_pc;
volatile struct i9100_pc_sample i9100_irq_pc_sample={.version=2,.period=37};
struct I9100FramePerformance {
    uint32_t frames, copy_us, gap_ms, irq_delta, sctlr, ram_cache, fb_cache;
};
volatile struct I9100FramePerformance i9100_frame_performance;
volatile struct I9100ProcessExit i9100_process_exit;
volatile struct I9100ProcessExit i9100_backboard_exit;
volatile struct I9100SignalRequest i9100_signal_pending[3], i9100_signal_exit;

static struct I9100StderrBuffer i9100_pref_stderr_buffer;
void ios7i9100_stderr_bytes(unsigned pid, unsigned task, const char *bytes, unsigned size)
{
    unsigned mask;
    __asm__ volatile("mrs %0,cpsr\n\tcpsid if" : "=r"(mask) :: "memory");
    i9100_stderr_append(pid, task, bytes, size);
    __asm__ volatile("msr cpsr_c,%0" :: "r"(mask) : "memory");
}

void ios7i9100_pref_stderr_bytes(unsigned pid, unsigned task, const char *bytes, unsigned size)
{
    unsigned mask;
    __asm__ volatile("mrs %0,cpsr\n\tcpsid if" : "=r"(mask) :: "memory");
    i9100_stderr_append_to(&i9100_pref_stderr_buffer, pid, task, bytes, size);
    i9100_stderr_append(pid, task, bytes, size);
    __asm__ volatile("msr cpsr_c,%0" :: "r"(mask) : "memory");
}

static unsigned i9100_copy_stderr_buf(char *out, unsigned cap, const char *tag,
                                      const struct I9100StderrBuffer *b)
{
    if (!out || !cap || !b || (!b->used && !b->diagnostic[0])) return 0;
    unsigned pos = 0;
    int n = snprintf(out + pos, cap - pos, "STDERR[%s pid=%u]: ", tag, b->pid);
    if (n > 0) pos += ((unsigned)n < cap - pos) ? (unsigned)n : (cap - pos - 1U);
    if (b->diagnostic[0] && pos + 8U < cap) {
        n = snprintf(out + pos, cap - pos, "diag=\"%s\" | ", b->diagnostic);
        if (n > 0) pos += ((unsigned)n < cap - pos) ? (unsigned)n : (cap - pos - 1U);
    }
    unsigned take = b->used;
    if (take > 256U) take = 256U;
    unsigned start = (b->head + 512U - take) & 511U;
    for (unsigned i = 0; i < take && pos + 2U < cap; i++) {
        char c = b->ring[(start + i) & 511U];
        out[pos++] = (c == '\n') ? ' ' : c;
    }
    if (pos + 1U < cap) out[pos++] = '\n';
    out[pos] = '\0';
    return pos;
}

unsigned ios7i9100_stderr_tail_dump(char *out, unsigned cap)
{
    if (!out || cap < 2U) return 0;
    unsigned mask;
    struct I9100StderrBuffer snap_pref, snap_main;
    __asm__ volatile("mrs %0,cpsr\n\tcpsid if" : "=r"(mask) :: "memory");
    snap_pref = i9100_pref_stderr_buffer;
    snap_main = i9100_stderr_buffer;
    __asm__ volatile("msr cpsr_c,%0" :: "r"(mask) : "memory");
    unsigned used = 0;
    used += i9100_copy_stderr_buf(out + used, cap - used, "Preferences", &snap_pref);
    if (snap_main.pid != snap_pref.pid || snap_main.task != snap_pref.task) {
        used += i9100_copy_stderr_buf(out + used, cap - used, "Main", &snap_main);
    }
    return used;
}

void ios7i9100_abort_publish(const struct I9100AbortTrace *record)
{
    unsigned mask;
    __asm__ volatile("mrs %0,cpsr\n\tcpsid if" : "=r"(mask) :: "memory");
    i9100_abort_store(record);
    __asm__ volatile("msr cpsr_c,%0" :: "r"(mask) : "memory");
}

void ios7i9100_backboard_stderr_bytes(unsigned pid, unsigned task, const char *bytes, unsigned size)
{
    unsigned mask;
    __asm__ volatile("mrs %0,cpsr\n\tcpsid if" : "=r"(mask) :: "memory");
    i9100_stderr_append_to(&i9100_backboard_stderr_buffer, pid, task, bytes, size);
    __asm__ volatile("msr cpsr_c,%0" :: "r"(mask) : "memory");
}

void ios7i9100_backboard_abort_publish(const struct I9100AbortTrace *record)
{
    unsigned mask;
    __asm__ volatile("mrs %0,cpsr\n\tcpsid if" : "=r"(mask) :: "memory");
    i9100_abort_store_to(&i9100_backboard_abort_observation, &i9100_backboard_stderr_buffer, record);
    __asm__ volatile("msr cpsr_c,%0" :: "r"(mask) : "memory");
}

void ios7i9100_signal_request(unsigned pid, unsigned task, unsigned signal,
    unsigned context_pid, const char *name, unsigned pc, unsigned lr,
    unsigned caller_pc, unsigned irq, unsigned flavor)
{
    unsigned mask;
    __asm__ volatile("mrs %0,cpsr\n\tcpsid if" : "=r"(mask) :: "memory");
    i9100_signal_publish(&i9100_signal_pending[signal == 9 ? 1 : signal == 6 ? 2 : 0], pid, task, signal, context_pid,
        name, pc, lr, caller_pc, irq, flavor);
    __asm__ volatile("msr cpsr_c,%0" :: "r"(mask) : "memory");
}

void ios7i9100_process_exit(unsigned role, unsigned pid, unsigned task,
    unsigned signal, unsigned exit_code,
    unsigned known, unsigned exception, unsigned code, unsigned subcode,
    unsigned free_pages)
{
    unsigned mask;
    __asm__ volatile("mrs %0,cpsr\n\tcpsid if" : "=r"(mask) :: "memory");
    if (role == 1) i9100_signal_latch(pid, task, signal);
    i9100_process_publish(role == 1 ? &i9100_process_exit : &i9100_backboard_exit,
                         pid, signal, exit_code, known,
                         exception, code, subcode, free_pages);
    __asm__ volatile("msr cpsr_c,%0" :: "r"(mask) : "memory");
}

static void i9100_perf_text(unsigned y, const char *s)
{
    for (unsigned x = 0; x < 60; x++) {
        unsigned char ch = *s ? (unsigned char)*s++ : ' ';
        for (unsigned row = 0; row < 16; row++) {
            unsigned char bits = iso_font[ch * 16 + row];
            for (unsigned bit = 0; bit < 8; bit++)
                i9100_pixels[(y + row) * 480 + x * 8 + bit] =
                    (bits & (1U << bit)) ? 0xffffffffU : 0xff000000U;
        }
    }
}

static void i9100_gpu_text(void)
{
 char line[64];
 snprintf(line,sizeof(line),"GPU S%u E%d R%u C%u P%u J%u X%u A%x M%x G%u U%u/%d",
  i9100_mali_observation.phase,i9100_mali_observation.error,
  i9100_mali_observation.restore,i9100_mali_observation.clock_mhz,
  i9100_mali_observation.pixels,
  i9100_mali_observation.trial,i9100_mali_observation.textures,
  i9100_mali_observation.render_mask,i9100_mali_observation.mmu_fault,
  i9100_mali_observation.guard,i9100_mali_user_completed,i9100_mali_user_error);
 i9100_perf_text(752,line);
 if(i9100_mali_observation.error){
  snprintf(line,sizeof(line),"GPU B%04x:%08x IRQ%x/%x T%u V%u PP%x",
   i9100_mali_observation.bad_offset,i9100_mali_observation.actual,
   i9100_mali_observation.gp_irq,i9100_mali_observation.pp_irq,
   i9100_mali_observation.triangles,i9100_mali_observation.vertices,
   i9100_mali_observation.pp_mask);
  i9100_perf_text(736,line);
 }
}

/* Use the same three rows after every present and from the IRQ observer.
 * Otherwise a new UI frame erases LIVE IRQ until the next timer update. */
static unsigned i9100_status_text(void)
{
 /* The IRQ diagnostic must not write or trigger the panel while an owned
  * sleep/blank transition is active. RAM liveness continues independently. */
 if(!i9100_perf_strip || !i9100_pixels || i9100_fatal_active ||
    i9100_display_power_guard || ios7i9100_display_refresh_blocked())return 0;
 char line[64];
 i9100_gpu_text();
 if(i9100_power_valid)
  snprintf(line,sizeof(line),"BAT %u%% %umV T%d/10C USB%u CHG%u R%d REV%u",
   i9100_power_percent,i9100_power_mv,i9100_power_temp,
   i9100_power_connected,i9100_power_charging,i9100_power_reason,i9100_power_revision_value);
 else snprintf(line,sizeof(line),"BAT unknown R%d REV%u (charging status unverified)",
   i9100_power_reason,i9100_power_revision_value);
 i9100_perf_text(768,line);
 unsigned count=i9100_live_irq_count,pc=i9100_live_irq_pc;
 char live[]="LIVE IRQ 00000000 PC 00000000";
 for(unsigned n=0;n<8;n++){
  live[9+n]="0123456789abcdef"[(count>>((7U-n)*4))&15U];
  live[21+n]="0123456789abcdef"[(pc>>((7U-n)*4))&15U];
 }
 i9100_perf_text(784,live);
 return 1;
}
extern volatile int i9100_panel_console_enabled;
/* IRQ progress display: no allocation, I2C, IOKit calls or locks. A UI
 * stall with LIVE IRQ still advancing differs from an IRQ-masked hard hang.
 * Saved PC is the interrupted context, not proof that this PC caused a stall. */
void ios7i9100_timer_observe(unsigned t,unsigned count,unsigned pc,unsigned cpsr)
{
 (void)t;
 if(count%37U==0)i9100_pc_sample_record(&i9100_irq_pc_sample,pc,cpsr);
 if(count%100U)return;
 i9100_live_irq_pc=pc;i9100_live_irq_count=count;
 if(!i9100_perf_strip)return;
 if(!i9100_irq_frame_seen ||
    i9100_panel_console_enabled || !i9100_pixels || i9100_fatal_active)return;
 if(i9100_scanout_pa && i9100_scanout_pa != i9100_fb_physical)return;
 if(!i9100_status_text())return;
 __asm__ volatile("dsb sy" ::: "memory");
 if(i9100_fimd_map)*(volatile unsigned int *)(i9100_fimd_map+0x1a4)=3;
}

/* Direct-FB backend: 480x800x32 BGRA CPU copy. */
static uint64_t i9100_graphics_seq = 1;
static void i9100_frame_copy(void *destination,const void *source,uint32_t bytes)
{
    bcopy(source,destination,bytes);
}

int ios7i9100_display_ready(void)
{
    return i9100_pixels && !i9100_fatal_active &&
        PE_state.video.v_width==480 && PE_state.video.v_height==800 &&
        PE_state.video.v_rowBytes==1920 && PE_state.video.v_depth==32;
}

int ios7i9100_display_render_size(uint32_t *width,uint32_t *height,uint32_t *row)
{
 extern int i9100_bootargs_uicanvas_value(void);
 if(!width || !height || !row || !ios7i9100_display_ready())return 0;
 /* Wave 35A-1: exact 3:2 320x534 -> 480x800 canvas (default OFF, gated by i9100canvas320=1). */
 static int canvas320_cached = -1;
 if (canvas320_cached < 0) {
  int c320 = 0;
  if (PE_parse_boot_argn("i9100canvas320", &c320, sizeof(c320)) && c320 == 1)
   canvas320_cached = 1;
  else
   canvas320_cached = 0;
 }
 if (canvas320_cached == 1) {
  *width = 320U; *height = 534U; *row = 1280U;
  return 1;
 }
 int canvas=i9100_bootargs_uicanvas_value();
 if (canvas == 720) {
  *width = 720U; *height = 1200U; *row = 2880U;
 } else if (canvas == 640) {
  *width = 640U; *height = 1066U; *row = 2560U;
 } else if (canvas == 360) {
  *width = 360U; *height = 600U; *row = 1440U;
 } else if (canvas == 320) {
  *width = 320U; *height = 534U; *row = 1280U;
 } else {
  *width = 480U; *height = 800U; *row = 1920U;
 }
 return 1;
}

int ios7i9100_display_present(const uint8_t *px, uint32_t bytes, uint32_t row,
                             uint32_t fmt, uint64_t *seq)
{
    if(!px||!seq) return 0;
    if(!(fmt==0x42475241U||fmt==0x52474241U)) return 0;
    if(!ios7i9100_display_ready()) return 0;
    uint64_t began = I9100_get_timebase();
    /* Use the ARM burst-copy implementation instead of 1.5M byte iterations
     * in the unoptimized kernel. Validate the full pitched source footprint. */
    uint32_t render_width,render_height,render_row;
    if(!ios7i9100_display_render_size(&render_width,&render_height,&render_row))return 0;
    if(render_width==720){
        if(i9100_panel_console_enabled) i9100_expand_canvas_invalidate();
        if(!i9100_downsample_canvas_720x1200((volatile uint32_t *)i9100_pixels,px,bytes,row))return 0;
    }else if(render_width==640){
        if(i9100_panel_console_enabled) i9100_expand_canvas_invalidate();
        if(!i9100_downsample_canvas_640x1066((volatile uint32_t *)i9100_pixels,px,bytes,row))return 0;
    }else if(render_width==320){
        if(i9100_panel_console_enabled) i9100_expand_canvas_invalidate();
        if(!i9100_expand_canvas_320x534((volatile uint32_t *)i9100_pixels,px,bytes,row))return 0;
    }else if(render_width==360){
        if(i9100_panel_console_enabled) i9100_expand_canvas_invalidate();
        if(!i9100_expand_canvas((volatile uint32_t *)i9100_pixels,px,bytes,row))return 0;
    }else{
        i9100_expand_canvas_invalidate();
        if(!i9100_copy_frame((void *)(uintptr_t)i9100_pixels,px,bytes,row,i9100_frame_copy))return 0;
    }
    __asm__ volatile("dsb sy" ::: "memory");
    uint64_t ended = I9100_get_timebase();
    struct I9100TimerSnapshot timer;
    I9100_timer_snapshot(&timer);
    i9100_frame_performance.frames++;
    i9100_frame_performance.copy_us = (uint32_t)((ended - began) / 24ULL);
    i9100_frame_performance.gap_ms = i9100_perf_last_ticks ?
        (uint32_t)((began - i9100_perf_last_ticks) / 24000ULL) : 0;
    i9100_frame_performance.irq_delta = i9100_perf_last_ticks ?
        timer.irq_count - i9100_perf_last_irqs : 0;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(i9100_frame_performance.sctlr));
    {
        vm_offset_t ram_pte = pmap_pte(kernel_pmap, (vm_offset_t)px);
        vm_offset_t fb_pte = pmap_pte(kernel_pmap, (vm_offset_t)i9100_pixels);
        i9100_frame_performance.ram_cache = ram_pte ? *(uint32_t *)ram_pte & 0x1ccU : 0;
        i9100_frame_performance.fb_cache = fb_pte ? *(uint32_t *)fb_pte & 0x1ccU : 0;
    }
    i9100_perf_last_ticks = began;
    i9100_irq_frame_tick=(uint32_t)began;i9100_irq_frame_seen=1;
    i9100_perf_last_irqs = timer.irq_count;
    if (i9100_perf_strip) i9100_status_text();
    __asm__ volatile("dsb sy" ::: "memory");
    *seq=i9100_graphics_seq++;
    if(!i9100_graphics_seq) i9100_graphics_seq=1;
    i9100_panel_console_enabled=0;
    i9100_fimd_restore_fb_locked();
    if (i9100_fimd_map) {
        *(volatile unsigned int *)(i9100_fimd_map + 0x1A4) = 3;
    }
    return 1;
}

int ios7i9100_display_completed(uint64_t s){ return s && s<i9100_graphics_seq; }

unsigned ios7i9100_display_zc_enabled(void)
{
    return (i9100_display_zc_enabled == 1U && !i9100_zc_quarantined) ? 1U : 0U;
}

unsigned int ios7i9100_display_active_scanout_pa(void)
{
    if (i9100_scanout_pa && i9100_scanout_stride == 1920U) {
        return i9100_scanout_pa;
    }
    return i9100_fb_physical;
}

void ios7i9100_display_zc_note_fallback(void)
{
    i9100_zc_fallbacks++;
    i9100_fimd_restore_fb_locked();
}

uint32_t ios7i9100_display_fb_physical(void)
{
    if (!i9100_fimd_map || !i9100_fb_physical || !ios7i9100_display_ready())
        return 0U;
    return (uint32_t)i9100_fb_physical;
}

void *ios7i9100_display_fb_kva(void)
{
    return (void *)(uintptr_t)i9100_pixels;
}

uint64_t ios7i9100_display_timebase(void)
{
    return I9100_get_timebase();
}

/* Wave 121A: Commit a Mali-400 MP4 hardware-downsampled 720x1200 -> 480x800 frame. */
int ios7i9100_display_commit_hw_scaled(uint64_t began_ticks, uint32_t fb_phys_addr,
                                       uint64_t *seq)
{
    if (!seq || !i9100_fimd_map || !ios7i9100_display_ready()) return 0;
    if (ios7i9100_display_refresh_blocked() || i9100_display_power_guard) return 0;
    if (!fb_phys_addr || (fb_phys_addr & 63U) != 0U) fb_phys_addr = i9100_fb_physical;
    if (!fb_phys_addr) return 0;

    i9100_expand_canvas_invalidate();
    __asm__ volatile("dsb sy" ::: "memory");

    /* OracleDiff-G1 P0-K2 (Wave 125G fix): Bounded pre-trigger wait for any previous
     * I80 DMA (TRIGCON bit 1 SWTRGCMD_I80 == 0; bit 0 is TRGMODE_I80 which stays 1!)
     * before switching WIN0 base PA. With Mali FIMD double-buffering, this is ~0 us
     * in steady state and prevents mid-scanout tearing without stalling 25 ms/frame. */
    {
        uint64_t wait_t0 = I9100_get_timebase();
        while ((*(volatile unsigned int *)(i9100_fimd_map + 0x1A4) & 2U) != 0U) {
            if ((I9100_get_timebase() - wait_t0) >= 600000ULL) break;
        }
    }

    boolean_t irq = ml_set_interrupts_enabled(FALSE);
    if (i9100_scanout_pa != fb_phys_addr || i9100_scanout_stride != 1920U) {
        i9100_fimd_program_win0_unlocked(fb_phys_addr, 1920U);
    }
    *(volatile unsigned int *)(i9100_fimd_map + 0x1A4) = 3;
    __asm__ volatile("dsb sy" ::: "memory");
    ml_set_interrupts_enabled(irq);

    uint64_t ended = I9100_get_timebase();
    struct I9100TimerSnapshot timer;
    I9100_timer_snapshot(&timer);
    i9100_frame_performance.frames++;
    i9100_frame_performance.copy_us = (ended >= began_ticks) ?
        (uint32_t)((ended - began_ticks) / 24ULL) : 0U;
    i9100_frame_performance.gap_ms = i9100_perf_last_ticks ?
        (uint32_t)((began_ticks - i9100_perf_last_ticks) / 24000ULL) : 0U;
    i9100_frame_performance.irq_delta = i9100_perf_last_ticks ?
        timer.irq_count - i9100_perf_last_irqs : 0U;
    i9100_perf_last_ticks = began_ticks;
    i9100_irq_frame_tick = (uint32_t)began_ticks;
    i9100_irq_frame_seen = 1;
    i9100_perf_last_irqs = timer.irq_count;
    if (i9100_perf_strip) i9100_status_text();
    __asm__ volatile("dsb sy" ::: "memory");
    *seq = i9100_graphics_seq++;
    if (!i9100_graphics_seq) i9100_graphics_seq = 1;
    i9100_panel_console_enabled = 0;
    i9100_zc_presents++;
    return 1;
}

int ios7i9100_display_present_phys(uint32_t phys_addr, uint32_t bytes,
                                   uint32_t stride, uint32_t fmt, uint64_t *seq)
{
    uint32_t render_width = 0, render_height = 0, render_row = 0;
    uint64_t footprint, start_ticks, timeout_ticks;
    boolean_t irq;
    int done = 0;

    if (!seq || !i9100_display_zc_enabled || i9100_zc_quarantined) return 0;
    if (!i9100_fimd_map || !ios7i9100_display_ready()) return 0;
    if (ios7i9100_display_refresh_blocked() || i9100_display_power_guard) return 0;
    if (fmt != 0x42475241U) return 0;
    if (!ios7i9100_display_render_size(&render_width, &render_height, &render_row)) return 0;
    if (render_width != 480U || render_height != 800U) return 0;
    if (phys_addr < 0x40000000U || (phys_addr & 63U) != 0U) return 0;
    if (stride < 1920U || (stride & 63U) != 0U || (stride - 1920U) > 8191U) return 0;
    footprint = (uint64_t)stride * 800ULL;
    if ((uint64_t)bytes < footprint) return 0;
    if ((uint64_t)phys_addr + footprint > 0x80000000ULL) return 0;

    irq = ml_set_interrupts_enabled(FALSE);
    i9100_fimd_program_win0_unlocked(phys_addr, stride);
    *(volatile unsigned int *)(i9100_fimd_map + 0x1A4) = 3;
    __asm__ volatile("dsb sy" ::: "memory");
    ml_set_interrupts_enabled(irq);

    /* Bounded poll for I80 SWTRGCMD_I80 completion (50 ms at 24 MHz MCT = 1,200,000 ticks). */
    start_ticks = I9100_get_timebase();
    timeout_ticks = 1200000ULL;
    for (;;) {
        uint32_t trig = *(volatile unsigned int *)(i9100_fimd_map + 0x1A4);
        if ((trig & 2U) == 0U) { done = 1; break; }
        if ((I9100_get_timebase() - start_ticks) >= timeout_ticks) break;
    }
    if (!done) {
        i9100_zc_timeouts++;
        i9100_zc_quarantined = 1U;
        i9100_fimd_restore_fb_locked();
        return 0;
    }

    i9100_zc_presents++;
    i9100_panel_console_enabled = 0;
    *seq = i9100_graphics_seq++;
    if (!i9100_graphics_seq) i9100_graphics_seq = 1;
    return 1;
}

static int i9100_video_ok(const boot_args *a)
{
    unsigned long long ramend = (unsigned long long)a->physBase + a->memSize;
    return a->Revision==1 && a->Version==2 && a->virtBase==0x80000000U &&
        a->physBase==0x40000000U && a->memSize>=0x20000000U &&
        a->topOfKernelData>=a->physBase && !(a->topOfKernelData&0x3fffU) &&
        (unsigned long long)a->topOfKernelData+0x220000U<=ramend &&
        a->Video.v_width==480 && a->Video.v_height==800 &&
        a->Video.v_rowBytes==1920 && a->Video.v_depth==32 &&
        !(a->Video.v_baseAddr&3U) &&
        a->Video.v_baseAddr >= 0x40000000U && a->Video.v_baseAddr < 0x80000000U;
}

void ios7i9100_checkpoint(boot_args *a, unsigned int stage)
{
    if(i9100_fatal_active) return;
    if(stage==6){
        if(!i9100_video_ok(a)) ios7i9100_final_boundary(1);
        i9100_fb_physical=a->Video.v_baseAddr;
        i9100_pixels=(volatile unsigned int *)i9100_fb_physical;
        gPESocDispatch.uart_putc=ios7i9100_debug_putc;
        gPESocDispatch.uart_getc=i9100_getc;
        gPESocDispatch.uart_init=i9100_uart_init;
        i9100_puts("i9100 stage6 video ok\n");
    }
    if(stage!=i9100_stage+1U||stage<6||stage>10){
        if(!(stage==6&&i9100_stage==0)) ios7i9100_final_boundary(3);
    }
    i9100_stage=stage;
    i9100_trace(0x100U | stage, 0, 0, 0, 0, 0);
    if(stage==7) i9100_puts("i9100 stage7\n");
    else if(stage==8) i9100_puts("i9100 stage8\n");
    else if(stage==9) i9100_puts("i9100 stage9\n");
    else if(stage==10) i9100_puts("i9100 stage10\n");
}

void PE_init_SocSupport_stub(void)
{
    DTEntry chosen;
    ios7lab_i9100_handoff *h=0;
    unsigned int size=0;
    boot_args *args=(boot_args *)PE_state.bootArgs;
    vm_offset_t fb;
    static ios7lab_i9100_handoff i9100_default_handoff;
    i9100_trace_pmu=ml_io_map(0x10020000, 0x4000);
    int lpm_loader=0;
    i9100_lpm_loader_supported=PE_parse_boot_argn("i9100lpmloader",&lpm_loader,4) && lpm_loader==1;
    if(i9100_lpm_loader_supported)i9100_lpm_gpio=ml_io_map(0x11000000,4096);
    (void)PE_parse_boot_argn("i9100panelsleep",&i9100_panel_sleep_enabled,sizeof(i9100_panel_sleep_enabled));
    if(i9100_panel_sleep_enabled==1){
        i9100_panel_gpio=ml_io_map(0x11000000,4096);
        i9100_panel_spi.io=(struct i9100_panel_spi_io){(void *)i9100_panel_gpio,
            i9100_panel_gpio_read,i9100_panel_gpio_write,i9100_panel_delay,i9100_panel_enter,i9100_panel_leave};
        i9100_panel_sleep.io=(struct i9100_panel_sleep_io){&i9100_panel_spi,
            i9100_panel_read_byte,i9100_panel_command,i9100_panel_scan_read,i9100_panel_scan_write,i9100_panel_wait};
        i9100_panel_bl.io=(struct i9100_panel_brightness_io){&i9100_panel_spi,
            i9100_panel_read_byte,i9100_panel_command};
        i9100_panel_diag_publish();
        i9100_panel_bl_diag_publish();
    }
    i9100_trace_cell=ml_io_map(0x7ffe0000, 0x1000);
    i9100_previous_charge_usb_capture(i9100_previous_charge_usb_diag,
        (const volatile uint32_t *)i9100_trace_cell);
    i9100_capture_charge_clock_boot();
    i9100_cpu_hw_diag_sample(i9100_trace_pmu);
    int panic_recovery = 0;
    i9100_panic_recovery_enabled =
        PE_parse_boot_argn("i9100panicrecovery", &panic_recovery,
            sizeof(panic_recovery)) && panic_recovery == 1;
    int reboot_download = 0;
    i9100_os_reboot_download =
        PE_parse_boot_argn("i9100rebootdownload", &reboot_download,
            sizeof(reboot_download)) && reboot_download == 1;
    int wdt_test=0;
    i9100_wdt_reboot_test=i9100_os_reboot_download &&
        PE_parse_boot_argn("i9100wdtreboottest",&wdt_test,sizeof(wdt_test)) && wdt_test==1;
    if (i9100_wdt_reboot_test) {
        i9100_reboot_cmu=ml_io_map(0x10030000,0x10000);
        i9100_reboot_wdt=ml_io_map(0x10060000,0x1000);
    }
    i9100_wdt_reboot_diag[1]=i9100_wdt_reboot_test;
    i9100_wdt_reboot_diag[2]=i9100_reboot_cmu && i9100_reboot_wdt;
    int wdt_live = 0;
    if (PE_parse_boot_argn("i9100wdtlive", &wdt_live, sizeof(wdt_live)) && wdt_live == 1) {
        if (!i9100_reboot_cmu) i9100_reboot_cmu = ml_io_map(0x10030000, 0x10000);
        if (!i9100_reboot_wdt) i9100_reboot_wdt = ml_io_map(0x10060000, 0x1000);
        if (i9100_trace_pmu && i9100_reboot_cmu && i9100_reboot_wdt) {
            const uint32_t reload = 45000U; /* ~15-20s at PCLK/256/128 */
            *(volatile uint32_t *)(i9100_trace_pmu + 0x808U) = 0x12345678U;
            *(volatile uint32_t *)(i9100_trace_pmu + 0x80cU) = 0x12345671U;
            __asm__ volatile("dsb sy" ::: "memory");
            *(volatile uint32_t *)(i9100_reboot_cmu + 0xc960U) |= I9100_WDT_GATE;
            __asm__ volatile("dsb sy" ::: "memory");
            *(volatile uint32_t *)(i9100_reboot_wdt + 0U) &= ~0x25U;
            __asm__ volatile("dsb sy" ::: "memory");
            *(volatile uint32_t *)(i9100_reboot_wdt + 4U) = reload;
            *(volatile uint32_t *)(i9100_reboot_wdt + 8U) = reload;
            *(volatile uint32_t *)(i9100_reboot_wdt + 0U) = I9100_WDT_CONTROL;
            __asm__ volatile("dsb sy" ::: "memory");
            i9100_wdt_live_diag.timeout_reload = reload;
            i9100_wdt_live_diag.enabled = 1U;
        }
    }
    PE_halt_restart = i9100_halt_restart;
    if (DTLookupEntry(0,"/chosen",&chosen)==kSuccess) {
        struct I9100PreviousBoot *previous=0;
        unsigned previous_bytes=0;
        if (DTGetProperty(chosen,I9100_PREVIOUS_BOOT_PROPERTY,
                          (void **)&previous,&previous_bytes)==kSuccess &&
            previous && previous_bytes==sizeof(*previous) &&
            previous->magic==I9100_PREVIOUS_BOOT_MAGIC && previous->version==1 &&
            previous->bytes==sizeof(*previous) && !(previous->valid&~7U))
            memcpy(&i9100_previous_boot,previous,sizeof(*previous));
        struct I9100BootSource *source=0;unsigned source_bytes=0;
        if(DTGetProperty(chosen,I9100_BOOT_SOURCE_PROPERTY,(void**)&source,&source_bytes)==kSuccess &&
           source && source_bytes==sizeof(*source) && source->magic==I9100_BOOT_SOURCE_MAGIC &&
           source->version==1 && !(source->flags&~3U))
            memcpy(&i9100_boot_source,source,sizeof(*source));
    }
    i9100_trace(0x108, 0, 0, 0, 0, 0);
    if(!i9100_video_ok(args)) ios7i9100_final_boundary(4);

    if(DTLookupEntry(0,"/chosen",&chosen)==kSuccess &&
       DTGetProperty(chosen,IOS7LAB_I9100_DT_PROPERTY,(void **)&h,&size)==kSuccess &&
       size==128&&h&&h->magic==IOS7LAB_I9100_MAGIC&&h->version==1&&
       h->bytes==128&&h->machine==0x4210U){
        /* loader-provided handoff accepted */
    }else{
        i9100_default_handoff.magic=IOS7LAB_I9100_MAGIC; i9100_default_handoff.version=1;
        i9100_default_handoff.bytes=128; i9100_default_handoff.flags=IOS7LAB_I9100_FLAGS;
        i9100_default_handoff.machine=0x4210U;
        i9100_default_handoff.disp_physical=args->Video.v_baseAddr;
        i9100_default_handoff.dma_address=args->Video.v_baseAddr;
        i9100_default_handoff.dma_stride=1920; i9100_default_handoff.dma_xy=0;
        i9100_default_handoff.width=480; i9100_default_handoff.height=800;
        i9100_default_handoff.row_bytes=1920; i9100_default_handoff.pixel_format=0x42475241U;
        i9100_default_handoff.framebuffer_bytes=1536000;
        i9100_default_handoff.memory_base=args->physBase;
        i9100_default_handoff.memory_bytes=args->memSize;
        i9100_default_handoff.top_of_kernel_data=args->topOfKernelData;
        i9100_default_handoff.checkpoint_count=5;
        h=&i9100_default_handoff;
    }
    (void)h;
    (void)PE_parse_boot_argn("i9100perf", &i9100_perf_strip, sizeof(i9100_perf_strip));
    {
        int zc = 0;
        if (PE_parse_boot_argn("display_zc", &zc, sizeof(zc)) && zc == 1)
            i9100_display_zc_enabled = 1U;
    }
    {
        extern int i9100_als_boot_init(int boot_arg_present, uint32_t boot_arg_value);
        uint32_t als_val = 0U;
        int als_present = PE_parse_boot_argn("i9100als", &als_val, sizeof(als_val)) ? 1 : 0;
        (void)i9100_als_boot_init(als_present, als_val);
    }
    {
        extern int i9100_haptic_boot_init(int boot_arg_present, uint32_t boot_arg_value);
        uint32_t haptic_val = 0U;
        int haptic_present = PE_parse_boot_argn("i9100haptic", &haptic_val, sizeof(haptic_val)) ? 1 : 0;
        (void)i9100_haptic_boot_init(haptic_present, haptic_val);
    }
    {
        extern int i9100_sensors_boot_init(int boot_arg_present, uint32_t boot_arg_value);
        uint32_t sensors_val = 0U;
        int sensors_present = PE_parse_boot_argn("i9100sensors", &sensors_val, sizeof(sensors_val)) ? 1 : 0;
        (void)i9100_sensors_boot_init(sensors_present, sensors_val);
    }
    {
        extern int i9100_audio_boot_init(int boot_arg_present, uint32_t boot_arg_value);
        uint32_t audio_val = 0U;
        int audio_present = PE_parse_boot_argn("i9100audio", &audio_val, sizeof(audio_val)) ? 1 : 0;
        (void)i9100_audio_boot_init(audio_present, audio_val);
    }
    {
        extern int i9100_camera_boot_init(int boot_arg_present, uint32_t boot_arg_value);
        uint32_t camera_val = 1U;
        int camera_present = PE_parse_boot_argn("i9100camera", &camera_val, sizeof(camera_val)) ? 1 : 1;
        (void)i9100_camera_boot_init(camera_present, camera_val);
    }
    {
        extern int i9100_bt_diag_boot_init(int boot_arg_present, uint32_t boot_arg_value);
        uint32_t bt_val = 1U;
        int bt_present = PE_parse_boot_argn("i9100bt", &bt_val, sizeof(bt_val)) ? 1 : 1;
        (void)i9100_bt_diag_boot_init(bt_present, bt_val);
    }
    {
        extern int i9100_mfc_boot_init(int boot_arg_present, uint32_t boot_arg_value);
        uint32_t mfc_val = 0U;
        int mfc_present = PE_parse_boot_argn("i9100mfc", &mfc_val, sizeof(mfc_val)) ? 1 : 0;
        (void)i9100_mfc_boot_init(mfc_present, mfc_val);
    }
    {
        extern int i9100_wifi_boot_init(int boot_arg_present, uint32_t boot_arg_value);
        uint32_t wifi_val = 1U;
        int wifi_present = PE_parse_boot_argn("i9100wifi", &wifi_val, sizeof(wifi_val)) ? 1 : 1;
        (void)i9100_wifi_boot_init(wifi_present, wifi_val);
    }
    {
        extern int i9100_bus_boot_init(int boot_arg_present, uint32_t boot_arg_value);
        uint32_t bus_val = 0U;
        int bus_present = PE_parse_boot_argn("i9100bus", &bus_val, sizeof(bus_val)) ? 1 : 0;
        (void)i9100_bus_boot_init(bus_present, bus_val);
    }
    {
        uint32_t gps_val = 1U;
        int gps_present = PE_parse_boot_argn("i9100gps", &gps_val, sizeof(gps_val)) ? 1 : 1;
        i9100_gps_boot_contract_init(&i9100_gps_diag, gps_present, gps_val);
    }

    fb=io_map_spec((vm_map_offset_t)i9100_fb_physical, 1536000, VM_WIMG_WTHRU);
    if(!fb) fb=ml_io_map(i9100_fb_physical, 1536000);
    i9100_uart2_map=ml_io_map(I9100_UART2_PA, 4096);
    i9100_uart0_map=ml_io_map(I9100_UART0_PA, 4096);
    i9100_usbcdc_setmap();
    if(!fb || (!i9100_uart2_map && !i9100_uart0_map)) ios7i9100_final_boundary(5);

    i9100_pixels=(volatile unsigned int *)fb;
    i9100_fb_map=fb;
    PE_state.video.v_baseAddr=fb;
    PE_state.video.v_rowBytes=1920; PE_state.video.v_width=480;
    PE_state.video.v_height=800; PE_state.video.v_depth=32;

    gPESocDispatch.uart_putc=ios7i9100_debug_putc;
    gPESocDispatch.uart_getc=i9100_getc;
    gPESocDispatch.uart_init=i9100_uart_init;
    gPESocDispatch.interrupt_init=I9100_interrupt_init;
    gPESocDispatch.timebase_init=I9100_timebase_init;
    gPESocDispatch.handle_interrupt=I9100_handle_interrupt;
    gPESocDispatch.get_timebase=I9100_get_timebase;
    gPESocDispatch.timer_value=I9100_timer_value;
    gPESocDispatch.timer_enabled=I9100_timer_enabled;

    {
        PE_Video cv=PE_state.video;
        cv.v_baseAddr=i9100_fb_physical|1U; cv.v_baseAddrHigh=0;
        cv.v_offset=0; cv.v_length=800U*1920U;
        cv.v_width=480; cv.v_height=800; cv.v_rowBytes=1920; cv.v_depth=32;
        cv.v_scale=kPEScaleFactor1x;
        initialize_screen(&cv,kPETextMode);
    }
    ios7i9100_checkpoint(args, 9);
    __asm__ volatile("" ::: "memory");

    /* Map FIMD controller and configure Window 0 */
    i9100_fimd_map = ml_io_map(0x11C00000, 0x10000);
    vm_offset_t sysreg = ml_io_map(0x10010000, 4096);
    if (sysreg) {
        *(volatile unsigned int *)(sysreg + 0x210) |= (1U << 1); /* LCD bypass */
    }

    if (i9100_fimd_map) {
        /* Read live buffers of all windows */
        unsigned int bufs[5];
        bufs[0] = *(volatile unsigned int *)(i9100_fimd_map + 0xA0);
        bufs[1] = *(volatile unsigned int *)(i9100_fimd_map + 0xA8);
        bufs[2] = *(volatile unsigned int *)(i9100_fimd_map + 0xB0);
        bufs[3] = *(volatile unsigned int *)(i9100_fimd_map + 0xB8);
        bufs[4] = *(volatile unsigned int *)(i9100_fimd_map + 0xC0);

        /* Clear any live buffer S-Boot used to black */
        int w;
        for (w = 0; w < 5; w++) {
            if (bufs[w] >= 0x40000000U && bufs[w] < 0x80000000U && bufs[w] != i9100_fb_physical) {
                vm_offset_t mb = ml_io_map(bufs[w], 1536000);
                if (mb) {
                    volatile unsigned int *p = (volatile unsigned int *)mb;
                    unsigned int i;
                    for (i = 0; i < 480 * 800; i++) p[i] = 0xFF000000U;
                }
            }
        }

        /* Disable overlay windows 1, 2, 3, 4 */
        *(volatile unsigned int *)(i9100_fimd_map + 0x24) = 0;
        *(volatile unsigned int *)(i9100_fimd_map + 0x28) = 0;
        *(volatile unsigned int *)(i9100_fimd_map + 0x2C) = 0;
        *(volatile unsigned int *)(i9100_fimd_map + 0x30) = 0;

        /* Clear PRTCON protect */
        *(volatile unsigned int *)(i9100_fimd_map + 0x0C) = 0;

        /* Protect shadow registers during configuration */
        *(volatile unsigned int *)(i9100_fimd_map + 0x34) = (1U << 10) | 1U;

        /* Repoint Window 0 to our framebuffer */
        *(volatile unsigned int *)(i9100_fimd_map + 0xA0) = i9100_fb_physical;
        *(volatile unsigned int *)(i9100_fimd_map + 0xD0) = i9100_fb_physical + 480 * 800 * 4;
        *(volatile unsigned int *)(i9100_fimd_map + 0x100) = (480 * 4) | (0 << 13);
        i9100_scanout_pa = i9100_fb_physical;
        i9100_scanout_stride = 1920U;
        *(volatile unsigned int *)(i9100_fimd_map + 0x40) = 0;
        *(volatile unsigned int *)(i9100_fimd_map + 0x44) = (479U << 11) | 799U;
        *(volatile unsigned int *)(i9100_fimd_map + 0x48) = 480 * 800;

        /* WINCON0: 24bpp 888, word swap, window enable */
        unsigned int orig_w0 = *(volatile unsigned int *)(i9100_fimd_map + 0x20);
        unsigned int new_w0 = (orig_w0 & ~(0xFU << 2)) | (11U << 2) | (1U << 15) | 1U;
        *(volatile unsigned int *)(i9100_fimd_map + 0x20) = new_w0;

        /* Unprotect shadow: allow update at vsync */
        *(volatile unsigned int *)(i9100_fimd_map + 0x34) = 1U;

        /* Enable video output in VIDCON0 */
        *(volatile unsigned int *)(i9100_fimd_map + 0x00) |= 3U;

        /* Forward RGB order */
        *(volatile unsigned int *)(i9100_fimd_map + 0x2020) = 0;

        /* Trigger I80 command */
        *(volatile unsigned int *)(i9100_fimd_map + 0x1A4) = 3;
    }

    /* Clear framebuffer to black */
    {
        unsigned int i;
        for (i = 0; i < 480 * 800; i++) i9100_pixels[i] = 0xFF000000U;
    }
    i9100f_wiped = 1;
    i9100f_cx = 0;
    i9100f_cy = 0;

    if (i9100_fimd_map) {
        *(volatile unsigned int *)(i9100_fimd_map + 0x1A4) = 3;
    }

    i9100_puts("\n========================================\n");
    i9100_puts("  Darwin/XNU iOS 7 for Samsung Galaxy S2\n");
    i9100_puts("  Exynos 4210 Dual Cortex-A9 (GT-I9100)\n");
    i9100_puts("  AMOLED Display Console 480x800 OK!\n");
    i9100_puts("========================================\n\n");
}

/* Fast panel console */
#define I9100F_W 8U
#define I9100F_H 16U
#define I9100F_COLS 60U
#define I9100F_ROWS 50U
#define I9100F_FB_W 480U
#define I9100F_FB_H 800U
extern unsigned char iso_font[];
extern boolean_t pmap_initialized;

static void i9100f_blank_line(volatile unsigned int *fb, unsigned int y)
{
    unsigned int x, yy;
    for (yy = 0; yy < 16; yy++) {
        volatile unsigned int *row = fb + (y + yy) * 480U;
        for (x = 0; x < 480; x += 8) {
            row[x + 0] = 0xFF000000U;
            row[x + 1] = 0xFF000000U;
            row[x + 2] = 0xFF000000U;
            row[x + 3] = 0xFF000000U;
            row[x + 4] = 0xFF000000U;
            row[x + 5] = 0xFF000000U;
            row[x + 6] = 0xFF000000U;
            row[x + 7] = 0xFF000000U;
        }
    }
}

static void i9100f_scroll_up(volatile unsigned int *fb)
{
    /* Scroll up by 4 lines (64 pixels = 4 * 16) at once with burst bcopy */
    const unsigned int scroll_lines = 64U;
    const unsigned int first_row = i9100_panic_header_frozen ? 256U : 0U;
    const unsigned int copy_words = 480U * (800U - scroll_lines - first_row);

    bcopy((const void *)(uintptr_t)(fb + (480U * (first_row + scroll_lines))),
          (void *)(uintptr_t)(fb + 480U * first_row),
          copy_words * sizeof(unsigned int));

    /* Blank the bottom 64 lines */
    volatile unsigned int *bottom = fb + 480U * (800U - scroll_lines);
    unsigned int blank_words = 480U * scroll_lines;
    for (unsigned int i = 0; i < blank_words; i++) {
        bottom[i] = 0xFF000000U;
    }
}

static void i9100f_newline(volatile unsigned int *fb)
{
    i9100f_cx = 0;
    if (i9100f_cy + 16U >= 800U) {
        i9100f_scroll_up(fb);
        i9100f_cy = 800U - 64U;
    } else {
        i9100f_cy += 16U;
        i9100f_blank_line(fb, i9100f_cy);
    }
    if (i9100_fimd_map) *(volatile unsigned int *)(i9100_fimd_map + 0x1A4) = 3;
}

void ios7i9100_fast_putc(char c)
{
    volatile unsigned int *fb = i9100_pixels;
    unsigned int x, y;
    unsigned char uc = (unsigned char)c;
    if (!i9100_panel_console_enabled) return;

    if (!i9100f_remapped && pmap_initialized && !i9100_fatal_active) {
        vm_offset_t nfb = io_map_spec((vm_map_offset_t)i9100_fb_physical, 1536000, VM_WIMG_WTHRU);
        if (!nfb) nfb = ml_io_map(i9100_fb_physical, 1536000);
        if (nfb) { i9100_pixels = (volatile unsigned int *)nfb; fb = i9100_pixels; }
        vm_offset_t nfimd = ml_io_map(0x11C00000, 0x10000);
        if (nfimd) { i9100_fimd_map = nfimd; }
        i9100f_remapped = 1;
    }
    if (!fb) return;
    if (!i9100f_wiped) {
        unsigned int i, n = 480U * 800U;
        for (i = 0; i < n; i++) fb[i] = 0xFF000000U;
        i9100f_wiped = 1;
        i9100f_cx = 0; i9100f_cy = 0;
    }
    if(i9100_panic_header_frozen && i9100f_cy<256U){
        i9100f_cx=0;i9100f_cy=256U;
    }
    if (c == '\n') {
        i9100f_newline(fb);
    }
    else if (c == '\r') { i9100f_cx = 0; }
    else if (c == '\t') {
        i9100f_cx = (i9100f_cx + 32) & ~31U;
        if (i9100f_cx + 8 > 480) i9100f_newline(fb);
    }
    else if (uc >= 32 && uc < 127) {
        unsigned char *g = &iso_font[uc * 16];
        for (y = 0; y < 16; y++) {
            unsigned char bits = g[y];
            volatile unsigned int *row =
                fb + (i9100f_cy + y) * 480U + i9100f_cx;
            for (x = 0; x < 8; x++)
                row[x] = (bits & (1U << x)) ? 0xFFFFFFFFU : 0xFF000000U;
        }
        i9100f_cx += 8;
        if (i9100f_cx + 8 > 480) {
            i9100f_newline(fb);
        }
    }
}
#endif
