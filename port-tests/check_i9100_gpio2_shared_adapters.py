#!/usr/bin/env python3
"""Offline model for the R114 shared-gate ADAPTERS patch (default OFF,
never applied to the production checkout): the review patch
port-tests/i9100_gpio2_shared_adapters.patch is first validated with a
real `git apply --check` against the live tree, then applied onto
source copies staged under --stage-dir (default _relay/rounds/<round>/staged,
which must live inside the named round directory - historical out/
mirrors and earlier rounds' staged trees are never written). The
canonical staged sources, the carved .inc and the generated stage
config are IMMUTABLE: a re-run reuses byte-identical outputs and
refuses to overwrite different bytes rather than "redo" the evidence.
The model compiles the REAL patched i9100_peripheral_native.cpp inside
a real-atomic IOKit facade; its path is injected by the compiler
itself - the checker writes an immutable per-round config header under
<stage>/config/ and compiles the model TU with an explicit
`-include <cfg>` recorded verbatim in the receipt (no fixed
repo/out/current.h anywhere). The SD2 side runs the named
i9100_sd2_gpio2_setup helper carved verbatim - marker span + SHA bound
- out of the REAL patched IOS7I9100SDMMC.cpp, never a hand-written
equivalent. Both writers alias the same MMIO backing, so
private->common ordering and contention evidence is genuine.

Every byte is hash-bound in receipt.json: round, stage dir, patch,
originals, copies, generated config, extracted span, real compile argv
(+cwd/-include), model binary and per-scenario logs. The delivery
checker recomputes the whole chain - drift is rejected. Coverage stays
UNKNOWN: this is an adapter-contract proof, not a production
serialization claim.
"""
import argparse, hashlib, json, re, shutil, sys, time
from datetime import datetime, timezone
from pathlib import Path
import i9100_offline_build as ob
from i9100_offline_build import Evidence, PLATFORM, REPO

PATCH = REPO / "port-tests/i9100_gpio2_shared_adapters.patch"
UNITS = ["i9100_peripheral_native.cpp", "IOS7I9100SDMMC.cpp"]
PLATFORM_REL = "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"
ROOT = ob.ROOT
MARK_BEGIN = ">>> i9100_sd2_gpio2_setup extract begin >>>"
MARK_END = "<<< i9100_sd2_gpio2_setup extract end <<<"
SCENARIOS = ["reserved","sd-first","native-first","invalid-boot",
             "enable-after-off","allocfail","nested","contend-same",
             "contend-two","sd-vs-native","irqoff-isr","unlock-window",
             "acq-window","retiring-window","unlock-wrongthread",
             "off-legacy-unlock","isr-create","mapfail","destroy-held",
             "prepare-held","sd-fields-off","sd-fields-on","leak"]
C_SOURCES = ["i9100_gpio_broker.c", "i9100_clock_gates.c",
             "i9100_irq_registry.c", "i9100_peripheral_board.c",
             "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_irq_cascade.c"]
CPP_SOURCES = ["i9100_gpio2_shared.cpp"]
SDK = REPO / "port-tests/offline-native-sdk"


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
INC = "i9100_sd2_gpio2_setup.inc"
CFG = STAGE / "config" / "adapters-stage.h"
check_stage_targets(STAGE, [STAGE / n for n in UNITS] +
                    [STAGE / INC, CFG])
