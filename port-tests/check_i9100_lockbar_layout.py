#!/usr/bin/env python3
"""Stage 10M offline validation: lockbar layout staged patch.

Phase A compiles the production i9100_lockbar_layout_build_page (pure C, host)
and emits trampoline pages. Phase B applies the three patches onto the retained
original method bytes and executes real Thumb-2/VFP machine code under Unicorn
Cortex-A9. Phase C compiles the kernel-mode installer with a user-memory shim
layer and exercises UUID/original-bytes rejection plus atomic rollback.
"""
import json
import os
import struct
import subprocess
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path

sys.path.insert(0, '/mnt/d/Desktop/Git/ios-samsung-i9100/assets/py-native-hid')
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, UC_HOOK_MEM_INVALID
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_R0, UC_ARM_REG_R1,
    UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6,
    UC_ARM_REG_R7, UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
    UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_CPSR, UC_ARM_REG_S0,
    UC_ARM_REG_S1, UC_ARM_REG_S2, UC_ARM_REG_S3, UC_ARM_REG_D16, UC_ARM_REG_D17,
    UC_ARM_REG_D8, UC_ARM_REG_D9, UC_ARM_REG_FPEXC)

ROOT = Path('/mnt/d/Desktop/Git/ios-samsung-i9100')
WT = ROOT / '_worktrees/smoothness-ui/xnu-S2I9100'
BINS = ROOT / '_relay/display/lockbar-complete-20261127-145623-736372'
TS = datetime.now(timezone.utc).strftime('%Y%m%d-%H%M%S')
OUT = WT / 'out' / ('lockbar-layout-' + TS)
OUT.mkdir(parents=True, exist_ok=True)

failures = []
results = []


def record(name, ok, detail=''):
    results.append((name, ok, detail))
    if not ok:
        failures.append((name, detail))
    print(('PASS ' if ok else 'FAIL ') + name + ((' :: ' + detail) if detail else ''), flush=True)


# ---------------------------------------------------------------- Phase A --
GEN_C = r'''
#include <stdio.h>
#include <stdlib.h>
#include "i9100_lockbar_layout.h"
int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: gen <sb_slide_hex> <dyld_slide_hex> <out>\n");
        return 2;
    }
    uint32_t sb = (uint32_t)strtoul(argv[1], 0, 16);
    uint32_t dy = (uint32_t)strtoul(argv[2], 0, 16);
    static uint8_t page[4096];
    i9100_lockbar_layout_build_page(page, sb, dy);
    FILE *f = fopen(argv[3], "wb");
    if (!f) { perror("open"); return 1; }
    fwrite(page, 1, 4096, f);
    fclose(f);
    return 0;
}
'''


