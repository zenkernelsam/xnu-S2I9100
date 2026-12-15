/*
 * i9100_mali_zerocopy_wb.c
 *
 * GPU God-Mode Optimization #1:
 * Mali-400 MP4 4-PP Zero-Copy Direct Writeback (WB[0]) to FIMD Ping-Pong FB0/FB1.
 *
 * Pure C99, -nostdinc safe, VFP=0, N_UNDF=0 (zero libc calls, zero / or %).
 */
#include "i9100_mali_zerocopy_wb.h"

static void zc_zero_wb0(uint32_t wb0[I9100_MALI_PP_WB_REG_WORDS])
{
    uint32_t i;
    for (i = 0U; i < I9100_MALI_PP_WB_REG_WORDS; i++) {
        wb0[i] = 0U;
    }
}

static void zc_clear_desc(struct i9100_mali_zc_mmu_desc *d)
{
    d->gpu_va = 0U;
    d->phys_base = 0U;
    d->size_bytes = 0U;
    d->page_count = 0U;
    d->stride_bytes = 0U;
    d->pitch_8b = 0U;
    d->mapped = 0U;
}

static int zc_ranges_overlap(uint32_t a_start, uint32_t a_len,
                             uint32_t b_start, uint32_t b_len)
{
    uint64_t a_end = (uint64_t)a_start + (uint64_t)a_len;
    uint64_t b_end = (uint64_t)b_start + (uint64_t)b_len;
    if ((uint64_t)a_start < b_end && (uint64_t)b_start < a_end) {
        return 1;
    }
    return 0;
}

static void zc_record_fallback(struct i9100_mali_zc_state *st,
                               struct i9100_mali_zc_decision *out,
                               uint32_t reason,
                               uint32_t fallback_va)
{
    if (st != NULL) {
        st->zc_fallbacks += 1ULL;
        st->last_fallback_reason = reason;
    }
    if (out != NULL) {
        out->use_zerocopy = 0U;
        out->reason = reason;
        out->buf_idx = 0U;
        out->target_va = fallback_va;
        out->target_pa = 0U;
        zc_zero_wb0(out->wb0_words);
    }
}

void i9100_mali_zc_init(struct i9100_mali_zc_state *st, uint32_t enable_flag)
{
    if (st == NULL) {
        return;
    }
    st->enabled = (enable_flag != 0U) ? 1U : 0U;
    st->double_buf = 0U;
    st->front_idx = 0U;
    st->back_idx = 0U;
    zc_clear_desc(&st->fb[0]);
    zc_clear_desc(&st->fb[1]);
    st->zc_hits = 0ULL;
    st->zc_fallbacks = 0ULL;
    st->saved_copy_us_est = 0ULL;
    st->last_fallback_reason = (uint32_t)I9100_MALI_ZC_OK;
    st->swaps_committed = 0U;
}

void i9100_mali_zc_set_enabled(struct i9100_mali_zc_state *st, uint32_t enable_flag)
{
    if (st == NULL) {
        return;
    }
    st->enabled = (enable_flag != 0U) ? 1U : 0U;
}

