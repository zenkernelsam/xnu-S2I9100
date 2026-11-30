#include <assert.h>
#include "i9100_mali_f32int.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "i9100_mali_v2.h"

struct mock_gpu {
    uint32_t mmu_dte[5];
    uint32_t mmu_stat[5];
    uint32_t mmu_raw[5];
    uint32_t mmu_fault_addr[5];
    uint32_t l2_flushes;
    uint32_t zap_count;
    uint32_t stall_count;
    uint32_t unstall_count;
    int fail_l2_timeout;
    int fail_stall_mmu;
    int saw_l2_before_mmu;
};

static uint32_t mock_read(void *c, unsigned off)
{
    struct mock_gpu *g = (struct mock_gpu *)c;
    if (off == I9100_MALI_L2_STATUS)
        return g->fail_l2_timeout ? 1U : 0U;
    if (off >= 0x3000U && off < 0x8000U) {
        unsigned idx = (off - 0x3000U) >> 12;
        unsigned reg = off & 0xFFFU;
        if (reg == I9100_MALI_MMU_DTE_ADDR) return g->mmu_dte[idx];
        if (reg == I9100_MALI_MMU_STATUS) return g->mmu_stat[idx];
        if (reg == I9100_MALI_MMU_INT_RAWSTAT) return g->mmu_raw[idx];
        if (reg == I9100_MALI_MMU_PAGE_FAULT_ADDR) return g->mmu_fault_addr[idx];
    }
    return 0U;
}

static void mock_write(void *c, unsigned off, uint32_t v)
{
    struct mock_gpu *g = (struct mock_gpu *)c;
    if (off == I9100_MALI_L2_COMMAND && v == I9100_MALI_L2_CLEAR_ALL) {
        g->l2_flushes++;
        return;
    }
    if (off >= 0x3000U && off < 0x8000U) {
        unsigned idx = (off - 0x3000U) >> 12;
        unsigned reg = off & 0xFFFU;
        if (reg == I9100_MALI_MMU_DTE_ADDR) {
            g->mmu_dte[idx] = v;
        } else if (reg == I9100_MALI_MMU_INT_CLEAR) {
            g->mmu_raw[idx] &= ~v;
        } else if (reg == I9100_MALI_MMU_COMMAND) {
            if (g->l2_flushes > 0U)
                g->saw_l2_before_mmu = 1;
            if (v == I9100_MALI_MMU_CMD_HARD_RESET) {
                g->mmu_dte[idx] = 0U;
                g->mmu_stat[idx] = 0U;
                g->mmu_raw[idx] = 0U;
                g->mmu_fault_addr[idx] = 0U;
            } else if (v == I9100_MALI_MMU_CMD_ENABLE_PAGING) {
                g->mmu_stat[idx] |= I9100_MALI_MMU_STAT_PAGING_ENABLED;
            } else if (v == I9100_MALI_MMU_CMD_ENABLE_STALL) {
                if ((int)idx != g->fail_stall_mmu) {
                    g->mmu_stat[idx] |= I9100_MALI_MMU_STAT_STALL_ACTIVE;
                    g->stall_count++;
                }
            } else if (v == I9100_MALI_MMU_CMD_DISABLE_STALL) {
                g->mmu_stat[idx] &= ~I9100_MALI_MMU_STAT_STALL_ACTIVE;
                g->unstall_count++;
            } else if (v == I9100_MALI_MMU_CMD_ZAP_CACHE) {
                assert((g->mmu_stat[idx] & I9100_MALI_MMU_STAT_STALL_ACTIVE) != 0U);
                g->zap_count++;
            }
        }
    }
}

static void mock_delay(void *c, unsigned us) { (void)c; (void)us; }
static void mock_barrier(void *c) { (void)c; }

