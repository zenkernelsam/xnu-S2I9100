/*
 * i9100_mali_watchdog.c
 *
 * AppCompat #3: Mali-400 MP4 (Utgard) GP/PP Bounded Watchdog,
 * MMU Page-Fault Decoder & Rogue-Context Quarantine, and
 * FIMD FB0/FB1 Tear-Free Flip Fence + Safe-Copy Auto-Degrade.
 *
 * Pure freestanding C99 (-nostdinc safe, VFP=0, N_UNDF=0, nm -u empty).
 */

#include "i9100_mali_watchdog.h"

/* =========================================================================
 * Internal Helpers (Zero libc calls, Zero division/modulo)
 * ========================================================================= */

static void wd_zero_bytes(void *dst, mali_wd_u32_t len)
{
    volatile mali_wd_u8_t *p = (volatile mali_wd_u8_t *)dst;
    mali_wd_u32_t i;

    for (i = 0U; i < len; i++) {
        p[i] = 0U;
    }
}

static void wd_delay(const struct i9100_mali_watchdog *wd, mali_wd_u32_t us)
{
    if (wd->io.delay_us != (void *)0) {
        wd->io.delay_us(wd->io.cookie, us);
    }
}

static void wd_barrier(const struct i9100_mali_watchdog *wd)
{
    if (wd->io.barrier != (void *)0) {
        wd->io.barrier(wd->io.cookie);
    }
}

static mali_wd_u32_t wd_read32(const struct i9100_mali_watchdog *wd,
                               mali_wd_u32_t offset)
{
    return wd->io.read32(wd->io.cookie, offset);
}

static void wd_write32(const struct i9100_mali_watchdog *wd,
                       mali_wd_u32_t offset,
                       mali_wd_u32_t value)
{
    wd->io.write32(wd->io.cookie, offset, value);
}

static mali_wd_s32_t wd_poll_bits(const struct i9100_mali_watchdog *wd,
                                  mali_wd_u32_t offset,
                                  mali_wd_u32_t mask,
                                  mali_wd_u32_t expected,
                                  mali_wd_u32_t attempts)
{
    mali_wd_u32_t n;

    for (n = 0U; n < attempts; n++) {
        if ((wd_read32(wd, offset) & mask) == expected) {
            return 1;
        }
        wd_delay(wd, 10U);
    }
    return 0;
}

static struct i9100_mali_ctx_slot *wd_find_ctx(struct i9100_mali_watchdog *wd,
                                               mali_wd_u32_t ctx_id)
{
    mali_wd_u32_t i;

    for (i = 0U; i < I9100_MALI_WD_MAX_CTXS; i++) {
        if (wd->ctxs[i].in_use != 0U && wd->ctxs[i].ctx_id == ctx_id) {
            return &wd->ctxs[i];
        }
    }
    return (struct i9100_mali_ctx_slot *)0;
}

static const struct i9100_mali_ctx_slot *wd_find_ctx_const(
    const struct i9100_mali_watchdog *wd,
    mali_wd_u32_t ctx_id)
{
    mali_wd_u32_t i;

    for (i = 0U; i < I9100_MALI_WD_MAX_CTXS; i++) {
        if (wd->ctxs[i].in_use != 0U && wd->ctxs[i].ctx_id == ctx_id) {
            return &wd->ctxs[i];
        }
    }
    return (const struct i9100_mali_ctx_slot *)0;
}

static struct i9100_mali_ctx_slot *wd_get_or_alloc_ctx(
    struct i9100_mali_watchdog *wd,
    mali_wd_u32_t ctx_id)
{
    struct i9100_mali_ctx_slot *slot;
    mali_wd_u32_t i;

    slot = wd_find_ctx(wd, ctx_id);
    if (slot != (struct i9100_mali_ctx_slot *)0) {
        return slot;
    }

    for (i = 0U; i < I9100_MALI_WD_MAX_CTXS; i++) {
        if (wd->ctxs[i].in_use == 0U) {
            wd_zero_bytes(&wd->ctxs[i], (mali_wd_u32_t)sizeof(wd->ctxs[i]));
            wd->ctxs[i].in_use = 1U;
            wd->ctxs[i].ctx_id = ctx_id;
            return &wd->ctxs[i];
        }
    }
    return (struct i9100_mali_ctx_slot *)0;
}

