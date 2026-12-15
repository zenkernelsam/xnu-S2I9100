/*
 * i9100_mali_v3_validate.c
 *
 * Freestanding C99 IOConnect V3 3D pipeline validator and Mali-400 MP4
 * descriptor / command-stream emitter (RSW + PLBU + Z24S8 WB).
 *
 * Zero libc / Darwin / XNU kernel headers.
 * Zero runtime integer division (ARMv7 -ffreestanding safe).
 */

#include <stdint.h>
#include "i9100_mali_user_v3.h"
#include "i9100_mali_3d.h"

static const i9100_mali_v3_bo_info_t *find_bo(const i9100_mali_v3_lookup_ctx_t *ctx,
                                              uint32_t handle)
{
    uint32_t i;
    if (!ctx || !ctx->bos || handle == 0u) {
        return (const i9100_mali_v3_bo_info_t *)0;
    }
    for (i = 0u; i < ctx->bo_count; ++i) {
        if (ctx->bos[i].handle == handle) {
            return &ctx->bos[i];
        }
    }
    return (const i9100_mali_v3_bo_info_t *)0;
}

static const i9100_mali_v3_shader_info_t *find_shader(const i9100_mali_v3_lookup_ctx_t *ctx,
                                                      uint32_t shader_id)
{
    uint32_t i;
    if (!ctx || !ctx->shaders || shader_id == 0u) {
        return (const i9100_mali_v3_shader_info_t *)0;
    }
    for (i = 0u; i < ctx->shader_count; ++i) {
        if (ctx->shaders[i].shader_id == shader_id) {
            return &ctx->shaders[i];
        }
    }
    return (const i9100_mali_v3_shader_info_t *)0;
}

static uint32_t f32_bits(float f)
{
    union {
        float    f;
        uint32_t u;
    } v;
    v.f = f;
    return v.u;
}

static int f32_is_finite(float f)
{
    return ((f32_bits(f) >> 23) & 0xFFu) != 0xFFu;
}

/* Pure-integer IEEE-754 ordering for finite float32 (zero VFP/soft-float symbols). */
static int32_t f32_finite_ord(float f)
{
    uint32_t u = f32_bits(f);
    if ((u & 0x7FFFFFFFu) == 0u) {
        return 0;
    }
    if ((u & 0x80000000u) != 0u) {
        return -(int32_t)(u & 0x7FFFFFFFu);
    }
    return (int32_t)u;
}

static int f32_lt(float a, float b)
{
    return f32_finite_ord(a) < f32_finite_ord(b);
}

static uint16_t f32_unit_to_u16(float f)
{
    uint32_t u = f32_bits(f);
    uint32_t exp_bits;
    uint32_t shift;
    uint32_t mant;
    uint64_t scaled;
    uint64_t rounded;
    if ((u & 0x80000000u) != 0u || (u & 0x7FFFFFFFu) == 0u) {
        return 0u;
    }
    if (u >= 0x3F800000u) {
        return 65535u;
    }
    exp_bits = (u >> 23) & 0xFFu;
    if (exp_bits < 103u) { /* < 2^-24 -> rounds to 0 */
        return 0u;
    }
    shift = 127u - exp_bits; /* 1..24 */
    mant = 0x00800000u | (u & 0x007FFFFFu);
    scaled = (uint64_t)mant * 65535ULL;
    rounded = (scaled + (1ULL << (22u + shift))) >> (23u + shift);
    return (rounded > 65535ULL) ? 65535u : (uint16_t)rounded;
}

static int check_bo_range_u64(const i9100_mali_v3_bo_info_t *bo,
                              uint64_t offset,
                              uint64_t length,
                              uint32_t *out_va)
{
    uint64_t end;
    uint64_t va64;
    if (!bo || bo->gpu_va == 0u || bo->size_bytes == 0u) {
        return I9100_MALI_V3_ERR_BAD_HANDLE;
    }
    end = offset + length;
    if (end < offset) {
        return I9100_MALI_V3_ERR_OVERFLOW;
    }
    if (end > bo->size_bytes) {
        return I9100_MALI_V3_ERR_BO_BOUNDS;
    }
    va64 = (uint64_t)bo->gpu_va + offset;
    if (va64 > 0xFFFFFFFFull) {
        return I9100_MALI_V3_ERR_OVERFLOW;
    }
    if (out_va) {
        *out_va = (uint32_t)va64;
    }
    return I9100_MALI_V3_OK;
}

