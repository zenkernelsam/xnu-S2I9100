#include "i9100_mali_3d.h"

static uint32_t f32_to_u32(float f)
{
    union { float f; uint32_t u; } v;
    v.f = f;
    return v.u;
}

static void emit_plbu(uint32_t *buf, uint32_t *idx, uint32_t val, uint32_t cmd)
{
    buf[(*idx)++] = val;
    buf[(*idx)++] = cmd;
}

int i9100_mali_3d_pack_rsw(const struct i9100_mali_3d_rsw_params *p, uint32_t out_rsw[16])
{
    uint32_t i;
    if (!p || !out_rsw || !p->fs_shader_va)
        return I9100_MALI_3D_ERR_INVAL;
    if ((p->fs_shader_va & 0x1Fu) != 0u || p->fs_first_inst_len > 31u)
        return I9100_MALI_3D_ERR_INVAL;
    if ((p->tex_list_va & 3u) != 0u || (p->varying_va & 0xFu) != 0u || (p->uniform_va & 0xFu) != 0u)
        return I9100_MALI_3D_ERR_INVAL;
    if (p->depth_func > 7u || p->stencil_func > 7u)
        return I9100_MALI_3D_ERR_RANGE;

    for (i = 0u; i < 16u; ++i)
        out_rsw[i] = 0u;

    /* Word 2: Blend color/alpha ops & factors (matches Mesa Lima & i9100_mali_quad.c) */
    switch (p->blend_mode) {
    case I9100_MALI_3D_BLEND_OPAQUE:
        out_rsw[2] = 0xFC3B1AD2u; /* SRC_COPY opaque baseline (proven on S2 silicon) */
        break;
    case I9100_MALI_3D_BLEND_PREMUL_SRC_OVER:
        out_rsw[2] = 0xFC000000u | 2u | (2u << 3) | (11u << 6) |
                     (24u << 11) | (11u << 16) | (8u << 20);
        break;
    case I9100_MALI_3D_BLEND_STRAIGHT_SRC_OVER:
        /* src_rgb=SRC_ALPHA(16), dst_rgb=INV_SRC_ALPHA(24), src_a=ONE(11), dst_a=INV_SRC_ALPHA(8) */
        out_rsw[2] = 0xFC000000u | 2u | (2u << 3) | (16u << 6) |
                     (24u << 11) | (11u << 16) | (8u << 20);
        break;
    case I9100_MALI_3D_BLEND_ADDITIVE:
        /* src_rgb=ONE(11), dst_rgb=ONE(11), src_a=ONE(11), dst_a=ONE(11) */
        out_rsw[2] = 0xFC000000u | 2u | (2u << 3) | (11u << 6) |
                     (11u << 11) | (11u << 16) | (11u << 20);
        break;
    case I9100_MALI_3D_BLEND_MULTIPLY:
        /* src_rgb=DST_COLOR(2), dst_rgb=ZERO(3), src_a=DST_ALPHA(0), dst_a=ZERO(3) */
        out_rsw[2] = 0xFC000000u | 2u | (2u << 3) | (2u << 6) |
                     (3u << 11) | (0u << 16) | (3u << 20);
        break;
    default:
        return I9100_MALI_3D_ERR_RANGE;
    }

    /* Word 3: Depth test/write + Depth compare function (bits [3:1]) + Z-write bit 0 */
    {
        uint32_t dfunc = p->depth_test_enable ? (uint32_t)(p->depth_func & 7u) : 7u; /* ALWAYS */
        uint32_t dwrite = (p->depth_test_enable && p->depth_write_enable) ? 1u : 0u;
        /* Preserve Utgard RSW[3] baseline bits (0x30) + exact depth func & write enable */
        out_rsw[3] = 0x00000030u | (dfunc << 1) | dwrite;
    }

    /* Word 4: Depth range [near_u16 | (far_u16 << 16)] */
    out_rsw[4] = ((uint32_t)p->depth_far_u16 << 16) | (uint32_t)p->depth_near_u16;

    /* Words 5 & 6: Stencil front & back (ref, func, ops) */
    if (p->stencil_enable) {
        uint32_t st = ((uint32_t)p->stencil_ref << 24) |
                      ((uint32_t)(p->stencil_func & 7u));
        out_rsw[5] = st;
        out_rsw[6] = st;
        out_rsw[7] = ((uint32_t)p->stencil_writemask << 8) | (uint32_t)p->stencil_mask;
    } else {
        out_rsw[5] = 0xFF000007u; /* ALWAYS, keep */
        out_rsw[6] = 0xFF000007u;
        out_rsw[7] = 0x0000FFFFu;
    }

    /* Word 8: Color write mask [15:12] + multi-sample/alpha-test baseline (0x0807) */
    {
        uint32_t cmask = (uint32_t)(p->color_mask & 0xFu);
        out_rsw[8] = (cmask << 12) | 0x00000807u;
    }

    /* Word 9: Fragment shader VA | first instruction length */
    out_rsw[9] = p->fs_shader_va | (uint32_t)(p->fs_first_inst_len & 0x1Fu);

    /* Word 10: FS uniform address (or 1 when unused, matching silicon baseline) */
    out_rsw[10] = p->uniform_va ? p->uniform_va : 0x00000001u;

    /* Word 12: Texture descriptor pointer list VA */
    out_rsw[12] = p->tex_list_va;

    /* Word 13: Aux flags (0x5322 = early-Z / pixel-kill on; 0x4322 = pixel-kill off for blend) */
    {
        uint32_t aux = 0x00004322u;
        if (p->early_z_enable && p->blend_mode == I9100_MALI_3D_BLEND_OPAQUE && !p->stencil_enable) {
            aux |= 0x00001000u; /* 0x5322 */
        }
        out_rsw[13] = aux;
    }

    /* Word 15: Varying buffer VA */
    out_rsw[15] = p->varying_va;
    return I9100_MALI_3D_OK;
}