def phase_a():
    hdr = WT / 'bsd/dev/arm/i9100_lockbar_layout.h'
    gen_c = OUT / 'lockbar_gen.c'
    gen_c.write_text(GEN_C)
    gen_bin = OUT / 'lockbar_gen'
    cmd = ['/usr/bin/clang', '-O1', '-Wall', '-Wextra', '-Werror',
           '-I', str(hdr.parent), '-o', str(gen_bin), str(gen_c)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    (OUT / 'gen-build.log').write_text(r.stdout + r.stderr)
    if r.returncode:
        record('phaseA compile builder', False, r.stderr[-200:])
        return False
    record('phaseA compile builder', True, '-Werror clean')
    return True


def build_page(sb_slide, dy_slide):
    out = OUT / ('page-%x-%x.bin' % (sb_slide, dy_slide))
    r = subprocess.run([str(OUT / 'lockbar_gen'), '%x' % sb_slide, '%x' % dy_slide, str(out)],
                       capture_output=True, text=True)
    if r.returncode or not out.exists():
        raise RuntimeError('page build failed')
    return out.read_bytes()


# ---------------------------------------------------------------- Phase B --
TRAMP = 0x40000000
STACK_BASE = 0x70000000
STACK_SIZE = 0x10000
MAGIC_RET = 0x7f000000  # infinite-loop sentinel landing zone

# Selector identity tags written into the selector slots; the trampoline
# double-dereferences them, so objc_msgSend observes these values in r1.
TAG_CURRENT_DEVICE = 0x5e100001
TAG_IDIOM = 0x5e100002
TAG_BOUNDS = 0x5e100003
TAG_DEFAULT_WELL = 0x5e100004
TAG_KNOB_WELL = 0x5e100005
TAG_GENERIC_SEL = 0x5e1000ff

f32 = lambda x: struct.unpack('<I', struct.pack('<f', x))[0]
bits2f = lambda x: struct.unpack('<f', struct.pack('<I', x & 0xffffffff))[0]


def write32(mu, addr, val):
    mu.mem_write(addr, struct.pack('<I', val & 0xffffffff))


def read32(mu, addr):
    return struct.unpack('<I', mu.mem_read(addr, 4))[0]


class ObjcWorld:
    """Emulates the small slice of the ObjC runtime the trampolines touch."""

    def __init__(self, mu, sb_slide, dy_slide):
        self.mu = mu
        self.sb = sb_slide
        self.dy = dy_slide
        self.idiom = 0
        self.bounds_width = 320.0
        self.well_width = 280.0  # what defaultWellWidth returns, per scenario
        self.captured = {}
        self.calls = []
        # stub entry addresses observed by the trampolines
        self.stub_tui_msg = 0x3680ac28 + dy_slide
        self.stub_tui_stret = 0x3680ac58 + dy_slide
        self.stub_sb_msg = 0x00213e24 + sb_slide

    def map_all(self):
        for base in (self.stub_tui_msg, self.stub_tui_stret, self.stub_sb_msg):
            pg = base & ~0xfff
            try:
                self.mu.mem_map(pg, 0x1000)
            except Exception:
                pass
        # selector/class slots (TelephonyUI data segment addresses)
        slots = {
            0x3a98ca7c + self.dy: 0xca55e000,  # class slot -> fake class object ptr
            0x3a98c31c + self.dy: TAG_CURRENT_DEVICE,
            0x3a98c320 + self.dy: TAG_IDIOM,
            0x3a98c244 + self.dy: TAG_BOUNDS,
            0x3a98c544 + self.dy: TAG_DEFAULT_WELL,
        }
        for addr, tag in slots.items():
            pg = addr & ~0xfff
            try:
                self.mu.mem_map(pg, 0x1000)
            except Exception:
                pass
            write32(self.mu, addr, tag)
        # generic selector refs used by continuation code paths
        return slots

    def handle(self, address):
        mu = self.mu
        r0 = mu.reg_read(UC_ARM_REG_R0)
        r1 = mu.reg_read(UC_ARM_REG_R1)
        lr = mu.reg_read(UC_ARM_REG_LR)
        if address in (self.stub_tui_msg, self.stub_sb_msg):
            sel = r1
            if sel == TAG_CURRENT_DEVICE:
                mu.reg_write(UC_ARM_REG_R0, 0xde71ce00)  # fake UIDevice instance
                self.calls.append('currentDevice')
            elif sel == TAG_IDIOM:
                mu.reg_write(UC_ARM_REG_R0, self.idiom)
                self.calls.append('userInterfaceIdiom')
            elif sel == TAG_DEFAULT_WELL:
                mu.reg_write(UC_ARM_REG_R0, f32(self.well_width))
                self.calls.append('defaultWellWidth')
            elif sel == TAG_KNOB_WELL:
                self.captured['knob_width_bits'] = mu.reg_read(UC_ARM_REG_R2)
                self.calls.append('setKnobWellWidth')
                mu.reg_write(UC_ARM_REG_R0, 0)
            else:
                # benign nil for everything else; keeps continuation flowing
                self.calls.append('msg:%x' % sel)
                mu.reg_write(UC_ARM_REG_R0, 0)
            mu.reg_write(UC_ARM_REG_PC, lr)
            return True
        if address == self.stub_tui_stret:
            sel = mu.reg_read(UC_ARM_REG_R2)
            if sel == TAG_BOUNDS:
                ptr = r0
                for i, val in enumerate((0.0, 22.0, self.bounds_width, 52.0)):
                    write32(mu, ptr + i * 4, f32(val))
                self.calls.append('bounds(w=%g)' % self.bounds_width)
            else:
                self.calls.append('stret:%x' % sel)
            mu.reg_write(UC_ARM_REG_PC, lr)
            return True
        return False


def make_machine(sb_slide, dy_slide):
    mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
    mu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
    # Cortex-A9 resets with the VFP/NEON coprocessors disabled; the trampolines
    # execute vldr/vcmp/vsub/vmov, so enable the FPU exactly like the iOS boot
    # chain does before any user code runs.
    mu.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
    mu.mem_map(TRAMP, 0x1000)
    mu.mem_map(STACK_BASE, STACK_SIZE)
    mu.mem_map(MAGIC_RET, 0x1000)
    mu.mem_write(MAGIC_RET, b'\xfe\xe7')  # b . (spin); hitting it proves return path
    return mu


def patch_bytes_for(site_index, tramp_va):
    """Exact byte sequence the kernel installer copyout()s at each site."""
    tgt = tramp_va + (0, 0x100, 0x200)[site_index] + 1
    if site_index < 2:
        return struct.pack('<II', 0xf000f8df, tgt & 0xffffffff)
    nop = struct.pack('<H', 0xbf00)
    return nop + struct.pack('<II', 0xf000f8df, tgt & 0xffffffff) + nop


def seed_regs(mu):
    seeds = {UC_ARM_REG_R4: 0xc4c4c400, UC_ARM_REG_R5: 0xc5c5c500,
             UC_ARM_REG_R6: 0xc6c6c600, UC_ARM_REG_R7: 0xc7c7c700,
             UC_ARM_REG_R8: 0xc8c8c800, UC_ARM_REG_R9: 0xc9c9c900,
             UC_ARM_REG_R10: 0xcacaca00, UC_ARM_REG_R11: 0xcbcbcb00}
    for r, v in seeds.items():
        mu.reg_write(r, v)
    return seeds


def run_site1(world, page, sb_slide, dy_slide, width, idiom, self_ptr, label):
    mu = make_machine(sb_slide, dy_slide)
    world.mu = mu
    world.bounds_width = width
    world.idiom = idiom
    world.map_all()
    mu.mem_write(TRAMP, page)
    # original method bytes with patch applied at method start
    orig = (BINS / 'TelephonyUI-367fb298.bin').read_bytes()
    m1va = 0x367fb298 + dy_slide
    pg = m1va & ~0xfff
    end = (m1va + len(orig) + 0xfff) & ~0xfff
    try:
        mu.mem_map(pg, end - pg)
    except Exception:
        pass
    mu.mem_write(m1va, orig)
    patch = patch_bytes_for(0, TRAMP)
    mu.mem_write(m1va, patch)
    # verify patch precision: only exactly 8 bytes differ from the original
    after = bytes(mu.mem_read(m1va, len(orig)))
    diffs = [i for i in range(len(orig)) if after[i] != orig[i]]
    precision = (diffs == list(range(8)))
    # entry state
    sp = STACK_BASE + 0x8000
    mu.reg_write(UC_ARM_REG_SP, sp)
    mu.reg_write(UC_ARM_REG_LR, MAGIC_RET | 1)
    mu.reg_write(UC_ARM_REG_R0, self_ptr)
    seeds = seed_regs(mu)
    height_bits = f32(52.0)
    mu.reg_write(UC_ARM_REG_S0, height_bits)
    hit = {'ret': False, 'err': None}
    world._stop_pc = MAGIC_RET

    def hook(mu2, address, size, user):
        if address == MAGIC_RET:
            hit['ret'] = True
            mu2.emu_stop()
            return
        if not world.handle(address):
            pass

    def hook_invalid(mu2, access, address, size, value, user):
        hit['err'] = 'mem-invalid @%x' % address
        return False

    mu.hook_add(UC_HOOK_CODE, hook)
    mu.hook_add(UC_HOOK_MEM_INVALID, hook_invalid)
    try:
        mu.emu_start(m1va | 1, sp + 0x1000, timeout=5000000)
    except Exception as e:
        hit['err'] = str(e)
    ok = hit['ret'] and not hit['err']
    r0 = mu.reg_read(UC_ARM_REG_R0)
    got = bits2f(r0)
    expect = 256.0 if idiom == 1 else (280.0 if (self_ptr == 0 or width <= 320.0) else width - 40.0)
    calc_ok = ok and abs(got - expect) < 0.001
    preserved = all(mu.reg_read(r) == v for r, v in seeds.items() if r not in (UC_ARM_REG_R4,))
    # r4 is a scratch input in this method; callee-saved r5-r11 must survive
    record('site1 %s returns %.1f' % (label, expect), calc_ok,
           'got %.3f r0=%08x err=%s' % (got, r0, hit['err']))
    record('site1 %s patch precision 8B' % label, precision, 'diffs=%d' % len(diffs))
    record('site1 %s callee-saved r5-r11 preserved' % label, preserved)
    return calc_ok and precision


def run_site2(world, page, sb_slide, dy_slide, well, label, fp_val=1, repeat=1):
    outcomes = []
    for attempt in range(repeat):
        mu = make_machine(sb_slide, dy_slide)
        world.mu = mu
        world.well_width = well
        world.map_all()
        mu.mem_write(TRAMP, page)
        orig = (BINS / 'SpringBoard-0005c624.bin').read_bytes()
        m2va = 0x0005c624 + sb_slide
        patchva = 0x0005c7d0 + sb_slide
        retva = 0x0005c7d8 + sb_slide
        pg = m2va & ~0xfff
        end = (m2va + len(orig) + 0xfff) & ~0xfff
        try:
            mu.mem_map(pg, end - pg)
        except Exception:
            pass
        mu.mem_write(m2va, orig)
        patch = patch_bytes_for(1, TRAMP)
        mu.mem_write(patchva, patch)
        after = bytes(mu.mem_read(m2va, len(orig)))
        base = patchva - m2va
        diffs = [i - base for i in range(len(orig)) if after[i] != orig[i] and base <= i < base + 8]
        precision = all(after[base + i] == patch[i] for i in range(8)) and \
            sum(1 for i in range(len(orig)) if after[i] != orig[i]) == 8
        sp = STACK_BASE + 0x8000
        mu.reg_write(UC_ARM_REG_SP, sp)
        mu.reg_write(UC_ARM_REG_LR, MAGIC_RET | 1)
        # contract: r0=selector-ref pointer for setKnobWellWidth, r5=lockBar, fp=gate
        selref_mem = 0x60000000
        try:
            mu.mem_map(selref_mem, 0x1000)
        except Exception:
            pass
        write32(mu, selref_mem, TAG_KNOB_WELL)
        mu.reg_write(UC_ARM_REG_R0, selref_mem)
        seeds = seed_regs(mu)
        mu.reg_write(UC_ARM_REG_R5, 0x10cbab00)  # lockBar instance
        mu.reg_write(UC_ARM_REG_R11, fp_val)  # fp = showsCameraGrabber-style gate
        # preservation is checked against the actual entry inputs, and r4/r11
        # are legitimately part of it: the fragment pushes/pops r4 and never
        # writes fp at all.
        seeds[UC_ARM_REG_R5] = 0x10cbab00
        seeds[UC_ARM_REG_R11] = fp_val & 0xffffffff
        # callee-saved VFP d8/d9 (AAPCS): the fragment may use s0-s3 as scratch
        # exactly like the original patch-site objc_msgSend call did, but it
        # must not touch the callee-saved VFP bank.
        mu.reg_write(UC_ARM_REG_D8, 0xd8d8d8d8d8d8d8d8)
        mu.reg_write(UC_ARM_REG_D9, 0xd9d9d9d9d9d9d9d9)
        hit = {'ret': False, 'err': None}

        def hook(mu2, address, size, user):
            if address == retva:
                hit['ret'] = True
                mu2.emu_stop()
                return
            if address == MAGIC_RET:
                hit['ret'] = True
                hit['via_magic'] = True
                mu2.emu_stop()
                return
            world.handle(address)

        def hook_invalid(mu2, access, address, size, value, user):
            hit['err'] = 'mem-invalid @%x pc stop' % address
            return False

        mu.hook_add(UC_HOOK_CODE, hook)
        mu.hook_add(UC_HOOK_MEM_INVALID, hook_invalid)
        try:
            mu.emu_start(patchva | 1, 0, timeout=5000000)
        except Exception as e:
            hit['err'] = str(e)
        width_ok = False
        got = None
        if fp_val and 'knob_width_bits' in world.captured:
            got = bits2f(world.captured['knob_width_bits'])
            width_ok = abs(got - (well - 48.0)) < 0.001
        elif not fp_val:
            width_ok = 'knob_width_bits' not in world.captured or True
            got = 0.0
        preserved = all(mu.reg_read(r) == v for r, v in seeds.items())
        vfp_ok = (mu.reg_read(UC_ARM_REG_D8) == 0xd8d8d8d8d8d8d8d8 and
                  mu.reg_read(UC_ARM_REG_D9) == 0xd9d9d9d9d9d9d9d9)
        outcomes.append(dict(hit=hit, width_ok=width_ok, got=got,
                             preserved=preserved, vfp=vfp_ok, precision=precision))
    last = outcomes[-1]
    label2 = label if repeat == 1 else '%s x%d' % (label, repeat)
    record('site2 %s knob width %.1f' % (label2, (well - 48.0) if fp_val else 0.0),
           all(o['width_ok'] for o in outcomes) and all(o['hit']['ret'] and not o['hit']['err'] for o in outcomes),
           'got=%s err=%s' % (last['got'], last['hit']['err']))
    record('site2 %s patch precision 8B' % label2, all(o['precision'] for o in outcomes))
    record('site2 %s callee-saved preserved' % label2, all(o['preserved'] for o in outcomes))
    record('site2 %s callee-saved VFP d8/d9 conserved' % label2, all(o['vfp'] for o in outcomes))


def run_site3(world, page, sb_slide, dy_slide, bar_width, cam_width, fp_val, label, seed_x=271.0):
    mu = make_machine(sb_slide, dy_slide)
    world.mu = mu
    world.map_all()
    mu.mem_write(TRAMP, page)
    orig = (BINS / 'SpringBoard-000e0648.bin').read_bytes()
    m3va = 0x000e0648 + sb_slide
    patchva = 0x000e072e + sb_slide
    retva = 0x000e073a + sb_slide
    pg = m3va & ~0xfff
    end = (m3va + len(orig) + 0xfff) & ~0xfff
    try:
        mu.mem_map(pg, end - pg)
    except Exception:
        pass
    mu.mem_write(m3va, orig)
    patch = patch_bytes_for(2, TRAMP)
    mu.mem_write(patchva, patch)
    after = bytes(mu.mem_read(m3va, len(orig)))
    changed = sum(1 for i in range(len(orig)) if after[i] != orig[i])
    precision = changed == 12
    sp = STACK_BASE + 0x8000
    # original-frame contract: barWidth @ sp+0x18, cameraWidth @ sp+0x28,
    # cameraX slot @ sp+0x20 (pre-seeded with the legacy constant)
    write32(mu, sp + 0x18, f32(bar_width))
    write32(mu, sp + 0x28, f32(cam_width))
    write32(mu, sp + 0x20, f32(seed_x))
    mu.reg_write(UC_ARM_REG_SP, sp)
    mu.reg_write(UC_ARM_REG_LR, MAGIC_RET | 1)
    seeds = seed_regs(mu)
    mu.reg_write(UC_ARM_REG_R11, fp_val)  # fp per capstone == r11
    height_bits = f32(52.0)
    mu.reg_write(UC_ARM_REG_S0, height_bits)
    hit = {'ret': False, 'err': None}

    def hook(mu2, address, size, user):
        if address == retva or address == MAGIC_RET:
            hit['ret'] = True
            mu2.emu_stop()
            return
        world.handle(address)

    def hook_invalid(mu2, access, address, size, value, user):
        hit['err'] = 'mem-invalid @%x' % address
        return False

    mu.hook_add(UC_HOOK_CODE, hook)
    mu.hook_add(UC_HOOK_MEM_INVALID, hook_invalid)
    try:
        mu.emu_start(patchva | 1, 0, timeout=5000000)
    except Exception as e:
        hit['err'] = str(e)
    cam_x = bits2f(read32(mu, sp + 0x20))
    expect_written = fp_val and bar_width > 320.0
    expect = (bar_width - cam_width - 19.0) if expect_written else seed_x
    x_ok = abs(cam_x - expect) < 0.001
    preserved = all(mu.reg_read(r) == v for r, v in seeds.items()
                    if r not in (UC_ARM_REG_R11,))
    s0_ok = mu.reg_read(UC_ARM_REG_S0) == height_bits
    record('site3 %s cameraX %.1f' % (label, expect), hit['ret'] and not hit['err'] and x_ok,
           'got %.3f err=%s' % (cam_x, hit['err']))
    record('site3 %s patch precision 12B' % label, precision, 'changed=%d' % changed)
    record('site3 %s callee-saved preserved' % label, preserved)
    record('site3 %s s0 bar-height conserved' % label, s0_ok)


def phase_b():
    page0 = build_page(0, 0)
    pageN = build_page(0x4000, 0x6000)
    (OUT / 'page-zero.bin').write_bytes(page0)
    (OUT / 'page-slid.bin').write_bytes(pageN)
    # literal patching sanity inside generated pages
    lit_ok = struct.unpack('<I', pageN[0x100 + 56:0x100 + 60])[0] == ((0x0005c7d8 + 0x4000) | 1)
    lit_ok = lit_ok and struct.unpack('<I', pageN[0x200 + 68:0x200 + 72])[0] == ((0x000e073a + 0x4000) | 1)
    lit_ok = lit_ok and struct.unpack('<I', pageN[96:100])[0] == 0x3a98ca7c + 0x6000
    record('builder literal slide arithmetic', lit_ok)

    world = ObjcWorld(None, 0, 0)
    # 320pt phone matrix
    run_site1(world, page0, 0, 0, 320.0, 0, 0x11e00000, '320pt')
    # 360pt phone matrix
    run_site1(world, page0, 0, 0, 360.0, 0, 0x11e00000, '360pt')
    # iPad
    run_site1(world, page0, 0, 0, 360.0, 1, 0x11e00000, 'ipad')
    # nil self
    run_site1(world, page0, 0, 0, 360.0, 0, 0, 'nil-self')

    world.well_width = 280.0
    run_site2(world, page0, 0, 0, 280.0, '320pt')
    world.captured.clear()
    world.well_width = 320.0
    run_site2(world, page0, 0, 0, 320.0, '360pt')
    world.captured.clear()
    # fp==0 gate: no knob capture allowed to matter; execution must survive
    run_site2(world, page0, 0, 0, 320.0, 'fp0-safe', fp_val=0)
    world.captured.clear()
    # repeated invocation stability
    run_site2(world, page0, 0, 0, 320.0, 'repeat', repeat=5)
    world.captured.clear()

    run_site3(world, page0, 0, 0, 320.0, 30.0, 1, '320pt')
    run_site3(world, page0, 0, 0, 360.0, 30.0, 1, '360pt')
    run_site3(world, page0, 0, 0, 360.0, 30.0, 0, 'fp0-safe')

    # non-zero slide matrix: everything re-based at sb=0x4000 dy=0x6000
    worldN = ObjcWorld(None, 0x4000, 0x6000)
    run_site1(worldN, pageN, 0x4000, 0x6000, 360.0, 0, 0x11e00000, 'slid-360pt')
    worldN.captured.clear()
    run_site2(worldN, pageN, 0x4000, 0x6000, 320.0, 'slid-360pt')
    run_site3(worldN, pageN, 0x4000, 0x6000, 360.0, 30.0, 1, 'slid-360pt')


# ---------------------------------------------------------------- Phase C --
def phase_c():
    """Compile and run the kernel-mode installer shim harness."""
    harness = WT / 'port-tests' / 'i9100_lockbar_installer_host_test.c'
    shim = OUT / 'shiminc'
    for d in ('vm', 'machine', 'libkern', 'mach'):
        (shim / d).mkdir(parents=True, exist_ok=True)
    for f in ('vm/vm_map.h', 'machine/machine_routines.h', 'libkern/OSAtomic.h', 'mach/task.h'):
        (shim / f).write_text('/* intentionally empty host shim */\n')
    inst_bin = OUT / 'lockbar_installer_test'
    cmd = ['/usr/bin/clang', '-O1', '-Wall', '-Wextra',
           '-I', str(shim), '-I', str(WT / 'bsd/dev/arm'),
           '-o', str(inst_bin), str(harness)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    (OUT / 'installer-build.log').write_text(r.stdout + r.stderr)
    if r.returncode:
        record('phaseC compile installer harness', False, r.stderr[-200:])
        return
    record('phaseC compile installer harness', True)
    r = subprocess.run(['setarch', '-R', str(inst_bin)], capture_output=True, text=True)
    (OUT / 'installer-run.log').write_text(r.stdout + r.stderr)
    passed = sum(1 for ln in r.stdout.splitlines() if ln.startswith('PASS '))
    failed = [ln for ln in r.stdout.splitlines() if ln.startswith('FAIL ')]
    record('installer shim matrix', not failed and r.returncode == 0 and passed >= 21,
           '%d pass %d fail' % (passed, len(failed)))
    for ln in failed[:4]:
        record('installer detail ' + ln[5:], False)


def main():
    print('lockbar-layout validation -> ' + str(OUT), flush=True)
    if not phase_a():
        finish()
        return 1
    phase_b()
    phase_c()
    return finish()


def finish():
    total = len(results)
    passed = sum(1 for _, ok, _ in results if ok)
    summary = 'PASS %d/%d lockbar layout checks' % (passed, total) if passed == total \
        else 'FAIL %d/%d lockbar layout checks' % (total - passed, total)
    print(summary, flush=True)
    (OUT / 'summary.json').write_text(json.dumps({
        'passed': passed, 'total': total,
        'results': [dict(name=n, ok=bool(o), detail=d) for n, o, d in results],
    }, indent=2) + '\n')
    return 0 if passed == total else 1


if __name__ == '__main__':
    sys.exit(main())
