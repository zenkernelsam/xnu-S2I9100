#ifndef I9100_MALI_DIRTY_TILE_H
#define I9100_MALI_DIRTY_TILE_H

#include <stdint.h>

#ifndef NULL
#define NULL ((void *)0)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Mali-400 MP4 (Utgard) PLBU Dirty-Tile Partial Rendering & 4-PP Balanced
 * Tile Scheduler for GT-I9100 (Exynos 4210).
 *
 * XNU Kernel Iron Rules:
 * - Pure freestanding C99 (-nostdinc safe: only <stdint.h>, zero libc)
 * - Strict VFP=0: zero float or double types/operations
 * - Strict N_UNDF=0: zero runtime division or modulo (bit-shifts & masks only)
 *
 * Hardware encoding cross-verified against live XNU i9100_mali_v2.c and
 * Mesa Lima src/gallium/drivers/lima/lima_job.c (lima_generate_pp_stream &
 * lima_update_damage_pp_stream).
 */

#define I9100_MALI_DT_MAX_PP           4U
#define I9100_MALI_DT_TILE_SHIFT       4U       /* 16x16 pixel tiles */
#define I9100_MALI_DT_TILE_SIZE        16U
#define I9100_MALI_DT_PLB_BLK_SHIFT    9U       /* 512-byte PLB blocks */
#define I9100_MALI_DT_MAX_FB_DIM       2048U

#define I9100_MALI_DT_CMD_TILE_COORD   0xB8000000U
#define I9100_MALI_DT_CMD_PLB_JUMP     0xE0000002U
#define I9100_MALI_DT_CMD_TILE_COMMIT  0xB0000000U
#define I9100_MALI_DT_CMD_STREAM_END   0xBC000000U

#define I9100_MALI_DT_WORDS_PER_TILE   4U
#define I9100_MALI_DT_BYTES_PER_TILE   16U
#define I9100_MALI_DT_END_WORDS        4U
#define I9100_MALI_DT_END_BYTES        16U
#define I9100_MALI_DT_STREAM_ALIGN     32U      /* 0x20U per-PP alignment */

enum {
    I9100_MALI_DT_OK        =  0,
    I9100_MALI_DT_ERR_INVAL = -1,
    I9100_MALI_DT_ERR_NOMEM = -2,
    I9100_MALI_DT_ERR_RANGE = -3
};

/* Half-open integer pixel rectangle [x0, x1) x [y0, y1) */
struct i9100_mali_dirty_rect {
    int32_t x0;
    int32_t y0;
    int32_t x1;
    int32_t y1;
};

/* Framebuffer PLB geometry (mirrors i9100_mali_fb_info without header coupling) */
struct i9100_mali_dirty_fb_geom {
    uint32_t width;
    uint32_t height;
    uint32_t tiled_w;
    uint32_t tiled_h;
    uint32_t shift_w;
    uint32_t shift_h;
    uint32_t block_w;
    uint32_t block_h;
};

/* Computed 16x16 dirty tile bounding box (inclusive [tx0..tx1, ty0..ty1]) */
struct i9100_mali_dirty_tile_box {
    uint32_t tx0;
    uint32_t ty0;
    uint32_t tx1;
    uint32_t ty1;
    uint32_t tiles_x;
    uint32_t tiles_y;
    uint32_t dirty_w;
    uint32_t dirty_h;
    uint32_t tiles_dirty;
    uint32_t tiles_fullscreen;
    uint8_t  is_fullscreen;
    uint8_t  is_empty;
    uint8_t  forced_by_clear;
    uint8_t  promoted_by_threshold;
};

/* Telemetry returned by the 4-PP balanced dirty-tile emitter */
struct i9100_mali_dirty_pp_telemetry {
    uint32_t tiles_emitted;
    uint32_t tiles_fullscreen;
    uint32_t tiles_saved;
    uint32_t pp_tile_counts[I9100_MALI_DT_MAX_PP];
    uint32_t pp_max_tiles;
    uint32_t pp_min_tiles;
    uint32_t pp_imbalance;
    uint32_t total_stream_bytes;
    uint8_t  is_fullscreen;
    uint8_t  is_empty;
};

/*
 * Compute the exact 16x16 tile dirty bounding box for a batch of integer pixel
 * rectangles, an optional batch scissor rect, and an optional full-frame clear.
 *
 * Partial-vs-Full decision rule:
 * - If has_full_clear != 0 and scissor == NULL -> full-screen [0..tiles_x-1, 0..tiles_y-1].
 * - Otherwise intersect each rect (and scissored clear if present) with [0, fb_w) x [0, fb_h)
 *   and optional scissor, take the union, and snap to 16x16 tiles using >> 4.
 * - If tiles_dirty * 4 >= tiles_fullscreen * 3 (>= 75% coverage) -> promote to full-screen.
 * - Otherwise emit only the dirty tile box, preserving untouched framebuffer tiles.
 */
int i9100_mali_dirty_calc_box(uint32_t fb_w,
                              uint32_t fb_h,
                              const struct i9100_mali_dirty_rect *quad_rects,
                              uint32_t quad_count,
                              const struct i9100_mali_dirty_rect *scissor,
                              uint8_t has_full_clear,
                              struct i9100_mali_dirty_tile_box *out_box);

/*
 * Compute total PP command stream buffer bytes required for box across num_pp
 * cores (num_pp must be 1, 2, or 4) and optional per-PP byte offsets.
 * Uses only bit shifts and masks (zero division or modulo).
 */
uint32_t i9100_mali_dirty_pp_stream_size(uint32_t num_pp,
                                         const struct i9100_mali_dirty_tile_box *box,
                                         uint32_t out_offsets[I9100_MALI_DT_MAX_PP]);

/*
 * Emit balanced Hilbert-ordered PP tile streams for ONLY the dirty tile box
 * across num_pp cores (1, 2, or 4), striping via (tile_idx & (num_pp - 1U)) so
 * max_pp_tiles - min_pp_tiles <= 1. Empty PP streams receive an immediate
 * 4-word END token (0, 0xBC000000U, 0, 0).
 */
int i9100_mali_dirty_emit_pp_streams(const struct i9100_mali_dirty_fb_geom *geom,
                                     const struct i9100_mali_dirty_tile_box *box,
                                     uint32_t num_pp,
                                     uint32_t plb_va,
                                     uint32_t *stream_buf,
                                     uint32_t buf_bytes,
                                     uint32_t out_offsets[I9100_MALI_DT_MAX_PP],
                                     uint32_t out_word_counts[I9100_MALI_DT_MAX_PP],
                                     struct i9100_mali_dirty_pp_telemetry *out_tel);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_DIRTY_TILE_H */
