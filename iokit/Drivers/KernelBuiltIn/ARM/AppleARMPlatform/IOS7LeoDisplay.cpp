#if defined(BOARD_CONFIG_QSD8250_LEO) || defined(BOARD_CONFIG_EXYNOS3475_J1XLTE) || defined(BOARD_CONFIG_EXYNOS4210_I9100)
/* Leo adaptation of proven original iOS7 CPU surface/discovery wire. */
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOMessage.h>
#include <IOKit/IOCommand.h>
#include <libkern/OSAtomic.h>
#include <libkern/c++/OSUnserialize.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSString.h>
#include <IOKit/IODeviceTreeSupport.h>
#include "IOS7LabSurfaceGeometry.h"
#include "i9100_swapmeta.h"
#if defined(BOARD_CONFIG_EXYNOS3475_J1XLTE)
/* J1 backend: direct-FB present/ready/completed (see pe_exynos3475_j1.c). */
extern "C" {
int ios7j1_display_ready(void);
int ios7j1_display_present(const unsigned char *px,unsigned int bytes,unsigned int row,
                           unsigned int fmt,unsigned long long *seq);
int ios7j1_display_completed(unsigned long long seq);
}
#define ios7leo_display_ready ios7j1_display_ready
#define ios7leo_display_present(px,bytes,row,fmt,seq) ios7j1_display_present((const unsigned char*)(px),(bytes),(row),(fmt),(unsigned long long*)(seq))
#define ios7leo_display_completed(s) ios7j1_display_completed((unsigned long long)(s))
/* Memory-room check is PE-agnostic; reuse Leo observation header types. */
#include "IOS7LeoDisplayObservation.h"
#elif defined(BOARD_CONFIG_EXYNOS4210_I9100)
/* i9100 backend: direct-FB present/ready/completed (see pe_exynos4210_i9100.c). */
extern "C" {
int ios7i9100_display_ready(void);
int ios7i9100_display_present(const unsigned char *px,unsigned int bytes,unsigned int row,
                             unsigned int fmt,unsigned long long *seq);
int ios7i9100_display_completed(unsigned long long seq);
int ios7i9100_display_render_size(uint32_t *width,uint32_t *height,uint32_t *row);
int ios7leo_display_power(uint32_t state);
unsigned ios7i9100_display_refresh_blocked(void);
extern "C" unsigned ios7i9100_display_zc_enabled(void);
extern "C" int ios7i9100_display_present_phys(uint32_t phys_addr,uint32_t bytes,
                                   uint32_t stride,uint32_t fmt,
                                   unsigned long long *seq);
extern "C" void ios7i9100_display_zc_note_fallback(void);
uint64_t ios7i9100_display_timebase(void);
int ios7i9100_display_commit_hw_scaled(uint64_t began_ticks, uint32_t fb_phys_addr,
                                       unsigned long long *seq);
int ios7i9100_mali_scale_present_to_fimd(uint32_t src_phys, uint32_t src_w, uint32_t src_h, uint32_t src_stride,
                                         uint32_t *out_fb_phys, void **out_fb_kva);
void ios7i9100_gpu_flight_record(uint32_t surface_id, uint32_t fb_pa, const uint8_t *fb_kva,
                                 uint32_t copy_us, uint32_t flags);
void ios7i9100_mali_on_display_blank(void);
int ios7i9100_display_probe_panel_brightness(void);
int ios7i9100_display_set_brightness(uint32_t level);
uint32_t ios7i9100_display_get_brightness(void);
void i9100_hw_probe_init_workers(void);
#include <kern/thread_call.h>
volatile uint32_t i9100_panel_brightness_status = 0U; /* 0=idle 1=ok 2=fail 3=pending */
volatile uint32_t i9100_clcd_setprop_calls = 0U;
static thread_call_t g_i9100_bl_call = 0;
static volatile uint32_t g_i9100_bl_pending_val = 0xFFFFFFFFU;
static void i9100_brightness_worker(thread_call_param_t unused0, thread_call_param_t unused1)
{
    (void)unused0; (void)unused1;
    uint32_t req = g_i9100_bl_pending_val;
    if (req == 0xFFFFFFFFU) {
        int ok = ios7i9100_display_probe_panel_brightness();
        i9100_panel_brightness_status = ok ? 1U : 2U;
        return;
    }
    int ok = ios7i9100_display_set_brightness(req);
    i9100_panel_brightness_status = ok ? 1U : 2U;
}
int i9100_brightness_request_async(uint32_t level)
{
    if (!g_i9100_bl_call || level > 255U) return 0;
    g_i9100_bl_pending_val = level;
    i9100_panel_brightness_status = 3U;
    __sync_synchronize();
    thread_call_enter(g_i9100_bl_call);
    return 1;
}

typedef int (*ios7i9100_mali_fence_wait_fn)(uint64_t fence_seq,uint32_t timeout_ms);
typedef int (*ios7i9100_mali_quarantine_fn)(void);
typedef void (*ios7i9100_display_release_fn)(uint32_t surface_id,uint64_t release_fence);
void ios7i9100_display_register_fence_hooks(ios7i9100_mali_fence_wait_fn wait_fn,
                                            ios7i9100_mali_quarantine_fn quarantined_fn,
                                            ios7i9100_display_release_fn release_fn);
int ios7i9100_display_set_surface_zc(uint32_t surface_id,uint32_t phys_addr,
                                     uint64_t acquire_fence,uint64_t release_fence,
                                     uint32_t is_non_cacheable);
int ios7i9100_display_lookup_surface_pages(uint32_t surface_id,
                                           uint32_t mark_scanout_nc,
                                           uint32_t *out_page_pas,
                                           uint32_t max_pages,
                                           uint32_t *out_page_count,
                                           uint32_t *out_width,
                                           uint32_t *out_height,
                                           uint32_t *out_stride,
                                           uint32_t *out_alloc_bytes,
                                           uint32_t *out_phys_base,
                                           void **out_retained_desc);
uint32_t ios7i9100_display_active_scanout_surface_id(uint32_t *out_width,
                                                     uint32_t *out_height,
                                                     uint32_t *out_stride);
#include <vm/pmap.h>
addr64_t kvtophys(vm_offset_t va);
void pmap_set_cache_attributes(ppnum_t, unsigned int);
boolean_t PE_parse_boot_argn(const char *, void *, int);
#include "i9100_mali_v2.h"
}
#define ios7leo_display_ready ios7i9100_display_ready
#define ios7leo_display_present(px,bytes,row,fmt,seq) ios7i9100_display_present((const unsigned char*)(px),(bytes),(row),(fmt),(unsigned long long*)(seq))
#define ios7leo_display_completed(s) ios7i9100_display_completed((unsigned long long)(s))
#include "IOS7LeoDisplayObservation.h"
#else
#include "IOS7LeoDisplayBackend.h"
#include "IOS7LeoDisplayObservation.h"
#endif
#include "IOS7LeoGraphicsState.h"
#include "i9100_power_budget_diag.h"
#include <mach/vm_param.h>
extern "C" {
#include <pexpert/pexpert.h>
#include <mach/mach_time.h>
#include <kern/clock.h>
extern void task_reference(task_t);
extern void task_deallocate(task_t);
extern unsigned int vm_page_free_count,vm_page_free_reserved,vm_page_free_target;
extern unsigned int vm_page_inactive_count,vm_page_speculative_count;
/* Exact naked-send-right API: osfmk/ipc/ipc_port.h442 / ipc_port.c1107.
 * mach/port.h makes mach_port_t and ipc_port_t the same kernel pointer type. */
extern ipc_port_t ipc_port_copy_send(ipc_port_t);
extern void *get_bsdtask_info(task_t);
struct proc;
extern int proc_pid(struct proc *);
}

struct LeoGraphicsCall {
    uint64_t transaction;
    uint32_t surface,reason,mismatch;
    bool backend;
};
enum { LEO_VSYNC_PORT=1,LEO_VSYNC_CALLBACK=2,LEO_VSYNC_EMIT=3,LEO_VSYNC_CLOSE=4,
    LEO_VSYNC_POWER=5,LEO_VSYNC_JOIN=6,LEO_VSYNC_LEAVE=7 };
struct LeoVsyncAction {
    uint32_t operation;
    mach_port_t port;
    UInt32 type;
    io_user_reference_t refcon,callback;
    IOTimerEventSource *sender;
};
static volatile UInt32 leo_graphics_guard,leo_graphics_losses,leo_graphics_unknown;
static volatile UInt32 leo_graphics_client_ids;
static LeoGraphicsState leo_graphics_state;
static LeoGraphicsEvent leo_graphics_events[LEO_GRAPHICS_EVENT_CAPACITY];
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
extern "C" {
volatile uint32_t i9100_display_client_power_diag[I9100_POWER_BUDGET_WORDS] = {
    1, 0, I9100_POWER_BUDGET_STRIDE, I9100_POWER_BUDGET_CAPACITY
};
}
#endif
static void leo_graphics_inc(uint32_t *value){if(*value!=UINT32_MAX)++*value;}
static void leo_graphics_drop(void)
{
    for(unsigned i=0;i<4;i++){
        UInt32 old=leo_graphics_losses;
        if(old==UINT32_MAX)return;
        if(OSCompareAndSwap(old,old+1U,&leo_graphics_losses))return;
    }
    (void)OSCompareAndSwap(0U,1U,&leo_graphics_unknown);
}
static bool leo_graphics_try(void)
{
    if(OSCompareAndSwap(0U,1U,&leo_graphics_guard))return true;
    leo_graphics_drop();return false;
}
static void leo_graphics_unlock(void){OSMemoryBarrier();leo_graphics_guard=0;}
static void leo_graphics_attempt(uint32_t selector)
{
    if(!leo_graphics_try())return;
    uint32_t *counter=selector==4?&leo_graphics_state.selector4_calls:
        selector==5?&leo_graphics_state.selector5_calls:
        selector==6?&leo_graphics_state.selector6_calls:&leo_graphics_state.selector9_calls;
    leo_graphics_inc(counter);leo_graphics_unlock();
}
static void leo_graphics_open(uint32_t client,uint32_t pid)
{
    if(!leo_graphics_try())return;
    leo_graphics_inc(&leo_graphics_state.clients);
    leo_graphics_state.latest_open_client=client;
    leo_graphics_state.latest_open_pid=pid;
    leo_graphics_unlock();
}
static void leo_graphics_prereq_attempt(uint32_t client,uint32_t pid,uint32_t selector)
{
    if(!leo_graphics_try())return;
    uint32_t *counter=selector==3?&leo_graphics_state.selector3_calls:
        selector==8?&leo_graphics_state.selector8_calls:
        &leo_graphics_state.selector18_calls;
    leo_graphics_inc(counter);
    leo_graphics_state.prereq_last_client=client;
    leo_graphics_state.prereq_last_pid=pid;
    leo_graphics_state.prereq_last_selector=selector;
    leo_graphics_state.prereq_last_result=UINT32_MAX;
    leo_graphics_unlock();
}
static void leo_graphics_prereq_result(uint32_t client,uint32_t pid,uint32_t selector,
    IOReturn result)
{
    if(!leo_graphics_try())return;
    if(result==kIOReturnSuccess){
        uint32_t *counter=selector==3?&leo_graphics_state.selector3_successes:
            selector==8?&leo_graphics_state.selector8_successes:
            &leo_graphics_state.selector18_successes;
        leo_graphics_inc(counter);
    }
    leo_graphics_state.prereq_last_client=client;
    leo_graphics_state.prereq_last_pid=pid;
    leo_graphics_state.prereq_last_selector=selector;
    leo_graphics_state.prereq_last_result=(uint32_t)result;
    leo_graphics_unlock();
}
static void leo_graphics_port_entry(uint32_t client,uint32_t pid,UInt32 type,bool valid)
{
    if(!leo_graphics_try())return;
    leo_graphics_inc(&leo_graphics_state.port_entries);
    leo_graphics_state.port_entry_client=client;
    leo_graphics_state.port_entry_pid=pid;
    leo_graphics_state.port_entry_type=type;
    leo_graphics_state.port_entry_valid=valid?1U:0U;
    leo_graphics_state.port_last_return=UINT32_MAX;
    leo_graphics_unlock();
}
static void leo_graphics_port_preflight(IOReturn result)
{
    if(!leo_graphics_try())return;
    leo_graphics_inc(&leo_graphics_state.port_preflight_rejects);
    leo_graphics_inc(&leo_graphics_state.port_returns);
    leo_graphics_state.port_last_return=(uint32_t)result;
    leo_graphics_unlock();
}
static void leo_graphics_port_gate_entry(void)
{
    if(!leo_graphics_try())return;
    leo_graphics_inc(&leo_graphics_state.port_gate_entries);
    leo_graphics_unlock();
}
static void leo_graphics_port_return(IOReturn result)
{
    if(!leo_graphics_try())return;
    leo_graphics_inc(&leo_graphics_state.port_returns);
    leo_graphics_state.port_last_return=(uint32_t)result;
    leo_graphics_unlock();
}
static void leo_graphics_note(const LeoGraphicsEvent &event,bool backend,bool published)
{
    if(!leo_graphics_try())return;
    LeoGraphicsState &s=leo_graphics_state;
    s.last_client=event.client;s.owner_pid=event.owner_pid;
    s.requested=event.requested;s.enabled=event.enabled;s.closed=event.closed;
    s.port_present=event.port_present;s.callback_present=event.callback_present;
    s.generation_lo=event.generation_lo;s.generation_hi=event.generation_hi;
    if(event.kind==LEO_GRAPHICS_EVENT_METHOD){
        s.last_selector=event.selector;s.last_result=event.result;s.last_reason=event.reason;
        if(event.selector==4){s.selector4_result=event.result;s.selector4_reason=event.reason;if(event.result)leo_graphics_inc(&s.selector4_rejects);}
        if(event.selector==5){s.selector5_result=event.result;s.selector5_reason=event.reason;if(event.result)leo_graphics_inc(&s.selector5_rejects);
            s.last_transaction_lo=event.transaction_lo;s.last_transaction_hi=event.transaction_hi;s.last_surface=event.surface;s.last_mismatch=event.mismatch;
            if(backend){leo_graphics_inc(&s.selector5_backend_calls);}
            if(backend&&!event.result){leo_graphics_inc(&s.selector5_completed);}
        }
        if(event.selector==6){s.selector6_result=event.result;s.selector6_reason=event.reason;if(event.result)leo_graphics_inc(&s.selector6_rejects);s.last_wait_lo=event.transaction_lo;s.last_wait_hi=event.transaction_hi;}
        if(event.selector==9){s.selector9_result=event.result;s.selector9_reason=event.reason;if(event.result)leo_graphics_inc(&s.selector9_rejects);}
    }else if(event.kind==LEO_GRAPHICS_EVENT_PORT){
        leo_graphics_inc(&s.port_calls);if(event.result)leo_graphics_inc(&s.port_rejects);
    }else if(event.kind==LEO_GRAPHICS_EVENT_SEND_FAILURE){
        s.last_send_status=event.result;
    }else if(event.kind==LEO_GRAPHICS_EVENT_STALE_SEND){leo_graphics_inc(&s.stale_completions);
    }else if(event.kind==LEO_GRAPHICS_EVENT_COPY_SEND_FAILURE){leo_graphics_inc(&s.copy_send_failures);}
    if(published){
        if(s.events_published<LEO_GRAPHICS_EVENT_CAPACITY){
            LeoGraphicsEvent copy=event;copy.sequence=s.events_published+1U;
            leo_graphics_events[s.events_published++]=copy;
        }else leo_graphics_drop();
    }
    leo_graphics_unlock();
}
static void leo_graphics_send_attempt(void)
{
    if(!leo_graphics_try())return;
    leo_graphics_inc(&leo_graphics_state.send_calls);leo_graphics_unlock();
}
static void leo_graphics_send_result(uint32_t result)
{
    if(!leo_graphics_try())return;
    leo_graphics_state.last_send_status=result;
    if(!result)leo_graphics_inc(&leo_graphics_state.send_success);
    else leo_graphics_inc(&leo_graphics_state.send_failures);
    leo_graphics_unlock();
}
extern "C" uint32_t ios7leo_graphics_snapshot(LeoGraphicsState *out)
{
    if(!out||!leo_graphics_try())return 0;
    *out=leo_graphics_state;out->version=LEO_GRAPHICS_STATE_VERSION;out->known=1;
    out->loss=leo_graphics_losses;out->unknown=leo_graphics_unknown;leo_graphics_unlock();return 1;
}
extern "C" uint32_t ios7leo_graphics_event_take(LeoGraphicsEvent *out,uint32_t *lost)
{
    if(!out||!lost||!leo_graphics_try())return 0;
    *lost=leo_graphics_losses;
    if(leo_graphics_state.events_taken==leo_graphics_state.events_published){leo_graphics_unlock();return 0;}
    *out=leo_graphics_events[leo_graphics_state.events_taken++];leo_graphics_unlock();return 1;
}

#if defined(BOARD_CONFIG_QSD8250_LEO) || defined(BOARD_CONFIG_EXYNOS3475_J1XLTE) || defined(BOARD_CONFIG_EXYNOS4210_I9100)
static IOLock *primaryLock;
static IOMemoryDescriptor *primaryPixels;
static IOBufferMemoryDescriptor *primaryControl;
static uint32_t primaryBytes;
static IOMemoryMap *primaryKernelPixels;
static uint64_t scanoutSequence;
static uint32_t displayBudget;
static uint32_t leoWidth=480,leoHeight=800,leoRow=1920;
static const uint32_t primarySurfaceID = 1;
static uint32_t activeScanoutSurfaceID = primarySurfaceID;
enum { IOS7LAB_MAX_OFFSCREEN = 64 };

struct IOS7LabOffscreenSurface {
    uint32_t id;
    uint32_t references;
    uint32_t width, height, rowBytes, allocationSize, pixelFormat, scanoutPhysical,chargedBytes;
    bool preparedUserBuffer;
    bool scanoutNonCacheable;
    uint64_t acquireFence;
    uint64_t releaseFence;
    IOMemoryDescriptor *pixels;
    IOMemoryDescriptor *control;
    IOMemoryMap *kernelPixels;
    IOMemoryMap *kernelControl;
};

