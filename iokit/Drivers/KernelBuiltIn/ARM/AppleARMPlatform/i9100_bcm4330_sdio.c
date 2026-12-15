#include "i9100_bcm4330_sdio.h"

/* Standard IEEE 802.3 reflected CRC32 LUT (polynomial 0xEDB88320). */
static const uint32_t k_crc32_table[256] = {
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

static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8U));
}

i9100_bcm4330_status_t i9100_bcm4330_init(i9100_bcm4330_sdio_t *dev,
                                          const i9100_bcm4330_ops_t *ops)
{
    if (dev == NULL || ops == NULL) {
        return I9100_BCM4330_ERR_INVAL;
    }
    if (ops->cmd52_read == NULL || ops->cmd52_write == NULL ||
        ops->cmd53_read == NULL || ops->cmd53_write == NULL) {
        return I9100_BCM4330_ERR_INVAL;
    }
    dev->ops = *ops;
    dev->clk_state = I9100_BCM4330_CLK_OFF;
    dev->cached_window = 0U;
    dev->window_valid = false;
    dev->f1_blk_size = 64U;
    dev->f2_blk_size = 512U;
    return I9100_BCM4330_OK;
}

i9100_bcm4330_status_t i9100_bcm4330_parse_cis(const uint8_t *cis_buf,
                                               size_t cis_len,
                                               bool require_bcm4330,
                                               i9100_bcm4330_cis_info_t *out_info)
{
    size_t pos = 0U;

    if (cis_buf == NULL || out_info == NULL || cis_len == 0U) {
        return I9100_BCM4330_ERR_INVAL;
    }

    out_info->has_manfid = false;
    out_info->manf_id = 0U;
    out_info->prod_id = 0U;
    out_info->has_funce_f0 = false;
    out_info->f0_max_blk_size = 0U;
    out_info->f0_max_speed = 0U;
    out_info->has_funce_fn = false;
    out_info->fn_max_blk_size = 0U;

    while (pos < cis_len) {
        uint8_t code = cis_buf[pos++];
        uint8_t link;
        const uint8_t *body;

        if (code == I9100_CISTPL_END) {
            break;
        }
        if (code == I9100_CISTPL_NULL) {
            continue;
        }
        if (pos >= cis_len) {
            return I9100_BCM4330_ERR_CIS_MALFORMED;
        }
        link = cis_buf[pos++];
        if ((size_t)link > (cis_len - pos)) {
            return I9100_BCM4330_ERR_CIS_MALFORMED;
        }
        body = cis_buf + pos;

        if (code == I9100_CISTPL_MANFID) {
            if (link < 4U) {
                return I9100_BCM4330_ERR_CIS_MALFORMED;
            }
            out_info->manf_id = rd_le16(body);
            out_info->prod_id = rd_le16(body + 2U);
            out_info->has_manfid = true;
        } else if (code == I9100_CISTPL_FUNCE) {
            if (link < 1U) {
                return I9100_BCM4330_ERR_CIS_MALFORMED;
            }
            if (body[0] == 0x00U) {
                if (link < 4U) {
                    return I9100_BCM4330_ERR_CIS_MALFORMED;
                }
                out_info->f0_max_blk_size = rd_le16(body + 1U);
                out_info->f0_max_speed = body[3];
                out_info->has_funce_f0 = true;
            } else if (body[0] == 0x01U) {
                if (link < 14U) {
                    return I9100_BCM4330_ERR_CIS_MALFORMED;
                }
                out_info->fn_max_blk_size = rd_le16(body + 12U);
                out_info->has_funce_fn = true;
            }
        }

        pos += (size_t)link;
    }

    if (require_bcm4330) {
        if (!out_info->has_manfid ||
            out_info->manf_id != I9100_BCM4330_MANFID ||
            out_info->prod_id != I9100_BCM4330_PRODID) {
            return I9100_BCM4330_ERR_CIS_MISMATCH;
        }
    }

    return I9100_BCM4330_OK;
}

i9100_bcm4330_status_t i9100_bcm4330_calc_window(uint32_t backplane_addr,
                                                 size_t req_len,
                                                 bool access_32bit,
                                                 i9100_bcm4330_window_t *out_win)
{
    uint32_t win_base;
    uint32_t offset;
    size_t max_in_win;

    if (out_win == NULL || req_len == 0U) {
        return I9100_BCM4330_ERR_INVAL;
    }

    win_base = backplane_addr & I9100_SBSDIO_SB_WINDOW_MASK;
    offset = backplane_addr & I9100_SBSDIO_SB_OFT_ADDR_MASK;
    max_in_win = (size_t)(I9100_SBSDIO_SB_WINDOW_SIZE - offset);

    out_win->window_base = win_base;
    out_win->reg_low = (uint8_t)((win_base >> 8U) & 0x80U);
    out_win->reg_mid = (uint8_t)((win_base >> 16U) & 0xFFU);
    out_win->reg_high = (uint8_t)((win_base >> 24U) & 0xFFU);
    out_win->sdio_offset = offset | (access_32bit ? I9100_SBSDIO_SB_ACCESS_2_4B_FLAG : 0U);
    out_win->chunk_len = (req_len < max_in_win) ? req_len : max_in_win;
    return I9100_BCM4330_OK;
}

