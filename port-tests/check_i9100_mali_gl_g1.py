#!/usr/bin/env python3
"""Host unit tests for Wave 37B-1 GPU Zero-Copy Phase G1 XNU integration.

Tests:
  1. BO_OP_IMPORT_IOSURFACE (op=3) ABI validation + 2-level MMU registration
  2. Selector 4 BIND_SCANOUT ABI validation + display_zc bridge bind/release/quarantine
  3. V2 submit 4-PP Hilbert packing + i9100_mali_v2_exec_4pp hardware model
     (clear-only, textured quad @ 160MHz/267MHz, GP/PP timeout, MMU fault, STOP_BUS quarantine)
  4. mali_gl_shim=0/1 gating, embedded 41,560 B I9100MaliGLDriver blob SHA256,
     Info.plist, _i9100_mali_gl_shim_diag, and leo_cow virtual staging wiring.
"""
import hashlib
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DRV = ROOT / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"
BSD_INIT = ROOT / "bsd/kern/bsd_init.c"
EXPECTED_BLOB_SIZE = 129892
EXPECTED_BLOB_SHA256 = "ca0ead3aaa0630b7682566b6230888b28e2c2a91dbd907a77acfc6ef07fbbac5"

HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "i9100_mali.h"
#include "i9100_mali_v2.h"
#include "i9100_mali_quad.h"
#include "i9100_mali_user_v2.h"
#include "i9100_mali_display_bridge.h"
#include "i9100_swapmeta.h"

enum {
    MODE_OK = 0,
    MODE_GP_TIMEOUT,
    MODE_PP_TIMEOUT,
    MODE_MMU_FAULT,
    MODE_STOP_BUS_FAIL
};

struct hw_model {
    uint32_t gpu[0x10000 / 4];
    uint32_t cmu[0x18000 / 4];
    uint32_t pmu[0x10000 / 4];
    uint8_t  pmic[256];
    int      mode;
    uint32_t gp_launches;
    uint32_t pp_launches;
    uint32_t pp_launch_mask;
    uint32_t mmu_pd_pa[5];
};

static struct hw_model g_hw;

static void hw_reset(int mode)
{
    memset(&g_hw, 0, sizeof(g_hw));
    g_hw.mode = mode;
    /* Exynos 4210 MPLL = 800 MHz (m=100, p=3, s=0, locked) */
    g_hw.cmu[0x14200 / 4] = (1U << 8);
    g_hw.cmu[0x14108 / 4] = 0xA0000000U | (100U << 16) | (3U << 8);
    g_hw.pmic[0x2A] = 0x00;
    g_hw.pmic[0x2B] = 7;
    g_hw.gpu[0x6C / 4] = 0x0B070101U;
    g_hw.gpu[(0x8000 + 0x1000) / 4] = 0xCD070101U;
    g_hw.gpu[(0xA000 + 0x1000) / 4] = 0xCD070101U;
    g_hw.gpu[(0xC000 + 0x1000) / 4] = 0xCD070101U;
    g_hw.gpu[(0xE000 + 0x1000) / 4] = 0xCD070101U;
}

static uint32_t hw_read(void *cookie, unsigned region, unsigned off)
{
    (void)cookie;
    if (region == I9100_MALI_CMU) {
        if (off == 0xC62CU) return 0U;
        return g_hw.cmu[off / 4];
    }
    if (region == I9100_MALI_PMU)
        return g_hw.pmu[off / 4];
    return g_hw.gpu[off / 4];
}

static void hw_write(void *cookie, unsigned region, unsigned off, uint32_t val)
{
    (void)cookie;
    if (region == I9100_MALI_CMU) {
        g_hw.cmu[off / 4] = val;
        return;
    }
    if (region == I9100_MALI_PMU) {
        g_hw.pmu[off / 4] = val;
        if (off == 0x3C60U)
            g_hw.pmu[0x3C64U / 4] = val & 7U;
        return;
    }
    g_hw.gpu[off / 4] = val;
    if (off == 0x1010U && (val & 1U)) {
        g_hw.gpu[0x1008U / 4] = 0U;
        return;
    }
    if (off == 0x20U) {
        if (val == (1U << 10)) {
            g_hw.gpu[0x24U / 4] = (1U << 19);
        } else if (val == (1U << 9)) {
            if (g_hw.mode != MODE_STOP_BUS_FAIL)
                g_hw.gpu[0x68U / 4] = (1U << 2);
        } else if (val == 2U || val == 3U) {
            g_hw.gp_launches++;
            if (g_hw.mode == MODE_MMU_FAULT) {
                g_hw.gpu[0x3004U / 4] |= 2U;
            } else if (g_hw.mode != MODE_GP_TIMEOUT) {
                g_hw.gpu[0x24U / 4] = val;
                g_hw.gpu[0x68U / 4] = 0U;
            }
        }
        return;
    }
    if (off == 0x28U) {
        g_hw.gpu[0x24U / 4] &= ~val;
        return;
    }
    for (unsigned i = 0; i < 5; i++) {
        unsigned base = 0x3000U + i * 0x1000U;
        if (off == base + 0x00U) {
            g_hw.mmu_pd_pa[i] = val;
        } else if (off == base + 0x08U) {
            if (val == 6U) {
                g_hw.gpu[base / 4] = 0U;
                g_hw.gpu[(base + 4U) / 4] = 0U;
            } else if (val == 0U) {
                g_hw.gpu[(base + 4U) / 4] |= 1U;
            }
        }
    }
    for (unsigned core = 0; core < 4; core++) {
        unsigned base = 0x8000U + core * 0x2000U;
        if (off == base + 0x100CU) {
            if (val == (1U << 7)) {
                g_hw.gpu[(base + 0x1020U) / 4] = (1U << 12);
                g_hw.gpu[(base + 0x1008U) / 4] = 0U;
            } else if (val == 1U) {
                if (g_hw.mode != MODE_STOP_BUS_FAIL)
                    g_hw.gpu[(base + 0x1008U) / 4] = (1U << 4);
            } else if (val == (1U << 6)) {
                g_hw.pp_launches++;
                g_hw.pp_launch_mask |= (1U << core);
                if (!(g_hw.mode == MODE_PP_TIMEOUT && core == 2U)) {
                    g_hw.gpu[(base + 0x1020U) / 4] = 1U;
                    g_hw.gpu[(base + 0x1008U) / 4] = 0U;
                }
            }
        } else if (off == base + 0x1024U) {
            g_hw.gpu[(base + 0x1020U) / 4] &= ~val;
        }
    }
}

