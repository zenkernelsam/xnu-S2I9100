/*
 * Mali-400 MP4 (Utgard) PLBU Dirty-Tile Partial Rendering & 4-PP Balanced
 * Tile Scheduler (freestanding C99, -nostdinc, VFP=0, N_UNDF=0).
 */

#include "i9100_mali_dirty_tile.h"

static uint32_t dt_align_up_32(uint32_t value)
{
    return (value + (I9100_MALI_DT_STREAM_ALIGN - 1U)) &
           ~(I9100_MALI_DT_STREAM_ALIGN - 1U);
}

static int dt_num_pp_shift(uint32_t num_pp, uint32_t *out_shift)
{
    if (num_pp == 1U) {
        *out_shift = 0U;
        return 0;
    }
    if (num_pp == 2U) {
        *out_shift = 1U;
        return 0;
    }
    if (num_pp == 4U) {
        *out_shift = 2U;
        return 0;
    }
    return I9100_MALI_DT_ERR_INVAL;
}

static void dt_hilbert_rotate(uint32_t n, uint32_t *x, uint32_t *y,
                              uint32_t rx, uint32_t ry)
{
    if (ry == 0U) {
        uint32_t tmp;
        if (rx == 1U) {
            *x = (n - 1U) - *x;
            *y = (n - 1U) - *y;
        }
        tmp = *x;
        *x = *y;
        *y = tmp;
    }
}

static void dt_hilbert_coords(uint32_t n, uint32_t d, uint32_t *x, uint32_t *y)
{
    uint32_t t = d;
    uint32_t s;
    *x = 0U;
    *y = 0U;
    for (s = 1U; s < n; s <<= 1U) {
        uint32_t rx = 1U & (t >> 1U);
        uint32_t ry = 1U & (t ^ rx);
        dt_hilbert_rotate(s, x, y, rx, ry);
        *x += rx * s;
        *y += ry * s;
        t >>= 2U;
    }
}

static void dt_set_fullscreen(struct i9100_mali_dirty_tile_box *box,
                              uint32_t tiles_x, uint32_t tiles_y,
                              uint8_t forced_by_clear,
                              uint8_t promoted_by_threshold)
{
    box->tx0 = 0U;
    box->ty0 = 0U;
    box->tx1 = tiles_x - 1U;
    box->ty1 = tiles_y - 1U;
    box->tiles_x = tiles_x;
    box->tiles_y = tiles_y;
    box->dirty_w = tiles_x;
    box->dirty_h = tiles_y;
    box->tiles_fullscreen = tiles_x * tiles_y;
    box->tiles_dirty = box->tiles_fullscreen;
    box->is_fullscreen = 1U;
    box->is_empty = 0U;
    box->forced_by_clear = forced_by_clear;
    box->promoted_by_threshold = promoted_by_threshold;
}

static void dt_set_empty(struct i9100_mali_dirty_tile_box *box,
                         uint32_t tiles_x, uint32_t tiles_y)
{
    box->tx0 = 0U;
    box->ty0 = 0U;
    box->tx1 = 0U;
    box->ty1 = 0U;
    box->tiles_x = tiles_x;
    box->tiles_y = tiles_y;
    box->dirty_w = 0U;
    box->dirty_h = 0U;
    box->tiles_dirty = 0U;
    box->tiles_fullscreen = tiles_x * tiles_y;
    box->is_fullscreen = 0U;
    box->is_empty = 1U;
    box->forced_by_clear = 0U;
    box->promoted_by_threshold = 0U;
}

int i9100_mali_dirty_calc_box(uint32_t fb_w,
                              uint32_t fb_h,
                              const struct i9100_mali_dirty_rect *quad_rects,
                              uint32_t quad_count,
                              const struct i9100_mali_dirty_rect *scissor,
                              uint8_t has_full_clear,
                              struct i9100_mali_dirty_tile_box *out_box)
{
    uint32_t tiles_x;
    uint32_t tiles_y;
    int32_t clip_x0;
    int32_t clip_y0;
    int32_t clip_x1;
    int32_t clip_y1;
    int32_t ux0 = 0;
    int32_t uy0 = 0;
    int32_t ux1 = 0;
    int32_t uy1 = 0;
    uint8_t have_union = 0U;
    uint32_t i;