int32_t i9100_mali_v3_validate_shader_req(const i9100_mali_v3_shader_req_t *req,
                                          const i9100_mali_v3_lookup_ctx_t *ctx,
                                          uint32_t *out_code_va)
{
    const i9100_mali_v3_bo_info_t *bo;
    uint32_t code_va = 0u;
    int rc;

    if (!req || !ctx) {
        return I9100_MALI_V3_ERR_NULL_PTR;
    }
    if (req->version != I9100_MALI_ABI_V3_VERSION) {
        return I9100_MALI_V3_ERR_BAD_VERSION;
    }
    if (req->reserved0 != 0u) {
        return I9100_MALI_V3_ERR_NONZERO_RESERVED;
    }
    if ((req->flags & ~I9100_MALI_V3_SHADER_FLAG_VALID_MASK) != 0u) {
        return I9100_MALI_V3_ERR_BAD_FLAGS;
    }
    if (req->stage != I9100_MALI_V3_SHADER_STAGE_VS &&
        req->stage != I9100_MALI_V3_SHADER_STAGE_FS) {
        return I9100_MALI_V3_ERR_BAD_STAGE;
    }
    if (req->code_bytes == 0u ||
        req->code_bytes > I9100_MALI_V3_MAX_SHADER_BYTES ||
        (req->code_bytes & 0xFu) != 0u) {
        return I9100_MALI_V3_ERR_BO_BOUNDS;
    }

    bo = find_bo(ctx, req->code_bo);
    if (!bo) {
        return I9100_MALI_V3_ERR_BAD_HANDLE;
    }

    rc = check_bo_range_u64(bo, (uint64_t)req->code_offset, (uint64_t)req->code_bytes, &code_va);
    if (rc != I9100_MALI_V3_OK) {
        return rc;
    }

    if (req->stage == I9100_MALI_V3_SHADER_STAGE_FS) {
        if ((code_va & 0x1Fu) != 0u) {
            return I9100_MALI_V3_ERR_BAD_ALIGN;
        }
        if (req->first_inst_len == 0u || req->first_inst_len > 31u) {
            return I9100_MALI_V3_ERR_BAD_SHADER;
        }
    } else {
        if ((code_va & 0xFu) != 0u) {
            return I9100_MALI_V3_ERR_BAD_ALIGN;
        }
        if (req->first_inst_len != 0u) {
            return I9100_MALI_V3_ERR_BAD_SHADER;
        }
    }

    if (out_code_va) {
        *out_code_va = code_va;
    }
    return I9100_MALI_V3_OK;
}

