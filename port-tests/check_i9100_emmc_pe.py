#!/usr/bin/env python3
"""R132 eMMC PE-composition host checker (host-only round, zero ARM).

Compiles the REAL full composed AppleARMPE.cpp (production +
i9100_emmc_pe_composition.patch, restaged fresh under THIS round's
relay tree with plain git apply on .git-less copies) verbatim as its
own translation unit, plus the REAL production AppleARMPE.cpp as the
baseline binary - the two binaries differ only in the PE object. The
lower half is the canonical quad-staged parent native + borrow-mode
boot + real clockobs + real storage/publication chain against the
unified round-local SDK mirror. Every compile records real argv/cwd/
exit/log SHA/object SHA and -MMD-captured transitive dependency SHAs;
every scenario is its own process with exact PASS-line binding, real
exit codes, verbatim log SHAs and ASan/UBSan token rejection. The
baseline comparison reads the real event dumps, never substrings.

Receipt verdict is exactly "HOST_VALIDATED, ARM_PENDING" on success -
never a final-delivery claim. Zero git init anywhere; zero deletion.
"""
import argparse, hashlib, json, os, re, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PT = ROOT / "xnu-S2I9100" / "port-tests"
PLAT = ROOT / "xnu-S2I9100" / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"

C_SRCS = ["i9100_emmc.c", "i9100_emmc_layout.c", "i9100_emmc_writer.c",
          "i9100_emmc_host.c", "i9100_emmc_boot_contract.c",
          "i9100_emmc_clock.c", "i9100_gpio_broker.c",
          "i9100_clock_gates.c", "i9100_irq_registry.c",
          "i9100_peripheral_board.c", "i9100_irq_cascade.c",
          "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
          "i9100_sdio.c", "i9100_bluetooth_h4.c", "i9100_bcm_f2.c",
          "i9100_emmc_idmac.c", "i9100_dma_guard.c"]
CPP_SRCS = ["i9100_emmc_native.cpp", "i9100_emmc_worker.cpp",
            "i9100_camera_mmio.cpp", "IOS6I9100EMMCStorage.cpp",
            "IOS6I9100EMMCRaw.cpp", "IOS6I9100EMMCBlockDriver.cpp",
            "i9100_emmc_alias.cpp", "i9100_emmc_publication.cpp",
            "i9100_gpio2_shared.cpp", "i9100_emmc_clock_native.cpp"]
WRAPS = ["i9100_camera_mmio_read", "i9100_camera_mmio_write",
         "i9100_emmc_native_close", "i9100_peripheral_parent_release",
         "i9100_peripheral_native_hold_put"]
SCENARIOS = ["pe-default", "pe-explicit-sd", "pe-rootdev-fallback",
             "pe-parent-zero", "pe-parent-illegal", "pe-parent-on-first",
             "pe-shared-illegal", "pe-single-missing",
             "pe-internal-root", "pe-internal-leading-star",
             "pe-internal-wrongcase", "pe-internal-no-contract",
             "pe-internal-wrong-class", "pe-internal-wrong-length",
             "pe-internal-nonreviewed", "pe-internal-corrupt",
             "pe-internal-gate-zero", "pe-internal-gate-missing",
             "pe-boot-once", "pe-observer-selfrefuse",
             "pe-observer-ignored-default"]
BASELINE_SCENARIOS = ["pe-default", "pe-explicit-sd", "pe-rootdev-fallback"]
# legacy hooks that must be identical between production and candidate
LEGACY_HOOKS = ["populate-model-name", "register-display",
                "prepare-root-file", "register-sd", "register-power",
                "register-hid-touch", "register-mali"]
QUAD = ["i9100_gpio2_shared_adapters.patch", "i9100_gpio2_single_owner.patch",
        "i9100_gpio2_parent_borrow.patch", "i9100_gpio2_parent_bootstrap.patch"]
NATIVE_STAGED_SHA = "756001de9e4f50aebb3310db93b325db44cf9d1e91487a19f1d191038d37fe47"
BOOT_CPP_SHA = "9001a661bd5e1d1f73ba483fe937106316574aca378cb4c527eb131b2b38f71f"
BOOT_H_SHA = "ec77f81252da392ff60d30bf650432124f389accf22e1b14c570289eecc0488c"
PRODUCTION_PE_SHA = "2fd2b6e75c723a59e66660279835881ae3cbdab21a5481f5d3ab4ff70ed344ac"
FIXTURE_IMG_SHA = "879334a928bbffffc67d57b584906c03bee10f1310a88a0f1362fc6dfb3724ef"


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def shb(b):
    return hashlib.sha256(b).hexdigest()