    if (!out_box)
        return I9100_MALI_DT_ERR_INVAL;
    if (quad_count > 0U && !quad_rects)
        return I9100_MALI_DT_ERR_INVAL;
    if (!fb_w || !fb_h ||
        fb_w > I9100_MALI_DT_MAX_FB_DIM ||
        fb_h > I9100_MALI_DT_MAX_FB_DIM)
        return I9100_MALI_DT_ERR_RANGE;

    tiles_x = (fb_w + (I9100_MALI_DT_TILE_SIZE - 1U)) >> I9100_MALI_DT_TILE_SHIFT;
    tiles_y = (fb_h + (I9100_MALI_DT_TILE_SIZE - 1U)) >> I9100_MALI_DT_TILE_SHIFT;

    /* Unscissored full-frame clear touches every tile on screen */
    if (has_full_clear && !scissor) {
        dt_set_fullscreen(out_box, tiles_x, tiles_y, 1U, 0U);
        return I9100_MALI_DT_OK;
    }

    /* Effective clip window = [0, fb_w) x [0, fb_h) intersected with optional scissor */
    clip_x0 = 0;
    clip_y0 = 0;
    clip_x1 = (int32_t)fb_w;
    clip_y1 = (int32_t)fb_h;
    if (scissor) {
        if (scissor->x0 > clip_x0)
            clip_x0 = scissor->x0;
        if (scissor->y0 > clip_y0)
            clip_y0 = scissor->y0;
        if (scissor->x1 < clip_x1)
            clip_x1 = scissor->x1;
        if (scissor->y1 < clip_y1)
            clip_y1 = scissor->y1;
        if (clip_x0 >= clip_x1 || clip_y0 >= clip_y1) {
            dt_set_empty(out_box, tiles_x, tiles_y);
            return I9100_MALI_DT_OK;
        }
    }

    /* Scissored clear dirties the entire effective clip window */
    if (has_full_clear) {
        ux0 = clip_x0;
        uy0 = clip_y0;
        ux1 = clip_x1;
        uy1 = clip_y1;
        have_union = 1U;
    } else {
        for (i = 0U; i < quad_count; i++) {
            int32_t rx0 = quad_rects[i].x0;
            int32_t ry0 = quad_rects[i].y0;
            int32_t rx1 = quad_rects[i].x1;
            int32_t ry1 = quad_rects[i].y1;

            if (rx0 >= rx1 || ry0 >= ry1)
                continue;
            if (rx0 < clip_x0)
                rx0 = clip_x0;
            if (ry0 < clip_y0)
                ry0 = clip_y0;
            if (rx1 > clip_x1)
                rx1 = clip_x1;
            if (ry1 > clip_y1)
                ry1 = clip_y1;
            if (rx0 >= rx1 || ry0 >= ry1)
                continue;

            if (!have_union) {
                ux0 = rx0;
                uy0 = ry0;
                ux1 = rx1;
                uy1 = ry1;
                have_union = 1U;
            } else {
                if (rx0 < ux0)
                    ux0 = rx0;
                if (ry0 < uy0)
                    uy0 = ry0;
                if (rx1 > ux1)
                    ux1 = rx1;
                if (ry1 > uy1)
                    uy1 = ry1;
            }
        }
    }

    if (!have_union) {
        dt_set_empty(out_box, tiles_x, tiles_y);
        return I9100_MALI_DT_OK;
    }

    {
        uint32_t tx0 = ((uint32_t)ux0) >> I9100_MALI_DT_TILE_SHIFT;
        uint32_t ty0 = ((uint32_t)uy0) >> I9100_MALI_DT_TILE_SHIFT;
        uint32_t tx1 = ((uint32_t)(ux1 - 1)) >> I9100_MALI_DT_TILE_SHIFT;
        uint32_t ty1 = ((uint32_t)(uy1 - 1)) >> I9100_MALI_DT_TILE_SHIFT;
        uint32_t dirty_w;
        uint32_t dirty_h;
        uint32_t tiles_dirty;
        uint32_t tiles_fullscreen = tiles_x * tiles_y;

        if (tx0 >= tiles_x)
            tx0 = tiles_x - 1U;
        if (ty0 >= tiles_y)
            ty0 = tiles_y - 1U;
        if (tx1 >= tiles_x)
            tx1 = tiles_x - 1U;
        if (ty1 >= tiles_y)
            ty1 = tiles_y - 1U;

        dirty_w = (tx1 - tx0) + 1U;
        dirty_h = (ty1 - ty0) + 1U;
        tiles_dirty = dirty_w * dirty_h;

        /* >= 75% screen coverage promotes cleanly to full-screen (zero division) */
        if ((tiles_dirty << 2U) >= (tiles_fullscreen * 3U)) {
            dt_set_fullscreen(out_box, tiles_x, tiles_y, 0U, 1U);
            return I9100_MALI_DT_OK;
        }

        out_box->tx0 = tx0;
        out_box->ty0 = ty0;
        out_box->tx1 = tx1;
        out_box->ty1 = ty1;
        out_box->tiles_x = tiles_x;
        out_box->tiles_y = tiles_y;
        out_box->dirty_w = dirty_w;
        out_box->dirty_h = dirty_h;
        out_box->tiles_dirty = tiles_dirty;
        out_box->tiles_fullscreen = tiles_fullscreen;
        out_box->is_fullscreen = 0U;
        out_box->is_empty = 0U;
        out_box->forced_by_clear = 0U;
        out_box->promoted_by_threshold = 0U;
    }