static IOS7LabOffscreenSurface offscreenSurfaces[IOS7LAB_MAX_OFFSCREEN];
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
static ios7i9100_mali_fence_wait_fn gI9100MaliFenceWait = 0;
static ios7i9100_mali_quarantine_fn gI9100MaliQuarantined = 0;
static ios7i9100_display_release_fn gI9100DisplayReleaseFence = 0;
extern "C" void ios7i9100_display_register_fence_hooks(ios7i9100_mali_fence_wait_fn wait_fn,
                                                      ios7i9100_mali_quarantine_fn quarantined_fn,
                                                      ios7i9100_display_release_fn release_fn)
{
    gI9100MaliFenceWait = wait_fn;
    gI9100MaliQuarantined = quarantined_fn;
    gI9100DisplayReleaseFence = release_fn;
}
extern "C" int ios7i9100_display_set_surface_zc(uint32_t surface_id,uint32_t phys_addr,
                                               uint64_t acquire_fence,uint64_t release_fence,
                                               uint32_t is_non_cacheable)
{
    if (!primaryLock || !surface_id) return 0;
    int ok = 0;
    IOLockLock(primaryLock);
    if (surface_id == primarySurfaceID && primaryPixels) {
        ok = 1;
        IOLockUnlock(primaryLock);
        return ok;
    }
    bool clearing = (phys_addr == 0U && is_non_cacheable == 0U);
    for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; i++) {
        IOS7LabOffscreenSurface *v = &offscreenSurfaces[i];
        if (v->id == surface_id && (v->references || clearing)) {
            v->scanoutPhysical = phys_addr;
            v->acquireFence = acquire_fence;
            v->releaseFence = release_fence;
            v->scanoutNonCacheable = (is_non_cacheable != 0U);
            ok = 1;
            break;
        }
    }
    IOLockUnlock(primaryLock);
    return ok;
}
extern "C" int ios7i9100_display_lookup_surface_pages(uint32_t surface_id,
                                                      uint32_t mark_scanout_nc,
                                                      uint32_t *out_page_pas,
                                                      uint32_t max_pages,
                                                      uint32_t *out_page_count,
                                                      uint32_t *out_width,
                                                      uint32_t *out_height,
                                                      uint32_t *out_stride,
                                                      uint32_t *out_alloc_bytes,
                                                      uint32_t *out_phys_base,
                                                      void **out_retained_desc)
{
    if (!primaryLock || !surface_id || !out_page_pas || !max_pages || !out_page_count)
        return 0;
    int ok = 0;
    IOLockLock(primaryLock);
    IOS7LabOffscreenSurface *matchedOff = 0;
    IOMemoryDescriptor *targetPixels = 0;
    IOMemoryMap *targetKernelPixels = 0;
    uint32_t targetW = 0, targetH = 0, targetRow = 0, targetAlloc = 0;
    if (surface_id == primarySurfaceID && primaryPixels && primaryBytes) {
        targetPixels = primaryPixels;
        targetKernelPixels = primaryKernelPixels;
        targetW = leoWidth;
        targetH = leoHeight;
        targetRow = leoRow;
        targetAlloc = primaryBytes;
    } else if (surface_id == 0xFFFFFFFFU) {
        /* Wave 78B: Direct active-scanout sentinel fallback — resolve to live
         * non-userBuffer fullscreen activeScanoutSurfaceID if present, else 100%
         * fall back to primarySurfaceID (physical scanout framebuffer 0x43e00000). */
        if (activeScanoutSurfaceID && activeScanoutSurfaceID != primarySurfaceID) {
            for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; i++) {
                IOS7LabOffscreenSurface *v = &offscreenSurfaces[i];
                if (v->id == activeScanoutSurfaceID && !v->preparedUserBuffer &&
                    v->pixels && v->allocationSize &&
                    v->width == leoWidth && v->height == leoHeight) {
                    matchedOff = v;
                    targetPixels = v->pixels;
                    targetKernelPixels = v->kernelPixels;
                    targetW = v->width;
                    targetH = v->height;
                    targetRow = v->rowBytes;
                    targetAlloc = v->allocationSize;
                    break;
                }
            }
        }
        if (!targetPixels && primaryPixels && primaryBytes) {
            targetPixels = primaryPixels;
            targetKernelPixels = primaryKernelPixels;
            targetW = leoWidth;
            targetH = leoHeight;
            targetRow = leoRow;
            targetAlloc = primaryBytes;
        }
    } else {
        for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; i++) {
            IOS7LabOffscreenSurface *v = &offscreenSurfaces[i];
            if (v->id == surface_id && (v->references || surface_id == activeScanoutSurfaceID) &&
                v->pixels && v->allocationSize) {
                matchedOff = v;
                targetPixels = v->pixels;
                targetKernelPixels = v->kernelPixels;
                targetW = v->width;
                targetH = v->height;
                targetRow = v->rowBytes;
                targetAlloc = v->allocationSize;
                break;
            }
        }
    }
    /* Wave 74B: Never flip a userBuffer (non-page-aligned user heap) IOSurface
     * to Normal NC or allow it to be imported as a scanout/render target.
     * Wave 77B: Return -1 (distinct from 0 = missing) so Mali recognizes the policy guard. */
    if (matchedOff && matchedOff->preparedUserBuffer && mark_scanout_nc) {
        IOLockUnlock(primaryLock);
        return -1;
    }
    if (targetPixels && targetAlloc) {
        uint32_t p = 0;
        uint32_t firstPa = 0;
        bool pagesOk = false;
        /* Primary path: walk already-mapped kernelPixels via kvtophys().
         * Handles arbitrary non-4KiB-multiple allocationSize (e.g. 33768B/39928B),
         * non-page-aligned userBuffer client images, and unwired IOBufferMemoryDescriptor
         * (primaryPixels / fullscreen 720x1200) without risking IOGMD not-wired panics. */
        if (targetKernelPixels && targetKernelPixels->getAddress()) {
            vm_offset_t kvaStart = (vm_offset_t)targetKernelPixels->getAddress();
            vm_offset_t vaPageStart = kvaStart & ~(vm_offset_t)4095U;
            vm_offset_t vaPageEnd = (kvaStart + (vm_offset_t)targetAlloc + 4095U) & ~(vm_offset_t)4095U;
            uint32_t neededPages = (vaPageEnd > vaPageStart) ? (uint32_t)((vaPageEnd - vaPageStart) >> 12) : 0U;
            if (neededPages > 0U && neededPages <= max_pages) {
                pagesOk = true;
                for (p = 0; p < neededPages; p++) {
                    addr64_t pa = kvtophys(vaPageStart + (vm_offset_t)p * 4096U);
                    if (!pa || pa > 0xFFFFFFFFULL) {
                        pagesOk = false;
                        break;
                    }
                    uint32_t pagePa = (uint32_t)(pa & ~4095ULL);
                    if (p == 0U) firstPa = pagePa | (uint32_t)(kvaStart & 4095U);
                    if (mark_scanout_nc) {
                        pmap_set_cache_attributes((ppnum_t)(pagePa >> 12),
                            VM_MEM_COHERENT | VM_MEM_NOT_CACHEABLE | VM_MEM_GUARDED);
                    }
                    out_page_pas[p] = pagePa;
                }
            }
        }
        /* Fallback path: byte-stepped getPhysicalSegment() allowing sub-page tail
         * segments (segLen >= 1) and non-page-aligned userBuffer starts. */
        if (!pagesOk) {
            p = 0;
            firstPa = 0;
            pagesOk = true;
            IOByteCount byteOff = 0;
            while (byteOff < (IOByteCount)targetAlloc) {
                IOByteCount segLen = 0;
                addr64_t pa = targetPixels->getPhysicalSegment(byteOff, &segLen);
                if (!pa || pa > 0xFFFFFFFFULL || segLen == 0U) {
                    pagesOk = false;
                    break;
                }
                uint32_t remAlloc = targetAlloc - (uint32_t)byteOff;
                uint32_t remSeg = (segLen > (IOByteCount)remAlloc) ? remAlloc : (uint32_t)segLen;
                uint32_t curPa = (uint32_t)pa;
                while (remSeg > 0U) {
                    uint32_t pagePa = curPa & ~4095U;
                    uint32_t inPageOff = curPa & 4095U;
                    uint32_t chunk = 4096U - inPageOff;
                    if (chunk > remSeg) chunk = remSeg;
                    if (p == 0U || out_page_pas[p - 1U] != pagePa) {
                        if (p >= max_pages) {
                            pagesOk = false;
                            break;
                        }
                        if (p == 0U) firstPa = curPa;
                        if (mark_scanout_nc) {
                            pmap_set_cache_attributes((ppnum_t)(pagePa >> 12),
                                VM_MEM_COHERENT | VM_MEM_NOT_CACHEABLE | VM_MEM_GUARDED);
                        }
                        out_page_pas[p++] = pagePa;
                    }
                    curPa += chunk;
                    remSeg -= chunk;
                }
                if (!pagesOk) break;
                byteOff += segLen;
            }
        }
        if (pagesOk && p > 0U) {
            bool preparedOk = true;
            if (out_retained_desc) {
                if (targetPixels->prepare(kIODirectionInOut) != kIOReturnSuccess)
                    preparedOk = false;
            }
            if (preparedOk) {
                if (mark_scanout_nc && matchedOff) {
                    matchedOff->scanoutNonCacheable = true;
                    if (!matchedOff->scanoutPhysical)
                        matchedOff->scanoutPhysical = firstPa;
                }
                *out_page_count = p;
                if (out_width) *out_width = targetW;
                if (out_height) *out_height = targetH;
                if (out_stride) *out_stride = targetRow;
                if (out_alloc_bytes) *out_alloc_bytes = targetAlloc;
                if (out_phys_base) *out_phys_base = firstPa;
                if (out_retained_desc) { targetPixels->retain(); *out_retained_desc = targetPixels; }
                ok = 1;
            }
        }
    }
    IOLockUnlock(primaryLock);
    return ok;
}
extern "C" uint32_t ios7i9100_display_active_scanout_surface_id(uint32_t *out_width,
                                                                uint32_t *out_height,
                                                                uint32_t *out_stride)
{
    if (!primaryLock)
        return 0U;
    uint32_t sid = 0U, w = 0U, h = 0U, s = 0U;
    IOLockLock(primaryLock);
    if (activeScanoutSurfaceID && activeScanoutSurfaceID != primarySurfaceID) {
        for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; i++) {
            IOS7LabOffscreenSurface *v = &offscreenSurfaces[i];
            if (v->id == activeScanoutSurfaceID && !v->preparedUserBuffer &&
                v->pixels && v->allocationSize &&
                v->width == leoWidth && v->height == leoHeight) {
                sid = v->id; w = v->width; h = v->height; s = v->rowBytes;
                break;
            }
        }
    }
    if (!sid && primaryPixels && primaryBytes) {
        sid = primarySurfaceID; w = leoWidth; h = leoHeight; s = leoRow;
    }
    IOLockUnlock(primaryLock);
    if (out_width) *out_width = w;
    if (out_height) *out_height = h;
    if (out_stride) *out_stride = s;
    return sid;
}
#endif
static uint32_t nextOffscreenSurfaceID = 1;
static uint32_t offscreenHeapBytes;
/* Ordinary worker only; observes the actual default CPU surface, never an
 * arbitrary client/offscreen address. The TRYLOCK retains backing identity. */
extern "C" void ios7leo_primary_observe(LeoDisplayObservation *out)
{
 if(!out || out->version!=1 || !primaryLock)return;
 if(!IOLockTryLock(primaryLock)){out->known|=LEO_OBS_PRIMARY_LOCK_BUSY;return;}
 if(primaryKernelPixels && primaryPixels && primaryControl && primaryBytes==leoRow*leoHeight &&
    primaryKernelPixels->getAddress() && primaryKernelPixels->getLength()>=primaryBytes &&
    primaryControl->getBytesNoCopy()){
  volatile const uint32_t *pixels=(volatile const uint32_t *)primaryKernelPixels->getAddress();
  volatile const uint32_t *control=(volatile const uint32_t *)primaryControl->getBytesNoCopy();
  out->primary_bytes=primaryBytes;out->primary_seed_before=control[2];out->active_surface=activeScanoutSurfaceID;
  uint32_t hash=2166136261U,rgb=0,alpha=0;
  for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++){
   unsigned index=((y*(leoHeight-1U))/31U)*leoWidth+(x*(leoWidth-1U))/31U;
   uint32_t value=pixels[index];hash=(hash^value)*16777619U;
   if(value&0x00ffffffU)++rgb;if(value&0xff000000U)++alpha;
  }
  out->primary_seed_after=control[2];out->primary_sample_hash=hash;
  out->primary_nonzero_rgb=rgb;out->primary_nonzero_alpha=alpha;out->primary_samples=1024;
  out->known|=LEO_OBS_PRIMARY_SAMPLES;
 }
 IOLockUnlock(primaryLock);
}
static uint32_t offscreenPixelBytes = 1536000U;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
extern "C" volatile uint32_t i9100_display_surface_diag[16];
volatile uint32_t i9100_display_surface_diag[16] = {0};
/* [0]=create_ok, [1]=fail_xml, [2]=fail_budget, [3]=fail_memroom,
 * [4]=fail_alloc, [5]=fail_map, [6]=release_ok, [7]=offscreen_heap_bytes,
 * [8]=display_budget, [9]=swap_present_ok, [10]=swap_noop_ok, [11]=swap_err,
 * [12]=last_free_pages, [13]=last_avail_pages, [14]=fail_post_memroom, [15]=last_create_id */
static uint64_t ios7leo_available_pages(void)
{
 return (uint64_t)vm_page_free_count +
        (uint64_t)vm_page_inactive_count +
        (uint64_t)vm_page_speculative_count;
}
static uint64_t ios7leo_memory_guard_pages(uint64_t managed)
{
 return (managed >> 4) + (uint64_t)vm_page_free_reserved + vm_page_free_target;
}
#endif
static bool ios7leo_memory_room(uint32_t additional)
{
 uint64_t managed=sane_size>>12;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
 uint64_t freePages=ios7leo_available_pages();
 uint64_t guard=ios7leo_memory_guard_pages(managed);
 i9100_display_surface_diag[12]=vm_page_free_count;
 i9100_display_surface_diag[13]=(freePages>UINT32_MAX)?UINT32_MAX:(uint32_t)freePages;
#else
 uint64_t freePages=vm_page_free_count;
 uint64_t guard=(managed>>2)+(uint64_t)vm_page_free_reserved+vm_page_free_target;
#endif
 uint64_t pages=((uint64_t)primaryBytes+4096U+offscreenHeapBytes+additional+65536U+4095U)>>12;
 return managed && pages<=(managed>>3) && freePages>=guard &&
  ((uint64_t)additional+4095U)/4096U<=(freePages-guard)/2U;
}

#if !defined(BOARD_CONFIG_EXYNOS4210_I9100)
static const char ios7lab_fullscreen_surface_request[] =
    "<dict><key>IOSurfaceWidth</key><integer size=\"32\">0x1e0</integer>"
    "<key>IOSurfaceMemoryRegion</key><string>PurpleGfxMem</string>"
    "<key>IOSurfaceIsGlobal</key><true/>"
    "<key>IOSurfaceBytesPerRow</key><integer size=\"32\">0x780</integer>"
    "<key>IOSurfacePixelFormat</key><integer size=\"32\">0x42475241</integer>"
    "<key>IOSurfaceBytesPerElement</key><integer size=\"32\">0x4</integer>"
    "<key>IOSurfaceCacheMode</key><integer size=\"32\">0x400</integer>"
    "<key>IOSurfaceAllocSize</key><integer size=\"32\">0x177000</integer>"
    "<key>IOSurfaceHeight</key><integer size=\"32\">0x320</integer></dict>";
#endif

#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
static bool ios7lab_surface_number(OSDictionary *dict, const char *key, uint32_t *value)
{
    OSNumber *number = OSDynamicCast(OSNumber, dict->getObject(key));
    if (!number || number->unsigned64BitValue() > UINT32_MAX) return false;
    *value = (uint32_t)number->unsigned64BitValue();
    return true;
}

/* The native iOS6 client serializes the same linear-surface properties with
 * different dimensions and dictionary order. Validate their meaning rather
 * than comparing one captured fullscreen serialization. Unsupported planes,
 * memory regions and cache policies still have no backing implementation. */
static bool ios7lab_surface_xml_geometry(const void *bytes, unsigned length,
                                         IOS7LabSimpleSurfaceRequest *geometry)
{
    if (!bytes || !geometry || !length || length > 2048) return false;
    const char *xml = (const char *)bytes;
    if (xml[length-1]) return false;
    for (unsigned i = 0; i + 1 < length; ++i)
        if (!xml[i]) return false;
    OSObject *root = OSUnserializeXML(xml);
    OSDictionary *dict = OSDynamicCast(OSDictionary, root);
    bool valid = false;
    unsigned count = dict ? dict->getCount() : 0;
    bool hasTileMode = dict && (dict->getObject("IOSurfaceBufferTileMode") != 0);
    if (dict && (count == 9 || (count == 10 && hasTileMode))) {
        IOS7LabSimpleSurfaceRequest input = {0,0,0,0,0,0,0,0};
        uint32_t cache = 0;
        OSString *region = OSDynamicCast(OSString, dict->getObject("IOSurfaceMemoryRegion"));
        OSBoolean *global = OSDynamicCast(OSBoolean, dict->getObject("IOSurfaceIsGlobal"));
        valid = region && region->isEqualTo("PurpleGfxMem") && global && global->isTrue() &&
            ios7lab_surface_number(dict, "IOSurfaceWidth", &input.width) &&
            ios7lab_surface_number(dict, "IOSurfaceHeight", &input.height) &&
            ios7lab_surface_number(dict, "IOSurfaceBytesPerRow", &input.bytesPerRow) &&
            ios7lab_surface_number(dict, "IOSurfacePixelFormat", &input.pixelFormat) &&
            ios7lab_surface_number(dict, "IOSurfaceBytesPerElement", &input.bytesPerElement) &&
            ios7lab_surface_number(dict, "IOSurfaceAllocSize", &input.allocationSize) &&
            ios7lab_surface_number(dict, "IOSurfaceCacheMode", &cache) && cache == 0x400 &&
            ios7lab_surface_geometry(&input, geometry);
    }
    if (root) root->release();
    return valid;
}
#endif

enum {
    IOS7LabSwapMetaTransaction = 3, IOS7LabSwapMetaSurfaceZero = 4,
    IOS7LabSwapMetaMask = 5, IOS7LabSwapMetaLayout = 6,
    IOS7LabSwapMetaPrimaryReady = 7, IOS7LabSwapMetaBackend = 8,
    IOS7LabSwapMetaCompleted = 9
};

static bool ios7lab_fullframe_scanout_layout(const uint32_t *words, uint32_t surfaceID,
    uint32_t *metadataReason, uint32_t *metadataMismatch)
{
    /* Match the original single full-frame layout. The caller separately
     * resolves the ID to owned backing; transforms/crops remain unsupported. */
    if (!surfaceID) { *metadataReason = IOS7LabSwapMetaSurfaceZero; return false; }
    /* Original SwapEnd uses the initialization mask once, then the observed
     * steady-state mask on unchanged full-frame primary geometry. */
    if (!((words[67] == 0x80000007U && words[68] == 0x80000007U) ||
          (words[67] == 1U && words[68] == 1U))) {
        *metadataReason = IOS7LabSwapMetaMask;
        return false;
    }
    uint32_t expected[0x138 / 4];
    bzero(expected, sizeof(expected));
    memcpy(expected, words, 6 * sizeof(uint32_t)); /* Three original UInt64 timestamp pairs, not a synthetic physical-vblank event. */
    expected[6] = words[6];                       /* Separately validated transaction. */
    expected[7] = surfaceID;
    expected[13] = expected[29] = expected[53] = leoWidth;
    expected[14] = expected[30] = expected[54] = leoHeight;
    expected[43] = 1;
    expected[67] = words[67];
    expected[68] = words[68];
    expected[69] = 0xff000000U;
    bool originalResult = memcmp(expected, words, sizeof(expected)) == 0;
    if (!originalResult) {
        *metadataReason = IOS7LabSwapMetaLayout;
        /* Index only, no new payload dump; compare the SAME existing operands. */
        for (unsigned i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i)
            if (expected[i] != words[i]) { *metadataMismatch = i; break; }
    }
    return originalResult;
}

static bool ios7lab_primary_ready(void)
{
    if (!primaryLock) return false;
    IOLockLock(primaryLock);
    if (primaryPixels && primaryControl) {
        IOLockUnlock(primaryLock);
        return true;
    }
    if (!ios7leo_display_ready() || !ios7leo_memory_room(offscreenPixelBytes+8192U)) {
        IOLockUnlock(primaryLock);return false;
    }
    IOBufferMemoryDescriptor *pixels = IOBufferMemoryDescriptor::withOptions(
        kIODirectionInOut | kIOMemoryKernelUserShared, offscreenPixelBytes,4096);
    IOBufferMemoryDescriptor *control = IOBufferMemoryDescriptor::withOptions(
        kIODirectionInOut | kIOMemoryKernelUserShared,4096,4096);
    IOMemoryMap *kernel = pixels ? pixels->map(kIOMapCopybackCache) : 0;
    if (!pixels || !control || !kernel || !kernel->getAddress() || !control->getBytesNoCopy() ||
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        ios7leo_available_pages() < ios7leo_memory_guard_pages(sane_size>>12)
#else
        (uint64_t)vm_page_free_count < (sane_size>>14)+(uint64_t)vm_page_free_reserved+vm_page_free_target
#endif
       ) {
        if(kernel)kernel->release();if(pixels)pixels->release();if(control)control->release();
        IOLockUnlock(primaryLock);return false;
    }
    bzero((void *)kernel->getAddress(),offscreenPixelBytes);
    primaryKernelPixels=kernel;

    bzero(control->getBytesNoCopy(), 4096);
    ((uint32_t *)control->getBytesNoCopy())[2] = 1; /* Initial content generation. */
    primaryPixels = pixels;
    primaryControl = control;
    primaryBytes = offscreenPixelBytes;
    IOLog("Leo primary BGRA CPU surface id=1 %ux%u row=%u bytes=%u; physical outputRGB565 separate\n",leoWidth,leoHeight,leoRow,primaryBytes);
    IOLockUnlock(primaryLock);
    return true;
}

static IOReturn ios7lab_present_owned_scanout(uint32_t id)
{
    IOReturn result=kIOReturnNotFound;
    IOS7LabOffscreenSurface retired;bzero(&retired,sizeof(retired));
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    uint32_t previousReleasedID = 0;
    uint64_t previousReleaseFence = 0;
    bool zcPresented = false;
    if (ios7i9100_display_zc_enabled()) {
        uint32_t zcPhys = 0, zcLen = 0, zcRow = 0, zcFmt = 0;
        uint64_t zcAcquire = 0;
        bool zcEligible = false;
        IOLockLock(primaryLock);
        for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; i++) {
            IOS7LabOffscreenSurface *v = &offscreenSurfaces[i];
            if (v->id == id && (v->references || id == activeScanoutSurfaceID) &&
                v->kernelPixels && v->width == leoWidth && v->height == leoHeight &&
                v->scanoutPhysical && v->scanoutNonCacheable) {
                zcPhys = v->scanoutPhysical; zcLen = v->allocationSize;
                zcRow = v->rowBytes; zcFmt = v->pixelFormat; zcAcquire = v->acquireFence;
                zcEligible = true; break;
            }
        }
        IOLockUnlock(primaryLock);
        if (zcEligible) {
            /* Wait on Mali acquire fence OUTSIDE primaryLock to prevent lock inversion. */
            bool fenceOk = true;
            if (gI9100MaliQuarantined && gI9100MaliQuarantined()) fenceOk = false;
            if (fenceOk && zcAcquire && gI9100MaliFenceWait && gI9100MaliFenceWait(zcAcquire, 50U) != 0)
                fenceOk = false;
            if (!fenceOk) {
                ios7i9100_display_zc_note_fallback();
            } else {
                uint64_t hwBegan = ios7i9100_display_timebase();
                int hwScaled = 0;
                uint32_t hwFbPhys = 0U;
                void *hwFbKva = 0;
                if (leoWidth == 720U && leoHeight == 1200U && zcFmt == 0x42475241U &&
                    !ios7i9100_display_refresh_blocked()) {
                    hwScaled = ios7i9100_mali_scale_present_to_fimd(zcPhys, leoWidth, leoHeight, zcRow,
                                                                    &hwFbPhys, &hwFbKva);
                }
                IOLockLock(primaryLock);
                bool stillValid = false;
                for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; i++) {
                    IOS7LabOffscreenSurface *v = &offscreenSurfaces[i];
                    if (v->id == id && (v->references || id == activeScanoutSurfaceID) &&
                        v->scanoutPhysical == zcPhys && v->scanoutNonCacheable) {
                        stillValid = true; break;
                    }
                }
                unsigned long long zcCompleted = 0;
                bool presentedOk = false;
                if (stillValid) {
                    if (hwScaled) {
                        presentedOk = (ios7i9100_display_commit_hw_scaled(hwBegan, hwFbPhys,
                                                                          &zcCompleted) != 0);
                    } else {
                        presentedOk = (ios7i9100_display_present_phys(zcPhys, zcLen, zcRow, zcFmt, &zcCompleted) != 0);
                    }
                }
                if (presentedOk) {
                    if (hwScaled) {
                        uint64_t hwEnd = ios7i9100_display_timebase();
                        uint32_t cUs = (hwEnd >= hwBegan) ? (uint32_t)((hwEnd - hwBegan) / 24ULL) : 0U;
                        ios7i9100_gpu_flight_record(id, hwFbPhys, (const uint8_t *)hwFbKva, cUs, 1U);
                    }
                    uint32_t previous = activeScanoutSurfaceID;
                    activeScanoutSurfaceID = id; scanoutSequence = (uint64_t)zcCompleted;
                    if (previous != id) {
                        previousReleasedID = previous;
                        for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; i++) {
                            IOS7LabOffscreenSurface *v = &offscreenSurfaces[i];
                            if (v->id == previous) {
                                previousReleaseFence = v->releaseFence;
                                if (!v->references) {
                                    retired = *v;
                                    if (offscreenHeapBytes >= v->chargedBytes)
                                        offscreenHeapBytes -= v->chargedBytes;
                                    else
                                        offscreenHeapBytes = 0;
                                    i9100_display_surface_diag[6]++;
                                    i9100_display_surface_diag[7] = offscreenHeapBytes;
                                    bzero(v, sizeof(*v));
                                }
                                break;
                            }
                        }
                    }
                    result = kIOReturnSuccess;
                    zcPresented = true;
                } else {
                    ios7i9100_display_zc_note_fallback();
                }
                IOLockUnlock(primaryLock);
            }
        }
    }
    if (!zcPresented) {
#endif
    IOLockLock(primaryLock);
    const uint8_t *bytes=0;uint32_t length=0,row=0,format=0;
    if(id==primarySurfaceID && primaryKernelPixels){bytes=(const uint8_t *)primaryKernelPixels->getAddress();length=primaryBytes;row=leoRow;format=0x42475241U;}
    else for(unsigned i=0;i<IOS7LAB_MAX_OFFSCREEN;i++){
        IOS7LabOffscreenSurface *v=&offscreenSurfaces[i];
        if(v->id==id && (v->references||id==activeScanoutSurfaceID) && v->kernelPixels && v->width==leoWidth && v->height==leoHeight){
            bytes=(const uint8_t *)v->kernelPixels->getAddress();length=v->allocationSize;row=v->rowBytes;format=v->pixelFormat;break;
        }
    }
    uint64_t completed=0;
    if(bytes)result=ios7leo_display_present(bytes,length,row,format,&completed)?kIOReturnSuccess:kIOReturnIOError;
    if(result==kIOReturnSuccess){
        uint32_t previous=activeScanoutSurfaceID;activeScanoutSurfaceID=id;scanoutSequence=completed;
        if(previous!=id)for(unsigned i=0;i<IOS7LAB_MAX_OFFSCREEN;i++){
            IOS7LabOffscreenSurface *v=&offscreenSurfaces[i];
            if(v->id==previous){
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
                if(v->scanoutPhysical){
                    previousReleasedID = previous;
                    previousReleaseFence = v->releaseFence;
                }
#endif
                if(!v->references){
                    retired=*v;
                    if(offscreenHeapBytes>=v->chargedBytes)
                        offscreenHeapBytes-=v->chargedBytes;
                    else
                        offscreenHeapBytes=0;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
                    i9100_display_surface_diag[6]++;
                    i9100_display_surface_diag[7]=offscreenHeapBytes;
#endif
                    bzero(v,sizeof(*v));
                }
                break;
            }
        }
    }
    IOLockUnlock(primaryLock);
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    }
    if (previousReleasedID && gI9100DisplayReleaseFence) {
        gI9100DisplayReleaseFence(previousReleasedID, previousReleaseFence);
    }