i9100_bcm4330_status_t i9100_bcm4330_set_window(i9100_bcm4330_sdio_t *dev,
                                                uint32_t backplane_addr)
{
    i9100_bcm4330_window_t win;
    i9100_bcm4330_status_t st;

    if (dev == NULL) {
        return I9100_BCM4330_ERR_INVAL;
    }
    st = i9100_bcm4330_calc_window(backplane_addr, 1U, false, &win);
    if (st != I9100_BCM4330_OK) {
        return st;
    }
    if (dev->window_valid && dev->cached_window == win.window_base) {
        return I9100_BCM4330_OK;
    }

    if (dev->ops.cmd52_write(dev->ops.ctx, I9100_SDIO_FUNC_1,
                             I9100_SBSDIO_FUNC1_SBADDRLOW, win.reg_low) != 0) {
        dev->window_valid = false;
        return I9100_BCM4330_ERR_IO;
    }
    if (dev->ops.cmd52_write(dev->ops.ctx, I9100_SDIO_FUNC_1,
                             I9100_SBSDIO_FUNC1_SBADDRMID, win.reg_mid) != 0) {
        dev->window_valid = false;
        return I9100_BCM4330_ERR_IO;
    }
    if (dev->ops.cmd52_write(dev->ops.ctx, I9100_SDIO_FUNC_1,
                             I9100_SBSDIO_FUNC1_SBADDRHIGH, win.reg_high) != 0) {
        dev->window_valid = false;
        return I9100_BCM4330_ERR_IO;
    }

    dev->cached_window = win.window_base;
    dev->window_valid = true;
    return I9100_BCM4330_OK;
}

i9100_bcm4330_status_t i9100_bcm4330_request_alp(i9100_bcm4330_sdio_t *dev,
                                                 uint32_t max_polls)
{
    uint32_t i;
    uint8_t csr = 0U;
    uint8_t req = (uint8_t)(I9100_SBSDIO_FORCE_HW_CLKREQ_OFF | I9100_SBSDIO_ALP_AVAIL_REQ);

    if (dev == NULL || max_polls == 0U) {
        return I9100_BCM4330_ERR_INVAL;
    }

    dev->clk_state = I9100_BCM4330_CLK_REQ_ALP;
    if (dev->ops.cmd52_write(dev->ops.ctx, I9100_SDIO_FUNC_1,
                             I9100_SBSDIO_FUNC1_CHIPCLKCSR, req) != 0) {
        dev->clk_state = I9100_BCM4330_CLK_ERROR;
        return I9100_BCM4330_ERR_IO;
    }

    for (i = 0U; i < max_polls; i++) {
        if (dev->ops.cmd52_read(dev->ops.ctx, I9100_SDIO_FUNC_1,
                                I9100_SBSDIO_FUNC1_CHIPCLKCSR, &csr) != 0) {
            dev->clk_state = I9100_BCM4330_CLK_ERROR;
            return I9100_BCM4330_ERR_IO;
        }
        if ((csr & I9100_SBSDIO_ALP_AVAIL) != 0U) {
            dev->clk_state = I9100_BCM4330_CLK_ALP_READY;
            return I9100_BCM4330_OK;
        }
    }

    dev->clk_state = I9100_BCM4330_CLK_ERROR;
    return I9100_BCM4330_ERR_TIMEOUT;
}

i9100_bcm4330_status_t i9100_bcm4330_request_ht(i9100_bcm4330_sdio_t *dev,
                                                uint32_t max_polls)
{
    uint32_t i;
    uint8_t csr = 0U;
    uint8_t req = (uint8_t)(I9100_SBSDIO_HT_AVAIL_REQ);

    if (dev == NULL || max_polls == 0U) {
        return I9100_BCM4330_ERR_INVAL;
    }
    if (dev->clk_state != I9100_BCM4330_CLK_ALP_READY &&
        dev->clk_state != I9100_BCM4330_CLK_HT_READY) {
        return I9100_BCM4330_ERR_STATE;
    }

    dev->clk_state = I9100_BCM4330_CLK_REQ_HT;
    if (dev->ops.cmd52_write(dev->ops.ctx, I9100_SDIO_FUNC_1,
                             I9100_SBSDIO_FUNC1_CHIPCLKCSR, req) != 0) {
        dev->clk_state = I9100_BCM4330_CLK_ERROR;
        return I9100_BCM4330_ERR_IO;
    }

    for (i = 0U; i < max_polls; i++) {
        if (dev->ops.cmd52_read(dev->ops.ctx, I9100_SDIO_FUNC_1,
                                I9100_SBSDIO_FUNC1_CHIPCLKCSR, &csr) != 0) {
            dev->clk_state = I9100_BCM4330_CLK_ERROR;
            return I9100_BCM4330_ERR_IO;
        }
        if ((csr & I9100_SBSDIO_HT_AVAIL) != 0U) {
            dev->clk_state = I9100_BCM4330_CLK_HT_READY;
            return I9100_BCM4330_OK;
        }
    }

    dev->clk_state = I9100_BCM4330_CLK_ERROR;
    return I9100_BCM4330_ERR_TIMEOUT;
}

