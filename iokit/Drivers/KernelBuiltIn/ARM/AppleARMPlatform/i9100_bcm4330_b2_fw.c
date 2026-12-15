/* SPDX-License-Identifier: BSD-2-Clause
 *
 * Broadcom BCM4330 B2 (ChipID 0x16834330, rev=3) Firmware/NVRAM Download &
 * SDIO Function 2 Bring-up State Machine for Samsung Galaxy S2 (GT-I9100).
 */
#include "i9100_bcm4330_b2_fw.h"

#define B2_DEFAULT_POLLS         500U
#define B2_AI_RESET_POLLS        32U

static const uint32_t g_b2_crc32_tbl[256] = {
    0x00000000U, 0x77073096U, 0xEE0E612CU, 0x990951BAU,
    0x076DC419U, 0x706AF48FU, 0xE963A535U, 0x9E6495A3U,
    0x0EDB8832U, 0x79DCB8A4U, 0xE0D5E91EU, 0x97D2D988U,
    0x09B64C2BU, 0x7EB17CBDU, 0xE7B82D07U, 0x90BF1D91U,
    0x1DB71064U, 0x6AB020F2U, 0xF3B97148U, 0x84BE41DEU,
    0x1ADAD47DU, 0x6DDDE4EBU, 0xF4D4B551U, 0x83D385C7U,
    0x136C9856U, 0x646BA8C0U, 0xFD62F97AU, 0x8A65C9ECU,
    0x14015C4FU, 0x63066CD9U, 0xFA0F3D63U, 0x8D080DF5U,
    0x3B6E20C8U, 0x4C69105EU, 0xD56041E4U, 0xA2677172U,
    0x3C03E4D1U, 0x4B04D447U, 0xD20D85FDU, 0xA50AB56BU,
    0x35B5A8FAU, 0x42B2986CU, 0xDBBBC9D6U, 0xACBCF940U,
    0x32D86CE3U, 0x45DF5C75U, 0xDCD60DCFU, 0xABD13D59U,
    0x26D930ACU, 0x51DE003AU, 0xC8D75180U, 0xBFD06116U,
    0x21B4F4B5U, 0x56B3C423U, 0xCFBA9599U, 0xB8BDA50FU,
    0x2802B89EU, 0x5F058808U, 0xC60CD9B2U, 0xB10BE924U,
    0x2F6F7C87U, 0x58684C11U, 0xC1611DABU, 0xB6662D3DU,
    0x76DC4190U, 0x01DB7106U, 0x98D220BCU, 0xEFD5102AU,
    0x71B18589U, 0x06B6B51FU, 0x9FBFE4A5U, 0xE8B8D433U,
    0x7807C9A2U, 0x0F00F934U, 0x9609A88EU, 0xE10E9818U,
    0x7F6A0DBBU, 0x086D3D2DU, 0x91646C97U, 0xE6635C01U,
    0x6B6B51F4U, 0x1C6C6162U, 0x856530D8U, 0xF262004EU,
    0x6C0695EDU, 0x1B01A57BU, 0x8208F4C1U, 0xF50FC457U,
    0x65B0D9C6U, 0x12B7E950U, 0x8BBEB8EAU, 0xFCB9887CU,
    0x62DD1DDFU, 0x15DA2D49U, 0x8CD37CF3U, 0xFBD44C65U,
    0x4DB26158U, 0x3AB551CEU, 0xA3BC0074U, 0xD4BB30E2U,
    0x4ADFA541U, 0x3DD895D7U, 0xA4D1C46DU, 0xD3D6F4FBU,
    0x4369E96AU, 0x346ED9FCU, 0xAD678846U, 0xDA60B8D0U,
    0x44042D73U, 0x33031DE5U, 0xAA0A4C5FU, 0xDD0D7CC9U,
    0x5005713CU, 0x270241AAU, 0xBE0B1010U, 0xC90C2086U,
    0x5768B525U, 0x206F85B3U, 0xB966D409U, 0xCE61E49FU,
    0x5EDEF90EU, 0x29D9C998U, 0xB0D09822U, 0xC7D7A8B4U,
    0x59B33D17U, 0x2EB40D81U, 0xB7BD5C3BU, 0xC0BA6CADU,
    0xEDB88320U, 0x9ABFB3B6U, 0x03B6E20CU, 0x74B1D29AU,
    0xEAD54739U, 0x9DD277AFU, 0x04DB2615U, 0x73DC1683U,
    0xE3630B12U, 0x94643B84U, 0x0D6D6A3EU, 0x7A6A5AA8U,
    0xE40ECF0BU, 0x9309FF9DU, 0x0A00AE27U, 0x7D079EB1U,
    0xF00F9344U, 0x8708A3D2U, 0x1E01F268U, 0x6906C2FEU,
    0xF762575DU, 0x806567CBU, 0x196C3671U, 0x6E6B06E7U,
    0xFED41B76U, 0x89D32BE0U, 0x10DA7A5AU, 0x67DD4ACCU,
    0xF9B9DF6FU, 0x8EBEEFF9U, 0x17B7BE43U, 0x60B08ED5U,
    0xD6D6A3E8U, 0xA1D1937EU, 0x38D8C2C4U, 0x4FDFF252U,
    0xD1BB67F1U, 0xA6BC5767U, 0x3FB506DDU, 0x48B2364BU,
    0xD80D2BDAU, 0xAF0A1B4CU, 0x36034AF6U, 0x41047A60U,
    0xDF60EFC3U, 0xA867DF55U, 0x316E8EEFU, 0x4669BE79U,
    0xCB61B38CU, 0xBC66831AU, 0x256FD2A0U, 0x5268E236U,
    0xCC0C7795U, 0xBB0B4703U, 0x220216B9U, 0x5505262FU,
    0xC5BA3BBEU, 0xB2BD0B28U, 0x2BB45A92U, 0x5CB36A04U,
    0xC2D7FFA7U, 0xB5D0CF31U, 0x2CD99E8BU, 0x5BDEAE1DU,
    0x9B64C2B0U, 0xEC63F226U, 0x756AA39CU, 0x026D930AU,
    0x9C0906A9U, 0xEB0E363FU, 0x72076785U, 0x05005713U,
    0x95BF4A82U, 0xE2B87A14U, 0x7BB12BAEU, 0x0CB61B38U,
    0x92D28E9BU, 0xE5D5BE0DU, 0x7CDCEFB7U, 0x0BDBDF21U,
    0x86D3D2D4U, 0xF1D4E242U, 0x68DDB3F8U, 0x1FDA836EU,
    0x81BE16CDU, 0xF6B9265BU, 0x6FB077E1U, 0x18B74777U,
    0x88085AE6U, 0xFF0F6A70U, 0x66063BCAU, 0x11010B5CU,
    0x8F659EFFU, 0xF862AE69U, 0x616BFFD3U, 0x166CCF45U,
    0xA00AE278U, 0xD70DD2EEU, 0x4E048354U, 0x3903B3C2U,
    0xA7672661U, 0xD06016F7U, 0x4969474DU, 0x3E6E77DBU,
    0xAED16A4AU, 0xD9D65ADCU, 0x40DF0B66U, 0x37D83BF0U,
    0xA9BCAE53U, 0xDEBB9EC5U, 0x47B2CF7FU, 0x30B5FFE9U,
    0xBDBDF21CU, 0xCABAC28AU, 0x53B39330U, 0x24B4A3A6U,
    0xBAD03605U, 0xCDD70693U, 0x54DE5729U, 0x23D967BFU,
    0xB3667A2EU, 0xC4614AB8U, 0x5D681B02U, 0x2A6F2B94U,
    0xB40BBE37U, 0xC30C8EA1U, 0x5A05DF1BU, 0x2D02EF8DU
};