static void test_gpu31_16x16_equivalence(void)
{
    struct i9100_mali_fb_info fb;
    assert(i9100_mali_calc_fb_info(16U, 16U, 64U, 512U, &fb) == I9100_MALI_OK);
    assert(fb.tiled_w == 1U && fb.tiled_h == 1U);
    assert(fb.shift_w == 0U && fb.shift_h == 0U && fb.shift_min == 0U);
    assert(fb.block_w == 1U && fb.block_h == 1U && fb.block_num == 1U);

    uint32_t plbu[10] = {0};
    uint32_t nwords = 0U;
    assert(i9100_mali_build_plbu_head(&fb, 0x01002100U, plbu, 10U, &nwords) == I9100_MALI_OK);
    assert(nwords == 10U);
    const uint32_t expected_head[10] = {
        0x200U, 0x1000010BU,
        0U, 0x1000010CU,
        0U, 0x10000109U,
        1U, 0x30000000U,
        0x01002100U, 0x28000001U
    };
    assert(memcmp(plbu, expected_head, sizeof(expected_head)) == 0);

    uint32_t pp_buf[16] = {0};
    uint32_t offs[4] = {0}, counts[4] = {0};
    assert(i9100_mali_build_pp_streams(&fb, 1U, 0x01003000U, pp_buf, sizeof(pp_buf),
                                       offs, counts) == I9100_MALI_OK);
    assert(offs[0] == 0U && counts[0] == 8U);
    uint32_t list = 0xE0000002U | ((0x01003000U >> 3) & ~0xE0000003U);
    const uint32_t expected_stream[8] = {
        0U, 0xB8000000U, list, 0xB0000000U, 0U, 0xBC000000U, 0U, 0U
    };
    assert(memcmp(pp_buf, expected_stream, sizeof(expected_stream)) == 0);

    uint32_t frame[23] = {0}, wb0[12] = {0};
    assert(i9100_mali_pack_pp_frame(&fb, 0x01002180U, 0x01002200U, 0x01009000U, 0U,
                                    0xFF402010U, 0x01008080U, frame, wb0) == I9100_MALI_OK);
    assert(frame[0] == 0x01002180U && frame[1] == 0x01002200U);
    assert(frame[3] == 2U && frame[4] == 0xFFFFFFU);
    assert(frame[6] == 0xFF102040U && frame[9] == 0xFF102040U);
    assert(frame[10] == 15U && frame[11] == 15U && frame[12] == 0x01009000U);
    assert(frame[16] == 1U && frame[17] == 31U && frame[18] == 0x77U && frame[19] == 1U);
    assert(frame[20] == 0U && frame[21] == 0xE0CU && frame[22] == 0x8888U);
    assert(wb0[0] == 2U && wb0[1] == 0x01008080U && wb0[2] == 3U && wb0[5] == 8U && wb0[6] == 0U);
    printf("[PASS] test_gpu31_16x16_equivalence\n");
}

