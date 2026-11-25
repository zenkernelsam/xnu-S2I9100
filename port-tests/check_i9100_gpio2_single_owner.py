#!/usr/bin/env python3
"""Offline model for the R119 SINGLE-AUTHORITY delta patch (default OFF,
never applied to the production checkout): the delta patch
port-tests/i9100_gpio2_single_owner.patch is derived from the R115
paired adapters patch state - first `git apply --check` of the paired
patch against the LIVE tree, then both patches applied in sequence onto
source copies inside a unique scratch mirror under this round's _relay
root. The canonical staged native TU and the generated stage config
land under --stage-dir (default _relay/rounds/<round>/staged, which must
live inside the named round directory) and are IMMUTABLE: a re-run
reuses byte-identical outputs and refuses to overwrite different bytes.
The model compiles the REAL twice-patched i9100_peripheral_native.cpp
inside a real-atomic IOKit facade; its path is injected by the
compiler itself via an explicit `-include <cfg>` recorded verbatim in
the receipt (no fixed repo/out header anywhere).

Every byte is hash-bound in receipt.json: round, stage dir, BOTH patch
SHAs, production originals, the intermediate R115-paired staged bytes,
final staged bytes, generated config, real compile argv (+cwd/-include),
model binary and per-scenario logs. The delivery checker recomputes the
whole chain - drift is rejected. Coverage stays UNKNOWN: this is an
opt-in authority-contract proof, not a production serialization claim;
OFF keeps the R115 multiple-parent semantics including the R116
cross-broker boundary verbatim.
"""
import argparse, hashlib, json, re, shutil, sys, time
from datetime import datetime, timezone
from pathlib import Path
import i9100_offline_build as ob
from i9100_offline_build import Evidence, PLATFORM, REPO

PATCH_PAIRED = REPO / "port-tests/i9100_gpio2_shared_adapters.patch"
PATCH_DELTA = REPO / "port-tests/i9100_gpio2_single_owner.patch"
UNITS = ["i9100_peripheral_native.cpp", "IOS7I9100SDMMC.cpp"]
STAGE_UNIT = "i9100_peripheral_native.cpp"
PLATFORM_REL = "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"
ROOT = ob.ROOT
SCENARIOS = ["single-on", "single-second-busy", "single-same-broker",
             "single-invalid", "needs-shared-missing",
             "needs-shared-zero", "single-after-legacy",
             "create0-no-decide", "allocfail-rollback",
             "gate-alloc-fail", "create-reentry", "destroy-reentry",
             "destroy-held-lease", "destroy-hold",
             "create-after-destroy", "irqoff-create", "isr-create",
             "gpk2-reserved", "destroy-not-owner",
             "off-multi-lifecycle", "out-span", "destroy-span",
             "latch-drift", "failed-teardown",
             "failed-nested-destroy", "failed-lease-hold"]
TSAN_CASES = ["tsan-two-constructors", "tsan-retire-vs-create"]
C_SOURCES = ["i9100_gpio_broker.c", "i9100_clock_gates.c",
             "i9100_irq_registry.c", "i9100_peripheral_board.c",
             "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_irq_cascade.c"]
CPP_SOURCES = ["i9100_gpio2_shared.cpp"]
SDK = REPO / "port-tests/offline-native-sdk"
TEST = REPO / "port-tests/i9100_gpio2_single_owner_test.cpp"


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def active_round():
    """Default --round: the single WORKING round in _relay/rounds, if
    unambiguous; explicit --round always wins."""
    found = []
    rounds = ROOT / "_relay/rounds"
    if rounds.is_dir():
        for status in sorted(rounds.glob("*/status.json")):
            try:
                d = json.loads(status.read_text())
            except Exception:
                continue
            if d.get("phase") == "WORKING":
                found.append(status.parent.name)
    if len(found) != 1:
        raise SystemExit(
            "cannot infer active round (found %r) - pass --round" % found)
    return found[0]