static void b2_delay_us(const i9100_bcm4330_b2_ctx_t *ctx, uint32_t us)
{
    if (ctx != NULL && ctx->io.delay_us != NULL) {
        ctx->io.delay_us(ctx->io.ctx, us);
    }
}

static uint32_t b2_le32_load(const uint8_t b[4])
{
    return ((uint32_t)b[0]) |
           (((uint32_t)b[1]) << 8U) |
           (((uint32_t)b[2]) << 16U) |
           (((uint32_t)b[3]) << 24U);
}

static void b2_le32_store(uint8_t b[4], uint32_t v)
{
    b[0] = (uint8_t)(v & 0xFFU);
    b[1] = (uint8_t)((v >> 8U) & 0xFFU);
    b[2] = (uint8_t)((v >> 16U) & 0xFFU);
    b[3] = (uint8_t)((v >> 24U) & 0xFFU);
}

static bool b2_is_ws(uint8_t ch)
{
    return (ch == (uint8_t)' ' || ch == (uint8_t)'\t');
}

static bool b2_is_eol(uint8_t ch)
{
    return (ch == (uint8_t)'\n' || ch == (uint8_t)'\r');
}

uint32_t i9100_bcm4330_b2_crc32_update(uint32_t crc, const uint8_t *data, uint32_t len)
{
    uint32_t i;
    if (data == NULL) {
        return crc;
    }
    for (i = 0U; i < len; ++i) {
        uint8_t idx = (uint8_t)((crc ^ (uint32_t)data[i]) & 0xFFU);
        crc = (crc >> 8U) ^ g_b2_crc32_tbl[idx];
    }
    return crc;
}

