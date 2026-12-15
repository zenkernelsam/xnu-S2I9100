/*
 * Mali-400 MP4 (Utgard) 2D Textured Quad Compositor Core (freestanding C99):
 * - 64-byte lima_tex_desc linear BGRA8888 texture descriptor packer
 * - 64-byte RSW (Clear / Opaque Textured Quad / Premultiplied Source-Over Blend)
 * - Multi-quad (1..32) 6-vertex pos/UV + GP VS & PLBU command stream emitter
 */

#include "i9100_mali_quad.h"
#include "i9100_mali_f32int.h"

/* ============================ Bit Helpers ============================ */

/* read IEEE-754 bits of a float field (no arithmetic, no libcall) */
static inline uint32_t f32bits(float v)
{
    union {
        float f;
        uint32_t u;
    } conv;
    conv.f = v;
    return conv.u;
}

static inline void bits_to_f32store(float *dst, uint32_t bits)
{
    union {
        float f;
        uint32_t u;
    } conv;
    conv.u = bits;
    *dst = conv.f;
}


static uint32_t float_to_bits(float v)
{
    union {
        float f;
        uint32_t u;
    } conv;
    conv.f = v;
    return conv.u;
}

static int float_is_finite(float v)
{
    uint32_t u = float_to_bits(v);
    return (u & 0x7F800000U) != 0x7F800000U;
}

static void bit_pack(uint32_t words[16], uint32_t bit_pos, uint32_t width, uint32_t value)
{
    uint32_t mask = (width == 32U) ? 0xFFFFFFFFU : ((1U << width) - 1U);
    uint32_t v = value & mask;
    uint32_t word_idx = bit_pos >> 5;
    uint32_t shift = bit_pos & 31U;

    words[word_idx] |= (v << shift);
    if (shift + width > 32U) {
        words[word_idx + 1U] |= (v >> (32U - shift));
    }
}

/* ================= 1. 64-byte lima_tex_desc Packer ================== */