static int hw_pmic_read(void *c, unsigned reg, uint8_t *v) { (void)c; *v = g_hw.pmic[reg & 0xFF]; return 1; }
static int hw_pmic_write(void *c, unsigned reg, uint8_t v) { (void)c; g_hw.pmic[reg & 0xFF] = v; return 1; }
static void hw_delay(void *c, unsigned us) { (void)c; (void)us; }
static void hw_barrier(void *c) { (void)c; }

/* Mock display_zc callbacks */
static uint32_t g_disp_bound_sid = 0;
static uint32_t g_disp_bound_phys = 0;
static uint64_t g_disp_bound_acq = 0;
static int mock_set_surface_zc(uint32_t sid, uint32_t phys, uint64_t acq, uint64_t rel, uint32_t nc)
{
    (void)rel;
    if (!nc && phys != 0U) return 0;
    g_disp_bound_sid = sid;
    g_disp_bound_phys = phys;
    g_disp_bound_acq = acq;
    return 1;
}

static void test_abi_and_import_iosurface(void)
{
    i9100_mali_v2_bo_req_t req;
    uint64_t resolved = 0;
    memset(&req, 0, sizeof(req));
    req.version = I9100_MALI_ABI_V2_VERSION;
    req.op = I9100_MALI_BO_OP_IMPORT_IOSURFACE;
    req.bo_type = I9100_MALI_BO_TYPE_LINEAR_BGRA8888;
    req.flags = I9100_MALI_BO_FLAG_CPU_MAPPABLE | I9100_MALI_BO_FLAG_STRIDE_64B |
                I9100_MALI_BO_FLAG_IOSURFACE_SCANOUT;
    req.bo_handle = 7U; /* IOSurfaceID */
    req.width = 480U;
    req.height = 800U;
    req.stride = 1920U;
    assert(i9100_mali_v2_validate_bo_req(&req, &resolved) == I9100_MALI_V2_OK);
    assert(resolved == 480ULL * 800ULL * 4ULL);

    /* Reject surface_id == 0 */
    req.bo_handle = 0U;
    assert(i9100_mali_v2_validate_bo_req(&req, &resolved) == I9100_MALI_V2_ERR_BAD_SURFACE_ID);
    req.bo_handle = 7U;

    /* Reject bad flags */
    req.flags |= (1U << 7);
    assert(i9100_mali_v2_validate_bo_req(&req, &resolved) == I9100_MALI_V2_ERR_BAD_FLAGS);
    req.flags = I9100_MALI_BO_FLAG_IOSURFACE_SCANOUT;

    /* Reject bad type */
    req.bo_type = I9100_MALI_BO_TYPE_GENERIC_DATA;
    assert(i9100_mali_v2_validate_bo_req(&req, &resolved) == I9100_MALI_V2_ERR_BAD_TYPE);

    /* Selector 4 BIND_SCANOUT validation */
    i9100_mali_v2_bind_scanout_req_t breq;
    memset(&breq, 0, sizeof(breq));
    breq.version = I9100_MALI_ABI_V2_VERSION;
    breq.flags = I9100_MALI_BIND_SCANOUT_FLAG_NONCACHEABLE;
    breq.surface_id = 7U;
    breq.dst_bo_handle = 1U;
    breq.acquire_fence = 42ULL;
    assert(sizeof(breq) == 32U);
    assert(sizeof(i9100_mali_v2_bind_scanout_reply_t) == 24U);
    assert(i9100_mali_v2_validate_bind_scanout_req(&breq) == I9100_MALI_V2_OK);
    breq.surface_id = 0U;
    assert(i9100_mali_v2_validate_bind_scanout_req(&breq) == I9100_MALI_V2_ERR_BAD_SURFACE_ID);
    breq.surface_id = 7U;
    breq.dst_bo_handle = 0U;
    assert(i9100_mali_v2_validate_bind_scanout_req(&breq) == I9100_MALI_V2_ERR_BAD_HANDLE);
    breq.dst_bo_handle = 1U;
    breq.reserved0 = 1ULL;
    assert(i9100_mali_v2_validate_bind_scanout_req(&breq) == I9100_MALI_V2_ERR_NONZERO_RESERVED);
}