static mali_wd_u32_t wd_record_ctx_fault(struct i9100_mali_watchdog *wd,
                                         mali_wd_u32_t ctx_id)
{
    struct i9100_mali_ctx_slot *slot;

    slot = wd_get_or_alloc_ctx(wd, ctx_id);
    if (slot == (struct i9100_mali_ctx_slot *)0) {
        return 0U;
    }

    slot->consecutive_faults++;
    slot->total_faults++;

    if (slot->quarantined == 0U &&
        slot->consecutive_faults >= wd->cfg.max_ctx_faults) {
        slot->quarantined = 1U;
        wd->stats.contexts_quarantined++;
        return 1U;
    }
    return slot->quarantined;
}

static void wd_record_ctx_clean(struct i9100_mali_watchdog *wd,
                                mali_wd_u32_t ctx_id)
{
    struct i9100_mali_ctx_slot *slot;

    slot = wd_get_or_alloc_ctx(wd, ctx_id);
    if (slot != (struct i9100_mali_ctx_slot *)0) {
        slot->consecutive_faults = 0U;
        slot->total_clean_jobs++;
    }
}

static void wd_push_fault_record(struct i9100_mali_watchdog *wd,
                                 const struct i9100_mali_mmu_fault_record *rec)
{
    mali_wd_u32_t idx;

    idx = wd->fault_ring_head & I9100_MALI_WD_FAULT_RING_MASK;
    wd->fault_ring[idx] = *rec;
    wd->fault_ring_head = (wd->fault_ring_head + 1U) & I9100_MALI_WD_FAULT_RING_MASK;
    if (wd->fault_ring_count < I9100_MALI_WD_FAULT_RING_SIZE) {
        wd->fault_ring_count++;
    }
    wd->stats.total_mmu_faults++;
}

/* =========================================================================
 * Hardware Reset & MMU Recovery Sequences
 * ========================================================================= */

static void wd_l2_flush(struct i9100_mali_watchdog *wd)
{
    wd_write32(wd, I9100_MALI_WD_L2_COMMAND, I9100_MALI_WD_L2_CLEAR_ALL);
    wd_barrier(wd);
    (void)wd_poll_bits(wd, I9100_MALI_WD_L2_STATUS, 1U, 0U, wd->cfg.reset_poll_limit);
}

static void wd_mmu_zap_and_clear(struct i9100_mali_watchdog *wd,
                                 mali_wd_u32_t core_idx,
                                 mali_wd_u32_t is_fault_recovery)
{
    mali_wd_u32_t base = I9100_MALI_WD_MMU_BASE(core_idx);
    mali_wd_u32_t st;

    wd_write32(wd, base + I9100_MALI_WD_MMU_INT_MASK, 0U);
    wd_write32(wd, base + I9100_MALI_WD_MMU_INT_CLEAR, I9100_MALI_WD_MMU_INT_ALL);

    if (is_fault_recovery != 0U && wd->cfg.safe_empty_pd_pa != 0U) {
        wd_write32(wd, base + I9100_MALI_WD_MMU_DTE_ADDR, wd->cfg.safe_empty_pd_pa);
    }

    wd_write32(wd, base + I9100_MALI_WD_MMU_COMMAND, I9100_MALI_WD_MMU_CMD_ZAP_CACHE);
    wd->stats.mmu_zaps++;

    if (is_fault_recovery != 0U) {
        wd_write32(wd, base + I9100_MALI_WD_MMU_COMMAND,
                   I9100_MALI_WD_MMU_CMD_FAULT_DONE);
        st = wd_read32(wd, base + I9100_MALI_WD_MMU_STATUS);
        if ((st & I9100_MALI_WD_MMU_STAT_STALL) != 0U) {
            wd_write32(wd, base + I9100_MALI_WD_MMU_COMMAND,
                       I9100_MALI_WD_MMU_CMD_DISABLE_STALL);
        }
    }

    wd_barrier(wd);
    wd_write32(wd, base + I9100_MALI_WD_MMU_INT_CLEAR, I9100_MALI_WD_MMU_INT_ALL);
    wd_write32(wd, base + I9100_MALI_WD_MMU_INT_MASK, I9100_MALI_WD_MMU_INT_ALL);
}

