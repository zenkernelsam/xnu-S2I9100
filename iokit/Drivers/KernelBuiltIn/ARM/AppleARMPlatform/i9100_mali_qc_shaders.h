/*
 * Samsung Galaxy S2 GT-I9100 (Exynos 4210 / Mali-400 MP4 Utgard)
 * QuartzCore High-Frequency Native PP Microcode Catalog
 *
 * Freestanding C99 (-nostdinc safe, VFP=0, N_UNDF=0):
 * - No <stddef.h>, no <stdbool.h>, no libc, no runtime division/modulo.
 * - Ready for direct inclusion in XNU (i9100_mali_quad.c / i9100_mali_3d.c)
 *   and user-space I9100MaliGLDriver.
 * - Cross-checked against real GT-I9100 silicon (gpu30_fs_texture) and
 *   Mesa Lima Utgard PP VLIW ISA (ir/pp/codegen.h, codegen.c, disasm.c,
 *   genxml/common.xml).
 */

#ifndef I9100_MALI_QC_SHADERS_H
#define I9100_MALI_QC_SHADERS_H

#include <stdint.h>

#ifndef NULL
#define NULL ((void *)0)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Return codes for validator & RSW helper */
#define I9100_MALI_QC_OK             0
#define I9100_MALI_QC_ERR_INVAL     -1
#define I9100_MALI_QC_ERR_RANGE     -2
#define I9100_MALI_QC_ERR_COUNT     -3
#define I9100_MALI_QC_ERR_STOP      -4
#define I9100_MALI_QC_ERR_SYNC      -5
#define I9100_MALI_QC_ERR_PREFETCH  -6
#define I9100_MALI_QC_ERR_FIRST_LEN -7
#define I9100_MALI_QC_ERR_RESERVED  -8

/* Mali-400 Utgard PP VLIW control-word field bit positions (mesa-lima ir/pp/codegen.h) */
#define I9100_MALI_PP_FIELD_VARYING      (1U << 0)
#define I9100_MALI_PP_FIELD_SAMPLER      (1U << 1)
#define I9100_MALI_PP_FIELD_UNIFORM      (1U << 2)
#define I9100_MALI_PP_FIELD_VEC4_MUL     (1U << 3)
#define I9100_MALI_PP_FIELD_SCALAR_MUL   (1U << 4)
#define I9100_MALI_PP_FIELD_VEC4_ACC     (1U << 5)
#define I9100_MALI_PP_FIELD_SCALAR_ACC   (1U << 6)
#define I9100_MALI_PP_FIELD_COMBINE      (1U << 7)
#define I9100_MALI_PP_FIELD_TEMP_WRITE   (1U << 8)
#define I9100_MALI_PP_FIELD_BRANCH       (1U << 9)
#define I9100_MALI_PP_FIELD_VEC4_CONST0  (1U << 10)
#define I9100_MALI_PP_FIELD_VEC4_CONST1  (1U << 11)

/* Mali-400 Utgard RSW[10] varying type encodings (genxml/common.xml) */
#define I9100_MALI_VARYING_VEC4_FP32     0U
#define I9100_MALI_VARYING_VEC2_FP32     1U

/* Catalog shader IDs */
enum i9100_mali_qc_shader_id {
    I9100_QC_SHADER_SOLID_VCOL     = 0, /* Solid fill / untextured vertex-color */
    I9100_QC_SHADER_TEX0_COPY      = 1, /* Fast single-texture blit (silicon gpu30_fs_texture) */
    I9100_QC_SHADER_TEX0_MOD_VCOL  = 2, /* Single-texture * vertex-color tint */
    I9100_QC_SHADER_TEX0_A8_GLYPH  = 3, /* A8 alpha-mask glyph * foreground uniform color */
    I9100_QC_SHADER_DUAL_TEX_MASK  = 4, /* Single-pass dual-sampler: TEX0 RGBA * TEX1 alpha mask */
    I9100_QC_SHADER_3D_V3_LIT_TEX0 = 5, /* 3D V3 perspective TEX0 * vertex lighting + ambient */
    I9100_QC_SHADER_COUNT          = 6
};

/* Descriptor for a 32-byte aligned static Mali-400 Utgard PP shader */
struct i9100_mali_qc_shader_desc {
    uint32_t        id;
    const char     *name;
    const uint32_t *words;              /* 32-byte aligned static PP microcode */
    uint16_t        word_count;         /* Exact uint32_t instruction word count */
    uint16_t        byte_size;          /* Exact payload byte size (word_count << 2) */
    uint16_t        aligned_byte_size;  /* 32-byte aligned arena footprint */
    uint8_t         first_instr_len;    /* RSW[9] bits [4:0] (words[0] & 0x1F) */
    uint8_t         instr_count;        /* Number of VLIW instructions */
    uint8_t         sampler_count;      /* Number of hardware texture samplers (0..2) */
    uint8_t         varying_count;      /* Number of varying inputs (1..2) */
    uint8_t         varying_stride;     /* Vertex varying stride in bytes (8B aligned) */
    uint8_t         uniform_words;      /* 32-bit uniform words required (0 or 2 = vec4 fp16) */
    uint32_t        rsw10_varying_types;/* RSW[10] packed 3-bit varying types */
    uint32_t        rsw13_aux_base;     /* RSW[13] base (stride/samplers/uniforms/early-Z) */
    uint32_t        rsw14_aux_base;     /* RSW[14] base (uniform_bit when uniform_words > 0) */
};

/* Look up a static QuartzCore PP microcode descriptor by ID (NULL if out of range). */
const struct i9100_mali_qc_shader_desc *i9100_mali_qc_shader_get(uint32_t id);

/*
 * Validate Mali-400 Utgard PP VLIW instruction stream control words.
 * Checks field bit-sum -> word count, expected_first_len (if non-zero),
 * TEXLD sync bit, multi-instruction prefetch/next_count chaining,
 * reserved upper bits, and stop bit strictly on final instruction only.
 * Pure integer, zero division/modulo, freestanding safe.
 */
int i9100_mali_qc_pp_validate(const uint32_t *words,
                              uint32_t word_count,
                              uint32_t expected_first_len);

/*
 * Patch RSW words 9..15 for a catalog shader while preserving caller's blend/depth/stencil
 * configuration in words 0..8. Validates 32B shader_va alignment and 16B buffer alignments.
 */
int i9100_mali_qc_shader_patch_rsw(uint32_t shader_id,
                                   uint32_t shader_va,
                                   uint32_t uniform_va,
                                   uint32_t tex_list_va,
                                   uint32_t varying_va,
                                   uint8_t opaque_pixel_kill,
                                   uint32_t out_rsw[16]);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_QC_SHADERS_H */
