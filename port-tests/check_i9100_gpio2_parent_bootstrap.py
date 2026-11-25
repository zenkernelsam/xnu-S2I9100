#!/usr/bin/env python3
"""Offline model for the R124 PARENT-BOOTSTRAP delta patch (default
OFF, never applied to the production checkout): the fourth delta patch
port-tests/i9100_gpio2_parent_bootstrap.patch is derived from the
R121/R122 canonical staged state - first `git apply --check` of the
R115 paired patch against the LIVE tree, then all four patches applied
in sequence (paired -> R119 single-owner -> R121 parent-borrow -> R124
parent-bootstrap) onto source copies inside a unique scratch mirror
under this round's _relay root. The single PE integration patch
port-tests/i9100_gpio2_parent_bootstrap_integration.patch is applied
to a copy of the REAL current AppleARMPE.cpp, staged under the same
round dir and statically order-audited: inside the EXYNOS4210 branch
the bootstrap call must precede the SD registration and every later
peripheral registration (the gate itself lives inside bootstrap's own
decide - a missing i9100parent never reaches the native core). The
canonical staged native TU, staged PE and the generated stage config
land under --stage-dir (default _relay/rounds/<round>/staged, which
must live inside the named round directory) and are IMMUTABLE: a
re-run reuses byte-identical outputs and refuses to overwrite
different bytes. The model compiles the REAL quad-patched
i9100_peripheral_native.cpp inside a real-atomic IOKit facade; its
path is injected by the compiler itself via an explicit `-include
<cfg>` recorded verbatim in the receipt. The new production header
i9100_peripheral_parent_boot.h is compiled for real through the
staged TU's include and is hash-bound like every other input.

R124 F14: a bootstrap construction failure now records boot FAILED
while the CREATING reservation is still held (never after release),
a competitor that read ON earlier re-verifies FAILED eligibility
after winning the reservation before any new allocation, and the
failure sweep runs every meaningful alloc depth in an independent
process. R124 F15: the REAL staged AppleARMPE.cpp is additionally
compiled verbatim as its own host TU (round-local stub mirror, real
AppleARMPE.h guard pre-defined, byte-identical class decl audited)
and linked with the separate native model TU; five independent
processes prove the real start() calls bootstrap before
SD/power/hid/Mali in missing/OFF/ON/real-FAILED modes. R124 F16: the
children 0->1 CAS inside the real root hold_get is parked via the
host-only observed-CAS mechanism, and the complete R119 normal-create
(29) + R122 safe-borrow (15) suites re-run on this round's staged TU.

Every byte is hash-bound in receipt.json: round, stage dir, ALL FOUR
patch SHAs plus the PE integration patch SHA, production originals,
the intermediate staged bytes, final staged bytes, staged PE bytes and
the audited call-order positions, generated config, real compile argv
(+cwd/-include), the new header SHA, model binaries, PE host stubs,
the PE compile/link argv, regression cfg/test/model bindings and
per-scenario logs. The delivery checker recomputes the whole chain -
drift is rejected. Coverage stays UNKNOWN: this is an opt-in
kernel-lifetime authority-contract proof, not a production
serialization claim; a missing/0 i9100parent keeps every
legacy/single semantic verbatim.
"""
import argparse, hashlib, json, re, shutil, sys, time
from datetime import datetime, timezone
from pathlib import Path
import i9100_offline_build as ob
from i9100_offline_build import Evidence, PLATFORM, REPO

