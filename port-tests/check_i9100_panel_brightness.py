#!/usr/bin/env python3
"""Host ASan/UBSan unit test for Wave 127A LD9040 hardware brightness driver."""
import os, sys, subprocess, tempfile
from pathlib import Path

if os.environ.get("I9100_CPU_CAPPED") != "1":
    os.execvpe(
        "taskset",
        ["taskset", "-c", "0-13", "nice", "-n10", "ionice", "-c2", "-n7", sys.executable, "-B", __file__],
        dict(os.environ, I9100_CPU_CAPPED="1"),
    )

REPO = Path(__file__).resolve().parents[1]

TEST_C = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "i9100_panel_spi.h"
#include "i9100_panel_brightness.h"

struct mock_spi {
    uint8_t id[3];
    uint8_t mode;
    int flip_second_id;
    int fail_after;
    unsigned read_calls;
    unsigned word_calls;
    unsigned words[64];
};

static int m_read_byte(void *cookie, unsigned cmd, uint8_t *out)
{
    struct mock_spi *m = (struct mock_spi *)cookie;
    m->read_calls++;
    if (cmd >= 0xdaU && cmd <= 0xdcU) {
        uint8_t v = m->id[cmd - 0xdaU];
        if (m->flip_second_id && (m->read_calls % 2U) == 0U) v ^= 1U;
        *out = v;
        return 1;
    }
    if (cmd == 0x0aU) { *out = m->mode; return 1; }
    return 0;
}

static int m_word(void *cookie, unsigned w)
{
    struct mock_spi *m = (struct mock_spi *)cookie;
    if (m->fail_after >= 0 && (int)m->word_calls >= m->fail_after) return 0;
    if (m->word_calls < 64U) m->words[m->word_calls] = w;
    m->word_calls++;
    return 1;
}

struct mock_gpio {
    uint32_t regs[0x200 / 4];
    unsigned lock_depth;
    unsigned lock_ops;
};

static uint32_t g_rd(void *c, unsigned off) { return ((struct mock_gpio *)c)->regs[off / 4]; }
static void g_wr(void *c, unsigned off, uint32_t v) { ((struct mock_gpio *)c)->regs[off / 4] = v; }
static void g_delay(void *c, unsigned us) { (void)c; (void)us; }
static unsigned g_enter(void *c) {
    struct mock_gpio *g = (struct mock_gpio *)c;
    assert(g->lock_depth == 0U);
    g->lock_depth = 1U;
    g->lock_ops++;
    return 1U;
}
static void g_leave(void *c, unsigned prev) {
    struct mock_gpio *g = (struct mock_gpio *)c;
    assert(g->lock_depth == 1U && prev == 1U);
    g->lock_depth = 0U;
}

