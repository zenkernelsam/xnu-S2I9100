#!/usr/bin/env python3
"""Host unit tests for Wave 35A-1:
1. i9100_expand_canvas_320x534 (SWAR 3:2 bit-exact + 2-Row dirty skip + 534->800 bounds)
2. i9100sandboxdev=1 (op=2/0/5/6 allow + illegal parameter rejection + diag counters)
3. _isClassic 8-byte signature check & 4-byte patch + Calculator/i9100canvas320 native layout
"""
import os, sys, subprocess, tempfile
from pathlib import Path

if os.environ.get("I9100_CPU_CAPPED") != "1":
    os.execvpe(
        "taskset",
        ["taskset", "-c", "0-13", "nice", "-n10", "ionice", "-c2", "-n7", sys.executable, "-B", __file__],
        dict(os.environ, I9100_CPU_CAPPED="1"),
    )

repo = Path(__file__).resolve().parents[1]

test_scaler_code = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "i9100_scaled_frame.h"

static uint32_t oracle_avg_px(uint32_t a, uint32_t b) {
    uint32_t out = 0;
    for (unsigned ch = 0; ch < 4U; ch++) {
        unsigned va = (a >> (ch * 8U)) & 0xffU;
        unsigned vb = (b >> (ch * 8U)) & 0xffU;
        unsigned avg = (va + vb + 1U) >> 1;
        out |= (avg & 0xffU) << (ch * 8U);
    }
    return out;
}

static void oracle_expand_h320(const uint32_t *src, uint32_t *dst) {
    for (unsigned g = 0; g < 160U; g++) {
        uint32_t p0 = src[g * 2U];
        uint32_t p1 = src[g * 2U + 1U];
        dst[g * 3U]      = p0;
        dst[g * 3U + 1U] = oracle_avg_px(p0, p1);
        dst[g * 3U + 2U] = p1;
    }
}

static void oracle_320x534(uint32_t *dst, const uint8_t *src_bytes, uint32_t stride) {
    uint32_t h0[480], h1[480];
    const uint32_t *src = (const uint32_t *)src_bytes;
    uint32_t sw = stride >> 2;
    for (unsigned g = 0; g < 267U; g++) {
        oracle_expand_h320(src + (size_t)(g * 2U) * sw, h0);
        oracle_expand_h320(src + (size_t)(g * 2U + 1U) * sw, h1);
        uint32_t *drow = dst + (size_t)(g * 3U) * 480U;
        memcpy(drow, h0, sizeof(h0));
        if (g < 266U) {
            for (unsigned i = 0; i < 480U; i++) drow[480U + i] = oracle_avg_px(h0[i], h1[i]);
            memcpy(drow + 960U, h1, sizeof(h1));
        } else {
            memcpy(drow + 480U, h1, sizeof(h1));
        }
    }
}