static mali_wd_s32_t wd_reset_gp(struct i9100_mali_watchdog *wd)
{
    mali_wd_s32_t ok;

    wd_write32(wd, I9100_MALI_WD_GP_INT_MASK, 0U);
    wd_write32(wd, I9100_MALI_WD_GP_INT_CLEAR, 0xFFFFFFFFU);
    wd_barrier(wd);

    /* Prefer Utgard GP soft-reset first */
    wd_write32(wd, I9100_MALI_WD_GP_CMD, I9100_MALI_WD_GP_CMD_SOFT_RESET);
    wd->stats.soft_resets++;
    ok = wd_poll_bits(wd,
                      I9100_MALI_WD_GP_INT_RAWSTAT,
                      I9100_MALI_WD_GP_IRQ_RESET_DONE,
                      I9100_MALI_WD_GP_IRQ_RESET_DONE,
                      wd->cfg.reset_poll_limit);
    if (ok == 0) {
        /* Fallback to hard reset */
        wd_write32(wd, I9100_MALI_WD_GP_CMD, I9100_MALI_WD_GP_CMD_RESET);
        wd->stats.hard_reset_fallbacks++;
        ok = wd_poll_bits(wd,
                          I9100_MALI_WD_GP_INT_RAWSTAT,
                          I9100_MALI_WD_GP_IRQ_RESET_DONE,
                          I9100_MALI_WD_GP_IRQ_RESET_DONE,
                          wd->cfg.reset_poll_limit);
    }

    wd_write32(wd, I9100_MALI_WD_GP_INT_CLEAR, 0xFFFFFFFFU);
    wd_write32(wd, I9100_MALI_WD_GP_INT_MASK, I9100_MALI_WD_GP_IRQ_MASK_DEFAULT);
    wd_barrier(wd);

    if (ok == 0) {
        wd->stats.reset_failures++;
        return I9100_MALI_WD_ERR_RESET_TIMEOUT;
    }
    return I9100_MALI_WD_OK;
}

static mali_wd_s32_t wd_reset_pp(struct i9100_mali_watchdog *wd,
                                 mali_wd_u32_t pp_idx)
{
    mali_wd_u32_t base = I9100_MALI_WD_PP_BASE(pp_idx);
    mali_wd_s32_t ok;

    wd_write32(wd, base + I9100_MALI_WD_PP_INT_MASK, 0U);
    wd_write32(wd, base + I9100_MALI_WD_PP_INT_CLEAR, 0xFFFFFFFFU);
    wd_barrier(wd);

    /* Prefer Utgard PP soft-reset first */
    wd_write32(wd, base + I9100_MALI_WD_PP_CTRL, I9100_MALI_WD_PP_CTRL_SOFT_RESET);
    wd->stats.soft_resets++;
    ok = wd_poll_bits(wd,
                      base + I9100_MALI_WD_PP_INT_RAWSTAT,
                      I9100_MALI_WD_PP_IRQ_RESET_DONE,
                      I9100_MALI_WD_PP_IRQ_RESET_DONE,
                      wd->cfg.reset_poll_limit);
    if (ok == 0) {
        /* Fallback to force-reset */
        wd_write32(wd, base + I9100_MALI_WD_PP_CTRL, I9100_MALI_WD_PP_CTRL_FORCE_RESET);
        wd->stats.hard_reset_fallbacks++;
        ok = wd_poll_bits(wd,
                          base + I9100_MALI_WD_PP_INT_RAWSTAT,
                          I9100_MALI_WD_PP_IRQ_RESET_DONE,
                          I9100_MALI_WD_PP_IRQ_RESET_DONE,
                          wd->cfg.reset_poll_limit);
    }

    wd_write32(wd, base + I9100_MALI_WD_PP_INT_CLEAR, 0xFFFFFFFFU);
    wd_write32(wd, base + I9100_MALI_WD_PP_INT_MASK, I9100_MALI_WD_PP_IRQ_MASK_DEFAULT);
    wd_barrier(wd);

    if (ok == 0) {
        wd->stats.reset_failures++;
        return I9100_MALI_WD_ERR_RESET_TIMEOUT;
    }
    return I9100_MALI_WD_OK;
}

/* =========================================================================
 * FIMD Flip Fence Helpers
 * ========================================================================= */

static void wd_flip_suppress_and_degrade(struct i9100_mali_watchdog *wd)
{
    if (wd->flip.flip_pending != 0U) {
        wd->flip.flips_suppressed++;
        wd->flip.flip_pending = 0U;
    }
    /* Keep scanout_fb_idx pinned to last known-good buffer */
    wd->flip.clean_frame_streak = 0U;
    if (wd->flip.safe_copy_degraded == 0U) {
        wd->flip.safe_copy_degraded = 1U;
        wd->flip.degrade_transitions++;
    }
}