int i9100_mali_pack_tex_desc_bgra8888(const struct i9100_mali_tex_params *params,
                                      uint32_t out_desc[16])
{
    if (!params || !out_desc)
        return I9100_MALI_QUAD_ERR_INVAL;

    if (params->width < I9100_MALI_QUAD_MIN_TEX_DIM ||
        params->width > I9100_MALI_QUAD_MAX_TEX_DIM ||
        params->height < I9100_MALI_QUAD_MIN_TEX_DIM ||
        params->height > I9100_MALI_QUAD_MAX_TEX_DIM)
        return I9100_MALI_QUAD_ERR_RANGE;

    uint32_t min_stride = params->width * 4U;
    /* Wave 121B: Mali-400 PP lima_tex_desc stores raw byte stride (15 bits, has_stride=1)
     * and supports 8-byte aligned linear BGRA8888 source textures (e.g. iOS 6 IOSurfaces
     * 2x88 stride=16, 28x28 stride=112, 600x86 stride=2400). Base texel_va remains 64B-aligned. */
    if (params->stride < min_stride ||
        params->stride > I9100_MALI_QUAD_MAX_STRIDE ||
        (params->stride & 7U) != 0U)
        return I9100_MALI_QUAD_ERR_INVAL;

    if (!params->texel_va || (params->texel_va & 63U) != 0U)
        return I9100_MALI_QUAD_ERR_INVAL;

    if (params->filter != I9100_MALI_TEX_FILTER_NEAREST &&
        params->filter != I9100_MALI_TEX_FILTER_LINEAR)
        return I9100_MALI_QUAD_ERR_INVAL;

    if (params->unnorm_coords > 1U || params->wrap_s > 7U || params->wrap_t > 7U)
        return I9100_MALI_QUAD_ERR_INVAL;

    for (uint32_t i = 0U; i < 16U; i++)
        out_desc[i] = 0U;

    uint32_t is_nearest = (params->filter == I9100_MALI_TEX_FILTER_NEAREST) ? 1U : 0U;
    uint32_t va0 = params->texel_va >> 6; /* 26-bit 64B-aligned base address */

    /*
     * Exact lima_tex_desc bit layout matching generate_i9100_mali_shaders.py:
     *   [0..5]     format (6) = 0x16 (BGRA8888)
     *   [6]        flag1 (1) = 0
     *   [7]        swap_r_b (1) = 0
     *   [8..15]    unknown01 (8) = 0
     *   [16..30]   stride (15)
     *   [31]       unknown02 (1) = 0
     *   [32..38]   unknown11 (7) = 0
     *   [39]       unnorm_coords (1)
     *   [40]       unknown12 (1) = 0
     *   [41]       cube (1) = 0
     *   [42..43]   sampler_dim (2) = 1 (2D)
     *   [44..51]   min_lod (8) = 0
     *   [52..59]   max_lod (8) = 0
     *   [60..68]   lod_bias (9) = 8
     *   [69..71]   unknown21 (3) = 0
     *   [72]       has_stride (1) = 1
     *   [73..74]   min_mipfilter (2) = 0
     *   [75]       min_nearest (1)
     *   [76]       mag_nearest (1)
     *   [77..79]   wrap_s (3)
     *   [80..82]   wrap_t (3)
     *   [83..85]   wrap_r (3) = 1 (CLAMP_TO_EDGE)
     *   [86..98]   width (13)
     *   [99..111]  height (13)
     *   [112..124] depth (13) = 1
     *   [125..188] border_rgba (64) = 0
     *   [189..204] unknown51+unknown61 (16) = 0
     *   [205..206] layout (2) = 0 (linear)
     *   [207..221] unknown62 (15) = 0
     *   [222..247] va0 (26) = texel_va >> 6
     */
    bit_pack(out_desc, 0U,   6U, 0x16U);
    bit_pack(out_desc, 16U, 15U, params->stride);
    bit_pack(out_desc, 39U,  1U, params->unnorm_coords);
    bit_pack(out_desc, 42U,  2U, 1U);
    /* Mesa Lima lima_texture.c:216: +0.5 (8 in 5.4 fixed point) for NEAREST, 0 for LINEAR */
    bit_pack(out_desc, 60U,  9U, is_nearest ? 8U : 0U);
    bit_pack(out_desc, 72U,  1U, 1U);
    bit_pack(out_desc, 75U,  1U, is_nearest);
    bit_pack(out_desc, 76U,  1U, is_nearest);
    bit_pack(out_desc, 77U,  3U, params->wrap_s);
    bit_pack(out_desc, 80U,  3U, params->wrap_t);
    bit_pack(out_desc, 83U,  3U, I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE);
    bit_pack(out_desc, 86U, 13U, params->width);
    bit_pack(out_desc, 99U, 13U, params->height);
    bit_pack(out_desc, 112U, 13U, 1U);
    bit_pack(out_desc, 222U, 26U, va0);

    return I9100_MALI_QUAD_OK;
}

/* ==================== 2. RSW (16 x uint32) Packers ================== */

int i9100_mali_pack_rsw_clear(uint32_t clear_shader_va, uint32_t out_rsw[16])
{
    if (!out_rsw || !clear_shader_va || (clear_shader_va & 3U) != 0U)
        return I9100_MALI_QUAD_ERR_INVAL;

    for (uint32_t i = 0U; i < 16U; i++)
        out_rsw[i] = 0U;

    out_rsw[8]  = 0x0000F008U;
    out_rsw[9]  = clear_shader_va;
    out_rsw[13] = 0x00000100U;
    return I9100_MALI_QUAD_OK;
}

