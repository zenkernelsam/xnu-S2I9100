/* SPDX-License-Identifier: BSD-2-Clause
 *
 * Broadcom BCM4330 B2 (ChipID 0x16834330, rev=3) Firmware/NVRAM Download &
 * SDIO Function 2 Bring-up State Machine for Samsung Galaxy S2 (GT-I9100).
 *
 * XNU Kernel Iron Rules:
 *   - Pure C99, -ffreestanding, -nostdinc safe (no <stddef.h>, no libc)
 *   - Strict VFP=0 (zero float/double)
 *   - Strict N_UNDF=0 (zero runtime integer division/modulo, zero external syms)
 */
#ifndef I9100_BCM4330_B2_FW_H
#define I9100_BCM4330_B2_FW_H

#if !defined(__cplusplus) && !defined(KERNEL)
#include <stdbool.h>
#elif !defined(__cplusplus) && !defined(__bool_true_false_are_defined)
typedef _Bool bool;
#define true 1
#define false 0
#define __bool_true_false_are_defined 1
#endif
#include <stdint.h>

#ifndef NULL
#ifdef __cplusplus
#define NULL 0
#else
#define NULL ((void *)0)
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * BCM4330 B2 Verified Real-Silicon Parameters (GT-I9100 SDHCI3 @ 0x12540000)
 * ========================================================================= */
#define I9100_BCM4330_B2_CHIPID_RAW          0x16834330U
#define I9100_BCM4330_CHIP_ID                0x4330U
#define I9100_BCM4330_B2_REV                 3U
#define I9100_BCM4330_CHIP_ID_MASK           0x0000FFFFU
#define I9100_BCM4330_CHIP_REV_SHIFT         16U
#define I9100_BCM4330_CHIP_REV_MASK          0x0000000FU

/* Backplane Core Bases & AMBA Interconnect (AI) DMP Wrappers */
#define I9100_BCM4330_CC_BASE                0x18000000U /* ChipCommon */
#define I9100_BCM4330_SDIOD_BASE             0x18002000U /* SDIO Device Core */
#define I9100_BCM4330_ARMCM3_BASE            0x18003000U /* ARM Cortex-M3 Core */
#define I9100_BCM4330_ARMCM3_WRAP            0x18103000U /* ARM CM3 AI Wrapper */
#define I9100_BCM4330_SOCRAM_BASE            0x18004000U /* SOCRAM Core */
#define I9100_BCM4330_SOCRAM_WRAP            0x18104000U /* SOCRAM AI Wrapper */

/* BCM4330 B2 SOCRAM Geometry (288 KiB = 294,912 B) */
#define I9100_BCM4330_B2_RAM_BASE            0x00000000U
#define I9100_BCM4330_B2_RAM_SIZE            0x00048000U /* 294912 B */
#define I9100_BCM4330_B2_SHARED_PTR_ADDR     (I9100_BCM4330_B2_RAM_SIZE - 4U)
#define I9100_BCM4330_B2_RESET_VEC_ADDR      0x00000000U

/* AMBA Interconnect (AI) DMP Wrapper Registers (aidmp.h) */
#define I9100_AI_IOCTRL                      0x00000408U
#define I9100_AI_IOSTATUS                    0x00000500U
#define I9100_AI_RESETCTRL                   0x00000800U
#define I9100_AI_RESETSTATUS                 0x00000804U

/* AI Wrapper Control Bits */
#define I9100_SICF_CLOCK_EN                  0x00000001U
#define I9100_SICF_FGC                       0x00000002U
#define I9100_SICF_CPUHALT                   0x00000020U
#define I9100_AIRC_RESET                     0x00000001U

/* SDIO Function Numbers & CCCR/FBR Registers */
#define I9100_B2_SDIO_FUNC_0                 0U
#define I9100_B2_SDIO_FUNC_1                 1U
#define I9100_B2_SDIO_FUNC_2                 2U

#define I9100_B2_CCCR_IOEx                   0x02U
#define I9100_B2_CCCR_IORx                   0x03U
#define I9100_B2_CCCR_IENx                   0x04U
#define I9100_B2_CCCR_FUNC1_BIT              0x02U
#define I9100_B2_CCCR_FUNC2_BIT              0x04U

#define I9100_B2_FBR1_BLKSIZE_LO             0x110U
#define I9100_B2_FBR1_BLKSIZE_HI             0x111U
#define I9100_B2_FBR2_BLKSIZE_LO             0x210U
#define I9100_B2_FBR2_BLKSIZE_HI             0x211U
#define I9100_B2_DEFAULT_F1_BLKSIZE          64U
#define I9100_B2_DEFAULT_F2_BLKSIZE          512U

/* Broadcom SBSDIO Function 1 Backplane Registers */
#define I9100_B2_SBADDRLOW                   0x1000AU
#define I9100_B2_SBADDRMID                   0x1000BU
#define I9100_B2_SBADDRHIGH                  0x1000CU
#define I9100_B2_CHIPCLKCSR                  0x1000EU