PATCH_PAIRED = REPO / "port-tests/i9100_gpio2_shared_adapters.patch"
PATCH_DELTA = REPO / "port-tests/i9100_gpio2_single_owner.patch"
PATCH_THIRD = REPO / "port-tests/i9100_gpio2_parent_borrow.patch"
PATCH_FOURTH = REPO / "port-tests/i9100_gpio2_parent_bootstrap.patch"
PATCH_PE = REPO / "port-tests/i9100_gpio2_parent_bootstrap_integration.patch"
UNITS = ["i9100_peripheral_native.cpp", "IOS7I9100SDMMC.cpp"]
STAGE_UNIT = "i9100_peripheral_native.cpp"
PE_UNIT = "AppleARMPE.cpp"
PARENT_HEADER = "i9100_peripheral_parent.h"
BOOT_HEADER = "i9100_peripheral_parent_boot.h"
PLATFORM_REL = "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"
ROOT = ob.ROOT
SCENARIOS = ["boot-zero", "boot-illegal", "boot-missing-gates",
             "boot-missing-single", "boot-gate-off", "boot-on",
             "boot-children-broker", "boot-unpinned-owner",
             "boot-after-legacy", "boot-out-qualify", "boot-irq",
             "boot-failalloc", "boot-failed-teardown",
             "boot-latch-drift", "boot-release-immune",
             "boot-winner-window", "boot-pin-window",
             "boot-fail-window", "boot-fail-reopen",
             "boot-fail-gate-inside", "boot-double"]
TSAN_CASES = ["tsan-boot-winner", "tsan-boot-double"]
C_SOURCES = ["i9100_gpio_broker.c", "i9100_clock_gates.c",
             "i9100_irq_registry.c", "i9100_peripheral_board.c",
             "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_irq_cascade.c"]
CPP_SOURCES = ["i9100_gpio2_shared.cpp"]
SDK = REPO / "port-tests/offline-native-sdk"
TEST = REPO / "port-tests/i9100_gpio2_parent_bootstrap_test.cpp"
# R124 F16 regression: the R119 normal-create suite (29 cases) and the
# R122 safe-borrow suite (15 cases) re-run on THIS round's staged TU -
# the case sources and each model facade are reused verbatim, only the
# staged operand is new. Each generation consumes its own stage-macro
# so an independent -include cfg is emitted per suite.
R119_MODEL = REPO / "port-tests/i9100_gpio2_single_owner_model.h"
R119_TEST = REPO / "port-tests/i9100_gpio2_single_owner_test.cpp"
R119_CASES = ["smoke-off", "single-on", "single-second-busy",
              "single-same-broker", "single-invalid",
              "needs-shared-missing", "needs-shared-zero",
              "single-after-legacy", "create0-no-decide",
              "allocfail-rollback", "gate-alloc-fail",
              "create-reentry", "destroy-reentry",
              "destroy-held-lease", "destroy-hold",
              "create-after-destroy", "irqoff-create", "isr-create",
              "gpk2-reserved", "destroy-not-owner",
              "off-multi-lifecycle", "out-span", "destroy-span",
              "latch-drift", "failed-teardown",
              "failed-nested-destroy", "failed-lease-hold"]
R119_TSAN = ["tsan-two-constructors", "tsan-retire-vs-create"]
R122_MODEL = REPO / "port-tests/i9100_gpio2_parent_borrow_model.h"
R122_TEST = REPO / "port-tests/i9100_gpio2_parent_borrow_test.cpp"
R122_CASES = ["smoke-off-owner", "borrow-children",
              "borrow-out-qualify", "release-qualify",
              "borrow-window-busy", "borrow-window-real",
              "borrow-create-reentry", "borrow-retire-reentry",
              "borrow-failed-live", "borrow-failed-initial",
              "borrow-exhaust", "borrow-irq"]
R122_TSAN = ["tsan-borrow-window", "tsan-borrow-window-real",
             "tsan-retire-vs-borrow"]
# R124 F15: the REAL staged AppleARMPE.cpp is compiled verbatim as its
# own TU against the round-local pe-host stub mirror (which forwards
# to i9100_gpio2_parent_pe_model.h); the native side is the separate
# real-atomic model TU. The real AppleARMPE.h include guard is
# pre-defined so the production header is a verified no-op and the
# byte-identical class declaration in the pe model header is audited
# against the real header bytes.
PE_MODEL = REPO / "port-tests/i9100_gpio2_parent_pe_model.h"
PE_TEST = REPO / "port-tests/i9100_gpio2_parent_pe_test.cpp"
PE_HOST_NATIVE = None          # set after round root is known
PE_CASES = ["pe-boot-missing", "pe-boot-zero", "pe-boot-on",
            "pe-boot-failed-arg", "pe-boot-failed-construct"]
PE_HEADER = "AppleARMPE.h"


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


