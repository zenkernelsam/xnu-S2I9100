#ifndef I9100_BCM4330_SDIO_H
#define I9100_BCM4330_SDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* SDIO Function Numbers */
#define I9100_SDIO_FUNC_0                   0U
#define I9100_SDIO_FUNC_1                   1U /* Backplane */
#define I9100_SDIO_FUNC_2                   2U /* WLAN frames */

/* SDIO CCCR (Function 0) Registers */
#define I9100_SDIO_CCCR_CCCR                0x00U
#define I9100_SDIO_CCCR_SD                  0x01U
#define I9100_SDIO_CCCR_IOEx                0x02U
#define I9100_SDIO_CCCR_IORx                0x03U
#define I9100_SDIO_CCCR_IENx                0x04U
#define I9100_SDIO_CCCR_INTx                0x05U
#define I9100_SDIO_CCCR_ABORT               0x06U
#define I9100_SDIO_CCCR_IF                  0x07U
#define I9100_SDIO_CCCR_CAPS                0x08U
#define I9100_SDIO_CCCR_CIS                 0x09U /* 3 bytes: 0x09..0x0B */
#define I9100_SDIO_CCCR_BLKSIZE_0           0x10U /* 2 bytes: 0x10..0x11 */
#define I9100_SDIO_CCCR_SPEED               0x13U

/* SDIO FBR (Function 1 / Function 2) Base & Offsets */
#define I9100_SDIO_FBR_BASE(func)           (((uint32_t)(func)) << 8U)
#define I9100_SDIO_FBR_STD_IF               0x00U
#define I9100_SDIO_FBR_CIS                  0x09U /* 3 bytes */
#define I9100_SDIO_FBR_BLKSIZE              0x10U /* 2 bytes */

/* Broadcom BCM4330 SDIO Function 1 Backplane Registers */
#define I9100_SBSDIO_FUNC1_SBADDRLOW        0x1000AU
#define I9100_SBSDIO_FUNC1_SBADDRMID        0x1000BU
#define I9100_SBSDIO_FUNC1_SBADDRHIGH       0x1000CU
#define I9100_SBSDIO_FUNC1_FRAMECTRL        0x1000DU
#define I9100_SBSDIO_FUNC1_CHIPCLKCSR       0x1000EU
#define I9100_SBSDIO_FUNC1_SDIOPULLUP       0x1000FU
#define I9100_SBSDIO_FUNC1_WFRAMEBCLO       0x10019U
#define I9100_SBSDIO_FUNC1_WFRAMEBCHI       0x1001AU
#define I9100_SBSDIO_FUNC1_RFRAMEBCLO       0x1001BU
#define I9100_SBSDIO_FUNC1_RFRAMEBCHI       0x1001CU

/* Backplane Window Geometry (32 KB) */
#define I9100_SBSDIO_SB_OFT_ADDR_MASK       0x00007FFFU
#define I9100_SBSDIO_SB_WINDOW_MASK         0xFFFF8000U
#define I9100_SBSDIO_SB_WINDOW_SIZE         0x00008000U
#define I9100_SBSDIO_SB_ACCESS_2_4B_FLAG    0x00008000U

/* CHIPCLKCSR Bits */
#define I9100_SBSDIO_FORCE_ALP              0x01U
#define I9100_SBSDIO_FORCE_HT               0x02U
#define I9100_SBSDIO_FORCE_ILP              0x04U
#define I9100_SBSDIO_ALP_AVAIL_REQ          0x08U
#define I9100_SBSDIO_HT_AVAIL_REQ           0x10U
#define I9100_SBSDIO_FORCE_HW_CLKREQ_OFF    0x20U
#define I9100_SBSDIO_ALP_AVAIL              0x40U
#define I9100_SBSDIO_HT_AVAIL               0x80U

/* CIS Tuple Codes & Expected BCM4330 IDs */
#define I9100_CISTPL_NULL                   0x00U
#define I9100_CISTPL_MANFID                 0x20U
#define I9100_CISTPL_FUNCE                  0x22U
#define I9100_CISTPL_END                    0xFFU

#define I9100_BCM4330_MANFID                0x02D0U
#define I9100_BCM4330_PRODID                0x4330U

#define I9100_BCM4330_DEFAULT_CHUNK_SIZE    512U
#define I9100_BCM4330_VERIFY_BUF_SIZE       512U

typedef enum {
    I9100_BCM4330_OK = 0,
    I9100_BCM4330_ERR_INVAL = -1,
    I9100_BCM4330_ERR_CIS_MALFORMED = -2,
    I9100_BCM4330_ERR_CIS_MISMATCH = -3,
    I9100_BCM4330_ERR_IO = -4,
    I9100_BCM4330_ERR_TIMEOUT = -5,
    I9100_BCM4330_ERR_CRC_MISMATCH = -6,
    I9100_BCM4330_ERR_STATE = -7
} i9100_bcm4330_status_t;

