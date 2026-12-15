#ifndef I9100_MALI_QUAD_H
#define I9100_MALI_QUAD_H

#include <stdint.h>
#include "i9100_mali_dirty_tile.h"

#ifndef NULL
#define NULL ((void *)0)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Mali-400 MP4 (Utgard) 2D Textured Quad Compositor Core for GT-I9100 (Exynos 4210).
 * Pure freestanding C99: zero XNU/Darwin or libc headers required so it can be
 * verified under host ASan/UBSan and linked cleanly into AppleARMPlatform.
 *
 * Bit-exact against verified GT-I9100 GPU30/GPU31 bringup (i9100_mali.c &
 * i9100_mali_shaders.h) and Mesa Lima hardware descriptor encodings.
 */

#define I9100_MALI_QUAD_MIN_TEX_DIM   2U
#define I9100_MALI_QUAD_MAX_TEX_DIM   2048U
#define I9100_MALI_QUAD_MAX_FB_DIM    2048U
#define I9100_MALI_QUAD_MAX_STRIDE    32704U /* Max 64-byte aligned 15-bit stride */
#define I9100_MALI_QUAD_MAX_BATCH     32U
#define I9100_MALI_QUAD_VERTS_PER_QUAD  6U   /* 2 triangles drawn per quad */
#define I9100_MALI_QUAD_STRIDE_VERTS    12U  /* 6 active + 6 zero-area pad = 4 tris = 192B (64B-aligned & VS==PLBU count) */
#define I9100_MALI_QUAD_STRIDE_BYTES    192U /* 12 verts * 16B = 3 * 64B cache lines */
#define I9100_MALI_QUAD_FLOATS_PER_QUAD 48U  /* 12 verts * 4 floats (192B stride) */
#define I9100_MALI_QUAD_VS_CMD_WORDS  24U

/* Error codes (aligned with i9100_mali_v2.h conventions) */
enum {
    I9100_MALI_QUAD_OK         = 0,
    I9100_MALI_QUAD_ERR_INVAL  = -1,
    I9100_MALI_QUAD_ERR_NOMEM  = -2,
    I9100_MALI_QUAD_ERR_RANGE  = -3
};

/* Texture filtering & wrap constants */
enum {
    I9100_MALI_TEX_FILTER_NEAREST = 0,
    I9100_MALI_TEX_FILTER_LINEAR  = 1
};

enum {
    I9100_MALI_TEX_WRAP_REPEAT          = 0,
    I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE   = 1,
    I9100_MALI_TEX_WRAP_CLAMP           = 2,
    I9100_MALI_TEX_WRAP_CLAMP_TO_BORDER = 3,
    I9100_MALI_TEX_WRAP_MIRRORED_REPEAT = 4
};

/*
 * Linear BGRA8888 texture descriptor parameters (64-byte lima_tex_desc).
 * For gpu30_texture_desc equivalence:
 *   width=2, height=2, stride=64, texel_va=0x0100b400,
 *   filter=I9100_MALI_TEX_FILTER_NEAREST, unnorm_coords=0,
 *   wrap_s=I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE,
 *   wrap_t=I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE.
 */
struct i9100_mali_tex_params {
    uint32_t width;         /* 2..2048 */
    uint32_t height;        /* 2..2048 */
    uint32_t stride;        /* 64-byte aligned, >= width*4, <= 32704 */
    uint32_t texel_va;      /* Non-zero, 64-byte aligned GPU VA */
    uint8_t  filter;        /* I9100_MALI_TEX_FILTER_NEAREST / _LINEAR */
    uint8_t  unnorm_coords; /* 0 = normalized [0,1] UV, 1 = pixel coords */
    uint8_t  wrap_s;        /* 0..7 (typically I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE) */
    uint8_t  wrap_t;        /* 0..7 (typically I9100_MALI_TEX_WRAP_CLAMP_TO_EDGE) */
};

/* 64-byte lima_tex_desc linear BGRA8888 packer (16 x uint32_t) */
int i9100_mali_pack_tex_desc_bgra8888(const struct i9100_mali_tex_params *params,
                                      uint32_t out_desc[16]);

/* Porter-Duff blend modes for Mali-400 PP RSW[2] (1:1 with I9100_MALI_BLEND_*) */
enum {
    I9100_MALI_QUAD_BLEND_SRC_COPY        = 0,
    I9100_MALI_QUAD_BLEND_SRC_OVER        = 1,
    I9100_MALI_QUAD_BLEND_PREMUL_SRC_OVER = 2,
    I9100_MALI_QUAD_BLEND_DST_IN          = 3,
    I9100_MALI_QUAD_BLEND_DST_OUT         = 4,
    I9100_MALI_QUAD_BLEND_SRC_IN          = 5,
    I9100_MALI_QUAD_BLEND_SRC_OVER_SEP_A  = 6,
    I9100_MALI_QUAD_BLEND_DST_OVER        = 7,
    I9100_MALI_QUAD_BLEND_ADDITIVE        = 8,
    I9100_MALI_QUAD_BLEND_SRC_ATOP        = 9,
    I9100_MALI_QUAD_BLEND_MULTIPLY        = 10,
    I9100_MALI_QUAD_BLEND_MAX             = 10
};

/*
 * Pack Textured Quad RSW with explicit Porter-Duff blend_mode (0..10).
 * Pure integer (VFP=0, zero division, -nostdinc safe).
 */
int i9100_mali_pack_rsw_quad_blend(uint32_t fs_tex_va,
                                   uint32_t tex_list_va,
                                   uint32_t uv_varying_va,
                                   uint32_t blend_mode,
                                   uint32_t out_rsw[16]);

