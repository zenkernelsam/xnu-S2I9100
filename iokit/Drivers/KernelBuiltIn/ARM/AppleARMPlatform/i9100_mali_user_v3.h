/*
 * i9100_mali_user_v3.h
 *
 * Pure freestanding C99 ABI v3 True-3D Pipeline Wire Protocol & Validator
 * Contract for IOS7I9100Mali (Samsung Galaxy S2 GT-I9100 / Exynos 4210 /
 * Mali-400 MP4 Utgard).
 *
 * Extends i9100_mali_user_v2.h (selectors 1..8) with:
 *   - Selector  9u: I9100_MALI_SELECTOR_SUBMIT_3D_DRAW (req=184B, reply=24B)
 *   - Selector 10u: I9100_MALI_SELECTOR_CREATE_SHADER  (req=32B,  reply=16B)
 *
 * Zero libc / Darwin / XNU kernel header dependencies.
 * Zero runtime integer division (ARMv7 -ffreestanding safe).
 * Pointer-free, naturally aligned, fixed-size wire structs across 32-bit
 * ARMv7 and 64-bit hosts.
 */

#ifndef I9100_MALI_USER_V3_H
#define I9100_MALI_USER_V3_H

#include <stdint.h>
#ifndef NULL
#ifdef __cplusplus
#define NULL 0
#else
#define NULL ((void *)0)
#endif
#endif
#include "i9100_mali_user_v2.h"

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Compile-time static assertion (pure C99)
 * ========================================================================= */
#define I9100_MALI_V3_STATIC_ASSERT(name, cond) \
    typedef char i9100_mali_v3_static_assert_##name[(cond) ? 1 : -1]

/* =========================================================================
 * ABI Version & Selectors (extends V2 selectors 1..8)
 * ========================================================================= */
#define I9100_MALI_ABI_V3_VERSION            3u

#define I9100_MALI_SELECTOR_SUBMIT_3D_DRAW   9u
#define I9100_MALI_SELECTOR_CREATE_SHADER    10u

/* =========================================================================
 * Wire Limits & Constants
 * ========================================================================= */
#define I9100_MALI_V3_MIN_FB_DIM             2u
#define I9100_MALI_V3_MAX_FB_DIM             2048u
#define I9100_MALI_V3_MAX_VERTICES           0x00FFFFFFu
#define I9100_MALI_V3_MAX_VBO_STRIDE         256u
#define I9100_MALI_V3_MAX_SHADER_BYTES       (256u * 1024u)
#define I9100_MALI_V3_MAX_TEX_UNITS          4u
#define I9100_MALI_V3_PLBU_MAX_WORDS         64u

/* =========================================================================
 * 3D Draw & Clear Flags
 * ========================================================================= */
#define I9100_MALI_V3_DRAW_FLAG_DEPTH_TEST   (1u << 0)
#define I9100_MALI_V3_DRAW_FLAG_DEPTH_WRITE  (1u << 1)
#define I9100_MALI_V3_DRAW_FLAG_STENCIL_TEST (1u << 2)
#define I9100_MALI_V3_DRAW_FLAG_EARLY_Z      (1u << 3)
#define I9100_MALI_V3_DRAW_FLAG_FRONT_CCW    (1u << 4)
#define I9100_MALI_V3_DRAW_FLAG_VALID_MASK   (I9100_MALI_V3_DRAW_FLAG_DEPTH_TEST   | \
                                              I9100_MALI_V3_DRAW_FLAG_DEPTH_WRITE  | \
                                              I9100_MALI_V3_DRAW_FLAG_STENCIL_TEST | \
                                              I9100_MALI_V3_DRAW_FLAG_EARLY_Z      | \
                                              I9100_MALI_V3_DRAW_FLAG_FRONT_CCW)