static uint32_t rng = 0x9e3779b9U;
static uint32_t xr(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

int main(void) {
    for (unsigned choice = 0; choice < 2U; choice++) {
        uint32_t stride = choice ? 1312U : 1280U;
        size_t size = (size_t)stride * 533U + 1280U;
        uint32_t *src = calloc(1, size + 128);
        uint32_t *raw_swar = malloc(1536000 + 128);
        uint32_t *raw_ref = malloc(1536000 + 128);
        assert(src && raw_swar && raw_ref);
        uint32_t *dst_swar = raw_swar + 16;
        uint32_t *dst_ref = raw_ref + 16;
        for (unsigned y = 0; y < 534U; y++)
            for (unsigned x = 0; x < 320U; x++)
                src[((size_t)y * stride) / 4 + x] = xr();
        /* Inject extreme channel pairs (0x00, 0x01, 0xfe, 0xff) in row 0 and last row 533 */
        src[0] = 0x0001feffU; src[1] = 0xfffe0100U;
        src[((size_t)533U * stride) / 4 + 318] = 0xffffffffU;
        src[((size_t)533U * stride) / 4 + 319] = 0x00000000U;
        for (unsigned n = 0; n < (1536000 + 128) / 4; n++) raw_swar[n] = raw_ref[n] = 0x5a5a5a5aU;

        i9100_expand_canvas_invalidate();
        assert(i9100_expand_canvas_320x534(dst_swar, (const uint8_t *)src, (uint32_t)size, stride));
        oracle_320x534(dst_ref, (const uint8_t *)src, stride);
        assert(memcmp(dst_swar, dst_ref, 1536000) == 0);
        /* Guard canaries untouched -> 534->800 never writes past row 799 */
        for (unsigned n = 0; n < 16U; n++)
            assert(raw_swar[n] == 0x5a5a5a5aU && raw_swar[16 + 384000 + n] == 0x5a5a5a5aU);

        /* Bounds & alignment rejection */
        assert(!i9100_expand_canvas_320x534(dst_swar, (const uint8_t *)src, (uint32_t)size - 1U, stride));
        assert(!i9100_expand_canvas_320x534(dst_swar, (const uint8_t *)src, (uint32_t)size, 1276U));
        assert(!i9100_expand_canvas_320x534(dst_swar, (const uint8_t *)src + 1, (uint32_t)size, stride));
        assert(!i9100_expand_canvas_320x534(src, (const uint8_t *)src, (uint32_t)size, stride));
        assert(!i9100_expand_canvas_320x534(NULL, (const uint8_t *)src, (uint32_t)size, stride));

        if (choice == 0U) {
            /* 1. Identical frame: 0 drawn, 267 skipped */
            uint32_t d0 = i9100_scaled_dirty_diag[2], s0 = i9100_scaled_dirty_diag[3];
            assert(i9100_expand_canvas_320x534(dst_swar, (const uint8_t *)src, (uint32_t)size, stride));
            assert(i9100_scaled_dirty_diag[2] - d0 == 0U && i9100_scaled_dirty_diag[3] - s0 == 267U);

            /* 2. Mutate middle row 2*50 = 100 -> 1 drawn, 266 skipped */
            src[((size_t)100U * stride) / 4 + 42] ^= 0x00aa5511U;
            d0 = i9100_scaled_dirty_diag[2]; s0 = i9100_scaled_dirty_diag[3];
            assert(i9100_expand_canvas_320x534(dst_swar, (const uint8_t *)src, (uint32_t)size, stride));
            oracle_320x534(dst_ref, (const uint8_t *)src, stride);
            assert(i9100_scaled_dirty_diag[2] - d0 == 1U && i9100_scaled_dirty_diag[3] - s0 == 266U);
            assert(memcmp(dst_swar, dst_ref, 1536000) == 0);

            /* 3. Mutate final pair row 533 (group 266 -> dst rows 798..799) -> 1 drawn, 266 skipped */
            src[((size_t)533U * stride) / 4 + 7] ^= 0x11223344U;
            d0 = i9100_scaled_dirty_diag[2]; s0 = i9100_scaled_dirty_diag[3];
            assert(i9100_expand_canvas_320x534(dst_swar, (const uint8_t *)src, (uint32_t)size, stride));
            oracle_320x534(dst_ref, (const uint8_t *)src, stride);
            assert(i9100_scaled_dirty_diag[2] - d0 == 1U && i9100_scaled_dirty_diag[3] - s0 == 266U);
            assert(memcmp(dst_swar, dst_ref, 1536000) == 0);
            for (unsigned n = 0; n < 16U; n++)
                assert(raw_swar[n] == 0x5a5a5a5aU && raw_swar[16 + 384000 + n] == 0x5a5a5a5aU);

            /* 4. Invalidate forces full 267-group redraw */
            memset(dst_swar, 0x33, 1536000);
            i9100_expand_canvas_invalidate();
            d0 = i9100_scaled_dirty_diag[2]; s0 = i9100_scaled_dirty_diag[3];
            assert(i9100_expand_canvas_320x534(dst_swar, (const uint8_t *)src, (uint32_t)size, stride));
            assert(i9100_scaled_dirty_diag[2] - d0 == 267U && i9100_scaled_dirty_diag[3] - s0 == 0U);
            assert(memcmp(dst_swar, dst_ref, 1536000) == 0);
        }
        free(src); free(raw_swar); free(raw_ref);
    }
    puts("PASS_SCALER_320x534");
    return 0;
}
"""

test_sandbox_classic_code = r"""
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* Mock OSAtomic & PE_parse_boot_argn for i9100_setup_native_layout.h */
typedef uint32_t UInt32;
static int OSCompareAndSwap(UInt32 a, UInt32 b, volatile UInt32 *p) {
    return __sync_bool_compare_and_swap(p, a, b);
}
struct componentname { char *cn_nameptr; int cn_namelen; };
struct nameidata { struct componentname ni_cnd; };
struct image_params {
    char *ip_strings, *ip_endargv, *ip_endenvv, *ip_strendp;
    int ip_envc, ip_argspace, ip_strspace;
    struct nameidata *ip_ndp;
};
static int g_setupnative = 2, g_hidabi = 6, g_uicanvas = 0, g_canvas320 = 1;
static int PE_parse_boot_argn(const char *key, void *dest, int size) {
    assert(size == 4);
    if (!strcmp(key, "i9100setupnative")) { *(int *)dest = g_setupnative; return 1; }
    if (!strcmp(key, "i9100hidabi")) { *(int *)dest = g_hidabi; return 1; }
    if (!strcmp(key, "i9100uicanvas")) { if (!g_uicanvas) return 0; *(int *)dest = g_uicanvas; return 1; }
    if (!strcmp(key, "i9100canvas320")) { if (!g_canvas320) return 0; *(int *)dest = g_canvas320; return 1; }
    return 0;
}

#include "security/i9100_sandbox_development.h"
#include "bsd/dev/arm/i9100_setup_native_layout.h"

struct sb_model {
    uint32_t words[12];
    const char *opname;
    unsigned reads, strings, writes, fail, unterminated;
    uint64_t decision;
};
static int sb_rd(void *c, uint32_t a, void *p, unsigned n) {
    struct sb_model *m = c; m->reads++;
    assert(a == 0x1100 && n == 48);
    if (m->fail == 1) return 14;
    memcpy(p, m->words, n);
    return 0;
}
static int sb_st(void *c, uint32_t a, char *p, unsigned n) {
    struct sb_model *m = c; m->strings++;
    assert(a == 0x1300);
    if (m->fail == 2) return 14;
    if (m->unterminated) { memset(p, 'x', n); return 0; }
    size_t l = strlen(m->opname);
    if (l >= n) return 63;
    memcpy(p, m->opname, l + 1);
    return 0;
}
static int sb_wr(void *c, uint32_t a, const void *p, unsigned n) {
    struct sb_model *m = c; m->writes++;
    assert(a == 0x1200 && n == 8);
    if (m->fail == 3) return 14;
    memcpy(&m->decision, p, 8);
    return 0;
}
static struct sb_model sb_base(void) {
    struct sb_model m = {0};
    m.words[0] = 0x1200; m.words[2] = 99; m.words[4] = 0x1300;
    m.words[6] = 1; m.words[8] = 0x1400; m.words[10] = 1;
    m.opname = "mach-lookup";
    m.decision = 0xdeadbeefcafebabeULL;
    return m;
}

struct classic_mem {
    uint8_t bytes[8];
    unsigned writes;
    int fail_read, fail_write;
};
static int cl_rd(void *c, uint32_t site, void *out, unsigned n) {
    struct classic_mem *m = c;
    assert(site == 0x32f427dcU + 0x10000U && n == 8U);
    if (m->fail_read) return -1;
    memcpy(out, m->bytes, 8);
    return 0;
}
static int cl_wr4(void *c, uint32_t site, const void *in) {
    struct classic_mem *m = c;
    assert(site == 0x32f427dcU + 0x10000U);
    if (m->fail_write) return -1;
    memcpy(m->bytes, in, 4);
    m->writes++;
    return 0;
}

static void test_sandbox(void) {
    volatile struct i9100_sandbox_dev_diag_t diag = {0};
    struct sb_model m = sb_base();
    struct i9100_assets_query_io io = {&m, sb_rd, sb_st, sb_wr};

    /* Default OFF (enabled=0) -> untouched */
    assert(i9100_sandbox_development("Sandbox", 2, 0, 0, 103, 42, 0x1100, &io, &diag) == 103);
    assert(diag.enabled == 0 && m.writes == 0);
    /* Providers != 0 -> untouched */
    assert(i9100_sandbox_development("Sandbox", 2, 1, 1, 103, 42, 0x1100, &io, &diag) == 103);
    assert(diag.enabled == 0 && m.writes == 0);
    /* Non-Sandbox policy -> untouched */
    assert(i9100_sandbox_development("Other", 2, 0, 1, 103, 42, 0x1100, &io, &diag) == 103);
    assert(diag.enabled == 0 && m.writes == 0);

    /* op=2 allowed for arbitrary operation & filter=0/1/2 */
    const char *ops[] = {"file-read-data", "file-write-data", "mach-lookup"};
    for (unsigned i = 0; i < 3U; i++) {
        m = sb_base(); m.opname = ops[i]; m.words[6] = i; m.words[8] = (i == 0) ? 0U : 0x1400U;
        assert(i9100_sandbox_development("Sandbox", 2, 0, 1, 103, 42, 0x1100, &io, &diag) == 0);
        assert(m.writes == 1 && m.decision == 0ULL);
    }
    assert(diag.enabled == 1 && diag.op2_allowed == 3 && diag.other_allowed == 0 && diag.rejected == 0);

    /* op=0, 5, 6 allowed */
    assert(i9100_sandbox_development("Sandbox", 0, 0, 1, 103, 42, 0, &io, &diag) == 0);
    assert(i9100_sandbox_development("Sandbox", 5, 0, 1, 103, 42, 0, &io, &diag) == 0);
    assert(i9100_sandbox_development("Sandbox", 6, 0, 1, 103, 42, 0, &io, &diag) == 0);
    assert(diag.other_allowed == 3 && diag.rejected == 0);

    /* Unsupported ops -> rejected */
    int bad_ops[] = {1, 3, 4, 7, -1};
    for (unsigned i = 0; i < 5U; i++) {
        assert(i9100_sandbox_development("Sandbox", bad_ops[i], 0, 1, 103, 42, 0x1100, &io, &diag) == 103);
    }
    assert(diag.rejected == 5);

    /* Illegal op=2 parameters -> rejected, zero writes */
    for (unsigned k = 0; k < 6U; k++) {
        m = sb_base(); m.words[k * 2U + 1U] = 1U;
        assert(i9100_sandbox_development("Sandbox", 2, 0, 1, 103, 42, 0x1100, &io, &diag) == 103);
        assert(m.writes == 0);
    }
    m = sb_base(); m.words[0] = 0x3ffffff9U;
    assert(i9100_sandbox_development("Sandbox", 2, 0, 1, 103, 42, 0x1100, &io, &diag) == 103 && m.writes == 0);
    m = sb_base(); m.words[4] = 0x100U;
    assert(i9100_sandbox_development("Sandbox", 2, 0, 1, 103, 42, 0x1100, &io, &diag) == 103 && m.writes == 0);
    m = sb_base(); m.words[8] = 0x40000000U;
    assert(i9100_sandbox_development("Sandbox", 2, 0, 1, 103, 42, 0x1100, &io, &diag) == 103 && m.writes == 0);
    m = sb_base(); m.unterminated = 1;
    assert(i9100_sandbox_development("Sandbox", 2, 0, 1, 103, 42, 0x1100, &io, &diag) == 103 && m.writes == 0);
    m = sb_base(); m.opname = "";
    assert(i9100_sandbox_development("Sandbox", 2, 0, 1, 103, 42, 0x1100, &io, &diag) == 103 && m.writes == 0);
    m = sb_base(); m.fail = 1;
    assert(i9100_sandbox_development("Sandbox", 2, 0, 1, 103, 42, 0x1100, &io, &diag) == 103 && m.writes == 0);
    m = sb_base(); m.fail = 3;
    assert(i9100_sandbox_development("Sandbox", 2, 0, 1, 103, 42, 0x1100, &io, &diag) == 14 && m.decision == 0xdeadbeefcafebabeULL);
    assert(i9100_sandbox_development("Sandbox", 2, 0, 1, 103, 42, 0x100U, &io, &diag) == 103);
    assert(diag.rejected == 19);
    /* Verify legacy i9100assetsdev helper remains intact and gated */
    assert(i9100_assets_query_development("assetsd", "Sandbox", 2, 0, 0, 103, 42, 0x1100, &io) == 103);
}

static void test_classic_patch_and_layout(void) {
    const uint32_t site = 0x32f427dcU + 0x10000U;
    struct classic_mem cm = {{0x4d,0xf2,0xec,0x31,0xc0,0xf2,0x8a,0x61}, 0, 0, 0};
    struct i9100_classic_patch_io io = {&cm, cl_rd, cl_wr4};

    /* 1. Exact original UIKit signature -> patched to movs r0, #0; bx lr (0x2000 0x4770) */
    assert(i9100_classic_patch_verify_and_apply(site, &io) == 1);
    assert(cm.writes == 1);
    assert(cm.bytes[0] == 0x00 && cm.bytes[1] == 0x20 && cm.bytes[2] == 0x70 && cm.bytes[3] == 0x47);
    assert(cm.bytes[4] == 0xc0 && cm.bytes[5] == 0xf2 && cm.bytes[6] == 0x8a && cm.bytes[7] == 0x61);

    /* 2. Already patched -> idempotent return 2, zero extra writes */
    assert(i9100_classic_patch_verify_and_apply(site, &io) == 2);
    assert(cm.writes == 1);

    /* 3. Signature mismatch on any of the 8 bytes -> return -1, zero writes */
    for (unsigned b = 0; b < 8U; b++) {
        struct classic_mem bad = {{0x4d,0xf2,0xec,0x31,0xc0,0xf2,0x8a,0x61}, 0, 0, 0};
        bad.bytes[b] ^= 0x01;
        struct i9100_classic_patch_io bio = {&bad, cl_rd, cl_wr4};
        assert(i9100_classic_patch_verify_and_apply(site, &bio) == -1);
        assert(bad.writes == 0);
    }

    /* 4. Unaligned site or IO error -> return -2, zero writes */
    struct classic_mem err = {{0x4d,0xf2,0xec,0x31,0xc0,0xf2,0x8a,0x61}, 0, 1, 0};
    struct i9100_classic_patch_io eio = {&err, cl_rd, cl_wr4};
    assert(i9100_classic_patch_verify_and_apply(site | 1U, &eio) == -2);
    assert(i9100_classic_patch_verify_and_apply(site, &eio) == -2 && err.writes == 0);

    /* 5. Calculator allowed in i9100setupnative=2 under i9100canvas320=1; SpringBoard/backboardd excluded */
    static const uint8_t any_uuid[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    const char *in_env = "HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0";
    const char *out_env = "HOME=/var/mobile\0CLASSIC=0\0PATH=/bin\0";
    size_t len = sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0") - 1;
    char ws[128];
    struct nameidata nd;
    struct image_params ip = {ws, ws, ws + len, ws + len, 3, 0, 0, &nd};

    g_setupnative = 2; g_hidabi = 6; g_uicanvas = 0; g_canvas320 = 1;
    memcpy(ws, in_env, len);
    nd.ni_cnd.cn_nameptr = (char *)"Stocks"; nd.ni_cnd.cn_namelen = 6;
    i9100_setup_native_layout(&ip, any_uuid, 4);
    assert(memcmp(ws, out_env, len) == 0);

    /* Wave 125B: Calculator uses hardcoded 320pt keypad and is denylisted back to Classic. */
    memcpy(ws, in_env, len);
    nd.ni_cnd.cn_nameptr = (char *)"Calculator"; nd.ni_cnd.cn_namelen = 10;
    i9100_setup_native_layout(&ip, any_uuid, 4);
    assert(memcmp(ws, in_env, len) == 0);

    memcpy(ws, in_env, len);
    nd.ni_cnd.cn_nameptr = (char *)"SpringBoard"; nd.ni_cnd.cn_namelen = 11;
    i9100_setup_native_layout(&ip, any_uuid, 4);
    assert(memcmp(ws, in_env, len) == 0);

    memcpy(ws, in_env, len);
    nd.ni_cnd.cn_nameptr = (char *)"backboardd"; nd.ni_cnd.cn_namelen = 10;
    i9100_setup_native_layout(&ip, any_uuid, 4);
    assert(memcmp(ws, in_env, len) == 0);
}

int main(void) {
    test_sandbox();
    test_classic_patch_and_layout();
    puts("PASS_SANDBOX_AND_CLASSIC");
    return 0;
}
"""

with tempfile.TemporaryDirectory(prefix="wave35a_test_") as td:
    tdp = Path(td)
    (tdp / "include/libkern").mkdir(parents=True)
    (tdp / "include/libkern/OSAtomic.h").write_text("/* host mock */\n")

    s_src = tdp / "test_scaler.c"
    s_bin = tdp / "test_scaler"
    s_src.write_text(test_scaler_code)
    subprocess.run([
        "clang", "-O2", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
        "-I" + str(repo / "pexpert/arm"),
        str(s_src), str(repo / "pexpert/arm/i9100_scaled_frame_fast.c"),
        "-o", str(s_bin),
    ], check=True)
    r1 = subprocess.run(["setarch", "-R", str(s_bin)], capture_output=True, text=True, check=True)
    print(r1.stdout.strip())

    sc_src = tdp / "test_sandbox_classic.c"
    sc_bin = tdp / "test_sandbox_classic"
    sc_src.write_text(test_sandbox_classic_code)
    subprocess.run([
        "clang", "-O1", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
        "-I" + str(tdp / "include"), "-I" + str(repo),
        str(sc_src), "-o", str(sc_bin),
    ], check=True)
    r2 = subprocess.run(["setarch", "-R", str(sc_bin)], capture_output=True, text=True, check=True)
    print(r2.stdout.strip())

print("PASS Wave 35A-1 host tests: 320x534 SWAR 3:2 bit-exact + 2-Row dirty skip + 534->800 bounds + i9100sandboxdev=1 + _isClassic sig/patch")