static mali_wd_u32_t wd_verify_wb0_ready(const struct i9100_mali_watchdog *wd)
{
    mali_wd_u32_t pp_mask = wd->job.core_mask & I9100_MALI_WD_MASK_ALL_PP;
    mali_wd_u32_t expected_va;
    mali_wd_u32_t pp;

    if (pp_mask == 0U) {
        /* GP-only job has no PP WB[0] output to flip */
        return 0U;
    }

    expected_va = wd->cfg.fb_va[wd->job.target_fb_idx & 1U];

    for (pp = 0U; pp < I9100_MALI_WD_NUM_PP; pp++) {
        mali_wd_u32_t bit = (1U << (pp + 1U));
        if ((pp_mask & bit) != 0U) {
            mali_wd_u32_t base = I9100_MALI_WD_PP_BASE(pp);
            mali_wd_u32_t wb_type = wd_read32(wd, base + I9100_MALI_WD_PP_WB0_TYPE);
            mali_wd_u32_t wb_addr = wd_read32(wd, base + I9100_MALI_WD_PP_WB0_ADDR);
            if ((wb_type & 0xFFU) != I9100_MALI_WD_PP_WB0_TYPE_COLOR) {
                return 0U;
            }
            if (wb_addr != expected_va) {
                return 0U;
            }
        }
    }
    return 1U;
}

static mali_wd_u32_t wd_flip_on_clean_frame(struct i9100_mali_watchdog *wd)
{
    mali_wd_u32_t wb_ok;

    if (wd->flip.flip_pending == 0U) {
        return 0U;
    }

    wb_ok = wd_verify_wb0_ready(wd);
    wd->job.wb0_verified = wb_ok;
    wd->flip.flip_pending = 0U;

    if (wb_ok == 0U) {
        wd->flip.flips_suppressed++;
        wd->flip.clean_frame_streak = 0U;
        if (wd->flip.safe_copy_degraded == 0U) {
            wd->flip.safe_copy_degraded = 1U;
            wd->flip.degrade_transitions++;
        }
        return 0U;
    }

    if (wd->flip.safe_copy_degraded != 0U) {
        wd->flip.clean_frame_streak++;
        if (wd->flip.clean_frame_streak >= wd->flip.heal_threshold) {
            wd->flip.safe_copy_degraded = 0U;
            wd->flip.clean_frame_streak = 0U;
            wd->flip.heal_transitions++;
            wd->flip.scanout_fb_idx = wd->flip.pending_fb_idx & 1U;
            wd->flip.flips_committed++;
            return 1U;
        }
        /* Still healing: caller uses safe-copy path until N clean frames pass */
        return 0U;
    }

    /* Normal zero-copy tear-free ping-pong flip */
    wd->flip.scanout_fb_idx = wd->flip.pending_fb_idx & 1U;
    wd->flip.flips_committed++;
    return 1U;
}

/* =========================================================================
 * Public API Implementation
 * ========================================================================= */

mali_wd_s32_t i9100_mali_wd_init(struct i9100_mali_watchdog *wd,
                                 const struct i9100_mali_wd_io *io,
                                 const struct i9100_mali_wd_config *cfg)
{
    if (wd == (struct i9100_mali_watchdog *)0 ||
        io == (const struct i9100_mali_wd_io *)0 ||
        io->read32 == (void *)0 ||
        io->write32 == (void *)0) {
        return I9100_MALI_WD_ERR_INVAL;
    }

    wd_zero_bytes(wd, (mali_wd_u32_t)sizeof(*wd));
    wd->io = *io;

    if (cfg != (const struct i9100_mali_wd_config *)0) {
        wd->cfg = *cfg;
    }

    if (wd->cfg.timeout_ticks == 0ULL) {
        wd->cfg.timeout_ticks = I9100_MALI_WD_DEFAULT_TIMEOUT_TICKS;
    }
    if (wd->cfg.max_ctx_faults == 0U) {
        wd->cfg.max_ctx_faults = I9100_MALI_WD_DEFAULT_MAX_CTX_FAULTS;
    }
    if (wd->cfg.heal_clean_frames == 0U) {
        wd->cfg.heal_clean_frames = I9100_MALI_WD_DEFAULT_HEAL_FRAMES;
    }
    if (wd->cfg.reset_poll_limit == 0U) {
        wd->cfg.reset_poll_limit = I9100_MALI_WD_DEFAULT_RESET_POLLS;
    }
    if (wd->cfg.fb_va[0] == 0U) {
        wd->cfg.fb_va[0] = I9100_MALI_WD_FB0_VA;
    }
    if (wd->cfg.fb_va[1] == 0U) {
        wd->cfg.fb_va[1] = I9100_MALI_WD_FB1_VA;
    }

    wd->flip.scanout_fb_idx = 0U;
    wd->flip.pending_fb_idx = 0U;
    wd->flip.heal_threshold = wd->cfg.heal_clean_frames;
    wd->initialized = 1U;

    return I9100_MALI_WD_OK;
}