#define I9100_MALI_V3_CLEAR_COLOR            (1u << 0)
#define I9100_MALI_V3_CLEAR_DEPTH            (1u << 1)
#define I9100_MALI_V3_CLEAR_STENCIL          (1u << 2)
#define I9100_MALI_V3_CLEAR_VALID_MASK       (I9100_MALI_V3_CLEAR_COLOR | \
                                              I9100_MALI_V3_CLEAR_DEPTH | \
                                              I9100_MALI_V3_CLEAR_STENCIL)

/* =========================================================================
 * Shader Stage & Flags (Selector 10)
 * ========================================================================= */
#define I9100_MALI_V3_SHADER_STAGE_VS        1u
#define I9100_MALI_V3_SHADER_STAGE_FS        2u

#define I9100_MALI_V3_SHADER_FLAG_NONE       0u
#define I9100_MALI_V3_SHADER_FLAG_VALID_MASK 0u

/* =========================================================================
 * Stencil Packing Helpers: [7:0]=ref, [15:8]=mask, [23:16]=writemask, [31:24]=0
 * ========================================================================= */
#define I9100_MALI_V3_PACK_STENCIL(ref, mask, wmask) \
    ((((uint32_t)(ref) & 0xFFu))               | \
     (((uint32_t)(mask) & 0xFFu) << 8)         | \
     (((uint32_t)(wmask) & 0xFFu) << 16))

#define I9100_MALI_V3_STENCIL_REF(p)        ((uint8_t)((p) & 0xFFu))
#define I9100_MALI_V3_STENCIL_MASK(p)       ((uint8_t)(((p) >> 8) & 0xFFu))
#define I9100_MALI_V3_STENCIL_WRITEMASK(p)  ((uint8_t)(((p) >> 16) & 0xFFu))

/* =========================================================================
 * Status Codes (wire-stable signed 32-bit integers)
 * ========================================================================= */
typedef enum i9100_mali_v3_status {
    I9100_MALI_V3_OK                    =  0,
    I9100_MALI_V3_ERR_NULL_PTR          = -1,
    I9100_MALI_V3_ERR_BAD_VERSION       = -2,
    I9100_MALI_V3_ERR_BAD_STAGE         = -3,
    I9100_MALI_V3_ERR_BAD_FLAGS         = -5,
    I9100_MALI_V3_ERR_NONZERO_RESERVED  = -6,
    I9100_MALI_V3_ERR_BAD_HANDLE        = -7,
    I9100_MALI_V3_ERR_BAD_DIM           = -8,
    I9100_MALI_V3_ERR_BAD_STRIDE        = -9,
    I9100_MALI_V3_ERR_OVERFLOW          = -10,
    I9100_MALI_V3_ERR_BO_BOUNDS         = -12,
    I9100_MALI_V3_ERR_BAD_SCISSOR       = -14,
    I9100_MALI_V3_ERR_BAD_BLEND         = -15,
    I9100_MALI_V3_ERR_BAD_SHADER        = -30,
    I9100_MALI_V3_ERR_BAD_ALIGN         = -31,
    I9100_MALI_V3_ERR_BAD_PRIM          = -32,
    I9100_MALI_V3_ERR_BAD_CULL          = -33,
    I9100_MALI_V3_ERR_BAD_DEPTH_STENCIL = -34,
    I9100_MALI_V3_ERR_BAD_VIEWPORT      = -35,
    I9100_MALI_V3_ERR_BAD_INDEX         = -36,
    I9100_MALI_V3_ERR_MISSING_DEPTH_BO  = -37,
    I9100_MALI_V3_ERR_EMIT_FAIL         = -38,
    I9100_MALI_V3_ERR_BAD_COLOR_MASK    = -39
} i9100_mali_v3_status_t;

/* =========================================================================
 * Selector 9: SUBMIT_3D_DRAW (req = 184 B, reply = 24 B)
 * ========================================================================= */
