/*
 * Samsung Galaxy S2 GT-I9100 (Exynos 4210 / Mali-400 MP4 Utgard)
 * QuartzCore High-Frequency Native PP Microcode Catalog Implementation
 *
 * Strictly freestanding C99 (-nostdinc safe, VFP=0, N_UNDF=0).
 */

#include "i9100_mali_qc_shaders.h"

/*
 * Exact Mesa Lima Utgard PP VLIW field bit-widths (ir/pp/codegen.c & disasm.c):
 *   [0] varying=34, [1] sampler=62, [2] uniform=41, [3] vec4_mul=43,
 *   [4] scalar_mul=30, [5] vec4_acc=44, [6] scalar_acc=31, [7] combine=30,
 *   [8] temp_write=41, [9] branch=73, [10] vec4_const0=64, [11] vec4_const1=64
 */
static const uint8_t g_pp_field_bit_widths[12] = {
    34U, 62U, 41U, 43U, 30U, 44U, 31U, 30U, 41U, 73U, 64U, 64U
};

/*
 * 1. I9100_QC_SHADER_SOLID_VCOL (1 instr, 3 words, 12 B, first_len=3)
 *    Instr 0 [stop=1, sync=0, fields=varying]:
 *      ld_var $0.xyzw v[0] (vec4 fp32 -> gl_FragColor)
 */
static const uint32_t g_qc_pp_solid_vcol[3] __attribute__((aligned(32))) = {
    0x000000a3U, 0xf0003c60U, 0x00000000U
};

/*
 * 2. I9100_QC_SHADER_TEX0_COPY (1 instr, 6 words, 24 B, first_len=6)
 *    Exact GT-I9100 silicon-verified gpu30_fs_texture from i9100_mali_shaders.h.
 *    Instr 0 [stop=1, sync=1, fields=varying|sampler|vec4_acc]:
 *      ld_coords ^texcoord.xy v[0], texld ^tex 0, mov.v1 $0.xyzw ^tex.xyzw
 */
static const uint32_t g_qc_pp_tex0_copy[6] __attribute__((aligned(32))) = {
    0x000011e6U, 0x3f003c20U, 0x00000000U, 0x39001000U, 0x00000e4eU, 0x000007cfU
};

/*
 * 3. I9100_QC_SHADER_TEX0_MOD_VCOL (2 instrs, 9 words, 36 B, first_len=3)
 *    Instr 0 [stop=0, sync=0, prefetch=1, next=6, fields=varying]:
 *      ld_var $1.xyzw v[1] (vec4 fp32 vertex tint)
 *    Instr 1 [stop=1, sync=1, fields=varying|sampler|vec4_mul]:
 *      ld_coords ^texcoord.xy v[0], texld ^tex 0, mul.v0 $0.xyzw ^tex.xyzw $1.xyzw
 */
static const uint32_t g_qc_pp_tex0_mod_vcol[9] __attribute__((aligned(32))) = {
    0x02300083U, 0xf1043c60U, 0x00000000U,
    0x000005e6U, 0x3f003c20U, 0x00000000U, 0x39001000U, 0x03904e4eU, 0x0000000fU
};

/*
 * 4. I9100_QC_SHADER_TEX0_A8_GLYPH (1 instr, 7 words, 28 B, first_len=7)
 *    Instr 0 [stop=1, sync=1, fields=varying|sampler|uniform|vec4_mul]:
 *      ld_coords ^texcoord.xy v[0], texld ^tex 0 (A8 -> alpha in .w),
 *      ld_uni ^uni u[0] (vec4 fp16 fg RGBA), mul.v0 $0.xyzw ^uni.xyzw ^tex.wwww
 */
static const uint32_t g_qc_pp_tex0_a8_glyph[7] __attribute__((aligned(32))) = {
    0x000007e7U, 0x3f003c20U, 0x00000000U, 0x39001000U,
    0x00000800U, 0xff1c9e00U, 0x00001e07U
};

/*
 * 5. I9100_QC_SHADER_DUAL_TEX_MASK (2 instrs, 12 words, 48 B, first_len=6)
 *    Single-pass hardware dual-sampler: TEX0 RGBA * TEX1 A8/RGBA alpha mask.
 *    Instr 0 [stop=0, sync=1, prefetch=1, next=6, fields=varying|sampler|vec4_acc]:
 *      ld_coords ^texcoord.xy v[0], texld ^tex 0, mov.v1 $1.xyzw ^tex.xyzw
 *    Instr 1 [stop=1, sync=1, fields=varying|sampler|vec4_mul]:
 *      ld_coords ^texcoord.xy v[1], texld ^tex 1, mul.v0 $0.xyzw $1.xyzw ^tex.wwww
 */