int i9100_mali_zc_register_fb(struct i9100_mali_zc_state *st,
                              uint32_t idx,
                              uint32_t gpu_va,
                              uint32_t phys_base,
                              uint32_t size_bytes)
{
    uint32_t other_idx;

    if (st == NULL || idx > 1U) {
        return I9100_MALI_ZC_FALLBACK_INVAL;
    }
    if (gpu_va == 0U || phys_base == 0U) {
        return I9100_MALI_ZC_FALLBACK_UNALIGNED;
    }
    if ((gpu_va & I9100_MALI_ZC_PAGE_MASK) != 0U ||
        (phys_base & I9100_MALI_ZC_PAGE_MASK) != 0U) {
        return I9100_MALI_ZC_FALLBACK_UNALIGNED;
    }
    if (size_bytes < I9100_MALI_ZC_FIMD_BYTES ||
        size_bytes > I9100_MALI_ZC_FB_WINDOW_BYTES ||
        (size_bytes & I9100_MALI_ZC_PAGE_MASK) != 0U) {
        return I9100_MALI_ZC_FALLBACK_VA_OOB;
    }
    if ((uint64_t)gpu_va + (uint64_t)size_bytes > 0xFFFFFFFFULL ||
        (uint64_t)phys_base + (uint64_t)size_bytes > 0xFFFFFFFFULL) {
        return I9100_MALI_ZC_FALLBACK_VA_OOB;
    }

    other_idx = idx ^ 1U;
    if (st->fb[other_idx].mapped != 0U) {
        if (zc_ranges_overlap(gpu_va, size_bytes,
                              st->fb[other_idx].gpu_va,
                              st->fb[other_idx].size_bytes) ||
            zc_ranges_overlap(phys_base, size_bytes,
                              st->fb[other_idx].phys_base,
                              st->fb[other_idx].size_bytes)) {
            return I9100_MALI_ZC_FALLBACK_VA_OOB;
        }
    }

    st->fb[idx].gpu_va = gpu_va;
    st->fb[idx].phys_base = phys_base;
    st->fb[idx].size_bytes = size_bytes;
    st->fb[idx].page_count = size_bytes >> I9100_MALI_ZC_PAGE_SHIFT;
    st->fb[idx].stride_bytes = I9100_MALI_ZC_FIMD_STRIDE;
    st->fb[idx].pitch_8b = I9100_MALI_ZC_FIMD_STRIDE >> 3U;
    st->fb[idx].mapped = 1U;

    if (st->fb[0].mapped != 0U && st->fb[1].mapped != 0U) {
        st->double_buf = 1U;
        /* Keep front_idx live (default FB0) and render next frame to opposite back_idx */
        st->front_idx &= 1U;
        st->back_idx = st->front_idx ^ 1U;
    } else if (st->fb[0].mapped != 0U) {
        st->double_buf = 0U;
        st->front_idx = 0U;
        st->back_idx = 0U;
    } else {
        st->double_buf = 0U;
        st->front_idx = 1U;
        st->back_idx = 1U;
    }

    return I9100_MALI_ZC_OK;
}

void i9100_mali_zc_unregister_fb(struct i9100_mali_zc_state *st, uint32_t idx)
{
    if (st == NULL || idx > 1U) {
        return;
    }
    zc_clear_desc(&st->fb[idx]);
    st->double_buf = 0U;
    if (st->fb[0].mapped != 0U) {
        st->front_idx = 0U;
        st->back_idx = 0U;
    } else if (st->fb[1].mapped != 0U) {
        st->front_idx = 1U;
        st->back_idx = 1U;
    } else {
        st->front_idx = 0U;
        st->back_idx = 0U;
    }
}

int i9100_mali_zc_validate_va_bounds(const struct i9100_mali_zc_mmu_desc *desc,
                                     uint32_t va,
                                     uint32_t span_bytes)
{
    uint64_t desc_end;
    uint64_t req_end;

    if (desc == NULL || desc->mapped == 0U || span_bytes == 0U) {
        return I9100_MALI_ZC_FALLBACK_NOT_READY;
    }
    if ((va & I9100_MALI_ZC_ALIGN_MASK) != 0U) {
        return I9100_MALI_ZC_FALLBACK_UNALIGNED;
    }
    if (va < desc->gpu_va) {
        return I9100_MALI_ZC_FALLBACK_VA_OOB;
    }
    desc_end = (uint64_t)desc->gpu_va + (uint64_t)desc->size_bytes;
    req_end = (uint64_t)va + (uint64_t)span_bytes;
    if (req_end > desc_end || req_end > 0xFFFFFFFFULL) {
        return I9100_MALI_ZC_FALLBACK_VA_OOB;
    }
    return I9100_MALI_ZC_OK;
}