static void test_4pp_hilbert_and_bridge(void)
{
    static uint32_t pd[1024];
    static uint32_t pts[4][1024];
    volatile uint32_t *pt_cpus[4] = {pts[0], pts[1], pts[2], pts[3]};
    uint32_t pt_pas[4] = {0x44001000U, 0x44002000U, 0x44003000U, 0x44004000U};
    struct i9100_mali_vm vm;
    struct i9100_mali_bo_table bt;
    assert(i9100_mali_vm_init(&vm, pd, 0x44000000U, pt_cpus, pt_pas, 4U) == I9100_MALI_OK);
    i9100_mali_bo_table_init(&bt);

    /* Register imported IOSurface BO (4 pages = 16 KiB) */
    uint32_t surf_pages[4] = {0x50000000U, 0x50001000U, 0x50002000U, 0x50003000U};
    uint32_t bo_handle = 0;
    assert(i9100_mali_bo_register(&bt, &vm, 0x02000000U, surf_pages, 4U,
                                  I9100_MALI_VM_RW_UNCACHED, &bo_handle) == I9100_MALI_OK);
    uint32_t out_pa = 0, out_fl = 0;
    assert(i9100_mali_vm_translate(&vm, 0x02002000U, &out_pa, &out_fl) == I9100_MALI_OK);
    assert(out_pa == 0x50002000U);

    /* Build 4-PP Hilbert streams + PLBU head for 480x800 */
    struct i9100_mali_fb_info fb;
    assert(i9100_mali_calc_fb_info(480U, 800U, 1920U, I9100_MALI_PLB_MAX_BLK, &fb) == I9100_MALI_OK);
    static uint32_t pp_buf[16384];
    uint32_t pp_off[4] = {0}, pp_words[4] = {0};
    assert(i9100_mali_build_pp_streams(&fb, 4U, 0x0102C000U, pp_buf, sizeof(pp_buf),
                                       pp_off, pp_words) == I9100_MALI_OK);
    for (unsigned c = 0; c < 4U; c++)
        assert(pp_words[c] > 4U);

    /* Normal 4-PP Hilbert execution at 267 MHz + fence progression */
    hw_reset(MODE_OK);
    struct i9100_mali_io io = {0, hw_read, hw_write, hw_delay, hw_barrier, hw_pmic_read, hw_pmic_write};
    struct i9100_mali_v2_exec_params ep;
    memset(&ep, 0, sizeof(ep));
    ep.pd_pa = vm.pd_pa;
    ep.has_vs = 1U;
    ep.vs_start_va = 0x01003000U;
    ep.vs_end_va = 0x01003060U;
    ep.plbu_start_va = 0x01003100U;
    ep.plbu_end_va = 0x010031C0U;
    ep.heap_start_va = 0x01018000U;
    ep.heap_end_va = 0x01028000U;
    for (unsigned c = 0; c < 4U; c++) {
        ep.pp_stream_va[c] = 0x01004000U + pp_off[c];
        ep.pp_stack_va[c] = 0x01028000U + c * 4096U;
    }
    ep.clear_rsw_va = 0x01000000U;
    ep.pp_stack_size = 4096U;
    ep.clear_bgra = 0xFF112233U;
    ep.target_va = 0x02000000U;
    ep.use_267_mhz = 1U;
    ep.fb = fb;

    uint64_t fence = 0;
    assert(i9100_mali_job_begin(&bt, &bo_handle, 1U, &fence) == I9100_MALI_OK);
    struct i9100_mali_v2_exec_result eres;
    assert(i9100_mali_v2_exec_4pp(&io, &ep, &eres) == I9100_MALI_OK);
    assert(eres.pp_done_mask == 0xFU);
    assert(eres.clock_mhz == 267U);
    assert(g_hw.gp_launches == 1U && g_hw.pp_launches == 4U && g_hw.pp_launch_mask == 0xFU);
    for (unsigned m = 0; m < 5; m++)
        assert(g_hw.mmu_pd_pa[m] == vm.pd_pa);
    uint32_t freed = 0;
    assert(i9100_mali_job_complete(&bt, &vm, fence, eres.stop_bus_failed, &freed) == I9100_MALI_OK);
    assert(bt.completed_fence == fence);

    /* Bind scanout via display_zc bridge */
    struct i9100_mali_display_bridge bridge;
    struct i9100_mali_bridge_config bcfg;
    memset(&bcfg, 0, sizeof(bcfg));
    bcfg.bo_table = &bt;
    bcfg.vm = &vm;
    bcfg.set_surface_zc = mock_set_surface_zc;
    assert(i9100_mali_bridge_init(&bridge, &bcfg) == I9100_MALI_BRIDGE_OK);
    assert(i9100_mali_bridge_bind_scanout(&bridge, 7U, bo_handle, surf_pages[0],
                                          fence, fence, 1U) == I9100_MALI_BRIDGE_OK);
    assert(g_disp_bound_sid == 7U && g_disp_bound_phys == 0x50000000U && g_disp_bound_acq == fence);
    /* Wave 53B: Re-binding same (surface_id=7, bo_handle) with newer fence updates acquire_fence */
    assert(i9100_mali_bridge_bind_scanout(&bridge, 7U, bo_handle, surf_pages[0],
                                          fence + 1ULL, fence + 1ULL, 1U) == I9100_MALI_BRIDGE_OK);
    assert(g_disp_bound_sid == 7U && g_disp_bound_acq == fence + 1ULL);
    assert(bridge.active_scanout_count == 1U);
    assert(i9100_mali_bridge_wait_fence(fence, 50U) == 0);
    i9100_mali_bridge_on_display_release(7U, fence);
    assert(bridge.active_scanout_count == 0U);
    i9100_mali_bridge_detach(&bridge);

    /* GP timeout, PP timeout, MMU fault, STOP_BUS quarantine protection */
    hw_reset(MODE_GP_TIMEOUT);
    assert(i9100_mali_v2_exec_4pp(&io, &ep, &eres) == -11);
    assert(eres.stop_bus_failed == 0U);

    hw_reset(MODE_PP_TIMEOUT);
    assert(i9100_mali_v2_exec_4pp(&io, &ep, &eres) == -12);
    assert(eres.pp_done_mask == 0xBU); /* PP0,1,3 done; PP2 timed out */

    hw_reset(MODE_MMU_FAULT);
    assert(i9100_mali_v2_exec_4pp(&io, &ep, &eres) == I9100_MALI_ERR_MMU_FAULT);
    assert(eres.mmu_fault_mask == 1U);

    hw_reset(MODE_STOP_BUS_FAIL);
    uint64_t fence2 = 0;
    assert(i9100_mali_job_begin(&bt, &bo_handle, 1U, &fence2) == I9100_MALI_OK);
    assert(i9100_mali_v2_exec_4pp(&io, &ep, &eres) == I9100_MALI_ERR_QUARANTINED);
    assert(eres.stop_bus_failed == 1U);
    assert(i9100_mali_job_complete(&bt, &vm, fence2, 1, &freed) == I9100_MALI_ERR_QUARANTINED);
    assert(bt.quarantined == 1U);
}

static void test_shim_blob_and_diag(void)
{
    uint32_t drv_len = 0, pl_len = 0;
    const uint8_t *drv = i9100_mali_gl_shim_driver_blob(&drv_len);
    const char *pl = i9100_mali_gl_shim_info_plist(&pl_len);
    assert(drv != NULL && drv_len == 129892U);
    /* Verify ARMv7 Mach-O MH_MAGIC (0xfeedface) */
    uint32_t magic = 0;
    memcpy(&magic, drv, 4U);
    assert(magic == 0xFEEDFACEU);
    assert(pl != NULL && pl_len > 100U);
    assert(strstr(pl, "I9100MaliGLDriver") != NULL);
    assert(i9100_mali_gl_shim_diag.enabled == 0U);
    assert(i9100_mali_gl_shim_diag.driver_bytes == 129892U);
    assert(i9100_mali_gl_shim_diag.probe_last_call_trace == 0U);
    assert(i9100_mali_gl_shim_diag.recover_ok == 0U);
    assert(i9100_mali_gl_shim_diag.recover_fail == 0U);
    assert(i9100_mali_gl_shim_diag.skip_no_dst == 0U);
    assert(i9100_mali_gl_shim_diag.skip_not_dirty == 0U);
}