static const uint32_t g_qc_pp_dual_tex_mask[12] __attribute__((aligned(32))) = {
    0x023011c6U, 0x3f003c20U, 0x00000000U, 0x39001000U, 0x10000e4eU, 0x000007cfU,
    0x000005e6U, 0x3f043c20U, 0x00000000U, 0x39001001U, 0x03ff8e41U, 0x0000000fU
};

/*
 * 6. I9100_QC_SHADER_3D_V3_LIT_TEX0 (2 instrs, 11 words, 44 B, first_len=3)
 *    3D V3 perspective-correct TEX0 * interpolated vertex lighting + ambient clamp [0,1].
 *    Instr 0 [stop=0, sync=0, prefetch=1, next=8, fields=varying]:
 *      ld_var $1.xyzw v[1] (vec4 fp32 diffuse light)
 *    Instr 1 [stop=1, sync=1, fields=varying|sampler|uniform|vec4_mul|vec4_acc]:
 *      ld_coords ^texcoord.xy v[0], texld ^tex 0, ld_uni ^uni u[0] (ambient fp16),
 *      mul.v0 ^vmul ^tex.xyzw $1.xyzw, add.sat.v1 $0.xyzw ^vmul ^uni.xyzw
 */
static const uint32_t g_qc_pp_3d_v3_lit_tex0[11] __attribute__((aligned(32))) = {
    0x02400083U, 0xf1043c60U, 0x00000000U,
    0x000017e8U, 0x3f003c20U, 0x00000000U, 0x39001000U,
    0x00000800U, 0x209c9c00U, 0xe4000007U, 0x81f0393cU
};

static const struct i9100_mali_qc_shader_desc g_qc_shader_catalog[I9100_QC_SHADER_COUNT] = {
    {
        I9100_QC_SHADER_SOLID_VCOL,
        "SOLID_VCOL",
        g_qc_pp_solid_vcol,
        3U, 12U, 32U,
        3U, 1U, 0U, 1U, 16U, 0U,
        I9100_MALI_VARYING_VEC4_FP32,
        0x00000302U,
        0x00000000U
    },
    {
        I9100_QC_SHADER_TEX0_COPY,
        "TEX0_COPY",
        g_qc_pp_tex0_copy,
        6U, 24U, 32U,
        6U, 1U, 1U, 1U, 16U, 0U,
        I9100_MALI_VARYING_VEC2_FP32,
        0x00004322U,
        0x00000000U
    },
    {
        I9100_QC_SHADER_TEX0_MOD_VCOL,
        "TEX0_MOD_VCOL",
        g_qc_pp_tex0_mod_vcol,
        9U, 36U, 64U,
        3U, 2U, 1U, 2U, 32U, 0U,
        I9100_MALI_VARYING_VEC2_FP32 | (I9100_MALI_VARYING_VEC4_FP32 << 3),
        0x00004324U,
        0x00000000U
    },
    {
        I9100_QC_SHADER_TEX0_A8_GLYPH,
        "TEX0_A8_GLYPH",
        g_qc_pp_tex0_a8_glyph,
        7U, 28U, 32U,
        7U, 1U, 1U, 1U, 16U, 2U,
        I9100_MALI_VARYING_VEC2_FP32,
        0x000043A2U,
        0x00010000U
    },
    {
        I9100_QC_SHADER_DUAL_TEX_MASK,
        "DUAL_TEX_MASK",
        g_qc_pp_dual_tex_mask,
        12U, 48U, 64U,
        6U, 2U, 2U, 2U, 16U, 0U,
        I9100_MALI_VARYING_VEC2_FP32 | (I9100_MALI_VARYING_VEC2_FP32 << 3),
        0x00008322U,
        0x00000000U
    },
    {
        I9100_QC_SHADER_3D_V3_LIT_TEX0,
        "3D_V3_LIT_TEX0",
        g_qc_pp_3d_v3_lit_tex0,
        11U, 44U, 64U,
        3U, 2U, 1U, 2U, 32U, 2U,
        I9100_MALI_VARYING_VEC2_FP32 | (I9100_MALI_VARYING_VEC4_FP32 << 3),
        0x000043A4U,
        0x00010000U
    }
};

const struct i9100_mali_qc_shader_desc *i9100_mali_qc_shader_get(uint32_t id)
{
    if (id >= (uint32_t)I9100_QC_SHADER_COUNT) {
        return NULL;
    }
    return &g_qc_shader_catalog[id];
}