#define I9100_B2_WIN_SIZE                    0x00008000U /* 32 KiB */
#define I9100_B2_WIN_MASK                    0xFFFF8000U
#define I9100_B2_WIN_OFF_MASK                0x00007FFFU
#define I9100_B2_SB_ACCESS_2_4B              0x00008000U

/* CHIPCLKCSR Bits */
#define I9100_B2_CLK_FORCE_ALP               0x01U
#define I9100_B2_CLK_FORCE_HT                0x02U
#define I9100_B2_CLK_FORCE_ILP               0x04U
#define I9100_B2_CLK_ALP_AVAIL_REQ           0x08U
#define I9100_B2_CLK_HT_AVAIL_REQ            0x10U
#define I9100_B2_CLK_FORCE_HW_CLKREQ_OFF     0x20U
#define I9100_B2_CLK_ALP_AVAIL               0x40U
#define I9100_B2_CLK_HT_AVAIL                0x80U

/* Firmware Upload Limits */
#define I9100_BCM4330_B2_FW_MAX_CHUNK        2048U
#define I9100_BCM4330_B2_VERIFY_SLICE        256U

/* sdpcm_shared flags masks */
#define I9100_SDPCM_SHARED_VER_MASK          0x000000FFU
#define I9100_SDPCM_SHARED_ASSERT_BUILT      0x00000100U
#define I9100_SDPCM_SHARED_ASSERT            0x00000200U
#define I9100_SDPCM_SHARED_TRAP              0x00000400U
#define I9100_SDPCM_SHARED_MIN_SIZE          28U

typedef enum {
    I9100_B2_OK = 0,
    I9100_B2_ERR_INVAL = -1,
    I9100_B2_ERR_IO = -2,
    I9100_B2_ERR_CHIP_MISMATCH = -3,
    I9100_B2_ERR_CLK_TIMEOUT = -4,
    I9100_B2_ERR_CORE_RESET = -5,
    I9100_B2_ERR_RAM_BOUNDS = -6,
    I9100_B2_ERR_CRC_MISMATCH = -7,
    I9100_B2_ERR_NVRAM_FMT = -8,
    I9100_B2_ERR_NVRAM_OVERLAP = -9,
    I9100_B2_ERR_F2_TIMEOUT = -10,
    I9100_B2_ERR_FW_BOOT_TIMEOUT = -11,
    I9100_B2_ERR_FW_TRAP = -12
} i9100_bcm4330_b2_status_t;

typedef enum {
    I9100_B2_STAGE_IDLE = 0,
    I9100_B2_STAGE_ALP_CLOCK = 1,
    I9100_B2_STAGE_CHIPID_VERIFY = 2,
    I9100_B2_STAGE_CORE_PREP = 3,
    I9100_B2_STAGE_FW_UPLOAD = 4,
    I9100_B2_STAGE_NVRAM_UPLOAD = 5,
    I9100_B2_STAGE_CM3_RELEASE = 6,
    I9100_B2_STAGE_HT_CLOCK = 7,
    I9100_B2_STAGE_F2_ENABLE = 8,
    I9100_B2_STAGE_SHARED_VERIFY = 9,
    I9100_B2_STAGE_READY = 10,
    I9100_B2_STAGE_ROLLED_BACK = 11
} i9100_bcm4330_b2_stage_t;

/*
 * Pluggable SDIO F0/F1/F2 transport callbacks.
 * Matches i9100_bcm4330_ops_t and trivially wraps AGY's i9100_sdio_cmd52/cmd53.
 */
typedef struct {
    int (*cmd52_read)(void *ctx, uint8_t func, uint32_t addr, uint8_t *out_val);
    int (*cmd52_write)(void *ctx, uint8_t func, uint32_t addr, uint8_t val);
    int (*cmd53_read)(void *ctx, uint8_t func, uint32_t addr, uint8_t *buf, uint32_t len, bool incr_addr);
    int (*cmd53_write)(void *ctx, uint8_t func, uint32_t addr, const uint8_t *buf, uint32_t len, bool incr_addr);
    void (*delay_us)(void *ctx, uint32_t us); /* optional; may be NULL */
    void *ctx;
} i9100_bcm4330_b2_transport_t;

typedef struct {
    uint32_t shared_ptr;
    uint32_t flags;
    uint32_t trap_addr;
    uint32_t assert_exp_addr;
    uint32_t assert_file_addr;
    uint32_t assert_line;
    uint32_t console_addr;
    uint32_t msgtrace_addr;
} i9100_bcm4330_b2_shared_t;

typedef struct {
    i9100_bcm4330_b2_transport_t io;
    uint32_t cached_window;
    bool window_valid;
    uint32_t chipid_raw;
    uint16_t chip_id;
    uint8_t chip_rev;
    i9100_bcm4330_b2_stage_t stage;
} i9100_bcm4330_b2_ctx_t;