int i9100_mali_pack_rsw_quad_blend(uint32_t fs_tex_va,
                                   uint32_t tex_list_va,
                                   uint32_t uv_varying_va,
                                   uint32_t blend_mode,
                                   uint32_t out_rsw[16])
{
    uint32_t i;
    uint32_t rsw2;
    uint32_t rsw13;

    if (!out_rsw || !fs_tex_va || !tex_list_va || !uv_varying_va)
        return I9100_MALI_QUAD_ERR_INVAL;
    if ((fs_tex_va & 0x1FU) != 0U || (tex_list_va & 3U) != 0U ||
        (uv_varying_va & 0xFU) != 0U)
        return I9100_MALI_QUAD_ERR_INVAL;
    if (blend_mode > I9100_MALI_QUAD_BLEND_MAX)
        return I9100_MALI_QUAD_ERR_RANGE;

    for (i = 0U; i < 16U; i++)
        out_rsw[i] = 0U;

    /*
     * Mali-400 Utgard PP RSW[2] (alpha_blending, Mesa Lima bit layout):
     *   [2:0]   op_rgb    = 2 (ADD)
     *   [5:3]   op_alpha  = 2 (ADD)
     *   [10:6]  src_rgb   (5-bit: 0=SRC_C, 1=DST_C, 3=ZERO, 11=ONE,
     *                      16=SRC_A, 17=DST_A, 24=INV_SRC_A, 25=INV_DST_A)
     *   [15:11] dst_rgb   (5-bit)
     *   [19:16] src_alpha (4-bit: 0=SRC_A, 1=DST_A, 3=ZERO, 8=INV_SRC_A, 9=INV_DST_A, 11=ONE)
     *   [23:20] dst_alpha (4-bit)
     *   [31:24] 0xFC      (silicon-verified RGBA write mask / upper flags)
     * RSW[13]: 0x5322 opaque (pixel-kill enabled), 0x4322 blended (pixel-kill disabled).
     */
    rsw13 = 0x00004322U;
    switch (blend_mode) {
    case I9100_MALI_QUAD_BLEND_SRC_COPY:
        /* ONE, ZERO / ONE, ZERO (matches silicon-verified 0xFC3B1AD2U) */
        rsw2  = 0xFC3B1AD2U;
        rsw13 = 0x00005322U;
        break;
    case I9100_MALI_QUAD_BLEND_SRC_OVER:
        /* SRC_ALPHA(16), INV_SRC_ALPHA(24) / SRC_ALPHA(0), INV_SRC_ALPHA(8) */
        rsw2 = 0xFC000000U | 2U | (2U << 3) | (16U << 6) | (24U << 11) | (0U << 16) | (8U << 20);
        break;
    case I9100_MALI_QUAD_BLEND_PREMUL_SRC_OVER:
        /* ONE(11), INV_SRC_ALPHA(24) / ONE(11), INV_SRC_ALPHA(8) */
        rsw2 = 0xFC000000U | 2U | (2U << 3) | (11U << 6) | (24U << 11) | (11U << 16) | (8U << 20);
        break;
    case I9100_MALI_QUAD_BLEND_DST_IN:
        /* ZERO(3), SRC_ALPHA(16) / ZERO(3), SRC_ALPHA(0) */
        rsw2 = 0xFC000000U | 2U | (2U << 3) | (3U << 6) | (16U << 11) | (3U << 16) | (0U << 20);
        break;
    case I9100_MALI_QUAD_BLEND_DST_OUT:
        /* ZERO(3), INV_SRC_ALPHA(24) / ZERO(3), INV_SRC_ALPHA(8) */
        rsw2 = 0xFC000000U | 2U | (2U << 3) | (3U << 6) | (24U << 11) | (3U << 16) | (8U << 20);
        break;
    case I9100_MALI_QUAD_BLEND_SRC_IN:
        /* DST_ALPHA(17), ZERO(3) / DST_ALPHA(1), ZERO(3) */
        rsw2 = 0xFC000000U | 2U | (2U << 3) | (17U << 6) | (3U << 11) | (1U << 16) | (3U << 20);
        break;
    case I9100_MALI_QUAD_BLEND_SRC_OVER_SEP_A:
        /* SRC_ALPHA(16), INV_SRC_ALPHA(24) / ONE(11), INV_SRC_ALPHA(8) */
        rsw2 = 0xFC000000U | 2U | (2U << 3) | (16U << 6) | (24U << 11) | (11U << 16) | (8U << 20);
        break;
    case I9100_MALI_QUAD_BLEND_DST_OVER:
        /* INV_DST_ALPHA(25), ONE(11) / INV_DST_ALPHA(9), ONE(11) */
        rsw2 = 0xFC000000U | 2U | (2U << 3) | (25U << 6) | (11U << 11) | (9U << 16) | (11U << 20);
        break;
    case I9100_MALI_QUAD_BLEND_ADDITIVE:
        /* ONE(11), ONE(11) / ONE(11), ONE(11) */
        rsw2 = 0xFC000000U | 2U | (2U << 3) | (11U << 6) | (11U << 11) | (11U << 16) | (11U << 20);
        break;
    case I9100_MALI_QUAD_BLEND_SRC_ATOP:
        /* DST_ALPHA(17), INV_SRC_ALPHA(24) / DST_ALPHA(1), INV_SRC_ALPHA(8) */
        rsw2 = 0xFC000000U | 2U | (2U << 3) | (17U << 6) | (24U << 11) | (1U << 16) | (8U << 20);
        break;
    case I9100_MALI_QUAD_BLEND_MULTIPLY:
        /* DST_COLOR(1), ZERO(3) / DST_ALPHA(1), ZERO(3) */
        rsw2 = 0xFC000000U | 2U | (2U << 3) | (1U << 6) | (3U << 11) | (1U << 16) | (3U << 20);
        break;
    default:
        return I9100_MALI_QUAD_ERR_RANGE;
    }

    out_rsw[2]  = rsw2;
    out_rsw[3]  = 0x0000003EU;
    out_rsw[4]  = 0xFFFF0000U;
    out_rsw[5]  = 0xFF000007U;
    out_rsw[6]  = 0xFF000007U;
    out_rsw[7]  = 0x0000FFFFU;
    out_rsw[8]  = 0x0000F807U;
    out_rsw[9]  = fs_tex_va | 6U;
    out_rsw[10] = 0x00000001U;
    out_rsw[12] = tex_list_va;
    out_rsw[13] = rsw13;
    out_rsw[15] = uv_varying_va;
    return I9100_MALI_QUAD_OK;
}

