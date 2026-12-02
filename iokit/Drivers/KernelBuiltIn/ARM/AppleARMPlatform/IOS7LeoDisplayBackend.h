#ifndef IOS7_LEO_DISPLAY_BACKEND_H
#define IOS7_LEO_DISPLAY_BACKEND_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Genuine mapped PE backend, no arbitrary physical address argument. */
int ios7leo_display_ready(void);
int ios7leo_display_present(const uint8_t *pixels,uint32_t bytes,uint32_t row,
                           uint32_t format,uint64_t *completed_sequence);
int ios7leo_display_completed(uint64_t sequence);
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
int ios7leo_display_power(uint32_t state);
#if defined(__cplusplus)
extern "C" {
#endif
unsigned ios7i9100_display_zc_enabled(void);
int ios7i9100_display_present_phys(uint32_t phys_addr, uint32_t bytes,
                                   uint32_t stride, uint32_t fmt,
                                   uint64_t *completed_sequence);
void ios7i9100_display_zc_note_fallback(void);
#if defined(__cplusplus)
}
#endif
typedef int (*ios7i9100_mali_fence_wait_fn)(uint64_t fence_seq, uint32_t timeout_ms);
typedef int (*ios7i9100_mali_quarantine_fn)(void);
typedef void (*ios7i9100_display_release_fn)(uint32_t surface_id, uint64_t release_fence);
void ios7i9100_display_register_fence_hooks(ios7i9100_mali_fence_wait_fn wait_fn,
                                            ios7i9100_mali_quarantine_fn quarantined_fn,
                                            ios7i9100_display_release_fn release_fn);
int ios7i9100_display_set_surface_zc(uint32_t surface_id, uint32_t phys_addr,
                                     uint64_t acquire_fence, uint64_t release_fence,
                                     uint32_t is_non_cacheable);
#endif
#ifdef __cplusplus
}
#endif
#endif