#endif
    if(retired.kernelPixels)retired.kernelPixels->release();
    if(retired.kernelControl)retired.kernelControl->release();
    if(retired.pixels){if(retired.preparedUserBuffer)retired.pixels->complete(kIODirectionInOut);retired.pixels->release();}
    if(retired.control)retired.control->release();
    return result;
}
static IOReturn ios7lab_wait_owned_scanout(uint32_t id,unsigned maximumPolls=100)
{
    (void)maximumPolls;IOLockLock(primaryLock);
    /* Pixel copy is complete and retained frame lives in real scanout. A later
     * presentation need not retain the old source buffer to satisfy its fence. */
    IOReturn result=id && scanoutSequence && ios7leo_display_completed(scanoutSequence)?kIOReturnSuccess:kIOReturnNotReady;
    IOLockUnlock(primaryLock);return result;
}

class IOS7LabSurfaceClient : public IOUserClient {
    OSDeclareDefaultStructors(IOS7LabSurfaceClient);
    task_t ownerTask;
    IOLock *mappingLock;
    IOMemoryMap *pixelsMap;
    IOMemoryMap *controlMap;
    struct ClientOffscreenMap {
        uint32_t id;
        IOMemoryMap *pixels;
        IOMemoryMap *control;
    } offscreenMaps[IOS7LAB_MAX_OFFSCREEN];
    IOReturn describe(IOExternalMethodArguments *args);
    IOReturn describeOffscreen(uint32_t id, IOExternalMethodArguments *args, bool acquireReference);
    IOReturn createOffscreen(IOExternalMethodArguments *args);
    IOReturn createSimple(IOExternalMethodArguments *args);
    IOReturn createSurface(const IOS7LabSimpleSurfaceRequest *geometry, IOExternalMethodArguments *args);
    void releaseOffscreen(unsigned index);
    void releaseMaps(void);
public:
    virtual IOService *getService(void) { return getProvider(); }
    virtual bool initWithTask(task_t task, void *security, UInt32 type, OSDictionary *properties);
    virtual void free(void);
    virtual IOReturn clientClose(void);
    virtual IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
        IOExternalMethodDispatch *dispatch = 0, OSObject *target = 0, void *reference = 0);
};

class IOSurfaceRoot : public IOService {
    OSDeclareDefaultStructors(IOSurfaceRoot);
public:
    virtual IOReturn newUserClient(task_t task, void *security, UInt32 type,
        OSDictionary *properties, IOUserClient **handler);
};

/* Original iOS7 user client discovery still uses this earlier class name. */
class IOCoreSurfaceRoot : public IOSurfaceRoot {
    OSDeclareDefaultStructors(IOCoreSurfaceRoot);
};

OSDefineMetaClassAndStructors(IOS7LabSurfaceClient, IOUserClient);
OSDefineMetaClassAndStructors(IOSurfaceRoot, IOService);
OSDefineMetaClassAndStructors(IOCoreSurfaceRoot, IOSurfaceRoot);

bool IOS7LabSurfaceClient::initWithTask(task_t task, void *security, UInt32 type, OSDictionary *properties)
{
    ownerTask = 0;
    mappingLock = 0;
    pixelsMap = controlMap = 0;
    bzero(offscreenMaps, sizeof(offscreenMaps));
    if (!task || !IOUserClient::initWithTask(task, security, type, properties)) return false;
    mappingLock = IOLockAlloc();
    if (!mappingLock) return false;
    task_reference(task);
    ownerTask = task;
    return true;
}

void IOS7LabSurfaceClient::releaseMaps(void)
{
    if (pixelsMap) { pixelsMap->release(); pixelsMap = 0; }
    if (controlMap) { controlMap->release(); controlMap = 0; }
}

void IOS7LabSurfaceClient::releaseOffscreen(unsigned index)
{
    if (index >= IOS7LAB_MAX_OFFSCREEN || !offscreenMaps[index].id) return;
    uint32_t id = offscreenMaps[index].id;
    if (offscreenMaps[index].pixels) offscreenMaps[index].pixels->release();
    if (offscreenMaps[index].control) offscreenMaps[index].control->release();
    bzero(&offscreenMaps[index], sizeof(offscreenMaps[index]));

    IOMemoryDescriptor *pixels = 0;
    IOMemoryDescriptor *control = 0;
    IOMemoryMap *kernelPixels = 0;
    IOMemoryMap *kernelControl = 0;
    bool preparedUserBuffer = false;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    uint32_t releasedZcID = 0;
    uint64_t releasedZcFence = 0;
#endif
    IOLockLock(primaryLock);
    for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; ++i) {
        IOS7LabOffscreenSurface *surface = &offscreenSurfaces[i];
        if (surface->id != id) continue;
        if (surface->references) --surface->references;
        if (!surface->references && id != activeScanoutSurfaceID) {
            pixels = surface->pixels;
            control = surface->control;
            kernelPixels = surface->kernelPixels;
            kernelControl = surface->kernelControl;
            preparedUserBuffer = surface->preparedUserBuffer;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
            if (surface->scanoutPhysical) {
                releasedZcID = id;
                releasedZcFence = surface->releaseFence;
            }
            /* Wave 84B: createSurface() always adds charge to offscreenHeapBytes
             * (physical is 0 at creation; scanoutPhysical is populated later by
             * Mali ZC bind). Skipping subtraction when scanoutPhysical != 0 leaked
             * 3.3 MiB per destroyed 720x1200 swapchain surface, exhausting the
             * displayBudget on sleep teardown so post-wake createSurface() failed
             * with kIOReturnNoMemory and stalled QuartzCore rendering! */
            if (offscreenHeapBytes >= surface->chargedBytes)
                offscreenHeapBytes -= surface->chargedBytes;
            else
                offscreenHeapBytes = 0;
            i9100_display_surface_diag[6]++;
            i9100_display_surface_diag[7] = offscreenHeapBytes;
#else
            if (!surface->scanoutPhysical) offscreenHeapBytes -= surface->chargedBytes;
#endif
            bzero(surface, sizeof(*surface));
        }
        break;
    }
    IOLockUnlock(primaryLock);
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    if (releasedZcID && gI9100DisplayReleaseFence)
        gI9100DisplayReleaseFence(releasedZcID, releasedZcFence);
#endif
    if (kernelPixels) kernelPixels->release();
    if (kernelControl) kernelControl->release();
    if (pixels) {
        if (preparedUserBuffer) pixels->complete(kIODirectionInOut);
        pixels->release();
    }
    if (control) control->release();
}

IOReturn IOS7LabSurfaceClient::describeOffscreen(uint32_t id,
    IOExternalMethodArguments *args, bool acquireReference)
{
    if (!id || !args->structureOutput || args->structureOutputSize < 0x548 ||
        args->scalarOutputCount) return kIOReturnBadArgument;

    int mapIndex = -1;
    for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; ++i) {
        if (offscreenMaps[i].id == id) { mapIndex = (int)i; acquireReference = false; break; }
        if (mapIndex < 0 && !offscreenMaps[i].id) mapIndex = (int)i;
    }
    if (mapIndex < 0) return kIOReturnNoMemory;

    IOMemoryDescriptor *pixels = 0;
    IOMemoryDescriptor *control = 0;
    IOMemoryMap *kernelControl = 0;
    IOS7LabSimpleSurfaceRequest geometry;
    bzero(&geometry, sizeof(geometry));
    IOLockLock(primaryLock);
    for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; ++i) {
        if (offscreenSurfaces[i].id != id) continue;
        pixels = offscreenSurfaces[i].pixels;
        control = offscreenSurfaces[i].control;
        kernelControl = offscreenSurfaces[i].kernelControl;
        geometry.width = offscreenSurfaces[i].width;
        geometry.height = offscreenSurfaces[i].height;
        geometry.bytesPerRow = offscreenSurfaces[i].rowBytes;
        geometry.allocationSize = offscreenSurfaces[i].allocationSize;
        geometry.pixelFormat = offscreenSurfaces[i].pixelFormat;
        if (acquireReference) ++offscreenSurfaces[i].references;
        break;
    }
    IOLockUnlock(primaryLock);
    if (!pixels || !control || !kernelControl || !kernelControl->getAddress())
        return kIOReturnNotFound;

    ClientOffscreenMap *mapping = &offscreenMaps[mapIndex];
    if (!mapping->id) mapping->id = id;
    if (!mapping->pixels)
        mapping->pixels = pixels->createMappingInTask(ownerTask, 0, kIOMapAnywhere | kIOMapCopybackCache);
    if (!mapping->control)
        mapping->control = control->createMappingInTask(ownerTask, 0, kIOMapAnywhere | kIOMapCopybackCache);
    if (!mapping->pixels || !mapping->control || !mapping->pixels->getAddress() ||
        !mapping->control->getAddress() ||
        (uint64_t)mapping->pixels->getAddress() + geometry.allocationSize > 0x40000000ULL ||
        (uint64_t)mapping->control->getAddress() + 4096 > 0x40000000ULL) {
        releaseOffscreen((unsigned)mapIndex);
        return kIOReturnNoMemory;
    }

    uint32_t info[0x548 / 4];
    bzero(info, sizeof(info));
    info[0] = (uint32_t)mapping->pixels->getAddress();
    info[2] = (uint32_t)mapping->control->getAddress();
    info[4] = id;
    info[5] = geometry.allocationSize;
    info[6] = geometry.width;
    info[7] = geometry.height;
    info[8] = geometry.bytesPerRow;
    info[10] = geometry.pixelFormat;
    info[14] = 0x01010004U; /* uint16 bytes=4, uint8 elementWidth=1, uint8 elementHeight=1 */
    info[15] = 1;
    info[16] = ((uint32_t *)kernelControl->getAddress())[2];
    memcpy(args->structureOutput, info, sizeof(info));
    args->structureOutputSize = sizeof(info);
    static unsigned int mapLogs;
    if (mapLogs++ < 32)
        IOLog("IOS7LAB offscreen surface id=%u mapped-pixels=%08x mapped-control=%08x bytes=%u\n",
              id, info[0], info[2], info[5]);
    return kIOReturnSuccess;
}

IOReturn IOS7LabSurfaceClient::createOffscreen(IOExternalMethodArguments *args)
{
    if (args->scalarInputCount || !args->structureInput ||
        !args->structureOutput || args->structureOutputSize < 0x548 ||
        args->scalarOutputCount) return kIOReturnUnsupported;

#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    IOS7LabSimpleSurfaceRequest geometry;
    if (!ios7lab_surface_xml_geometry(args->structureInput, args->structureInputSize, &geometry)) {
        i9100_display_surface_diag[1]++;
        return kIOReturnUnsupported;
    }
#else
    if (args->structureInputSize != sizeof(ios7lab_fullscreen_surface_request) ||
        memcmp(args->structureInput, ios7lab_fullscreen_surface_request,
               sizeof(ios7lab_fullscreen_surface_request)) != 0) return kIOReturnUnsupported;
    IOS7LabSimpleSurfaceRequest geometry = {0, 0, 480, 800, 0x42475241U, 4, 1920, offscreenPixelBytes};
#endif
    return createSurface(&geometry, args);
}

IOReturn IOS7LabSurfaceClient::createSimple(IOExternalMethodArguments *args)
{
    if (args->scalarInputCount || !args->structureInput ||
        args->structureInputSize != sizeof(IOS7LabSimpleSurfaceRequest) ||
        !args->structureOutput || args->structureOutputSize < 0x548 ||
        args->scalarOutputCount) return kIOReturnBadArgument;
    IOS7LabSimpleSurfaceRequest input, geometry;
    memcpy(&input, args->structureInput, sizeof(input));
    static unsigned logs;
    if (logs++ < 8)
        IOLog("IOS7LAB simple surface request address=%08x:%08x width=%u height=%u format=%x element=%u row=%u alloc=%u\n",
              input.memoryAddressHigh, input.memoryAddressLow, input.width, input.height, input.pixelFormat,
              input.bytesPerElement, input.bytesPerRow, input.allocationSize);
    if (!ios7lab_surface_geometry(&input, &geometry)) return kIOReturnUnsupported;
    return createSurface(&geometry, args);
}

IOReturn IOS7LabSurfaceClient::createSurface(const IOS7LabSimpleSurfaceRequest *geometry,
                                           IOExternalMethodArguments *args)
{
    uint32_t id = 0;
    bool userBuffer = geometry->memoryAddressLow != 0;
    IOLockLock(primaryLock);
    uint32_t physical = 0;
    uint64_t covered=(uint64_t)(userBuffer?(geometry->memoryAddressLow&4095U):0U)+geometry->allocationSize;
    uint32_t charge=(uint32_t)((covered+4095U)&~4095ULL)+4096U;
    uint64_t total=(uint64_t)primaryBytes+4096U+offscreenHeapBytes+charge+65536U;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    if (total > displayBudget) {
        i9100_display_surface_diag[2]++;
        IOLockUnlock(primaryLock);return kIOReturnNoMemory;
    }
    if (!ios7leo_memory_room(charge)) {
        i9100_display_surface_diag[3]++;
        IOLockUnlock(primaryLock);return kIOReturnNoMemory;
    }
#else
    if (total > displayBudget || !ios7leo_memory_room(charge)) {
        IOLockUnlock(primaryLock);return kIOReturnNoMemory;
    }
#endif
    for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; ++i) {
        if (offscreenSurfaces[i].id) continue;
        IOMemoryDescriptor *pixels = userBuffer ? IOMemoryDescriptor::withAddressRange(
            (mach_vm_address_t)geometry->memoryAddressLow, geometry->allocationSize,
            kIODirectionInOut, ownerTask) :
            IOBufferMemoryDescriptor::withOptions(kIODirectionInOut | kIOMemoryKernelUserShared,
                                                 geometry->allocationSize, 4096);
        IOMemoryDescriptor *control = IOBufferMemoryDescriptor::withOptions(kIODirectionInOut | kIOMemoryKernelUserShared, 4096, 4096);
        bool preparedUserBuffer = userBuffer && pixels && pixels->prepare(kIODirectionInOut) == kIOReturnSuccess;
        if (userBuffer && !preparedUserBuffer) {
            if (pixels) pixels->release();
            if (control) control->release();
            break;
        }
        IOMemoryMap *kernelPixels = pixels ? pixels->map(kIOMapCopybackCache) : 0;
        IOMemoryMap *kernelControl = control ? control->map(kIOMapCopybackCache) : 0;
        bool allocBad = (!pixels || !control || !kernelPixels || !kernelControl ||
            !kernelPixels->getAddress() || !kernelControl->getAddress());
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        bool roomBad = (!allocBad &&
            ios7leo_available_pages() < ios7leo_memory_guard_pages(sane_size>>12));
        if (allocBad) i9100_display_surface_diag[4]++;
        if (roomBad) {
            i9100_display_surface_diag[12] = vm_page_free_count;
            uint64_t ap = ios7leo_available_pages();
            i9100_display_surface_diag[13] = (ap > UINT32_MAX) ? UINT32_MAX : (uint32_t)ap;
            i9100_display_surface_diag[14]++;
        }
#else
        bool roomBad = (!allocBad &&
            (uint64_t)vm_page_free_count < (sane_size>>14)+(uint64_t)vm_page_free_reserved+vm_page_free_target);
#endif
        if (allocBad || roomBad) {
            if (kernelPixels) kernelPixels->release();
            if (kernelControl) kernelControl->release();
            if (pixels) {
                if (preparedUserBuffer) pixels->complete(kIODirectionInOut);
                pixels->release();
            }
            if (control) control->release();
            break;
        }
        if (!userBuffer) bzero((void *)kernelPixels->getAddress(), geometry->allocationSize);
        bzero((void *)kernelControl->getAddress(), 4096);
        ((uint32_t *)kernelControl->getAddress())[2] = 1;
        do { ++nextOffscreenSurfaceID; } while (nextOffscreenSurfaceID <= primarySurfaceID);
        id = nextOffscreenSurfaceID;
        offscreenSurfaces[i].id = id;
        offscreenSurfaces[i].references = 1;
        offscreenSurfaces[i].width = geometry->width;
        offscreenSurfaces[i].height = geometry->height;
        offscreenSurfaces[i].rowBytes = geometry->bytesPerRow;
        offscreenSurfaces[i].allocationSize = geometry->allocationSize;
        offscreenSurfaces[i].chargedBytes = charge;
        offscreenSurfaces[i].pixelFormat = geometry->pixelFormat;
        offscreenSurfaces[i].scanoutPhysical = physical;
        offscreenSurfaces[i].preparedUserBuffer = preparedUserBuffer;
        offscreenSurfaces[i].scanoutNonCacheable = false;
        offscreenSurfaces[i].acquireFence = 0;
        offscreenSurfaces[i].releaseFence = 0;
        offscreenSurfaces[i].pixels = pixels;
        offscreenSurfaces[i].control = control;
        offscreenSurfaces[i].kernelPixels = kernelPixels;
        offscreenSurfaces[i].kernelControl = kernelControl;
        offscreenHeapBytes += charge;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        i9100_display_surface_diag[0]++;
        i9100_display_surface_diag[7] = offscreenHeapBytes;
        i9100_display_surface_diag[15] = id;
#endif
        if (userBuffer)
            IOLog("IOS7LAB surface wraps client image id=%u width=%u height=%u row=%u bytes=%u\n",
                  id, geometry->width, geometry->height, geometry->bytesPerRow, geometry->allocationSize);
        break;
    }
    IOLockUnlock(primaryLock);
    if (!id) {
        return kIOReturnNoResources;
    }
    IOReturn result = describeOffscreen(id, args, false);
    if (result != kIOReturnSuccess) {
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        i9100_display_surface_diag[5]++;
#endif
        bool releasedFromMap = false;
        for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; ++i)
            if (offscreenMaps[i].id == id) { releaseOffscreen(i); releasedFromMap = true; break; }
        if (!releasedFromMap) {
            /* Wave 86B: Reclaim newly allocated surface if describeOffscreen()
             * failed before binding offscreenMaps[], preventing orphan leaks. */
            IOS7LabOffscreenSurface orphan;
            bzero(&orphan, sizeof(orphan));
            IOLockLock(primaryLock);
            for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; ++i) {
                IOS7LabOffscreenSurface *s = &offscreenSurfaces[i];
                if (s->id != id) continue;
                if (s->references) --s->references;
                if (!s->references && id != activeScanoutSurfaceID) {
                    orphan = *s;
                    if (offscreenHeapBytes >= s->chargedBytes)
                        offscreenHeapBytes -= s->chargedBytes;
                    else
                        offscreenHeapBytes = 0;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
                    i9100_display_surface_diag[6]++;
                    i9100_display_surface_diag[7] = offscreenHeapBytes;
#endif
                    bzero(s, sizeof(*s));
                }
                break;
            }
            IOLockUnlock(primaryLock);
            if (orphan.kernelPixels) orphan.kernelPixels->release();
            if (orphan.kernelControl) orphan.kernelControl->release();
            if (orphan.pixels) { if (orphan.preparedUserBuffer) orphan.pixels->complete(kIODirectionInOut); orphan.pixels->release(); }
            if (orphan.control) orphan.control->release();
        }
    }
    return result;
}