int i9100_mali_3d_emit_plbu_draw(const struct i9100_mali_3d_draw_desc *d,
                                 uint32_t *plbu_cmd, uint32_t plbu_cap,
                                 uint32_t *out_words)
{
    uint32_t idx = 0u;
    uint32_t need = (d && d->index_bytes != 0u) ? 34u : 30u;
    uint32_t prim_setup;

    if (!d || !plbu_cmd || !out_words)
        return I9100_MALI_3D_ERR_INVAL;
    if (plbu_cap < need)
        return I9100_MALI_3D_ERR_NOMEM;
    if (!d->rsw_va || (d->rsw_va & 0x3Fu) != 0u || !d->pos_out_va || (d->pos_out_va & 0xFu) != 0u)
        return I9100_MALI_3D_ERR_INVAL;
    if (d->fb_w < 2u || d->fb_h < 2u || d->fb_w > 2048u || d->fb_h > 2048u)
        return I9100_MALI_3D_ERR_RANGE;
    if (d->vertex_count == 0u || d->prim_mode > I9100_MALI_3D_PRIM_TRIANGLE_FAN)
        return I9100_MALI_3D_ERR_RANGE;
    if (d->scissor_minx >= d->scissor_maxx || d->scissor_maxx > d->fb_w ||
        d->scissor_miny >= d->scissor_maxy || d->scissor_maxy > d->fb_h)
        return I9100_MALI_3D_ERR_RANGE;
    if (d->index_bytes != 0u && (!d->index_buf_va || (d->index_bytes != 1u && d->index_bytes != 2u)))
        return I9100_MALI_3D_ERR_INVAL;

    /* Viewport bounds */
    emit_plbu(plbu_cmd, &idx, f32_to_u32(d->vp_left),   0x20000000u);
    emit_plbu(plbu_cmd, &idx, f32_to_u32(d->vp_right),  0x20000001u);
    emit_plbu(plbu_cmd, &idx, f32_to_u32(d->vp_bottom), 0x20000002u);
    emit_plbu(plbu_cmd, &idx, f32_to_u32(d->vp_top),    0x20000003u);

    /* Semaphore begin */
    emit_plbu(plbu_cmd, &idx, 0x00010000u, 0x60000000u);

    /* Primitive setup: culling + winding + index size */
    prim_setup = 0x00002000u; /* baseline Utgard 3D triangle setup */
    if (d->cull_mode == I9100_MALI_3D_CULL_BACK) {
        prim_setup |= d->front_ccw ? 0x00040000u : 0x00020000u;
    } else if (d->cull_mode == I9100_MALI_3D_CULL_FRONT) {
        prim_setup |= d->front_ccw ? 0x00020000u : 0x00040000u;
    }
    if (d->index_bytes == 1u) {
        prim_setup |= (1u << 9);
    } else if (d->index_bytes == 2u) {
        prim_setup |= (2u << 9);
    }
    emit_plbu(plbu_cmd, &idx, prim_setup, 0x1000010Bu);
    emit_plbu(plbu_cmd, &idx, 0x00000200u, 0x1000010Au);

    /* Depth range */
    emit_plbu(plbu_cmd, &idx, f32_to_u32(d->depth_near), 0x1000010Eu);
    emit_plbu(plbu_cmd, &idx, f32_to_u32(d->depth_far),  0x1000010Fu);

    /* RSW + Vertex Position Array */
    emit_plbu(plbu_cmd, &idx, d->rsw_va, 0x80000000u | (d->pos_out_va >> 4));

    /* Scissor */
    {
        uint32_t sx0 = d->scissor_minx;
        uint32_t sx1 = d->scissor_maxx - 1u;
        uint32_t sy0 = d->scissor_miny;
        uint32_t sy1 = d->scissor_maxy - 1u;
        uint32_t s_val = (sx0 & 0x7FFu) | ((sx1 & 0x7FFu) << 11) | ((sy0 & 0x3FFu) << 22);
        uint32_t s_cmd = 0x70000000u | ((sy0 >> 10) & 1u) | ((sy1 & 0x7FFu) << 1);
        emit_plbu(plbu_cmd, &idx, s_val, s_cmd);
    }

    /* Draw call: indexed (PLBU_CMD_INDICES + DRAW_ELEMENTS) or non-indexed (DRAW_ARRAYS) */
    if (d->index_bytes != 0u) {
        emit_plbu(plbu_cmd, &idx, d->index_buf_va, 0x10000101u); /* PLBU_CMD_INDICES */
        emit_plbu(plbu_cmd, &idx, d->vertex_count,
                  0x00200000u | ((d->prim_mode & 0xFu) << 24));  /* PLBU_CMD_DRAW_ELEMENTS */
    } else {
        emit_plbu(plbu_cmd, &idx, d->vertex_start,
                  ((d->prim_mode & 0xFu) << 24) | (d->vertex_count & 0xFFFFFFu));
    }

    /* Semaphore end + PLBU END */
    emit_plbu(plbu_cmd, &idx, 0x00010000u, 0x60000001u);
    emit_plbu(plbu_cmd, &idx, 0x00000000u, 0x50000000u);

    *out_words = idx;
    return I9100_MALI_3D_OK;
}

