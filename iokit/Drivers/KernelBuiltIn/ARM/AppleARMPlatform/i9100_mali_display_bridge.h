#ifndef I9100_MALI_DISPLAY_BRIDGE_H
#define I9100_MALI_DISPLAY_BRIDGE_H

#include <stdint.h>
#include "i9100_mali_v2.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Freestanding XNU -nostdinc-safe C99 glue module connecting Mali-400 MP4 v2
 * (i9100_mali_v2.h BO table / fence / quarantine) to Display Zero-Copy
 * (IOS7LeoDisplayBackend.h ios7i9100_display_register_fence_hooks /
 *  ios7i9100_display_set_surface_zc).
 */

#define I9100_MALI_BRIDGE_MAX_SLOTS          8U
#define I9100_MALI_BRIDGE_ALIGN_MASK         63U
#define I9100_MALI_BRIDGE_INVALID_SLOT       0xFFFFFFFFu
#define I9100_MALI_BRIDGE_DEFAULT_TIMEOUT_MS 50U

enum {
    I9100_MALI_BRIDGE_OK              = 0,
    I9100_MALI_BRIDGE_ERR_INVAL       = -1,
    I9100_MALI_BRIDGE_ERR_QUARANTINED = -2,
    I9100_MALI_BRIDGE_ERR_NOT_FOUND   = -3,
    I9100_MALI_BRIDGE_ERR_ALIGN       = -4,
    I9100_MALI_BRIDGE_ERR_FULL        = -5,
    I9100_MALI_BRIDGE_ERR_BUSY        = -6,
    I9100_MALI_BRIDGE_ERR_DISPLAY     = -7,
    I9100_MALI_BRIDGE_ERR_TIMEOUT     = -8
};

typedef int  (*i9100_mali_bridge_fence_wait_fn)(uint64_t fence_seq, uint32_t timeout_ms);
typedef int  (*i9100_mali_bridge_quarantine_fn)(void);
typedef void (*i9100_mali_bridge_display_release_fn)(uint32_t surface_id, uint64_t release_fence);

typedef void (*i9100_mali_bridge_register_hooks_fn)(
    i9100_mali_bridge_fence_wait_fn wait_fn,
    i9100_mali_bridge_quarantine_fn quarantined_fn,
    i9100_mali_bridge_display_release_fn release_fn);

typedef int (*i9100_mali_bridge_set_surface_zc_fn)(
    uint32_t surface_id,
    uint32_t phys_addr,
    uint64_t acquire_fence,
    uint64_t release_fence,
    uint32_t is_non_cacheable);

typedef uint64_t (*i9100_mali_bridge_timebase_fn)(void *cookie);
typedef void (*i9100_mali_bridge_yield_fn)(void *cookie);
typedef int  (*i9100_mali_bridge_bo_pin_fn)(void *cookie, uint32_t bo_handle);
typedef void (*i9100_mali_bridge_bo_release_fn)(void *cookie,
                                                uint32_t bo_handle,
                                                uint32_t surface_id,
                                                uint64_t release_fence);

struct i9100_mali_bridge_slot {
    uint32_t surface_id;
    uint32_t bo_handle;
    uint32_t phys_addr;
    uint32_t is_non_cacheable;
    uint64_t acquire_fence;
    uint64_t release_fence;
    uint8_t  in_scanout;
    uint8_t  in_use;
    uint8_t  reserved[2];
};

struct i9100_mali_bridge_config {
    struct i9100_mali_bo_table          *bo_table;
    struct i9100_mali_vm                *vm;
    void                                *cookie;
    i9100_mali_bridge_timebase_fn        now_ticks;
    uint64_t                             ticks_per_ms;
    i9100_mali_bridge_yield_fn           yield_cb;
    i9100_mali_bridge_set_surface_zc_fn  set_surface_zc;
    i9100_mali_bridge_register_hooks_fn  register_fence_hooks;
    i9100_mali_bridge_bo_pin_fn          bo_pin_cb;
    i9100_mali_bridge_bo_release_fn      bo_release_cb;
};

struct i9100_mali_display_bridge {
    struct i9100_mali_bridge_config cfg;
    struct i9100_mali_bridge_slot   slots[I9100_MALI_BRIDGE_MAX_SLOTS];
    uint64_t last_release_fence;
    uint32_t active_scanout_count;
    uint32_t bind_count;
    uint32_t release_count;
    uint32_t deferred_bo_frees;
    uint32_t fence_waits;
    uint32_t fence_timeouts;
    uint32_t invalid_releases;
    uint32_t double_releases;
    uint8_t  fault_latched;
    uint8_t  initialized;
    uint8_t  reserved[2];
};

int  i9100_mali_bridge_init(struct i9100_mali_display_bridge *bridge,
                            const struct i9100_mali_bridge_config *cfg);
void i9100_mali_bridge_detach(struct i9100_mali_display_bridge *bridge);
struct i9100_mali_display_bridge *i9100_mali_bridge_get_active(void);

int i9100_mali_bridge_bind_scanout(struct i9100_mali_display_bridge *bridge,
                                   uint32_t surface_id,
                                   uint32_t bo_handle,
                                   uint32_t phys_addr,
                                   uint64_t acquire_fence,
                                   uint64_t release_fence,
                                   uint32_t is_non_cacheable);

uint32_t i9100_mali_bridge_on_display_quarantine(struct i9100_mali_display_bridge *bridge);

int  i9100_mali_bridge_wait_fence(uint64_t fence_seq, uint32_t timeout_ms);
int  i9100_mali_bridge_is_quarantined(void);
void i9100_mali_bridge_on_display_release(uint32_t surface_id, uint64_t release_fence);

uint32_t i9100_mali_bridge_find_by_surface(const struct i9100_mali_display_bridge *bridge,
                                           uint32_t surface_id);
uint32_t i9100_mali_bridge_find_by_bo(const struct i9100_mali_display_bridge *bridge,
                                      uint32_t bo_handle);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_DISPLAY_BRIDGE_H */