int i9100_mali_zc_encode_wb0(uint32_t target_va,
                             uint32_t stride_bytes,
                             uint32_t pixel_format,
                             uint32_t enable_dither,
                             uint32_t out_wb0[I9100_MALI_PP_WB_REG_WORDS])
{
    uint32_t flags = I9100_MALI_PP_WB_FLAG_NONE;

    if (out_wb0 == NULL) {
        return I9100_MALI_ZC_FALLBACK_INVAL;
    }
    zc_zero_wb0(out_wb0);

    if (target_va == 0U || (target_va & I9100_MALI_ZC_ALIGN_MASK) != 0U) {
        return I9100_MALI_ZC_FALLBACK_UNALIGNED;
    }
    if (stride_bytes < I9100_MALI_ZC_FIMD_STRIDE ||
        (stride_bytes & I9100_MALI_ZC_ALIGN_MASK) != 0U) {
        return I9100_MALI_ZC_FALLBACK_BAD_STRIDE;
    }

    switch (pixel_format) {
    case I9100_MALI_ZC_PIXFMT_BGRA8888:
    case I9100_MALI_ZC_PIXFMT_BGRX8888:
        /* mesa-lima: B8G8R8A8_UNORM / B8G8R8X8_UNORM -> pixel_format=3, swap_rb=false */
        flags = I9100_MALI_PP_WB_FLAG_NONE;
        break;
    case I9100_MALI_ZC_PIXFMT_RGBA8888:
    case I9100_MALI_ZC_PIXFMT_RGBX8888:
        /* mesa-lima: R8G8B8A8_UNORM / R8G8B8X8_UNORM -> pixel_format=3, swap_rb=true (0x4) */
        flags = I9100_MALI_PP_WB_FLAG_SWAP_RB;
        break;
    default:
        return I9100_MALI_ZC_FALLBACK_BAD_FORMAT;
    }

    if (enable_dither != 0U) {
        flags |= I9100_MALI_PP_WB_FLAG_DITHER;
    }

    /* Exact 12-word Utgard PP WB[0] layout (mesa-lima lima_gpu.h / lima_job.c) */
    out_wb0[0] = I9100_MALI_PP_WB_TYPE_COLOR;       /* type = 2 (color buffer) */
    out_wb0[1] = target_va;                         /* address (64B-aligned GPU VA) */
    out_wb0[2] = I9100_MALI_PP_WB_FMT_B8G8R8A8;     /* pixel_format = 3 */
    out_wb0[3] = 0U;                                /* downsample_factor = 0 */
    out_wb0[4] = I9100_MALI_PP_WB_LAYOUT_LINEAR;    /* pixel_layout = 0 (linear) */
    out_wb0[5] = stride_bytes >> 3U;                /* pitch = stride >> 3 (240 for 1920) */
    out_wb0[6] = flags;                             /* flags: bit 2 swap RB, bit 0 dither */
    out_wb0[7] = 0U;                                /* mrt_bits = 0 (1-sample) */
    out_wb0[8] = 0U;                                /* mrt_pitch = 0 */
    out_wb0[9] = 0U;                                /* unused0 */
    out_wb0[10] = 0U;                               /* unused1 */
    out_wb0[11] = 0U;                               /* unused2 */

    return I9100_MALI_ZC_OK;
}

int i9100_mali_zc_prepare_target(struct i9100_mali_zc_state *st,
                                 const struct i9100_mali_zc_target_req *req,
                                 struct i9100_mali_zc_decision *out)
{
    uint32_t idx;
    const struct i9100_mali_zc_mmu_desc *desc;
    int rc;

    if (st == NULL || req == NULL || out == NULL) {
        zc_record_fallback(st, out, (uint32_t)I9100_MALI_ZC_FALLBACK_INVAL,
                           (req != NULL) ? req->fallback_va : 0U);
        return I9100_MALI_ZC_FALLBACK_INVAL;
    }