int i9100_mali_3d_pack_wb_depth_z24s8(const struct i9100_mali_3d_wb_depth_params *p,
                                      uint32_t out_wb[12])
{
    uint32_t i;
    if (!p || !out_wb || !p->target_va || (p->target_va & 0x3Fu) != 0u)
        return I9100_MALI_3D_ERR_INVAL;
    if (p->fb_w < 2u || p->fb_h < 2u || p->fb_w > 2048u || p->fb_h > 2048u)
        return I9100_MALI_3D_ERR_RANGE;
    if ((p->stride_bytes & 0x3Fu) != 0u || p->stride_bytes < p->fb_w * 4u)
        return I9100_MALI_3D_ERR_RANGE;

    for (i = 0u; i < 12u; ++i)
        out_wb[i] = 0u;

    /* Utgard PP WB1 Depth/Stencil Z24S8 descriptor (Mesa Lima lima_pp_wb_reg) */
    out_wb[0] = 0x00000001u;           /* type = 1 (depth/stencil writeback) */
    out_wb[1] = p->target_va;          /* mrt_addr */
    out_wb[2] = 0x0000000Eu;           /* pixel_format = Z24S8 (14) */
    out_wb[3] = 0x00000000u;           /* linear layout (downsampling=0, swap=0) */
    out_wb[4] = p->stride_bytes >> 3;  /* mrt_pitch in 8-byte units */
    return I9100_MALI_3D_OK;
}