typedef struct i9100_mali_v3_submit_3d_req {
    uint32_t             version;          /*   0: I9100_MALI_ABI_V3_VERSION (3u) */
    uint32_t             flags;            /*   4: I9100_MALI_V3_DRAW_FLAG_* */
    uint32_t             clear_flags;      /*   8: I9100_MALI_V3_CLEAR_* */
    uint32_t             clear_bgra;       /*  12: BGRA8888 clear color */
    uint32_t             clear_depth_u24;  /*  16: [0..0x00FFFFFF] */
    uint32_t             clear_stencil_u8; /*  20: [0..0xFF] */
    uint32_t             dst_color_bo;     /*  24: color target BO handle (required) */
    uint32_t             dst_depth_bo;     /*  28: Z24S8 depth/stencil BO handle (0 if unused) */
    uint32_t             fb_w;             /*  32: [2..2048] */
    uint32_t             fb_h;             /*  36: [2..2048] */
    uint32_t             depth_stride;     /*  40: 64B-aligned >= fb_w*4 (0 if dst_depth_bo==0) */
    uint32_t             vbo_bo;           /*  44: vertex buffer BO handle */
    uint32_t             vbo_offset;       /*  48: 4B-aligned byte offset into vbo_bo */
    uint32_t             vbo_stride;       /*  52: 4B-aligned vertex stride (4..256) */
    uint32_t             ibo_bo;           /*  56: index buffer BO handle (0 = non-indexed) */
    uint32_t             ibo_offset;       /*  60: byte offset into ibo_bo */
    uint32_t             ibo_index_bytes;  /*  64: 0=non-indexed, 1=u8, 2=u16 */
    uint32_t             vs_shader_id;     /*  68: vertex shader ID from selector 10 */
    uint32_t             fs_shader_id;     /*  72: fragment shader ID from selector 10 */
    uint32_t             vs_uniform_bo;    /*  76: optional 16B-aligned VS uniform BO */
    uint32_t             fs_uniform_bo;    /*  80: optional 16B-aligned FS uniform BO */
    uint32_t             tex_bo[I9100_MALI_V3_MAX_TEX_UNITS]; /* 84..99: optional texture BOs */
    uint32_t             prim_mode;        /* 100: I9100_MALI_3D_PRIM_* */
    uint32_t             vertex_start;     /* 104: first vertex (non-indexed) */
    uint32_t             vertex_count;     /* 108: vertex or index count (1..0xFFFFFF) */
    uint32_t             blend_mode;       /* 112: I9100_MALI_3D_BLEND_* */
    uint32_t             cull_mode;        /* 116: I9100_MALI_3D_CULL_* */
    uint32_t             depth_func;       /* 120: I9100_MALI_CMP_* */
    uint32_t             stencil_func;     /* 124: I9100_MALI_CMP_* */
    uint32_t             stencil_packed;   /* 128: ref | (mask<<8) | (wmask<<16) */
    uint32_t             color_mask;       /* 132: [0..15] R=1, G=2, B=4, A=8 */
    float                vp_left;          /* 136 */
    float                vp_right;         /* 140 */
    float                vp_bottom;        /* 144 */
    float                vp_top;           /* 148 */
    float                depth_near;       /* 152: [0.0f..1.0f] */
    float                depth_far;        /* 156: [0.0f..1.0f] */
    i9100_mali_v2_rect_t scissor;          /* 160..175: x, y, w, h */
    uint32_t             reserved0;        /* 176: must be 0 */
    uint32_t             reserved1;        /* 180: must be 0 */
} i9100_mali_v3_submit_3d_req_t;

typedef struct i9100_mali_v3_submit_3d_reply {
    uint32_t version;                      /*  0 */
    int32_t  status;                       /*  4 */
    uint64_t fence_seq;                    /*  8 */
    uint32_t pm_state;                     /* 16 */
    uint32_t reserved0;                    /* 20 */
} i9100_mali_v3_submit_3d_reply_t;