void i9100_mali_wd_decode_mmu_fault(mali_wd_u32_t core_idx,
                                    mali_wd_u32_t raw_status,
                                    mali_wd_u32_t raw_intstat,
                                    mali_wd_u32_t fault_va,
                                    mali_wd_u32_t ctx_id,
                                    mali_wd_u32_t job_id,
                                    struct i9100_mali_mmu_fault_record *out)
{
    if (out == (struct i9100_mali_mmu_fault_record *)0) {
        return;
    }

    wd_zero_bytes(out, (mali_wd_u32_t)sizeof(*out));
    if (core_idx < I9100_MALI_WD_NUM_CORES) {
        out->core_mask = (1U << core_idx);
        out->primary_core = core_idx;
    }
    out->fault_va       = fault_va;
    out->raw_status     = raw_status;
    out->raw_intstat    = raw_intstat;
    out->ctx_id         = ctx_id;
    out->job_id         = job_id;
    out->paging_active  = (mali_wd_u8_t)((raw_status & I9100_MALI_WD_MMU_STAT_PAGING) != 0U ? 1U : 0U);
    out->fault_active   = (mali_wd_u8_t)((raw_status & I9100_MALI_WD_MMU_STAT_FAULT) != 0U ? 1U : 0U);
    out->stall_active   = (mali_wd_u8_t)((raw_status & I9100_MALI_WD_MMU_STAT_STALL) != 0U ? 1U : 0U);
    out->is_write_fault = (mali_wd_u8_t)((raw_status & I9100_MALI_WD_MMU_STAT_IS_WRITE) != 0U ? 1U : 0U);
    out->bus_error      = (mali_wd_u8_t)((raw_intstat & I9100_MALI_WD_MMU_INT_BUS_ERROR) != 0U ? 1U : 0U);
    out->bus_id         = (mali_wd_u8_t)((raw_status >> I9100_MALI_WD_MMU_STAT_BUS_SHIFT) &
                                         I9100_MALI_WD_MMU_STAT_BUS_MASK);
}

mali_wd_s32_t i9100_mali_wd_reset_cores(struct i9100_mali_watchdog *wd,
                                        mali_wd_u32_t core_mask)
{
    mali_wd_s32_t rc = I9100_MALI_WD_OK;
    mali_wd_u32_t pp;

    if (wd == (struct i9100_mali_watchdog *)0 || wd->initialized == 0U) {
        return I9100_MALI_WD_ERR_INVAL;
    }
    core_mask &= I9100_MALI_WD_MASK_ALL_CORES;
    if (core_mask == 0U) {
        return I9100_MALI_WD_ERR_INVAL;
    }

    if ((core_mask & I9100_MALI_WD_MASK_GP) != 0U) {
        if (wd_reset_gp(wd) != I9100_MALI_WD_OK) {
            rc = I9100_MALI_WD_ERR_RESET_TIMEOUT;
        }
        wd_mmu_zap_and_clear(wd, I9100_MALI_WD_CORE_GP, 0U);
    }

    for (pp = 0U; pp < I9100_MALI_WD_NUM_PP; pp++) {
        mali_wd_u32_t bit = (1U << (pp + 1U));
        if ((core_mask & bit) != 0U) {
            if (wd_reset_pp(wd, pp) != I9100_MALI_WD_OK) {
                rc = I9100_MALI_WD_ERR_RESET_TIMEOUT;
            }
            wd_mmu_zap_and_clear(wd, pp + 1U, 0U);
        }
    }

    wd_l2_flush(wd);
    return rc;
}

