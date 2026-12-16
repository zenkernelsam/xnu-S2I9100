/* SPDX-License-Identifier: BSD-2-Clause
 * Wave 127D: On-demand real-silicon hardware bring-up probes for GT-I9100:
 *   1. Wi-Fi Broadcom BCM4330 on SDHCI3 (0x12540000) + GPL1(2) WLAN_EN + GPK3[0,1,3..6]
 *      - Strictly isolated from external SD (SDHCI2 @ 0x12530000 / GPK2 / LDO17 untouched!).
 *      - Uses proven i9100_sdio.c to execute CMD0/CMD5/CMD3/CMD7/CCCR/CIS (0x02D0:0x4330),
 *        enables Function 1, and reads BCM4330 ChipID register @ backplane 0x18000000.
 *   2. GPS SiRFstarIV GSD4t on UART1 (0x13810000) + GPE0(3) PWR_EN + GPE0(4) nRST + GPA0[4..7]
 *      - Clones live UART2 (0x13820000) baud divider for exact 115200 8N1 clock match.
 *      - Polls UART1 RX FIFO up to 1.5s and feeds received NMEA bytes into i9100_gps_nmea.
 * Zero boot-time side effects (only runs when explicitly requested via USBCTL thread_call).
 * Zero VFP/NEON; cleanly powers down radio/GPS after probe to preserve standby power. */
#if defined(BOARD_CONFIG_EXYNOS4210_I9100)
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include "i9100_sdio.h"
#include "i9100_bcm4330_b2_fw.h"
#include "../../../../../pexpert/arm/i9100_gps.h"

extern "C" {
#include <kern/clock.h>
#include <kern/thread_call.h>
#include <string.h>

/* [0]=magic "WFP1", [1]=ver, [2]=status(0=idle,1=ok,2=fail,3=running),
 * [3]=sdio_rc, [4]=(vid<<16)|pid, [5]=chipid_raw, [6]=functions, [7]=rca,
 * [8]=cccr_rev, [9]=last_status, [10]=last_response, [11]=sdhci_ver_cap,
 * [12]=present_state, [13]=fn1_rc, [14]=f1_chipid_rc, [15]=clk_gate_fsys */
volatile uint32_t i9100_wifi_probe_diag[16] = { 0x31504657U, 1U };

/* [0]=magic "GPP1", [1]=ver, [2]=status(0=idle,1=ok,2=fail,3=running),
 * [3]=rx_bytes, [4]=first4_bytes, [5]=next4_bytes, [6]=sentences_ok,
 * [7]=checksum_err, [8]=uart1_fstat, [9]=uart1_ubrdiv, [10]=gpe0_dat,
 * [11]=gpa0_con, [12]=peril_gate, [13]=uart1_err, [14]=nmea_fix_valid, [15]=sats */
volatile uint32_t i9100_gps_probe_diag[16] = { 0x31505047U, 1U };

/* Wave 127F: BCM4330 B2 SOCRAM self-test diag + Bluetooth UART0 HCI probe diag */
/* [0]=magic "B2R1", [1]=ver, [2]=prep_rc, [3]=upload_rc, [4]=ram_crc32, [5]=expected_crc32,
 * [6]=chipid_b2, [7]=stage, [8]=last_sdio_rc, [9]=last_sdio_stat,
 * [10]=src_fsys, [11]=div_fsys2_orig, [12]=div_fsys2_new, [13]=set_bus_rc, [14]=ctrl2_after, [15]=(clock<<16)|host */
volatile uint32_t i9100_wifi_b2_diag[16] = { 0x31523242U, 2U };

/* [0]=magic "BTP1", [1]=ver, [2]=status(0=idle,1=ok,2=fail,3=running),
 * [3]=reset_rx_len, [4]=reset_w0, [5]=reset_w1, [6]=ver_rx_len,
 * [7]=ver_w0, [8]=ver_w1, [9]=ver_w2, [10]=ver_w3,
 * [11]=uart0_div, [12]=uart0_err, [13]=bt_mfg_lmp, [14]=bt_hci_rev, [15]=peril_gate */
volatile uint32_t i9100_bt_probe_diag[16] = { 0x31505442U, 1U };

/* Wave 127G: Live I2C Sensor Silicon Probe (K3DH 0x19, K3G 0x69 on GPD1[2:3]; AK8975 0x0C on GPD0[2:3]) */
/* [0]=magic "SNP1", [1]=ver, [2]=status(0=idle,1=ok,2=fail,3=running),
 * [3]=(k3dh_id<<16)|(k3g_id<<8)|ak8975_id, [4]=ok_mask(b0=k3dh,b1=k3g,b2=ak8975,b3=xyz),
 * [5]=accel_x, [6]=accel_y, [7]=accel_z, [8]=ak_info_asa */
volatile uint32_t i9100_sensor_probe_diag[12] = { 0x31504E53U, 1U };
}

static int sdio_b2_r52(void *c, uint8_t fn, uint32_t a, uint8_t *v)
{ int r = i9100_sdio_cmd52((struct i9100_sdio *)c, 0, fn, a, v); if (r) { i9100_wifi_b2_diag[8] = (uint32_t)r; i9100_wifi_b2_diag[9] = ((struct i9100_sdio *)c)->last_status; } return r; }
static int sdio_b2_w52(void *c, uint8_t fn, uint32_t a, uint8_t v)
{ int r = i9100_sdio_cmd52((struct i9100_sdio *)c, 1, fn, a, &v); if (r) { i9100_wifi_b2_diag[8] = (uint32_t)r; i9100_wifi_b2_diag[9] = ((struct i9100_sdio *)c)->last_status; } return r; }
static int sdio_b2_r53(void *c, uint8_t fn, uint32_t a, uint8_t *b, uint32_t n, bool inc)
{ int r = i9100_sdio_cmd53((struct i9100_sdio *)c, 0, fn, a, inc ? 1 : 0, b, n); if (r) { i9100_wifi_b2_diag[8] = (uint32_t)r; i9100_wifi_b2_diag[9] = ((struct i9100_sdio *)c)->last_status; } return r; }
static int sdio_b2_w53(void *c, uint8_t fn, uint32_t a, const uint8_t *b, uint32_t n, bool inc)
{ int r = i9100_sdio_cmd53((struct i9100_sdio *)c, 1, fn, a, inc ? 1 : 0, (uint8_t *)(uintptr_t)b, n); if (r) { i9100_wifi_b2_diag[8] = (uint32_t)r; i9100_wifi_b2_diag[9] = ((struct i9100_sdio *)c)->last_status; } return r; }
static void sdio_b2_delay(void *c, uint32_t us)
{ struct i9100_sdio *s = (struct i9100_sdio *)c; if (s && s->io.delay_us) (void)s->io.delay_us(s->io.cookie, us); }