int i9100_mali_pack_rsw_quad(uint32_t fs_tex_va,
                             uint32_t tex_list_va,
                             uint32_t uv_varying_va,
                             uint8_t blend_premul,
                             uint32_t out_rsw[16])
{
    return i9100_mali_pack_rsw_quad_blend(
        fs_tex_va, tex_list_va, uv_varying_va,
        blend_premul ? I9100_MALI_QUAD_BLEND_PREMUL_SRC_OVER : I9100_MALI_QUAD_BLEND_SRC_COPY,
        out_rsw);
}

/* ========== 3. Multi-Quad Vertex/UV + GP VS/PLBU Emitter ============ */

uint32_t i9100_mali_quad_plbu_words(uint32_t quad_count)
{
    if (!quad_count || quad_count > I9100_MALI_QUAD_MAX_BATCH)
        return 0U;
    /*
     * 18 words frame/draw setup:
     *   VIEWPORT_LEFT/RIGHT/BOTTOM/TOP (8) + ARRAYS_SEMAPHORE_BEGIN (2) +
     *   PRIMITIVE_SETUP (2) + UNKNOWN1 (2) + DEPTH_RANGE_NEAR/FAR (4)
     * + 6 words per quad:
     *   RSW_VERTEX_ARRAY (2) + SCISSORS (2) + DRAW_ARRAYS (2)
     * + 4 words frame end:
     *   ARRAYS_SEMAPHORE_END (2) + END (2)
     */
    return 22U + 6U * quad_count;
}