e = Evidence("gpio2-shared-adapters-offline")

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
try:
    # Contract 1: the patch applies cleanly to the LIVE production files.
    chk = ["git", "-C", str(REPO), "apply", "--check", str(PATCH)]
    proc = ob.subprocess.run(chk, capture_output=True, text=True)
    (e.out / "patch-apply-check.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("git apply --check failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    # Contract 2: apply onto a unique scratch mirror inside THIS round
    # root (never repo/out, never a historical round), then publish
    # into the canonical stage only through the immutable rule.
    scratch = allowed / ("stage-mirror-%d" % time.time_ns())
    mirror = scratch / PLATFORM_REL
    mirror.mkdir(parents=True, exist_ok=True)
    for name in UNITS:
        shutil.copyfile(PLATFORM / name, mirror / name)
    apply_argv = ["git", "-C", str(scratch), "apply",
                  str(PATCH)]
    proc = ob.subprocess.run(apply_argv, capture_output=True, text=True)
    (e.out / "patch-apply.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("staged git apply failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    for name in UNITS:
        stage_status[name] = write_immutable(
            STAGE / name, (mirror / name).read_bytes(), STAGE)
    # Carve the named SD2 helper verbatim out of the patched TU: the
    # whole marked span including its comment fences.
    sd_text = (STAGE / "IOS7I9100SDMMC.cpp").read_text()
    begin = sd_text.index("/* " + MARK_BEGIN)
    endmark = MARK_END + " */"
    end = sd_text.index(endmark) + len(endmark)
    inc_text = sd_text[begin:end]
    stage_status[INC] = write_immutable(STAGE / INC, inc_text.encode(),
                                        STAGE)
    # Immutable per-round stage config (F04): injects the actual staged
    # paths through compiler -include; nothing writes the historical
    # repo/out current.h anymore.
    stage_status["config/adapters-stage.h"] = write_immutable(
        CFG, ("/* generated by check_i9100_gpio2_shared_adapters.py for "
              "round " + ROUND + " - immutable, hash-bound, do not edit */\n"
              "#define I9100_ADAPTERS_STAGED_NATIVE \""
              + str(STAGE / "i9100_peripheral_native.cpp") + "\"\n"
              "#define I9100_ADAPTERS_STAGED_INC \""
              + str(STAGE / INC) + "\"\n").encode(), STAGE)

    # Model compile: the checker's own small-scope clang argv reusing the
    # verified model_cpp flags, with the explicit -include cfg recorded.
    common = ["-O1", "-Wall", "-Wextra", "-Werror", "-fno-pie",
              "-fsanitize=address,undefined",
              "-fno-sanitize-recover=all",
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
                  str(REPO / "port-tests" /
                      "i9100_gpio2_shared_adapters_test.cpp"),
                  *objects, "-o", str(e.out / "models"), "-lpthread"])
    e.run(link_argv, "compile-native-models", cwd=compile_cwd)
    e.run([str(e.out / "models")], "native-model-tests",
          cwd=compile_cwd)
    for name in SCENARIOS:
        e.run([str(e.out / "models"), name],
              "scenario-" + name + "-tests", cwd=compile_cwd)
finally:
    ob.subprocess.run = orig_sub

e.finish(C_SOURCES + CPP_SOURCES + UNITS,
         "Adapters patch staged-copies only: production TUs byte-identical, opt-in OFF; coverage UNKNOWN")

binary = e.out / "models"
scenario_logs = {"smoke": "native-model-tests.log"}
for name in SCENARIOS:
    scenario_logs[name] = "scenario-" + name + "-tests.log"
receipt = {
    "schema": "gpio2-shared-adapters-model-receipt/3",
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
    "patch": str(PATCH.relative_to(ob.ROOT)),
    "patch_sha256": sha(PATCH),
    "patch_apply_check": {"argv": chk, "exit_code": 0,
                          "log": "patch-apply-check.log"},
    "patch_apply_staged": {"argv": apply_argv, "exit_code": 0,
                           "log": "patch-apply.log"},
    "stage_config": {"file": str(CFG.relative_to(ROOT)),
                     "sha256": sha(CFG),
                     "immutable": True,
                     "preinclude": "-include " + str(CFG)},
    "compile": {"compiler": "clang++",
                "cwd": compile_cwd,
                "include_arg": str(CFG),
                "flags": common,
                "link_argv": link_argv},
    "original_sources": {name: sha(PLATFORM / name) for name in UNITS},
    "staged_sources": {name: sha(STAGE / name) for name in UNITS},
    "extract": {"file": str((STAGE / INC).relative_to(ROOT)),
                "sha256": sha(STAGE / INC),
                "markers": [MARK_BEGIN, MARK_END]},
    "sources": {name: sha(PLATFORM / name) for name in
                C_SOURCES + CPP_SOURCES +
                ["i9100_gpio2_shared.h", "i9100_gpio_broker.h",
                 "i9100_peripheral_native.h", "i9100_peripheral_board.h",
                 "i9100_clock_gates.h", "i9100_irq_registry.h",
                 "i9100_irq_cascade.h", "i9100_i2c_samsung.h",
                 "i9100_uart_bluetooth.h", "i9100_sdio.h"]},
    "models_sha256": sha(REPO / "port-tests/i9100_gpio2_shared_adapters_test.cpp"),
    "facade_sha256": sha(REPO / "port-tests/i9100_gpio2_shared_adapters_model.h"),
}
(e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print("RECEIPT", e.out / "receipt.json", flush=True)