i9100_bcm4330_status_t i9100_bcm4330_release_clock(i9100_bcm4330_sdio_t *dev)
{
    if (dev == NULL) {
        return I9100_BCM4330_ERR_INVAL;
    }
    if (dev->ops.cmd52_write(dev->ops.ctx, I9100_SDIO_FUNC_1,
                             I9100_SBSDIO_FUNC1_CHIPCLKCSR, 0x00U) != 0) {
        dev->clk_state = I9100_BCM4330_CLK_ERROR;
        return I9100_BCM4330_ERR_IO;
    }
    dev->clk_state = I9100_BCM4330_CLK_OFF;
    return I9100_BCM4330_OK;
}

uint32_t i9100_bcm4330_crc32_update(uint32_t crc_state, const uint8_t *data, size_t len)
{
    size_t i;
    uint32_t crc = crc_state;

    if (data == NULL) {
        return crc;
    }
    for (i = 0U; i < len; i++) {
        uint8_t idx = (uint8_t)((crc ^ (uint32_t)data[i]) & 0xFFU);
        crc = (crc >> 8U) ^ k_crc32_table[idx];
    }
    return crc;
}

uint32_t i9100_bcm4330_crc32(const uint8_t *data, size_t len)
{
    return i9100_bcm4330_crc32_update(0xFFFFFFFFU, data, len) ^ 0xFFFFFFFFU;
}

i9100_bcm4330_status_t i9100_bcm4330_download_ram(i9100_bcm4330_sdio_t *dev,
                                                  uint32_t ram_addr,
                                                  const uint8_t *fw_data,
                                                  size_t fw_len,
                                                  size_t max_chunk,
                                                  bool verify_crc,
                                                  uint32_t *out_crc32)
{
    size_t offset = 0U;
    size_t chunk_cap;
    uint32_t src_crc_state = 0xFFFFFFFFU;
    uint32_t rb_crc_state = 0xFFFFFFFFU;
    uint8_t verify_buf[I9100_BCM4330_VERIFY_BUF_SIZE];

    if (dev == NULL || fw_data == NULL || fw_len == 0U) {
        return I9100_BCM4330_ERR_INVAL;
    }
    if (dev->clk_state != I9100_BCM4330_CLK_ALP_READY &&
        dev->clk_state != I9100_BCM4330_CLK_HT_READY) {
        return I9100_BCM4330_ERR_STATE;
    }

    chunk_cap = (max_chunk == 0U) ? I9100_BCM4330_DEFAULT_CHUNK_SIZE : max_chunk;
    if (verify_crc && chunk_cap > sizeof(verify_buf)) {
        chunk_cap = sizeof(verify_buf);
    }

    while (offset < fw_len) {
        i9100_bcm4330_window_t win;
        i9100_bcm4330_status_t st;
        uint32_t cur_addr = ram_addr + (uint32_t)offset;
        size_t rem = fw_len - offset;
        size_t want = (rem < chunk_cap) ? rem : chunk_cap;

        st = i9100_bcm4330_calc_window(cur_addr, want, false, &win);
        if (st != I9100_BCM4330_OK) {
            return st;
        }
        st = i9100_bcm4330_set_window(dev, cur_addr);
        if (st != I9100_BCM4330_OK) {
            return st;
        }

        if (dev->ops.cmd53_write(dev->ops.ctx, I9100_SDIO_FUNC_1,
                                 win.sdio_offset, fw_data + offset,
                                 win.chunk_len, true) != 0) {
            return I9100_BCM4330_ERR_IO;
        }

        src_crc_state = i9100_bcm4330_crc32_update(src_crc_state,
                                                   fw_data + offset,
                                                   win.chunk_len);

        if (verify_crc) {
            if (dev->ops.cmd53_read(dev->ops.ctx, I9100_SDIO_FUNC_1,
                                    win.sdio_offset, verify_buf,
                                    win.chunk_len, true) != 0) {
                return I9100_BCM4330_ERR_IO;
            }
            rb_crc_state = i9100_bcm4330_crc32_update(rb_crc_state,
                                                      verify_buf,
                                                      win.chunk_len);
        }

        offset += win.chunk_len;
    }

    if (out_crc32 != NULL) {
        *out_crc32 = src_crc_state ^ 0xFFFFFFFFU;
    }
    if (verify_crc && (src_crc_state != rb_crc_state)) {
        return I9100_BCM4330_ERR_CRC_MISMATCH;
    }
    return I9100_BCM4330_OK;
}