    if (st->enabled == 0U) {
        zc_record_fallback(st, out, (uint32_t)I9100_MALI_ZC_FALLBACK_DISABLED, req->fallback_va);
        return I9100_MALI_ZC_FALLBACK_DISABLED;
    }

    if (req->is_scanout == 0U) {
        zc_record_fallback(st, out, (uint32_t)I9100_MALI_ZC_FALLBACK_OFFSCREEN, req->fallback_va);
        return I9100_MALI_ZC_FALLBACK_OFFSCREEN;
    }

    if (req->width != I9100_MALI_ZC_FIMD_WIDTH || req->height != I9100_MALI_ZC_FIMD_HEIGHT) {
        zc_record_fallback(st, out, (uint32_t)I9100_MALI_ZC_FALLBACK_BAD_DIM, req->fallback_va);
        return I9100_MALI_ZC_FALLBACK_BAD_DIM;
    }

    if (req->stride_bytes != I9100_MALI_ZC_FIMD_STRIDE ||
        (req->stride_bytes & I9100_MALI_ZC_ALIGN_MASK) != 0U) {
        zc_record_fallback(st, out, (uint32_t)I9100_MALI_ZC_FALLBACK_BAD_STRIDE, req->fallback_va);
        return I9100_MALI_ZC_FALLBACK_BAD_STRIDE;
    }

    idx = st->double_buf ? (st->back_idx & 1U) : (st->fb[0].mapped ? 0U : 1U);
    desc = &st->fb[idx];
    if (desc->mapped == 0U) {
        zc_record_fallback(st, out, (uint32_t)I9100_MALI_ZC_FALLBACK_NOT_READY, req->fallback_va);
        return I9100_MALI_ZC_FALLBACK_NOT_READY;
    }

    rc = i9100_mali_zc_validate_va_bounds(desc, desc->gpu_va, I9100_MALI_ZC_FIMD_BYTES);
    if (rc != I9100_MALI_ZC_OK) {
        zc_record_fallback(st, out, (uint32_t)rc, req->fallback_va);
        return rc;
    }

    rc = i9100_mali_zc_encode_wb0(desc->gpu_va, req->stride_bytes,
                                  req->pixel_format, req->enable_dither,
                                  out->wb0_words);
    if (rc != I9100_MALI_ZC_OK) {
        zc_record_fallback(st, out, (uint32_t)rc, req->fallback_va);
        return rc;
    }

    out->use_zerocopy = 1U;
    out->reason = (uint32_t)I9100_MALI_ZC_OK;
    out->buf_idx = idx;
    out->target_va = desc->gpu_va;
    out->target_pa = desc->phys_base;

    st->zc_hits += 1ULL;
    st->saved_copy_us_est += (uint64_t)I9100_MALI_ZC_SAVED_COPY_US_DEFAULT;
    return I9100_MALI_ZC_OK;
}

int i9100_mali_zc_commit_swap(struct i9100_mali_zc_state *st,
                              uint32_t rendered_idx,
                              uint32_t *out_front_pa)
{
    if (out_front_pa != NULL) {
        *out_front_pa = 0U;
    }
    if (st == NULL || rendered_idx > 1U) {
        return I9100_MALI_ZC_FALLBACK_INVAL;
    }
    if (st->fb[rendered_idx].mapped == 0U) {
        return I9100_MALI_ZC_FALLBACK_NOT_READY;
    }

    st->front_idx = rendered_idx;
    if (st->double_buf != 0U && st->fb[rendered_idx ^ 1U].mapped != 0U) {
        st->back_idx = rendered_idx ^ 1U;
    } else {
        st->back_idx = rendered_idx;
    }
    st->swaps_committed += 1U;

    if (out_front_pa != NULL) {
        *out_front_pa = st->fb[rendered_idx].phys_base;
    }
    return I9100_MALI_ZC_OK;
}