static void emit_cmd(uint32_t *buf, uint32_t *idx, uint32_t val, uint32_t cmd)
{
    buf[(*idx)++] = val;
    buf[(*idx)++] = cmd;
}

int i9100_mali_emit_quad_batch(uint32_t fb_w,
                               uint32_t fb_h,
                               const struct i9100_mali_quad_desc *quads,
                               uint32_t quad_count,
                               const struct i9100_mali_quad_batch_addrs *addrs,
                               struct i9100_mali_quad_batch_out *out)
{
    if (!quads || !addrs || !out || !out->pos_in || !out->uv_in ||
        !out->vs_cmd || !out->plbu_cmd)
        return I9100_MALI_QUAD_ERR_INVAL;

    if (!fb_w || !fb_h || fb_w > I9100_MALI_QUAD_MAX_FB_DIM ||
        fb_h > I9100_MALI_QUAD_MAX_FB_DIM)
        return I9100_MALI_QUAD_ERR_RANGE;

    if (!quad_count || quad_count > I9100_MALI_QUAD_MAX_BATCH)
        return I9100_MALI_QUAD_ERR_RANGE;

    /* Validate GPU VA alignments */
    if (!addrs->unif_va || (addrs->unif_va & 0xFU) != 0U ||
        !addrs->vs_uv_va || (addrs->vs_uv_va & 0x3FU) != 0U ||
        !addrs->pos_in_va || (addrs->pos_in_va & 0xFU) != 0U ||
        !addrs->uv_in_va || (addrs->uv_in_va & 0xFU) != 0U ||
        !addrs->pos_out_va || (addrs->pos_out_va & 0x3FU) != 0U ||
        !addrs->uv_out_va || (addrs->uv_out_va & 0x3FU) != 0U ||
        !addrs->attr_in_va || (addrs->attr_in_va & 0xFU) != 0U ||
        !addrs->attr_out_va || (addrs->attr_out_va & 0xFU) != 0U)
        return I9100_MALI_QUAD_ERR_INVAL;

    /* Check buffer capacities before writing anything */
    uint32_t needed_floats = quad_count * I9100_MALI_QUAD_FLOATS_PER_QUAD;
    uint32_t needed_plbu = i9100_mali_quad_plbu_words(quad_count);
    if (out->pos_in_cap < needed_floats ||
        out->uv_in_cap < needed_floats ||
        out->vs_cmd_cap < I9100_MALI_QUAD_VS_CMD_WORDS ||
        out->plbu_cmd_cap < needed_plbu)
        return I9100_MALI_QUAD_ERR_NOMEM;

    /* Pass 1: validate every quad before mutating output buffers */
    for (uint32_t q = 0U; q < quad_count; q++) {
        const struct i9100_mali_quad_desc *qd = &quads[q];
        if (!qd->rsw_va || (qd->rsw_va & 0x3FU) != 0U)
            return I9100_MALI_QUAD_ERR_INVAL;
        if (!float_is_finite(qd->dst_x) || !float_is_finite(qd->dst_y) ||
            !float_is_finite(qd->dst_w) || !float_is_finite(qd->dst_h) ||
            !float_is_finite(qd->u0) || !float_is_finite(qd->v0) ||
            !float_is_finite(qd->u1) || !float_is_finite(qd->v1))
            return I9100_MALI_QUAD_ERR_INVAL;
        if (f32i_leq_zero(f32bits(qd->dst_w)) || f32i_leq_zero(f32bits(qd->dst_h)))
            return I9100_MALI_QUAD_ERR_RANGE;
        if (!f32i_is_finite(f32i_add_bits(f32bits(qd->dst_x), f32bits(qd->dst_w))) ||
            !f32i_is_finite(f32i_add_bits(f32bits(qd->dst_y), f32bits(qd->dst_h))))
            return I9100_MALI_QUAD_ERR_RANGE;

        if (qd->uv_in_pixels) {
            if (qd->tex_width < I9100_MALI_QUAD_MIN_TEX_DIM ||
                qd->tex_width > I9100_MALI_QUAD_MAX_TEX_DIM ||
                qd->tex_height < I9100_MALI_QUAD_MIN_TEX_DIM ||
                qd->tex_height > I9100_MALI_QUAD_MAX_TEX_DIM)
                return I9100_MALI_QUAD_ERR_RANGE;
        }

        if (qd->has_scissor) {
            if (qd->scissor_minx >= qd->scissor_maxx ||
                qd->scissor_miny >= qd->scissor_maxy ||
                qd->scissor_maxx > fb_w ||
                qd->scissor_maxy > fb_h)
                return I9100_MALI_QUAD_ERR_RANGE;
        }
    }