def write_immutable(path, data, bound):
    """Write bytes only when absent or already identical; different
    pre-existing bytes are a refusal, never an overwrite. The landing
    path is re-resolved at write time and must stay strictly inside
    `bound` (leaf and directory symlink escapes refused)."""
    path = Path(path)
    resolved = path.resolve()
    if not str(resolved).startswith(str(bound) + "/"):
        raise RuntimeError(
            "stage artifact %s resolves outside %s - refusing"
            % (path, bound))
    if path.is_symlink():
        raise RuntimeError("stage artifact %s is a symlink - refusing"
                           % path)
    if path.exists():
        if path.read_bytes() == data:
            return "reused"
        raise RuntimeError(
            "stage artifact %s exists with different bytes - refusing "
            "to overwrite evidence" % path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return "created"


def real_round_root(round_tag):
    """Validate the round label (ASCII R<digits>) and return the real
    round dir resolved - the dir must be a genuine direct child of the
    resolved _relay/rounds root, never a symlink or traversal."""
    if not re.fullmatch(r"R[0-9]+", round_tag or ""):
        raise SystemExit(
            "round must match R<digits> (got %r)" % round_tag)
    rr = (ROOT / "_relay/rounds").resolve()
    rd = rr / round_tag
    if rd.is_symlink():
        raise SystemExit(
            "round dir %s is a symlink - refusing" % rd)
    rp = rd.resolve()
    if rp.parent != rr or rp.name != round_tag:
        raise SystemExit(
            "round dir %s does not resolve to a direct child of %s"
            % (rd, rr))
    if not rp.is_dir():
        raise SystemExit("round dir %s does not exist" % rd)
    return rp


def check_stage_targets(stage, targets):
    """Pre-publish check: every canonical output must resolve to a
    path strictly inside the (already resolved) stage dir BEFORE any
    byte is written - directory-component and leaf symlink escapes
    are refused up front, not after the fact."""
    for t in targets:
        t = Path(t)
        resolved = t.resolve()
        if not str(resolved).startswith(str(stage) + "/"):
            raise SystemExit(
                "stage target %s resolves outside %s - refusing"
                % (t, stage))
        cur = stage
        for part in t.relative_to(stage).parts:
            cur = cur / part
            if cur.is_symlink():
                raise SystemExit(
                    "stage target component %s is a symlink - refusing"
                    % cur)


p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--round", default=None,
               help="relay round name (default: the single WORKING "
                    "round in _relay/rounds); the stage dir must live "
                    "under it")
p.add_argument("--stage-dir", default=None,
               help="staged source dir (default _relay/rounds/<round>/staged)")
a = p.parse_args()
ROUND = a.round or active_round()
# Path policy BEFORE any Evidence/write: label + real round root +
# strict stage containment + every canonical leaf pre-resolved.
allowed = real_round_root(ROUND)
if a.stage_dir:
    STAGE = Path(a.stage_dir)
    if not STAGE.is_absolute():
        STAGE = ROOT / STAGE
    STAGE = STAGE.resolve()
else:
    STAGE = (allowed / "staged").resolve()
if not str(STAGE).startswith(str(allowed) + "/"):
    raise SystemExit("--stage-dir must live inside _relay/rounds/%s" % ROUND)
CFG = STAGE / "config" / "single-owner-stage.h"
check_stage_targets(STAGE, [STAGE / STAGE_UNIT, CFG])
e = Evidence("gpio2-single-owner-offline")

runs = []
orig_sub = ob.subprocess.run


def captured(command, *args, **kwargs):
    proc = orig_sub(command, *args, **kwargs)
    runs.append({"command": [str(c) for c in command],
                 "cwd": str(kwargs["cwd"]) if "cwd" in kwargs
                        else "(inherited)",
                 "exit_code": proc.returncode})
    return proc