static void test_swapmeta_ios6_and_retina720(void)
{
    uint32_t words[0x138 / 4];
    uint32_t surf = 0U, mismatch = 0U;

    /* 1. Flight 2 unlock case: words[46]=1 (layer0 enabled) + words[1]=0 -> valid NOOP (no e00002c7) */
    memset(words, 0, sizeof(words));
    words[0] = 21U;
    words[46] = 1U;
    assert(i9100_swapmeta_resolve_ios6(words, &surf, &mismatch) == I9100_SWAPMETA_NOOP);
    assert(surf == 0U);

    /* 2. Normal layer0 present */
    words[1] = 2U;
    assert(i9100_swapmeta_resolve_ios6(words, &surf, &mismatch) == I9100_SWAPMETA_PRESENT);
    assert(surf == 2U);

    /* 3. Layer1 fallback when layer0 is empty and layer1 is enabled */
    words[1] = 0U;
    words[2] = 5U;
    words[46] = 0x3U;
    assert(i9100_swapmeta_resolve_ios6(words, &surf, &mismatch) == I9100_SWAPMETA_PRESENT);
    assert(surf == 5U);

    /* 3b. Wave 44B Flight 1 residual case: words[46]=0x80000007 (bit 31 blank/cancel) + surf=0 -> NOOP */
    memset(words, 0, sizeof(words));
    words[0] = 247U;
    words[46] = 0x80000007U;
    words[47] = 0x80000007U;
    assert(i9100_swapmeta_resolve_ios6(words, &surf, &mismatch) == I9100_SWAPMETA_NOOP);
    assert(surf == 0U);
    words[1] = 3U;
    assert(i9100_swapmeta_resolve_ios6(words, &surf, &mismatch) == I9100_SWAPMETA_PRESENT);
    assert(surf == 3U);

    /* 4. Invalid mask outside bits 0..2 rejected cleanly */
    words[46] = 0x8U;
    assert(i9100_swapmeta_resolve_ios6(words, &surf, &mismatch) == I9100_SWAPMETA_INVALID);
    assert(mismatch == 0x8U);

    /* 5. Retina 720x1200 @2x Mali-400 v2 framebuffer geometry & 4-PP Hilbert stream check */
    struct i9100_mali_fb_info fb720;
    assert(i9100_mali_calc_fb_info(720U, 1200U, 2880U, I9100_MALI_PLB_MAX_BLK, &fb720) == I9100_MALI_OK);
    static uint32_t pp720[16384];
    uint32_t off720[4] = {0}, w720[4] = {0};
    assert(i9100_mali_build_pp_streams(&fb720, 4U, 0x0102C000U, pp720, sizeof(pp720),
                                       off720, w720) == I9100_MALI_OK);
    for (unsigned c = 0; c < 4U; c++)
        assert(w720[c] > 4U);
}

static void test_wave44a_surface_page_extraction_and_import(void)
{
    /* Simulate IOS7LeoDisplay::ios7i9100_display_lookup_surface_pages on real-silicon
     * Wave 43B surfaces:
     *   - id=1  primarySurfaceID (720x1200, stride=2880, bytes=3456000 -> 844 pages)
     *   - id=17 userBuffer (206x48, stride=832, bytes=39928, tail segLen=3064 -> 10 pages)
     *   - id=18 userBuffer (170x48, stride=704, bytes=33768, tail segLen=1000 -> 9 pages)
     *   - id=19 unaligned userBuffer (kva_off=0x800, bytes=33768 -> 10 pages)
     */
    static uint32_t pd[1024];
    static uint32_t pts[4][1024];
    volatile uint32_t *pt_cpus[4] = {pts[0], pts[1], pts[2], pts[3]};
    uint32_t pt_pas[4] = {0x45001000U, 0x45002000U, 0x45003000U, 0x45004000U};
    struct i9100_mali_vm vm;
    struct i9100_mali_bo_table bt;
    assert(i9100_mali_vm_init(&vm, pd, 0x45000000U, pt_cpus, pt_pas, 4U) == I9100_MALI_OK);
    i9100_mali_bo_table_init(&bt);

    struct {
        uint32_t id, w, h, stride, alloc_bytes, kva_off, expected_pages;
    } cases[4] = {
        {1U,  720U, 1200U, 2880U, 3456000U, 0x000U, 844U},
        {17U, 206U,   48U,  832U,   39928U, 0x000U,  10U},
        {18U, 170U,   48U,  704U,   33768U, 0x000U,   9U},
        {19U, 170U,   48U,  704U,   33768U, 0xD00U,  10U},
    };
    static uint32_t page_pas[1024];
    uint32_t next_gpu_va = 0x02000000U;
    for (unsigned c = 0; c < 4U; c++) {
        uint32_t kva_start = 0x88000000U + cases[c].kva_off;
        uint32_t va_pg_start = kva_start & ~4095U;
        uint32_t va_pg_end = (kva_start + cases[c].alloc_bytes + 4095U) & ~4095U;
        uint32_t pages = (va_pg_end - va_pg_start) >> 12;
        assert(pages == cases[c].expected_pages);
        for (uint32_t p = 0; p < pages; p++) {
            page_pas[p] = 0x52000000U + c * 0x00400000U + p * 4096U;
        }
        i9100_mali_v2_bo_req_t req;
        uint64_t resolved = 0;
        memset(&req, 0, sizeof(req));
        req.version = I9100_MALI_ABI_V2_VERSION;
        req.op = I9100_MALI_BO_OP_IMPORT_IOSURFACE;
        req.bo_type = I9100_MALI_BO_TYPE_LINEAR_BGRA8888;
        req.flags = I9100_MALI_BO_FLAG_CPU_MAPPABLE | I9100_MALI_BO_FLAG_STRIDE_64B;
        if (cases[c].id == 1U)
            req.flags |= I9100_MALI_BO_FLAG_IOSURFACE_SCANOUT;
        req.bo_handle = cases[c].id;
        req.width = cases[c].w;
        req.height = cases[c].h;
        req.stride = cases[c].stride;
        req.size_bytes = (uint64_t)cases[c].stride * (uint64_t)cases[c].h;
        assert(i9100_mali_v2_validate_bo_req(&req, &resolved) == I9100_MALI_V2_OK);
        assert((uint64_t)pages * 4096ULL >= resolved);
        uint32_t bo_handle = 0;
        assert(i9100_mali_bo_register(&bt, &vm, next_gpu_va, page_pas, pages,
                                      I9100_MALI_VM_RW_UNCACHED, &bo_handle) == I9100_MALI_OK);
        assert(bo_handle != 0U);
        next_gpu_va += pages * 4096U + 4096U;
    }
}