/* RSW (16 x uint32_t) packers */
int i9100_mali_pack_rsw_clear(uint32_t clear_shader_va, uint32_t out_rsw[16]);

/*
 * Pack Opaque (blend_premul == 0) or Premultiplied Source-Over Blend
 * (blend_premul != 0, pixel-kill disabled) Textured Quad RSW.
 * fs_tex_va: 32-byte aligned GPU VA of gpu30_fs_texture (first-instr size 6 is OR'd in).
 * tex_list_va: 4-byte aligned GPU VA of texture descriptor pointer list.
 * uv_varying_va: 16-byte aligned GPU VA of GP VS UV varying output buffer.
 */
int i9100_mali_pack_rsw_quad(uint32_t fs_tex_va,
                             uint32_t tex_list_va,
                             uint32_t uv_varying_va,
                             uint8_t blend_premul,
                             uint32_t out_rsw[16]);

/* Single 2D textured quad specification */
struct i9100_mali_quad_desc {
    float    dst_x;
    float    dst_y;
    float    dst_w;         /* Must be finite and > 0 */
    float    dst_h;         /* Must be finite and > 0 */
    float    u0;            /* Normalized [0..1] or pixel X0 when uv_in_pixels!=0 */
    float    v0;            /* Normalized [0..1] or pixel Y0 when uv_in_pixels!=0 */
    float    u1;            /* Normalized [0..1] or pixel X1 when uv_in_pixels!=0 */
    float    v1;            /* Normalized [0..1] or pixel Y1 when uv_in_pixels!=0 */
    uint32_t tex_width;     /* Required (2..2048) when uv_in_pixels != 0 */
    uint32_t tex_height;    /* Required (2..2048) when uv_in_pixels != 0 */
    uint32_t rsw_va;        /* Non-zero, 64-byte aligned GPU VA of quad RSW */
    uint32_t scissor_minx;  /* Used when has_scissor != 0 */
    uint32_t scissor_miny;
    uint32_t scissor_maxx;  /* Exclusive upper bound: minx < maxx <= fb_w */
    uint32_t scissor_maxy;  /* Exclusive upper bound: miny < maxy <= fb_h */
    uint8_t  has_scissor;   /* 0 = full framebuffer scissor, 1 = custom scissor */
    uint8_t  uv_in_pixels;  /* 0 = normalized UV, 1 = divide by tex_width/height */
    uint8_t  blend_premul;  /* 0 = opaque, 1 = premultiplied source-over */
};

/* GPU virtual addresses for a textured quad batch */
struct i9100_mali_quad_batch_addrs {
    uint32_t unif_va;       /* 16-byte aligned zero uniform buffer VA */
    uint32_t vs_uv_va;      /* 64-byte aligned gpu30_vs_uv shader VA */
    uint32_t pos_in_va;     /* 16-byte aligned input vertex position buffer VA */
    uint32_t uv_in_va;      /* 16-byte aligned input vertex UV buffer VA */
    uint32_t pos_out_va;    /* 16-byte aligned VS output position buffer VA */
    uint32_t uv_out_va;     /* 16-byte aligned VS output UV buffer VA */
    uint32_t attr_in_va;    /* 16-byte aligned 16B input attribute descriptor VA */
    uint32_t attr_out_va;   /* 16-byte aligned 16B output attribute descriptor VA */
};

/* Caller-supplied output buffers for vertex/UV data, attribute tables, and GP streams */
struct i9100_mali_quad_batch_out {
    float    *pos_in;         /* Capacity >= quad_count * 24 floats */
    uint32_t  pos_in_cap;
    float    *uv_in;          /* Capacity >= quad_count * 24 floats (16B stride) */
    uint32_t  uv_in_cap;
    uint32_t *attr_in;        /* 4 uint32_t words (optional if NULL) */
    uint32_t *attr_out;       /* 4 uint32_t words (optional if NULL) */
    uint32_t *vs_cmd;         /* Capacity >= 24 uint32_t words */
    uint32_t  vs_cmd_cap;
    uint32_t  vs_cmd_words;   /* Written word count (24) */
    uint32_t *plbu_cmd;       /* Capacity >= i9100_mali_quad_plbu_words(quad_count) */
    uint32_t  plbu_cmd_cap;
    uint32_t  plbu_cmd_words; /* Written word count */
};

/* Required PLBU draw-stream word count for quad_count quads (excludes 10-word PLBU head) */
uint32_t i9100_mali_quad_plbu_words(uint32_t quad_count);

/*
 * Emit 6-vertex position & UV buffers, attribute tables, GP VS command stream,
 * and GP PLBU draw command stream for 1..32 2D textured quads on an fb_w x fb_h target.
 * Every draw unconditionally emits PLBU_CMD_SCISSORS to prevent cross-draw state bleed.
 */
int i9100_mali_emit_quad_batch(uint32_t fb_w,
                               uint32_t fb_h,
                               const struct i9100_mali_quad_desc *quads,
                               uint32_t quad_count,
                               const struct i9100_mali_quad_batch_addrs *addrs,
                               struct i9100_mali_quad_batch_out *out);


/*
 * GPU God-Mode #2: PLBU Dirty-Tile Partial Rendering & 4-PP Balanced Scheduler.
 * Computes the 16x16 dirty tile box for a quad batch (with optional scissor and
 * full-frame clear) and emits balanced Hilbert-ordered PP tile streams across
 * num_pp cores (1, 2, or 4), preserving untouched framebuffer pixels outside
 * the dirty box. Existing full-screen emitters remain untouched.
 */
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
    struct i9100_mali_dirty_pp_telemetry *out_tel);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_QUAD_H */