def parse_depfile(text):
    """Real make-style depfile parse: joined continuations, escaped
    spaces, canonical per-file list after the target colon."""
    text = text.replace("\\\n", " ").replace("\r\n", "\n")
    if ":" not in text:
        return []
    deps = text.split(":", 1)[1]
    out = []
    for tok in deps.split():
        tok = tok.replace("\\ ", " ").strip()
        if tok:
            out.append(tok)
    return out


class Fail(Exception):
    pass


def req(cond, tag):
    if not cond:
        raise Fail(tag)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--round", default="R132")
    ap.add_argument("--evidence-prefix", default="emmc-pe-model")
    a = ap.parse_args()
    req(a.round == "R132", "round-binding")
    relay = (ROOT / "_relay" / "rounds" / a.round).resolve()
    req(relay.is_dir(), "relay-missing")
    mir = (relay / "pe-sdk").resolve()
    stage = (relay / "scratch/stage").resolve()
    req(mir.is_dir() and stage.is_dir(), "mirror-or-stage-missing")

    import datetime
    ts = datetime.datetime.now().strftime("%Y%m%d-%H%M%S-%f")[:-3]
    outdir = ROOT / "xnu-S2I9100" / "out" / f"{a.evidence_prefix}-{ts}"
    outdir.mkdir(parents=True, exist_ok=False)
    receipt = {"receipt": "i9100-emmc-pe-model", "round": a.round,
               "compiles": [], "scenarios": [], "links": [],
               "baseline_compare": [], "failures": []}
    logdir = outdir

    def run(cmd, cwd, logname, env=None):
        e = dict(os.environ)
        if env:
            e.update(env)
        p = subprocess.run(cmd, cwd=str(cwd), env=e,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        logbytes = p.stdout
        lp = logdir / logname
        lp.write_bytes(logbytes)
        return p.returncode, lp, logbytes

    plat = PLAT.resolve()
    # ---- input provenance: production + staged byte binding ----
    prod_pe = plat / "AppleARMPE.cpp"
    req(sha(prod_pe) == PRODUCTION_PE_SHA, "production-pe-drift")
    composed = stage / "pe/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/AppleARMPE.cpp"
    native = stage / "native/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_peripheral_native.cpp"
    bootcpp = stage / "boot/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_emmc_boot.cpp"
    booth = stage / "boot/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_emmc_boot.h"
    for p, expect, tag in [(native, NATIVE_STAGED_SHA, "staged-native-drift"),
                           (bootcpp, BOOT_CPP_SHA, "staged-bootcpp-drift"),
                           (booth, BOOT_H_SHA, "staged-booth-drift")]:
        req(p.is_file(), tag + "-missing")
        req(sha(p) == expect, tag)
    patch = PT / "i9100_emmc_pe_composition.patch"
    receipt["patch_sha256"] = sha(patch)
    receipt["production_pe_sha256"] = sha(prod_pe)
    receipt["composed_pe_sha256"] = sha(composed)
    receipt["staged_native_sha256"] = sha(native)
    receipt["staged_boot_cpp_sha256"] = sha(bootcpp)
    receipt["staged_boot_h_sha256"] = sha(booth)
    req(not list(stage.rglob(".git")), "git-metadata-present")
    fixture_img = ROOT / "assets/i9100-backup/mmcblk0-head1mb.img"
    req(fixture_img.is_file() and sha(fixture_img) == FIXTURE_IMG_SHA,
        "fixture-image-drift")
    receipt["fixture_image_sha256"] = sha(fixture_img)

    # ---- compile chain ----
    cf_cpp = ["-std=c++11", "-O1", "-Wall", "-Wextra", "-Werror",
              "-fno-pie", "-fsanitize=address,undefined",
              "-fno-sanitize-recover=all"]
    inc = [f"-I{mir}", f"-I{PT}", f"-I{plat}"]
    wrapper = relay / "scratch/parent-wrapper.cpp"
    dmao = relay / "model/r128-base/dma/i9100_dma_native.cpp"
    fixture_c = relay / "model/r128-base/fixtures/i9100_emmc_native_fixture.c"
    for p in (wrapper, dmao, fixture_c):
        req(p.is_file(), "round-input-missing:" + p.name)

    def compile_one(src, label, is_c, extra=None):
        obj = outdir / f"{label}.o"
        dep = outdir / f"{label}.d"
        logn = f"compile-{label}.log"
        if is_c:
            cmd = (["clang", "-std=c11", "-O1", "-Wall", "-Wextra",
                    "-Werror", "-fno-pie", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all"]
                   + inc + ["-MMD", "-MF", str(dep), "-c", str(src),
                            "-o", str(obj)])
        else:
            cmd = (["clang++"] + cf_cpp + (extra or []) + inc +
                   ["-MMD", "-MF", str(dep), "-c", str(src), "-o", str(obj)])
        cmd = ["taskset", "-c", "0-13", "nice", "-n10", "ionice", "-c2",
               "-n7"] + cmd
        rc, lp, logbytes = run(cmd, plat, logn)
        rec = {"label": label, "argv": [str(x) for x in cmd],
               "cwd": str(plat), "exit_code": rc,
               "log_sha256": shb(logbytes), "source": str(src),
               "source_sha256": sha(src) if Path(src).is_file() else None}
        req(rc == 0, f"compile-exit:{label}")
        req(obj.is_file(), f"compile-object-missing:{label}")
        rec["object"] = str(obj)
        rec["object_sha256"] = sha(obj)
        req(dep.is_file(), f"compile-depfile-missing:{label}")
        deps = parse_depfile(dep.read_text())
        depmap = {}
        for d in deps:
            dp = Path(d)
            if not dp.is_absolute():
                dp = (plat / dp)
            dp = dp.resolve()
            if dp.is_file():
                depmap[str(dp)] = sha(dp)
        rec["dependencies"] = depmap
        receipt["compiles"].append(rec)
        return obj

    objects = []
    for f in C_SRCS:
        objects.append(compile_one(plat / f, f"host-{f}", True))
    objects.append(compile_one(fixture_c, "host-fixture", True))
    objects.append(compile_one(dmao, "host-i9100_dma_native.cpp", False))
    for f in CPP_SRCS:
        objects.append(compile_one(plat / f, f"host-{f}", False))
    objects.append(compile_one(bootcpp, "host-staged-emmc_boot", False))
    objects.append(compile_one(wrapper, "host-parent-wrapper", False))
    peflags = ["-Wno-unused-parameter", "-Wno-unused-variable",
               "-Wno-writable-strings"]
    pe_cand = compile_one(composed, "host-pe-candidate", False,
                          peflags + ["-DBOARD_CONFIG_EXYNOS4210_I9100=1"])
    baseline_src = relay / "scratch/baseline-src/AppleARMPE.cpp"
    req(baseline_src.is_file() and sha(baseline_src) == PRODUCTION_PE_SHA,
        "baseline-copy-drift")
    pe_base = compile_one(baseline_src, "host-pe-baseline", False,
                          peflags + ["-DBOARD_CONFIG_EXYNOS4210_I9100=1"])
    test_obj = compile_one(PT / "i9100_emmc_pe_test.cpp", "host-test",
                           False, ["-DBOARD_CONFIG_EXYNOS4210_I9100=1"])

    # ---- link two binaries differing only in the PE object ----
    def link(pe_obj, name):
        binary = outdir / name
        common = [str(o) for o in objects] + [str(test_obj), str(pe_obj)]
        cmd = (["taskset", "-c", "0-13", "nice", "-n10", "ionice", "-c2",
                "-n7", "clang++", "-std=c++11", "-O1", "-fno-pie",
                "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                "-no-pie"]
               + [f"-Wl,--wrap={w}" for w in WRAPS] + common
               + ["-o", str(binary)])
        rc, lp, logbytes = run(cmd, plat, f"link-{name}.log")
        rec = {"label": f"link-{name}", "argv": [str(x) for x in cmd],
               "cwd": str(plat), "exit_code": rc,
               "log_sha256": shb(logbytes),
               "inputs_in_order": common,
               "input_sha256_in_order": [sha(x) for x in common]}
        req(rc == 0, f"link-exit:{name}")
        req(binary.is_file(), f"link-binary-missing:{name}")
        rec["binary"] = str(binary)
        rec["binary_sha256"] = sha(binary)
        receipt["links"].append(rec)
        return binary

    cand = link(pe_cand, "pe-model-candidate")
    base = link(pe_base, "pe-model-baseline")

    # ---- scenarios: each its own process, exact PASS binding ----
    env_fixture = str(fixture_img)
    for sc in SCENARIOS:
        dump = outdir / f"events-{sc}.txt"
        env = {"I9100_EMMC_HISTORICAL_SOURCE": env_fixture,
               "I9100_PE_EVENT_DUMP": str(dump)}
        rc, lp, logbytes = run([str(cand), sc], plat,
                               f"scenario-{sc}.log", env)
        exact = f"PASS emmc-pe {sc}\n".encode()
        rec = {"scenario": sc, "binary": str(cand),
               "binary_sha256": sha(cand), "argv": [str(cand), sc],
               "cwd": str(plat), "exit_code": rc,
               "log_sha256": shb(logbytes),
               "stdout_exact_pass": logbytes.endswith(exact),
               "event_dump": str(dump),
               "event_dump_sha256": sha(dump) if dump.is_file() else None}
        req(rc == 0, f"scenario-exit:{sc}")
        req(logbytes.endswith(exact), f"scenario-pass-not-exact:{sc}")
        low = logbytes.lower()
        req(b"asan" not in low and b"runtime error" not in low
            and b"undefinedbehavior" not in low.replace(b" ", b""),
            f"scenario-sanitizer-token:{sc}")
        receipt["scenarios"].append(rec)

    # ---- baseline comparison: real event sequences, legacy hooks ----
    for sc in BASELINE_SCENARIOS:
        dumps = {}
        for binary, tag in ((cand, "candidate"), (base, "baseline")):
            dump = outdir / f"events-{tag}-{sc}.txt"
            env = {"I9100_EMMC_HISTORICAL_SOURCE": env_fixture,
                   "I9100_PE_EVENT_DUMP": str(dump)}
            extra = [sc] if tag == "candidate" else [sc, "baseline"]
            rc, lp, logbytes = run([str(binary)] + extra, plat,
                                   f"scenario-{tag}-{sc}.log", env)
            exact = f"PASS emmc-pe {sc}\n".encode()
            req(rc == 0, f"baseline-scenario-exit:{tag}:{sc}")
            req(logbytes.endswith(exact), f"baseline-pass-not-exact:{tag}:{sc}")
            req(dump.is_file(), f"event-dump-missing:{tag}:{sc}")
            dumps[tag] = dump.read_text().splitlines()
        def legacy(lines):
            return [l for l in lines if l.startswith("EV ")
                    and l[3:] in LEGACY_HOOKS]
        cseq, bseq = legacy(dumps["candidate"]), legacy(dumps["baseline"])
        rec = {"scenario": sc, "candidate_legacy": cseq,
               "baseline_legacy": bseq, "equal": cseq == bseq,
               "candidate_dump_sha256": sha(outdir / f"events-candidate-{sc}.txt"),
               "baseline_dump_sha256": sha(outdir / f"events-baseline-{sc}.txt")}
        req(cseq == bseq and len(cseq) == len(LEGACY_HOOKS),
            f"baseline-legacy-mismatch:{sc}")
        receipt["baseline_compare"].append(rec)

    receipt["result"] = "HOST_VALIDATED, ARM_PENDING"
    receipt["scenario_count"] = len(receipt["scenarios"])
    receipt["compile_count"] = len(receipt["compiles"])
    receipt["hardware_tested"] = False
    receipt["boundaries"] = ("host-only proof: real full PE TUs + canonical "
                             "staged lower chain; no ARM compile, no kernel "
                             "link, no device, no production deployment")
    (outdir / "receipt.json").write_text(json.dumps(receipt, indent=1))
    print(f"PE-MODEL-PASS {len(receipt['scenarios'])} scenarios "
          f"{len(receipt['compiles'])} compiles "
          f"{len(receipt['baseline_compare'])} baseline-compares "
          f"evidence={outdir}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Fail as e:
        print(f"pe-model-binding:{e}", file=sys.stderr)
        sys.exit(1)