void IOS7LabSurfaceClient::free(void)
{
    releaseMaps();
    for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; ++i)
        releaseOffscreen(i);
    if (mappingLock) { IOLockFree(mappingLock); mappingLock = 0; }
    if (ownerTask) { task_deallocate(ownerTask); ownerTask = 0; }
    IOUserClient::free();
}

IOReturn IOS7LabSurfaceClient::clientClose(void)
{
    if (mappingLock) {
        IOLockLock(mappingLock);
        releaseMaps();
        for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; ++i)
            releaseOffscreen(i);
        IOLockUnlock(mappingLock);
    }
    terminate();
    return kIOReturnSuccess;
}

IOReturn IOS7LabSurfaceClient::describe(IOExternalMethodArguments *args)
{
    if (!args->structureOutput || args->structureOutputSize < 0x548 || args->scalarOutputCount)
        return kIOReturnBadArgument;
    if (!ios7lab_primary_ready()) return kIOReturnNoMemory;
    if (!pixelsMap) pixelsMap = primaryPixels->createMappingInTask(ownerTask, 0, kIOMapAnywhere | kIOMapCopybackCache);
    if (!controlMap) controlMap = primaryControl->createMappingInTask(ownerTask, 0, kIOMapAnywhere | kIOMapCopybackCache);
    if (!pixelsMap || !controlMap || !pixelsMap->getAddress() || !controlMap->getAddress() ||
        (uint64_t)pixelsMap->getAddress() + primaryBytes > 0x40000000ULL ||
        (uint64_t)controlMap->getAddress() + 4096 > 0x40000000ULL) {
        releaseMaps();
        IOLog("IOS7LAB primary surface could not map into client task\n");
        return kIOReturnNoMemory;
    }
    /* Original client object has an 8-byte local prefix before this wire data.
     * Slots are verified by original GetBaseAddress/ID/AllocSize/geometry/seed
     * getters. One linear BGRA plane uses planeCount0, no optional planes.
     */
    uint32_t info[0x548 / 4];
    bzero(info, sizeof(info));
    info[0] = (uint32_t)pixelsMap->getAddress();
    /* Unobserved companion/high pointer words stay zero for ARM32 maps. */
    info[2] = (uint32_t)controlMap->getAddress();
    info[4] = primarySurfaceID;
    info[5] = primaryBytes;
    info[6] = leoWidth;
    info[7] = leoHeight;
    info[8] = leoRow;
    info[10] = 0x42475241U; /* BGRA */
    info[14] = 0x01010004U; /* uint16 bytes=4, uint8 elementWidth=1, uint8 elementHeight=1 */
    info[15] = 1;           /* Preserve existing adjacent descriptor word; not elementHeight. */
    info[16] = ((uint32_t *)primaryControl->getBytesNoCopy())[2];
    memcpy(args->structureOutput, info, sizeof(info));
    args->structureOutputSize = sizeof(info);
    static unsigned int map_logs;
    if (map_logs++ < 32)
        IOLog("IOS7LAB surface lookup id=1 mapped-pixels=%08x mapped-control=%08x bytes=%u\n", info[0], info[2], primaryBytes);
    return kIOReturnSuccess;
}

IOReturn IOS7LabSurfaceClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
    IOExternalMethodDispatch *, OSObject *, void *)
{
    static unsigned int logs;
    if (!args) return kIOReturnBadArgument;
    if (logs++ < 96)
        IOLog("IOS7LAB surface method=%u scalar-in=%u struct-in=%u scalar-out=%u struct-out=%u\n",
              selector, args->scalarInputCount, args->structureInputSize, args->scalarOutputCount, args->structureOutputSize);
    if (args->structureInputDescriptor || args->structureOutputDescriptor) return kIOReturnUnsupported;
    IOReturn result = kIOReturnUnsupported;
    IOLockLock(mappingLock);
    if (selector == 0) {
        result = createOffscreen(args);
    } else if (selector == 8) {
        result = createSimple(args);
    } else if (selector == 16 && !args->scalarInputCount && !args->structureInputSize &&
               !args->scalarOutputCount && args->structureOutput &&
               args->structureOutputSize >= sizeof(IOS7LabSurfaceCapabilities)) {
        IOS7LabSurfaceCapabilities capabilities = ios7lab_surface_capabilities();
        memcpy(args->structureOutput, &capabilities, sizeof(capabilities));
        args->structureOutputSize = sizeof(capabilities);
        result = kIOReturnSuccess;
        static unsigned int capabilityLogs;
        if (capabilityLogs++ < 4)
            IOLog("IOS7LAB native surface capabilities row-align=%u offset-align=%u max-row=%u max-width=%u max-height=%u\n",
                capabilities.rowAlignmentMask + 1, capabilities.offsetAlignmentMask + 1,
                capabilities.maximumRowBytes, capabilities.maximumWidth, capabilities.maximumHeight);
    } else if (selector == 25 && args->scalarInputCount == 1 && args->scalarInput &&
               !args->structureInputSize && args->scalarOutputCount == 1 &&
               args->scalarOutput && !args->structureOutputSize) {
        /* Native IOSurfaceClientIsTiled; every mapped CPU surface is linear. */
        uint64_t id = args->scalarInput[0];
        bool owned = id == primarySurfaceID && pixelsMap;
        for (unsigned i = 0; !owned && i < IOS7LAB_MAX_OFFSCREEN; ++i)
            owned = offscreenMaps[i].id == id && offscreenMaps[i].pixels;
        result = owned ? kIOReturnSuccess : kIOReturnNotFound;
        if (owned) args->scalarOutput[0] = 0;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    } else if (selector == 24 && args->scalarInputCount == 2 && args->scalarInput &&
               !args->structureInputSize && !args->scalarOutputCount &&
               !args->structureOutputSize) {
        /* Wave 88B: Native IOSurfaceClientSetTiled(id, tiled) for owned offscreen
         * swapchain surfaces ONLY.
         * - Primary surface (id == primarySurfaceID) is intentionally rejected with
         *   kIOReturnUnsupported so QuartzCore never pulls primaryPixels (not in
         *   offscreenSurfaces[], lacking ZC acquireFence/releaseFence/scanoutPhysical
         *   tracking) into its double-buffered swapchain (Wave 88A blackscreen fix).
         * - Owned offscreen surfaces accept tiled={0,1} as a linear no-op so
         *   QC_get_surface (0x32da93dc) / QC_pool_alloc (0x32da63d8) reuse pooled
         *   720x1200 swapchain surfaces across sleep/wake (0-leak steady state).
         * - Selector 23 (IOSurfaceClientSetPurgeable) stays kIOReturnUnsupported so
         *   CA::Render (0x32cf3668) immediately releases expired cached surfaces
         *   instead of pinning up to 256 MiB in a fake-volatile cache. */
        uint64_t id = args->scalarInput[0];
        uint64_t tiled = args->scalarInput[1];
        if (tiled > 1ULL) {
            result = kIOReturnBadArgument;
        } else if (id == primarySurfaceID) {
            result = kIOReturnUnsupported;
        } else {
            bool owned = false;
            for (unsigned i = 0; !owned && i < IOS7LAB_MAX_OFFSCREEN; ++i)
                owned = offscreenMaps[i].id == id && offscreenMaps[i].pixels;
            result = owned ? kIOReturnSuccess : kIOReturnNotFound;
        }
#endif
    } else if ((selector == 6 || selector == 1) && args->scalarInputCount == 1 &&
               args->scalarInput && !args->structureInputSize) {
        uint32_t id = (uint32_t)args->scalarInput[0];
        if (selector == 6) {
            result = id == primarySurfaceID ? describe(args) : describeOffscreen(id, args, true);
        } else if (!args->scalarOutputCount && !args->structureOutputSize) {
            if (id == primarySurfaceID) { releaseMaps(); result = kIOReturnSuccess; }
            else {
                result = kIOReturnNotFound;
                for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; ++i) {
                    if (offscreenMaps[i].id != id) continue;
                    releaseOffscreen(i);
                    result = kIOReturnSuccess;
                    break;
                }
            }
        }
    } else if ((selector == 2 || selector == 3) && !args->scalarInputCount &&
               args->structureInput && args->structureInputSize == 12 && !args->scalarOutputCount) {
        uint32_t request[3];
        memcpy(request, args->structureInput, sizeof(request));
        if (request[1] & ~3U) result = kIOReturnUnsupported;
        else if (selector == 2) {
            __sync_synchronize(); /* CPU-only backing has no outstanding GPU work. */
            result = request[0] == primarySurfaceID ? describe(args) :
                describeOffscreen(request[0], args, false);
        } else if (args->structureOutput && args->structureOutputSize >= 4) {
            __sync_synchronize();
            IOLockLock(primaryLock);
            void *controlBytes = 0;
            if (request[0] == primarySurfaceID && primaryControl)
                controlBytes = primaryControl->getBytesNoCopy();
            else for (unsigned i = 0; i < IOS7LAB_MAX_OFFSCREEN; ++i)
                if (offscreenSurfaces[i].id == request[0] && offscreenSurfaces[i].kernelControl) {
                    controlBytes = (void *)offscreenSurfaces[i].kernelControl->getAddress();
                    break;
                }
            if (controlBytes) {
                uint32_t *state = (uint32_t *)controlBytes;
                if (!(request[1] & 1U)) ++state[2];
                memcpy(args->structureOutput, &state[2], 4);
                args->structureOutputSize = 4;
                result = kIOReturnSuccess;
            } else result = kIOReturnNotFound;
            IOLockUnlock(primaryLock);
        }
    }
    IOLockUnlock(mappingLock);
    /* Report actual unsupported native calls even after routine traffic has
     * exhausted its log budget. These are ordinary driver errors, bounded. */
    static unsigned int failures[32];
    if (result != kIOReturnSuccess && selector < 32 && failures[selector]++ < 4)
        IOLog("IOS7LAB surface failure selector=%u result=%x scalar-in=%u struct-in=%u scalar-out=%u struct-out=%u\n",
            selector, result, args->scalarInputCount, args->structureInputSize,
            args->scalarOutputCount, args->structureOutputSize);
    return result;
}

IOReturn IOSurfaceRoot::newUserClient(task_t task, void *security, UInt32 type,
    OSDictionary *properties, IOUserClient **handler)
{
    IOLog("IOS7LAB surface open type=%u\n", (unsigned int)type);
    if (type != 0 || !handler) return kIOReturnBadArgument;
    *handler = 0;
    IOS7LabSurfaceClient *client = new IOS7LabSurfaceClient;
    if (!client) return kIOReturnNoMemory;
    if (!client->initWithTask(task, security, type, properties)) { client->release(); return kIOReturnNoMemory; }
    if (!client->attach(this)) { client->release(); return kIOReturnError; }
    if (!client->start(this)) { client->detach(this); client->release(); return kIOReturnError; }
    *handler = client;
    return kIOReturnSuccess;
}

class IOS7LabFramebufferClient : public IOUserClient {
    OSDeclareDefaultStructors(IOS7LabFramebufferClient);
    IOLock *transactionLock;
    uint32_t nextTransaction;
    uint32_t activeTransaction;
    /* Private diagnostic state only: no exported/wire/vtable ABI change. */
    struct SwapMetadataState {
        uint64_t sampleInterval, lastSample, lastCompleted;
        uint32_t preCount, postCount;
        bool physicalSeen;
    } swapMetadata;
    struct WaitMetadataState {
        uint64_t lastSample;
        uint32_t preCount, postCount;
    } waitMetadata;
    void noteWaitMetadata(uint32_t reason, uint32_t known,
        uint64_t transaction, uint64_t options, uint64_t timeout,
        uint32_t observedTransaction, uint32_t observedSurface, bool observedComplete,
        uint64_t begin, uint64_t backendBegin, uint64_t end, IOReturn result);
    void noteSwapMetadata(uint32_t reason, uint32_t known, uint32_t mismatch, const uint32_t *words,
        const IOExternalMethodArguments *args, uint64_t begin, uint64_t backendBegin,
        uint64_t end, IOReturn result);
    struct ScanoutCompletion {
        uint32_t transaction, surface;
        bool completed;
    } completions[32];
    IOWorkLoop *vsyncWorkLoop;
    IOTimerEventSource *vsyncTimer;
    mach_port_t vsyncPort;
    io_user_reference_t vsyncCallback;
    io_user_reference_t vsyncRefcon;
    bool vsyncEnabled;
    bool vsyncRequested,vsyncClosed,vsyncPaused,vsyncFaulted;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    IOS7LabFramebufferClient *displayPowerNext;
    bool displayPowerJoined;
    IOReturn displayPowerMembershipGated(bool joined);
    IOReturn setDisplayPowerGated(uint32_t state);
    void observeVsyncPowerGated(uint32_t state,int hardwareResult,uint32_t timerErrors);
#endif
    uint64_t vsyncCount;
    uint64_t vsyncGeneration;
    uint64_t vsyncNextDeadline;
    uint32_t graphicsClient,graphicsOwnerPID;
    unsigned powerDiagEnabled;
    void recordDisplayPower(uint32_t state,int hardwareResult);
    LeoGraphicsEvent graphicsEvent(uint32_t kind,uint32_t selector,IOReturn result,
        const LeoGraphicsCall &note);
    void noteGraphics(uint32_t kind,uint32_t selector,IOReturn result,
        const LeoGraphicsCall &note,bool published=true);
    IOReturn applyVsyncTimer(bool enabled,uint64_t generation);
    static IOReturn vsyncWorkAction(OSObject *,void *,void *,void *,void *);
    IOReturn registerNotificationPortGated(mach_port_t,UInt32,io_user_reference_t);
    IOReturn setVsyncCallbackGated(io_user_reference_t,io_user_reference_t);
    void emitVsyncGated(IOTimerEventSource *);
    void stopVsyncGated(void);
    IOReturn performExternalMethod(uint32_t selector,IOExternalMethodArguments *args,
        LeoGraphicsCall *note);
    static void vsyncTimerFired(OSObject *owner, IOTimerEventSource *sender);
    void emitVsync(IOTimerEventSource *sender);
    void stopVsync(void);
public:
    virtual IOService *getService(void) { return getProvider(); }
    virtual bool initWithTask(task_t task, void *security, UInt32 type, OSDictionary *properties);
    virtual void free(void);
    virtual IOReturn clientClose(void);
    virtual IOReturn registerNotificationPort(mach_port_t port, UInt32 type,
        io_user_reference_t refCon);
    virtual IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options,
        IOMemoryDescriptor **memory);
    virtual IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
        IOExternalMethodDispatch *dispatch = 0, OSObject *target = 0, void *reference = 0);
    virtual IOReturn setProperties(OSObject *properties);
};

class IOMobileFramebuffer : public IOService {
    OSDeclareDefaultStructors(IOMobileFramebuffer);
public:
    virtual IOReturn newUserClient(task_t task, void *security, UInt32 type,
        OSDictionary *properties, IOUserClient **handler);
    virtual IOReturn setProperties(OSObject *properties);
};

/* Original CreateDisplayList uses IOServiceMatching("AppleCLCD") first. */
class AppleCLCD : public IOMobileFramebuffer {
    OSDeclareDefaultStructors(AppleCLCD);
};

OSDefineMetaClassAndStructors(IOS7LabFramebufferClient, IOUserClient);
OSDefineMetaClassAndStructors(IOMobileFramebuffer, IOService);
OSDefineMetaClassAndStructors(AppleCLCD, IOMobileFramebuffer);

#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
/* One physical panel has one power domain. All its client configuration,
 * timer callbacks, membership and power changes share this recursive gate.
 * The loop is retained for the platform lifetime. Membership is intrusive
 * and weak: free removes it under the gate before destroying any fields,
 * so the list does not keep closed clients alive or form a retain cycle. */
static IOWorkLoop *i9100_display_vsync_workloop;
static IOS7LabFramebufferClient *i9100_display_power_clients;
static bool i9100_display_vsync_paused;
extern "C" {
volatile uint32_t i9100_display_vsync_power_diag[16]={1};
}
#endif

bool IOS7LabFramebufferClient::initWithTask(task_t task, void *security,
    UInt32 type, OSDictionary *properties)
{
    transactionLock = 0;
    nextTransaction = activeTransaction = 0;
    bzero(&swapMetadata, sizeof(swapMetadata));
    bzero(&waitMetadata, sizeof(waitMetadata));
    AbsoluteTime metadataInterval;
    clock_interval_to_absolutetime_interval(5, NSEC_PER_SEC, &metadataInterval);
    swapMetadata.sampleInterval = __OSAbsoluteTime(metadataInterval);
    bzero(completions, sizeof(completions));
    vsyncWorkLoop = 0;
    vsyncTimer = 0;
    vsyncPort = MACH_PORT_NULL;
    vsyncCallback = vsyncRefcon = 0;
    vsyncEnabled = false;
    vsyncRequested=vsyncClosed=vsyncPaused=vsyncFaulted=false;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    displayPowerNext=0;displayPowerJoined=false;
#endif
    vsyncCount = 0;
    vsyncGeneration=1;graphicsClient=graphicsOwnerPID=0;
    vsyncNextDeadline=0;
    powerDiagEnabled=0;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    (void)PE_parse_boot_argn("i9100chargediag",&powerDiagEnabled,sizeof(powerDiagEnabled));
#endif
    if (!IOUserClient::initWithTask(task, security, type, properties))
        return false;
    transactionLock = IOLockAlloc();
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    vsyncWorkLoop=i9100_display_vsync_workloop;
    if(vsyncWorkLoop)vsyncWorkLoop->retain();
#else
    vsyncWorkLoop = IOWorkLoop::workLoop();
#endif
    vsyncTimer = IOTimerEventSource::timerEventSource(this,
        &IOS7LabFramebufferClient::vsyncTimerFired);
    if (!transactionLock || !vsyncWorkLoop || !vsyncTimer ||
        vsyncWorkLoop->addEventSource(vsyncTimer) != kIOReturnSuccess)
        return false;
    graphicsClient=(uint32_t)OSIncrementAtomic((volatile SInt32 *)&leo_graphics_client_ids)+1U;
    void *process=task?get_bsdtask_info(task):0;
    int pid=process?proc_pid((struct proc *)process):0;
    graphicsOwnerPID=pid>0?(uint32_t)pid:0;
    leo_graphics_open(graphicsClient,graphicsOwnerPID);
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    LeoVsyncAction joined={LEO_VSYNC_JOIN,MACH_PORT_NULL,0,0,0,0};
    if(vsyncWorkLoop->runAction(&IOS7LabFramebufferClient::vsyncWorkAction,this,&joined)!=kIOReturnSuccess)
        return false;
#endif
    return true;
}

/* Observe this caller without changing its subscription or the native result. */
void IOS7LabFramebufferClient::recordDisplayPower(uint32_t state,int hardwareResult)
{
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    if(powerDiagEnabled!=1 || !transactionLock)return;
    uint64_t now=mach_absolute_time();
    uint32_t words[I9100_POWER_BUDGET_STRIDE-1U]={0};
    words[0]=(uint32_t)now;words[1]=(uint32_t)(now>>32);
    words[2]=state;words[3]=(uint32_t)hardwareResult;
    if(!IOLockTryLock(transactionLock)){leo_graphics_drop();return;}
    words[4]=graphicsClient;words[5]=graphicsOwnerPID;
    words[6]=vsyncRequested;words[7]=vsyncEnabled;words[8]=vsyncClosed;
    words[9]=IPC_PORT_VALID(vsyncPort);words[10]=vsyncCallback!=0;
    words[11]=(uint32_t)vsyncGeneration;words[12]=(uint32_t)(vsyncGeneration>>32);
    words[13]=(uint32_t)vsyncCount;words[14]=(uint32_t)(vsyncCount>>32);
    words[15]=powerDiagEnabled;
    words[16]=vsyncPaused;
    IOLockUnlock(transactionLock);
    /* Never hold transactionLock while entering a second diagnostic guard.
     * A skipped diagnostic cannot change hardware or the method result. */
    if(!leo_graphics_try())return;
    words[17]=leo_graphics_losses;words[18]=leo_graphics_unknown;
    i9100_power_budget_publish(i9100_display_client_power_diag,words);
    leo_graphics_unlock();
#else
    (void)state;(void)hardwareResult;
#endif
}

/* Caller holds transactionLock. Flat values only; no port or user dereference. */
LeoGraphicsEvent IOS7LabFramebufferClient::graphicsEvent(uint32_t kind,
    uint32_t selector,IOReturn result,const LeoGraphicsCall &note)
{
    LeoGraphicsEvent event;bzero(&event,sizeof(event));
    event.kind=kind;event.client=graphicsClient;event.owner_pid=graphicsOwnerPID;
    event.selector=selector;event.result=(uint32_t)result;event.reason=note.reason;
    event.transaction_lo=(uint32_t)note.transaction;event.transaction_hi=(uint32_t)(note.transaction>>32);
    event.surface=note.surface;event.mismatch=note.mismatch;
    event.generation_lo=(uint32_t)vsyncGeneration;event.generation_hi=(uint32_t)(vsyncGeneration>>32);
    event.requested=vsyncRequested;event.enabled=vsyncEnabled;event.closed=vsyncClosed;
    event.port_present=IPC_PORT_VALID(vsyncPort);event.callback_present=vsyncCallback!=0;
    event.send_count_lo=(uint32_t)vsyncCount;event.send_count_hi=(uint32_t)(vsyncCount>>32);
    return event;
}
void IOS7LabFramebufferClient::noteGraphics(uint32_t kind,uint32_t selector,
    IOReturn result,const LeoGraphicsCall &note,bool published)
{
    IOLockLock(transactionLock);LeoGraphicsEvent event=graphicsEvent(kind,selector,result,note);
    IOLockUnlock(transactionLock);leo_graphics_note(event,note.backend,published);
}
/* Workloop gate serializes config writers with timer callbacks. Timer APIs
 * never execute while transactionLock is held (the callback needs that lock). */