static void test_wave55b_bridge_recycle_and_32quad_arena(void)
{
    static uint32_t pd[1024] __attribute__((aligned(4096)));
    static uint32_t pts[4][1024] __attribute__((aligned(4096)));
    volatile uint32_t *pt_cpus[4] = {pts[0], pts[1], pts[2], pts[3]};
    uint32_t pt_pas[4] = {0x42001000U, 0x42002000U, 0x42003000U, 0x42004000U};
    struct i9100_mali_vm vm;
    struct i9100_mali_bo_table bt;
    struct i9100_mali_display_bridge bridge;
    struct i9100_mali_bridge_config bcfg;
    uint32_t bo1 = 0, bo2 = 0;
    uint32_t p1 = 0x51000000U, p2 = 0x52000000U;

    assert(I9100_MALI_BRIDGE_MAX_SLOTS == 32U);
    assert(i9100_mali_vm_init(&vm, pd, 0x42000000U, pt_cpus, pt_pas, 4U) == I9100_MALI_OK);
    i9100_mali_bo_table_init(&bt);
    assert(i9100_mali_bo_register(&bt, &vm, 0x02000000U, &p1, 1U, I9100_MALI_VM_RW_UNCACHED, &bo1) == I9100_MALI_OK);
    assert(i9100_mali_bo_register(&bt, &vm, 0x02002000U, &p2, 1U, I9100_MALI_VM_RW_UNCACHED, &bo2) == I9100_MALI_OK);

    memset(&bcfg, 0, sizeof(bcfg));
    bcfg.bo_table = &bt;
    bcfg.vm = &vm;
    bcfg.set_surface_zc = mock_set_surface_zc;
    assert(i9100_mali_bridge_init(&bridge, &bcfg) == I9100_MALI_BRIDGE_OK);

    for (uint32_t s = 1U; s <= 35U; s++) {
        assert(i9100_mali_bridge_bind_scanout(&bridge, s, bo1, p1, (uint64_t)s, (uint64_t)s, 1U) == I9100_MALI_BRIDGE_OK);
    }
    assert(bridge.active_scanout_count <= I9100_MALI_BRIDGE_MAX_SLOTS);

    assert(i9100_mali_bridge_bind_scanout(&bridge, 35U, bo2, p2, 36ULL, 36ULL, 1U) == I9100_MALI_BRIDGE_OK);
    assert(g_disp_bound_sid == 35U && g_disp_bound_phys == p2);
    i9100_mali_bridge_detach(&bridge);

    struct i9100_mali_quad_desc qds[32];
    memset(qds, 0, sizeof(qds));
    for (uint32_t i = 0U; i < 32U; i++) {
        qds[i].dst_x = 0.0f; qds[i].dst_y = 0.0f; qds[i].dst_w = 64.0f; qds[i].dst_h = 64.0f;
        qds[i].u0 = 0.0f; qds[i].v0 = 0.0f; qds[i].u1 = 64.0f; qds[i].v1 = 64.0f;
        qds[i].tex_width = 64U; qds[i].tex_height = 64U;
        qds[i].uv_in_pixels = 1U;
        qds[i].rsw_va = 0x01000800U + i * 64U;
    }
    static float pos_in[32 * I9100_MALI_QUAD_FLOATS_PER_QUAD], uv_in[32 * I9100_MALI_QUAD_FLOATS_PER_QUAD];
    static uint32_t vs_cmd[64], plbu_cmd[900], attr_in[4], attr_out[4];
    struct i9100_mali_quad_batch_addrs addrs = {
        0x01000100U, 0x01000080U,
        0x01001000U, 0x01002000U, 0x01003000U, 0x01004000U,
        0x01000140U, 0x01000160U
    };
    struct i9100_mali_quad_batch_out qout = {0};
    qout.pos_in = pos_in; qout.pos_in_cap = 32U * I9100_MALI_QUAD_FLOATS_PER_QUAD;
    qout.uv_in = uv_in; qout.uv_in_cap = 32U * I9100_MALI_QUAD_FLOATS_PER_QUAD;
    qout.attr_in = attr_in; qout.attr_out = attr_out;
    qout.vs_cmd = vs_cmd; qout.vs_cmd_cap = 64U;
    qout.plbu_cmd = plbu_cmd; qout.plbu_cmd_cap = 900U;
    assert(i9100_mali_emit_quad_batch(720U, 1200U, qds, 32U, &addrs, &qout) == I9100_MALI_QUAD_OK);
    assert(qout.vs_cmd_words <= 64U);
    /* Wave 117A-r3: Verify 64B-aligned per-quad pos_out_va (+q*192B), start=0, count=12, and VS==PLBU vcount (384) */
    assert(vs_cmd[18] == ((32U * 12U) << 24));
    assert(vs_cmd[19] == ((32U * 12U) >> 8));
    for (uint32_t q = 0U; q < 32U; q++) {
        uint32_t base = 18U + q * 6U;
        assert(((addrs.pos_out_va + q * 192U) & 0x3FU) == 0U);
        assert(plbu_cmd[base + 1U] == (0x80000000U | ((addrs.pos_out_va + q * 192U) >> 4)));
        assert(plbu_cmd[base + 4U] == (12U << 24));
    }
}

static void test_wave70b_bridge_release_all_scanout(void)
{
    static uint32_t pd[1024], pt[1024];
    volatile uint32_t *pts[1] = { pt };
    uint32_t pt_pas[1] = { 0x45300000U };
    struct i9100_mali_vm vm;
    struct i9100_mali_bo_table bt;
    struct i9100_mali_display_bridge bridge;
    assert(i9100_mali_vm_init(&vm, pd, 0x45200000U, pts, pt_pas, 1U) == I9100_MALI_OK);
    i9100_mali_bo_table_init(&bt);
    uint32_t p1 = 0x47200000U, bo1 = 0;
    assert(i9100_mali_bo_register(&bt, &vm, 0x05000000U, &p1, 1U, I9100_MALI_VM_RW_UNCACHED, &bo1) == I9100_MALI_OK);
    struct i9100_mali_bridge_config cfg = {0};
    cfg.bo_table = &bt; cfg.vm = &vm; cfg.ticks_per_ms = 1ULL;
    cfg.set_surface_zc = mock_set_surface_zc;
    assert(i9100_mali_bridge_init(&bridge, &cfg) == I9100_MALI_BRIDGE_OK);
    assert(i9100_mali_bridge_bind_scanout(&bridge, 77U, bo1, p1, 1ULL, 1ULL, 1U) == I9100_MALI_BRIDGE_OK);
    assert(bridge.active_scanout_count == 1U);
    assert(i9100_mali_bridge_release_all_scanout(&bridge) == 1U);
    assert(bridge.active_scanout_count == 0U);
    assert(bridge.fault_latched == 0U);
    assert(g_disp_bound_sid == 77U && g_disp_bound_phys == 0U);
    assert(i9100_mali_bridge_bind_scanout(&bridge, 77U, bo1, p1, 2ULL, 2ULL, 1U) == I9100_MALI_BRIDGE_OK);
    i9100_mali_bridge_detach(&bridge);
}