int main(void)
{
    /* 1. Monotonic brightness->bl mapping across all 256 inputs */
    uint32_t prev_bl = 0U;
    for (uint32_t b = 0U; b <= 255U; b++) {
        uint32_t bl = i9100_panel_brightness_to_bl(b);
        assert(bl < I9100_PANEL_BL_LEVELS);
        assert(bl >= prev_bl);
        prev_bl = bl;
    }
    assert(i9100_panel_brightness_to_bl(0U) == 0U);
    assert(i9100_panel_brightness_to_bl(255U) == 20U);
    assert(i9100_panel_brightness_to_bl(999U) == 20U);

    /* 2. SM2_A1 probe + exact 31-word SPI sequence + duplicate skip */
    {
        struct mock_spi m = {{0xa2U, 0x12U, 0x11U}, 0x9cU, 0, -1, 0, 0, {0}};
        struct i9100_panel_brightness bl;
        memset(&bl, 0, sizeof(bl));
        bl.io = (struct i9100_panel_brightness_io){&m, m_read_byte, m_word};
        assert(i9100_panel_brightness_apply(&bl, 160U, 0) == 1);
        assert(bl.qualified == 1U && bl.panel_type == I9100_PANEL_TYPE_SM2_A1);
        assert(bl.current_bl == 10U && bl.current_brightness == 160U && bl.writes == 1U && bl.errors == 0U);
        assert(m.word_calls == 33U);
        assert(m.words[0] == 0x0f0U && m.words[1] == 0x15aU && m.words[2] == 0x15aU);
        assert(m.words[3] == 0x0f9U);
        for (unsigned i = 0U; i < 21U; i++)
            assert(m.words[4U + i] == (0x100U | i9100_ld9040_gamma_sm2_a1[10][i]));
        assert(m.words[25] == 0x0fbU && m.words[26] == 0x102U && m.words[27] == 0x15aU);
        assert(m.words[28] == 0x0b2U);
        for (unsigned i = 0U; i < 4U; i++) assert(m.words[29U + i] == 0x11fU);
    }

    /* 3. M2 + SM2_A2 panel type selection */
    {
        struct mock_spi m = {{0xa1U, 0x12U, 0x05U}, 0x9cU, 0, -1, 0, 0, {0}};
        struct i9100_panel_brightness bl;
        memset(&bl, 0, sizeof(bl));
        bl.io = (struct i9100_panel_brightness_io){&m, m_read_byte, m_word};
        assert(i9100_panel_brightness_apply(&bl, 255U, 0) == 1);
        assert(bl.panel_type == I9100_PANEL_TYPE_M2 && bl.current_bl == 20U);
        /* 3 + 1 + 21 + 3 + 1 + 4 = 33 words! */
        assert(m.word_calls == 33U);
        assert(m.words[28] == 0x0b2U && m.words[29] == 0x110U && m.words[32] == 0x110U);
        /* Duplicate bl skips SPI write */
        assert(i9100_panel_brightness_apply(&bl, 255U, 0) == 1);
        assert(m.word_calls == 33U && bl.writes == 1U);
        /* Force re-writes */
        assert(i9100_panel_brightness_apply(&bl, 255U, 1) == 1);
        assert(m.word_calls == 66U && bl.writes == 2U);
    }

    /* 4. SM2_A2 selection */
    {
        struct mock_spi m = {{0xa2U, 0x12U, 0x24U}, 0x9cU, 0, -1, 0, 0, {0}};
        struct i9100_panel_brightness bl;
        memset(&bl, 0, sizeof(bl));
        bl.io = (struct i9100_panel_brightness_io){&m, m_read_byte, m_word};
        assert(i9100_panel_brightness_apply(&bl, 30U, 0) == 1);
        assert(bl.panel_type == I9100_PANEL_TYPE_SM2_A2 && bl.current_bl == 0U);
        assert(m.words[4] == (0x100U | i9100_ld9040_gamma_sm2_a2[0][0]));
        assert(m.words[29] == 0x123U);
    }

    /* 5. Invalid ID and unstable double-read rejected */
    {
        struct mock_spi bad1 = {{0xffU, 0xffU, 0xffU}, 0x9cU, 0, -1, 0, 0, {0}};
        struct i9100_panel_brightness bl;
        memset(&bl, 0, sizeof(bl));
        bl.io = (struct i9100_panel_brightness_io){&bad1, m_read_byte, m_word};
        assert(i9100_panel_brightness_apply(&bl, 128U, 0) == 0);
        assert(bl.qualified == 0U && bad1.word_calls == 0U && bl.errors == 1U);

        struct mock_spi bad2 = {{0xa2U, 0x12U, 0x11U}, 0x9cU, 1, -1, 0, 0, {0}};
        memset(&bl, 0, sizeof(bl));
        bl.io = (struct i9100_panel_brightness_io){&bad2, m_read_byte, m_word};
        assert(i9100_panel_brightness_apply(&bl, 128U, 0) == 0);
        assert(bl.qualified == 0U && bad2.word_calls == 0U && bl.errors == 1U);
    }

    /* 6. Real i9100_panel_spi_word preserves unrelated GPY4[0:1] fuel-gauge & GPY4[5] reset */
    {
        struct mock_gpio g;
        memset(&g, 0, sizeof(g));
        g.regs[0x180 / 4] = (1U << 4) | (1U << 12) | (0x5U << 0); /* GPY3.1/3 out, GPY3.0 preserved */
        g.regs[0x184 / 4] = (1U << 0) | (1U << 1);
        g.regs[0x1a0 / 4] = (1U << 12) | (0x21U); /* GPY4.3 out, GPY4.0/1 fuel gauge preserved */
        g.regs[0x1a4 / 4] = (1U << 3) | (1U << 5) | (1U << 0); /* CS=1, RST=1, FG_SDA=1 */
        struct i9100_panel_spi spi;
        memset(&spi, 0, sizeof(spi));
        spi.io = (struct i9100_panel_spi_io){&g, g_rd, g_wr, g_delay, g_enter, g_leave};
        uint8_t dummy = 0U;
        assert(i9100_panel_spi_word(&spi, 0x0f0U) == 1);
        assert(i9100_panel_spi_word(&spi, 0x15aU) == 1);
        assert(i9100_panel_spi_read_byte(&spi, 0xdaU, &dummy) == 1);
        assert(g.lock_ops == 3U && g.lock_depth == 0U);
        assert((g.regs[0x1a0 / 4] & 0xffU) == 0x21U);
        assert((g.regs[0x1a4 / 4] & ((1U << 5) | (1U << 0))) == ((1U << 5) | (1U << 0)));
        assert((g.regs[0x180 / 4] & 0xfU) == 0x5U);
        assert((g.regs[0x184 / 4] & 1U) == 1U);
    }

    puts("PASS i9100_panel_brightness: 6/6 cases (256-level monotonic LUT, SM2_A1/SM2_A2/M2 exact 33-word SPI, invalid-ID reject, GPY4 pin preservation)");
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="panel-bl-test-") as td:
    td_p = Path(td)
    src = td_p / "test_panel_bl.c"
    exe = td_p / "test_panel_bl"
    src.write_text(TEST_C, encoding="utf-8")
    subprocess.run(
        [
            "clang", "-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            f"-I{REPO / 'pexpert/arm'}", str(src), "-o", str(exe),
        ],
        check=True,
    )
    subprocess.run([str(exe)], check=True)