int i9100_mali_qc_pp_validate(const uint32_t *words,
                              uint32_t word_count,
                              uint32_t expected_first_len)
{
    uint32_t offset = 0U;
    uint32_t prev_next_count = 0U;
    uint32_t instr_seen = 0U;

    if (words == NULL || word_count == 0U || expected_first_len > 31U) {
        return I9100_MALI_QC_ERR_INVAL;
    }

    while (offset < word_count) {
        uint32_t ctrl = words[offset];
        uint32_t count = ctrl & 0x1FU;
        uint32_t stop = (ctrl >> 5) & 1U;
        uint32_t sync = (ctrl >> 6) & 1U;
        uint32_t fields = (ctrl >> 7) & 0xFFFU;
        uint32_t next_count = (ctrl >> 19) & 0x3FU;
        uint32_t prefetch = (ctrl >> 25) & 1U;
        uint32_t reserved = (ctrl >> 26) & 0x3FU;
        uint32_t field_bits = 0U;
        uint32_t calc_count;
        uint32_t i;
        uint32_t is_last;

        if (reserved != 0U) {
            return I9100_MALI_QC_ERR_RESERVED;
        }
        if (fields == 0U) {
            return I9100_MALI_QC_ERR_INVAL;
        }

        for (i = 0U; i < 12U; ++i) {
            if ((fields & (1U << i)) != 0U) {
                field_bits += (uint32_t)g_pp_field_bit_widths[i];
            }
        }

        /* Exact Mesa Lima align_to_word(field_bits) + 1 control word (no division) */
        calc_count = ((field_bits + 31U) >> 5) + 1U;
        if (count < 2U || count > 31U || count != calc_count) {
            return I9100_MALI_QC_ERR_COUNT;
        }
        if (offset + count > word_count) {
            return I9100_MALI_QC_ERR_COUNT;
        }
        if (offset == 0U && expected_first_len != 0U && count != expected_first_len) {
            return I9100_MALI_QC_ERR_FIRST_LEN;
        }
        if (prev_next_count != 0U && count != prev_next_count) {
            return I9100_MALI_QC_ERR_PREFETCH;
        }
        if ((fields & I9100_MALI_PP_FIELD_SAMPLER) != 0U && sync == 0U) {
            return I9100_MALI_QC_ERR_SYNC;
        }

        is_last = ((offset + count) == word_count) ? 1U : 0U;
        if (is_last != 0U) {
            if (stop == 0U) {
                return I9100_MALI_QC_ERR_STOP;
            }
            if (prefetch != 0U || next_count != 0U) {
                return I9100_MALI_QC_ERR_PREFETCH;
            }
        } else {
            if (stop != 0U) {
                return I9100_MALI_QC_ERR_STOP;
            }
            if (prefetch == 0U || next_count < 2U || next_count > 31U) {
                return I9100_MALI_QC_ERR_PREFETCH;
            }
            prev_next_count = next_count;
        }

        offset += count;
        instr_seen += 1U;
    }

    if (instr_seen == 0U || offset != word_count) {
        return I9100_MALI_QC_ERR_COUNT;
    }
    return I9100_MALI_QC_OK;
}

int i9100_mali_qc_shader_patch_rsw(uint32_t shader_id,
                                   uint32_t shader_va,
                                   uint32_t uniform_va,
                                   uint32_t tex_list_va,
                                   uint32_t varying_va,
                                   uint8_t opaque_pixel_kill,
                                   uint32_t out_rsw[16])
{
    const struct i9100_mali_qc_shader_desc *d = i9100_mali_qc_shader_get(shader_id);
    uint32_t rsw13;

    if (d == NULL || out_rsw == NULL) {
        return I9100_MALI_QC_ERR_INVAL;
    }
    if (shader_va == 0U || (shader_va & 0x1FU) != 0U) {
        return I9100_MALI_QC_ERR_INVAL;
    }
    if (d->varying_count != 0U && (varying_va == 0U || (varying_va & 0xFU) != 0U)) {
        return I9100_MALI_QC_ERR_INVAL;
    }
    if (d->sampler_count != 0U && (tex_list_va == 0U || (tex_list_va & 0xFU) != 0U)) {
        return I9100_MALI_QC_ERR_INVAL;
    }
    if (d->uniform_words != 0U && (uniform_va == 0U || (uniform_va & 0xFU) != 0U)) {
        return I9100_MALI_QC_ERR_INVAL;
    }

    rsw13 = d->rsw13_aux_base;
    if (opaque_pixel_kill != 0U) {
        rsw13 |= 0x00001000U;
    }

    out_rsw[9]  = shader_va | (uint32_t)(d->first_instr_len & 0x1FU);
    out_rsw[10] = d->rsw10_varying_types;
    out_rsw[11] = (d->uniform_words != 0U) ? uniform_va : 0x00000000U;
    out_rsw[12] = (d->sampler_count != 0U) ? tex_list_va : 0x00000000U;
    out_rsw[13] = rsw13;
    out_rsw[14] = d->rsw14_aux_base;
    out_rsw[15] = varying_va;
    return I9100_MALI_QC_OK;
}