IOReturn IOS7LabFramebufferClient::applyVsyncTimer(bool enabled,uint64_t generation)
{
    IOReturn result=kIOReturnSuccess;
    if(enabled){
        /* Wave 35A-1: align VSYNC to absolute periodic deadline to eliminate single-shot drift. */
        uint64_t now=mach_absolute_time();
        AbsoluteTime intervalTime;
        clock_interval_to_absolutetime_interval(16667,NSEC_PER_USEC,&intervalTime);
        uint64_t period=__OSAbsoluteTime(intervalTime);
        if(!period)period=1;
        if(vsyncNextDeadline==0 || vsyncNextDeadline+period<=now){
            vsyncNextDeadline=now+period;
        }else{
            vsyncNextDeadline+=period;
            if(vsyncNextDeadline<=now){
                uint64_t missed=(now-vsyncNextDeadline)/period+1ULL;
                vsyncNextDeadline+=missed*period;
            }
        }
        AbsoluteTime deadline={0};
        bcopy(&vsyncNextDeadline,&deadline,sizeof(deadline));
        result=vsyncTimer->wakeAtTime(deadline);
    }else{
        vsyncNextDeadline=0;
        vsyncTimer->cancelTimeout();
    }
    IOLockLock(transactionLock);
    bool current=vsyncGeneration==generation;
    if(current && result!=kIOReturnSuccess){vsyncEnabled=false;vsyncFaulted=true;}
    LeoGraphicsCall note={0,0,LEO_GRAPHICS_REASON_TIMER,UINT32_MAX,false};
    LeoGraphicsEvent event=graphicsEvent(LEO_GRAPHICS_EVENT_TIMER_FAILURE,9,result,note);
    IOLockUnlock(transactionLock);
    if(current){
        if(leo_graphics_try()){leo_graphics_state.last_timer_status=(uint32_t)result;leo_graphics_unlock();}
        leo_graphics_note(event,false,result!=kIOReturnSuccess);
    }
    return result;
}

IOReturn IOS7LabFramebufferClient::vsyncWorkAction(OSObject *target,void *arg0,
    void *,void *,void *)
{
    if(!target || !arg0)return kIOReturnBadArgument;
    IOS7LabFramebufferClient *client=static_cast<IOS7LabFramebufferClient *>(target);
    LeoVsyncAction *action=static_cast<LeoVsyncAction *>(arg0);
    switch(action->operation){
        case LEO_VSYNC_PORT:return client->registerNotificationPortGated(action->port,action->type,action->refcon);
        case LEO_VSYNC_CALLBACK:return client->setVsyncCallbackGated(action->callback,action->refcon);
        case LEO_VSYNC_EMIT:client->emitVsyncGated(action->sender);return kIOReturnSuccess;
        case LEO_VSYNC_CLOSE:client->stopVsyncGated();return kIOReturnSuccess;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        case LEO_VSYNC_POWER:return client->setDisplayPowerGated(action->type);
        case LEO_VSYNC_JOIN:return client->displayPowerMembershipGated(true);
        case LEO_VSYNC_LEAVE:return client->displayPowerMembershipGated(false);
#endif
        default:return kIOReturnBadArgument;
    }
}

#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
IOReturn IOS7LabFramebufferClient::displayPowerMembershipGated(bool joined)
{
    if(joined){
        if(displayPowerJoined)return kIOReturnSuccess;
        vsyncPaused=i9100_display_vsync_paused;
        displayPowerNext=i9100_display_power_clients;
        i9100_display_power_clients=this;displayPowerJoined=true;
        return kIOReturnSuccess;
    }
    if(!displayPowerJoined)return kIOReturnSuccess;
    IOS7LabFramebufferClient **link=&i9100_display_power_clients;
    while(*link && *link!=this)link=&(*link)->displayPowerNext;
    if(*link!=this)return kIOReturnNotReady;
    *link=displayPowerNext;displayPowerNext=0;displayPowerJoined=false;
    return kIOReturnSuccess;
}

void IOS7LabFramebufferClient::observeVsyncPowerGated(uint32_t state,
    int hardwareResult,uint32_t timerErrors)
{
    uint32_t values[14]={0};
    values[0]=i9100_display_vsync_power_diag[2]+1U;values[1]=state;
    values[2]=(uint32_t)hardwareResult;values[3]=i9100_display_vsync_paused;
    for(IOS7LabFramebufferClient *client=i9100_display_power_clients;client;client=client->displayPowerNext){
        ++values[4];values[5]+=client->vsyncPaused;values[6]+=client->vsyncEnabled;
        values[7]+=client->vsyncRequested;values[8]+=client->vsyncClosed;
        values[11]+=client->vsyncFaulted;
    }
    values[9]=timerErrors;values[10]=graphicsOwnerPID;
    ++i9100_display_vsync_power_diag[1];__sync_synchronize();
    for(unsigned n=0;n<14;n++)i9100_display_vsync_power_diag[n+2]=values[n];
    __sync_synchronize();++i9100_display_vsync_power_diag[1];__sync_synchronize();
}

IOReturn IOS7LabFramebufferClient::setDisplayPowerGated(uint32_t state)
{
    if(state>2 || !displayPowerJoined)return kIOReturnBadArgument;
    IOLockLock(transactionLock);bool closed=vsyncClosed;IOLockUnlock(transactionLock);
    if(closed)return kIOReturnNotOpen;
    int hardwareResult=ios7leo_display_power(state);uint32_t errors=0;
    bool hardwareBlocked=ios7i9100_display_refresh_blocked()!=0;
    if(!hardwareResult || hardwareBlocked){
        i9100_display_vsync_paused=hardwareResult?true:state==0;
        for(IOS7LabFramebufferClient *client=i9100_display_power_clients;client;client=client->displayPowerNext){
            IOLockLock(client->transactionLock);
            client->vsyncPaused=i9100_display_vsync_paused;
            if(!++client->vsyncGeneration)++client->vsyncGeneration;
            uint64_t generation=client->vsyncGeneration;
            client->vsyncEnabled=!client->vsyncPaused && !client->vsyncFaulted && !client->vsyncClosed && client->vsyncRequested &&
                IPC_PORT_VALID(client->vsyncPort) && client->vsyncCallback;
            bool enabled=client->vsyncEnabled;
            IOLockUnlock(client->transactionLock);
            if(client->applyVsyncTimer(enabled,generation)!=kIOReturnSuccess)++errors;
        }
    }
    /* A refused transition that touched nothing retains the previous
     * pacing. A partial transition with a black/faulted panel cancels all
     * timers but still returns the hardware error. Subscriptions survive;
     * only a real successful wake can rearm them. */
    observeVsyncPowerGated(state,hardwareResult,errors);
    recordDisplayPower(state,hardwareResult);
    if(state==0 && !hardwareResult && hardwareBlocked)ios7i9100_mali_on_display_blank();
    return hardwareResult?hardwareResult==2?kIOReturnBusy:kIOReturnNotReady:
        errors?kIOReturnNotReady:kIOReturnSuccess;
}
#endif

void IOS7LabFramebufferClient::stopVsync(void)
{
    if(!transactionLock)return;
    if(!vsyncWorkLoop){stopVsyncGated();return;} /* unpublished partial init */
    LeoVsyncAction action={LEO_VSYNC_CLOSE,MACH_PORT_NULL,0,0,0,0};
    (void)vsyncWorkLoop->runAction(&IOS7LabFramebufferClient::vsyncWorkAction,this,&action);
}

void IOS7LabFramebufferClient::stopVsyncGated(void)
{
    if (!transactionLock) return;
    IOLockLock(transactionLock);
    vsyncClosed=true;vsyncRequested=false;vsyncEnabled=false;
    if(!++vsyncGeneration)++vsyncGeneration;
    LeoGraphicsCall note={0,0,LEO_GRAPHICS_REASON_CLOSED,UINT32_MAX,false};
    LeoGraphicsEvent event=graphicsEvent(LEO_GRAPHICS_EVENT_CLOSE,9,kIOReturnSuccess,note);
    IOLockUnlock(transactionLock);
    vsyncNextDeadline=0;
    if(vsyncTimer)vsyncTimer->cancelTimeout();
    leo_graphics_note(event,false,true);
}

void IOS7LabFramebufferClient::vsyncTimerFired(OSObject *owner,
    IOTimerEventSource *sender)
{
    IOS7LabFramebufferClient *client = OSDynamicCast(IOS7LabFramebufferClient, owner);
    if (client) client->emitVsync(sender);
}

void IOS7LabFramebufferClient::emitVsync(IOTimerEventSource *sender)
{
    if(!sender || sender!=vsyncTimer || !vsyncWorkLoop || !transactionLock)return;
    LeoVsyncAction action={LEO_VSYNC_EMIT,MACH_PORT_NULL,0,0,0,sender};
    (void)vsyncWorkLoop->runAction(&IOS7LabFramebufferClient::vsyncWorkAction,this,&action);
}

void IOS7LabFramebufferClient::emitVsyncGated(IOTimerEventSource *sender)
{
    OSAsyncReference64 reference;
    uint64_t now = mach_absolute_time();
    AbsoluteTime intervalTime;
    clock_interval_to_absolutetime_interval(16667, NSEC_PER_USEC, &intervalTime);
    uint64_t interval = __OSAbsoluteTime(intervalTime);
    io_user_reference_t values[6] = {
        (uint32_t)now, (uint32_t)(now >> 32),
        (uint32_t)now, (uint32_t)(now >> 32),
        (uint32_t)interval, (uint32_t)(interval >> 32)
    };
    /* Public runAction recursively serializes this action with workloop timers.
     * IOTimerEventSource also invokes timer actions under this same gate.
     * Driver transactionLock is never held across IPC or timer APIs. */
    IOLockLock(transactionLock);
    if(vsyncClosed || vsyncPaused || !vsyncRequested || !vsyncEnabled ||
       !IPC_PORT_VALID(vsyncPort) || !vsyncCallback){
        IOLockUnlock(transactionLock);return;
    }
    mach_port_t port=vsyncPort;
    io_user_reference_t callback=vsyncCallback,refcon=vsyncRefcon;
    uint64_t generation=vsyncGeneration;
    IOLockUnlock(transactionLock);
    /* A real additional naked SEND right, not merely an object reference.
     * The workloop gate keeps the stored right stable until this copy exists. */
    mach_port_t heldPort=ipc_port_copy_send(port);
    if(!IPC_PORT_VALID(heldPort)){
        IOLockLock(transactionLock);
        bool current=vsyncGeneration==generation;
        if(current){vsyncEnabled=false;vsyncFaulted=true;}
        LeoGraphicsCall note={0,0,LEO_GRAPHICS_REASON_PORT_COPY,UINT32_MAX,false};
        LeoGraphicsEvent event=graphicsEvent(LEO_GRAPHICS_EVENT_COPY_SEND_FAILURE,9,kIOReturnNotReady,note);
        IOLockUnlock(transactionLock);if(current){vsyncNextDeadline=0;vsyncTimer->cancelTimeout();}
        leo_graphics_note(event,false,true);return;
    }
    bzero(reference,sizeof(reference));
    setAsyncReference64(reference,heldPort,callback,refcon);
    IOLockLock(transactionLock);uint64_t emittedCount=++vsyncCount;
    IOLockUnlock(transactionLock);
    retain();sender->retain();
    leo_graphics_send_attempt();
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    IOReturn result=sendAsyncResult64Nonblocking(reference,kIOReturnSuccess,values,6);
    bool temporary = result == MACH_SEND_TIMED_OUT || result == MACH_SEND_NO_BUFFER;
#else
    IOReturn result=sendAsyncResult64(reference,kIOReturnSuccess,values,6);
    bool temporary = false;
#endif
    releaseNotificationPort(heldPort);
    leo_graphics_send_result((uint32_t)result);
    static unsigned int logs;
    if(logs++<24)
        IOLog("Leo software-pacing notification count=%llu result=%x now=%llu interval=%llu\n",
              (unsigned long long)emittedCount,result,(unsigned long long)now,
              (unsigned long long)interval);
    if(result!=kIOReturnSuccess){
        static volatile unsigned int failureRecords;
        unsigned int slot=failureRecords;
        if(slot<8 && __sync_bool_compare_and_swap(&failureRecords,slot,slot+1))
            IOLog("IOS7LAB vsync-send failure record=%u count=%llu result=%x now=%llu interval=%llu\n",
                  slot+1,(unsigned long long)emittedCount,result,
                  (unsigned long long)now,(unsigned long long)interval);
    }
    IOLockLock(transactionLock);
    bool current=vsyncGeneration==generation;
    bool rearm=current && !vsyncClosed && !vsyncPaused && vsyncRequested && vsyncEnabled &&
               IPC_PORT_VALID(vsyncPort) && vsyncCallback && (result==kIOReturnSuccess || temporary);
    /* A skipped periodic tick is not a delivery success. Keep pacing armed
     * for a fresh later tick; invalid/dead destinations still stop it. */
    if(current && result!=kIOReturnSuccess && !temporary){vsyncEnabled=false;vsyncFaulted=true;}
    LeoGraphicsCall note={0,0,LEO_GRAPHICS_REASON_NONE,UINT32_MAX,false};
    LeoGraphicsEvent event=graphicsEvent(current?LEO_GRAPHICS_EVENT_SEND_FAILURE:
        LEO_GRAPHICS_EVENT_STALE_SEND,9,result,note);
    IOLockUnlock(transactionLock);
    if(current)(void)applyVsyncTimer(rearm,generation);
    if(!current || result!=kIOReturnSuccess)leo_graphics_note(event,false,true);
    sender->release();release();
}

IOReturn IOS7LabFramebufferClient::registerNotificationPort(mach_port_t port,
    UInt32 type,io_user_reference_t refCon)
{
    leo_graphics_port_entry(graphicsClient,graphicsOwnerPID,type,IPC_PORT_VALID(port));
    if(!transactionLock || !vsyncWorkLoop || !vsyncTimer){
        leo_graphics_port_preflight(kIOReturnNotReady);return kIOReturnNotReady;
    }
    LeoVsyncAction action={LEO_VSYNC_PORT,port,type,refCon,0,0};
    IOReturn result=vsyncWorkLoop->runAction(&IOS7LabFramebufferClient::vsyncWorkAction,this,&action);
    leo_graphics_port_return(result);return result;
}

IOReturn IOS7LabFramebufferClient::registerNotificationPortGated(mach_port_t port,
    UInt32 type, io_user_reference_t refCon)
{
    leo_graphics_port_gate_entry();
    LeoGraphicsCall note={0,0,LEO_GRAPHICS_REASON_NONE,UINT32_MAX,false};
    if(type!=0){
        note.reason=LEO_GRAPHICS_REASON_ARGUMENT;
        noteGraphics(LEO_GRAPHICS_EVENT_PORT,UINT32_MAX,kIOReturnUnsupported,note);
        return kIOReturnUnsupported;
    }
    IOLockLock(transactionLock);
    if(vsyncClosed){
        note.reason=LEO_GRAPHICS_REASON_CLOSED;
        LeoGraphicsEvent event=graphicsEvent(LEO_GRAPHICS_EVENT_PORT,UINT32_MAX,kIOReturnNotOpen,note);
        IOLockUnlock(transactionLock);
        leo_graphics_note(event,false,true);return kIOReturnNotOpen;
    }
    mach_port_t oldPort=vsyncPort;
    vsyncPort=port;
    vsyncFaulted=false; /* An explicit new destination may recover delivery. */
    if(!++vsyncGeneration)++vsyncGeneration;
    uint64_t generation=vsyncGeneration;
    vsyncEnabled=!vsyncPaused && vsyncRequested && IPC_PORT_VALID(vsyncPort) && vsyncCallback;
    bool enabled=vsyncEnabled;
    IOLockUnlock(transactionLock);
    IOReturn timerResult=applyVsyncTimer(enabled,generation);
    if(timerResult!=kIOReturnSuccess)note.reason=LEO_GRAPHICS_REASON_TIMER;
    noteGraphics(LEO_GRAPHICS_EVENT_PORT,UINT32_MAX,kIOReturnSuccess,note);
    if(IPC_PORT_VALID(oldPort))releaseNotificationPort(oldPort);
    IOLog("IOS7LAB framebuffer notification-port type=0 port=%x refcon=%llx\n",
          port, refCon);
    return kIOReturnSuccess;
}

IOReturn IOS7LabFramebufferClient::setVsyncCallbackGated(io_user_reference_t callback,
    io_user_reference_t refcon)
{
    IOLockLock(transactionLock);
    if(vsyncClosed){IOLockUnlock(transactionLock);return kIOReturnNotOpen;}
    vsyncCallback=callback;vsyncRefcon=refcon;vsyncRequested=callback!=0;
    vsyncFaulted=false; /* An explicit callback update starts a fresh session. */
    if(!++vsyncGeneration)++vsyncGeneration;
    uint64_t generation=vsyncGeneration;
    vsyncEnabled=!vsyncPaused && vsyncRequested && IPC_PORT_VALID(vsyncPort);
    bool enable=vsyncEnabled;
    IOLockUnlock(transactionLock);
    IOReturn result=applyVsyncTimer(enable,generation);
    IOLog("IOS7LAB framebuffer vsync %s callback=%llx refcon=%llx\n",
          enable && result==kIOReturnSuccess?"enabled":"disabled",callback,refcon);
    return result;
}

void IOS7LabFramebufferClient::free(void)
{
    stopVsync();
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    if(vsyncWorkLoop && displayPowerJoined){
        LeoVsyncAction left={LEO_VSYNC_LEAVE,MACH_PORT_NULL,0,0,0,0};
        (void)vsyncWorkLoop->runAction(&IOS7LabFramebufferClient::vsyncWorkAction,this,&left);
    }
#endif
    if (vsyncWorkLoop && vsyncTimer) vsyncWorkLoop->removeEventSource(vsyncTimer);
    if (vsyncTimer) { vsyncTimer->release(); vsyncTimer = 0; }
    if (vsyncWorkLoop) { vsyncWorkLoop->release(); vsyncWorkLoop = 0; }
    if (vsyncPort) { releaseNotificationPort(vsyncPort); vsyncPort = MACH_PORT_NULL; }
    if (transactionLock) {
        IOLockFree(transactionLock);
        transactionLock = 0;
    }
    IOUserClient::free();
}

IOReturn IOS7LabFramebufferClient::clientClose(void)
{
    stopVsync();
    terminate();
    return kIOReturnSuccess;
}


void IOS7LabFramebufferClient::noteSwapMetadata(uint32_t reason, uint32_t known, uint32_t mismatch,
    const uint32_t *words, const IOExternalMethodArguments *args,
    uint64_t begin, uint64_t backendBegin, uint64_t end, IOReturn result)
{
    bool emit = false;
    uint32_t phase, sequence = 0;
    uint64_t previousCompletion;
    IOLockLock(transactionLock);
    previousCompletion = swapMetadata.lastCompleted;
    if (reason == IOS7LabSwapMetaCompleted && result == kIOReturnSuccess) {
        /* Called only AFTER real presentation and original ledger completion. */
        swapMetadata.physicalSeen = true;
        swapMetadata.lastCompleted = end;
    }
    phase = swapMetadata.physicalSeen ? 1U : 0U;
    if (!phase) {
        if (swapMetadata.preCount < 2) {
            sequence = ++swapMetadata.preCount;
            emit = true;
        }
    } else if (swapMetadata.postCount < 64 &&
               (swapMetadata.postCount < 4 ||
                (swapMetadata.sampleInterval && end >= swapMetadata.lastSample &&
                 end - swapMetadata.lastSample >= swapMetadata.sampleInterval))) {
        sequence = ++swapMetadata.postCount;
        swapMetadata.lastSample = end;
        emit = true;
    }
    IOLockUnlock(transactionLock);
    if (!emit) return;
    /* Reached only after exact wire validation and local copy. Early args,
     * descriptor and wire-shape returns remain byte-exact and uninstrumented. */
    bool ios6 = args && args->structureInputSize == 0xd8U;
    uint32_t logTx = words ? (ios6 ? words[0] : words[6]) : 0U;
    uint32_t logSurf = words ? (ios6 ? (words[1] ? words[1] : (words[2] ? words[2] : words[3])) : words[7]) : 0U;
    uint32_t logMask0 = words ? (ios6 ? words[46] : words[67]) : 0U;
    uint32_t logMask1 = words ? (ios6 ? words[47] : words[68]) : 0U;
    IOLog("IOS7LAB swapmeta phase=%u seq=%u reason=%u known=%x result=%x header=%u,%u,%u,%u payload=%u transaction=%u surface=%u masks=%x,%x source=%ux%u middle=%ux%u output=%ux%u mismatch=%u begin=%llu backend-begin=%llu end=%llu previous-complete=%llu\n",
        phase, sequence, reason, known, result, args->scalarInputCount, args->structureInputSize,
        args->scalarOutputCount, args->structureOutputSize, words ? 1U : 0U,
        logTx, logSurf,
        logMask0, logMask1,
        words ? words[13] : 0U, words ? words[14] : 0U,
        words ? words[29] : 0U, words ? words[30] : 0U,
        words ? words[53] : 0U, words ? words[54] : 0U, mismatch,
        (unsigned long long)begin, (unsigned long long)backendBegin, (unsigned long long)end,
        (unsigned long long)previousCompletion);
}

void IOS7LabFramebufferClient::noteWaitMetadata(uint32_t reason, uint32_t known,
    uint64_t transaction, uint64_t options, uint64_t timeout,
    uint32_t observedTransaction, uint32_t observedSurface, bool observedComplete,
    uint64_t begin, uint64_t backendBegin, uint64_t end, IOReturn result)
{
    bool emit = false;
    uint32_t phase, sequence = 0;
    IOLockLock(transactionLock);
    phase = swapMetadata.physicalSeen ? 1U : 0U;
    if (!phase) {
        if (waitMetadata.preCount < 2) { sequence = ++waitMetadata.preCount; emit = true; }
    } else if (waitMetadata.postCount < 64 &&
               (waitMetadata.postCount < 4 ||
                (swapMetadata.sampleInterval && end >= waitMetadata.lastSample &&
                 end - waitMetadata.lastSample >= swapMetadata.sampleInterval))) {
        sequence = ++waitMetadata.postCount;
        waitMetadata.lastSample = end;
        emit = true;
    }
    IOLockUnlock(transactionLock);
    if (!emit) return;
    IOLog("IOS7LAB waitmeta phase=%u seq=%u reason=%u known=%x result=%x requested=%llu options=%llx timeout=%llu observed=%u surface=%u completed=%u begin=%llu backend-begin=%llu end=%llu\n",
        phase, sequence, reason, known, result,
        (unsigned long long)transaction, (unsigned long long)options, (unsigned long long)timeout,
        observedTransaction, observedSurface, observedComplete ? 1U : 0U,
        (unsigned long long)begin, (unsigned long long)backendBegin, (unsigned long long)end);
}