static void test_480x800_fullsize_streams(void)
{
    struct i9100_mali_fb_info fb;
    assert(i9100_mali_calc_fb_info(480U, 800U, 1920U, 512U, &fb) == I9100_MALI_OK);
    assert(fb.tiled_w == 30U && fb.tiled_h == 50U);
    assert(fb.shift_w == 1U && fb.shift_h == 1U && fb.shift_min == 1U);
    assert(fb.block_w == 15U && fb.block_h == 25U && fb.block_num == 375U);
    assert(fb.plb_bytes == 375U * 512U);
    assert(fb.gp_stream_bytes == 375U * 4U);

    uint32_t plbu[10] = {0};
    uint32_t nwords = 0U;
    assert(i9100_mali_build_plbu_head(&fb, 0x02000000U, plbu, 10U, &nwords) == I9100_MALI_OK);
    assert(plbu[2] == 0x10010001U && plbu[3] == 0x1000010CU);
    assert(plbu[4] == ((29U << 24) | (49U << 8)) && plbu[5] == 0x10000109U);
    assert(plbu[6] == 15U && plbu[7] == 0x30000000U);
    assert(plbu[8] == 0x02000000U && plbu[9] == (0x28000000U | 374U | 1U));

    uint32_t frame[23] = {0}, wb0[12] = {0};
    assert(i9100_mali_pack_pp_frame(&fb, 0x02100000U, 0x02010000U, 0x02020000U, 4U,
                                    0xFF112233U, 0x03000000U, frame, wb0) == I9100_MALI_OK);
    assert(frame[10] == 479U && frame[11] == 799U);
    assert(frame[17] == 1599U && frame[20] == 0x10010001U);
    assert(frame[21] == 0xE0CU && frame[22] == 0x8888U);
    assert(wb0[1] == 0x03000000U && wb0[2] == 3U && wb0[5] == 240U && wb0[6] == 0U);

    const uint32_t plb_va = 0x02200000U;
    for (uint32_t num_pp = 1U; num_pp <= 4U; num_pp += 3U) {
        uint32_t offs[4] = {0}, counts[4] = {0};
        uint32_t bytes = i9100_mali_pp_stream_size(num_pp, fb.tiled_w, fb.tiled_h, offs);
        assert(bytes > 0U && bytes <= 32768U);
        uint32_t *buf = (uint32_t *)calloc(1U, bytes);
        assert(buf != NULL);
        assert(i9100_mali_build_pp_streams(&fb, num_pp, plb_va, buf, bytes, offs, counts) == I9100_MALI_OK);

        uint8_t seen[50][30];
        memset(seen, 0, sizeof(seen));
        uint32_t total_tiles = 0U;
        for (uint32_t pp = 0U; pp < num_pp; pp++) {
            assert((offs[pp] & 0x1FU) == 0U);
            uint32_t *s = buf + (offs[pp] / 4U);
            assert(counts[pp] >= 4U && (counts[pp] & 3U) == 0U);
            uint32_t ntiles = (counts[pp] / 4U) - 1U;
            for (uint32_t k = 0U; k < ntiles; k++) {
                uint32_t cmd1 = s[k * 4U + 1U];
                uint32_t cmd2 = s[k * 4U + 2U];
                uint32_t cmd3 = s[k * 4U + 3U];
                assert((cmd1 & 0xFF000000U) == 0xB8000000U);
                assert(cmd3 == 0xB0000000U);
                uint32_t tx = cmd1 & 0xFFU;
                uint32_t ty = (cmd1 >> 8) & 0xFFU;
                assert(tx < 30U && ty < 50U);
                assert(seen[ty][tx] == 0U);
                seen[ty][tx] = 1U;
                uint32_t expected_plb = plb_va + ((ty >> 1) * 15U + (tx >> 1)) * 512U;
                uint32_t expected_w2 = 0xE0000002U | ((expected_plb >> 3) & ~0xE0000003U);
                assert(cmd2 == expected_w2);
                total_tiles++;
            }
            assert(s[ntiles * 4U + 0U] == 0U);
            assert(s[ntiles * 4U + 1U] == 0xBC000000U);
        }
        assert(total_tiles == 1500U);
        free(buf);
    }
    printf("[PASS] test_480x800_fullsize_streams (1-PP & 4-PP 1500-tile Hilbert bijection)\n");
}