    return I9100_MALI_DT_OK;
}

uint32_t i9100_mali_dirty_pp_stream_size(uint32_t num_pp,
                                         const struct i9100_mali_dirty_tile_box *box,
                                         uint32_t out_offsets[I9100_MALI_DT_MAX_PP])
{
    uint32_t pp_shift = 0U;
    uint32_t pp_mask;
    uint32_t tiles;
    uint32_t base_tiles;
    uint32_t remain;
    uint32_t delta;
    uint32_t offset = 0U;
    uint32_t i;

    if (!box || dt_num_pp_shift(num_pp, &pp_shift) != 0)
        return 0U;

    pp_mask = num_pp - 1U;
    tiles = box->is_empty ? 0U : box->tiles_dirty;
    base_tiles = tiles >> pp_shift;
    remain = tiles & pp_mask;
    delta = (base_tiles << 4U) + I9100_MALI_DT_END_BYTES;

    for (i = 0U; i < I9100_MALI_DT_MAX_PP; i++) {
        if (out_offsets)
            out_offsets[i] = (i < num_pp) ? offset : 0U;
        if (i < num_pp) {
            offset += delta;
            if (remain > 0U) {
                offset += I9100_MALI_DT_BYTES_PER_TILE;
                remain--;
            }
            offset = dt_align_up_32(offset);
        }
    }

    return offset;
}

int i9100_mali_dirty_emit_pp_streams(const struct i9100_mali_dirty_fb_geom *geom,
                                     const struct i9100_mali_dirty_tile_box *box,
                                     uint32_t num_pp,
                                     uint32_t plb_va,
                                     uint32_t *stream_buf,
                                     uint32_t buf_bytes,
                                     uint32_t out_offsets[I9100_MALI_DT_MAX_PP],
                                     uint32_t out_word_counts[I9100_MALI_DT_MAX_PP],
                                     struct i9100_mali_dirty_pp_telemetry *out_tel)
{
    uint32_t pp_shift = 0U;
    uint32_t pp_mask;
    uint32_t offsets[I9100_MALI_DT_MAX_PP] = { 0U, 0U, 0U, 0U };
    uint32_t si[I9100_MALI_DT_MAX_PP] = { 0U, 0U, 0U, 0U };
    uint32_t pp_tiles[I9100_MALI_DT_MAX_PP] = { 0U, 0U, 0U, 0U };
    uint32_t needed;
    uint32_t zero_words;
    uint32_t i;
    uint32_t pp;
    uint32_t tile_idx = 0U;

    if (!geom || !box || !stream_buf || (plb_va & 0x3FU) != 0U)
        return I9100_MALI_DT_ERR_INVAL;
    if (dt_num_pp_shift(num_pp, &pp_shift) != 0)
        return I9100_MALI_DT_ERR_INVAL;
    if (!geom->tiled_w || !geom->tiled_h ||
        !geom->block_w || !geom->block_h ||
        geom->shift_w > 8U || geom->shift_h > 8U)
        return I9100_MALI_DT_ERR_RANGE;
    if (box->tiles_x != geom->tiled_w || box->tiles_y != geom->tiled_h)
        return I9100_MALI_DT_ERR_RANGE;