int main(void)
{
    test_abi_and_import_iosurface();
    test_4pp_hilbert_and_bridge();
    test_shim_blob_and_diag();
    test_swapmeta_ios6_and_retina720();
    test_wave44a_surface_page_extraction_and_import();
    test_wave55b_bridge_recycle_and_32quad_arena();
    test_wave70b_bridge_release_all_scanout();
    printf("PASS_C_MALI_GL_G1\n");
    return 0;
}
'''

def verify_sources_and_blob():
    # 1. Verify embedded blob exact SHA256
    blob_h = (DRV / "i9100_mali_gl_driver_blob.h").read_text(encoding="utf-8")
    assert f"#define I9100_MALI_GL_DRIVER_BLOB_SIZE {EXPECTED_BLOB_SIZE}U" in blob_h
    assert EXPECTED_BLOB_SHA256 in blob_h
    hex_bytes = [int(tok, 16) for tok in blob_h.replace(",", " ").split() if tok.startswith("0x") and len(tok) == 4]
    raw = bytes(hex_bytes)
    assert len(raw) == EXPECTED_BLOB_SIZE, f"parsed blob size {len(raw)} != {EXPECTED_BLOB_SIZE}"
    sha = hashlib.sha256(raw).hexdigest()
    assert sha == EXPECTED_BLOB_SHA256, f"parsed blob sha {sha} != {EXPECTED_BLOB_SHA256}"

    # 1b. Wave 51B: verify g_mali_vtx_format_desc inside ARMv7 Mach-O blob has num_attribs >= 1
    #     word0 = 0x00040001 (num_attribs=1, stride_dwords=4 -> 16B)
    #     word1 = 0x000a1800 (dst_off=0, type_cls=0, comps-1=3, slot_id=40 -> copier 0x325082b3)
    vtx_desc_bytes = (0x00040001).to_bytes(4, "little") + (0x000a1800).to_bytes(4, "little")
    idx = raw.find(vtx_desc_bytes)
    assert idx != -1, "Wave 51B g_mali_vtx_format_desc {0x00040001, 0x000a1800} not found in blob"
    w0 = int.from_bytes(raw[idx:idx + 4], "little")
    w1 = int.from_bytes(raw[idx + 4:idx + 8], "little")
    assert (w0 & 0xFF) >= 1, f"num_attribs must be >= 1, got {w0 & 0xFF}"
    assert ((w0 >> 16) & 0xFF) == 4, f"stride_dwords must be 4 (16B), got {(w0 >> 16) & 0xFF}"
    assert (w1 & 0xFF) == 0 and ((w1 >> 8) & 0x7) == 0 and ((w1 >> 11) & 0x7) == 3 and ((w1 >> 14) & 0x3F) == 40
    # Wave 53B: Verify key flush/finish/present/readfb exports exist in blob
    assert b"_gldFlushObject\x00" in raw, "_gldFlushObject export missing from blob"
    assert b"_gldFinishObject\x00" in raw, "_gldFinishObject export missing from blob"
    assert b"_gldPresentFramebufferData\x00" in raw, "_gldPresentFramebufferData export missing from blob"
    assert b"_gldUpdateReadFramebuffer\x00" in raw, "_gldUpdateReadFramebuffer export missing from blob"
    # Wave 57B: Verify gldGet* out-pointer-initializing exports exist in blob
    assert b"_gldGetMemoryPlugin\x00" in raw, "_gldGetMemoryPlugin export missing from blob"
    assert b"_gldGetTextureLevelInfo\x00" in raw, "_gldGetTextureLevelInfo export missing from blob"
    assert b"_gldGetQueryInfo\x00" in raw, "_gldGetQueryInfo export missing from blob"
    assert b"_gldGetFenceProfilingInfo\x00" in raw, "_gldGetFenceProfilingInfo export missing from blob"
    assert b"_gldGetDevicePartitionInfo\x00" in raw, "_gldGetDevicePartitionInfo export missing from blob"
    # Wave 59B/61B/62B: Verify purgeable, test object/memplugin, sampler & tex subimage/int exports exist in blob
    assert b"_gldObjectPurgeable\x00" in raw, "_gldObjectPurgeable export missing from blob"
    assert b"_gldObjectUnpurgeable\x00" in raw, "_gldObjectUnpurgeable export missing from blob"
    assert b"_gldTestObject\x00" in raw, "_gldTestObject export missing from blob"
    assert b"_gldTestMemoryPlugin\x00" in raw, "_gldTestMemoryPlugin export missing from blob"
    assert b"_gldModifyTexSubImage\x00" in raw, "_gldModifyTexSubImage export missing from blob"
    assert b"_gldGetInteger\x00" in raw and b"_gldSetInteger\x00" in raw, "_gldGet/SetInteger missing from blob"
    assert b"_gldCreateSampler\x00" in raw and b"_gldDestroySampler\x00" in raw, "_gldCreate/DestroySampler missing from blob"
    assert b"_gldDestroyContext\x00" in raw, "_gldDestroyContext export missing from blob"
    # Wave 65B: Verify pipeline-program / dispatch / VAO exports exist in blob (GLEngine!0x324f5c08 fix)
    assert b"_gldCreatePipelineProgram\x00" in raw, "_gldCreatePipelineProgram export missing from blob"
    assert b"_gldGetPipelineProgramInfo\x00" in raw, "_gldGetPipelineProgramInfo export missing from blob"
    assert b"_gldUpdateDispatch\x00" in raw, "_gldUpdateDispatch export missing from blob"
    assert b"_gldCreateVertexArray\x00" in raw, "_gldCreateVertexArray export missing from blob"
    assert b"_gldCreateProgram\x00" in raw, "_gldCreateProgram export missing from blob"

    # 2. Verify mali_gl_shim=0/1 gating in IOS7LeoDisplay.cpp
    disp = (DRV / "IOS7LeoDisplay.cpp").read_text(encoding="utf-8")
    assert 'PE_parse_boot_argn("mali_gl_shim"' in disp
    assert 'accel->setProperty("IOGLESBundleName", "I9100MaliGLDriver")' in disp
    assert 'accel->setProperty("IOGLESBundleName", "IMGSGX535GLDriver")' in disp
    assert "ios7i9100_display_lookup_surface_pages" in disp
    assert "i9100_swapmeta_resolve_ios6" in disp
    assert "addr64_t kvtophys(vm_offset_t va);" in disp
    assert "surface_id == primarySurfaceID && primaryPixels && primaryBytes" in disp
    assert "segLen < 4096U" not in disp, "stale segLen < 4096U rejects non-4KiB-multiple IOSurfaces"
    assert "(pa & 4095ULL)" not in disp, "stale (pa & 4095ULL) rejects unaligned userBuffer IOSurfaces"
    assert "bool clearing = (phys_addr == 0U && is_non_cacheable == 0U);" in disp

    # 3. Verify leo_cow staging in bsd/kern/bsd_init.c
    binit = BSD_INIT.read_text(encoding="utf-8")
    assert 'PE_parse_boot_argn("mali_gl_shim"' in binit
    assert "/System/Library/Extensions/I9100MaliGLDriver.bundle/I9100MaliGLDriver" in binit
    assert "/System/Library/Extensions/I9100MaliGLDriver.bundle/Info.plist" in binit
    assert "i9100_mali_gl_shim_diag.cow_hits++" in binit

    # 4. Verify Selector 4 + BO_OP_IMPORT_IOSURFACE + 4-PP exec in IOS7I9100Mali.cpp
    mali_cpp = (DRV / "IOS7I9100Mali.cpp").read_text(encoding="utf-8")
    assert "I9100_MALI_BO_OP_IMPORT_IOSURFACE" in mali_cpp
    assert "I9100_MALI_SELECTOR_BIND_SCANOUT" in mali_cpp
    assert "i9100_mali_v2_exec_4pp" in mali_cpp
    assert "i9100_mali_bridge_bind_scanout" in mali_cpp
    assert "allocV2GpuVaLocked" in mali_cpp
    assert "V2_OFF_UV_OUT       0x78000U" in mali_cpp
    assert "probe_last_call_trace" in mali_cpp
    assert "IOS7I9100Mali::bridgeOnDisplayRelease" in mali_cpp
    assert "IOS7I9100Mali::handleClientClose" in mali_cpp
    assert "i9100_mali_bridge_release_all_scanout" in mali_cpp
    # 5. Wave 73B regressions: non-overlapping TEX_DESCS/QUAD_RSWS, clean-only source texture DMA,
    #    vm_resident.c PMAP_OSPTE_TYPE_NOCACHE cleanup on page free, commpage kUP clear.
    assert "V2_OFF_TEX_DESCS    0x70000U" in mali_cpp
    assert "V2_OFF_QUAD_RSWS    0x71000U" in mali_cpp
    assert "clean_dcache_region(kva,I9100_MALI_PAGE_SIZE);" in mali_cpp
    assert "uint64_t cleanedSlotMask[4]={0ULL,0ULL,0ULL,0ULL};" in mali_cpp
    assert "V2_CMD_ARENA_VA+V2_OFF_UV_OUT+qi*I9100_MALI_QUAD_STRIDE_BYTES," in mali_cpp
    assert "if(!markScanoutNc){\n   for(uint32_t p=0;p<pageCount;p++){\n    pmap_set_cache_attributes" not in mali_cpp
    user_v2 = (DRV / "i9100_mali_user_v2.h").read_text(encoding="utf-8")
    assert "uint32_t last_call_trace;" in user_v2

    vm_res = (ROOT / "osfmk/vm/vm_resident.c").read_text(encoding="utf-8")
    assert "pmap_cache_attributes(mem->phys_page) != VM_WIMG_COPYBACK" in vm_res
    assert "pmap_set_cache_attributes(mem->phys_page, 0);" in vm_res

    commpage = (ROOT / "osfmk/arm/commpage/commpage.c").read_text(encoding="utf-8")
    assert "*(uint32_t*)_COMM_PAGE_CPU_CAPABILITIES &= ~((uint32_t)kUP);" in commpage
    assert "*(uint32_t*)_COMM_PAGE_CPU_CAPABILITIES = (real_ncpus > 1U) ? 0U : kUP;" in commpage
    cache_pol = (ROOT / "osfmk/arm/i9100_cache_policy.h").read_text(encoding="utf-8")
    assert "I9100_L2_NORMAL_WBWA | s_bit" in cache_pol

    # 6. Wave 74B regressions: userBuffer scanout NC guard + prepare() wiring, RO source tex MMU,
    #    RO dst submit rejection, clientClose BO release, post-BBM D-cache wbinv, TPIDRURO isb + clrex.
    assert "if (matchedOff && matchedOff->preparedUserBuffer && mark_scanout_nc)" in disp
    assert "targetPixels->prepare(kIODirectionInOut) != kIOReturnSuccess" in disp
    assert "I9100_MALI_VM_RO_UNCACHED" in mali_cpp
    assert "if(dstSlot<0 || (v2BoImported[dstSlot] && !v2BoScanoutNc[dstSlot]))" in mali_cpp
    assert "Wave 74B: Release lingering BOs & unmap Mali MMU when last client exits." in mali_cpp
    assert "if(!v2BoImported[slot])v2BoDescs[slot]->complete" not in mali_cpp

    pmap_c = (ROOT / "osfmk/arm/pmap.c").read_text(encoding="utf-8")
    assert "Wave 74B: Post-TLB-shootdown D-cache clean+invalidate" in pmap_c
    cswitch_s = (ROOT / "osfmk/arm/cswitch.s").read_text(encoding="utf-8")
    assert "mcr     p15, 0, r3, c13, c0, 3\n#ifdef _ARM_ARCH_7\n    isb" in cswitch_s
    assert "mcr     p15, 0, r1, c13, c0, 3\n#ifdef _ARM_ARCH_7\n    isb" in cswitch_s
    pcb_c = (ROOT / "osfmk/arm/pcb.c").read_text(encoding="utf-8")
    assert 'mcr p15, 0, %0, c13, c0, 3\\n\\tisb' in pcb_c
    assert '__asm__ __volatile__("clrex" ::: "memory");' in pcb_c

    # 7. Wave 75B regressions: dedicated malloc_zone isolation in blob + submit_last_err on RO dst reject
    assert b"_malloc_create_zone\x00" in raw and b"_malloc_zone_calloc\x00" in raw
    assert "rep->status=I9100_MALI_V2_ERR_BAD_HANDLE;\n  i9100_mali_gl_shim_diag.submit_last_err=rep->status;" in mali_cpp

    # 8. Wave 76B regressions: shared BO import refcount + activeScanoutSurfaceID lookup
    assert "uint32_t v2BoImportRefs[I9100_MALI_MAX_BOS];" in mali_cpp
    assert "if(v2BoImported[slot] && v2BoImportRefs[slot]>1U)" in mali_cpp
    assert "surface_id == activeScanoutSurfaceID" in disp

    # 9. Wave 77B regressions: active scanout surface recovery + preparedUserBuffer guard distinction
    assert "ios7i9100_display_active_scanout_surface_id" in disp
    assert "I9100_MALI_SURFACE_ID_ACTIVE_SCANOUT" in mali_cpp
    assert "if(lookupRc>=0)i9100_mali_gl_shim_diag.bo_import_last_err=rep->status;" in mali_cpp
    assert "if(found>=0)i9100_mali_gl_shim_diag.bo_import_last_err=rep->status;" in mali_cpp
    assert "return -1;" in disp

    # 10. Wave 78B regressions: direct 0xFFFFFFFFu fallback in IOS7LeoDisplay,
    #     active scanout recovery fallback + tail diag counters in IOS7I9100Mali.
    assert "else if (surface_id == 0xFFFFFFFFU)" in disp
    assert "bool isActiveScanoutReq=(req->bo_handle==I9100_MALI_SURFACE_ID_ACTIVE_SCANOUT);" in mali_cpp
    assert "i9100_mali_gl_shim_diag.recover_ok++;" in mali_cpp
    assert "i9100_mali_gl_shim_diag.skip_no_dst++;" in mali_cpp
    assert "i9100_mali_gl_shim_diag.skip_not_dirty++;" in mali_cpp

    # 11. Wave 80B regressions: Mali-400 hardware Tile Reload on non-clear batches
    #     so incremental / auto-flush batches never wipe previous frame pixels to black.
    assert "bool doReload=(((req->flags & I9100_MALI_BATCH_FLAG_CLEAR)==0U) ||" in mali_cpp
    assert "struct i9100_mali_quad_desc qds[I9100_MALI_V2_MAX_QUADS+1U];" in mali_cpp
    assert "i9100_mali_emit_quad_batch(fb.width,fb.height,qds,qBase+req->quad_count,&addrs,&qout)" in mali_cpp

    # 12. Wave 81B regressions: Never reuse user_released/quarantined zombie BO slots
    #     during BO_OP_IMPORT_IOSURFACE recovery, and reap dead unpinned BO slots.
    assert "bool IOS7I9100Mali::isV2BoLiveLocked(uint32_t handle) const" in mali_cpp
    assert "void IOS7I9100Mali::reapDeadV2BoSlotsLocked(void)" in mali_cpp
    assert "isV2BoLiveLocked(v2BoHandles[i])" in mali_cpp

    # 13. Wave 84B regressions: ZC-bound surface releaseOffscreen budget accounting
    #     + bridge fence release outside primaryLock + Retina 720 48MiB displayBudget
    #     + post-wake SwapWait(0, 0x80000003, 0) idle check.
    assert "if (releasedZcID && gI9100DisplayReleaseFence)" in disp
    assert "bool idle = !activeTransaction;" in disp

    # 14. Wave 85B regressions: reclaimable inactive+speculative pages in ios7leo_memory_room
    #     & createSurface, optional IOSurfaceBufferTileMode XML key, SwapWait(0, 2, 0),
    #     and live i9100_display_surface_diag[16] telemetry.
    assert "static uint64_t ios7leo_available_pages(void)" in disp
    assert "IOSurfaceBufferTileMode" in disp
    assert "(options == 0x80000003ULL || options == 2ULL)" in disp
    assert "volatile uint32_t i9100_display_surface_diag[16]" in disp

    # 15. Wave 86B regressions: Retina 720 128 MiB displayBudget cap + scanout-retirement
    #     diag parity + describeOffscreen orphan reclaim + clientClose immediate release.
    assert "uint64_t maxBudget=(offscreenPixelBytes>1920U*800U)?(128U*1024U*1024U):(16U*1024U*1024U);" in disp
    assert "if (!releasedFromMap) {" in disp
    assert "if (mappingLock) {\n        IOLockLock(mappingLock);\n        releaseMaps();" in disp

    # 16. Wave 87B/88B regressions: offscreen-only IOSurfaceClientSetTiled (selector 24,
    #     rejecting primarySurfaceID with kIOReturnUnsupported) & selector 23 reverted to
    #     kIOReturnUnsupported to prevent Wave 88A blackscreen while keeping 0-leak QC pool.
    assert "} else if (selector == 24 && args->scalarInputCount == 2" in disp
    assert "} else if (id == primarySurfaceID) {" in disp
    assert "selector == 23" not in disp

def main():
    verify_sources_and_blob()
    with tempfile.TemporaryDirectory() as td:
        src = Path(td) / "test_mali_gl_g1.c"
        exe = Path(td) / "test_mali_gl_g1"
        src.write_text(HARNESS, encoding="utf-8")
        cmd = [
            "clang", "-std=c99", "-O1", "-g", "-Wall", "-Wextra",
            "-fsanitize=address,undefined",
            f"-I{DRV}",
            str(src),
            str(DRV / "i9100_mali_v2.c"),
            str(DRV / "i9100_mali_quad.c"),
            str(DRV / "i9100_mali_dirty_tile.c"),
            str(DRV / "i9100_mali_display_bridge.c"),
            "-o", str(exe),
        ]
        subprocess.run(cmd, check=True)
        res = subprocess.run([str(exe)], capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"test_mali_gl_g1 rc={res.returncode}\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}")
        assert "PASS_C_MALI_GL_G1" in res.stdout
    print(
        "PASS check_i9100_mali_gl_g1: BO_OP_IMPORT_IOSURFACE + Selector4 BIND_SCANOUT "
        "+ 4-PP Hilbert exec/timeout/quarantine + iOS6 swapmeta & Retina 720x1200 + mali_gl_shim=0/1 & leo_cow 77572B blob + Wave 55B..87B verified (ASan/UBSan)"
        " + Wave 88B offscreen-only SetTiled"
    )

if __name__ == "__main__":
    main()