uint32_t i9100_bcm4330_b2_crc32(const uint8_t *data, uint32_t len)
{
    return i9100_bcm4330_b2_crc32_update(0xFFFFFFFFU, data, len) ^ 0xFFFFFFFFU;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_init(
    i9100_bcm4330_b2_ctx_t *ctx,
    const i9100_bcm4330_b2_transport_t *transport)
{
    if (ctx == NULL || transport == NULL) {
        return I9100_B2_ERR_INVAL;
    }
    if (transport->cmd52_read == NULL || transport->cmd52_write == NULL ||
        transport->cmd53_read == NULL || transport->cmd53_write == NULL) {
        return I9100_B2_ERR_INVAL;
    }

    ctx->io = *transport;
    ctx->cached_window = 0U;
    ctx->window_valid = false;
    ctx->chipid_raw = 0U;
    ctx->chip_id = 0U;
    ctx->chip_rev = 0U;
    ctx->stage = I9100_B2_STAGE_IDLE;
    return I9100_B2_OK;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_set_window(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t bp_addr)
{
    uint32_t win;
    uint8_t low;
    uint8_t mid;
    uint8_t high;

    if (ctx == NULL) {
        return I9100_B2_ERR_INVAL;
    }

    win = bp_addr & I9100_B2_WIN_MASK;
    if (ctx->window_valid && ctx->cached_window == win) {
        return I9100_B2_OK;
    }

    low = (uint8_t)((win >> 8U) & 0x80U);
    mid = (uint8_t)((win >> 16U) & 0xFFU);
    high = (uint8_t)((win >> 24U) & 0xFFU);

    if (ctx->io.cmd52_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_1, I9100_B2_SBADDRLOW, low) != 0) {
        ctx->window_valid = false;
        return I9100_B2_ERR_IO;
    }
    if (ctx->io.cmd52_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_1, I9100_B2_SBADDRMID, mid) != 0) {
        ctx->window_valid = false;
        return I9100_B2_ERR_IO;
    }
    if (ctx->io.cmd52_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_1, I9100_B2_SBADDRHIGH, high) != 0) {
        ctx->window_valid = false;
        return I9100_B2_ERR_IO;
    }

    ctx->cached_window = win;
    ctx->window_valid = true;
    return I9100_B2_OK;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_bp_read32(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t bp_addr,
    uint32_t *out_val)
{
    i9100_bcm4330_b2_status_t st;
    uint32_t sdio_addr;
    uint8_t buf[4];

    if (ctx == NULL || out_val == NULL || (bp_addr & 3U) != 0U) {
        return I9100_B2_ERR_INVAL;
    }

    st = i9100_bcm4330_b2_set_window(ctx, bp_addr);
    if (st != I9100_B2_OK) {
        return st;
    }

    sdio_addr = (bp_addr & I9100_B2_WIN_OFF_MASK) | I9100_B2_SB_ACCESS_2_4B;
    if (ctx->io.cmd53_read(ctx->io.ctx, I9100_B2_SDIO_FUNC_1, sdio_addr, buf, 4U, true) != 0) {
        return I9100_B2_ERR_IO;
    }

    *out_val = b2_le32_load(buf);
    return I9100_B2_OK;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_bp_write32(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t bp_addr,
    uint32_t val)
{
    i9100_bcm4330_b2_status_t st;
    uint32_t sdio_addr;
    uint8_t buf[4];

    if (ctx == NULL || (bp_addr & 3U) != 0U) {
        return I9100_B2_ERR_INVAL;
    }

    st = i9100_bcm4330_b2_set_window(ctx, bp_addr);
    if (st != I9100_B2_OK) {
        return st;
    }

    b2_le32_store(buf, val);
    sdio_addr = (bp_addr & I9100_B2_WIN_OFF_MASK) | I9100_B2_SB_ACCESS_2_4B;
    if (ctx->io.cmd53_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_1, sdio_addr, buf, 4U, true) != 0) {
        return I9100_B2_ERR_IO;
    }
    return I9100_B2_OK;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_request_alp(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t max_polls)
{
    uint32_t polls;
    uint32_t i;
    uint8_t csr = 0U;

    if (ctx == NULL) {
        return I9100_B2_ERR_INVAL;
    }

    polls = (max_polls == 0U) ? B2_DEFAULT_POLLS : max_polls;
    ctx->stage = I9100_B2_STAGE_ALP_CLOCK;

    if (ctx->io.cmd52_write(ctx->io.ctx,
                            I9100_B2_SDIO_FUNC_1,
                            I9100_B2_CHIPCLKCSR,
                            (uint8_t)(I9100_B2_CLK_FORCE_ALP | I9100_B2_CLK_ALP_AVAIL_REQ)) != 0) {
        return I9100_B2_ERR_IO;
    }

    for (i = 0U; i < polls; ++i) {
        if (ctx->io.cmd52_read(ctx->io.ctx, I9100_B2_SDIO_FUNC_1, I9100_B2_CHIPCLKCSR, &csr) != 0) {
            return I9100_B2_ERR_IO;
        }
        if ((csr & I9100_B2_CLK_ALP_AVAIL) != 0U) {
            return I9100_B2_OK;
        }
        b2_delay_us(ctx, 100U);
    }

    return I9100_B2_ERR_CLK_TIMEOUT;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_request_ht(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t max_polls)
{
    uint32_t polls;
    uint32_t i;
    uint8_t csr = 0U;

    if (ctx == NULL) {
        return I9100_B2_ERR_INVAL;
    }

    polls = (max_polls == 0U) ? B2_DEFAULT_POLLS : max_polls;
    ctx->stage = I9100_B2_STAGE_HT_CLOCK;

    if (ctx->io.cmd52_write(ctx->io.ctx,
                            I9100_B2_SDIO_FUNC_1,
                            I9100_B2_CHIPCLKCSR,
                            I9100_B2_CLK_HT_AVAIL_REQ) != 0) {
        return I9100_B2_ERR_IO;
    }

    for (i = 0U; i < polls; ++i) {
        if (ctx->io.cmd52_read(ctx->io.ctx, I9100_B2_SDIO_FUNC_1, I9100_B2_CHIPCLKCSR, &csr) != 0) {
            return I9100_B2_ERR_IO;
        }
        if ((csr & I9100_B2_CLK_HT_AVAIL) != 0U) {
            return I9100_B2_OK;
        }
        b2_delay_us(ctx, 100U);
    }

    return I9100_B2_ERR_CLK_TIMEOUT;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_verify_chipid(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t *out_raw)
{
    i9100_bcm4330_b2_status_t st;
    uint32_t raw = 0U;
    uint16_t cid;
    uint8_t rev;

    if (ctx == NULL) {
        return I9100_B2_ERR_INVAL;
    }

    ctx->stage = I9100_B2_STAGE_CHIPID_VERIFY;
    st = i9100_bcm4330_b2_bp_read32(ctx, I9100_BCM4330_CC_BASE, &raw);
    if (st != I9100_B2_OK) {
        return st;
    }

    cid = (uint16_t)(raw & I9100_BCM4330_CHIP_ID_MASK);
    rev = (uint8_t)((raw >> I9100_BCM4330_CHIP_REV_SHIFT) & I9100_BCM4330_CHIP_REV_MASK);
    ctx->chipid_raw = raw;
    ctx->chip_id = cid;
    ctx->chip_rev = rev;
    if (out_raw != NULL) {
        *out_raw = raw;
    }

    if (cid != I9100_BCM4330_CHIP_ID || rev != I9100_BCM4330_B2_REV) {
        return I9100_B2_ERR_CHIP_MISMATCH;
    }
    return I9100_B2_OK;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_ai_core_disable(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t wrap_base,
    uint32_t bits)
{
    i9100_bcm4330_b2_status_t st;
    uint32_t val = 0U;
    uint32_t i;
    bool in_reset = false;

    if (ctx == NULL || (wrap_base & 0xFFFU) != 0U) {
        return I9100_B2_ERR_INVAL;
    }

    st = i9100_bcm4330_b2_bp_read32(ctx, wrap_base + I9100_AI_RESETCTRL, &val);
    if (st != I9100_B2_OK) {
        return st;
    }
    if ((val & I9100_AIRC_RESET) != 0U) {
        return I9100_B2_OK;
    }

    st = i9100_bcm4330_b2_bp_write32(ctx,
                                     wrap_base + I9100_AI_IOCTRL,
                                     bits | I9100_SICF_FGC | I9100_SICF_CLOCK_EN);
    if (st != I9100_B2_OK) {
        return st;
    }
    st = i9100_bcm4330_b2_bp_read32(ctx, wrap_base + I9100_AI_IOCTRL, &val);
    if (st != I9100_B2_OK) {
        return st;
    }
    b2_delay_us(ctx, 10U);

    st = i9100_bcm4330_b2_bp_write32(ctx, wrap_base + I9100_AI_RESETCTRL, I9100_AIRC_RESET);
    if (st != I9100_B2_OK) {
        return st;
    }
    for (i = 0U; i < B2_AI_RESET_POLLS; ++i) {
        b2_delay_us(ctx, 1U);
        st = i9100_bcm4330_b2_bp_read32(ctx, wrap_base + I9100_AI_RESETCTRL, &val);
        if (st != I9100_B2_OK) {
            return st;
        }
        if ((val & I9100_AIRC_RESET) != 0U) {
            in_reset = true;
            break;
        }
    }
    if (!in_reset) {
        return I9100_B2_ERR_CORE_RESET;
    }

    st = i9100_bcm4330_b2_bp_write32(ctx, wrap_base + I9100_AI_IOCTRL, bits);
    if (st != I9100_B2_OK) {
        return st;
    }
    st = i9100_bcm4330_b2_bp_read32(ctx, wrap_base + I9100_AI_IOCTRL, &val);
    if (st != I9100_B2_OK) {
        return st;
    }
    b2_delay_us(ctx, 10U);

    return I9100_B2_OK;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_ai_core_reset(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t wrap_base,
    uint32_t bits,
    uint32_t resetbits)
{
    i9100_bcm4330_b2_status_t st;
    uint32_t val = 0U;
    uint32_t i;
    bool cleared = false;

    if (ctx == NULL || (wrap_base & 0xFFFU) != 0U) {
        return I9100_B2_ERR_INVAL;
    }

    st = i9100_bcm4330_b2_ai_core_disable(ctx, wrap_base, bits | resetbits);
    if (st != I9100_B2_OK) {
        return st;
    }

    for (i = 0U; i < B2_AI_RESET_POLLS; ++i) {
        st = i9100_bcm4330_b2_bp_write32(ctx, wrap_base + I9100_AI_RESETCTRL, 0U);
        if (st != I9100_B2_OK) {
            return st;
        }
        b2_delay_us(ctx, 1U);
        st = i9100_bcm4330_b2_bp_read32(ctx, wrap_base + I9100_AI_RESETCTRL, &val);
        if (st != I9100_B2_OK) {
            return st;
        }
        if ((val & I9100_AIRC_RESET) == 0U) {
            cleared = true;
            break;
        }
    }
    if (!cleared) {
        return I9100_B2_ERR_CORE_RESET;
    }

    st = i9100_bcm4330_b2_bp_write32(ctx,
                                     wrap_base + I9100_AI_IOCTRL,
                                     bits | I9100_SICF_FGC | I9100_SICF_CLOCK_EN);
    if (st != I9100_B2_OK) {
        return st;
    }
    st = i9100_bcm4330_b2_bp_read32(ctx, wrap_base + I9100_AI_IOCTRL, &val);
    if (st != I9100_B2_OK) {
        return st;
    }
    b2_delay_us(ctx, 10U);

    st = i9100_bcm4330_b2_bp_write32(ctx,
                                     wrap_base + I9100_AI_IOCTRL,
                                     bits | I9100_SICF_CLOCK_EN);
    if (st != I9100_B2_OK) {
        return st;
    }
    st = i9100_bcm4330_b2_bp_read32(ctx, wrap_base + I9100_AI_IOCTRL, &val);
    if (st != I9100_B2_OK) {
        return st;
    }
    b2_delay_us(ctx, 10U);

    return I9100_B2_OK;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_prep_cores(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t max_clk_polls)
{
    i9100_bcm4330_b2_status_t st;

    if (ctx == NULL) {
        return I9100_B2_ERR_INVAL;
    }

    st = i9100_bcm4330_b2_request_alp(ctx, max_clk_polls);
    if (st != I9100_B2_OK) {
        return st;
    }

    st = i9100_bcm4330_b2_verify_chipid(ctx, NULL);
    if (st != I9100_B2_OK) {
        return st;
    }

    ctx->stage = I9100_B2_STAGE_CORE_PREP;

    /* Hold ARM Cortex-M3 core in reset while loading SOCRAM. */
    st = i9100_bcm4330_b2_ai_core_disable(ctx, I9100_BCM4330_ARMCM3_WRAP, 0U);
    if (st != I9100_B2_OK) {
        return st;
    }

    /* Reset and enable SOCRAM core (288 KiB). */
    st = i9100_bcm4330_b2_ai_core_reset(ctx, I9100_BCM4330_SOCRAM_WRAP, 0U, 0U);
    if (st != I9100_B2_OK) {
        return st;
    }

    return I9100_B2_OK;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_upload_ram(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint32_t ram_addr,
    const uint8_t *data,
    uint32_t len,
    uint32_t max_chunk,
    bool verify_readback,
    uint32_t *out_crc32)
{
    uint32_t chunk_limit;
    uint32_t offset = 0U;
    uint32_t expected_crc = 0xFFFFFFFFU;
    uint32_t readback_crc = 0xFFFFFFFFU;
    uint8_t verify_buf[I9100_BCM4330_B2_VERIFY_SLICE];

    if (ctx == NULL || data == NULL || len == 0U) {
        return I9100_B2_ERR_INVAL;
    }
    if (ram_addr > I9100_BCM4330_B2_RAM_SIZE ||
        len > (I9100_BCM4330_B2_RAM_SIZE - ram_addr)) {
        return I9100_B2_ERR_RAM_BOUNDS;
    }

    chunk_limit = (max_chunk == 0U || max_chunk > I9100_BCM4330_B2_FW_MAX_CHUNK)
                      ? I9100_BCM4330_B2_FW_MAX_CHUNK
                      : max_chunk;

    while (offset < len) {
        uint32_t cur_addr = ram_addr + offset;
        uint32_t win_off = cur_addr & I9100_B2_WIN_OFF_MASK;
        uint32_t win_rem = I9100_B2_WIN_SIZE - win_off;
        uint32_t rem = len - offset;
        uint32_t step = rem;
        uint32_t sdio_addr;
        i9100_bcm4330_b2_status_t st;

        if (step > chunk_limit) {
            step = chunk_limit;
        }
        if (step > win_rem) {
            step = win_rem;
        }

        st = i9100_bcm4330_b2_set_window(ctx, cur_addr);
        if (st != I9100_B2_OK) {
            return st;
        }

        sdio_addr = win_off;
        if ((cur_addr & 3U) == 0U && (step & 3U) == 0U) {
            sdio_addr |= I9100_B2_SB_ACCESS_2_4B;
        }

        if (ctx->io.cmd53_write(ctx->io.ctx,
                                I9100_B2_SDIO_FUNC_1,
                                sdio_addr,
                                data + offset,
                                step,
                                true) != 0) {
            return I9100_B2_ERR_IO;
        }

        expected_crc = i9100_bcm4330_b2_crc32_update(expected_crc, data + offset, step);

        if (verify_readback) {
            uint32_t voff = 0U;
            while (voff < step) {
                uint32_t vstep = step - voff;
                uint32_t v_cur = cur_addr + voff;
                uint32_t v_sdio = v_cur & I9100_B2_WIN_OFF_MASK;
                uint32_t k;

                if (vstep > I9100_BCM4330_B2_VERIFY_SLICE) {
                    vstep = I9100_BCM4330_B2_VERIFY_SLICE;
                }
                if ((v_cur & 3U) == 0U && (vstep & 3U) == 0U) {
                    v_sdio |= I9100_B2_SB_ACCESS_2_4B;
                }
                if (ctx->io.cmd53_read(ctx->io.ctx,
                                       I9100_B2_SDIO_FUNC_1,
                                       v_sdio,
                                       verify_buf,
                                       vstep,
                                       true) != 0) {
                    return I9100_B2_ERR_IO;
                }
                for (k = 0U; k < vstep; ++k) {
                    if (verify_buf[k] != data[offset + voff + k]) {
                        return I9100_B2_ERR_CRC_MISMATCH;
                    }
                }
                readback_crc = i9100_bcm4330_b2_crc32_update(readback_crc, verify_buf, vstep);
                voff += vstep;
            }
        }

        offset += step;
    }

    expected_crc ^= 0xFFFFFFFFU;
    if (verify_readback) {
        readback_crc ^= 0xFFFFFFFFU;
        if (readback_crc != expected_crc) {
            return I9100_B2_ERR_CRC_MISMATCH;
        }
    }

    if (out_crc32 != NULL) {
        *out_crc32 = expected_crc;
    }
    return I9100_B2_OK;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_format_nvram(
    const uint8_t *raw_txt,
    uint32_t raw_len,
    uint8_t *out_buf,
    uint32_t out_cap,
    uint32_t *out_total_len,
    uint32_t *out_trailer_token)
{
    uint32_t pos = 0U;
    uint32_t out_pos = 0U;
    uint32_t entries = 0U;
    uint32_t words;
    uint32_t token;

    if (raw_txt == NULL || raw_len == 0U || out_buf == NULL ||
        out_cap < 8U || out_total_len == NULL) {
        return I9100_B2_ERR_INVAL;
    }

    while (pos < raw_len) {
        uint32_t line_start;
        uint32_t line_end;
        uint32_t k;
        bool has_eq = false;

        /* Skip leading whitespace and blank lines. */
        while (pos < raw_len && (b2_is_ws(raw_txt[pos]) || b2_is_eol(raw_txt[pos]))) {
            pos++;
        }
        if (pos >= raw_len) {
            break;
        }

        /* Skip full-line '#' comments. */
        if (raw_txt[pos] == (uint8_t)'#') {
            while (pos < raw_len && !b2_is_eol(raw_txt[pos])) {
                pos++;
            }
            continue;
        }

        line_start = pos;
        while (pos < raw_len && !b2_is_eol(raw_txt[pos]) && raw_txt[pos] != (uint8_t)'#') {
            if (raw_txt[pos] == (uint8_t)'=') {
                has_eq = true;
            }
            pos++;
        }
        line_end = pos;

        /* If inline '#' comment started, skip rest of line. */
        if (pos < raw_len && raw_txt[pos] == (uint8_t)'#') {
            while (pos < raw_len && !b2_is_eol(raw_txt[pos])) {
                pos++;
            }
        }

        /* Trim trailing spaces/tabs. */
        while (line_end > line_start && b2_is_ws(raw_txt[line_end - 1U])) {
            line_end--;
        }
        if (line_end == line_start) {
            continue;
        }
        if (!has_eq) {
            return I9100_B2_ERR_NVRAM_FMT;
        }

        /* Reserve space for entry + NUL + final NUL + up to 3 pad + 4-byte trailer. */
        if ((line_end - line_start) > out_cap ||
            out_pos + (line_end - line_start) + 1U > out_cap) {
            return I9100_B2_ERR_NVRAM_FMT;
        }

        for (k = line_start; k < line_end; ++k) {
            out_buf[out_pos++] = raw_txt[k];
        }
        out_buf[out_pos++] = 0U;
        entries++;
    }

    if (entries == 0U) {
        return I9100_B2_ERR_NVRAM_FMT;
    }

    /* Append final NUL terminator and pad to 4-byte alignment. */
    if (out_pos + 1U > out_cap) {
        return I9100_B2_ERR_NVRAM_FMT;
    }
    out_buf[out_pos++] = 0U;
    while ((out_pos & 3U) != 0U) {
        if (out_pos + 1U > out_cap) {
            return I9100_B2_ERR_NVRAM_FMT;
        }
        out_buf[out_pos++] = 0U;
    }

    if (out_pos + 4U > out_cap || out_pos + 4U > I9100_BCM4330_B2_RAM_SIZE) {
        return I9100_B2_ERR_NVRAM_FMT;
    }

    /* Broadcom trailer: ((~words) << 16) | words, where words = padded_bytes >> 2. */
    words = out_pos >> 2U;
    if (words > 0xFFFFU) {
        return I9100_B2_ERR_NVRAM_FMT;
    }
    token = (((~words) & 0xFFFFU) << 16U) | (words & 0xFFFFU);
    b2_le32_store(out_buf + out_pos, token);
    out_pos += 4U;

    *out_total_len = out_pos;
    if (out_trailer_token != NULL) {
        *out_trailer_token = token;
    }
    return I9100_B2_OK;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_release_and_bringup_f2(
    i9100_bcm4330_b2_ctx_t *ctx,
    uint16_t f1_blk_size,
    uint16_t f2_blk_size,
    uint32_t max_clk_polls,
    uint32_t max_f2_polls,
    uint32_t max_shared_polls,
    uint32_t nvram_trailer_token,
    i9100_bcm4330_b2_shared_t *out_shared)
{
    i9100_bcm4330_b2_status_t st;
    uint16_t f1_bs;
    uint16_t f2_bs;
    uint32_t f2_polls;
    uint32_t sh_polls;
    uint32_t i;
    uint8_t ioex = 0U;
    uint8_t iorx = 0U;
    bool f2_ready = false;
    uint32_t sptr = 0U;
    bool shared_ready = false;
    i9100_bcm4330_b2_shared_t sh;

    if (ctx == NULL) {
        return I9100_B2_ERR_INVAL;
    }

    f1_bs = (f1_blk_size == 0U) ? I9100_B2_DEFAULT_F1_BLKSIZE : f1_blk_size;
    f2_bs = (f2_blk_size == 0U) ? I9100_B2_DEFAULT_F2_BLKSIZE : f2_blk_size;
    f2_polls = (max_f2_polls == 0U) ? B2_DEFAULT_POLLS : max_f2_polls;
    sh_polls = (max_shared_polls == 0U) ? B2_DEFAULT_POLLS : max_shared_polls;

    /* 1. Release ARM Cortex-M3 from reset (reset vector @ 0x00000000). */
    ctx->stage = I9100_B2_STAGE_CM3_RELEASE;
    st = i9100_bcm4330_b2_ai_core_reset(ctx, I9100_BCM4330_ARMCM3_WRAP, 0U, 0U);
    if (st != I9100_B2_OK) {
        return st;
    }

    /* 2. Request HT clock for full-speed backplane + F2 WLAN operation. */
    st = i9100_bcm4330_b2_request_ht(ctx, max_clk_polls);
    if (st != I9100_B2_OK) {
        return st;
    }

    /* 3. Program F1/F2 block sizes and enable Function 2 in CCCR_IOEx. */
    ctx->stage = I9100_B2_STAGE_F2_ENABLE;
    if (ctx->io.cmd52_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_0, I9100_B2_FBR1_BLKSIZE_LO, (uint8_t)(f1_bs & 0xFFU)) != 0 ||
        ctx->io.cmd52_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_0, I9100_B2_FBR1_BLKSIZE_HI, (uint8_t)((f1_bs >> 8U) & 0xFFU)) != 0 ||
        ctx->io.cmd52_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_0, I9100_B2_FBR2_BLKSIZE_LO, (uint8_t)(f2_bs & 0xFFU)) != 0 ||
        ctx->io.cmd52_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_0, I9100_B2_FBR2_BLKSIZE_HI, (uint8_t)((f2_bs >> 8U) & 0xFFU)) != 0) {
        return I9100_B2_ERR_IO;
    }

    if (ctx->io.cmd52_read(ctx->io.ctx, I9100_B2_SDIO_FUNC_0, I9100_B2_CCCR_IOEx, &ioex) != 0) {
        return I9100_B2_ERR_IO;
    }
    ioex = (uint8_t)(ioex | I9100_B2_CCCR_FUNC2_BIT);
    if (ctx->io.cmd52_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_0, I9100_B2_CCCR_IOEx, ioex) != 0) {
        return I9100_B2_ERR_IO;
    }

    for (i = 0U; i < f2_polls; ++i) {
        if (ctx->io.cmd52_read(ctx->io.ctx, I9100_B2_SDIO_FUNC_0, I9100_B2_CCCR_IORx, &iorx) != 0) {
            return I9100_B2_ERR_IO;
        }
        if ((iorx & I9100_B2_CCCR_FUNC2_BIT) != 0U) {
            f2_ready = true;
            break;
        }
        b2_delay_us(ctx, 1000U);
    }
    if (!f2_ready) {
        return I9100_B2_ERR_F2_TIMEOUT;
    }

    /* 4. Poll shared_info pointer at RAM_SIZE - 4 (0x00047FFC) to confirm FW boot. */
    ctx->stage = I9100_B2_STAGE_SHARED_VERIFY;
    for (i = 0U; i < sh_polls; ++i) {
        st = i9100_bcm4330_b2_bp_read32(ctx, I9100_BCM4330_B2_SHARED_PTR_ADDR, &sptr);
        if (st != I9100_B2_OK) {
            return st;
        }
        if (sptr != 0U &&
            sptr != 0xFFFFFFFFU &&
            sptr != nvram_trailer_token &&
            (((sptr >> 16U) ^ (sptr & 0xFFFFU)) != 0xFFFFU) &&
            (sptr & 3U) == 0U &&
            sptr <= (I9100_BCM4330_B2_RAM_SIZE - I9100_SDPCM_SHARED_MIN_SIZE)) {
            shared_ready = true;
            break;
        }
        b2_delay_us(ctx, 1000U);
    }
    if (!shared_ready) {
        return I9100_B2_ERR_FW_BOOT_TIMEOUT;
    }

    sh.shared_ptr = sptr;
    sh.flags = 0U;
    sh.trap_addr = 0U;
    sh.assert_exp_addr = 0U;
    sh.assert_file_addr = 0U;
    sh.assert_line = 0U;
    sh.console_addr = 0U;
    sh.msgtrace_addr = 0U;

    if (i9100_bcm4330_b2_bp_read32(ctx, sptr + 0U, &sh.flags) != I9100_B2_OK ||
        i9100_bcm4330_b2_bp_read32(ctx, sptr + 4U, &sh.trap_addr) != I9100_B2_OK ||
        i9100_bcm4330_b2_bp_read32(ctx, sptr + 8U, &sh.assert_exp_addr) != I9100_B2_OK ||
        i9100_bcm4330_b2_bp_read32(ctx, sptr + 12U, &sh.assert_file_addr) != I9100_B2_OK ||
        i9100_bcm4330_b2_bp_read32(ctx, sptr + 16U, &sh.assert_line) != I9100_B2_OK ||
        i9100_bcm4330_b2_bp_read32(ctx, sptr + 20U, &sh.console_addr) != I9100_B2_OK ||
        i9100_bcm4330_b2_bp_read32(ctx, sptr + 24U, &sh.msgtrace_addr) != I9100_B2_OK) {
        return I9100_B2_ERR_IO;
    }

    if (out_shared != NULL) {
        *out_shared = sh;
    }

    if ((sh.flags & I9100_SDPCM_SHARED_VER_MASK) == 0U) {
        return I9100_B2_ERR_FW_BOOT_TIMEOUT;
    }
    if ((sh.flags & (I9100_SDPCM_SHARED_TRAP | I9100_SDPCM_SHARED_ASSERT)) != 0U) {
        return I9100_B2_ERR_FW_TRAP;
    }

    ctx->stage = I9100_B2_STAGE_READY;
    return I9100_B2_OK;
}

void i9100_bcm4330_b2_rollback(i9100_bcm4330_b2_ctx_t *ctx)
{
    uint8_t ioex = 0U;

    if (ctx == NULL) {
        return;
    }

    /* Best-effort: disable F2 in CCCR_IOEx and hold ARM CM3 back in reset. */
    if (ctx->io.cmd52_read(ctx->io.ctx, I9100_B2_SDIO_FUNC_0, I9100_B2_CCCR_IOEx, &ioex) == 0) {
        ioex = (uint8_t)(ioex & (uint8_t)(~I9100_B2_CCCR_FUNC2_BIT));
        (void)ctx->io.cmd52_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_0, I9100_B2_CCCR_IOEx, ioex);
    }
    (void)i9100_bcm4330_b2_ai_core_disable(ctx, I9100_BCM4330_ARMCM3_WRAP, 0U);
    (void)ctx->io.cmd52_write(ctx->io.ctx, I9100_B2_SDIO_FUNC_1, I9100_B2_CHIPCLKCSR, 0U);
    ctx->stage = I9100_B2_STAGE_ROLLED_BACK;
}

static void b2_init_report(i9100_bcm4330_b2_report_t *rep)
{
    rep->status = I9100_B2_OK;
    rep->failed_stage = I9100_B2_STAGE_IDLE;
    rep->chipid_raw = 0U;
    rep->fw_crc32 = 0U;
    rep->fw_bytes_uploaded = 0U;
    rep->nvram_bytes_uploaded = 0U;
    rep->nvram_load_addr = 0U;
    rep->nvram_trailer_token = 0U;
    rep->shared.shared_ptr = 0U;
    rep->shared.flags = 0U;
    rep->shared.trap_addr = 0U;
    rep->shared.assert_exp_addr = 0U;
    rep->shared.assert_file_addr = 0U;
    rep->shared.assert_line = 0U;
    rep->shared.console_addr = 0U;
    rep->shared.msgtrace_addr = 0U;
    rep->rolled_back = false;
}

i9100_bcm4330_b2_status_t i9100_bcm4330_b2_bringup(
    i9100_bcm4330_b2_ctx_t *ctx,
    const i9100_bcm4330_b2_bringup_cfg_t *cfg,
    i9100_bcm4330_b2_report_t *out_report)
{
    i9100_bcm4330_b2_report_t rep;
    i9100_bcm4330_b2_status_t st;
    const uint8_t *nvram_blob = NULL;
    uint32_t nvram_len = 0U;
    uint32_t nvram_token = 0U;
    uint32_t nvram_addr = 0U;

    b2_init_report(&rep);

    if (ctx == NULL || cfg == NULL || cfg->fw_data == NULL || cfg->fw_len == 0U) {
        rep.status = I9100_B2_ERR_INVAL;
        if (out_report != NULL) {
            *out_report = rep;
        }
        return I9100_B2_ERR_INVAL;
    }

    /* Prepare NVRAM blob (prebuilt or formatted from raw text) before touching HW. */
    if (cfg->nvram_prebuilt != NULL) {
        if (cfg->nvram_prebuilt_len < 8U || (cfg->nvram_prebuilt_len & 3U) != 0U ||
            cfg->nvram_prebuilt_len > I9100_BCM4330_B2_RAM_SIZE) {
            rep.status = I9100_B2_ERR_NVRAM_FMT;
            rep.failed_stage = I9100_B2_STAGE_NVRAM_UPLOAD;
            if (out_report != NULL) {
                *out_report = rep;
            }
            return I9100_B2_ERR_NVRAM_FMT;
        }
        nvram_blob = cfg->nvram_prebuilt;
        nvram_len = cfg->nvram_prebuilt_len;
        nvram_token = b2_le32_load(nvram_blob + (nvram_len - 4U));
    } else if (cfg->nvram_txt != NULL) {
        st = i9100_bcm4330_b2_format_nvram(cfg->nvram_txt,
                                           cfg->nvram_txt_len,
                                           cfg->nvram_scratch,
                                           cfg->nvram_scratch_cap,
                                           &nvram_len,
                                           &nvram_token);
        if (st != I9100_B2_OK) {
            rep.status = st;
            rep.failed_stage = I9100_B2_STAGE_NVRAM_UPLOAD;
            if (out_report != NULL) {
                *out_report = rep;
            }
            return st;
        }
        nvram_blob = cfg->nvram_scratch;
    } else {
        rep.status = I9100_B2_ERR_INVAL;
        rep.failed_stage = I9100_B2_STAGE_NVRAM_UPLOAD;
        if (out_report != NULL) {
            *out_report = rep;
        }
        return I9100_B2_ERR_INVAL;
    }

    /* Check firmware + NVRAM fit cleanly in 288 KiB SOCRAM without overlap. */
    if (cfg->fw_len > I9100_BCM4330_B2_RAM_SIZE ||
        nvram_len > (I9100_BCM4330_B2_RAM_SIZE - cfg->fw_len)) {
        rep.status = I9100_B2_ERR_NVRAM_OVERLAP;
        rep.failed_stage = I9100_B2_STAGE_NVRAM_UPLOAD;
        if (out_report != NULL) {
            *out_report = rep;
        }
        return I9100_B2_ERR_NVRAM_OVERLAP;
    }
    nvram_addr = I9100_BCM4330_B2_RAM_SIZE - nvram_len;

    /* Stage 1-3: ALP clock, ChipID (0x4330 rev=3), CM3 disable, SOCRAM reset. */
    st = i9100_bcm4330_b2_prep_cores(ctx, cfg->max_clk_polls);
    rep.chipid_raw = ctx->chipid_raw;
    if (st != I9100_B2_OK) {
        goto fail;
    }

    /* Stage 4: Upload firmware binary to RAM_BASE (0x00000000). */
    ctx->stage = I9100_B2_STAGE_FW_UPLOAD;
    st = i9100_bcm4330_b2_upload_ram(ctx,
                                     I9100_BCM4330_B2_RAM_BASE,
                                     cfg->fw_data,
                                     cfg->fw_len,
                                     cfg->max_chunk_size,
                                     cfg->verify_fw_readback,
                                     &rep.fw_crc32);
    if (st != I9100_B2_OK) {
        goto fail;
    }
    rep.fw_bytes_uploaded = cfg->fw_len;

    /* Stage 5: Upload formatted NVRAM + trailer to RAM_SIZE - nvram_len. */
    ctx->stage = I9100_B2_STAGE_NVRAM_UPLOAD;
    st = i9100_bcm4330_b2_upload_ram(ctx,
                                     nvram_addr,
                                     nvram_blob,
                                     nvram_len,
                                     cfg->max_chunk_size,
                                     cfg->verify_nvram_readback,
                                     NULL);
    if (st != I9100_B2_OK) {
        goto fail;
    }
    rep.nvram_bytes_uploaded = nvram_len;
    rep.nvram_load_addr = nvram_addr;
    rep.nvram_trailer_token = nvram_token;

    /* Stage 6-9: Release CM3, request HT, enable/poll F2, verify shared_info. */
    st = i9100_bcm4330_b2_release_and_bringup_f2(ctx,
                                                 cfg->f1_blk_size,
                                                 cfg->f2_blk_size,
                                                 cfg->max_clk_polls,
                                                 cfg->max_f2_polls,
                                                 cfg->max_shared_polls,
                                                 nvram_token,
                                                 &rep.shared);
    if (st != I9100_B2_OK) {
        goto fail;
    }

    rep.status = I9100_B2_OK;
    rep.failed_stage = I9100_B2_STAGE_READY;
    if (out_report != NULL) {
        *out_report = rep;
    }
    return I9100_B2_OK;

fail:
    rep.status = st;
    rep.failed_stage = ctx->stage;
    if (cfg->rollback_on_error) {
        i9100_bcm4330_b2_rollback(ctx);
        rep.rolled_back = true;
    }
    if (out_report != NULL) {
        *out_report = rep;
    }
    return st;
}