typedef enum {
    I9100_BCM4330_CLK_OFF = 0,
    I9100_BCM4330_CLK_REQ_ALP = 1,
    I9100_BCM4330_CLK_ALP_READY = 2,
    I9100_BCM4330_CLK_REQ_HT = 3,
    I9100_BCM4330_CLK_HT_READY = 4,
    I9100_BCM4330_CLK_ERROR = 5
} i9100_bcm4330_clk_state_t;

typedef struct {
    bool has_manfid;
    uint16_t manf_id;
    uint16_t prod_id;
    bool has_funce_f0;
    uint16_t f0_max_blk_size;
    uint8_t f0_max_speed;
    bool has_funce_fn;
    uint16_t fn_max_blk_size;
} i9100_bcm4330_cis_info_t;

typedef struct {
    uint32_t window_base;
    uint8_t reg_low;
    uint8_t reg_mid;
    uint8_t reg_high;
    uint32_t sdio_offset;
    size_t chunk_len;
} i9100_bcm4330_window_t;

typedef struct {
    int (*cmd52_read)(void *ctx, uint8_t func, uint32_t addr, uint8_t *out_val);
    int (*cmd52_write)(void *ctx, uint8_t func, uint32_t addr, uint8_t val);
    int (*cmd53_read)(void *ctx, uint8_t func, uint32_t addr, uint8_t *buf, size_t len, bool incr_addr);
    int (*cmd53_write)(void *ctx, uint8_t func, uint32_t addr, const uint8_t *buf, size_t len, bool incr_addr);
    void *ctx;
} i9100_bcm4330_ops_t;

typedef struct {
    i9100_bcm4330_ops_t ops;
    i9100_bcm4330_clk_state_t clk_state;
    uint32_t cached_window;
    bool window_valid;
    uint16_t f1_blk_size;
    uint16_t f2_blk_size;
} i9100_bcm4330_sdio_t;

/* Initialize SDIO host state machine with transport callbacks. */
i9100_bcm4330_status_t i9100_bcm4330_init(i9100_bcm4330_sdio_t *dev,
                                          const i9100_bcm4330_ops_t *ops);

/* Parse raw CIS tuple stream; validates Broadcom 0x02D0/0x4330 if require_bcm4330 is true. */
i9100_bcm4330_status_t i9100_bcm4330_parse_cis(const uint8_t *cis_buf,
                                               size_t cis_len,
                                               bool require_bcm4330,
                                               i9100_bcm4330_cis_info_t *out_info);

/* Compute 32KB backplane window register values and bounded transfer length. */
i9100_bcm4330_status_t i9100_bcm4330_calc_window(uint32_t backplane_addr,
                                                 size_t req_len,
                                                 bool access_32bit,
                                                 i9100_bcm4330_window_t *out_win);

/* Program SBADDR{LOW,MID,HIGH} via CMD52 only when cached window changes. */
i9100_bcm4330_status_t i9100_bcm4330_set_window(i9100_bcm4330_sdio_t *dev,
                                                uint32_t backplane_addr);

/* ALP/HT clock handshake state machine via SBSDIO_FUNC1_CHIPCLKCSR. */
i9100_bcm4330_status_t i9100_bcm4330_request_alp(i9100_bcm4330_sdio_t *dev,
                                                 uint32_t max_polls);
i9100_bcm4330_status_t i9100_bcm4330_request_ht(i9100_bcm4330_sdio_t *dev,
                                                uint32_t max_polls);
i9100_bcm4330_status_t i9100_bcm4330_release_clock(i9100_bcm4330_sdio_t *dev);

/* Table-driven IEEE 802.3 CRC32 (zero division). */
uint32_t i9100_bcm4330_crc32_update(uint32_t crc_state, const uint8_t *data, size_t len);
uint32_t i9100_bcm4330_crc32(const uint8_t *data, size_t len);

/*
 * Chunked RAM firmware download across 32KB backplane windows with optional
 * readback CRC32 verification.
 */
i9100_bcm4330_status_t i9100_bcm4330_download_ram(i9100_bcm4330_sdio_t *dev,
                                                  uint32_t ram_addr,
                                                  const uint8_t *fw_data,
                                                  size_t fw_len,
                                                  size_t max_chunk,
                                                  bool verify_crc,
                                                  uint32_t *out_crc32);

#ifdef __cplusplus
}
#endif

#endif /* I9100_BCM4330_SDIO_H */