static inline uint32_t mmio_r32(volatile uint8_t *base, uint32_t off)
{
    __asm__ volatile("dsb sy" ::: "memory");
    uint32_t v = *(volatile uint32_t *)(base + off);
    __asm__ volatile("dsb sy" ::: "memory");
    return v;
}
static inline void mmio_w32(volatile uint8_t *base, uint32_t off, uint32_t v)
{
    *(volatile uint32_t *)(base + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}
static inline uint16_t mmio_r16(volatile uint8_t *base, uint32_t off)
{
    __asm__ volatile("dsb sy" ::: "memory");
    uint16_t v = *(volatile uint16_t *)(base + off);
    __asm__ volatile("dsb sy" ::: "memory");
    return v;
}
static inline void mmio_w16(volatile uint8_t *base, uint32_t off, uint16_t v)
{
    *(volatile uint16_t *)(base + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}
static inline uint8_t mmio_r8(volatile uint8_t *base, uint32_t off)
{
    __asm__ volatile("dsb sy" ::: "memory");
    uint8_t v = *(volatile uint8_t *)(base + off);
    __asm__ volatile("dsb sy" ::: "memory");
    return v;
}
static inline void mmio_w8(volatile uint8_t *base, uint32_t off, uint8_t v)
{
    *(volatile uint8_t *)(base + off) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

struct sdhci3_ctx {
    volatile uint8_t *regs;
    uint32_t locked;
};

static uint8_t  sd3_r8(void *c, unsigned o)  { return mmio_r8(((struct sdhci3_ctx *)c)->regs, o); }
static uint16_t sd3_r16(void *c, unsigned o) { return mmio_r16(((struct sdhci3_ctx *)c)->regs, o); }
static uint32_t sd3_r32(void *c, unsigned o) { return mmio_r32(((struct sdhci3_ctx *)c)->regs, o); }
static void sd3_w8(void *c, unsigned o, uint8_t v)   { mmio_w8(((struct sdhci3_ctx *)c)->regs, o, v); }
static void sd3_w16(void *c, unsigned o, uint16_t v) { mmio_w16(((struct sdhci3_ctx *)c)->regs, o, v); }
static void sd3_w32(void *c, unsigned o, uint32_t v) { mmio_w32(((struct sdhci3_ctx *)c)->regs, o, v); }
static int  sd3_lock(void *c)   { ((struct sdhci3_ctx *)c)->locked = 1U; return 0; }
static void sd3_unlock(void *c) { ((struct sdhci3_ctx *)c)->locked = 0U; }
static uint64_t sd3_now_ns(void *)
{
    clock_sec_t s = 0; clock_usec_t u = 0;
    clock_get_system_microtime(&s, &u);
    return (uint64_t)s * 1000000000ULL + (uint64_t)u * 1000ULL;
}
static int sd3_delay_us(void *, unsigned us)
{
    if (us >= 2000U) IOSleep(us / 1000U);
    else IODelay(us);
    return 0;
}

static void run_wifi_live_probe(void)
{
    IOMemoryDescriptor *d_gpio2 = IOMemoryDescriptor::withPhysicalAddress(0x11000000U, 0x1000U, kIODirectionInOut);
    IOMemoryDescriptor *d_cmu   = IOMemoryDescriptor::withPhysicalAddress(0x10030000U, 0x10000U, kIODirectionInOut);
    IOMemoryDescriptor *d_sd3   = IOMemoryDescriptor::withPhysicalAddress(0x12540000U, 0x1000U, kIODirectionInOut);
    IOMemoryMap *m_gpio2 = d_gpio2 ? d_gpio2->map(kIOMapInhibitCache) : 0;
    IOMemoryMap *m_cmu   = d_cmu   ? d_cmu->map(kIOMapInhibitCache)   : 0;
    IOMemoryMap *m_sd3   = d_sd3   ? d_sd3->map(kIOMapInhibitCache)   : 0;

    if (!m_gpio2 || !m_cmu || !m_sd3) {
        i9100_wifi_probe_diag[3] = 0xFFFF0001U;
        i9100_wifi_probe_diag[2] = 2U;
        goto cleanup;
    }

    {
        volatile uint8_t *gpio2 = (volatile uint8_t *)m_gpio2->getVirtualAddress();
        volatile uint8_t *cmu   = (volatile uint8_t *)m_cmu->getVirtualAddress();
        volatile uint8_t *sd3   = (volatile uint8_t *)m_sd3->getVirtualAddress();

        /* 1. Enable CMU HSMMC3 clock gate (bit 8 of CLK_GATE_IP_FSYS @ 0xC940)
         *    and clone MMC2's proven 50 MHz mux/divider to MMC3 without touching MMC2! */
        uint32_t gate = mmio_r32(cmu, 0xC940U);
        mmio_w32(cmu, 0xC940U, gate | (1U << 8));
        /* CLK_SRC_FSYS @ 0xC240: MMC2_SEL=[11:8], MMC3_SEL=[15:12] */
        uint32_t src_fsys = mmio_r32(cmu, 0xC240U);
        uint32_t mmc2_sel = (src_fsys >> 8) & 0xFU;
        if (!mmc2_sel) mmc2_sel = 6U; /* SCLK_MPLL fallback */
        mmio_w32(cmu, 0xC240U, (src_fsys & ~(0xFU << 12)) | (mmc2_sel << 12));
        /* CLK_SRC_MASK_FSYS @ 0xC340: unmask bit 12 (MMC3_MASK) */
        uint32_t mask_fsys = mmio_r32(cmu, 0xC340U);
        mmio_w32(cmu, 0xC340U, mask_fsys | (1U << 12));
        /* Wave 128I: Exynos4210 SDHCI3 uses S3C_SDHCI_CLK_DIV_EXTERNAL (CMU divider only).
         * Cloning MMC2's 50 MHz divider overclocked BCM4330 beyond 25 MHz Default Speed on
         * CMD53 writes (DATA_CRC_ERROR 0x208002). Set MMC3 to /64 (PRE_RATIO=15, RATIO=3 ->
         * 12.5 MHz from 800 MHz MPLL) without touching MMC2[15:0], and wait for DIV_STAT. */
        uint32_t div_fsys2 = mmio_r32(cmu, 0xC548U);
        i9100_wifi_b2_diag[10] = mmio_r32(cmu, 0xC240U);
        i9100_wifi_b2_diag[11] = div_fsys2;
        mmio_w32(cmu, 0xC548U, (div_fsys2 & 0xFFFFU) | (0x0F03U << 16));
        for (unsigned dp = 0U; dp < 1000U; dp++) {
            if ((mmio_r32(cmu, 0xC648U) & 0xFFFF0000U) == 0U) break;
            IODelay(1);
        }
        i9100_wifi_b2_diag[12] = mmio_r32(cmu, 0xC548U);
        i9100_wifi_probe_diag[15] = mmio_r32(cmu, 0xC940U);

        /* 2. Configure GPK3 (0x0A0) pins 0,1,3,4,5,6 -> AF 2 (SDIO3), no pull.
         *    Strictly preserves GPK2 (external SD) and GPK3.2! */
        uint32_t gpk3_con = mmio_r32(gpio2, 0x0A0U);
        gpk3_con = (gpk3_con & ~0x0FFFF0FFU) | 0x02222022U;
        mmio_w32(gpio2, 0x0A0U, gpk3_con);
        uint32_t gpk3_pud = mmio_r32(gpio2, 0x0A8U);
        mmio_w32(gpio2, 0x0A8U, gpk3_pud & ~0x00003FCFU);
        uint32_t gpk3_drv = mmio_r32(gpio2, 0x0ACU);
        mmio_w32(gpio2, 0x0ACU, (gpk3_drv & ~0x00003FCFU) | 0x00002A8AU);

        /* 3. Power-cycle BCM4330 via GPIO_WLAN_EN = GPL1(2) (0x0E0 bit 2) */
        uint32_t gpl1_con = mmio_r32(gpio2, 0x0E0U);
        mmio_w32(gpio2, 0x0E0U, (gpl1_con & ~(0xFU << 8)) | (1U << 8));
        uint32_t gpl1_pud = mmio_r32(gpio2, 0x0E8U);
        mmio_w32(gpio2, 0x0E8U, gpl1_pud & ~(3U << 4));
        uint32_t gpl1_dat = mmio_r32(gpio2, 0x0E4U);
        mmio_w32(gpio2, 0x0E4U, gpl1_dat & ~(1U << 2));
        IOSleep(10);
        gpl1_dat = mmio_r32(gpio2, 0x0E4U);
        mmio_w32(gpio2, 0x0E4U, gpl1_dat | (1U << 2));
        IOSleep(150);

        /* Snapshot SDHCI3 version/caps/present before SDIO init */
        uint16_t ver = mmio_r16(sd3, 0xFEU);
        uint32_t cap = mmio_r32(sd3, 0x40U);
        i9100_wifi_probe_diag[11] = ((uint32_t)ver << 16) | ((cap >> 16) & 0xFFFFU);
        i9100_wifi_probe_diag[12] = mmio_r32(sd3, 0x24U);

        /* 4. Run proven i9100_sdio.c enumeration (CMD0->CMD5->CMD3->CMD7->CCCR->CIS) */
        struct sdhci3_ctx sctx = { sd3, 0U };
        struct i9100_sdio_io sio = {
            &sctx, sd3_r8, sd3_r16, sd3_r32, sd3_w8, sd3_w16, sd3_w32,
            sd3_lock, sd3_unlock, sd3_now_ns, sd3_delay_us
        };
        struct i9100_sdio sdio;
        bzero(&sdio, sizeof(sdio));
        int rc = i9100_sdio_init(&sdio, &sio, 12500000U);
        if (rc == 0) {
            rc = i9100_sdio_enable(&sdio, 1, 1);
        }
        i9100_wifi_probe_diag[3]  = (uint32_t)rc;
        i9100_wifi_probe_diag[4]  = ((uint32_t)sdio.vendor << 16) | (uint32_t)sdio.device;
        i9100_wifi_probe_diag[6]  = sdio.functions;
        i9100_wifi_probe_diag[7]  = sdio.rca;
        i9100_wifi_probe_diag[8]  = sdio.revision;
        i9100_wifi_probe_diag[9]  = sdio.last_status;
        i9100_wifi_probe_diag[10] = sdio.last_response;

        /* 5. If Broadcom BCM4330 CIS matched, enable F1 and read ChipID @ 0x18000000! */
        if (rc == 0 && sdio.vendor == 0x02D0U) {
            /* Wave 128I: Switch BCM4330 + SDHCI3 to 4-bit bus @ 12.5 MHz (div=0, CLOCK=0x0005) */
            int bus_rc = i9100_sdio_set_bus(&sdio, 1, 12500000U);
            i9100_wifi_b2_diag[13] = (uint32_t)bus_rc;
            int f1rc = i9100_sdio_function(&sdio, 1U, 1);
            i9100_wifi_probe_diag[13] = (uint32_t)f1rc;
            if (f1rc == 0) {
                /* Set SBSDIO Backplane Window to 0x18000000 (regs 0x1000A..0x1000C) */
                uint8_t w0 = 0x00U, w1 = 0x00U, w2 = 0x18U;
                int brc = i9100_sdio_cmd52(&sdio, 1, 1U, 0x1000AU, &w0);
                if (!brc) brc = i9100_sdio_cmd52(&sdio, 1, 1U, 0x1000BU, &w1);
                if (!brc) brc = i9100_sdio_cmd52(&sdio, 1, 1U, 0x1000CU, &w2);
                uint8_t cid[4] = {0, 0, 0, 0};
                if (!brc) {
                    for (unsigned i = 0U; i < 4U && !brc; i++) {
                        brc = i9100_sdio_cmd52(&sdio, 0, 1U, i, &cid[i]);
                    }
                }
                i9100_wifi_probe_diag[14] = (uint32_t)brc;
                if (!brc) {
                    i9100_wifi_probe_diag[5] = (uint32_t)cid[0] | ((uint32_t)cid[1] << 8) |
                                               ((uint32_t)cid[2] << 16) | ((uint32_t)cid[3] << 24);
                }
                /* Wave 127F: Run real-silicon BCM4330 B2 ALP clock + AI DMP reset + 1 KiB SOCRAM CMD53 CRC32 self-test */
                {
                    i9100_bcm4330_b2_transport_t b2_io = {
                        sdio_b2_r52, sdio_b2_w52, sdio_b2_r53, sdio_b2_w53, sdio_b2_delay, &sdio
                    };
                    i9100_bcm4330_b2_ctx_t b2;
                    bzero(&b2, sizeof(b2));
                    i9100_bcm4330_b2_status_t st = i9100_bcm4330_b2_init(&b2, &b2_io);
                    uint32_t b2_cid = 0U;
                    if (st == I9100_B2_OK) st = i9100_bcm4330_b2_verify_chipid(&b2, &b2_cid);
                    i9100_wifi_b2_diag[6] = b2_cid;
                    if (st == I9100_B2_OK) st = i9100_bcm4330_b2_prep_cores(&b2, 500U);
                    i9100_wifi_b2_diag[2] = (uint32_t)st;
                    i9100_wifi_b2_diag[7] = (uint32_t)b2.stage;
                    if (st == I9100_B2_OK) {
                        uint8_t pat[1024];
                        for (uint32_t k = 0U; k < sizeof(pat); k++) {
                            pat[k] = (uint8_t)((k * 37U + 0xA5U) ^ (k >> 3));
                        }
                        uint32_t exp_crc = i9100_bcm4330_b2_crc32(pat, sizeof(pat));
                        uint32_t got_crc = 0U;
                        i9100_wifi_b2_diag[5] = exp_crc;
                        st = i9100_bcm4330_b2_upload_ram(&b2, 0x00000000U, pat, sizeof(pat), 512U, true, &got_crc);
                        i9100_wifi_b2_diag[3] = (uint32_t)st;
                        i9100_wifi_b2_diag[4] = got_crc;
                        i9100_wifi_b2_diag[7] = (uint32_t)b2.stage;
                    }
                }
            }
            i9100_wifi_b2_diag[14] = mmio_r32(sd3, 0x80U);
            i9100_wifi_b2_diag[15] = ((uint32_t)mmio_r16(sd3, 0x2CU) << 16) | (uint32_t)mmio_r8(sd3, 0x28U);
            (void)i9100_sdio_enable(&sdio, 0, 1);
        }

        /* 6. Power BCM4330 cleanly back down to preserve standby power */
        gpl1_dat = mmio_r32(gpio2, 0x0E4U);
        mmio_w32(gpio2, 0x0E4U, gpl1_dat & ~(1U << 2));
        i9100_wifi_probe_diag[2] = (rc == 0) ? 1U : 2U;
        __sync_synchronize();
    }

cleanup:
    if (m_sd3)   m_sd3->release();
    if (m_cmu)   m_cmu->release();
    if (m_gpio2) m_gpio2->release();
    if (d_sd3)   d_sd3->release();
    if (d_cmu)   d_cmu->release();
    if (d_gpio2) d_gpio2->release();
}

static void run_gps_live_probe(void)
{
    IOMemoryDescriptor *d_gpio1 = IOMemoryDescriptor::withPhysicalAddress(0x11400000U, 0x1000U, kIODirectionInOut);
    IOMemoryDescriptor *d_cmu   = IOMemoryDescriptor::withPhysicalAddress(0x10030000U, 0x10000U, kIODirectionInOut);
    IOMemoryDescriptor *d_uart1 = IOMemoryDescriptor::withPhysicalAddress(0x13810000U, 0x1000U, kIODirectionInOut);
    IOMemoryDescriptor *d_uart2 = IOMemoryDescriptor::withPhysicalAddress(0x13820000U, 0x1000U, kIODirectionInOut);
    IOMemoryMap *m_gpio1 = d_gpio1 ? d_gpio1->map(kIOMapInhibitCache) : 0;
    IOMemoryMap *m_cmu   = d_cmu   ? d_cmu->map(kIOMapInhibitCache)   : 0;
    IOMemoryMap *m_uart1 = d_uart1 ? d_uart1->map(kIOMapInhibitCache) : 0;
    IOMemoryMap *m_uart2 = d_uart2 ? d_uart2->map(kIOMapInhibitCache) : 0;

    if (!m_gpio1 || !m_cmu || !m_uart1 || !m_uart2) {
        i9100_gps_probe_diag[2] = 2U;
        goto cleanup;
    }

    {
        volatile uint8_t *gpio1 = (volatile uint8_t *)m_gpio1->getVirtualAddress();
        volatile uint8_t *cmu   = (volatile uint8_t *)m_cmu->getVirtualAddress();
        volatile uint8_t *uart1 = (volatile uint8_t *)m_uart1->getVirtualAddress();
        volatile uint8_t *uart2 = (volatile uint8_t *)m_uart2->getVirtualAddress();

        /* 1. Enable UART1 clock gate (bit 1 of CLK_GATE_IP_PERIL @ 0xC950) and unmask SCLK_UART1 */
        uint32_t peril = mmio_r32(cmu, 0xC950U);
        mmio_w32(cmu, 0xC950U, peril | (1U << 1));
        uint32_t src_p = mmio_r32(cmu, 0xC250U);
        uint32_t u2_sel = (src_p >> 8) & 0xFU;
        mmio_w32(cmu, 0xC250U, (src_p & ~(0xFU << 4)) | (u2_sel << 4));
        uint32_t msk_p = mmio_r32(cmu, 0xC350U);
        mmio_w32(cmu, 0xC350U, msk_p | (1U << 4));
        uint32_t div_p = mmio_r32(cmu, 0xC550U);
        uint32_t u2_div = (div_p >> 8) & 0xFU;
        mmio_w32(cmu, 0xC550U, (div_p & ~(0xFU << 4)) | (u2_div << 4));
        i9100_gps_probe_diag[12] = mmio_r32(cmu, 0xC950U);

        /* 2. Configure GPA0[4..7] -> AF 2 (UART1 RXD/TXD/CTS/RTS) + board-gps-gsd4t.c pulls */
        uint32_t gpa0 = mmio_r32(gpio1, 0x000U);
        gpa0 = (gpa0 & 0x0000FFFFU) | 0x22220000U;
        mmio_w32(gpio1, 0x000U, gpa0);
        uint32_t gpa0_pud = mmio_r32(gpio1, 0x008U);
        gpa0_pud = (gpa0_pud & 0xFFFF00FFU) | (3U << 8); /* GPA0(4) RXD=PULL_UP, [5..7]=NONE */
        mmio_w32(gpio1, 0x008U, gpa0_pud);
        i9100_gps_probe_diag[11] = mmio_r32(gpio1, 0x000U);

        /* 3. Capture live UART2 115200 baud divider for exact integer baud scaling */
        uint32_t ubr = mmio_r32(uart2, 0x28U);
        uint32_t ufr = mmio_r32(uart2, 0x2CU);
        i9100_gps_probe_diag[9] = (ubr & 0xFFFFU) | ((ufr & 0xFFFFU) << 16);
        uint64_t div16_115200 = ((uint64_t)(ubr + 1U) * 16ULL) + (uint64_t)(ufr & 0xFU);

        /* 4. Configure GPE0(3)=ON_OFF, GPE0(4)=nRST as outputs (nRST PULL_UP, ON_OFF PULL_NONE) */
        uint32_t gpe0_con = mmio_r32(gpio1, 0x140U);
        gpe0_con = (gpe0_con & ~((0xFU << 12) | (0xFU << 16))) | (1U << 12) | (1U << 16);
        mmio_w32(gpio1, 0x140U, gpe0_con);
        uint32_t gpe0_pud = mmio_r32(gpio1, 0x148U);
        gpe0_pud = (gpe0_pud & ~((3U << 6) | (3U << 8))) | (3U << 8);
        mmio_w32(gpio1, 0x148U, gpe0_pud);

        /* Snapshot UMSTAT before reset/wake */
        mmio_w32(uart1, 0x04U, 0x00U);
        mmio_w32(uart1, 0x38U, 0x0FU);
        mmio_w32(uart1, 0x00U, 0x03U);
        mmio_w32(uart1, 0x0CU, 0x01U); /* Manual nRTS active LOW (unblocks GSD4t TX) */
        uint32_t umstat_before = mmio_r32(uart1, 0x1CU) & 0xFFFFU;

        /* CSR/SiRFstarIV GSD4t reset sequence (gsd4t.c): nRST=0 120ms -> nRST=1 250ms -> ON_OFF 150ms pulse */
        uint32_t gpe0_dat = mmio_r32(gpio1, 0x144U);
        mmio_w32(gpio1, 0x144U, gpe0_dat & ~((1U << 3) | (1U << 4)));
        IOSleep(120);
        gpe0_dat = mmio_r32(gpio1, 0x144U);
        mmio_w32(gpio1, 0x144U, gpe0_dat | (1U << 4));
        IOSleep(250);
        gpe0_dat = mmio_r32(gpio1, 0x144U);
        mmio_w32(gpio1, 0x144U, gpe0_dat | (1U << 3));
        IOSleep(150);
        i9100_gps_probe_diag[10] = mmio_r32(gpio1, 0x144U);
        gpe0_dat = mmio_r32(gpio1, 0x144U);
        mmio_w32(gpio1, 0x144U, gpe0_dat & ~(1U << 3)); /* Complete ON_OFF wake pulse */
        uint32_t umstat_after = mmio_r32(uart1, 0x1CU) & 0xFFFFU;
        i9100_gps_probe_diag[14] = (umstat_before << 16) | umstat_after;

        /* 5. Multi-baud scan (115200, 9600, 38400, 57600, 4800) + hold-mode fallback */
        struct i9100_gps_fix fix;
        bzero(&fix, sizeof(fix));
        char line_buf[128];
        unsigned line_len = 0U;
        uint32_t rx_total = 0U, first4 = 0U, next4 = 0U, err_acc = 0U, win_baud = 0U;
        static const uint32_t bauds[7] = { 115200U, 9600U, 38400U, 57600U, 4800U, 115200U, 9600U };
        static const uint8_t osp_swver[10] = { 0xA0U, 0xA2U, 0x00U, 0x02U, 0x84U, 0x00U, 0x00U, 0x84U, 0xB0U, 0xB3U };
        static const char nmea_poll[] = "$PSRF103,00,01,00,01*25\r\n";

        for (unsigned bi = 0U; bi < 7U && rx_total == 0U; bi++) {
            uint32_t baud = bauds[bi];
            uint32_t b_ubr = ubr, b_ufr = ufr;
            if (baud != 115200U && div16_115200 > 0ULL) {
                uint64_t div16_b = (div16_115200 * 115200ULL + (uint64_t)(baud / 2U)) / (uint64_t)baud;
                b_ubr = (div16_b >= 16ULL) ? (uint32_t)((div16_b / 16ULL) - 1ULL) : 0U;
                b_ufr = (uint32_t)(div16_b & 0xFULL);
            }
            if (bi == 5U) {
                /* Hold-mode fallback: assert ON_OFF=1 continuously + AFC=0x10 */
                gpe0_dat = mmio_r32(gpio1, 0x144U);
                mmio_w32(gpio1, 0x144U, gpe0_dat | (1U << 3));
                IOSleep(150);
            } else if (bi > 0U && bi < 5U) {
                /* Re-pulse ON_OFF briefly on baud switch in case GSD4t returned to hibernate */
                gpe0_dat = mmio_r32(gpio1, 0x144U);
                mmio_w32(gpio1, 0x144U, gpe0_dat | (1U << 3));
                IOSleep(120);
                gpe0_dat = mmio_r32(gpio1, 0x144U);
                mmio_w32(gpio1, 0x144U, gpe0_dat & ~(1U << 3));
            }
            mmio_w32(uart1, 0x04U, 0x00U);
            mmio_w32(uart1, 0x00U, 0x03U);
            mmio_w32(uart1, 0x28U, b_ubr);
            mmio_w32(uart1, 0x2CU, b_ufr);
            mmio_w32(uart1, 0x08U, 0x07U);
            mmio_w32(uart1, 0x08U, 0x01U);
            mmio_w32(uart1, 0x0CU, (bi >= 5U) ? 0x10U : 0x01U);
            mmio_w32(uart1, 0x04U, 0x05U);
            (void)mmio_r32(uart1, 0x14U); /* clear UERSTAT */

            /* Poll: 250ms passive listen -> send OSP + NMEA poll -> 300ms listen (extend if RX starts) */
            for (unsigned iter = 0U; iter < 55U; iter++) {
                if (iter == 25U && rx_total == 0U) {
                    for (unsigned k = 0U; k < sizeof(osp_swver); k++) {
                        unsigned guard = 0U;
                        while ((mmio_r32(uart1, 0x18U) & (1U << 24)) != 0U && guard++ < 5000U) { IODelay(10); }
                        mmio_w8(uart1, 0x20U, osp_swver[k]);
                    }
                    for (unsigned k = 0U; nmea_poll[k]; k++) {
                        unsigned guard = 0U;
                        while ((mmio_r32(uart1, 0x18U) & (1U << 24)) != 0U && guard++ < 5000U) { IODelay(10); }
                        mmio_w8(uart1, 0x20U, (uint8_t)nmea_poll[k]);
                    }
                }
                uint32_t fstat = mmio_r32(uart1, 0x18U);
                i9100_gps_probe_diag[8] = fstat;
                uint32_t uerr = mmio_r32(uart1, 0x14U) & 0xFU;
                err_acc |= uerr;
                while ((fstat & 0xFFU) != 0U || (fstat & 0x100U) != 0U) {
                    uint8_t ch = mmio_r8(uart1, 0x24U);
                    if (rx_total < 4U) first4 |= ((uint32_t)ch << (rx_total * 8U));
                    else if (rx_total < 8U) next4 |= ((uint32_t)ch << ((rx_total - 4U) * 8U));
                    rx_total++;
                    if (ch == '$') {
                        line_len = 0U;
                        line_buf[line_len++] = '$';
                    } else if (line_len > 0U) {
                        if (ch == '\r' || ch == '\n') {
                            if (line_len >= 6U) (void)i9100_gps_nmea_feed(&fix, line_buf, line_len);
                            line_len = 0U;
                        } else if (line_len < sizeof(line_buf) - 1U) {
                            line_buf[line_len++] = (char)ch;
                        } else {
                            line_len = 0U;
                        }
                    }
                    fstat = mmio_r32(uart1, 0x18U);
                }
                if (rx_total >= 128U) break;
                IOSleep(10);
            }
            if (rx_total > 0U) {
                win_baud = baud | ((bi >= 5U) ? 0x80000000U : 0U);
            }
        }
        umstat_after = mmio_r32(uart1, 0x1CU) & 0xFFFFU;
        i9100_gps_probe_diag[14] = (umstat_before << 16) | umstat_after;

        i9100_gps_probe_diag[3]  = rx_total;
        i9100_gps_probe_diag[4]  = first4;
        i9100_gps_probe_diag[5]  = next4;
        i9100_gps_probe_diag[6]  = fix.sentences_ok;
        i9100_gps_probe_diag[7]  = fix.checksum_err;
        i9100_gps_probe_diag[13] = err_acc;
        i9100_gps_probe_diag[15] = win_baud;

        /* 6. Power GPS cleanly back down to preserve standby power */
        gpe0_dat = mmio_r32(gpio1, 0x144U);
        mmio_w32(gpio1, 0x144U, gpe0_dat & ~((1U << 3) | (1U << 4)));
        i9100_gps_probe_diag[2] = 1U;
        __sync_synchronize();
    }

cleanup:
    if (m_uart2) m_uart2->release();
    if (m_uart1) m_uart1->release();
    if (m_cmu)   m_cmu->release();
    if (m_gpio1) m_gpio1->release();
    if (d_uart2) d_uart2->release();
    if (d_uart1) d_uart1->release();
    if (d_cmu)   d_cmu->release();
    if (d_gpio1) d_gpio1->release();
}

static void run_bt_live_probe(void)
{
    IOMemoryDescriptor *d_gpio1 = IOMemoryDescriptor::withPhysicalAddress(0x11400000U, 0x1000U, kIODirectionInOut);
    IOMemoryDescriptor *d_gpio2 = IOMemoryDescriptor::withPhysicalAddress(0x11000000U, 0x1000U, kIODirectionInOut);
    IOMemoryDescriptor *d_cmu   = IOMemoryDescriptor::withPhysicalAddress(0x10030000U, 0x10000U, kIODirectionInOut);
    IOMemoryDescriptor *d_uart0 = IOMemoryDescriptor::withPhysicalAddress(0x13800000U, 0x1000U, kIODirectionInOut);
    IOMemoryDescriptor *d_uart2 = IOMemoryDescriptor::withPhysicalAddress(0x13820000U, 0x1000U, kIODirectionInOut);
    IOMemoryMap *m_gpio1 = d_gpio1 ? d_gpio1->map(kIOMapInhibitCache) : 0;
    IOMemoryMap *m_gpio2 = d_gpio2 ? d_gpio2->map(kIOMapInhibitCache) : 0;
    IOMemoryMap *m_cmu   = d_cmu   ? d_cmu->map(kIOMapInhibitCache)   : 0;
    IOMemoryMap *m_uart0 = d_uart0 ? d_uart0->map(kIOMapInhibitCache) : 0;
    IOMemoryMap *m_uart2 = d_uart2 ? d_uart2->map(kIOMapInhibitCache) : 0;

    if (!m_gpio1 || !m_gpio2 || !m_cmu || !m_uart0 || !m_uart2) {
        i9100_bt_probe_diag[2] = 2U;
        goto cleanup;
    }

    {
        volatile uint8_t *gpio1 = (volatile uint8_t *)m_gpio1->getVirtualAddress();
        volatile uint8_t *gpio2 = (volatile uint8_t *)m_gpio2->getVirtualAddress();
        volatile uint8_t *cmu   = (volatile uint8_t *)m_cmu->getVirtualAddress();
        volatile uint8_t *uart0 = (volatile uint8_t *)m_uart0->getVirtualAddress();
        volatile uint8_t *uart2 = (volatile uint8_t *)m_uart2->getVirtualAddress();

        /* 1. Enable UART0 clock gate (bit 0 of CLK_GATE_IP_PERIL @ 0xC950) & clone UART2 clock */
        uint32_t peril = mmio_r32(cmu, 0xC950U);
        mmio_w32(cmu, 0xC950U, peril | 1U);
        uint32_t src_p = mmio_r32(cmu, 0xC250U);
        uint32_t u2_sel = (src_p >> 8) & 0xFU;
        mmio_w32(cmu, 0xC250U, (src_p & ~0xFU) | u2_sel);
        uint32_t msk_p = mmio_r32(cmu, 0xC350U);
        mmio_w32(cmu, 0xC350U, msk_p | 1U);
        uint32_t div_p = mmio_r32(cmu, 0xC550U);
        uint32_t u2_div = (div_p >> 8) & 0xFU;
        mmio_w32(cmu, 0xC550U, (div_p & ~0xFU) | u2_div);
        i9100_bt_probe_diag[15] = mmio_r32(cmu, 0xC950U);

        /* 2. Configure GPA0[0..3] -> AF 2 (UART0 RXD/TXD/CTS/RTS), preserving GPA0[4..7] */
        uint32_t gpa0 = mmio_r32(gpio1, 0x000U);
        mmio_w32(gpio1, 0x000U, (gpa0 & 0xFFFF0000U) | 0x00002222U);

        /* 3. Configure UART0 115200 8N1 + RTS/CTS AFC (UMCON=0x10) */
        uint32_t ubr = mmio_r32(uart2, 0x28U);
        uint32_t ufr = mmio_r32(uart2, 0x2CU);
        i9100_bt_probe_diag[11] = (ubr & 0xFFFFU) | ((ufr & 0xFFFFU) << 16);
        mmio_w32(uart0, 0x04U, 0x00U);
        mmio_w32(uart0, 0x38U, 0x0FU);
        mmio_w32(uart0, 0x00U, 0x03U);
        mmio_w32(uart0, 0x28U, ubr);
        mmio_w32(uart0, 0x2CU, ufr);
        mmio_w32(uart0, 0x08U, 0x07U);
        mmio_w32(uart0, 0x08U, 0x01U);
        mmio_w32(uart0, 0x0CU, 0x10U); /* AFC enabled (RTS/CTS) */
        mmio_w32(uart0, 0x04U, 0x05U);

        /* 4. Power up BCM4330 BT: GPL0(4)=BT_EN, GPL1(0)=BT_nRST, GPX3(1)=BT_WAKE */
        uint32_t gpl0_con = mmio_r32(gpio2, 0x0C0U);
        mmio_w32(gpio2, 0x0C0U, (gpl0_con & ~(0xFU << 16)) | (1U << 16));
        uint32_t gpl1_con = mmio_r32(gpio2, 0x0E0U);
        mmio_w32(gpio2, 0x0E0U, (gpl1_con & ~0xFU) | 1U);
        uint32_t gpx3_con = mmio_r32(gpio2, 0xC60U);
        mmio_w32(gpio2, 0xC60U, (gpx3_con & ~(0xFU << 4)) | (1U << 4));

        /* Hold low -> release BT_EN -> 50ms -> release BT_nRST + BT_WAKE -> 150ms */
        mmio_w32(gpio2, 0x0C4U, mmio_r32(gpio2, 0x0C4U) & ~(1U << 4));
        mmio_w32(gpio2, 0x0E4U, mmio_r32(gpio2, 0x0E4U) & ~1U);
        mmio_w32(gpio2, 0xC64U, mmio_r32(gpio2, 0xC64U) & ~(1U << 1));
        IOSleep(20);
        mmio_w32(gpio2, 0x0C4U, mmio_r32(gpio2, 0x0C4U) | (1U << 4));
        IOSleep(50);
        mmio_w32(gpio2, 0x0E4U, mmio_r32(gpio2, 0x0E4U) | 1U);
        mmio_w32(gpio2, 0xC64U, mmio_r32(gpio2, 0xC64U) | (1U << 1));
        IOSleep(150);

        /* Drain any startup bytes */
        for (unsigned d = 0U; d < 64U && (mmio_r32(uart0, 0x18U) & 0x1FFU) != 0U; d++) {
            (void)mmio_r8(uart0, 0x24U);
        }
        uint32_t err_acc = 0U;

        /* 5. Send HCI_Reset: 0x01 0x03 0x0C 0x00 and read 7-byte Command Complete */
        static const uint8_t hci_reset[4] = { 0x01U, 0x03U, 0x0CU, 0x00U };
        for (unsigned i = 0U; i < 4U; i++) {
            unsigned spins = 0U;
            while ((mmio_r32(uart0, 0x18U) & (1U << 24)) != 0U && ++spins < 10000U) IODelay(10);
            mmio_w8(uart0, 0x20U, hci_reset[i]);
        }
        uint8_t rbuf[16]; bzero(rbuf, sizeof(rbuf));
        uint32_t rlen = 0U;
        for (unsigned iter = 0U; iter < 60U && rlen < 7U; iter++) {
            err_acc |= mmio_r32(uart0, 0x14U) & 0xFU;
            while ((mmio_r32(uart0, 0x18U) & 0x1FFU) != 0U && rlen < sizeof(rbuf)) {
                rbuf[rlen++] = mmio_r8(uart0, 0x24U);
            }
            if (rlen < 7U) IOSleep(10);
        }
        i9100_bt_probe_diag[3] = rlen;
        i9100_bt_probe_diag[4] = (uint32_t)rbuf[0] | ((uint32_t)rbuf[1] << 8) | ((uint32_t)rbuf[2] << 16) | ((uint32_t)rbuf[3] << 24);
        i9100_bt_probe_diag[5] = (uint32_t)rbuf[4] | ((uint32_t)rbuf[5] << 8) | ((uint32_t)rbuf[6] << 16) | ((uint32_t)rbuf[7] << 24);

        int reset_ok = (rlen >= 7U && rbuf[0] == 0x04U && rbuf[1] == 0x0EU &&
                        rbuf[4] == 0x03U && rbuf[5] == 0x0CU && rbuf[6] == 0x00U);

        /* 6. If HCI_Reset succeeded, send HCI_Read_Local_Version (01 01 10 00) -> 15 bytes */
        if (reset_ok) {
            static const uint8_t hci_ver[4] = { 0x01U, 0x01U, 0x10U, 0x00U };
            for (unsigned i = 0U; i < 4U; i++) {
                unsigned spins = 0U;
                while ((mmio_r32(uart0, 0x18U) & (1U << 24)) != 0U && ++spins < 10000U) IODelay(10);
                mmio_w8(uart0, 0x20U, hci_ver[i]);
            }
            uint8_t vbuf[20]; bzero(vbuf, sizeof(vbuf));
            uint32_t vlen = 0U;
            for (unsigned iter = 0U; iter < 60U && vlen < 15U; iter++) {
                err_acc |= mmio_r32(uart0, 0x14U) & 0xFU;
                while ((mmio_r32(uart0, 0x18U) & 0x1FFU) != 0U && vlen < sizeof(vbuf)) {
                    vbuf[vlen++] = mmio_r8(uart0, 0x24U);
                }
                if (vlen < 15U) IOSleep(10);
            }
            i9100_bt_probe_diag[6]  = vlen;
            i9100_bt_probe_diag[7]  = (uint32_t)vbuf[0]  | ((uint32_t)vbuf[1]  << 8) | ((uint32_t)vbuf[2]  << 16) | ((uint32_t)vbuf[3]  << 24);
            i9100_bt_probe_diag[8]  = (uint32_t)vbuf[4]  | ((uint32_t)vbuf[5]  << 8) | ((uint32_t)vbuf[6]  << 16) | ((uint32_t)vbuf[7]  << 24);
            i9100_bt_probe_diag[9]  = (uint32_t)vbuf[8]  | ((uint32_t)vbuf[9]  << 8) | ((uint32_t)vbuf[10] << 16) | ((uint32_t)vbuf[11] << 24);
            i9100_bt_probe_diag[10] = (uint32_t)vbuf[12] | ((uint32_t)vbuf[13] << 8) | ((uint32_t)vbuf[14] << 16);
            if (vlen >= 15U && vbuf[6] == 0x00U) {
                uint16_t mfg = (uint16_t)vbuf[11] | ((uint16_t)vbuf[12] << 8);
                uint16_t lmp_sub = (uint16_t)vbuf[13] | ((uint16_t)vbuf[14] << 8);
                uint16_t hci_rev = (uint16_t)vbuf[8] | ((uint16_t)vbuf[9] << 8);
                i9100_bt_probe_diag[13] = ((uint32_t)mfg << 16) | (uint32_t)lmp_sub;
                i9100_bt_probe_diag[14] = ((uint32_t)vbuf[7] << 24) | ((uint32_t)vbuf[10] << 16) | (uint32_t)hci_rev;
            }
        }
        i9100_bt_probe_diag[12] = err_acc;

        /* 7. Power BT cleanly back down to preserve standby power */
        mmio_w32(gpio2, 0xC64U, mmio_r32(gpio2, 0xC64U) & ~(1U << 1));
        mmio_w32(gpio2, 0x0E4U, mmio_r32(gpio2, 0x0E4U) & ~1U);
        mmio_w32(gpio2, 0x0C4U, mmio_r32(gpio2, 0x0C4U) & ~(1U << 4));
        i9100_bt_probe_diag[2] = reset_ok ? 1U : 2U;
        __sync_synchronize();
    }

cleanup:
    if (m_uart2) m_uart2->release();
    if (m_uart0) m_uart0->release();
    if (m_cmu)   m_cmu->release();
    if (m_gpio2) m_gpio2->release();
    if (m_gpio1) m_gpio1->release();
    if (d_uart2) d_uart2->release();
    if (d_uart0) d_uart0->release();
    if (d_cmu)   d_cmu->release();
    if (d_gpio2) d_gpio2->release();
    if (d_gpio1) d_gpio1->release();
}

struct bb_i2c {
    volatile uint8_t *gpio;
    uint32_t bank_off;
    uint32_t sda_pin;
    uint32_t scl_pin;
};
static inline void bb_low(struct bb_i2c *b, uint32_t pin)
{
    mmio_w32(b->gpio, b->bank_off + 4U, mmio_r32(b->gpio, b->bank_off + 4U) & ~(1U << pin));
    mmio_w32(b->gpio, b->bank_off, (mmio_r32(b->gpio, b->bank_off) & ~(0xFU << (pin * 4U))) | (1U << (pin * 4U)));
}
static inline void bb_rel(struct bb_i2c *b, uint32_t pin)
{
    mmio_w32(b->gpio, b->bank_off, mmio_r32(b->gpio, b->bank_off) & ~(0xFU << (pin * 4U)));
}
static int bb_scl_hi(struct bb_i2c *b)
{
    bb_rel(b, b->scl_pin);
    for (unsigned n = 0U; n < 200U; n++) {
        if (mmio_r32(b->gpio, b->bank_off + 4U) & (1U << b->scl_pin)) { IODelay(4); return 1; }
        IODelay(1);
    }
    return 0;
}
static int bb_start(struct bb_i2c *b)
{
    bb_rel(b, b->sda_pin); IODelay(4);
    if (!bb_scl_hi(b)) return 0;
    bb_low(b, b->sda_pin); IODelay(4); bb_low(b, b->scl_pin); IODelay(4);
    return 1;
}
static void bb_stop(struct bb_i2c *b)
{
    bb_low(b, b->scl_pin); bb_low(b, b->sda_pin); IODelay(4);
    (void)bb_scl_hi(b); bb_rel(b, b->sda_pin); IODelay(4);
}
static int bb_tx(struct bb_i2c *b, uint8_t byte)
{
    for (int i = 7; i >= 0; i--) {
        if (byte & (1U << i)) bb_rel(b, b->sda_pin); else bb_low(b, b->sda_pin);
        IODelay(4); if (!bb_scl_hi(b)) return 0; bb_low(b, b->scl_pin); IODelay(4);
    }
    bb_rel(b, b->sda_pin); IODelay(4);
    if (!bb_scl_hi(b)) return 0;
    int ack = !(mmio_r32(b->gpio, b->bank_off + 4U) & (1U << b->sda_pin));
    bb_low(b, b->scl_pin); IODelay(4);
    return ack;
}
static int bb_rx(struct bb_i2c *b, uint8_t *out, int last)
{
    uint8_t v = 0U; bb_rel(b, b->sda_pin);
    for (unsigned i = 0U; i < 8U; i++) {
        IODelay(4); if (!bb_scl_hi(b)) return 0;
        v = (uint8_t)((v << 1) | ((mmio_r32(b->gpio, b->bank_off + 4U) >> b->sda_pin) & 1U));
        bb_low(b, b->scl_pin); IODelay(4);
    }
    if (last) bb_rel(b, b->sda_pin); else bb_low(b, b->sda_pin);
    IODelay(4); if (!bb_scl_hi(b)) return 0; bb_low(b, b->scl_pin); bb_rel(b, b->sda_pin);
    *out = v; return 1;
}
static int bb_read_regs(struct bb_i2c *b, uint8_t addr, uint8_t reg, uint8_t *buf, unsigned len)
{
    uint32_t s_con = mmio_r32(b->gpio, b->bank_off);
    uint32_t s_dat = mmio_r32(b->gpio, b->bank_off + 4U);
    uint32_t s_pud = mmio_r32(b->gpio, b->bank_off + 8U);
    uint32_t pmask = (3U << (b->sda_pin * 2U)) | (3U << (b->scl_pin * 2U));
    bb_rel(b, b->sda_pin); bb_rel(b, b->scl_pin);
    mmio_w32(b->gpio, b->bank_off + 8U, (s_pud & ~pmask) | pmask);
    int ok = bb_start(b) && bb_tx(b, (uint8_t)(addr << 1)) && bb_tx(b, reg) &&
             bb_start(b) && bb_tx(b, (uint8_t)((addr << 1) | 1U));
    for (unsigned i = 0U; ok && i < len; i++) ok = bb_rx(b, buf + i, (i + 1U == len));
    bb_stop(b);
    uint32_t dmask = (1U << b->sda_pin) | (1U << b->scl_pin);
    uint32_t cmask = (0xFU << (b->sda_pin * 4U)) | (0xFU << (b->scl_pin * 4U));
    mmio_w32(b->gpio, b->bank_off + 4U, (mmio_r32(b->gpio, b->bank_off + 4U) & ~dmask) | (s_dat & dmask));
    mmio_w32(b->gpio, b->bank_off + 8U, (mmio_r32(b->gpio, b->bank_off + 8U) & ~pmask) | (s_pud & pmask));
    mmio_w32(b->gpio, b->bank_off, (mmio_r32(b->gpio, b->bank_off) & ~cmask) | (s_con & cmask));
    return ok;
}
static int bb_write_reg(struct bb_i2c *b, uint8_t addr, uint8_t reg, uint8_t val)
{
    uint32_t s_con = mmio_r32(b->gpio, b->bank_off);
    uint32_t s_dat = mmio_r32(b->gpio, b->bank_off + 4U);
    uint32_t s_pud = mmio_r32(b->gpio, b->bank_off + 8U);
    uint32_t pmask = (3U << (b->sda_pin * 2U)) | (3U << (b->scl_pin * 2U));
    bb_rel(b, b->sda_pin); bb_rel(b, b->scl_pin);
    mmio_w32(b->gpio, b->bank_off + 8U, (s_pud & ~pmask) | pmask);
    int ok = bb_start(b) && bb_tx(b, (uint8_t)(addr << 1)) && bb_tx(b, reg) && bb_tx(b, val);
    bb_stop(b);
    uint32_t dmask = (1U << b->sda_pin) | (1U << b->scl_pin);
    uint32_t cmask = (0xFU << (b->sda_pin * 4U)) | (0xFU << (b->scl_pin * 4U));
    mmio_w32(b->gpio, b->bank_off + 4U, (mmio_r32(b->gpio, b->bank_off + 4U) & ~dmask) | (s_dat & dmask));
    mmio_w32(b->gpio, b->bank_off + 8U, (mmio_r32(b->gpio, b->bank_off + 8U) & ~pmask) | (s_pud & pmask));
    mmio_w32(b->gpio, b->bank_off, (mmio_r32(b->gpio, b->bank_off) & ~cmask) | (s_con & cmask));
    return ok;
}

static void run_sensor_live_probe(void)
{
    IOMemoryDescriptor *d_gpio1 = IOMemoryDescriptor::withPhysicalAddress(0x11400000U, 0x1000U, kIODirectionInOut);
    IOMemoryMap *m_gpio1 = d_gpio1 ? d_gpio1->map(kIOMapInhibitCache) : 0;
    if (!m_gpio1) { i9100_sensor_probe_diag[2] = 2U; goto cleanup; }
    {
        volatile uint8_t *gpio1 = (volatile uint8_t *)m_gpio1->getVirtualAddress();
        /* I2C1 = GPD1 (0x0C0) pin2=SDA, pin3=SCL; I2C7 = GPD0 (0x0A0) pin2=SDA, pin3=SCL */
        struct bb_i2c i2c1 = { gpio1, 0x0C0U, 2U, 3U };
        struct bb_i2c i2c7 = { gpio1, 0x0A0U, 2U, 3U };
        uint8_t k3dh_id = 0U, k3g_id = 0U, ak_id = 0U;
        uint32_t mask = 0U;

        if (bb_read_regs(&i2c1, 0x19U, 0x0FU, &k3dh_id, 1U) && k3dh_id == 0x33U) {
            mask |= 1U;
            /* Sample live 3-axis gravity vector (enable 10Hz normal mode, wait 25ms, read 6B, restore power-down) */
            uint8_t saved_ctrl1 = 0U, xyz[6] = {0};
            (void)bb_read_regs(&i2c1, 0x19U, 0x20U, &saved_ctrl1, 1U);
            if (bb_write_reg(&i2c1, 0x19U, 0x20U, 0x27U)) {
                IOSleep(30);
                if (bb_read_regs(&i2c1, 0x19U, 0xA8U, xyz, 6U)) {
                    mask |= 8U;
                    i9100_sensor_probe_diag[5] = (uint32_t)(int32_t)(int16_t)(xyz[0] | ((uint16_t)xyz[1] << 8));
                    i9100_sensor_probe_diag[6] = (uint32_t)(int32_t)(int16_t)(xyz[2] | ((uint16_t)xyz[3] << 8));
                    i9100_sensor_probe_diag[7] = (uint32_t)(int32_t)(int16_t)(xyz[4] | ((uint16_t)xyz[5] << 8));
                }
                (void)bb_write_reg(&i2c1, 0x19U, 0x20U, saved_ctrl1);
            }
        }
        if (bb_read_regs(&i2c1, 0x69U, 0x0FU, &k3g_id, 1U) && k3g_id == 0xD3U) {
            mask |= 2U;
        }
        if (bb_read_regs(&i2c7, 0x0CU, 0x00U, &ak_id, 1U) && ak_id == 0x48U) {
            mask |= 4U;
            uint8_t info = 0U;
            (void)bb_read_regs(&i2c7, 0x0CU, 0x01U, &info, 1U);
            i9100_sensor_probe_diag[8] = info;
        }
        i9100_sensor_probe_diag[3] = ((uint32_t)k3dh_id << 16) | ((uint32_t)k3g_id << 8) | (uint32_t)ak_id;
        i9100_sensor_probe_diag[4] = mask;
        i9100_sensor_probe_diag[2] = (mask != 0U) ? 1U : 2U;
        __sync_synchronize();
    }
cleanup:
    if (m_gpio1) m_gpio1->release();
    if (d_gpio1) d_gpio1->release();
}

static thread_call_t g_wifi_probe_call   = 0;
static thread_call_t g_gps_probe_call    = 0;
static thread_call_t g_bt_probe_call     = 0;
static thread_call_t g_sensor_probe_call = 0;

static void wifi_probe_worker(thread_call_param_t, thread_call_param_t)   { run_wifi_live_probe(); }
static void gps_probe_worker(thread_call_param_t, thread_call_param_t)    { run_gps_live_probe(); }
static void bt_probe_worker(thread_call_param_t, thread_call_param_t)     { run_bt_live_probe(); }
static void sensor_probe_worker(thread_call_param_t, thread_call_param_t) { run_sensor_live_probe(); }

extern "C" {
void i9100_hw_probe_init_workers(void)
{
    if (!g_wifi_probe_call)   g_wifi_probe_call   = thread_call_allocate(wifi_probe_worker, NULL);
    if (!g_gps_probe_call)    g_gps_probe_call    = thread_call_allocate(gps_probe_worker, NULL);
    if (!g_bt_probe_call)     g_bt_probe_call     = thread_call_allocate(bt_probe_worker, NULL);
    if (!g_sensor_probe_call) g_sensor_probe_call = thread_call_allocate(sensor_probe_worker, NULL);
}
int i9100_wifi_probe_request_async(void)
{
    if (!g_wifi_probe_call || i9100_wifi_probe_diag[2] == 3U) return 0;
    i9100_wifi_probe_diag[2] = 3U;
    __sync_synchronize();
    thread_call_enter(g_wifi_probe_call);
    return 1;
}
int i9100_gps_probe_request_async(void)
{
    if (!g_gps_probe_call || i9100_gps_probe_diag[2] == 3U) return 0;
    i9100_gps_probe_diag[2] = 3U;
    __sync_synchronize();
    thread_call_enter(g_gps_probe_call);
    return 1;
}
int i9100_bt_probe_request_async(void)
{
    if (!g_bt_probe_call || i9100_bt_probe_diag[2] == 3U) return 0;
    i9100_bt_probe_diag[2] = 3U;
    __sync_synchronize();
    thread_call_enter(g_bt_probe_call);
    return 1;
}
int i9100_sensor_probe_request_async(void)
{
    if (!g_sensor_probe_call || i9100_sensor_probe_diag[2] == 3U) return 0;
    i9100_sensor_probe_diag[2] = 3U;
    __sync_synchronize();
    thread_call_enter(g_sensor_probe_call);
    return 1;
}
}
#endif /* BOARD_CONFIG_EXYNOS4210_I9100 */
