/*
 * i9100_mali_zerocopy_wb.h
 *
 * GPU God-Mode Optimization #1:
 * Mali-400 MP4 (Utgard) 4-PP Zero-Copy Direct Writeback (WB[0]) to
 * Exynos4210 FIMD Ping-Pong FB0/FB1 (480x800 linear BGRA8888/XRGB8888).
 *
 * XNU kernel-safe standalone C99 module:
 *   - -nostdinc safe: only <stdint.h>, zero stddef/stdbool/libc headers
 *   - Strict VFP=0: zero float/double
 *   - Strict N_UNDF=0: zero runtime division/modulo (shifts & masks only)
 *   - Gated behind boot-arg i9100_mali_zc_fb=1 with automatic fallback
 *
 * Register layout cross-checked against mesa-lima:
 *   research/mesa-lima/src/gallium/drivers/lima/{lima_gpu.h,lima_job.c,lima_format.c}
 */
#ifndef I9100_MALI_ZEROCOPY_WB_H
#define I9100_MALI_ZEROCOPY_WB_H

#include <stdint.h>

#ifndef NULL
#define NULL ((void *)0)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Exynos4210 GT-I9100 FIMD WINCON0 native 480x800 linear 32-bpp geometry */
#define I9100_MALI_ZC_FIMD_WIDTH            480U
#define I9100_MALI_ZC_FIMD_HEIGHT           800U
#define I9100_MALI_ZC_FIMD_BPP              4U
#define I9100_MALI_ZC_FIMD_STRIDE           1920U       /* 480 * 4 */
#define I9100_MALI_ZC_FIMD_PITCH_8B         240U        /* 1920 >> 3 (0xF0) */
#define I9100_MALI_ZC_FIMD_BYTES            1536000U    /* 480 * 800 * 4 = 1.4648 MiB */
#define I9100_MALI_ZC_FIMD_PAGES            375U        /* 1536000 >> 12 */
#define I9100_MALI_ZC_PAGE_SHIFT            12U
#define I9100_MALI_ZC_PAGE_SIZE             4096U
#define I9100_MALI_ZC_PAGE_MASK             0xFFFU
#define I9100_MALI_ZC_ALIGN_BYTES           64U
#define I9100_MALI_ZC_ALIGN_MASK            0x3FU

/* Mali-400 MMU PT slot 38 reserved 2 MiB windows for FIMD FB0 & FB1 */
#define I9100_MALI_ZC_FB0_VA                0x09800000U /* PT slot 38 [0..374] */
#define I9100_MALI_ZC_FB1_VA                0x09A00000U /* PT slot 38 [512..886] */
#define I9100_MALI_ZC_FB_WINDOW_BYTES       0x00200000U /* 2 MiB per slot */

/* Estimated copy_us eliminated per zero-copy hit (~4.4 ms CPU/DMA copy) */
#define I9100_MALI_ZC_SAVED_COPY_US_DEFAULT 4400U

/* Mali-400 Utgard PP WB[0] hardware register values (mesa-lima verified) */
#define I9100_MALI_PP_WB_REG_WORDS          12U
#define I9100_MALI_PP_WB_TYPE_DISABLED      0x00U
#define I9100_MALI_PP_WB_TYPE_DEPTH_STENCIL 0x01U
#define I9100_MALI_PP_WB_TYPE_COLOR         0x02U

#define I9100_MALI_PP_WB_FMT_B5G6R5         0x00U
#define I9100_MALI_PP_WB_FMT_B5G5R5A1       0x01U
#define I9100_MALI_PP_WB_FMT_B4G4R4A4       0x02U
#define I9100_MALI_PP_WB_FMT_B8G8R8A8       0x03U       /* LIMA_PIXEL_FORMAT_B8G8R8A8 */

#define I9100_MALI_PP_WB_LAYOUT_LINEAR      0x00U       /* 0x0 linear, 0x2 tiled */
#define I9100_MALI_PP_WB_LAYOUT_TILED       0x02U

#define I9100_MALI_PP_WB_FLAG_NONE          0x00U
#define I9100_MALI_PP_WB_FLAG_DITHER        0x01U
#define I9100_MALI_PP_WB_FLAG_SWAP_RB       0x04U       /* swap_channels ? 0x4 : 0x0 */

/* Caller pixel format IDs */
#define I9100_MALI_ZC_PIXFMT_BGRA8888       0U /* Native FIMD WINCON0 XRGB8888/ARGB8888 LE */
#define I9100_MALI_ZC_PIXFMT_BGRX8888       1U /* Native FIMD WINCON0 XRGB8888 LE */
#define I9100_MALI_ZC_PIXFMT_RGBA8888       2U /* Requires WB0 RB-swap flag (0x4) */
#define I9100_MALI_ZC_PIXFMT_RGBX8888       3U /* Requires WB0 RB-swap flag (0x4) */