int32_t i9100_mali_v3_validate_and_emit_3d(const i9100_mali_v3_submit_3d_req_t *req,
                                           const i9100_mali_v3_lookup_ctx_t *ctx,
                                           i9100_mali_v3_emit_out_t *out)
{
    const i9100_mali_v3_bo_info_t *color_bo;
    const i9100_mali_v3_bo_info_t *depth_bo = (const i9100_mali_v3_bo_info_t *)0;
    const i9100_mali_v3_bo_info_t *vbo_bo;
    const i9100_mali_v3_bo_info_t *ibo_bo = (const i9100_mali_v3_bo_info_t *)0;
    const i9100_mali_v3_bo_info_t *vs_ubo = (const i9100_mali_v3_bo_info_t *)0;
    const i9100_mali_v3_bo_info_t *fs_ubo = (const i9100_mali_v3_bo_info_t *)0;
    const i9100_mali_v3_shader_info_t *vs_shader;
    const i9100_mali_v3_shader_info_t *fs_shader;
    struct i9100_mali_3d_rsw_params rsw_params;
    struct i9100_mali_3d_draw_desc draw_desc;
    struct i9100_mali_3d_wb_depth_params wb_params;
    uint32_t ibo_va = 0u;
    uint32_t i;
    uint64_t color_bytes;
    uint64_t depth_bytes;
    uint64_t sx1;
    uint64_t sy1;
    int need_depth;
    int has_tex = 0;
    int rc;

    if (!req || !ctx || !out) {
        return I9100_MALI_V3_ERR_NULL_PTR;
    }

    for (i = 0u; i < 16u; ++i) {
        out->rsw[i] = 0u;
    }
    for (i = 0u; i < I9100_MALI_V3_PLBU_MAX_WORDS; ++i) {
        out->plbu_cmd[i] = 0u;
    }
    out->plbu_words = 0u;
    for (i = 0u; i < 12u; ++i) {
        out->wb_depth[i] = 0u;
    }
    out->has_wb_depth = 0u;
    out->pad[0] = 0u;
    out->pad[1] = 0u;
    out->pad[2] = 0u;

    /* 1. Version, reserved words, flags, clear/mask limits */
    if (req->version != I9100_MALI_ABI_V3_VERSION) {
        return I9100_MALI_V3_ERR_BAD_VERSION;
    }
    if (req->reserved0 != 0u || req->reserved1 != 0u) {
        return I9100_MALI_V3_ERR_NONZERO_RESERVED;
    }
    if ((req->flags & ~I9100_MALI_V3_DRAW_FLAG_VALID_MASK) != 0u) {
        return I9100_MALI_V3_ERR_BAD_FLAGS;
    }
    if ((req->clear_flags & ~I9100_MALI_V3_CLEAR_VALID_MASK) != 0u) {
        return I9100_MALI_V3_ERR_BAD_FLAGS;
    }
    if (req->clear_depth_u24 > 0x00FFFFFFu || req->clear_stencil_u8 > 0xFFu) {
        return I9100_MALI_V3_ERR_BAD_DEPTH_STENCIL;
    }
    if ((req->stencil_packed >> 24) != 0u) {
        return I9100_MALI_V3_ERR_NONZERO_RESERVED;
    }
    if (req->color_mask > 0xFu) {
        return I9100_MALI_V3_ERR_BAD_COLOR_MASK;
    }

    /* 2. Framebuffer dimensions & scissor bounds */
    if (req->fb_w < I9100_MALI_V3_MIN_FB_DIM || req->fb_w > I9100_MALI_V3_MAX_FB_DIM ||
        req->fb_h < I9100_MALI_V3_MIN_FB_DIM || req->fb_h > I9100_MALI_V3_MAX_FB_DIM) {
        return I9100_MALI_V3_ERR_BAD_DIM;
    }
    if (req->scissor.w == 0u || req->scissor.h == 0u) {
        return I9100_MALI_V3_ERR_BAD_SCISSOR;
    }
    sx1 = (uint64_t)req->scissor.x + (uint64_t)req->scissor.w;
    sy1 = (uint64_t)req->scissor.y + (uint64_t)req->scissor.h;
    if (sx1 < (uint64_t)req->scissor.x || sy1 < (uint64_t)req->scissor.y ||
        sx1 > (uint64_t)req->fb_w || sy1 > (uint64_t)req->fb_h) {
        return I9100_MALI_V3_ERR_BAD_SCISSOR;
    }

    /* 3. Viewport & depth range (NaN/Inf safe, no libc math.h) */
    if (!f32_is_finite(req->vp_left) || !f32_is_finite(req->vp_right) ||
        !f32_is_finite(req->vp_bottom) || !f32_is_finite(req->vp_top) ||
        !f32_is_finite(req->depth_near) || !f32_is_finite(req->depth_far)) {
        return I9100_MALI_V3_ERR_BAD_VIEWPORT;
    }
    if (!f32_lt(req->vp_left, req->vp_right) || !f32_lt(req->vp_bottom, req->vp_top)) {
        return I9100_MALI_V3_ERR_BAD_VIEWPORT;
    }
    if (f32_lt(req->depth_near, 0.0f) || f32_lt(1.0f, req->depth_near) ||
        f32_lt(req->depth_far, 0.0f) || f32_lt(1.0f, req->depth_far)) {
        return I9100_MALI_V3_ERR_BAD_VIEWPORT;
    }

    /* 4. Render-state enum bounds */
    if (req->prim_mode > I9100_MALI_3D_PRIM_TRIANGLE_FAN) {
        return I9100_MALI_V3_ERR_BAD_PRIM;
    }
    if (req->vertex_count == 0u || req->vertex_count > I9100_MALI_V3_MAX_VERTICES) {
        return I9100_MALI_V3_ERR_BAD_PRIM;
    }
    if (req->blend_mode > I9100_MALI_3D_BLEND_MULTIPLY) {
        return I9100_MALI_V3_ERR_BAD_BLEND;
    }
    if (req->cull_mode > I9100_MALI_3D_CULL_FRONT) {
        return I9100_MALI_V3_ERR_BAD_CULL;
    }
    if (req->depth_func > I9100_MALI_CMP_ALWAYS || req->stencil_func > I9100_MALI_CMP_ALWAYS) {
        return I9100_MALI_V3_ERR_BAD_DEPTH_STENCIL;
    }

    /* 5. Color & depth/stencil target BOs */
    color_bo = find_bo(ctx, req->dst_color_bo);
    if (!color_bo) {
        return I9100_MALI_V3_ERR_BAD_HANDLE;
    }
    if ((color_bo->gpu_va & 0x3Fu) != 0u) {
        return I9100_MALI_V3_ERR_BAD_ALIGN;
    }
    color_bytes = (uint64_t)req->fb_w * (uint64_t)req->fb_h * 4ull;
    rc = check_bo_range_u64(color_bo, 0ull, color_bytes, (uint32_t *)0);
    if (rc != I9100_MALI_V3_OK) {
        return rc;
    }

    need_depth = ((req->flags & (I9100_MALI_V3_DRAW_FLAG_DEPTH_TEST |
                                 I9100_MALI_V3_DRAW_FLAG_DEPTH_WRITE |
                                 I9100_MALI_V3_DRAW_FLAG_STENCIL_TEST)) != 0u) ||
                 ((req->clear_flags & (I9100_MALI_V3_CLEAR_DEPTH |
                                       I9100_MALI_V3_CLEAR_STENCIL)) != 0u);
    if (need_depth && req->dst_depth_bo == 0u) {
        return I9100_MALI_V3_ERR_MISSING_DEPTH_BO;
    }
    if (req->dst_depth_bo != 0u) {
        uint32_t min_depth_stride = req->fb_w * 4u;
        depth_bo = find_bo(ctx, req->dst_depth_bo);
        if (!depth_bo) {
            return I9100_MALI_V3_ERR_BAD_HANDLE;
        }
        if ((depth_bo->gpu_va & 0x3Fu) != 0u) {
            return I9100_MALI_V3_ERR_BAD_ALIGN;
        }
        if (req->depth_stride < min_depth_stride || (req->depth_stride & 0x3Fu) != 0u) {
            return I9100_MALI_V3_ERR_BAD_STRIDE;
        }
        depth_bytes = (uint64_t)req->depth_stride * (uint64_t)req->fb_h;
        rc = check_bo_range_u64(depth_bo, 0ull, depth_bytes, (uint32_t *)0);
        if (rc != I9100_MALI_V3_OK) {
            return rc;
        }
    } else if (req->depth_stride != 0u) {
        return I9100_MALI_V3_ERR_BAD_STRIDE;
    }

    /* 6. Vertex & Index BO bounds + alignment (overflow-safe uint64_t, zero division) */
    vbo_bo = find_bo(ctx, req->vbo_bo);
    if (!vbo_bo) {
        return I9100_MALI_V3_ERR_BAD_HANDLE;
    }
    if (req->vbo_stride == 0u ||
        req->vbo_stride > I9100_MALI_V3_MAX_VBO_STRIDE ||
        (req->vbo_stride & 3u) != 0u) {
        return I9100_MALI_V3_ERR_BAD_STRIDE;
    }
    if ((req->vbo_offset & 3u) != 0u) {
        return I9100_MALI_V3_ERR_BAD_ALIGN;
    }

    if (req->ibo_bo == 0u) {
        uint64_t total_verts;
        uint64_t vbo_span;
        if (req->ibo_offset != 0u || req->ibo_index_bytes != 0u) {
            return I9100_MALI_V3_ERR_BAD_INDEX;
        }
        total_verts = (uint64_t)req->vertex_start + (uint64_t)req->vertex_count;
        vbo_span = total_verts * (uint64_t)req->vbo_stride;
        rc = check_bo_range_u64(vbo_bo, (uint64_t)req->vbo_offset, vbo_span, (uint32_t *)0);
        if (rc != I9100_MALI_V3_OK) {
            return rc;
        }
    } else {
        uint64_t ibo_span;
        if (req->ibo_index_bytes != 1u && req->ibo_index_bytes != 2u) {
            return I9100_MALI_V3_ERR_BAD_INDEX;
        }
        ibo_bo = find_bo(ctx, req->ibo_bo);
        if (!ibo_bo) {
            return I9100_MALI_V3_ERR_BAD_HANDLE;
        }
        ibo_span = (uint64_t)req->vertex_count * (uint64_t)req->ibo_index_bytes;
        rc = check_bo_range_u64(ibo_bo, (uint64_t)req->ibo_offset, ibo_span, &ibo_va);
        if (rc != I9100_MALI_V3_OK) {
            return rc;
        }
        if (req->ibo_index_bytes == 2u && (ibo_va & 1u) != 0u) {
            return I9100_MALI_V3_ERR_BAD_ALIGN;
        }
        /* Ensure VBO contains at least one vertex from vbo_offset */
        rc = check_bo_range_u64(vbo_bo, (uint64_t)req->vbo_offset, (uint64_t)req->vbo_stride,
                                (uint32_t *)0);
        if (rc != I9100_MALI_V3_OK) {
            return rc;
        }
    }

    /* 7. Shaders, Uniform BOs, and Texture BOs */
    vs_shader = find_shader(ctx, req->vs_shader_id);
    fs_shader = find_shader(ctx, req->fs_shader_id);
    if (!vs_shader || vs_shader->stage != I9100_MALI_V3_SHADER_STAGE_VS ||
        vs_shader->code_va == 0u || (vs_shader->code_va & 0xFu) != 0u) {
        return I9100_MALI_V3_ERR_BAD_SHADER;
    }
    if (!fs_shader || fs_shader->stage != I9100_MALI_V3_SHADER_STAGE_FS ||
        fs_shader->code_va == 0u || (fs_shader->code_va & 0x1Fu) != 0u ||
        fs_shader->first_inst_len == 0u || fs_shader->first_inst_len > 31u) {
        return I9100_MALI_V3_ERR_BAD_SHADER;
    }

    if (req->vs_uniform_bo != 0u) {
        vs_ubo = find_bo(ctx, req->vs_uniform_bo);
        if (!vs_ubo) {
            return I9100_MALI_V3_ERR_BAD_HANDLE;
        }
        if ((vs_ubo->gpu_va & 0xFu) != 0u) {
            return I9100_MALI_V3_ERR_BAD_ALIGN;
        }
        rc = check_bo_range_u64(vs_ubo, 0ull, 16ull, (uint32_t *)0);
        if (rc != I9100_MALI_V3_OK) {
            return rc;
        }
    }
    if (req->fs_uniform_bo != 0u) {
        fs_ubo = find_bo(ctx, req->fs_uniform_bo);
        if (!fs_ubo) {
            return I9100_MALI_V3_ERR_BAD_HANDLE;
        }
        if ((fs_ubo->gpu_va & 0xFu) != 0u) {
            return I9100_MALI_V3_ERR_BAD_ALIGN;
        }
        rc = check_bo_range_u64(fs_ubo, 0ull, 16ull, (uint32_t *)0);
        if (rc != I9100_MALI_V3_OK) {
            return rc;
        }
    }

    for (i = 0u; i < I9100_MALI_V3_MAX_TEX_UNITS; ++i) {
        if (req->tex_bo[i] != 0u) {
            const i9100_mali_v3_bo_info_t *tbo = find_bo(ctx, req->tex_bo[i]);
            if (!tbo || tbo->gpu_va == 0u || tbo->size_bytes == 0u) {
                return I9100_MALI_V3_ERR_BAD_HANDLE;
            }
            has_tex = 1;
        }
    }
    if (has_tex && (ctx->tex_list_va == 0u || (ctx->tex_list_va & 3u) != 0u)) {
        return I9100_MALI_V3_ERR_BAD_ALIGN;
    }

    /* 8. Kernel-managed descriptor / GP output VA alignment checks */
    if (ctx->rsw_va == 0u || (ctx->rsw_va & 0x3Fu) != 0u ||
        ctx->pos_out_va == 0u || (ctx->pos_out_va & 0xFu) != 0u ||
        (ctx->varying_va & 0xFu) != 0u) {
        return I9100_MALI_V3_ERR_BAD_ALIGN;
    }

    /* 9. Emit Mali-400 RSW via live i9100_mali_3d_pack_rsw() */
    rsw_params.fs_shader_va       = fs_shader->code_va;
    rsw_params.fs_first_inst_len  = fs_shader->first_inst_len;
    rsw_params.tex_list_va        = has_tex ? ctx->tex_list_va : 0u;
    rsw_params.varying_va         = ctx->varying_va;
    rsw_params.uniform_va         = fs_ubo ? fs_ubo->gpu_va : 0u;
    rsw_params.blend_mode         = (uint8_t)req->blend_mode;
    rsw_params.color_mask         = (uint8_t)req->color_mask;
    rsw_params.depth_test_enable  = ((req->flags & I9100_MALI_V3_DRAW_FLAG_DEPTH_TEST) != 0u) ? 1u : 0u;
    rsw_params.depth_write_enable = ((req->flags & I9100_MALI_V3_DRAW_FLAG_DEPTH_WRITE) != 0u) ? 1u : 0u;
    rsw_params.depth_func         = (uint8_t)req->depth_func;
    rsw_params.depth_near_u16     = f32_unit_to_u16(req->depth_near);
    rsw_params.depth_far_u16      = f32_unit_to_u16(req->depth_far);
    rsw_params.stencil_enable     = ((req->flags & I9100_MALI_V3_DRAW_FLAG_STENCIL_TEST) != 0u) ? 1u : 0u;
    rsw_params.stencil_func       = (uint8_t)req->stencil_func;
    rsw_params.stencil_ref        = I9100_MALI_V3_STENCIL_REF(req->stencil_packed);
    rsw_params.stencil_mask       = I9100_MALI_V3_STENCIL_MASK(req->stencil_packed);
    rsw_params.stencil_writemask  = I9100_MALI_V3_STENCIL_WRITEMASK(req->stencil_packed);
    rsw_params.early_z_enable     = ((req->flags & I9100_MALI_V3_DRAW_FLAG_EARLY_Z) != 0u) ? 1u : 0u;

    if (i9100_mali_3d_pack_rsw(&rsw_params, out->rsw) != I9100_MALI_3D_OK) {
        return I9100_MALI_V3_ERR_EMIT_FAIL;
    }

    /* 10. Emit Mali-400 PLBU draw stream via live i9100_mali_3d_emit_plbu_draw() */
    draw_desc.fb_w         = req->fb_w;
    draw_desc.fb_h         = req->fb_h;
    draw_desc.vp_left      = req->vp_left;
    draw_desc.vp_right     = req->vp_right;
    draw_desc.vp_bottom    = req->vp_bottom;
    draw_desc.vp_top       = req->vp_top;
    draw_desc.depth_near   = req->depth_near;
    draw_desc.depth_far    = req->depth_far;
    draw_desc.rsw_va       = ctx->rsw_va;
    draw_desc.pos_out_va   = ctx->pos_out_va;
    draw_desc.prim_mode    = req->prim_mode;
    draw_desc.vertex_start = req->vertex_start;
    draw_desc.vertex_count = req->vertex_count;
    draw_desc.index_buf_va = ibo_va;
    draw_desc.index_bytes  = (uint8_t)req->ibo_index_bytes;
    draw_desc.cull_mode    = (uint8_t)req->cull_mode;
    draw_desc.front_ccw    = ((req->flags & I9100_MALI_V3_DRAW_FLAG_FRONT_CCW) != 0u) ? 1u : 0u;
    draw_desc.scissor_minx = req->scissor.x;
    draw_desc.scissor_miny = req->scissor.y;
    draw_desc.scissor_maxx = (uint32_t)sx1;
    draw_desc.scissor_maxy = (uint32_t)sy1;

    if (i9100_mali_3d_emit_plbu_draw(&draw_desc,
                                     out->plbu_cmd,
                                     I9100_MALI_V3_PLBU_MAX_WORDS,
                                     &out->plbu_words) != I9100_MALI_3D_OK) {
        return I9100_MALI_V3_ERR_EMIT_FAIL;
    }

    /* 11. Emit Mali-400 PP Z24S8 depth/stencil writeback when depth BO bound */
    if (depth_bo) {
        wb_params.target_va    = depth_bo->gpu_va;
        wb_params.stride_bytes = req->depth_stride;
        wb_params.fb_w         = req->fb_w;
        wb_params.fb_h         = req->fb_h;
        if (i9100_mali_3d_pack_wb_depth_z24s8(&wb_params, out->wb_depth) != I9100_MALI_3D_OK) {
            return I9100_MALI_V3_ERR_EMIT_FAIL;
        }
        out->has_wb_depth = 1u;
    }

    return I9100_MALI_V3_OK;
}