mali_wd_s32_t i9100_mali_wd_job_begin(struct i9100_mali_watchdog *wd,
                                      mali_wd_u32_t job_id,
                                      mali_wd_u32_t ctx_id,
                                      mali_wd_u32_t core_mask,
                                      mali_wd_u32_t target_fb_idx,
                                      mali_wd_u64_t now_tick)
{
    struct i9100_mali_ctx_slot *slot;

    if (wd == (struct i9100_mali_watchdog *)0 || wd->initialized == 0U) {
        return I9100_MALI_WD_ERR_INVAL;
    }
    if ((core_mask == 0U) || ((core_mask & ~I9100_MALI_WD_MASK_ALL_CORES) != 0U)) {
        return I9100_MALI_WD_ERR_INVAL;
    }
    if (target_fb_idx > 1U) {
        return I9100_MALI_WD_ERR_INVAL;
    }
    if (wd->job.active != 0U) {
        return I9100_MALI_WD_ERR_BUSY;
    }

    slot = wd_get_or_alloc_ctx(wd, ctx_id);
    if (slot == (struct i9100_mali_ctx_slot *)0) {
        return I9100_MALI_WD_ERR_CTX_FULL;
    }
    if (slot->quarantined != 0U) {
        wd->stats.jobs_rejected_quarantine++;
        return I9100_MALI_WD_ERR_CTX_QUARANTINED;
    }

    wd->job.active         = 1U;
    wd->job.job_id         = job_id;
    wd->job.ctx_id         = ctx_id;
    wd->job.core_mask      = core_mask;
    wd->job.completed_mask = 0U;
    wd->job.target_fb_idx  = target_fb_idx;
    wd->job.last_faulted   = 0U;
    wd->job.wb0_verified   = 0U;
    wd->job.start_tick     = now_tick;
    wd->job.deadline_tick  = now_tick + wd->cfg.timeout_ticks;

    wd->flip.pending_fb_idx = target_fb_idx;
    wd->flip.flip_pending   = ((core_mask & I9100_MALI_WD_MASK_ALL_PP) != 0U) ? 1U : 0U;

    wd->stats.jobs_submitted++;
    return I9100_MALI_WD_OK;
}

mali_wd_s32_t i9100_mali_wd_poll(struct i9100_mali_watchdog *wd,
                                 mali_wd_u64_t now_tick,
                                 struct i9100_mali_wd_poll_result *out_res)
{
    mali_wd_u32_t c;
    mali_wd_u32_t fault_mask = 0U;
    mali_wd_u32_t err_mask = 0U;
    mali_wd_u32_t first_fault_core = I9100_MALI_WD_NUM_CORES;
    struct i9100_mali_mmu_fault_record rec;
    struct i9100_mali_wd_poll_result res;
    mali_wd_s32_t reset_rc;

    if (wd == (struct i9100_mali_watchdog *)0 || wd->initialized == 0U) {
        return I9100_MALI_WD_ERR_INVAL;
    }

    wd_zero_bytes(&res, (mali_wd_u32_t)sizeof(res));
    res.scanout_fb_idx     = wd->flip.scanout_fb_idx;
    res.safe_copy_degraded = wd->flip.safe_copy_degraded;

    /* Idle fast-path: zero MMIO traffic so champion boot is never touched */
    if (wd->job.active == 0U) {
        res.event = I9100_MALI_WD_EVT_IDLE;
        if (out_res != (struct i9100_mali_wd_poll_result *)0) {
            *out_res = res;
        }
        return I9100_MALI_WD_OK;
    }

    /* 1. Scan all active core MMUs for page faults or read bus errors */
    wd_zero_bytes(&rec, (mali_wd_u32_t)sizeof(rec));
    for (c = 0U; c < I9100_MALI_WD_NUM_CORES; c++) {
        mali_wd_u32_t bit = (1U << c);
        if ((wd->job.core_mask & bit) != 0U) {
            mali_wd_u32_t mmu_base = I9100_MALI_WD_MMU_BASE(c);
            mali_wd_u32_t mmu_st   = wd_read32(wd, mmu_base + I9100_MALI_WD_MMU_STATUS);
            mali_wd_u32_t mmu_irq  = wd_read32(wd, mmu_base + I9100_MALI_WD_MMU_INT_RAWSTAT);
            if (((mmu_st & I9100_MALI_WD_MMU_STAT_FAULT) != 0U) ||
                ((mmu_irq & I9100_MALI_WD_MMU_INT_ALL) != 0U)) {
                fault_mask |= bit;
                if (first_fault_core == I9100_MALI_WD_NUM_CORES) {
                    mali_wd_u32_t fva = wd_read32(wd, mmu_base + I9100_MALI_WD_MMU_PAGE_FAULT_ADDR);
                    first_fault_core = c;
                    i9100_mali_wd_decode_mmu_fault(c, mmu_st, mmu_irq, fva,
                                                   wd->job.ctx_id, wd->job.job_id, &rec);
                }
            }
        }
    }