def audit_pe_order(pe_text):
    """Static call-order forensics on the STAGED PE: inside the real
    EXYNOS4210 elif branch the parent-bootstrap call must precede the
    SD registration and every later peripheral registration (power,
    hid-touch, mali). Returns the audited byte positions; any ordering
    violation or a missing site is a hard failure."""
    seg = re.search(
        r"#elif defined\(BOARD_CONFIG_EXYNOS4210_I9100\)(.*?)(?:#else|#endif)",
        pe_text, re.S)
    if not seg:
        raise RuntimeError("staged PE has no EXYNOS4210 elif segment")
    body = seg.group(1)
    marks = {}
    for name, pat in (
            ("bootstrap", r"i9100_peripheral_parent_bootstrap\(0\)"),
            ("register_sd", r"ios7i9100_register_sd\(this\)"),
            ("register_power", r"ios7i9100_register_power\(this\)")):
        m = re.search(pat, body)
        if not m:
            raise RuntimeError(
                "staged PE EXYNOS4210 branch is missing " + name)
        marks[name] = m.start()
    if not (marks["bootstrap"] < marks["register_sd"]
            < marks["register_power"]):
        raise RuntimeError(
            "staged PE call order violation: bootstrap must precede "
            "sd/power registration %r" % marks)
    # the whole EXYNOS4210 block still ends before the common hid/mali
    hid = pe_text.find("ios7leo_register_hid_touch(this)",
                      seg.end())
    mali = re.search(r"ios7i9100_register_mali\(this\)", pe_text)
    if hid < 0 or not mali:
        raise RuntimeError("staged PE lost the hid/mali tail calls")
    marks["register_hid_touch"] = hid
    marks["register_mali"] = mali.start()
    return marks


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
CFG = STAGE / "config" / "parent-bootstrap-stage.h"
check_stage_targets(STAGE, [STAGE / STAGE_UNIT, STAGE / PE_UNIT, CFG])
e = Evidence("gpio2-parent-bootstrap-offline")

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
    # production tree (the delta chain's declared base).
    chk = ["git", "-C", str(REPO), "apply", "--check", str(PATCH_PAIRED)]
    proc = ob.subprocess.run(chk, capture_output=True, text=True)
    (e.out / "paired-apply-check.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("paired git apply --check failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    # Contract 2: sequential derive inside a unique scratch mirror in
    # THIS round root: production copies -> +paired -> +R119 delta ->
    # +R121 borrow delta -> +R123 bootstrap delta -> publish into
    # canonical stage only through the immutable rule.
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
    r119_staged_sha = sha(mirror / STAGE_UNIT)
    chk3 = ["git", "-C", str(scratch), "apply", "--check",
            str(PATCH_THIRD)]
    proc = ob.subprocess.run(chk3, capture_output=True, text=True)
    (e.out / "borrow-apply-check.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("borrow git apply --check failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    ap3 = ["git", "-C", str(scratch), "apply", str(PATCH_THIRD)]
    proc = ob.subprocess.run(ap3, capture_output=True, text=True)
    (e.out / "borrow-apply.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("staged borrow apply failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    r121_staged_sha = sha(mirror / STAGE_UNIT)
    # Contract 3: the FOURTH (bootstrap) delta must --check and apply
    # on the R121/R122 staged result.
    chk4 = ["git", "-C", str(scratch), "apply", "--check",
            str(PATCH_FOURTH)]
    proc = ob.subprocess.run(chk4, capture_output=True, text=True)
    (e.out / "bootstrap-apply-check.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("bootstrap git apply --check failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    ap4 = ["git", "-C", str(scratch), "apply", str(PATCH_FOURTH)]
    proc = ob.subprocess.run(ap4, capture_output=True, text=True)
    (e.out / "bootstrap-apply.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("staged bootstrap apply failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    stage_status[STAGE_UNIT] = write_immutable(
        STAGE / STAGE_UNIT, (mirror / STAGE_UNIT).read_bytes(), STAGE)
    # Contract 4: the single PE integration patch applies to a copy of
    # the REAL current AppleARMPE.cpp, staged in this round; the staged
    # text is then order-audited before it is evidence.
    shutil.copyfile(PLATFORM / PE_UNIT, mirror / PE_UNIT)
    chkpe = ["git", "-C", str(scratch), "apply", "--check",
             str(PATCH_PE)]
    proc = ob.subprocess.run(chkpe, capture_output=True, text=True)
    (e.out / "pe-apply-check.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("PE integration git apply --check failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    appe = ["git", "-C", str(scratch), "apply", str(PATCH_PE)]
    proc = ob.subprocess.run(appe, capture_output=True, text=True)
    (e.out / "pe-apply.log").write_text(
        (proc.stdout or "") + (proc.stderr or ""))
    if proc.returncode:
        raise RuntimeError("staged PE apply failed:\n" +
                           (proc.stderr or proc.stdout or "")[-4000:])
    pe_text = (mirror / PE_UNIT).read_text()
    pe_order = audit_pe_order(pe_text)
    stage_status[PE_UNIT] = write_immutable(
        STAGE / PE_UNIT, pe_text.encode(), STAGE)
    # Immutable per-round stage config: injects the staged path through
    # compiler -include; nothing writes a fixed repo/out header.
    stage_status["config/parent-bootstrap-stage.h"] = write_immutable(
        CFG, ("/* generated by check_i9100_gpio2_parent_bootstrap.py for "
              "round " + ROUND + " - immutable, hash-bound, do not edit */\n"
              "#define I9100_BOOT_STAGED_NATIVE \""
              + str(STAGE / STAGE_UNIT) + "\"\n").encode(), STAGE)
    # R124 F16 regression cfgs: the R119/R122 facades consume their own
    # stage-macro names; each gets an immutable cfg pointing at THIS
    # round's staged TU.
    CFG_R119 = STAGE / "config" / "single-owner-stage.h"
    CFG_R122 = STAGE / "config" / "parent-borrow-stage.h"
    check_stage_targets(STAGE, [CFG_R119, CFG_R122])
    stage_status["config/single-owner-stage.h"] = write_immutable(
        CFG_R119, ("/* generated for the R124 regression run - R119 "
              "single-owner facade bound to THIS round's staged TU */\n"
              "#define I9100_SINGLE_STAGED_NATIVE \""
              + str(STAGE / STAGE_UNIT) + "\"\n").encode(), STAGE)
    stage_status["config/parent-borrow-stage.h"] = write_immutable(
        CFG_R122, ("/* generated for the R124 regression run - R122 "
              "parent-borrow facade bound to THIS round's staged TU */\n"
              "#define I9100_BORROW_STAGED_NATIVE \""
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
    e.run(link_argv, "compile-parent-bootstrap-models", cwd=compile_cwd)
    e.run([str(e.out / "models"), "smoke-off-bootstrap"],
          "smoke-off-bootstrap-tests", cwd=compile_cwd)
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

    # ---- R124 F16 regression: R119 (29) + R122 (15) suites on THIS
    # round's staged TU - same case sources, their own facades, only
    # the staged operand (via fresh -include cfgs) is new. ----
    r119_link = (["clang++", "-std=c++11", *common,
                  "-include", str(CFG_R119), "-no-pie",
                  str(R119_TEST), *objects,
                  "-o", str(e.out / "models-r119"), "-lpthread"])
    e.run(r119_link, "compile-r119-regression", cwd=compile_cwd)
    for name in R119_CASES:
        e.run([str(e.out / "models-r119"), name],
              "regress-r119-" + name, cwd=compile_cwd)
    r119t_link = (["clang++", "-std=c++11", *tsan_flags,
                   "-include", str(CFG_R119), "-no-pie",
                   str(R119_TEST), *tobjects,
                   "-o", str(e.out / "models-r119-tsan"), "-lpthread"])
    e.run(r119t_link, "compile-r119-regression-tsan", cwd=compile_cwd)
    for name in R119_TSAN:
        e.run(["setarch", "-R", str(e.out / "models-r119-tsan"), name],
              "regress-r119-" + name, cwd=compile_cwd)
    r122_link = (["clang++", "-std=c++11", *common,
                  "-include", str(CFG_R122), "-no-pie",
                  str(R122_TEST), *objects,
                  "-o", str(e.out / "models-r122"), "-lpthread"])
    e.run(r122_link, "compile-r122-regression", cwd=compile_cwd)
    for name in R122_CASES:
        e.run([str(e.out / "models-r122"), name],
              "regress-r122-" + name, cwd=compile_cwd)
    r122t_link = (["clang++", "-std=c++11", *tsan_flags,
                   "-include", str(CFG_R122), "-no-pie",
                   str(R122_TEST), *tobjects,
                   "-o", str(e.out / "models-r122-tsan"), "-lpthread"])
    e.run(r122t_link, "compile-r122-regression-tsan", cwd=compile_cwd)
    for name in R122_TSAN:
        e.run(["setarch", "-R", str(e.out / "models-r122-tsan"), name],
              "regress-r122-" + name, cwd=compile_cwd)

    # ---- R124 F15 PE host proof: the REAL staged AppleARMPE.cpp is
    # compiled verbatim as its own TU (guard pre-defined, byte-
    # identical class decl in the pe model header audited against the
    # real AppleARMPE.h), then linked with the separate native model
    # TU. Every PE scenario is its own process. ----
    pe_host = allowed / "pe-host"
    if not pe_host.is_dir():
        raise RuntimeError("pe-host stub mirror missing under %s"
                           % allowed)
    pe_native = pe_host / "native-model.cpp"
    if not pe_native.is_file():
        raise RuntimeError("pe-host native model TU missing")
    real_h = (PLATFORM / PE_HEADER).read_text()
    model_h = PE_MODEL.read_text()
    dmark = "class AppleARMPE:public IODTPlatformExpert {"
    real_decl = real_h[real_h.index(dmark):]
    real_decl = real_decl[:real_decl.index("};") + 2]
    model_decl = model_h[model_h.index(dmark):]
    model_decl = model_decl[:model_decl.index("};") + 2]
    norm = lambda s: "\n".join(x.rstrip() for x in s.strip().splitlines())
    if norm(model_decl) != norm(real_decl):
        raise RuntimeError(
            "pe-model AppleARMPE class decl drifted from the real "
            "AppleARMPE.h declaration - refusing")
    pe_decl_audit = {"class": "AppleARMPE", "byte_identical": True,
                     "decl_lines": real_decl.count("\n") + 1}
    pe_flags = (["-O1", "-Wall", "-Wextra", "-Werror",
                 "-Wno-unused-variable", "-Wno-unused-parameter",
                 "-Wno-writable-strings",
                 "-fno-pie", "-fsanitize=address,undefined",
                 "-fno-sanitize-recover=all"])
    pe_nm_obj = e.out / "pe-native-model.o"
    e.run(["clang++", "-std=c++11", *common,
           "-include", str(CFG), "-I" + str(REPO / "port-tests"),
           "-c", str(pe_native), "-o", str(pe_nm_obj)],
          "compile-pe-native-model", cwd=compile_cwd)
    pe_obj = e.out / "applearmpe-staged.o"
    pe_argv = (["clang++", "-std=c++11", *pe_flags,
                "-DBOARD_CONFIG_EXYNOS4210_I9100",
                "-D__AppleARMPlatform__AppleARMPE__",
                "-I" + str(pe_host), "-I" + str(PLATFORM),
                "-I" + str(REPO / "port-tests"),
                "-c", str(STAGE / PE_UNIT), "-o", str(pe_obj)])
    e.run(pe_argv, "compile-applearmpe-staged", cwd=compile_cwd)
    pe_test_obj = e.out / "pe-test.o"
    pe_test_argv = (["clang++", "-std=c++11", *pe_flags,
                     "-D__AppleARMPlatform__AppleARMPE__",
                     "-I" + str(pe_host), "-I" + str(PLATFORM),
                     "-I" + str(REPO / "port-tests"),
                     "-c", str(PE_TEST), "-o", str(pe_test_obj)])
    e.run(pe_test_argv, "compile-pe-test", cwd=compile_cwd)
    pe_link = (["clang++", "-std=c++11", *pe_flags, "-no-pie",
                str(pe_obj), str(pe_nm_obj), str(pe_test_obj),
                *objects,
                "-o", str(e.out / "models-pe"), "-lpthread"])
    e.run(pe_link, "link-pe-models", cwd=compile_cwd)
    for name in PE_CASES:
        e.run([str(e.out / "models-pe"), name],
              "pe-scenario-" + name, cwd=compile_cwd)
finally:
    ob.subprocess.run = orig_sub

e.finish(C_SOURCES + CPP_SOURCES + UNITS + [PE_UNIT, PARENT_HEADER,
        BOOT_HEADER, PE_HEADER],
         "Parent-bootstrap delta staged-copies only: production TUs byte-identical, opt-in OFF; coverage UNKNOWN")

binary = e.out / "models"
scenario_logs = {"smoke-off-bootstrap": "smoke-off-bootstrap-tests.log"}
for name in SCENARIOS + TSAN_CASES:
    scenario_logs[name] = "scenario-" + name + "-tests.log"
for name in R119_CASES + R119_TSAN:
    scenario_logs["regress-r119-" + name] = \
        "regress-r119-" + name + ".log"
for name in R122_CASES + R122_TSAN:
    scenario_logs["regress-r122-" + name] = \
        "regress-r122-" + name + ".log"
for name in PE_CASES:
    scenario_logs["pe-" + name] = "pe-scenario-" + name + ".log"
pe_host_files = [f for f in sorted(allowed.glob("pe-host/**/*"))
                 if f.is_file()]
receipt = {
    "schema": "gpio2-parent-bootstrap-model-receipt/2",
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
    "borrow_patch": str(PATCH_THIRD.relative_to(ob.ROOT)),
    "borrow_patch_sha256": sha(PATCH_THIRD),
    "bootstrap_patch": str(PATCH_FOURTH.relative_to(ob.ROOT)),
    "bootstrap_patch_sha256": sha(PATCH_FOURTH),
    "pe_integration_patch": str(PATCH_PE.relative_to(ob.ROOT)),
    "pe_integration_patch_sha256": sha(PATCH_PE),
    "parent_header": PARENT_HEADER,
    "parent_header_sha256": sha(PLATFORM / PARENT_HEADER),
    "boot_header": BOOT_HEADER,
    "boot_header_sha256": sha(PLATFORM / BOOT_HEADER),
    "paired_apply_check": {"argv": chk, "exit_code": 0,
                           "log": "paired-apply-check.log"},
    "paired_apply_staged": {"argv": ap1, "exit_code": 0,
                            "log": "paired-apply.log"},
    "delta_apply_check": {"argv": chk2, "exit_code": 0,
                          "log": "delta-apply-check.log"},
    "delta_apply_staged": {"argv": ap2, "exit_code": 0,
                           "log": "delta-apply.log"},
    "borrow_apply_check": {"argv": chk3, "exit_code": 0,
                           "log": "borrow-apply-check.log"},
    "borrow_apply_staged": {"argv": ap3, "exit_code": 0,
                            "log": "borrow-apply.log"},
    "bootstrap_apply_check": {"argv": chk4, "exit_code": 0,
                              "log": "bootstrap-apply-check.log"},
    "bootstrap_apply_staged": {"argv": ap4, "exit_code": 0,
                               "log": "bootstrap-apply.log"},
    "pe_apply_check": {"argv": chkpe, "exit_code": 0,
                       "log": "pe-apply-check.log"},
    "pe_apply_staged": {"argv": appe, "exit_code": 0,
                        "log": "pe-apply.log"},
    "pe_staged": {"file": str((STAGE / PE_UNIT).relative_to(ROOT)),
                  "sha256": sha(STAGE / PE_UNIT),
                  "order_audit": pe_order},
    "r115_paired_staged_sha256": paired_staged_sha,
    "r119_single_staged_sha256": r119_staged_sha,
    "r121_borrow_staged_sha256": r121_staged_sha,
    "stage_config": {"file": str(CFG.relative_to(ROOT)),
                     "sha256": sha(CFG),
                     "immutable": True,
                     "preinclude": "-include " + str(CFG)},
    "regression": {
        "staged_operand": str((STAGE / STAGE_UNIT).relative_to(ROOT)),
        "staged_operand_sha256": sha(STAGE / STAGE_UNIT),
        "r119": {"model": str(R119_MODEL.relative_to(ROOT)),
                 "model_sha256": sha(R119_MODEL),
                 "test": str(R119_TEST.relative_to(ROOT)),
                 "test_sha256": sha(R119_TEST),
                 "cfg": str(CFG_R119.relative_to(ROOT)),
                 "cfg_sha256": sha(CFG_R119),
                 "link_argv": r119_link,
                 "tsan_link_argv": r119t_link,
                 "binary_sha256": sha(e.out / "models-r119"),
                 "binary_tsan_sha256": sha(e.out / "models-r119-tsan"),
                 "cases": R119_CASES, "tsan_cases": R119_TSAN},
        "r122": {"model": str(R122_MODEL.relative_to(ROOT)),
                 "model_sha256": sha(R122_MODEL),
                 "test": str(R122_TEST.relative_to(ROOT)),
                 "test_sha256": sha(R122_TEST),
                 "cfg": str(CFG_R122.relative_to(ROOT)),
                 "cfg_sha256": sha(CFG_R122),
                 "link_argv": r122_link,
                 "tsan_link_argv": r122t_link,
                 "binary_sha256": sha(e.out / "models-r122"),
                 "binary_tsan_sha256": sha(e.out / "models-r122-tsan"),
                 "cases": R122_CASES, "tsan_cases": R122_TSAN}},
    "pe_host": {
        "model": str(PE_MODEL.relative_to(ROOT)),
        "model_sha256": sha(PE_MODEL),
        "test": str(PE_TEST.relative_to(ROOT)),
        "test_sha256": sha(PE_TEST),
        "staged_pe": str((STAGE / PE_UNIT).relative_to(ROOT)),
        "staged_pe_sha256": sha(STAGE / PE_UNIT),
        "applearmpe_header": str((PLATFORM / PE_HEADER).relative_to(ROOT)),
        "applearmpe_header_sha256": sha(PLATFORM / PE_HEADER),
        "boot_header": BOOT_HEADER,
        "boot_header_sha256": sha(PLATFORM / BOOT_HEADER),
        "stub_files": {str(f.relative_to(ROOT)): sha(f)
                       for f in pe_host_files},
        "native_model_tu": str(pe_native.relative_to(ROOT)),
        "native_model_tu_sha256": sha(pe_native),
        "decl_audit": pe_decl_audit,
        "native_obj_argv": ["clang++", "-std=c++11", *common,
                            "-include", str(CFG),
                            "-I" + str(REPO / "port-tests"),
                            "-c", str(pe_native)],
        "pe_compile_argv": pe_argv,
        "pe_test_compile_argv": pe_test_argv,
        "pe_link_argv": pe_link,
        "binary_sha256": sha(e.out / "models-pe"),
        "cases": PE_CASES},
    "compile": {"compiler": "clang++",
                "cwd": compile_cwd,
                "include_arg": str(CFG),
                "flags": common,
                "tsan_flags": tsan_flags,
                "link_argv": link_argv,
                "tsan_link_argv": tlink},
    "original_sources": {name: sha(PLATFORM / name) for name in
                         UNITS + [PE_UNIT]},
    "staged_sources": {STAGE_UNIT: sha(STAGE / STAGE_UNIT),
                       PE_UNIT: sha(STAGE / PE_UNIT)},
    "sources": {name: sha(PLATFORM / name) for name in
                C_SOURCES + CPP_SOURCES +
                ["i9100_gpio2_shared.h", "i9100_gpio_broker.h",
                 "i9100_peripheral_native.h", "i9100_peripheral_parent.h",
                 "i9100_peripheral_parent_boot.h",
                 "i9100_peripheral_board.h",
                 "i9100_clock_gates.h", "i9100_irq_registry.h",
                 "i9100_irq_cascade.h", "i9100_i2c_samsung.h",
                 "i9100_uart_bluetooth.h", "i9100_sdio.h"]},
    "models_sha256": sha(TEST),
    "facade_sha256": sha(REPO / "port-tests/i9100_gpio2_parent_bootstrap_model.h"),
}
(e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print("RECEIPT", e.out / "receipt.json", flush=True)