IOReturn IOS7LabFramebufferClient::externalMethod(uint32_t selector,
    IOExternalMethodArguments *args, IOExternalMethodDispatch *, OSObject *, void *)
{
    bool watched=selector==4 || selector==5 || selector==6 || selector==9;
    bool prerequisite=selector==3 || selector==8 || selector==18;
    if(watched)leo_graphics_attempt(selector);
    if(prerequisite)leo_graphics_prereq_attempt(graphicsClient,graphicsOwnerPID,selector);
    LeoGraphicsCall note={0,0,LEO_GRAPHICS_REASON_ARGUMENT,UINT32_MAX,false};
    IOReturn result=performExternalMethod(selector,args,&note);
    if(prerequisite)leo_graphics_prereq_result(graphicsClient,graphicsOwnerPID,selector,result);
    if(watched)noteGraphics(LEO_GRAPHICS_EVENT_METHOD,selector,result,note);
    return result;
}

IOReturn IOS7LabFramebufferClient::clientMemoryForType(UInt32 type,
    IOOptionBits *options, IOMemoryDescriptor **memory)
{
    static unsigned int logs;
    if (logs++ < 16)
        IOLog("IOS7LAB framebuffer map-memory type=%u\n", (unsigned int)type);
    if (!memory)
        return kIOReturnBadArgument;
    /* Original maps the default layer's pixel memory for the owning client. */
    if (type == 0 && primaryPixels) {
        primaryPixels->retain();
        *memory = primaryPixels;
        return kIOReturnSuccess;
    }
    return kIOReturnUnsupported;
}

IOReturn IOS7LabFramebufferClient::performExternalMethod(uint32_t selector,
    IOExternalMethodArguments *args,LeoGraphicsCall *note)
{
    static unsigned int logs;
    if (!args)
        return kIOReturnBadArgument;
    if (logs++ < 1024)
        IOLog("IOS7LAB framebuffer method=%u scalar-in=%u struct-in=%u scalar-out=%u struct-out=%u\n",
              selector, args->scalarInputCount, args->structureInputSize,
              args->scalarOutputCount, args->structureOutputSize);
    if (args->structureInputDescriptor || args->structureOutputDescriptor) {
        note->reason=LEO_GRAPHICS_REASON_DESCRIPTOR;return kIOReturnUnsupported;
    }
    if (selector == 5) {
        /* Two observed SwapEnd wire formats:
         *   iOS7: 0x138 bytes, transaction at words[6], surface words[7].
         *   iOS6: 0x0D8 bytes = IMF client object slice from +0x10;
         *         transaction at words[0] (SwapBegin stores obj+0x10),
         *         layer0..2 surface refs at words[1..3] (obj+0x14+i*4),
         *         layer-enable bitmask at words[46] (obj+0xc8),
         *         flags mask at words[47] (obj+0xcc). */
        uint32_t words[0x138 / 4];
        static unsigned int captures;
        unsigned insz = args->structureInputSize;
        bool ios6 = insz == 0xd8;
        if (args->scalarInputCount || !args->structureInput ||
            (insz != sizeof(words) && !ios6) ||
            args->scalarOutputCount || args->structureOutputSize)
            return kIOReturnBadArgument;
        memset(words, 0, sizeof(words));
        memcpy(words, args->structureInput, insz);
        uint32_t transaction = ios6 ? words[0] : words[6];
        uint32_t surface = ios6 ? words[1] : words[7];
        note->transaction=transaction;note->surface=surface;
        uint64_t metadataBegin = mach_absolute_time();
        IOLockLock(transactionLock);
        bool valid = activeTransaction && transaction == activeTransaction;
        if (valid) activeTransaction = 0;
        IOLockUnlock(transactionLock);
        static bool capturedOffscreen;
        bool captureOffscreen = surface > primarySurfaceID && !capturedOffscreen;
        if (captureOffscreen) capturedOffscreen = true;
        if (captures++ < 4 || captureOffscreen) {
            IOLog("IOS7LAB framebuffer swap-payload valid-transaction=%u words=", (unsigned)valid);
            for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); ++i)
                IOLog("%08x%s", words[i], i + 1 == sizeof(words) / sizeof(words[0]) ? "\n" : ",");
        }
        if (!valid) {
            note->reason=IOS7LabSwapMetaTransaction;
            noteSwapMetadata(IOS7LabSwapMetaTransaction, 0x3U, 0xffffffffU, words, args,
                metadataBegin, 0, mach_absolute_time(), kIOReturnBadArgument);
            return kIOReturnBadArgument;
        }
        uint32_t metadataReason = 0, metadataMismatch = 0xffffffffU;
        bool originalLayout = true;
        bool ios6NoopCommit = false;
        if (ios6) {
            /* iOS6 0xD8 client-object slice: resolve layer 0..2 surface ref,
             * and accept valid blank/no-op commits (surface==0) without
             * returning kIOReturnUnsupported (0xe00002c7). */
            uint32_t resolvedSurf = 0U;
            int smrc = i9100_swapmeta_resolve_ios6(words, &resolvedSurf, &metadataMismatch);
            if (smrc == I9100_SWAPMETA_PRESENT) {
                surface = resolvedSurf;
                note->surface = surface;
            } else if (smrc == I9100_SWAPMETA_NOOP) {
                ios6NoopCommit = true;
            } else {
                metadataReason = IOS7LabSwapMetaLayout;
                originalLayout = false;
            }
        } else {
            originalLayout = ios7lab_fullframe_scanout_layout(words, surface,
                &metadataReason, &metadataMismatch);
        }
        if (!originalLayout || !ios7lab_primary_ready()) {
            if (originalLayout) metadataReason = IOS7LabSwapMetaPrimaryReady;
            note->reason=metadataReason;note->mismatch=metadataMismatch;
            static unsigned int rejected;
            if (rejected++ < 12)
                IOLog("IOS7LAB framebuffer unsupported transaction=%u surface=%u masks=%x,%x source=%ux%u output=%ux%u\n",
                      transaction, surface, words[67], words[68], words[13], words[14], words[53], words[54]);
            noteSwapMetadata(metadataReason, originalLayout ? 0xfU : 0x7U, metadataMismatch, words, args,
                metadataBegin, 0, mach_absolute_time(), kIOReturnUnsupported);
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
            i9100_display_surface_diag[11]++;
#endif
            return kIOReturnUnsupported;
        }
        if (ios6NoopCommit) {
            uint32_t retainedSurface = activeScanoutSurfaceID ? activeScanoutSurfaceID : primarySurfaceID;
            uint64_t metadataEnd = mach_absolute_time();
            IOLockLock(transactionLock);
            ScanoutCompletion *completion = &completions[transaction % 32];
            completion->transaction = transaction;
            completion->surface = retainedSurface;
            completion->completed = true;
            IOLockUnlock(transactionLock);
            noteSwapMetadata(IOS7LabSwapMetaCompleted, 0x7fU, 0xffffffffU, words, args,
                metadataBegin, metadataBegin, metadataEnd, kIOReturnSuccess);
            note->reason = IOS7LabSwapMetaCompleted;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
            i9100_display_surface_diag[10]++;
#endif
            return kIOReturnSuccess;
        }
        uint64_t metadataBackendBegin = mach_absolute_time();
        note->backend=true;
        IOReturn displayed = ios7lab_present_owned_scanout(surface);
        uint64_t metadataEnd = mach_absolute_time();
        if (displayed != kIOReturnSuccess) {
            note->reason=IOS7LabSwapMetaBackend;
            noteSwapMetadata(IOS7LabSwapMetaBackend, 0x3fU, 0xffffffffU, words, args,
                metadataBegin, metadataBackendBegin, metadataEnd, displayed);
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
            i9100_display_surface_diag[11]++;
#endif
            return displayed;
        }
        IOLockLock(transactionLock);
        ScanoutCompletion *completion = &completions[transaction % 32];
        completion->transaction = transaction;
        completion->surface = surface;
        completion->completed = true; /* CPUconversion + new realMDP31 DMA_P_DONE, not physicalVSYNC. */
        IOLockUnlock(transactionLock);
        static unsigned int presented;
        if (presented++ < 24)
            IOLog("IOS7LAB framebuffer presented transaction=%u surface=%u actualCPU-conversion-MDP31-DMA-done %s\n",
                  transaction, surface, "BGRA-to-realRGB565-conversion");
        noteSwapMetadata(IOS7LabSwapMetaCompleted, 0x7fU, 0xffffffffU, words, args,
            metadataBegin, metadataBackendBegin, metadataEnd, kIOReturnSuccess);
        note->reason=IOS7LabSwapMetaCompleted;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        i9100_display_surface_diag[9]++;
#endif
        return kIOReturnSuccess;
    }
    if (selector == 6 && args->scalarInput && args->scalarInputCount == 3 &&
        !args->structureInputSize && !args->scalarOutputCount && !args->structureOutputSize) {
        /* Original kern_SwapWait passes uint32 transaction, uint32 options,
         * uint64 timeout. The normal no-timeout call sets the third value0. */
        static unsigned int waitLogs;
        uint64_t transaction = args->scalarInput[0];
        note->transaction=transaction;note->reason=LEO_GRAPHICS_REASON_WAIT;
        uint64_t options = args->scalarInput[1];
        uint64_t timeout = args->scalarInput[2];
        uint64_t metadataWaitBegin = mach_absolute_time();
        if (waitLogs++ < 24)
            IOLog("IOS7LAB framebuffer swap-wait transaction=%llu options=%llu timeout=%llu\n",
                (unsigned long long)transaction, (unsigned long long)options,
                (unsigned long long)timeout);
        /* Original virtual SwapWait compares its completed counter with the
         * requested counter; the initial fence0 is already complete. Only
         * acknowledge this observed initial form while our engine is empty. */
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        if (!transaction && (options == 0x80000003ULL || options == 2ULL) && !timeout) {
            IOLockLock(transactionLock);
            bool idle = !activeTransaction;
#else
        if (!transaction && options == 0x80000003ULL && !timeout) {
            IOLockLock(transactionLock);
            bool idle = !nextTransaction && !activeTransaction;
#endif
            IOLockUnlock(transactionLock);
            static unsigned int initialLogs;
            if (initialLogs++ < 4)
                IOLog("IOS7LAB framebuffer initial-fence no-submission=%u result=%x\n",
                    (unsigned)idle, idle ? kIOReturnSuccess : kIOReturnNotReady);
            note->reason=10;
            noteWaitMetadata(10, 0x1U, transaction, options, timeout, 0, 0, false,
                metadataWaitBegin, 0, mach_absolute_time(), idle ? kIOReturnSuccess : kIOReturnNotReady);
            return idle ? kIOReturnSuccess : kIOReturnNotReady;
        }
        if (!transaction || transaction > 0xffffffffULL) {
            note->reason=11;
            noteWaitMetadata(11, 0x1U, transaction, options, timeout, 0, 0, false,
                metadataWaitBegin, 0, mach_absolute_time(), kIOReturnBadArgument);
            return kIOReturnBadArgument;
        }
        /* Current native compositor uses the recorded high-bit wait option
         * and timeout1000. Unsupported option/deadline forms stay rejected. */
        if (options != 0 && options != 0x80000000ULL) {
            note->reason=12;
            noteWaitMetadata(12, 0x1U, transaction, options, timeout, 0, 0, false,
                metadataWaitBegin, 0, mach_absolute_time(), kIOReturnUnsupported);
            return kIOReturnUnsupported;
        }
        if (timeout != 0 && timeout != 1000) {
            note->reason=13;
            noteWaitMetadata(13, 0x1U, transaction, options, timeout, 0, 0, false,
                metadataWaitBegin, 0, mach_absolute_time(), kIOReturnUnsupported);
            return kIOReturnUnsupported;
        }
        IOLockLock(transactionLock);
        ScanoutCompletion snapshot = completions[(uint32_t)transaction % 32];
        IOLockUnlock(transactionLock);
        note->surface=snapshot.surface;
        if (snapshot.transaction != transaction) {
            note->reason=14;
            noteWaitMetadata(14, 0x3U, transaction, options, timeout,
                snapshot.transaction, snapshot.surface, snapshot.completed,
                metadataWaitBegin, 0, mach_absolute_time(), kIOReturnNotFound);
            return kIOReturnNotFound;
        }
        if (snapshot.completed) {
            note->reason=15;
            noteWaitMetadata(15, 0x7U, transaction, options, timeout,
                snapshot.transaction, snapshot.surface, snapshot.completed,
                metadataWaitBegin, 0, mach_absolute_time(), kIOReturnSuccess);
            return kIOReturnSuccess;
        }
        uint64_t metadataWaitBackendBegin = mach_absolute_time();
        IOReturn waited = ios7lab_wait_owned_scanout(snapshot.surface, 1000);
        uint64_t metadataWaitEnd = mach_absolute_time();
        if (waited == kIOReturnSuccess) {
            IOLockLock(transactionLock);
            ScanoutCompletion *completion = &completions[(uint32_t)transaction % 32];
            if (completion->transaction == transaction) completion->completed = true;
            IOLockUnlock(transactionLock);
        }
        static unsigned int resultLogs;
        if (resultLogs++ < 24)
            IOLog("IOS7LAB framebuffer swap-wait recorded DMA-completion transaction=%llu result=%x\n",
                (unsigned long long)transaction, waited);
        note->reason=16;
        noteWaitMetadata(16, 0xfU, transaction, options, timeout,
            snapshot.transaction, snapshot.surface, snapshot.completed,
            metadataWaitBegin, metadataWaitBackendBegin, metadataWaitEnd, waited);
        return waited;
    }
    if (selector == 9 && args->scalarInput && args->scalarInputCount == 2 &&
        !args->structureInputSize && !args->scalarOutputCount && !args->structureOutputSize) {
        LeoVsyncAction action={LEO_VSYNC_CALLBACK,MACH_PORT_NULL,0,
            (io_user_reference_t)args->scalarInput[1],(io_user_reference_t)args->scalarInput[0],0};
        IOReturn result=vsyncWorkLoop->runAction(&IOS7LabFramebufferClient::vsyncWorkAction,this,&action);
        note->reason=result==kIOReturnNotOpen?LEO_GRAPHICS_REASON_CLOSED:
            result==kIOReturnSuccess?LEO_GRAPHICS_REASON_NONE:LEO_GRAPHICS_REASON_TIMER;
        return result;
    }
    /* Input-bearing selectors MUST precede the scalar-input gate below —
     * every call CA ran on the RGBOUT stub (which accepted all) should also
     * succeed on the real provider. */
    /* 0x11 SetGammaTable: 0xC00 struct-in, accept and ignore (linear panel). */
    if (selector == 17 && args->structureInput &&
        args->structureInputSize == 0xC00)
        return kIOReturnSuccess;
    /* Scalar setters from the QuartzCore display-config sequence:
     * 0x01 SwapSurface(2), 0x02 SwapSetTimestamp(2), 0x0C(1),
     * 0x0F(2in/1out), 0x13 SetWhiteOnBlackMode(1), 0x15(2),
     * 0x16 SetDisplayDevice(1), 0x21 EnableDisableVideoPowerSavings(1). */
    /* Original iOS6 RequestPowerChange forwards one scalar to selector12.
     * State0 blanks; nonzero active/doze states retain the visible scanout.
     * Keep the actual request and hardware readback in the PE diagnostic. */
    if (selector == 12) {
        if(args->scalarInputCount!=1 || !args->scalarInput ||
           args->scalarInput[0]>2 || args->structureInputSize ||
           args->scalarOutputCount || args->structureOutputSize)
            return kIOReturnBadArgument;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        LeoVsyncAction action={LEO_VSYNC_POWER,MACH_PORT_NULL,(uint32_t)args->scalarInput[0],0,0,0};
        return vsyncWorkLoop->runAction(&IOS7LabFramebufferClient::vsyncWorkAction,this,&action);
#else
        return kIOReturnSuccess;
#endif
    }
    if (selector == 1 || selector == 2 || selector == 21) {
        if (!args->structureInputSize && !args->scalarOutputCount &&
            !args->structureOutputSize)
            return kIOReturnSuccess;
        return kIOReturnBadArgument;
    }
    if (selector == 15 && args->scalarInputCount == 2 &&
        args->scalarOutput && args->scalarOutputCount == 1) {
        args->scalarOutput[0] = 0;
        return kIOReturnSuccess;
    }
    if ((selector == 19 || selector == 22 || selector == 33) &&
        args->scalarInputCount == 1 && !args->scalarOutputCount &&
        !args->structureInputSize && !args->structureOutputSize) {
        return kIOReturnSuccess;
    }
    /* 0x1B GetGammaTable: 256*3 float ramp. i9100 scanout is linear.
     * Kernel has no soft-float builtins — emit IEEE754 bits for i/255 via
     * integer math: v=i/255 in (0,1], e=floor(log2(i))-8 for i<255,
     * frac = (i*2^-e/255 - 1) * 2^23. */
    if (selector == 27 && args->structureOutput &&
        args->structureOutputSize == 0xC00) {
        uint32_t *table = (uint32_t *)args->structureOutput;
        for (unsigned i = 0; i < 256; ++i) {
            uint32_t bits;
            if (!i) bits = 0;
            else if (i == 255) bits = 0x3F800000u;
            else {
                unsigned d = 8 - (31 - __builtin_clz(i));
                uint32_t frac = (((i << d) - 255) << 23) / 255;
                bits = ((127 - d) << 23) | (frac & 0x7fffff);
            }
            table[i * 3 + 0] = table[i * 3 + 1] = table[i * 3 + 2] = bits;
        }
        return kIOReturnSuccess;
    }
    if (args->scalarInputCount || args->structureInputSize || args->structureOutputSize)
        return kIOReturnUnsupported;
    if (selector == 4 && args->scalarOutput && args->scalarOutputCount == 1) {
        IOLockLock(transactionLock);
        if (activeTransaction) {
            IOLockUnlock(transactionLock);note->reason=LEO_GRAPHICS_REASON_BUSY;
            return kIOReturnBusy;
        }
        if (!++nextTransaction) ++nextTransaction;
        activeTransaction = nextTransaction;
        args->scalarOutput[0] = activeTransaction;
        note->transaction=activeTransaction;note->reason=LEO_GRAPHICS_REASON_NONE;
        IOLockUnlock(transactionLock);
        return kIOReturnSuccess;
    }
    if (selector == 3 && args->scalarOutput && args->scalarOutputCount == 1) {
        if (!ios7lab_primary_ready()) return kIOReturnNoMemory;
        args->scalarOutput[0] = primarySurfaceID;
        return kIOReturnSuccess;
    }
    /* Original 7.1.2 GetID: one scalar display identifier, cached client-side. */
    if (selector == 7 && args->scalarOutput && args->scalarOutputCount == 1) {
        IOService *provider = getProvider();
        uint64_t id = provider ? provider->getRegistryEntryID() : 0;
        args->scalarOutput[0] = id ? (uint32_t)id : 1;
        return kIOReturnSuccess;
    }
    /* Original 7.1.2 GetDisplaySize: two uint64 output values. */
    if (selector == 8 && args->scalarOutput && args->scalarOutputCount == 2) {
        args->scalarOutput[0] = leoWidth;
        args->scalarOutput[1] = leoHeight;
        return kIOReturnSuccess;
    }
    /* Original GetMainDisplay filters selector18 for the primary display. */
    if (selector == 18 && args->scalarOutput && args->scalarOutputCount == 1) {
        args->scalarOutput[0] = 1;
        return kIOReturnSuccess;
    }
    /* No fabricated surface/connection IDs or dummy successful rendering. */
    note->reason=LEO_GRAPHICS_REASON_UNSUPPORTED;
    return kIOReturnUnsupported;
}

IOReturn IOS7LabFramebufferClient::setProperties(OSObject *properties)
{
    IOService *prov = getProvider();
    if (prov) return prov->setProperties(properties);
    return kIOReturnUnsupported;
}

IOReturn IOMobileFramebuffer::newUserClient(task_t task, void *security, UInt32 type,
    OSDictionary *properties, IOUserClient **handler)
{
    static unsigned int logs;
    if (logs++ < 24)
        IOLog("IOS7LAB framebuffer open type=%u\n", (unsigned int)type);
    if (type != 0 || !handler)
        return kIOReturnBadArgument;
    *handler = 0;
    IOS7LabFramebufferClient *client = new IOS7LabFramebufferClient;
    if (!client)
        return kIOReturnNoMemory;
    if (!client->initWithTask(task, security, type, properties)) {
        client->release();
        return kIOReturnNoMemory;
    }
    if (!client->attach(this)) {
        client->release();
        return kIOReturnError;
    }
    if (!client->start(this)) {
        client->detach(this);
        client->release();
        return kIOReturnError;
    }
    *handler = client;
    return kIOReturnSuccess;
}