/* Return / fallback reason codes */
#define I9100_MALI_ZC_OK                    0
#define I9100_MALI_ZC_FALLBACK_DISABLED     1
#define I9100_MALI_ZC_FALLBACK_NOT_READY    2
#define I9100_MALI_ZC_FALLBACK_OFFSCREEN    3
#define I9100_MALI_ZC_FALLBACK_BAD_DIM      4
#define I9100_MALI_ZC_FALLBACK_BAD_STRIDE   5
#define I9100_MALI_ZC_FALLBACK_UNALIGNED    6
#define I9100_MALI_ZC_FALLBACK_BAD_FORMAT   7
#define I9100_MALI_ZC_FALLBACK_VA_OOB       8
#define I9100_MALI_ZC_FALLBACK_INVAL        9

/*
 * Exact 12-word Mali-400 PP WB[0] register block matching mesa-lima
 * `struct lima_pp_wb_reg` (PP base + 0x100 .. 0x12C).
 */
struct i9100_mali_zc_wb0_regs {
    uint32_t type;              /* [0] 0x100: 0x02 color buffer */
    uint32_t address;           /* [1] 0x104: 64B-aligned Mali GPU VA */
    uint32_t pixel_format;      /* [2] 0x108: 0x03 B8G8R8A8 */
    uint32_t downsample_factor; /* [3] 0x10C: 0x00 none */
    uint32_t pixel_layout;      /* [4] 0x110: 0x00 linear */
    uint32_t pitch;             /* [5] 0x114: stride >> 3 (240 for 1920 B) */
    uint32_t flags;             /* [6] 0x118: bit 2 = swap R/B, bit 0 = dither */
    uint32_t mrt_bits;          /* [7] 0x11C: 0x00 single-sample */
    uint32_t mrt_pitch;         /* [8] 0x120: 0x00 */
    uint32_t unused0;           /* [9] 0x124: 0x00 */
    uint32_t unused1;           /* [10] 0x128: 0x00 */
    uint32_t unused2;           /* [11] 0x12C: 0x00 */
};

/* Mali-400 MMU VA mapping descriptor for one FIMD scanout buffer (FB0 or FB1) */
struct i9100_mali_zc_mmu_desc {
    uint32_t gpu_va;
    uint32_t phys_base;
    uint32_t size_bytes;
    uint32_t page_count;
    uint32_t stride_bytes;
    uint32_t pitch_8b;
    uint32_t mapped;
};

/* Per-frame request describing the PP render target */
struct i9100_mali_zc_target_req {
    uint32_t width;
    uint32_t height;
    uint32_t stride_bytes;
    uint32_t pixel_format;
    uint32_t is_scanout;
    uint32_t enable_dither;
    uint32_t fallback_va;
};

/* Decision produced for the current PP job */
struct i9100_mali_zc_decision {
    uint32_t use_zerocopy;
    uint32_t reason;
    uint32_t buf_idx;
    uint32_t target_va;
    uint32_t target_pa;
    uint32_t wb0_words[I9100_MALI_PP_WB_REG_WORDS];
};

/* Ping-pong state machine & telemetry counters */
struct i9100_mali_zc_state {
    uint32_t enabled;
    uint32_t double_buf;
    uint32_t front_idx;
    uint32_t back_idx;
    struct i9100_mali_zc_mmu_desc fb[2];
    uint64_t zc_hits;
    uint64_t zc_fallbacks;
    uint64_t saved_copy_us_est;
    uint32_t last_fallback_reason;
    uint32_t swaps_committed;
};

void i9100_mali_zc_init(struct i9100_mali_zc_state *st, uint32_t enable_flag);
void i9100_mali_zc_set_enabled(struct i9100_mali_zc_state *st, uint32_t enable_flag);

int i9100_mali_zc_register_fb(struct i9100_mali_zc_state *st,
                              uint32_t idx,
                              uint32_t gpu_va,
                              uint32_t phys_base,
                              uint32_t size_bytes);

void i9100_mali_zc_unregister_fb(struct i9100_mali_zc_state *st, uint32_t idx);

int i9100_mali_zc_validate_va_bounds(const struct i9100_mali_zc_mmu_desc *desc,
                                     uint32_t va,
                                     uint32_t span_bytes);

int i9100_mali_zc_encode_wb0(uint32_t target_va,
                             uint32_t stride_bytes,
                             uint32_t pixel_format,
                             uint32_t enable_dither,
                             uint32_t out_wb0[I9100_MALI_PP_WB_REG_WORDS]);

int i9100_mali_zc_prepare_target(struct i9100_mali_zc_state *st,
                                 const struct i9100_mali_zc_target_req *req,
                                 struct i9100_mali_zc_decision *out);

int i9100_mali_zc_commit_swap(struct i9100_mali_zc_state *st,
                              uint32_t rendered_idx,
                              uint32_t *out_front_pa);

#ifdef __cplusplus
}
#endif

#endif /* I9100_MALI_ZEROCOPY_WB_H */
