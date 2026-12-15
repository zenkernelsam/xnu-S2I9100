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
}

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
        /* CLK_DIV_FSYS2 @ 0xC548: MMC2=[15:0], MMC3=[31:16] */
        uint32_t div_fsys2 = mmio_r32(cmu, 0xC548U);
        uint32_t mmc2_div = div_fsys2 & 0xFFFFU;
        mmio_w32(cmu, 0xC548U, (div_fsys2 & 0xFFFFU) | (mmc2_div << 16));
        i9100_wifi_probe_diag[15] = mmio_r32(cmu, 0xC940U);

        /* 2. Configure GPK3 (0x0A0) pins 0,1,3,4,5,6 -> AF 2 (SDIO3), no pull.
         *    Strictly preserves GPK2 (external SD) and GPK3.2! */
        uint32_t gpk3_con = mmio_r32(gpio2, 0x0A0U);
        gpk3_con = (gpk3_con & ~0x0FFFF0FFU) | 0x02222022U;
        mmio_w32(gpio2, 0x0A0U, gpk3_con);
        uint32_t gpk3_pud = mmio_r32(gpio2, 0x0A8U);
        mmio_w32(gpio2, 0x0A8U, gpk3_pud & ~0x00003FCFU);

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
        int rc = i9100_sdio_init(&sdio, &sio, 50000000U);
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
            }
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

        /* 2. Configure GPA0[4..7] -> AF 2 (UART1 RXD/TXD/CTS/RTS), preserving GPA0[0..3] BT UART0 */
        uint32_t gpa0 = mmio_r32(gpio1, 0x000U);
        gpa0 = (gpa0 & 0x0000FFFFU) | 0x22220000U;
        mmio_w32(gpio1, 0x000U, gpa0);
        i9100_gps_probe_diag[11] = mmio_r32(gpio1, 0x000U);

        /* 3. Configure UART1 115200 8N1 using live UART2 baud divider */
        uint32_t ubr = mmio_r32(uart2, 0x28U);
        uint32_t ufr = mmio_r32(uart2, 0x2CU);
        i9100_gps_probe_diag[9] = (ubr & 0xFFFFU) | ((ufr & 0xFFFFU) << 16);
        mmio_w32(uart1, 0x04U, 0x00U);  /* UCON off */
        mmio_w32(uart1, 0x38U, 0x0FU);  /* UINTM mask all */
        mmio_w32(uart1, 0x00U, 0x03U);  /* ULCON 8N1 */
        mmio_w32(uart1, 0x28U, ubr);
        mmio_w32(uart1, 0x2CU, ufr);
        mmio_w32(uart1, 0x08U, 0x07U);  /* UFCON FIFO reset + enable */
        mmio_w32(uart1, 0x08U, 0x01U);  /* UFCON FIFO enable */
        mmio_w32(uart1, 0x0CU, 0x00U);  /* UMCON */
        mmio_w32(uart1, 0x04U, 0x05U);  /* UCON polling RX/TX enable */

        /* 4. Power up SiRFstarIV GSD4t: GPE0(4) nRST=1, GPE0(3) PWR_EN=1 */
        uint32_t gpe0_con = mmio_r32(gpio1, 0x140U);
        gpe0_con = (gpe0_con & ~((0xFU << 12) | (0xFU << 16))) | (1U << 12) | (1U << 16);
        mmio_w32(gpio1, 0x140U, gpe0_con);
        uint32_t gpe0_dat = mmio_r32(gpio1, 0x144U);
        /* Reset pulse + SiRFstarIV GSD4t ON_OFF wake pulse (nRST=1, then 120ms PWR_EN pulse + hold) */
        mmio_w32(gpio1, 0x144U, gpe0_dat & ~((1U << 3) | (1U << 4)));
        IOSleep(20);
        gpe0_dat = mmio_r32(gpio1, 0x144U);
        mmio_w32(gpio1, 0x144U, gpe0_dat | (1U << 4));
        IOSleep(50);
        gpe0_dat = mmio_r32(gpio1, 0x144U);
        mmio_w32(gpio1, 0x144U, gpe0_dat | (1U << 3));
        IOSleep(120);
        /* Also send NMEA query "$PSRF103,00,01,00,01*25\r\n" on UART1 TX to wake idle GSD4t */
        {
            static const char wake_msg[] = "$PSRF103,00,01,00,01*25\r\n";
            for (unsigned i = 0U; wake_msg[i]; i++) {
                while ((mmio_r32(uart1, 0x18U) & (1U << 24)) != 0U) { IODelay(10); }
                mmio_w8(uart1, 0x20U, (uint8_t)wake_msg[i]);
            }
        }
        i9100_gps_probe_diag[10] = mmio_r32(gpio1, 0x144U);

        /* 5. Poll UART1 RX FIFO up to 1.5s and feed lines into i9100_gps_nmea_feed */
        struct i9100_gps_fix fix;
        bzero(&fix, sizeof(fix));
        char line_buf[128];
        unsigned line_len = 0U;
        uint32_t rx_total = 0U, first4 = 0U, next4 = 0U, err_acc = 0U;
        for (unsigned iter = 0U; iter < 150U; iter++) {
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

        i9100_gps_probe_diag[3]  = rx_total;
        i9100_gps_probe_diag[4]  = first4;
        i9100_gps_probe_diag[5]  = next4;
        i9100_gps_probe_diag[6]  = fix.sentences_ok;
        i9100_gps_probe_diag[7]  = fix.checksum_err;
        i9100_gps_probe_diag[13] = err_acc;
        i9100_gps_probe_diag[14] = fix.valid;
        i9100_gps_probe_diag[15] = fix.satellites;

        /* 6. Power GPS cleanly back down to preserve standby power */
        gpe0_dat = mmio_r32(gpio1, 0x144U);
        mmio_w32(gpio1, 0x144U, gpe0_dat & ~(1U << 3));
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

static thread_call_t g_wifi_probe_call = 0;
static thread_call_t g_gps_probe_call  = 0;

static void wifi_probe_worker(thread_call_param_t, thread_call_param_t)
{
    run_wifi_live_probe();
}
static void gps_probe_worker(thread_call_param_t, thread_call_param_t)
{
    run_gps_live_probe();
}

extern "C" {
void i9100_hw_probe_init_workers(void)
{
    if (!g_wifi_probe_call) g_wifi_probe_call = thread_call_allocate(wifi_probe_worker, NULL);
    if (!g_gps_probe_call)  g_gps_probe_call  = thread_call_allocate(gps_probe_worker, NULL);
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
}
#endif /* BOARD_CONFIG_EXYNOS4210_I9100 */