    /* Pass 2: emit 6-vertex position & UV buffers per quad */
    for (uint32_t q = 0U; q < quad_count; q++) {
        const struct i9100_mali_quad_desc *qd = &quads[q];
        uint32_t x0 = f32bits(qd->dst_x);
        uint32_t y0 = f32bits(qd->dst_y);
        uint32_t x1 = f32i_add_bits(x0, f32bits(qd->dst_w));
        uint32_t y1 = f32i_add_bits(y0, f32bits(qd->dst_h));

        uint32_t u0 = f32bits(qd->u0);
        uint32_t v0 = f32bits(qd->v0);
        uint32_t u1 = f32bits(qd->u1);
        uint32_t v1 = f32bits(qd->v1);
        if (qd->uv_in_pixels) {
            uint32_t inv_w = f32i_div_bits(0x3F800000U, u32_to_f32_bits(qd->tex_width));
            uint32_t inv_h = f32i_div_bits(0x3F800000U, u32_to_f32_bits(qd->tex_height));
            u0 = f32i_mul_bits(u0, inv_w);
            u1 = f32i_mul_bits(u1, inv_w);
            v0 = f32i_mul_bits(v0, inv_h);
            v1 = f32i_mul_bits(v1, inv_h);
        }

        /* Two CCW triangles covering [x0, x1] x [y0, y1] (bit patterns) */
        const uint32_t px[6] = { x0, x1, x0, x1, x1, x0 };
        const uint32_t py[6] = { y0, y0, y1, y0, y1, y1 };
        const uint32_t tu[6] = { u0, u1, u0, u1, u1, u0 };
        const uint32_t tv[6] = { v0, v0, v1, v0, v1, v1 };

        float *p_dst = out->pos_in + q * I9100_MALI_QUAD_FLOATS_PER_QUAD;
        float *u_dst = out->uv_in + q * I9100_MALI_QUAD_FLOATS_PER_QUAD;
        for (uint32_t v = 0U; v < I9100_MALI_QUAD_VERTS_PER_QUAD; v++) {
            bits_to_f32store(&p_dst[v * 4U + 0U], px[v]);
            bits_to_f32store(&p_dst[v * 4U + 1U], py[v]);
            bits_to_f32store(&p_dst[v * 4U + 2U], 0x00000000U);  /* 0.0f */
            bits_to_f32store(&p_dst[v * 4U + 3U], 0x3F800000U);  /* 1.0f */

            bits_to_f32store(&u_dst[v * 4U + 0U], tu[v]);
            bits_to_f32store(&u_dst[v * 4U + 1U], tv[v]);
            bits_to_f32store(&u_dst[v * 4U + 2U], 0x00000000U);
            bits_to_f32store(&u_dst[v * 4U + 3U], 0x00000000U);
        }
        for (uint32_t v = I9100_MALI_QUAD_VERTS_PER_QUAD; v < I9100_MALI_QUAD_STRIDE_VERTS; v++) {
            bits_to_f32store(&p_dst[v * 4U + 0U], 0x00000000U);
            bits_to_f32store(&p_dst[v * 4U + 1U], 0x00000000U);
            bits_to_f32store(&p_dst[v * 4U + 2U], 0x00000000U);
            bits_to_f32store(&p_dst[v * 4U + 3U], 0x3F800000U);
            bits_to_f32store(&u_dst[v * 4U + 0U], 0x00000000U);
            bits_to_f32store(&u_dst[v * 4U + 1U], 0x00000000U);
            bits_to_f32store(&u_dst[v * 4U + 2U], 0x00000000U);
            bits_to_f32store(&u_dst[v * 4U + 3U], 0x00000000U);
        }
    }

