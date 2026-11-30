/*
 * Freestanding C99 Mali-400 MP4 v2 <-> Display Zero-Copy dual-fence bridge.
 * XNU -nostdinc safe: no <stddef.h>, no UINT32_MAX, no 64-bit div/mod,
 * max stack frame 96 bytes at -O1.
 */

#include "i9100_mali_display_bridge.h"

#define I9100_MALI_BRIDGE_MAX_POLL_ITERS 1000000U

static struct i9100_mali_display_bridge *g_active_bridge = 0;

static void bridge_zero_slot(struct i9100_mali_bridge_slot *s)
{
    s->surface_id = 0U;
    s->bo_handle = 0U;
    s->phys_addr = 0U;
    s->is_non_cacheable = 0U;
    s->acquire_fence = 0ULL;
    s->release_fence = 0ULL;
    s->in_scanout = 0U;
    s->in_use = 0U;
    s->reserved[0] = 0U;
    s->reserved[1] = 0U;
}

static struct i9100_mali_bo_entry *bridge_find_bo_entry(struct i9100_mali_bo_table *t,
                                                        uint32_t handle)
{
    uint32_t i;

    if (!t || !handle)
        return 0;
    for (i = 0U; i < I9100_MALI_MAX_BOS; i++) {
        if (t->bos[i].in_use && t->bos[i].handle == handle)
            return &t->bos[i];
    }
    return 0;
}

static int bridge_pin_bo(struct i9100_mali_display_bridge *bridge, uint32_t bo_handle)
{
    struct i9100_mali_bo_entry *bo;

    if (bridge->cfg.bo_pin_cb)
        return bridge->cfg.bo_pin_cb(bridge->cfg.cookie, bo_handle);

    bo = bridge_find_bo_entry(bridge->cfg.bo_table, bo_handle);
    if (!bo || bo->user_released || bo->quarantined)
        return I9100_MALI_BRIDGE_ERR_NOT_FOUND;

    bo->ref_count++;
    return I9100_MALI_BRIDGE_OK;
}

static void bridge_unpin_bo(struct i9100_mali_display_bridge *bridge,
                            uint32_t bo_handle,
                            uint32_t surface_id,
                            uint64_t release_fence)
{
    struct i9100_mali_bo_table *t = bridge->cfg.bo_table;
    struct i9100_mali_bo_entry *bo;

    if (bridge->cfg.bo_release_cb) {
        bridge->cfg.bo_release_cb(bridge->cfg.cookie, bo_handle, surface_id, release_fence);
        return;
    }

    if (!t)
        return;

    bo = bridge_find_bo_entry(t, bo_handle);
    if (!bo)
        return;

    if (t->quarantined || bo->quarantined) {
        bo->quarantined = 1U;
        return;
    }

    if (bo->ref_count > 0U)
        bo->ref_count--;

    if (bo->ref_count == 0U && bo->user_released && !bo->quarantined) {
        if (bridge->cfg.vm)
            (void)i9100_mali_vm_unmap_pages(bridge->cfg.vm, bo->gpu_va, bo->page_count);
        bo->in_use = 0U;
        bo->handle = 0U;
        bridge->deferred_bo_frees++;
    }
}

int i9100_mali_bridge_init(struct i9100_mali_display_bridge *bridge,
                           const struct i9100_mali_bridge_config *cfg)
{
    uint32_t i;

    if (!bridge || !cfg || !cfg->bo_table)
        return I9100_MALI_BRIDGE_ERR_INVAL;

    bridge->cfg = *cfg;
    if (bridge->cfg.ticks_per_ms == 0ULL)
        bridge->cfg.ticks_per_ms = 1ULL;

    for (i = 0U; i < I9100_MALI_BRIDGE_MAX_SLOTS; i++)
        bridge_zero_slot(&bridge->slots[i]);

    bridge->last_release_fence = 0ULL;
    bridge->active_scanout_count = 0U;
    bridge->bind_count = 0U;
    bridge->release_count = 0U;
    bridge->deferred_bo_frees = 0U;
    bridge->fence_waits = 0U;
    bridge->fence_timeouts = 0U;
    bridge->invalid_releases = 0U;
    bridge->double_releases = 0U;
    bridge->fault_latched = 0U;
    bridge->initialized = 1U;
    bridge->reserved[0] = 0U;
    bridge->reserved[1] = 0U;

    g_active_bridge = bridge;

    if (bridge->cfg.register_fence_hooks) {
        bridge->cfg.register_fence_hooks(i9100_mali_bridge_wait_fence,
                                         i9100_mali_bridge_is_quarantined,
                                         i9100_mali_bridge_on_display_release);
    }

    return I9100_MALI_BRIDGE_OK;
}