static void test_dynamic_mmu_and_hw(void)
{
    static uint32_t pd[1024];
    static uint32_t pts[4][1024];
    volatile uint32_t *pt_ptrs[4] = { pts[0], pts[1], pts[2], pts[3] };
    uint32_t pt_pas[4] = { 0x50001000U, 0x50002000U, 0x50003000U, 0x50004000U };

    struct i9100_mali_vm vm;
    assert(i9100_mali_vm_init(&vm, pd, 0x50000000U, pt_ptrs, pt_pas, 4U) == I9100_MALI_OK);

    uint32_t fb_pas[375];
    for (uint32_t i = 0; i < 375U; i++)
        fb_pas[i] = 0x60000000U + (374U - i) * 0x2000U;

    const uint32_t va_start = 0x013FE000U;
    assert(i9100_mali_vm_map_pages(&vm, va_start, fb_pas, 375U, I9100_MALI_VM_RW_UNCACHED) == I9100_MALI_OK);
    assert(vm.total_mapped_pages == 375U);
    assert((pd[4] & 1U) == 1U && (pd[5] & 1U) == 1U);

    assert(i9100_mali_vm_map_pages(&vm, 0x01400000U, fb_pas, 1U, I9100_MALI_VM_RO_UNCACHED) == I9100_MALI_ERR_OVERLAP);
    assert(i9100_mali_vm_translate(&vm, va_start - 4096U, NULL, NULL) == I9100_MALI_ERR_NOT_FOUND);
    assert(i9100_mali_vm_translate(&vm, va_start + 375U * 4096U, NULL, NULL) == I9100_MALI_ERR_NOT_FOUND);

    for (uint32_t i = 0; i < 375U; i++) {
        uint32_t pa = 0U, fl = 0U;
        assert(i9100_mali_vm_translate(&vm, va_start + i * 4096U + 0x123U, &pa, &fl) == I9100_MALI_OK);
        assert(pa == (fb_pas[i] | 0x123U));
        assert(fl == I9100_MALI_VM_RW_UNCACHED);
    }

    assert(i9100_mali_vm_unmap_pages(&vm, va_start, 375U) == I9100_MALI_OK);
    assert(vm.total_mapped_pages == 0U && pd[4] == 0U && pd[5] == 0U);

    struct mock_gpu gpu;
    memset(&gpu, 0, sizeof(gpu));
    gpu.fail_stall_mmu = -1;
    struct i9100_mali_gpu_io io = { &gpu, mock_read, mock_write, mock_delay, mock_barrier };

    assert(i9100_mali_hw_mmu_init_all(&io, 0x50000000U) == I9100_MALI_OK);
    assert(i9100_mali_hw_mmu_switch_all(&io, 0x50000000U) == I9100_MALI_OK);
    assert(gpu.l2_flushes == 1U && gpu.saw_l2_before_mmu == 1);
    assert(gpu.stall_count == 5U && gpu.zap_count == 5U && gpu.unstall_count == 5U);

    gpu.mmu_stat[3] |= I9100_MALI_MMU_STAT_FAULT_ACTIVE;
    gpu.mmu_raw[3] = 1U;
    gpu.mmu_fault_addr[3] = 0xDEADB000U;
    uint32_t addrs[5] = {0};
    assert(i9100_mali_hw_mmu_fault_mask(&io, addrs) == (1U << 3));
    assert(addrs[3] == 0xDEADB000U);
    assert(i9100_mali_hw_mmu_recover_all(&io, 0x5000F000U) == I9100_MALI_OK);
    assert(i9100_mali_hw_mmu_fault_mask(&io, addrs) == 0U);
    assert(gpu.mmu_dte[3] == 0x5000F000U);

    gpu.fail_l2_timeout = 1;
    assert(i9100_mali_hw_mmu_switch_all(&io, 0x50000000U) == I9100_MALI_ERR_L2_TIMEOUT);
    gpu.fail_l2_timeout = 0;
    gpu.fail_stall_mmu = 2;
    assert(i9100_mali_hw_mmu_switch_all(&io, 0x50000000U) == I9100_MALI_ERR_MMU_TIMEOUT);

    printf("[PASS] test_dynamic_mmu_and_hw\n");
}

static void test_bo_fence_and_quarantine(void)
{
    static uint32_t pd[1024];
    static uint32_t pts[2][1024];
    volatile uint32_t *pt_ptrs[2] = { pts[0], pts[1] };
    uint32_t pt_pas[2] = { 0x51001000U, 0x51002000U };

    struct i9100_mali_vm vm;
    assert(i9100_mali_vm_init(&vm, pd, 0x51000000U, pt_ptrs, pt_pas, 2U) == I9100_MALI_OK);

    struct i9100_mali_bo_table tbl;
    i9100_mali_bo_table_init(&tbl);

    uint32_t pas1[2] = { 0x61000000U, 0x61001000U };
    uint32_t pas2[2] = { 0x62000000U, 0x62001000U };
    uint32_t h1 = 0U, h2 = 0U;
    assert(i9100_mali_bo_register(&tbl, &vm, 0x01000000U, pas1, 2U, I9100_MALI_VM_RW_UNCACHED, &h1) == I9100_MALI_OK);
    assert(i9100_mali_bo_register(&tbl, &vm, 0x01010000U, pas2, 2U, I9100_MALI_VM_RO_UNCACHED, &h2) == I9100_MALI_OK);

    uint32_t job_bos[2] = { h1, h2 };
    uint64_t f1 = 0ULL;
    assert(i9100_mali_job_begin(&tbl, job_bos, 2U, &f1) == I9100_MALI_OK);
    assert(f1 == 1ULL);

    int freed_now = -1;
    assert(i9100_mali_bo_release(&tbl, &vm, h1, &freed_now) == I9100_MALI_OK);
    assert(freed_now == 0);
    assert(i9100_mali_vm_translate(&vm, 0x01000000U, NULL, NULL) == I9100_MALI_OK);

    uint32_t freed_cnt = 0U;
    assert(i9100_mali_job_complete(&tbl, &vm, f1, 0, &freed_cnt) == I9100_MALI_OK);
    assert(freed_cnt == 1U && tbl.completed_fence == 1ULL);
    assert(i9100_mali_vm_translate(&vm, 0x01000000U, NULL, NULL) == I9100_MALI_ERR_NOT_FOUND);
    assert(i9100_mali_vm_translate(&vm, 0x01010000U, NULL, NULL) == I9100_MALI_OK);

    uint64_t f2 = 0ULL;
    assert(i9100_mali_job_begin(&tbl, &h2, 1U, &f2) == I9100_MALI_OK);
    assert(i9100_mali_job_complete(&tbl, &vm, f2, 1, &freed_cnt) == I9100_MALI_ERR_QUARANTINED);
    assert(tbl.quarantined == 1U);
    assert(i9100_mali_bo_release(&tbl, &vm, h2, &freed_now) == I9100_MALI_OK);
    assert(freed_now == 0);
    assert(i9100_mali_vm_translate(&vm, 0x01010000U, NULL, NULL) == I9100_MALI_OK);
    assert(i9100_mali_job_begin(&tbl, &h2, 1U, &f2) == I9100_MALI_ERR_QUARANTINED);

    printf("[PASS] test_bo_fence_and_quarantine\n");
}