    /* Attribute descriptor tables (matches i9100_mali.c 0x2a00 / 0x2a40) */
    if (out->attr_in) {
        out->attr_in[0] = addrs->pos_in_va;
        out->attr_in[1] = 0x00008003U;
        out->attr_in[2] = addrs->uv_in_va;
        out->attr_in[3] = 0x00008001U;
    }
    if (out->attr_out) {
        out->attr_out[0] = addrs->pos_out_va;
        out->attr_out[1] = 0x00008020U;
        out->attr_out[2] = addrs->uv_out_va;
        out->attr_out[3] = 0x00008001U;
    }

    /* GP VS command stream (matches i9100_mali.c 0x2d80, 24 uint32_t) */
    uint32_t vcount = quad_count * I9100_MALI_QUAD_STRIDE_VERTS;
    uint32_t vi = 0U;
    emit_cmd(out->vs_cmd, &vi, 0x00028000U,       0x50000000U);
    emit_cmd(out->vs_cmd, &vi, 0x00000001U,       0x50000000U);
    emit_cmd(out->vs_cmd, &vi, addrs->unif_va,    0x30020000U);
    emit_cmd(out->vs_cmd, &vi, addrs->vs_uv_va,   0x40030000U);
    emit_cmd(out->vs_cmd, &vi, 0x00200800U,       0x10000040U);
    emit_cmd(out->vs_cmd, &vi, 0x01000100U,       0x10000042U);
    emit_cmd(out->vs_cmd, &vi, 0x00000003U,       0x10000041U);
    emit_cmd(out->vs_cmd, &vi, addrs->attr_in_va, 0x20040000U);
    emit_cmd(out->vs_cmd, &vi, addrs->attr_out_va, 0x20040008U);
    emit_cmd(out->vs_cmd, &vi, (vcount << 24),    (vcount >> 8));
    emit_cmd(out->vs_cmd, &vi, 0x00000000U,       0x60000000U);
    emit_cmd(out->vs_cmd, &vi, 0x00000000U,       0x50000000U);
    out->vs_cmd_words = vi;

    /* GP PLBU draw command stream */
    uint32_t pi = 0U;
    /* VIEWPORT_LEFT / RIGHT / BOTTOM / TOP */
    emit_cmd(out->plbu_cmd, &pi, float_to_bits(0.0f),        0x10000107U);
    emit_cmd(out->plbu_cmd, &pi, u32_to_f32_bits(fb_w), 0x10000108U);
    emit_cmd(out->plbu_cmd, &pi, float_to_bits(0.0f),        0x10000105U);
    emit_cmd(out->plbu_cmd, &pi, u32_to_f32_bits(fb_h), 0x10000106U);
    /* ARRAYS_SEMAPHORE_BEGIN */
    emit_cmd(out->plbu_cmd, &pi, 0x00010002U, 0x60000000U);
    /* PRIMITIVE_SETUP */
    emit_cmd(out->plbu_cmd, &pi, 0x00002200U, 0x1000010BU);
    /* UNKNOWN1 */
    emit_cmd(out->plbu_cmd, &pi, 0x00000000U, 0x1000010AU);
    /* DEPTH_RANGE_NEAR (0.0f) / FAR (1.0f) */
    emit_cmd(out->plbu_cmd, &pi, 0x00000000U, 0x1000010EU);
    emit_cmd(out->plbu_cmd, &pi, 0x3F800000U, 0x1000010FU);