IOReturn IOMobileFramebuffer::setProperties(OSObject *properties)
{
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    OSDictionary *dict = OSDynamicCast(OSDictionary, properties);
    if (!dict) return kIOReturnBadArgument;
    OSIncrementAtomic((volatile SInt32 *)&i9100_clcd_setprop_calls);
    OSObject *bObj = NULL;
    OSDictionary *dp = OSDynamicCast(OSDictionary, dict->getObject("IODisplayParameters"));
    if (dp) {
        bObj = dp->getObject("brightness");
        if (!bObj) bObj = dp->getObject("linear-brightness");
    }
    if (!bObj) bObj = dict->getObject("brightness");
    if (!bObj) bObj = dict->getObject("linear-brightness");
    if (!bObj) bObj = dict->getObject("IOMFBBrightnessLevel");
    if (!bObj) bObj = dict->getObject("DisplayBrightness");
    OSNumber *bNum = OSDynamicCast(OSNumber, bObj);
    if (!bNum) {
        OSDictionary *bDict = OSDynamicCast(OSDictionary, bObj);
        if (bDict) bNum = OSDynamicCast(OSNumber, bDict->getObject("value"));
    }
    if (bNum) {
        uint32_t raw = bNum->unsigned32BitValue();
        uint32_t lvl = (raw > 255U) ? ((raw >= 65536U) ? 255U : ((raw * 255U + 32768U) >> 16)) : raw;
        (void)ios7i9100_display_set_brightness(lvl);
        /* Keep IODisplayParameters -> brightness -> value synchronized */
        OSDictionary *curDp = OSDynamicCast(OSDictionary, copyProperty("IODisplayParameters"));
        if (curDp) {
            OSDictionary *newDp = OSDynamicCast(OSDictionary, curDp->copyCollection());
            curDp->release();
            if (newDp) {
                OSDictionary *br = OSDynamicCast(OSDictionary, newDp->getObject("brightness"));
                if (br) {
                    OSNumber *vNum = OSNumber::withNumber((uint64_t)lvl, 32);
                    if (vNum) {
                        br->setObject("value", vNum);
                        vNum->release();
                    }
                }
                setProperty("IODisplayParameters", newDp);
                newDp->release();
            }
        }
        return kIOReturnSuccess;
    }
    return kIOReturnSuccess;
#else
    return IOService::setProperties(properties);
#endif
}

class IOAcceleratorES;

/* Minimal published stubs for services iOS6 daemons wait-match on.
 * Each publishes <name> with a logging-only user client. */
#define I9STUB(N) class N : public IOService {     OSDeclareDefaultStructors(N); public:     virtual bool start(IOService *provider) {         bool ok = IOService::start(provider);         setProperty("IOClass", #N);         registerService();         return ok;     }     virtual IOReturn newUserClient(task_t task, void *security, UInt32 type,         OSDictionary *properties, IOUserClient **handler); }; static IOService *i9stub_publish_##N(IOService *platform) {     N *svc = new N;     if (svc && svc->init() && svc->attach(platform) && svc->start(platform)) {         svc->setName(#N);         return svc;     }     if (svc) svc->release();     return NULL; }

/* AppleKeyStore needs more than a logging stub: UserEventAgent's
 * LockStateNotifier registers an IOKit interest notification on this
 * service and reposts every messageClients() broadcast as
 * com.apple.mobile.keybagd.lock_status. Real hardware broadcasts the
 * initial state ("lock change 0" == unlocked) once the boot keybag is
 * resolved; without it nothing ever learns the device is unlocked and
 * SpringBoard never proceeds past its keybag wait. A fresh bag with no
 * passcode reads unlocked, so broadcast change=0 shortly after start,
 * re-fired a few times to cover late interest registration. */
class AppleKeyStore : public IOService {
    OSDeclareDefaultStructors(AppleKeyStore);
    IOTimerEventSource *lockNotifyTimer;
    unsigned lockNotifyCount;
    unsigned lockNotifyPolls;
    static void lockNotifyFired(OSObject *owner, IOTimerEventSource *sender);
public:
    virtual bool start(IOService *provider) {
        bool ok = IOService::start(provider);
        setProperty("IOClass", "AppleKeyStore");
        registerService();
        lockNotifyTimer = 0;
        lockNotifyCount = 0;
        lockNotifyPolls = 0;
        lockNotifyTimer = IOTimerEventSource::timerEventSource(this,
            &AppleKeyStore::lockNotifyFired);
        IOWorkLoop *wl = getWorkLoop();
        if (wl && lockNotifyTimer &&
            wl->addEventSource(lockNotifyTimer) == kIOReturnSuccess)
            lockNotifyTimer->setTimeoutMS(20000);
        return ok;
    }
    virtual void free(void) {
        if (lockNotifyTimer) {
            lockNotifyTimer->cancelTimeout();
            lockNotifyTimer->release();
            lockNotifyTimer = 0;
        }
        IOService::free();
    }
    virtual IOReturn newUserClient(task_t task, void *security, UInt32 type,
        OSDictionary *properties, IOUserClient **handler);
};
static IOService *i9stub_publish_AppleKeyStore(IOService *platform) {
    AppleKeyStore *svc = new AppleKeyStore;
    if (svc && svc->init() && svc->attach(platform) && svc->start(platform)) {
        svc->setName("AppleKeyStore");
        return svc;
    }
    if (svc) svc->release();
    return NULL;
}
void AppleKeyStore::lockNotifyFired(OSObject *owner, IOTimerEventSource *sender)
{
    AppleKeyStore *self = OSDynamicCast(AppleKeyStore, owner);
    if (!self) return;
    /* Interest registrations land on this service's IOGeneralInterest
     * property as an IOCommand chain. Poll until a listener exists —
     * broadcasting earlier (e.g. during kernel init) is wasted. */
    IOCommand *list = OSDynamicCast(IOCommand,
        self->getProperty(gIOGeneralInterest));
    if (!list || queue_empty(&list->fCommandChain)) {
        /* No listener on IOGeneralInterest yet. Blind-fire every ~30s
         * anyway: the notifier may sit on another interest type, or its
         * plugin may load lazily after a state it can only learn from a
         * broadcast. messageClients() with zero listeners is harmless. */
        if (++self->lockNotifyPolls < 400) {
            if (!(self->lockNotifyPolls % 10)) {
                IOLog("I9STUB AppleKeyStore: blind lock change 0 #%u\n",
                    self->lockNotifyPolls / 10);
                self->messageClients(iokit_vendor_specific_msg(0), (void *)0);
            }
            sender->setTimeoutMS(3000);
        }
        return;
    }
    IOLog("I9STUB AppleKeyStore: lock change 0 (unlocked) broadcast #%u\n",
        self->lockNotifyCount + 1);
    self->messageClients(iokit_vendor_specific_msg(0), (void *)0);
    if (++self->lockNotifyCount < 8)
        sender->setTimeoutMS(5000);
}
I9STUB(AppleDiagnosticDataAccess)
I9STUB(AppleDiagnosticDataAccessReadOnly)
I9STUB(AppleM2ScalerCSCDriver)
I9STUB(AppleRGBOUT)
I9STUB(AppleM2TVOut)
I9STUB(AppleWirelessDisplay)
I9STUB(IOSurfaceAccelerator)
I9STUB(IOAVController)
I9STUB(AppleMobileFileIntegrity)

class I9StubClient : public IOUserClient {
    OSDeclareDefaultStructors(I9StubClient);
public:
    virtual IOReturn clientClose(void) {
        if (!isInactive()) terminate();
        return kIOReturnSuccess;
    }
    virtual IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
        IOExternalMethodDispatch *dispatch = 0, OSObject *target = 0, void *reference = 0)
    {
        IOLog("I9STUBC method=%u si=%u so=%u sti=%u sto=%u\n", selector,
            args ? args->scalarInputCount : 0, args ? args->scalarOutputCount : 0,
            args ? args->structureInputSize : 0, args ? args->structureOutputSize : 0);
        if (args && args->structureOutput && args->structureOutputSize)
            memset(args->structureOutput, 0, args->structureOutputSize);
        /* Scalars were previously left uninitialized: callers used kernel
         * garbage (e.g. 0x800219a5) as IOSurface IDs and poisoned the
         * compositor.  Stubs have nothing real to report, so answer every
         * scalar-output request with an explicit error instead. */
        if (args && args->scalarOutputCount && args->scalarOutput) {
            memset(args->scalarOutput, 0, args->scalarOutputCount * sizeof(uint64_t));
            return kIOReturnNotFound;
        }
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(I9StubClient, IOUserClient);
static IOReturn i9stub_client(task_t t, IOUserClient **h, IOService *provider = 0) {
    I9StubClient *c = new I9StubClient;
    if (!c) return kIOReturnNoMemory;
    if (!c->initWithTask(t, 0, 0)) { c->release(); return kIOReturnError; }
    if (provider) c->setProperty("I9100StubProvider", provider->getName());
    *h = c; return kIOReturnSuccess;
}
#include "i9_ent_blob.h"
#include <libkern/c++/OSData.h>
#include "I9AmfiOutput.h"
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
#include <pexpert/pexpert.h>
#include <sys/proc.h>
volatile uint32_t i9100_amfi_output_diag[1+64*16];
static unsigned i9_amfi_begin(unsigned selector, const IOExternalMethodArguments *args)
{
    int enabled = 0;
    if (!args || !PE_parse_boot_argn("i9100xpcdiag", &enabled, sizeof(enabled)) || enabled != 1) return 0;
    char name[16] = {0};
    proc_name(proc_selfpid(), name, sizeof(name));
    if (strcmp(name, "tccd") && strcmp(name, "SpringBoard") && strcmp(name, "kbd") &&
        strcmp(name, "backboardd")) return 0;
    UInt32 slot = i9100_amfi_output_diag[0];
    if (slot >= 64 || !OSCompareAndSwap(slot, slot+1, &i9100_amfi_output_diag[0])) return 0;
    volatile uint32_t *row = &i9100_amfi_output_diag[1+slot*16];
    row[0] = proc_selfpid(); row[1] = selector;
    row[2] = args->scalarInputCount; row[3] = args->scalarOutputCount;
    row[4] = args->structureInputSize; row[5] = args->structureOutputSize;
    row[6] = args->structureOutputDescriptorSize;
    row[7] = (args->structureOutput ? 1U : 0U) |
        (args->structureOutputDescriptor ? 2U : 0U) |
        (args->structureVariableOutputData ? 4U : 0U) |
        (args->structureInputDescriptor ? 8U : 0U);
    row[8] = 0; row[9] = UINT32_MAX; row[10] = 0; row[11] = 0;
    row[12] = UINT32_MAX; row[13] = sizeof(i9_ent_blob)-8; row[14] = 0; row[15] = 1;
    if (args->structureInput && args->structureInputSize == 32)
        memcpy((void *)&row[12], (const unsigned char *)args->structureInput+20, 4);
    return slot+1;
}
static IOReturn i9_amfi_finish(unsigned slot, const IOExternalMethodArguments *args,
    unsigned copied, IOReturn result)
{
    if (slot) {
        volatile uint32_t *row = &i9100_amfi_output_diag[1+(slot-1)*16];
        row[8] = copied; row[9] = result;
        row[10] = args->structureOutputSize; row[11] = args->structureOutputDescriptorSize;
        OSMemoryBarrier(); row[15] = 2;
    }
    return result;
}
#else
static unsigned i9_amfi_begin(unsigned, const IOExternalMethodArguments *) { return 0; }
static IOReturn i9_amfi_finish(unsigned, const IOExternalMethodArguments *, unsigned, IOReturn r) { return r; }
#endif
class I9AmfiClient : public IOUserClient {
    OSDeclareDefaultStructors(I9AmfiClient);
public:
    virtual IOReturn clientClose(void) {
        if (!isInactive()) terminate();
        return kIOReturnSuccess;
    }
    virtual IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
        IOExternalMethodDispatch *dispatch = 0, OSObject *target = 0, void *reference = 0)
    {
        unsigned observation = i9_amfi_begin(selector, args);
        IOLog("I9AMFIC method=%u si=%u so=%u sti=%u sto=%u\n", selector,
            args ? args->scalarInputCount : 0, args ? args->scalarOutputCount : 0,
            args ? args->structureInputSize : 0, args ? args->structureOutputSize : 0);
        if (args && args->structureInput && args->structureInputSize >= 4)
            IOLog("I9AMFIC   in[0..3]=%02x %02x %02x %02x\n",
                ((uint8_t*)args->structureInput)[0], ((uint8_t*)args->structureInput)[1],
                ((uint8_t*)args->structureInput)[2], ((uint8_t*)args->structureInput)[3]);
        /* selector 1: copy-entitlements-for-audit-token (sti=32 token, sto=dict buf).
         * Security.framework parses output with a property-list parser, so
         * feed the entitlement XML plist only (skip 8-byte CS superblob hdr). */
        bool selfQuery = false;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        selfQuery = selector == 0 && i9_amfi_self_query(args, (uint32_t)proc_selfpid());
#endif
        if ((selector == 1 && args) || selfQuery) {
            unsigned copied = 0;
            IOReturn result = i9_amfi_output(args, i9_ent_blob+8, sizeof(i9_ent_blob)-8, &copied);
            IOLog("I9AMFIC   fed %u-byte ent blob result=%x\n", copied, result);
            return i9_amfi_finish(observation, args, copied, result);
        }
        if (args && args->structureOutput && args->structureOutputSize)
            memset(args->structureOutput, 0, args->structureOutputSize);
        return i9_amfi_finish(observation, args, 0, kIOReturnSuccess);
    }
};
OSDefineMetaClassAndStructors(I9AmfiClient, IOUserClient);
static IOReturn i9amfi_client(task_t t, IOUserClient **h) {
    I9AmfiClient *c = new I9AmfiClient;
    if (!c) return kIOReturnNoMemory;
    if (!c->initWithTask(t, 0, 0)) { c->release(); return kIOReturnError; }
    *h = c; return kIOReturnSuccess;
}
OSDefineMetaClassAndStructors(AppleKeyStore, IOService);
OSDefineMetaClassAndStructors(AppleDiagnosticDataAccess, IOService);
OSDefineMetaClassAndStructors(AppleDiagnosticDataAccessReadOnly, IOService);
OSDefineMetaClassAndStructors(AppleM2ScalerCSCDriver, IOService);
OSDefineMetaClassAndStructors(AppleRGBOUT, IOService);
OSDefineMetaClassAndStructors(AppleM2TVOut, IOService);
OSDefineMetaClassAndStructors(AppleWirelessDisplay, IOService);
OSDefineMetaClassAndStructors(IOSurfaceAccelerator, IOService);
OSDefineMetaClassAndStructors(IOAVController, IOService);
OSDefineMetaClassAndStructors(AppleMobileFileIntegrity, IOService);

/* libMobileGestalt UDID derivation (iOS6 __computeUniqueDeviceID):
 *   UDID = SHA1( serial + ecid_decimal + wifiMAC + btMAC )
 * Wifi MAC comes from a service NAMED "wlan" or "sdio" carrying
 * "local-mac-address" (OSData, 6 bytes); BT MAC from service named
 * "bluetooth" (same prop), falling back to syscfg tag 'BMac'.
 * We have no radios in QEMU, so publish fake MAC services. */
static const UInt8 i9_wifimac[6] = { 0x00, 0x26, 0xbb, 0x12, 0x34, 0x56 };
static const UInt8 i9_btmac[6]   = { 0x00, 0x26, 0xbb, 0x12, 0x34, 0x57 };

static void i9_publish_named(IOService *platform, const char *svcname)
{
    IOService *svc = new IOService;
    if (svc && svc->init() && svc->attach(platform) && svc->start(platform)) {
        svc->setName(svcname);
        svc->registerService();
        IOLog("I9NAMED %s published\n", svcname);
    } else if (svc) svc->release();
}

static void i9_publish_macsvc(IOService *platform, const char *svcname,
                              const UInt8 mac[6])
{
    IOService *svc = new IOService;
    if (svc && svc->init() && svc->attach(platform) && svc->start(platform)) {
        svc->setName(svcname);
        svc->setProperty("local-mac-address", OSData::withBytes(mac, 6));
        svc->registerService();
        IOLog("I9MAC %s local-mac-address published\n", svcname);
    } else if (svc) svc->release();
}

/* Fabricated SysCfg block for AppleDiagnosticDataAccess ->
 * property "AppleDiagnosticDataSysCfg" (lockdownd reads it directly).
 * TLV: tag[4] + len32(LE) + data, padded to 4. */
static const UInt8 i9_syscfg[] = {
    'S','r','N','m', 12,0,0,0, 'C','3','9','G','H','0','0','E','0','0','6','9',
    'M','L','B',' ', 12,0,0,0, 'C','3','L','J','T','0','D','S','D','T','9','Y',
    'W','M','A','C',  6,0,0,0, 0x00,0x26,0xbb,0x12,0x34,0x56, 0,0,
    'B','M','A','C',  6,0,0,0, 0x00,0x26,0xbb,0x12,0x34,0x57, 0,0,
    'B','M','a','c',  6,0,0,0, 0x00,0x26,0xbb,0x12,0x34,0x57, 0,0,
    'E','C','I','D',  8,0,0,0, 0xfe,0xca,0xad,0x0b,0,0,0,0,
    'U','D','I','D', 20,0,0,0, 0x7c,0x5f,0x8a,0x2e,0x94,0xd1,0xb3,0xf6,
                               0x08,0x5a,0x3c,0x7e,0x9f,0x2b,0x4d,0x6a,
                               0x8c,0x0e,0x1f,0x35,
    'M','o','d','#',  6,0,0,0, 'M','C','9','1','8','L','L',0,0,0,
    'R','e','g','#',  4,0,0,0, 'L','L','/','A',
};

/* AKS user client with a persistent fake system keybag. All-zero answers
 * made keybagd run create->store->exit every time, and later clients
 * never saw a bag so nothing reached a resolved lock state. Keeping the
 * 3072-byte blob keybagd stores (method 17) and handing it back on fetch
 * (method 27) plus a nonzero id from GetSystem (method 14) closes the
 * loop: next client sees "system bag exists, unlocked" -> lock_status. */
static uint64_t aks_sys_bag_id;
static uint8_t  aks_sys_bag[3072];
#include "I9AksDevelopment.h"
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
volatile uint32_t i9100_aks_development_diag[1+32*12];
#endif
class I9AksClient : public IOUserClient {
    OSDeclareDefaultStructors(I9AksClient);
public:
    virtual IOReturn clientClose(void) {
        if (!isInactive()) terminate();
        return kIOReturnSuccess;
    }
    virtual IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
        IOExternalMethodDispatch *dispatch = 0, OSObject *target = 0, void *reference = 0)
    {
        IOLog("I9AKSC method=%u si=%u so=%u sti=%u sto=%u\n", selector,
            args ? args->scalarInputCount : 0, args ? args->scalarOutputCount : 0,
            args ? args->structureInputSize : 0, args ? args->structureOutputSize : 0);
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        int stateDevelopment=0;
        PE_parse_boot_argn("i9100aksdev",&stateDevelopment,sizeof(stateDevelopment));
        IOReturn stateResult;
        if(i9_aks_development(selector,args,stateDevelopment==1,&stateResult)){
            UInt32 slot=i9100_aks_development_diag[0];
            if(slot<32 && OSCompareAndSwap(slot,slot+1,&i9100_aks_development_diag[0])){
                volatile uint32_t *row=&i9100_aks_development_diag[1+slot*12];
                row[0]=proc_selfpid();row[1]=selector;row[2]=args?args->scalarInputCount:0;
                row[3]=args?args->scalarOutputCount:0;row[4]=args?args->structureInputSize:0;
                row[5]=args?args->structureOutputSize:0;row[6]=stateResult;
                row[7]=stateResult==kIOReturnSuccess?(uint32_t)args->scalarOutput[0]:0;
                row[8]=aks_sys_bag_id;row[9]=1;row[10]=0;OSMemoryBarrier();row[11]=2;
            }
            return stateResult;
        }
#endif
        if (!args) return kIOReturnSuccess;
        switch (selector) {
        case 14: /* KeyBagGetSystem -> nonzero bag id once one is stored */
            if (args->scalarOutput && args->scalarOutputCount >= 1)
                args->scalarOutput[0] = aks_sys_bag_id;
            break;
        case 27: /* fetch system bag blob */
            if (args->structureOutput && args->structureOutputSize) {
                if (aks_sys_bag_id)
                    memcpy(args->structureOutput, aks_sys_bag, 3072);
                else
                    memset(args->structureOutput, 0, args->structureOutputSize);
            }
            break;
        case 17: /* store system bag blob */
            if (args->structureInput && args->structureInputSize >= 3072) {
                memcpy(aks_sys_bag, args->structureInput, 3072);
                aks_sys_bag_id = 1;
                IOLog("I9AKSC stored 3072-byte system bag, id=1\n");
            }
            break;
        case 8: /* extended lock state: {state=0 unlocked, bag} */
            if (args->scalarOutput && args->scalarOutputCount >= 2) {
                args->scalarOutput[0] = 0;
                args->scalarOutput[1] = aks_sys_bag_id;
            }
            break;
        default:
            if (args->structureOutput && args->structureOutputSize)
                memset(args->structureOutput, 0, args->structureOutputSize);
            break;
        }
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(I9AksClient, IOUserClient);
static IOReturn i9aks_client(task_t t, IOUserClient **h) {
    I9AksClient *c = new I9AksClient;
    if (!c) return kIOReturnNoMemory;
    if (!c->initWithTask(t, 0, 0)) { c->release(); return kIOReturnError; }
    *h = c; return kIOReturnSuccess;
}

IOReturn AppleKeyStore::newUserClient(task_t t, void *s2, UInt32 ty,
    OSDictionary *p, IOUserClient **h)
{ IOLog("I9STUB AppleKeyStore open type=%u\n",(unsigned)ty); return i9aks_client(t, h); }
IOReturn AppleDiagnosticDataAccess::newUserClient(task_t t, void *s2, UInt32 ty,
    OSDictionary *p, IOUserClient **h)
{ IOLog("I9STUB AppleDiagnosticDataAccess open\n"); return kIOReturnUnsupported; }
IOReturn AppleDiagnosticDataAccessReadOnly::newUserClient(task_t t, void *s2, UInt32 ty,
    OSDictionary *p, IOUserClient **h)
{ IOLog("I9STUB AppleDiagnosticDataAccessReadOnly open\n"); return kIOReturnUnsupported; }
IOReturn IOSurfaceAccelerator::newUserClient(task_t t, void *s2, UInt32 ty,
    OSDictionary *p, IOUserClient **h)
{ IOLog("I9STUB IOSurfaceAccelerator open type=%u\n",(unsigned)ty); return i9stub_client(t, h, this); }
IOReturn IOAVController::newUserClient(task_t t, void *s2, UInt32 ty,
    OSDictionary *p, IOUserClient **h)
{ IOLog("I9STUB IOAVController open type=%u\n",(unsigned)ty); return i9stub_client(t, h, this); }
IOReturn AppleMobileFileIntegrity::newUserClient(task_t t, void *s2, UInt32 ty,
    OSDictionary *p, IOUserClient **h)
{ IOLog("I9STUB AppleMobileFileIntegrity open type=%u\n",(unsigned)ty); return i9amfi_client(t, h); }
IOReturn AppleM2ScalerCSCDriver::newUserClient(task_t t, void *s2, UInt32 ty,
    OSDictionary *p, IOUserClient **h)
{ IOLog("I9STUB AppleM2ScalerCSCDriver open type=%u\n",(unsigned)ty); return i9stub_client(t, h, this); }
IOReturn AppleRGBOUT::newUserClient(task_t t, void *s2, UInt32 ty,
    OSDictionary *p, IOUserClient **h)
{ IOLog("I9STUB AppleRGBOUT open type=%u\n",(unsigned)ty); return i9stub_client(t, h, this); }
IOReturn AppleM2TVOut::newUserClient(task_t t, void *s2, UInt32 ty,
    OSDictionary *p, IOUserClient **h)
{ IOLog("I9STUB AppleM2TVOut open type=%u\n",(unsigned)ty); return i9stub_client(t, h, this); }
IOReturn AppleWirelessDisplay::newUserClient(task_t t, void *s2, UInt32 ty,
    OSDictionary *p, IOUserClient **h)
{ IOLog("I9STUB AppleWirelessDisplay open type=%u\n",(unsigned)ty); return i9stub_client(t, h, this); }
class IOAcceleratorESClient : public IOUserClient {
    OSDeclareDefaultStructors(IOAcceleratorESClient);
public:
    virtual IOReturn clientClose(void) {
        IOLog("IOS7ACC clientClose\n");
        if (!isInactive()) terminate();
        return kIOReturnSuccess;
    }
    virtual IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args,
        IOExternalMethodDispatch *dispatch = 0, OSObject *target = 0, void *reference = 0)
    {
        IOLog("IOS7ACC method=%u scalar-in=%u struct-in=%u scalar-out=%u struct-out=%u\n",
            selector, args ? args->scalarInputCount : 0,
            args ? args->structureInputSize : 0,
            args ? args->scalarOutputCount : 0,
            args ? args->structureOutputSize : 0);
        if (args && args->scalarInputCount && args->scalarInput) {
            unsigned int i, n = args->scalarInputCount > 8 ? 8 : args->scalarInputCount;
            for (i = 0; i < n; i++)
                IOLog("IOS7ACC   in[%u]=%llx\n", i, (unsigned long long)args->scalarInput[i]);
        }
        if (args && args->structureOutputSize && args->structureOutput) {
            memset(args->structureOutput, 0, args->structureOutputSize);
            if (args->structureOutputSize >= 4)
                *(uint32_t *)args->structureOutput = 0x1acc;
        }
        return kIOReturnSuccess;
    }
};