void i9100_mali_bridge_detach(struct i9100_mali_display_bridge *bridge)
{
    if (!bridge)
        return;

    if (bridge->initialized && bridge->cfg.register_fence_hooks)
        bridge->cfg.register_fence_hooks(0, 0, 0);

    if (g_active_bridge == bridge)
        g_active_bridge = 0;

    bridge->initialized = 0U;
}

struct i9100_mali_display_bridge *i9100_mali_bridge_get_active(void)
{
    return g_active_bridge;
}

uint32_t i9100_mali_bridge_find_by_surface(const struct i9100_mali_display_bridge *bridge,
                                           uint32_t surface_id)
{
    uint32_t i;

    if (!bridge || !bridge->initialized || !surface_id)
        return I9100_MALI_BRIDGE_INVALID_SLOT;

    for (i = 0U; i < I9100_MALI_BRIDGE_MAX_SLOTS; i++) {
        if (bridge->slots[i].in_use && bridge->slots[i].surface_id == surface_id)
            return i;
    }
    return I9100_MALI_BRIDGE_INVALID_SLOT;
}

uint32_t i9100_mali_bridge_find_by_bo(const struct i9100_mali_display_bridge *bridge,
                                      uint32_t bo_handle)
{
    uint32_t i;

    if (!bridge || !bridge->initialized || !bo_handle)
        return I9100_MALI_BRIDGE_INVALID_SLOT;

    for (i = 0U; i < I9100_MALI_BRIDGE_MAX_SLOTS; i++) {
        if (bridge->slots[i].in_use &&
            bridge->slots[i].in_scanout &&
            bridge->slots[i].bo_handle == bo_handle) {
            return i;
        }
    }
    return I9100_MALI_BRIDGE_INVALID_SLOT;
}

int i9100_mali_bridge_is_quarantined(void)
{
    const struct i9100_mali_display_bridge *bridge = g_active_bridge;

    if (!bridge || !bridge->initialized || !bridge->cfg.bo_table)
        return 1;
    if (bridge->fault_latched || bridge->cfg.bo_table->quarantined)
        return 1;
    return 0;
}

int i9100_mali_bridge_wait_fence(uint64_t fence_seq, uint32_t timeout_ms)
{
    struct i9100_mali_display_bridge *bridge = g_active_bridge;
    struct i9100_mali_bo_table *t;
    uint64_t start_ticks = 0ULL;
    uint64_t limit_ticks = 0ULL;
    uint32_t iter = 0U;

    if (!bridge || !bridge->initialized || !bridge->cfg.bo_table)
        return -1;

    t = bridge->cfg.bo_table;
    bridge->fence_waits++;

    if (bridge->fault_latched || t->quarantined)
        return -1;

    if (fence_seq == 0ULL)
        return 0;

    if (t->completed_fence >= fence_seq)
        return 0;

    if (bridge->cfg.now_ticks) {
        start_ticks = bridge->cfg.now_ticks(bridge->cfg.cookie);
        limit_ticks = (uint64_t)timeout_ms * bridge->cfg.ticks_per_ms;
    }

    for (;;) {
        if (bridge->fault_latched || t->quarantined)
            return -1;
        if (t->completed_fence >= fence_seq)
            return 0;

        if (bridge->cfg.now_ticks) {
            uint64_t now = bridge->cfg.now_ticks(bridge->cfg.cookie);
            if ((now - start_ticks) >= limit_ticks) {
                bridge->fence_timeouts++;
                return -1;
            }
        } else {
            if (iter >= timeout_ms) {
                bridge->fence_timeouts++;
                return -1;
            }
        }

        if (++iter >= I9100_MALI_BRIDGE_MAX_POLL_ITERS) {
            bridge->fence_timeouts++;
            return -1;
        }

        if (bridge->cfg.yield_cb)
            bridge->cfg.yield_cb(bridge->cfg.cookie);
    }
}

void i9100_mali_bridge_on_display_release(uint32_t surface_id, uint64_t release_fence)
{
    struct i9100_mali_display_bridge *bridge = g_active_bridge;
    uint32_t idx;
    struct i9100_mali_bridge_slot *slot;
    uint32_t bo_handle;

    if (!bridge || !bridge->initialized)
        return;

    if (!surface_id) {
        bridge->invalid_releases++;
        return;
    }

    idx = i9100_mali_bridge_find_by_surface(bridge, surface_id);
    if (idx == I9100_MALI_BRIDGE_INVALID_SLOT) {
        bridge->invalid_releases++;
        return;
    }

    slot = &bridge->slots[idx];
    if (!slot->in_scanout) {
        bridge->double_releases++;
        return;
    }

    bo_handle = slot->bo_handle;
    slot->in_scanout = 0U;
    slot->bo_handle = 0U;
    slot->release_fence = release_fence;
    if (bridge->active_scanout_count > 0U)
        bridge->active_scanout_count--;

    if (release_fence > bridge->last_release_fence)
        bridge->last_release_fence = release_fence;
    bridge->release_count++;

    bridge_unpin_bo(bridge, bo_handle, surface_id, release_fence);
}