ob.subprocess.run = captured
stage_status = {}
scratch = allowed / ("stage-mirror-%d" % time.time_ns())
try:
    # Contract 1: the PAIRED patch still applies cleanly to the LIVE
    # production tree (the delta's declared base).
    chk = ["git", "-C", str(REPO), "apply", "--check", str(PATCH_PAIRED)]
    proc = ob.subprocess.run(chk, capture_output=True, text=True)
    (e.out / "paired-apply-check.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("paired git apply --check failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    # Contract 2: sequential derive inside a unique scratch mirror in
    # THIS round root: production copies -> +paired -> (record) -> +delta
    # -> publish into canonical stage only through the immutable rule.
    mirror = scratch / PLATFORM_REL
    mirror.mkdir(parents=True, exist_ok=True)
    for name in UNITS:
        shutil.copyfile(PLATFORM / name, mirror / name)
    ap1 = ["git", "-C", str(scratch), "apply", str(PATCH_PAIRED)]
    proc = ob.subprocess.run(ap1, capture_output=True, text=True)
    (e.out / "paired-apply.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("staged paired apply failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    paired_staged_sha = sha(mirror / STAGE_UNIT)
    # Contract 3: the delta must --check and apply on the paired result.
    chk2 = ["git", "-C", str(scratch), "apply", "--check",
            str(PATCH_DELTA)]
    proc = ob.subprocess.run(chk2, capture_output=True, text=True)
    (e.out / "delta-apply-check.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("delta git apply --check failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    ap2 = ["git", "-C", str(scratch), "apply", str(PATCH_DELTA)]
    proc = ob.subprocess.run(ap2, capture_output=True, text=True)
    (e.out / "delta-apply.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("staged delta apply failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    stage_status[STAGE_UNIT] = write_immutable(
        STAGE / STAGE_UNIT, (mirror / STAGE_UNIT).read_bytes(), STAGE)
    # Immutable per-round stage config: injects the staged path through
    # compiler -include; nothing writes a fixed repo/out header.
    stage_status["config/single-owner-stage.h"] = write_immutable(
        CFG, ("/* generated by check_i9100_gpio2_single_owner.py for "
              "round " + ROUND + " - immutable, hash-bound, do not edit */\n"
              "#define I9100_SINGLE_STAGED_NATIVE \""
              + str(STAGE / STAGE_UNIT) + "\"\n").encode(), STAGE)

    # Model compile: the checker's own small-scope clang argv reusing
    # the verified model flags, with the explicit -include cfg recorded.
    common = ["-O1", "-Wall", "-Wextra", "-Werror", "-fno-pie",
              "-fsanitize=address,undefined",
              "-fno-sanitize-recover=all",
              "-I" + str(SDK), "-I" + str(PLATFORM)]
    tsan_flags = ["-O1", "-Wall", "-Wextra", "-Werror", "-fno-pie",
                  "-fsanitize=thread", "-fno-sanitize-recover=all",
                  "-I" + str(SDK), "-I" + str(PLATFORM)]
    compile_cwd = str(REPO / "port-tests")
    objects = []
    for source in C_SOURCES + CPP_SOURCES:
        cpp = source.endswith(".cpp")
        dst = e.out / ("host-model-" + source + ".o")
        e.run(["clang++" if cpp else "clang",
               "-std=c++11" if cpp else "-std=c99",
               *common, "-c", str(PLATFORM / source), "-o", str(dst)],
              "host-" + source, cwd=compile_cwd)
        objects.append(str(dst))
    link_argv = (["clang++", "-std=c++11", *common,
                  "-include", str(CFG), "-no-pie",
                  str(TEST), *objects,
                  "-o", str(e.out / "models"), "-lpthread"])
    e.run(link_argv, "compile-single-owner-models", cwd=compile_cwd)
    e.run([str(e.out / "models"), "smoke-off"],
          "smoke-off-tests", cwd=compile_cwd)
    for name in SCENARIOS:
        e.run([str(e.out / "models"), name],
              "scenario-" + name + "-tests", cwd=compile_cwd)
    # TSan needs its own object set: sanitizer runtimes are exclusive.
    tobjects = []
    for source in C_SOURCES + CPP_SOURCES:
        cpp = source.endswith(".cpp")
        dst = e.out / ("tsan-model-" + source + ".o")
        e.run(["clang++" if cpp else "clang",
               "-std=c++11" if cpp else "-std=c99",
               *tsan_flags, "-c", str(PLATFORM / source), "-o", str(dst)],
              "tsan-host-" + source, cwd=compile_cwd)
        tobjects.append(str(dst))
    tlink = (["clang++", "-std=c++11", *tsan_flags,
              "-include", str(CFG), "-no-pie",
              str(TEST), *tobjects,
              "-o", str(e.out / "models-tsan"), "-lpthread"])
    e.run(tlink, "compile-tsan-models", cwd=compile_cwd)
    for name in TSAN_CASES:
        # ASLR must be off for TSan's shadow mapping on this kernel.
        e.run(["setarch", "-R", str(e.out / "models-tsan"), name],
              "scenario-" + name + "-tests", cwd=compile_cwd)
finally:
    ob.subprocess.run = orig_sub

e.finish(C_SOURCES + CPP_SOURCES + UNITS,
         "Single-owner delta staged-copies only: production TUs byte-identical, opt-in OFF; coverage UNKNOWN")

binary = e.out / "models"
scenario_logs = {"smoke-off": "smoke-off-tests.log"}
for name in SCENARIOS + TSAN_CASES:
    scenario_logs[name] = "scenario-" + name + "-tests.log"
receipt = {
    "schema": "gpio2-single-owner-model-receipt/3",
    "recorded_utc": datetime.now(timezone.utc).isoformat(),
    "round": ROUND,
    "stage_dir": str(STAGE),
    "stage_dir_relative": str(STAGE.relative_to(ROOT)),
    "round_root": str(allowed),
    "scratch_dir": str(scratch.relative_to(ROOT)),
    "stage_status": stage_status,
    "argv": sys.argv,
    "runs": runs,
    "scenario_logs": {k: {"log": v, "sha256": sha(e.out / v)}
                      for k, v in scenario_logs.items()},
    "binary": str(binary.relative_to(ob.ROOT)),
    "binary_sha256": sha(binary),
    "binary_tsan_sha256": sha(e.out / "models-tsan"),
    "paired_patch": str(PATCH_PAIRED.relative_to(ob.ROOT)),
    "paired_patch_sha256": sha(PATCH_PAIRED),
    "delta_patch": str(PATCH_DELTA.relative_to(ob.ROOT)),
    "delta_patch_sha256": sha(PATCH_DELTA),
    "paired_apply_check": {"argv": chk, "exit_code": 0,
                           "log": "paired-apply-check.log"},
    "paired_apply_staged": {"argv": ap1, "exit_code": 0,
                            "log": "paired-apply.log"},
    "delta_apply_check": {"argv": chk2, "exit_code": 0,
                          "log": "delta-apply-check.log"},
    "delta_apply_staged": {"argv": ap2, "exit_code": 0,
                           "log": "delta-apply.log"},
    "r115_paired_staged_sha256": paired_staged_sha,
    "stage_config": {"file": str(CFG.relative_to(ROOT)),
                     "sha256": sha(CFG),
                     "immutable": True,
                     "preinclude": "-include " + str(CFG)},
    "compile": {"compiler": "clang++",
                "cwd": compile_cwd,
                "include_arg": str(CFG),
                "flags": common,
                "tsan_flags": tsan_flags,
                "link_argv": link_argv,
                "tsan_link_argv": tlink},
    "original_sources": {name: sha(PLATFORM / name) for name in UNITS},
    "staged_sources": {STAGE_UNIT: sha(STAGE / STAGE_UNIT)},
    "sources": {name: sha(PLATFORM / name) for name in
                C_SOURCES + CPP_SOURCES +
                ["i9100_gpio2_shared.h", "i9100_gpio_broker.h",
                 "i9100_peripheral_native.h", "i9100_peripheral_board.h",
                 "i9100_clock_gates.h", "i9100_irq_registry.h",
                 "i9100_irq_cascade.h", "i9100_i2c_samsung.h",
                 "i9100_uart_bluetooth.h", "i9100_sdio.h"]},
    "models_sha256": sha(TEST),
    "facade_sha256": sha(REPO / "port-tests/i9100_gpio2_single_owner_model.h"),
}
(e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print("RECEIPT", e.out / "receipt.json", flush=True)