class IOAcceleratorES : public IOService {
    OSDeclareDefaultStructors(IOAcceleratorES);
public:
    virtual bool start(IOService *provider) {
        bool ok = IOService::start(provider);
        setName("IOAcceleratorES");
        setProperty("IOS7LabBackend", "stub accelerator - logging only");
        registerService();
        IOLog("IOS7ACC stub accelerator published\n");
        return ok;
    }
    virtual IOReturn newUserClient(task_t task, void *security, UInt32 type,
        OSDictionary *properties, IOUserClient **handler)
    {
        IOLog("IOS7ACC open type=%u\n", (unsigned int)type);
        if (!handler) return kIOReturnBadArgument;
        *handler = 0;
        IOAcceleratorESClient *client = new IOAcceleratorESClient;
        if (!client) return kIOReturnNoMemory;
        if (!client->initWithTask(task, security, type, properties)) { client->release(); return kIOReturnNoMemory; }
        if (!client->attach(this)) { client->release(); return kIOReturnError; }
        if (!client->start(this)) { client->detach(this); client->release(); return kIOReturnError; }
        *handler = client;
        return kIOReturnSuccess;
    }
};

OSDefineMetaClassAndStructors(IOAcceleratorESClient, IOUserClient);
OSDefineMetaClassAndStructors(IOAcceleratorES, IOService);


void ios7leo_register_display(IOService *platform)
{
    if (!ios7leo_display_ready())return;
    if (!PE_state.video.v_baseAddr || !PE_state.video.v_width || !PE_state.video.v_height)
        return;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    if(primaryPixels || primaryControl || primaryKernelPixels)return;
    if(!ios7i9100_display_render_size(&leoWidth,&leoHeight,&leoRow))return;
    if(!((leoWidth==480 && leoHeight==800 && leoRow==1920) ||
         (leoWidth==360 && leoHeight==600 && leoRow==1440) ||
         (leoWidth==320 && leoHeight==534 && leoRow==1280) ||
         (leoWidth==720 && leoHeight==1200 && leoRow==2880) ||
         (leoWidth==640 && leoHeight==1066 && leoRow==2560)))return;
    offscreenPixelBytes=leoRow*leoHeight;
#endif
    primaryLock = IOLockAlloc();
    if (!primaryLock) return;
    uint64_t managed=sane_size>>12;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    uint64_t freePages=ios7leo_available_pages();
    uint64_t guard=ios7leo_memory_guard_pages(managed);
#else
    uint64_t freePages=vm_page_free_count;
    uint64_t guard=(managed>>2)+(uint64_t)vm_page_free_reserved+vm_page_free_target;
#endif
    if(freePages<=guard)return;
    uint64_t budget=(managed>>3)*4096U,available=((freePages-guard)/2U)*4096U;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    uint64_t maxBudget=(offscreenPixelBytes>1920U*800U)?(128U*1024U*1024U):(16U*1024U*1024U);
    if(budget>available)budget=available;if(budget>maxBudget)budget=maxBudget;
#else
    if(budget>available)budget=available;if(budget>16U*1024U*1024U)budget=16U*1024U*1024U;
#endif
    displayBudget=(uint32_t)budget;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    i9100_display_surface_diag[8]=displayBudget;
#endif
    if(displayBudget<offscreenPixelBytes+4096U+65536U || !ios7lab_primary_ready())return;
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
    i9100_display_vsync_workloop=IOWorkLoop::workLoop();
    if(!i9100_display_vsync_workloop)return;
#endif
    IOSurfaceRoot *surfaces = new IOCoreSurfaceRoot;
    IOMobileFramebuffer *display = new AppleCLCD;
    bool surfacesAttached=false,displayAttached=false;
    bool ready=surfaces && display && surfaces->init() && display->init();
    if(ready){surfacesAttached=surfaces->attach(platform);displayAttached=display->attach(platform);ready=surfacesAttached&&displayAttached;}
    if(ready)ready=surfaces->start(platform)&&display->start(platform);
    if(!ready){
        if(displayAttached)display->detach(platform);if(surfacesAttached)surfaces->detach(platform);
        if(display)display->release();if(surfaces)surfaces->release();
        IOLog("Leo display registration failed; no provider published\n");return;
    }
    surfaces->setName("IOCoreSurfaceRoot");
#if defined(BOARD_CONFIG_EXYNOS3475_J1XLTE)
    surfaces->setProperty("IOS7LabBackend","J1 owned BGRA CPU surface / direct FB RGB565");
    display->setName("IOS7J1FB");display->setProperty("IOS7LabBackend","Samsung J1 DECON direct RGB565 480x800");
    surfaces->registerService();display->registerService();
    IOLog("J1 native display provider published480x800 BGRA row1920 bytes1536000; physicalRGB565 row960 separate; dynamicbudget=%u\n",displayBudget);
#elif defined(BOARD_CONFIG_EXYNOS4210_I9100)
    surfaces->setProperty("IOS7LabBackend","i9100 owned BGRA CPU surface / direct FB RGB565");
    /* iOS6 backboardd finds the main display through an IOServiceFirstMatch
     * notification on {backlight-control:true}, proven by live probes: no
     * provider-class query for the framebuffer is ever issued. Without this
     * property the notification never fires and the display stays closed. */
    display->setName("AppleCLCD");display->setProperty("IOS7LabBackend","Samsung Galaxy S2 FIMD direct RGB565 480x800");
    display->setProperty("backlight-control",kOSBooleanTrue);
    /* Once first-matched, backboardd and prdaily immediately read
     * IODisplayParameters on the display service (live probe evidence).
     * Publish the retail-shaped plist so the discovery chain continues. */
    {
        /* OSUnserializeXML accepts a bare container, not a <plist> wrapper —
         * a wrapper silently parses to NULL and the property never lands. */
        static const char i9100DisplayParametersXML[] =
            "<dict>"
            "<key>brightness</key><dict>"
            "<key>min</key><integer>0</integer>"
            "<key>max</key><integer>255</integer>"
            "<key>value</key><integer>255</integer>"
            "</dict>"
            "<key>linear-brightness</key><dict>"
            "<key>min</key><integer>0</integer>"
            "<key>max</key><integer>65536</integer>"
            "<key>value</key><integer>65536</integer>"
            "</dict>"
            "<key>commit</key><integer>1</integer>"
            /* no <real> in OSUnserializeXML; OSNumber integers carry the
             * same numeric payload for CFNumber readers. */
            "<key>fade</key><dict>"
            "<key>at</key><integer>0</integer>"
            "<key>down-to</key><integer>65</integer>"
            "<key>period</key><integer>60</integer>"
            "<key>up-to</key><integer>100</integer>"
            "</dict>"
            "<key>display</key><dict>"
            "<key>brightness-adjustment</key><integer>1</integer>"
            "</dict>"
            "</dict>";
        OSObject *dp = OSUnserializeXML(i9100DisplayParametersXML);
        if (dp) {
            display->setProperty("IODisplayParameters", dp);
            dp->release();
        } else
            IOLog("i9100 IODisplayParameters XML failed to parse\n");
    }
    /* backboardd name-matches "arm-io" and discovers the display from the
     * device-tree plane underneath. Seat the service under the clcd node so
     * it answers at IODeviceTree:/arm-io/clcd like on real iOS. */
    {
        IORegistryEntry *clcd = IORegistryEntry::fromPath("/arm-io/clcd", gIODTPlane);
        if (clcd) {
            display->attachToParent(clcd, gIODTPlane);
            clcd->release();
        }
    }
    /* QuartzCore display-capability reads observed live after IMF selector
     * sequence: EDID UUID, IOMFBScalingLimits, DisplayPipeStrideReq(uirements),
     * DisplayPipePlaneBaseAlignment, IOMFBMaxSrcPixels — all hit=0 previously.
     * Values mirror the i9100 lab backend's real constraints. */
    {
        static const unsigned char i9edid[16] = { 0x49,0x39,0x31,0x30,0x00,0x00,0x4a,0x31,0x80,0x08,0x01,0xe0,0x03,0x20,0x42,0x10 };
        display->setProperty("EDID UUID", OSData::withBytes(i9edid, sizeof(i9edid)));
        OSDictionary *lim = OSDictionary::withCapacity(4);
        if (lim) {
            lim->setObject("RGBLayer_MinScaleFraction", OSNumber::withNumber(0x3E800000ULL, 32));
            lim->setObject("RGBLayer_MaxScale", OSNumber::withNumber(0x40000000ULL, 32));
            lim->setObject("YUVLayer_MinScaleFraction", OSNumber::withNumber(0x3E800000ULL, 32));
            lim->setObject("YUVLayer_MaxScale", OSNumber::withNumber(0x40000000ULL, 32));
            display->setProperty("IOMFBScalingLimits", lim);
            lim->release();
        }
        OSDictionary *strd = OSDictionary::withCapacity(4);
        if (strd) {
            strd->setObject("StrideLinearHorizontal", OSNumber::withNumber(64ULL, 32));
            strd->setObject("StrideLinearVertical", OSNumber::withNumber(64ULL, 32));
            strd->setObject("StrideTiledHorizontal", OSNumber::withNumber(64ULL, 32));
            strd->setObject("StrideTiledVertical", OSNumber::withNumber(64ULL, 32));
            display->setProperty("DisplayPipeStrideRequirements", strd);
            strd->release();
        }
        display->setProperty("DisplayPipePlaneBaseAlignment", OSNumber::withNumber(64ULL, 32));
        display->setProperty("IOMFBMaxSrcPixels", OSNumber::withNumber(0x200000ULL, 32));
        display->setProperty("IOSurfaceAccelerator", OSNumber::withNumber(1ULL, 32));
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
        display->setProperty("I9100DisplayZeroCopyEnabled",
                             OSNumber::withNumber((uint64_t)ios7i9100_display_zc_enabled(), 32));
        /* Publish backlight architecture properties BEFORE registerService() so
         * backboardd IOServiceFirstMatch sees classic IODisplayParameters contract. */
        display->setProperty("new-backlight-architecture", kOSBooleanFalse);
        display->setProperty("use-AAP", kOSBooleanFalse);
#endif
    }
    surfaces->registerService();display->registerService();
    /* Wave 127A: Spawn one-shot LD9040 panel ID probe & arm async USBCTL brightness worker */
    i9100_hw_probe_init_workers();
    g_i9100_bl_call = thread_call_allocate(i9100_brightness_worker, NULL);
    if (g_i9100_bl_call) {
        g_i9100_bl_pending_val = 0xFFFFFFFFU;
        i9100_panel_brightness_status = 3U;
        thread_call_enter(g_i9100_bl_call);
    }
    /* SpringBoard reads no-sdio-devices + software-behavior off the DT root
     * (lockdownd/mediaserverd read software-behavior off /chosen). Missing
     * no-sdio-devices may make UIKit wait on a WiFi/SDIO bring-up that can
     * never complete — we have no working radio path. Publish them on the
     * registry entries so the rprop probe sees hit=1 without touching SD. */
    {
        /* The rprop probe prints copyName(): SpringBoard queried an entry
         * literally named "samsung,i9100" — find it by name anywhere in the
         * DT plane rather than assuming a path. */
        IORegistryIterator *it = IORegistryIterator::iterateOver(
            gIODTPlane, kIORegistryIterateRecursively);
        if (it) {
            IORegistryEntry *e;
            while ((e = it->getNextObject())) {
                const char *nm = e->getName();
                if (nm && !strcmp(nm, "samsung,i9100")) {
                    /* BISECT: no-sdio-devices withheld — device evidence shows
                     * SpringBoard SIGABRTs immediately after reading it hit=1;
                     * software-behavior removed earlier was NOT the trigger
                     * (crash persisted at same point with key absent). */
                }
            }
            it->release();
        }
        /* /chosen software-behavior also withheld — wrong content is worse
         * than absent (see above). Backlight properties already published above. */
    }
    IOLog("i9100 native display provider published 480x800 BGRA row1920 bytes1536000; dynamicbudget=%u\n",displayBudget);
#else
    surfaces->setProperty("IOS7LabBackend","Leo owned BGRA CPU surface / real MDP RGB565");
    display->setName("IOS7LeoMDP31");display->setProperty("IOS7LabBackend","HTC Leo MDP31/MDDI native RGB565");
    surfaces->registerService();display->registerService();
    IOLog("Leo native display provider published480x800 BGRA row1920 bytes1536000; physicalRGB565 row960 separate; dynamicbudget=%u\n",displayBudget);
#endif
    /* The iOS6 daemon set expects a whole family of always-present services:
     * backboardd verifies system-app clients through AMFI before honoring
     * checkin (EmbeddedPrivilegeDispensation), UserEventAgent waits on
     * AppleKeyStore lock-state broadcasts, keybagd/lockdownd read syscfg,
     * and the display stack looks for scaler/TV-out siblings. Without AMFI
     * the sentinel kills SpringBoard in a SIGTERM respawn loop. Ported from
     * the xnu-S2I9100 stub zoo that cleared entitlement rejections 11-01. */
    i9stub_publish_AppleKeyStore(platform);
    {
        IOService *diag = i9stub_publish_AppleDiagnosticDataAccess(platform);
        if (diag) diag->setProperty("AppleDiagnosticDataSysCfg",
            OSData::withBytes(i9_syscfg, sizeof(i9_syscfg)));
    }
    i9stub_publish_AppleDiagnosticDataAccessReadOnly(platform);
    {
        IOService *scaler = i9stub_publish_AppleM2ScalerCSCDriver(platform);
        if (scaler) {
            /* backboardd matches AppleM2ScalerCSCDriver then reads
             * IOSurfaceAcceleratorCapabilitiesDict before arming vsync/swap;
             * a missing dict makes the accel-create path fail and the display
             * is dropped after IOSurface mapping (observed live). Publish a
             * flat capability dict covering our 480x800 software pipeline. */
            OSDictionary *caps = OSDictionary::withCapacity(10);
            if (caps) {
                static const struct { const char *k; unsigned long long v; } dim[] = {
                    {"IOSurfaceAcceleratorCapabilitiesMinSourceWidth", 16},
                    {"IOSurfaceAcceleratorCapabilitiesMinSourceHeight", 16},
                    {"IOSurfaceAcceleratorCapabilitiesMaxSourceWidth", 2048},
                    {"IOSurfaceAcceleratorCapabilitiesMaxSourceHeight", 2048},
                    {"IOSurfaceAcceleratorCapabilitiesMinDestWidth", 16},
                    {"IOSurfaceAcceleratorCapabilitiesMinDestHeight", 16},
                    {"IOSurfaceAcceleratorCapabilitiesMaxDestWidth", 2048},
                    {"IOSurfaceAcceleratorCapabilitiesMaxDestHeight", 2048},
                };
                for (unsigned i = 0; i < sizeof(dim)/sizeof(dim[0]); i++) {
                    OSNumber *n = OSNumber::withNumber(dim[i].v, 32);
                    if (n) { caps->setObject(dim[i].k, n); n->release(); }
                }
                caps->setObject("IOSurfaceAcceleratorCapabilitiesIdentityCSC", kOSBooleanTrue);
                caps->setObject("IOSurfaceAcceleratorScalerVersion", OSNumber::withNumber(1ULL, 32));
                scaler->setProperty("IOSurfaceAcceleratorCapabilitiesDict", caps);
                caps->release();
            }
        }
    }
    /* AppleRGBOUT stub disabled: on iOS this class is a real display driver,
     * so CA enumerated it as a display candidate and ran the FULL present
     * sequence (SwapBegin sel4 + SwapEnd sel5 + SetGammaTable sel17) on the
     * do-nothing stub — frames went to a fake RGB-out path instead of the
     * physical AppleCLCD. Only one display provider may answer. */
    /* i9stub_publish_AppleRGBOUT(platform); */
#if !defined(BOARD_CONFIG_EXYNOS4210_I9100)
    /* Retain the historical external-output discovery for the other boards. */
    {
        IOService *tv = i9stub_publish_AppleM2TVOut(platform);
        static const unsigned char i9edid[16] = { 0x49,0x39,0x31,0x30,0x00,0x00,0x4a,0x31,0x80,0x08,0x01,0xe0,0x03,0x20,0x42,0x10 };
        if (tv) tv->setProperty("EDID UUID", OSData::withBytes(i9edid, sizeof(i9edid)));
    }
#else
    /* There is no implemented S2 external-output backend. iOS6 opens
     * AppleM2TVOut as an IMF display and queries selectors 7/15/3/4/8;
     * the logging stub fails all five. Sharing the internal panel's EDID
     * also incorrectly advertises a second output with the same identity.
     * Keep unavailable outputs absent instead of inventing their state. */
    IOLog("I9100 external displays disabled: no TV-out/HDMI/DisplayPort backend\n");
#endif
    /* i9stub_publish_AppleWirelessDisplay disabled: fake wireless-display hw makes backboardd poll com.apple.coremedia.wirelessdisplayserver forever */
    i9stub_publish_IOSurfaceAccelerator(platform);
    i9stub_publish_IOAVController(platform);
    i9stub_publish_AppleMobileFileIntegrity(platform);
#if !defined(BOARD_CONFIG_EXYNOS4210_I9100)
    i9_publish_named(platform, "displayport");
    i9_publish_named(platform, "hdmi");
#endif
    i9_publish_macsvc(platform, "wlan", i9_wifimac);
    i9_publish_macsvc(platform, "sdio", i9_wifimac);
    i9_publish_macsvc(platform, "bluetooth", i9_btmac);
    {
        IOAcceleratorES *accel = new IOAcceleratorES;
        if (accel && accel->init() && accel->attach(platform) && accel->start(platform)) {
            /* libGFXShared resolves the GLDriver plugin via
             * /System/Library/Extensions/<IOGLESBundleName>.bundle/ —
             * the iOS6 rootfs ships IMGSGX535GLDriver.bundle only.
             * backboardd queried this property (hit=0) right before
             * abandoning the display object (no vsync arm, no swap). */
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
            unsigned maliGlShim = 0U;
            PE_parse_boot_argn("mali_gl_shim", &maliGlShim, sizeof(maliGlShim));
            if (maliGlShim == 1U) {
                i9100_mali_gl_shim_diag.enabled = 1U;
                i9100_mali_gl_shim_diag.bundle_switched = 1U;
                accel->setProperty("IOGLESBundleName", "I9100MaliGLDriver");
                IOLog("IOS7ACC accelerator attached (mali_gl_shim=1 -> I9100MaliGLDriver)\n");
            } else {
                accel->setProperty("IOGLESBundleName", "IMGSGX535GLDriver");
                IOLog("IOS7ACC accelerator attached\n");
            }
#else
            accel->setProperty("IOGLESBundleName", "IMGSGX535GLDriver");
            IOLog("IOS7ACC accelerator attached\n");
#endif
        } else if (accel) {
            accel->release();
        }
    }
    surfaces->release();display->release();
}
#endif

#endif /* Leo-only hardware backend. */