int i9100_mali_bridge_bind_scanout(struct i9100_mali_display_bridge *bridge,
                                   uint32_t surface_id,
                                   uint32_t bo_handle,
                                   uint32_t phys_addr,
                                   uint64_t acquire_fence,
                                   uint64_t release_fence,
                                   uint32_t is_non_cacheable)
{
    struct i9100_mali_bo_entry *bo;
    uint32_t idx;
    uint32_t free_idx = I9100_MALI_BRIDGE_INVALID_SLOT;
    uint32_t recycle_idx = I9100_MALI_BRIDGE_INVALID_SLOT;
    uint32_t i;
    int already_pinned = 0;
    int rc;

    if (!bridge || !bridge->initialized || !bridge->cfg.bo_table)
        return I9100_MALI_BRIDGE_ERR_INVAL;
    if (bridge->fault_latched || bridge->cfg.bo_table->quarantined)
        return I9100_MALI_BRIDGE_ERR_QUARANTINED;
    if (!surface_id || !bo_handle || !is_non_cacheable)
        return I9100_MALI_BRIDGE_ERR_INVAL;
    if (!phys_addr || (phys_addr & I9100_MALI_BRIDGE_ALIGN_MASK) != 0U)
        return I9100_MALI_BRIDGE_ERR_ALIGN;
    if (!bridge->cfg.set_surface_zc)
        return I9100_MALI_BRIDGE_ERR_DISPLAY;

    bo = bridge_find_bo_entry(bridge->cfg.bo_table, bo_handle);
    if (!bo || bo->user_released || bo->quarantined)
        return I9100_MALI_BRIDGE_ERR_NOT_FOUND;

    idx = i9100_mali_bridge_find_by_surface(bridge, surface_id);
    if (idx != I9100_MALI_BRIDGE_INVALID_SLOT) {
        if (bridge->slots[idx].in_scanout) {
            if (bridge->slots[idx].bo_handle != bo_handle)
                return I9100_MALI_BRIDGE_ERR_BUSY;
            already_pinned = 1;
        }
    } else {
        for (i = 0U; i < I9100_MALI_BRIDGE_MAX_SLOTS; i++) {
            if (!bridge->slots[i].in_use) {
                free_idx = i;
                break;
            }
            if (!bridge->slots[i].in_scanout && recycle_idx == I9100_MALI_BRIDGE_INVALID_SLOT)
                recycle_idx = i;
        }
        idx = (free_idx != I9100_MALI_BRIDGE_INVALID_SLOT) ? free_idx : recycle_idx;
        if (idx == I9100_MALI_BRIDGE_INVALID_SLOT)
            return I9100_MALI_BRIDGE_ERR_FULL;
    }

    if (!already_pinned) {
        rc = bridge_pin_bo(bridge, bo_handle);
        if (rc != I9100_MALI_BRIDGE_OK)
            return rc;
    }

    if (!bridge->cfg.set_surface_zc(surface_id, phys_addr, acquire_fence,
                                    release_fence, 1U)) {
        if (!already_pinned)
            bridge_unpin_bo(bridge, bo_handle, surface_id, 0ULL);
        return I9100_MALI_BRIDGE_ERR_DISPLAY;
    }

    bridge->slots[idx].surface_id = surface_id;
    bridge->slots[idx].bo_handle = bo_handle;
    bridge->slots[idx].phys_addr = phys_addr;
    bridge->slots[idx].is_non_cacheable = 1U;
    bridge->slots[idx].acquire_fence = acquire_fence;
    bridge->slots[idx].release_fence = release_fence;
    bridge->slots[idx].in_scanout = 1U;
    bridge->slots[idx].in_use = 1U;

    if (!already_pinned)
        bridge->active_scanout_count++;
    bridge->bind_count++;

    return I9100_MALI_BRIDGE_OK;
}

uint32_t i9100_mali_bridge_on_display_quarantine(struct i9100_mali_display_bridge *bridge)
{
    uint32_t drained = 0U;
    uint32_t i;

    if (!bridge || !bridge->initialized)
        return 0U;

    bridge->fault_latched = 1U;

    for (i = 0U; i < I9100_MALI_BRIDGE_MAX_SLOTS; i++) {
        struct i9100_mali_bridge_slot *slot = &bridge->slots[i];
        if (slot->in_use && slot->in_scanout) {
            uint32_t bo_handle = slot->bo_handle;
            uint32_t surface_id = slot->surface_id;
            uint64_t rel_fence = slot->release_fence;

            slot->in_scanout = 0U;
            slot->bo_handle = 0U;
            if (bridge->active_scanout_count > 0U)
                bridge->active_scanout_count--;

            bridge_unpin_bo(bridge, bo_handle, surface_id, rel_fence);
            drained++;
        }
    }

    return drained;
}