    for (uint32_t q = 0U; q < quad_count; q++) {
        const struct i9100_mali_quad_desc *qd = &quads[q];
        uint32_t minx = qd->has_scissor ? qd->scissor_minx : 0U;
        uint32_t maxx = qd->has_scissor ? qd->scissor_maxx : fb_w;
        uint32_t miny = qd->has_scissor ? qd->scissor_miny : 0U;
        uint32_t maxy = qd->has_scissor ? qd->scissor_maxy : fb_h;
        uint32_t count = I9100_MALI_QUAD_STRIDE_VERTS;
        /* Wave 117A-r3: Mali-400 PLB tile lists encode gl_pos >> 6 (64B-aligned)
         * and PP fetches vertices 0..5 relative to each draw's RSW_VERTEX_ARRAY
         * and varyings_address base, while GP VS<->PLBU semaphore requires total
         * PLBU drawn vertices == VS shaded vertices. Pad each quad to 12 verts
         * (192B = 3*64B: 2 real tris + 2 zero-area culled tris) and draw count=12
         * with start=0 so every quad_pos_va & uv_varying_va is 64B-aligned AND
         * VS/PLBU vertex counts match 1:1 (preventing GP_IRQ_HANG 0x20). */
        uint32_t quad_pos_va = addrs->pos_out_va + q * I9100_MALI_QUAD_STRIDE_BYTES;

        /* RSW_VERTEX_ARRAY */
        emit_cmd(out->plbu_cmd, &pi, qd->rsw_va,
                 0x80000000U | (quad_pos_va >> 4));
        /* SCISSORS (unconditional per draw to prevent cross-draw state bleed) */
        emit_cmd(out->plbu_cmd, &pi,
                 ((minx & 0x3U) << 30) | (((maxy - 1U) & 0x7FFFU) << 15) | (miny & 0x7FFFU),
                 0x70000000U | (((maxx - 1U) & 0x7FFFU) << 13) | ((minx >> 2) & 0x1FFFU));
        /* DRAW_ARRAYS(mode=4 TRIANGLES, start=0, count=12) */
        emit_cmd(out->plbu_cmd, &pi,
                 (count << 24),
                 (4U << 16) | (count >> 8));
    }

    /* ARRAYS_SEMAPHORE_END + PLBU_CMD_END */
    emit_cmd(out->plbu_cmd, &pi, 0x00010001U, 0x60000000U);
    emit_cmd(out->plbu_cmd, &pi, 0x00000000U, 0x50000000U);
    out->plbu_cmd_words = pi;

    return I9100_MALI_QUAD_OK;
}

/* ======== 4. Dirty-Tile Partial Rendering 4-PP Stream Wrapper ======= */

int i9100_mali_quad_emit_dirty_pp_streams(
    const struct i9100_mali_dirty_fb_geom *geom,
    const struct i9100_mali_dirty_rect *quad_rects,
    uint32_t quad_count,
    const struct i9100_mali_dirty_rect *scissor,
    uint8_t has_full_clear,
    uint32_t num_pp,
    uint32_t plb_va,
    uint32_t *stream_buf,
    uint32_t buf_bytes,
    uint32_t out_offsets[I9100_MALI_DT_MAX_PP],
    uint32_t out_word_counts[I9100_MALI_DT_MAX_PP],
    struct i9100_mali_dirty_tile_box *out_box,
    struct i9100_mali_dirty_pp_telemetry *out_tel)
{
    struct i9100_mali_dirty_tile_box local_box;
    int rc;

    if (!geom)
        return I9100_MALI_DT_ERR_INVAL;

    rc = i9100_mali_dirty_calc_box(geom->width, geom->height,
                                   quad_rects, quad_count,
                                   scissor, has_full_clear, &local_box);
    if (rc != I9100_MALI_DT_OK)
        return rc;

    if (out_box)
        *out_box = local_box;

    return i9100_mali_dirty_emit_pp_streams(geom, &local_box, num_pp, plb_va,
                                            stream_buf, buf_bytes,
                                            out_offsets, out_word_counts, out_tel);
}