typedef struct {
    const uint8_t *fw_data;
    uint32_t fw_len;
    const uint8_t *nvram_txt;     /* raw text nvram_net.txt (if nvram_prebuilt == NULL) */
    uint32_t nvram_txt_len;
    const uint8_t *nvram_prebuilt;/* optional already-formatted NVRAM+trailer */
    uint32_t nvram_prebuilt_len;
    uint8_t *nvram_scratch;       /* caller scratch buffer for formatting raw nvram_txt */
    uint32_t nvram_scratch_cap;
    uint32_t max_chunk_size;      /* 0 -> default 2048 B, clamped to <= 2048 B */
    uint16_t f1_blk_size;         /* 0 -> default 64 B */
    uint16_t f2_blk_size;         /* 0 -> default 512 B */
    uint32_t max_clk_polls;       /* 0 -> default 500 */
    uint32_t max_f2_polls;        /* 0 -> default 500 */
    uint32_t max_shared_polls;    /* 0 -> default 500 */
    bool verify_fw_readback;
    bool verify_nvram_readback;
    bool rollback_on_error;
} i9100_bcm4330_b2_bringup_cfg_t;

typedef struct {
    i9100_bcm4330_b2_status_t status;
    i9100_bcm4330_b2_stage_t failed_stage;
    uint32_t chipid_raw;
    uint32_t fw_crc32;
    uint32_t fw_bytes_uploaded;
    uint32_t nvram_bytes_uploaded;
    uint32_t nvram_load_addr;
    uint32_t nvram_trailer_token;
    i9100_bcm4330_b2_shared_t shared;
    bool rolled_back;
} i9100_bcm4330_b2_report_t;

/* Initialize state machine with pluggable SDIO F0/F1/F2 transport callbacks. */
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_init(
    i9100_bcm4330_b2_ctx_t *ctx,
    const i9100_bcm4330_b2_transport_t *transport);

/* Backplane window & 32-bit register helpers (F1). */
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_set_window(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t bp_addr);
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_bp_read32(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t bp_addr,
    uint32_t *out_val);
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_bp_write32(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t bp_addr,
    uint32_t val);

/* Clock handshakes via F1 CHIPCLKCSR (0x1000E). */
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_request_alp(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t max_polls);
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_request_ht(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t max_polls);

/* Verify BCM4330 B2 ChipID (0x4330, rev=3) at ChipCommon 0x18000000. */
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_verify_chipid(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t *out_raw);

/* AMBA Interconnect (AI) core disable & reset sequences (matching brcmfmac). */
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_ai_core_disable(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t wrap_base,
    uint32_t bits);
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_ai_core_reset(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t wrap_base,
    uint32_t bits,
    uint32_t resetbits);

/* Put ARM CM3 in reset, enable SOCRAM, select ALP clock. */
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_prep_cores(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t max_clk_polls);

/* Table-driven IEEE 802.3 CRC32 (zero division). */
uint32_t i9100_bcm4330_b2_crc32_update(uint32_t crc, const uint8_t *data, uint32_t len);
uint32_t i9100_bcm4330_b2_crc32(const uint8_t *data, uint32_t len);

/* Chunked F1 backplane RAM upload (<= 2048 B chunks, 32 KiB window auto-update). */
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_upload_ram(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t ram_addr,
    const uint8_t *data,
    uint32_t len,
    uint32_t max_chunk,
    bool verify_readback,
    uint32_t *out_crc32);

/*
 * Format raw NVRAM text (strip '#' comments & blank lines, NUL-terminate
 * key=val pairs, 4-byte align, append Broadcom ((~words) << 16) | words trailer).
 */
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_format_nvram(
    const uint8_t *raw_txt,
    uint32_t raw_len,
    uint8_t *out_buf,
    uint32_t out_cap,
    uint32_t *out_total_len,
    uint32_t *out_trailer_token);

/* Release ARM CM3 reset, request HT clock, enable/poll F2, verify shared_info. */
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_release_and_bringup_f2(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint16_t f1_blk_size,
    uint16_t f2_blk_size,
    uint32_t max_clk_polls,
    uint32_t max_f2_polls,
    uint32_t max_shared_polls,
    uint32_t nvram_trailer_token,
    i9100_bcm4330_b2_shared_t *out_shared);

/* Safe rollback: disable F2 in CCCR_IOEx and hold ARM CM3 back in reset. */
void i9100_bcm4330_b2_rollback(i9100_bcm4330_b2_ctx_t *ctx);

/* Full end-to-end BCM4330 B2 firmware + NVRAM download & F2 bring-up pipeline. */
i9100_bcm4330_b2_status_t i9100_bcm4330_b2_bringup(
    i9100_bcm4330_b2_ctx_t *ctx,
    const i9100_bcm4330_b2_bringup_cfg_t *cfg,
    i9100_bcm4330_b2_report_t *out_report);

#ifdef __cplusplus
}
#endif

#endif /* I9100_BCM4330_B2_FW_H */