    if (fault_mask != 0U) {
        rec.core_mask = fault_mask;
        wd_push_fault_record(wd, &rec);

        /* Reset all active job cores, then recover faulting MMUs */
        reset_rc = i9100_mali_wd_reset_cores(wd, wd->job.core_mask);
        for (c = 0U; c < I9100_MALI_WD_NUM_CORES; c++) {
            if ((fault_mask & (1U << c)) != 0U) {
                wd_mmu_zap_and_clear(wd, c, 1U);
            }
        }
        wd_l2_flush(wd);

        res.ctx_quarantined = wd_record_ctx_fault(wd, wd->job.ctx_id);
        wd_flip_suppress_and_degrade(wd);

        wd->job.active       = 0U;
        wd->job.last_faulted = 1U;

        res.event              = (reset_rc == I9100_MALI_WD_OK)
                                 ? I9100_MALI_WD_EVT_MMU_FAULT
                                 : I9100_MALI_WD_EVT_RESET_FAILED;
        res.fault_core_mask    = fault_mask;
        res.hung_core_mask     = fault_mask;
        res.flip_allowed       = 0U;
        res.scanout_fb_idx     = wd->flip.scanout_fb_idx;
        res.safe_copy_degraded = wd->flip.safe_copy_degraded;

        if (out_res != (struct i9100_mali_wd_poll_result *)0) {
            *out_res = res;
        }
        return reset_rc;
    }

    /* 2. Inspect GP and PP0..PP3 IRQ rawstat for errors and completions */
    if ((wd->job.core_mask & I9100_MALI_WD_MASK_GP) != 0U &&
        (wd->job.completed_mask & I9100_MALI_WD_MASK_GP) == 0U) {
        mali_wd_u32_t gp_irq = wd_read32(wd, I9100_MALI_WD_GP_INT_RAWSTAT);
        if ((gp_irq & I9100_MALI_WD_GP_IRQ_ERR_MASK) != 0U) {
            err_mask |= I9100_MALI_WD_MASK_GP;
        } else if ((gp_irq & I9100_MALI_WD_GP_IRQ_DONE_MASK) == I9100_MALI_WD_GP_IRQ_DONE_MASK) {
            wd->job.completed_mask |= I9100_MALI_WD_MASK_GP;
        }
    }

    for (c = 0U; c < I9100_MALI_WD_NUM_PP; c++) {
        mali_wd_u32_t bit = (1U << (c + 1U));
        if ((wd->job.core_mask & bit) != 0U &&
            (wd->job.completed_mask & bit) == 0U) {
            mali_wd_u32_t pp_base = I9100_MALI_WD_PP_BASE(c);
            mali_wd_u32_t pp_irq  = wd_read32(wd, pp_base + I9100_MALI_WD_PP_INT_RAWSTAT);
            if ((pp_irq & I9100_MALI_WD_PP_IRQ_ERR_MASK) != 0U) {
                err_mask |= bit;
            } else if ((pp_irq & I9100_MALI_WD_PP_IRQ_EOF) != 0U) {
                wd->job.completed_mask |= bit;
            }
        }
    }

    /* 3. Handle immediate hardware error IRQs */
    if (err_mask != 0U) {
        if ((err_mask & I9100_MALI_WD_MASK_GP) != 0U) {
            wd->stats.gp_hangs++;
        }
        for (c = 0U; c < I9100_MALI_WD_NUM_PP; c++) {
            if ((err_mask & (1U << (c + 1U))) != 0U) {
                wd->stats.pp_hangs[c]++;
            }
        }

        reset_rc = i9100_mali_wd_reset_cores(wd, wd->job.core_mask);
        res.ctx_quarantined = wd_record_ctx_fault(wd, wd->job.ctx_id);
        wd_flip_suppress_and_degrade(wd);

        wd->job.active       = 0U;
        wd->job.last_faulted = 1U;

        res.event              = (reset_rc == I9100_MALI_WD_OK)
                                 ? I9100_MALI_WD_EVT_HW_ERROR
                                 : I9100_MALI_WD_EVT_RESET_FAILED;
        res.hung_core_mask     = err_mask;
        res.flip_allowed       = 0U;
        res.scanout_fb_idx     = wd->flip.scanout_fb_idx;
        res.safe_copy_degraded = wd->flip.safe_copy_degraded;

        if (out_res != (struct i9100_mali_wd_poll_result *)0) {
            *out_res = res;
        }
        return reset_rc;
    }

    /* 4. Check full job completion */
    if (wd->job.completed_mask == wd->job.core_mask) {
        mali_wd_u32_t flip_ok = wd_flip_on_clean_frame(wd);
        wd_record_ctx_clean(wd, wd->job.ctx_id);
        wd->stats.jobs_completed++;
        wd->job.active = 0U;

        res.event              = I9100_MALI_WD_EVT_COMPLETED;
        res.flip_allowed       = flip_ok;
        res.scanout_fb_idx     = wd->flip.scanout_fb_idx;
        res.safe_copy_degraded = wd->flip.safe_copy_degraded;

        if (out_res != (struct i9100_mali_wd_poll_result *)0) {
            *out_res = res;
        }
        return I9100_MALI_WD_OK;
    }