I9100_MALI_V3_STATIC_ASSERT(submit_3d_req_size,   sizeof(i9100_mali_v3_submit_3d_req_t)   == 184u);
I9100_MALI_V3_STATIC_ASSERT(submit_3d_reply_size, sizeof(i9100_mali_v3_submit_3d_reply_t) == 24u);

/* =========================================================================
 * Selector 10: CREATE_SHADER (req = 32 B, reply = 16 B)
 * ========================================================================= */
typedef struct i9100_mali_v3_shader_req {
    uint32_t version;        /*  0: I9100_MALI_ABI_V3_VERSION (3u) */
    uint32_t stage;          /*  4: I9100_MALI_V3_SHADER_STAGE_VS / FS */
    uint32_t flags;          /*  8: I9100_MALI_V3_SHADER_FLAG_* (must be 0) */
    uint32_t code_bo;        /* 12: BO handle holding compiled Mali GP/PP binary */
    uint32_t code_offset;    /* 16: byte offset (16B-aligned VS, 32B-aligned FS) */
    uint32_t code_bytes;     /* 20: byte size (>0, <=256KiB, 16B-aligned) */
    uint32_t first_inst_len; /* 24: FS first instruction word count (1..31; 0 for VS) */
    uint32_t reserved0;      /* 28: must be 0 */
} i9100_mali_v3_shader_req_t;

typedef struct i9100_mali_v3_shader_reply {
    uint32_t version;        /*  0 */
    int32_t  status;         /*  4 */
    uint32_t shader_id;      /*  8 */
    uint32_t reserved0;      /* 12 */
} i9100_mali_v3_shader_reply_t;

I9100_MALI_V3_STATIC_ASSERT(shader_req_size,   sizeof(i9100_mali_v3_shader_req_t)   == 32u);
I9100_MALI_V3_STATIC_ASSERT(shader_reply_size, sizeof(i9100_mali_v3_shader_reply_t) == 16u);

/* =========================================================================
 * Kernel / Offline Validator Lookup & Emission Structs (non-wire)
 * ========================================================================= */
typedef struct i9100_mali_v3_bo_info {
    uint32_t handle;
    uint32_t gpu_va;
    uint64_t size_bytes;
} i9100_mali_v3_bo_info_t;

typedef struct i9100_mali_v3_shader_info {
    uint32_t shader_id;
    uint32_t stage;
    uint32_t code_va;
    uint32_t code_bytes;
    uint8_t  first_inst_len;
    uint8_t  pad[3];
} i9100_mali_v3_shader_info_t;

typedef struct i9100_mali_v3_lookup_ctx {
    const i9100_mali_v3_bo_info_t     *bos;
    uint32_t                           bo_count;
    const i9100_mali_v3_shader_info_t *shaders;
    uint32_t                           shader_count;
    uint32_t                           rsw_va;
    uint32_t                           pos_out_va;
    uint32_t                           varying_va;
    uint32_t                           tex_list_va;
} i9100_mali_v3_lookup_ctx_t;

typedef struct i9100_mali_v3_emit_out {
    uint32_t rsw[16];
    uint32_t plbu_cmd[I9100_MALI_V3_PLBU_MAX_WORDS];
    uint32_t plbu_words;
    uint32_t wb_depth[12];
    uint8_t  has_wb_depth;
    uint8_t  pad[3];
} i9100_mali_v3_emit_out_t;

/* =========================================================================
 * Validator & Command-Stream Emission API
 * ========================================================================= */
int32_t i9100_mali_v3_validate_shader_req(const i9100_mali_v3_shader_req_t *req,
                                          const i9100_mali_v3_lookup_ctx_t *ctx,
                                          uint32_t *out_code_va);

int32_t i9100_mali_v3_validate_and_emit_3d(const i9100_mali_v3_submit_3d_req_t *req,
                                           const i9100_mali_v3_lookup_ctx_t *ctx,
                                           i9100_mali_v3_emit_out_t *out);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_USER_V3_H */