int main(void)
{
    test_gpu31_16x16_equivalence();
    test_480x800_fullsize_streams();
    test_dynamic_mmu_and_hw();
    test_bo_fence_and_quarantine();
    printf("ALL MALI V2 CORE TESTS PASSED\n");

/* ---- deterministic f32int bit-exact assertions (wave4 Gemini-required) ---- */
{
    static const struct { uint32_t a, b, sum, prod, quot; } vec[] = {
        /* negative handling + opposite-sign cancellation */
        { 0xBF800000u, 0x3F800000u, 0x00000000u, 0xBF800000u, 0xBF800000u }, /* -1+1=0, -1*1=-1, -1/1=-1 */
        { 0xC0200000u, 0x40000000u, 0xBF000000u, 0xC0A00000u, 0xBFA00000u }, /* -2.5+2=-0.5, *-5, /-1.25 */
        /* +-0 cases */
        { 0x00000000u, 0x80000000u, 0x00000000u, 0x80000000u, 0x80000000u }, /* +0+-0=+0; +0*-0=-0; +0/-0->-0 guard */
        { 0x80000000u, 0x80000000u, 0x80000000u, 0x00000000u, 0x00000000u }, /* -0+-0=-0; -0*-0=+0 */
        /* subnormal inputs flush to zero */
        { 0x00000001u, 0x3F800000u, 0x3F800000u, 0x00000000u, 0x00000000u }, /* min-subnormal+1=1; *1->+0; /1->+0 */
        { 0x007FFFFFu, 0x3F000000u, 0x3F000000u, 0x00000000u, 0x00000000u }, /* max-subnormal flushed */
        /* carry + tie-to-even */
        { 0x3F7FFFFFu, 0x3F7FFFFFu, 0x3FFFFFFFu, 0x3F7FFFFEu, 0x3F800000u }, /* 0.99999994+self; ~1/1 */
        { 0x3F800001u, 0x3F800001u, 0x40000001u, 0x3F800002u, 0x3F800000u }, /* 1+ulp arithmetic */
        { 0x4B000000u, 0x4B000000u, 0x4B800000u, 0x56800000u, 0x3F800000u }, /* 8388608 doubling exact */
    };
    int bad = 0;
    for (unsigned i = 0; i < sizeof(vec)/sizeof(vec[0]); i++) {
        if (f32i_add_bits(vec[i].a, vec[i].b) != vec[i].sum) bad |= 1;
        if (f32i_mul_bits(vec[i].a, vec[i].b) != vec[i].prod) bad |= 2;
        if (f32i_div_bits(vec[i].a, vec[i].b) != vec[i].quot) bad |= 4;
    }
    if (bad) { printf("F32INT-DETERMINISTIC-FAIL mask=%d\n", bad); return 1; }
    printf("F32INT-DETERMINISTIC-PASS %u vectors\n", (unsigned)(sizeof(vec)/sizeof(vec[0])));
}

    return 0;
}
