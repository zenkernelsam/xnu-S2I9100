#ifndef I9100_MALI_3D_H
#define I9100_MALI_3D_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Mali-400 MP4 (Utgard) 3D GP/PP Core Descriptor & Command-Stream Builder
 * for Samsung Galaxy S2 GT-I9100 (Exynos 4210).
 *
 * Pure freestanding C99 (zero libc/Darwin headers), designed as the direct 3D
 * companion to i9100_mali_quad.h/.c and verified bit-compatible against
 * AGY's silicon-proven RSW/PLBU encodings + Mesa Lima Utgard register specs.
 */

enum {
    I9100_MALI_3D_OK        = 0,
    I9100_MALI_3D_ERR_INVAL = -1,
    I9100_MALI_3D_ERR_NOMEM = -2,
    I9100_MALI_3D_ERR_RANGE = -3
};

/* OpenGL ES 2.0 -> Mali-400 Utgard compare functions (3-bit hardware encoding) */
enum {
    I9100_MALI_CMP_NEVER    = 0,
    I9100_MALI_CMP_LESS     = 1,
    I9100_MALI_CMP_EQUAL    = 2,
    I9100_MALI_CMP_LEQUAL   = 3,
    I9100_MALI_CMP_GREATER  = 4,
    I9100_MALI_CMP_NOTEQUAL = 5,
    I9100_MALI_CMP_GEQUAL   = 6,
    I9100_MALI_CMP_ALWAYS   = 7
};

/* Mali-400 Utgard blend modes */
enum {
    I9100_MALI_3D_BLEND_OPAQUE           = 0,
    I9100_MALI_3D_BLEND_PREMUL_SRC_OVER  = 1,
    I9100_MALI_3D_BLEND_STRAIGHT_SRC_OVER = 2,
    I9100_MALI_3D_BLEND_ADDITIVE         = 3,
    I9100_MALI_3D_BLEND_MULTIPLY         = 4
};

/* Mali-400 PLBU primitive modes (matches Mesa Lima PLBU_CMD_DRAW_*) */
enum {
    I9100_MALI_3D_PRIM_POINTS         = 0,
    I9100_MALI_3D_PRIM_LINES          = 1,
    I9100_MALI_3D_PRIM_LINE_LOOP      = 2,
    I9100_MALI_3D_PRIM_LINE_STRIP     = 3,
    I9100_MALI_3D_PRIM_TRIANGLES      = 4,
    I9100_MALI_3D_PRIM_TRIANGLE_STRIP = 5,
    I9100_MALI_3D_PRIM_TRIANGLE_FAN   = 6
};

/* Face culling modes */
enum {
    I9100_MALI_3D_CULL_NONE  = 0,
    I9100_MALI_3D_CULL_BACK  = 1,
    I9100_MALI_3D_CULL_FRONT = 2
};

/* Full 3D Render State Word (RSW, 64 bytes = 16 x uint32_t) parameters */
struct i9100_mali_3d_rsw_params {
    uint32_t fs_shader_va;      /* 32-byte aligned FS binary GPU VA */
    uint8_t  fs_first_inst_len; /* First instruction word count (1..31; e.g. 6 for gpu30_fs_texture) */
    uint32_t tex_list_va;       /* Optional 4-byte aligned texture descriptor list VA (0 if untextured) */
    uint32_t varying_va;        /* Optional 16-byte aligned GP->PP varying buffer VA */
    uint32_t uniform_va;        /* Optional 16-byte aligned FS uniform buffer VA */
    uint8_t  blend_mode;        /* I9100_MALI_3D_BLEND_* */
    uint8_t  color_mask;        /* Bitmask [0..15]: R=1, G=2, B=4, A=8 (0xF = all enabled) */
    uint8_t  depth_test_enable; /* 0 = ALWAYS, 1 = use depth_func */
    uint8_t  depth_write_enable;/* 0 = read-only Z, 1 = write Z */
    uint8_t  depth_func;        /* I9100_MALI_CMP_* */
    uint16_t depth_near_u16;    /* [0..65535] -> [0.0..1.0] */
    uint16_t depth_far_u16;     /* [0..65535] -> [0.0..1.0] */
    uint8_t  stencil_enable;    /* 0 = disabled, 1 = enabled */
    uint8_t  stencil_func;      /* I9100_MALI_CMP_* */
    uint8_t  stencil_ref;       /* 8-bit reference value */
    uint8_t  stencil_mask;      /* 8-bit compare mask */
    uint8_t  stencil_writemask; /* 8-bit write mask */
    uint8_t  early_z_enable;    /* 1 = enable early-Z / pixel-kill when opaque & no discard */
};

/* 3D perspective draw call specification (indexed or non-indexed) */
struct i9100_mali_3d_draw_desc {
    uint32_t fb_w;
    uint32_t fb_h;
    float    vp_left;
    float    vp_right;
    float    vp_bottom;
    float    vp_top;
    float    depth_near;        /* [0.0..1.0] */
    float    depth_far;         /* [0.0..1.0] */
    uint32_t rsw_va;            /* 64-byte aligned RSW GPU VA */
    uint32_t pos_out_va;        /* 16-byte aligned VS output gl_Position (vec4) buffer VA */
    uint32_t prim_mode;         /* I9100_MALI_3D_PRIM_* */
    uint32_t vertex_start;      /* First vertex (non-indexed) */
    uint32_t vertex_count;      /* Vertex or index count */
    uint32_t index_buf_va;      /* Non-zero for indexed draw (GL_UNSIGNED_SHORT/BYTE) */
    uint8_t  index_bytes;       /* 0 = non-indexed, 1 = u8, 2 = u16 */
    uint8_t  cull_mode;         /* I9100_MALI_3D_CULL_* */
    uint8_t  front_ccw;         /* 1 = CCW front-face (GL default), 0 = CW */
    uint32_t scissor_minx;
    uint32_t scissor_miny;
    uint32_t scissor_maxx;
    uint32_t scissor_maxy;
};

/* Mali-400 PP Writeback Unit descriptor for Z24S8 depth/stencil buffer (12 x uint32_t) */
struct i9100_mali_3d_wb_depth_params {
    uint32_t target_va;         /* 64-byte aligned Z24S8 buffer GPU VA */
    uint32_t stride_bytes;      /* 64-byte aligned, >= fb_w * 4 */
    uint32_t fb_w;
    uint32_t fb_h;
};

int i9100_mali_3d_pack_rsw(const struct i9100_mali_3d_rsw_params *p, uint32_t out_rsw[16]);
int i9100_mali_3d_emit_plbu_draw(const struct i9100_mali_3d_draw_desc *d,
                                 uint32_t *plbu_cmd, uint32_t plbu_cap,
                                 uint32_t *out_words);
int i9100_mali_3d_pack_wb_depth_z24s8(const struct i9100_mali_3d_wb_depth_params *p,
                                      uint32_t out_wb[12]);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_3D_H */