    if (!box->is_empty) {
        if (box->tx0 > box->tx1 || box->ty0 > box->ty1 ||
            box->tx1 >= geom->tiled_w || box->ty1 >= geom->tiled_h ||
            box->dirty_w != ((box->tx1 - box->tx0) + 1U) ||
            box->dirty_h != ((box->ty1 - box->ty0) + 1U) ||
            box->tiles_dirty != (box->dirty_w * box->dirty_h))
            return I9100_MALI_DT_ERR_RANGE;
    }

    needed = i9100_mali_dirty_pp_stream_size(num_pp, box, offsets);
    if (!needed || buf_bytes < needed)
        return I9100_MALI_DT_ERR_NOMEM;

    zero_words = needed >> 2U;
    for (i = 0U; i < zero_words; i++)
        stream_buf[i] = 0U;

    pp_mask = num_pp - 1U;

    if (!box->is_empty && box->tiles_dirty > 0U) {
        uint32_t max_dim = (box->dirty_w > box->dirty_h) ? box->dirty_w : box->dirty_h;
        uint32_t pow2 = 1U;
        uint32_t total_hilbert;

        while (pow2 < max_dim)
            pow2 <<= 1U;
        total_hilbert = pow2 * pow2;

        for (i = 0U; i < total_hilbert; i++) {
            uint32_t hx = 0U;
            uint32_t hy = 0U;
            dt_hilbert_coords(pow2, i, &hx, &hy);
            if (hx < box->dirty_w && hy < box->dirty_h) {
                uint32_t x = box->tx0 + hx;
                uint32_t y = box->ty0 + hy;
                uint32_t blk_idx = ((y >> geom->shift_h) * geom->block_w) +
                                   (x >> geom->shift_w);
                uint32_t tile_plb_va = plb_va + (blk_idx << I9100_MALI_DT_PLB_BLK_SHIFT);
                uint32_t *dst;

                pp = tile_idx & pp_mask;
                dst = stream_buf + (offsets[pp] >> 2U);

                dst[si[pp]++] = 0U;
                dst[si[pp]++] = I9100_MALI_DT_CMD_TILE_COORD |
                                (x & 0xFFU) | ((y & 0xFFU) << 8U);
                dst[si[pp]++] = I9100_MALI_DT_CMD_PLB_JUMP |
                                ((tile_plb_va >> 3U) & ~0xE0000003U);
                dst[si[pp]++] = I9100_MALI_DT_CMD_TILE_COMMIT;

                pp_tiles[pp]++;
                tile_idx++;
            }
        }
    }

    /* Terminate every PP stream cleanly (empty PP streams get immediate END) */
    for (pp = 0U; pp < num_pp; pp++) {
        uint32_t *dst = stream_buf + (offsets[pp] >> 2U);
        dst[si[pp]++] = 0U;
        dst[si[pp]++] = I9100_MALI_DT_CMD_STREAM_END;
        dst[si[pp]++] = 0U;
        dst[si[pp]++] = 0U;
    }

    for (i = 0U; i < I9100_MALI_DT_MAX_PP; i++) {
        if (out_offsets)
            out_offsets[i] = offsets[i];
        if (out_word_counts)
            out_word_counts[i] = si[i];
    }

    if (out_tel) {
        uint32_t min_t = pp_tiles[0];
        uint32_t max_t = pp_tiles[0];
        uint32_t fs_tiles = geom->tiled_w * geom->tiled_h;

        for (i = 0U; i < I9100_MALI_DT_MAX_PP; i++)
            out_tel->pp_tile_counts[i] = (i < num_pp) ? pp_tiles[i] : 0U;
        for (pp = 1U; pp < num_pp; pp++) {
            if (pp_tiles[pp] < min_t)
                min_t = pp_tiles[pp];
            if (pp_tiles[pp] > max_t)
                max_t = pp_tiles[pp];
        }

        out_tel->tiles_emitted = tile_idx;
        out_tel->tiles_fullscreen = fs_tiles;
        out_tel->tiles_saved = (fs_tiles >= tile_idx) ? (fs_tiles - tile_idx) : 0U;
        out_tel->pp_max_tiles = max_t;
        out_tel->pp_min_tiles = min_t;
        out_tel->pp_imbalance = max_t - min_t;
        out_tel->total_stream_bytes = needed;
        out_tel->is_fullscreen = box->is_fullscreen;
        out_tel->is_empty = box->is_empty;
    }

    return I9100_MALI_DT_OK;
}