    /* 5. Check bounded watchdog deadline */
    if (now_tick >= wd->job.deadline_tick) {
        mali_wd_u32_t hung_mask = wd->job.core_mask & (~wd->job.completed_mask);

        if ((hung_mask & I9100_MALI_WD_MASK_GP) != 0U) {
            wd->stats.gp_hangs++;
        }
        for (c = 0U; c < I9100_MALI_WD_NUM_PP; c++) {
            if ((hung_mask & (1U << (c + 1U))) != 0U) {
                wd->stats.pp_hangs[c]++;
            }
        }

        /* Reset hung cores (and zap their MMUs + flush L2) */
        reset_rc = i9100_mali_wd_reset_cores(wd, hung_mask);
        res.ctx_quarantined = wd_record_ctx_fault(wd, wd->job.ctx_id);
        wd_flip_suppress_and_degrade(wd);

        wd->job.active       = 0U;
        wd->job.last_faulted = 1U;

        res.event              = (reset_rc == I9100_MALI_WD_OK)
                                 ? I9100_MALI_WD_EVT_HANG_RECOVERED
                                 : I9100_MALI_WD_EVT_RESET_FAILED;
        res.hung_core_mask     = hung_mask;
        res.flip_allowed       = 0U;
        res.scanout_fb_idx     = wd->flip.scanout_fb_idx;
        res.safe_copy_degraded = wd->flip.safe_copy_degraded;

        if (out_res != (struct i9100_mali_wd_poll_result *)0) {
            *out_res = res;
        }
        return reset_rc;
    }

    /* Still running within bounded deadline */
    res.event = I9100_MALI_WD_EVT_RUNNING;
    if (out_res != (struct i9100_mali_wd_poll_result *)0) {
        *out_res = res;
    }
    return I9100_MALI_WD_OK;
}

mali_wd_s32_t i9100_mali_wd_ctx_is_quarantined(const struct i9100_mali_watchdog *wd,
                                               mali_wd_u32_t ctx_id)
{
    const struct i9100_mali_ctx_slot *slot;

    if (wd == (const struct i9100_mali_watchdog *)0 || wd->initialized == 0U) {
        return I9100_MALI_WD_ERR_INVAL;
    }
    slot = wd_find_ctx_const(wd, ctx_id);
    if (slot == (const struct i9100_mali_ctx_slot *)0) {
        return 0;
    }
    return (slot->quarantined != 0U) ? 1 : 0;
}

mali_wd_s32_t i9100_mali_wd_ctx_unquarantine(struct i9100_mali_watchdog *wd,
                                             mali_wd_u32_t ctx_id)
{
    struct i9100_mali_ctx_slot *slot;

    if (wd == (struct i9100_mali_watchdog *)0 || wd->initialized == 0U) {
        return I9100_MALI_WD_ERR_INVAL;
    }
    slot = wd_find_ctx(wd, ctx_id);
    if (slot == (struct i9100_mali_ctx_slot *)0) {
        return I9100_MALI_WD_ERR_NOT_FOUND;
    }
    slot->quarantined = 0U;
    slot->consecutive_faults = 0U;
    return I9100_MALI_WD_OK;
}

mali_wd_s32_t i9100_mali_wd_get_fault_record(const struct i9100_mali_watchdog *wd,
                                             mali_wd_u32_t age_index,
                                             struct i9100_mali_mmu_fault_record *out)
{
    mali_wd_u32_t idx;

    if (wd == (const struct i9100_mali_watchdog *)0 ||
        wd->initialized == 0U ||
        out == (struct i9100_mali_mmu_fault_record *)0) {
        return I9100_MALI_WD_ERR_INVAL;
    }
    if (age_index >= wd->fault_ring_count) {
        return I9100_MALI_WD_ERR_NOT_FOUND;
    }

    idx = (wd->fault_ring_head - 1U - age_index) & I9100_MALI_WD_FAULT_RING_MASK;
    *out = wd->fault_ring[idx];
    return I9100_MALI_WD_OK;
}

mali_wd_u32_t i9100_mali_wd_get_scanout_fb(const struct i9100_mali_watchdog *wd)
{
    if (wd == (const struct i9100_mali_watchdog *)0 || wd->initialized == 0U) {
        return 0U;
    }
    return wd->flip.scanout_fb_idx;
}

mali_wd_u32_t i9100_mali_wd_is_safe_copy_degraded(const struct i9100_mali_watchdog *wd)
{
    if (wd == (const struct i9100_mali_watchdog *)0 || wd->initialized == 0U) {
        return 0U;
    }
    return wd->flip.safe_copy_degraded;
}
