#!/usr/bin/env python3
"""Independent byte-chain binding check for the R124 PARENT-BOOTSTRAP
delivery (the regenerated fourth unapplied default-OFF delta patch -
R124 fixes the failed-bootstrap latch so a bootstrap winner that
STARTED construction records FAILED while still holding the CREATING
reservation, adds the post-reservation FAILED re-check that closes
the stale-ON-reader reopen window, and proves the pre-publish pin
interleave - plus the same unapplied PE integration patch that calls
it early inside the real EXYNOS4210 AppleARMPE branch).

R124 is single-round: the MODEL evidence (including the R119+R122
regression suites bound to THIS round's staged operand and the F15
PE host proof that compiles the REAL staged AppleARMPE.cpp verbatim),
the FOUR-patch staged derivation, the staged PE and the ARM compile
closure/kernel are all this round's. The ARM baseline is the R121
link (kernel dfde4edb, 8,657,360B, 884 inputs); R124 substitutes TWO
objects in the same slots - native slot 803 and PE slot 817 - 2R0A,
the SD slot (701) and the other 882 inputs byte-identical in order.
Provenance is bound explicitly: --r121-closure points at the R121
closure json whose evidence_dir, kernel sha/bytes are cross-checked
against the base link. F09: every compile/replay SOURCE copy lives
under _relay/rounds/R124/ - the closure must bind the canonical
staged files themselves as the compiled operands, with the replay
scratch inside the round root; no repo out/ source copies are
permitted or expected. The production headers
i9100_peripheral_parent.h / i9100_peripheral_parent_boot.h are bound
as receipt inputs and as real compile deps in BOTH .d maps.

This checker does NOT trust recorded booleans. For the given round it
recomputes, from live bytes on disk:

  patch chain      : receipt.paired/delta/borrow/bootstrap/pe patch
                     SHAs == live patch bytes == the closure's
                     recorded SHAs; in-memory hunk replay:
                     production native + paired native section == the
                     R115 canonical staged; + R119 delta == the R119
                     canonical staged; + borrow == the R121 canonical
                     staged; + bootstrap == the STAGED bytes exactly;
                     production AppleARMPE.cpp + integration section
                     == the staged PE bytes exactly, and the staged
                     PE order forensics (bootstrap before sd/power
                     inside the EXYNOS4210 branch, before the common
                     hid/mali tail) re-verify on live text.
  production state : the native/SD/PE production TUs still hash to
                     the recorded originals (nothing applied), in the
                     receipt AND the kernel manifest sources; both
                     headers hash to the receipt records and are
                     recorded closure deps.
  model receipt    : schema gpio2-parent-bootstrap-model-receipt/2;
                     manifest.result == PASS and hardware_tested
                     false; sources{} re-hashed; receipt binds the
                     produced binaries, every recorded run's exit
                     code and argv, EVERY emitted scenario log (exact
                     set, verbatim pass lines), the SHA maps, the
                     apply records (five check+apply pairs), the
                     generated stage configs, the actual -include
                     compile argv (asan and tsan), the test/facade
                     SHAs, and the staged PE audit.
  regression       : the R119+R122 model/test pairs hash to live
                     bytes; each generated -include cfg lives inside
                     THIS round's staged dir, hashes to the receipt,
                     and names THIS round's staged operand; each
                     recorded link argv actually carries that cfg
                     and that suite's test source; the staged operand
                     record equals the live staged bytes.
  pe host          : the PE model/test pair hashes to live bytes;
                     every pe-host stub mirror file resolves inside
                     THIS round root and hashes to the receipt; the
                     class-decl audit re-runs against the real
                     AppleARMPE.h bytes; the recorded PE compile argv
                     carries the canonical staged PE operand verbatim
                     plus the board and header-guard defines; the PE
                     binary hashes to the receipt record; the PE case
                     set is exact.
  compile closure  : exactly two replace roles (native + PE);
                     command_sha256 == sha256(json.dumps(command));
                     each .cpo/.d in the link evidence dir hashes to
                     the recorded SHAs; each .d's real project-dep
                     path set equals the recorded `after` keys; EVERY
                     after dep is covered by `before` with an
                     identical hash; every recorded dep resolves
                     inside the project root and still hashes; the
                     recorded after entry for each CANONICAL staged
                     path equals that staged SHA and the live staged
                     bytes; the boot header is a recorded after dep
                     in BOTH units hashing to live bytes; each
                     compile argv carries exactly its canonical
                     staged source operand; the closure's staged/
                     compile-stage/replay/intermediate SHAs all equal
                     live bytes and the replay scratch dir resolves
                     inside the round root.
  kernel link      : manifest.result == PASS, hardware_tested false,
                     complete_kernel_link true; mach_kernel.sys hashes
                     to linked_kernel_sha256 and is kernel_bytes long;
                     the closure's recorded kernel sha/bytes/counts
                     and replaced/appended maps equal the manifest's;
                     every frozen-final input is re-hashed/re-sized
                     and its %04d- prefix matches its index; the
                     native slot carries the native object, the PE
                     slot carries the PE object, every other slot
                     stays byte-identical vs the R121 base freeze IN
                     ORDER (SD slot included); the base manifest
                     binds the R121 closure (round R121, matching
                     evidence_dir, kernel sha/bytes/counts).

Every filesystem path handed to this checker or loaded from evidence
must resolve inside the project root; symlink escapes are rejected.
What this proves: byte drift or wrong binding anywhere in the recorded
chain is detected, and the staged sources are provably
production+paired+delta+borrow+bootstrap (native) and
production+integration (PE). It does NOT prove the evidence was
produced by an honest run, does not re-execute compiles, and does not
claim hardware correctness.
"""
import argparse, hashlib, json, re
from pathlib import Path
from i9100_offline_build import REPO, ROOT, PLATFORM

PATCH_PAIRED = REPO / "port-tests/i9100_gpio2_shared_adapters.patch"
PATCH_DELTA = REPO / "port-tests/i9100_gpio2_single_owner.patch"
PATCH_THIRD = REPO / "port-tests/i9100_gpio2_parent_borrow.patch"
PATCH_FOURTH = REPO / "port-tests/i9100_gpio2_parent_bootstrap.patch"
PATCH_PE = REPO / "port-tests/i9100_gpio2_parent_bootstrap_integration.patch"
UNITS = ("i9100_peripheral_native.cpp", "IOS7I9100SDMMC.cpp")
STAGE_UNIT = "i9100_peripheral_native.cpp"
PE_UNIT = "AppleARMPE.cpp"
PARENT_HEADER = "i9100_peripheral_parent.h"
BOOT_HEADER = "i9100_peripheral_parent_boot.h"
PLATFORM_REL = "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"
R115_STAGE = ROOT / "_relay/rounds/R115/staged"
R119_STAGE = ROOT / "_relay/rounds/R119/staged"
R121_STAGE = ROOT / "_relay/rounds/R121/staged"
R121_CLOSURE = ROOT / "_relay/rounds/R121/r121-compile-closure.json"
MODELS = "i9100_gpio2_parent_bootstrap_test.cpp"
FACADE = "i9100_gpio2_parent_bootstrap_model.h"
MODEL_SCHEMA = "gpio2-parent-bootstrap-model-receipt/2"
R119_MODEL = "i9100_gpio2_single_owner_model.h"
R119_TEST = "i9100_gpio2_single_owner_test.cpp"
R119_CASES = ("smoke-off", "single-on", "single-second-busy",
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
              "failed-nested-destroy", "failed-lease-hold")
R119_TSAN = ("tsan-two-constructors", "tsan-retire-vs-create")
R122_MODEL = "i9100_gpio2_parent_borrow_model.h"
R122_TEST = "i9100_gpio2_parent_borrow_test.cpp"
R122_CASES = ("smoke-off-owner", "borrow-children",
              "borrow-out-qualify", "release-qualify",
              "borrow-window-busy", "borrow-window-real",
              "borrow-create-reentry", "borrow-retire-reentry",
              "borrow-failed-live", "borrow-failed-initial",
              "borrow-exhaust", "borrow-irq")
R122_TSAN = ("tsan-borrow-window", "tsan-borrow-window-real",
             "tsan-retire-vs-borrow")
PE_MODEL = "i9100_gpio2_parent_pe_model.h"
PE_TEST = "i9100_gpio2_parent_pe_test.cpp"
PE_CASES = ("pe-boot-missing", "pe-boot-zero", "pe-boot-on",
            "pe-boot-failed-arg", "pe-boot-failed-construct")
PE_HEADER = "AppleARMPE.h"
C_SOURCES = ("i9100_gpio_broker.c", "i9100_clock_gates.c",
             "i9100_irq_registry.c", "i9100_peripheral_board.c",
             "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_irq_cascade.c")
CPP_SOURCES = ("i9100_gpio2_shared.cpp",)
CONTRACT_HEADERS = ("i9100_gpio2_shared.h", "i9100_gpio_broker.h",
                    "i9100_peripheral_native.h", PARENT_HEADER,
                    BOOT_HEADER,
                    "i9100_peripheral_board.h", "i9100_clock_gates.h",
                    "i9100_irq_registry.h", "i9100_irq_cascade.h",
                    "i9100_i2c_samsung.h", "i9100_uart_bluetooth.h",
                    "i9100_sdio.h")
SCENARIOS = ("boot-zero", "boot-illegal", "boot-missing-gates",
             "boot-missing-single", "boot-gate-off", "boot-on",
             "boot-children-broker", "boot-unpinned-owner",
             "boot-after-legacy", "boot-out-qualify", "boot-irq",
             "boot-failalloc", "boot-failed-teardown",
             "boot-latch-drift", "boot-release-immune",
             "boot-winner-window", "boot-pin-window",
             "boot-fail-window", "boot-fail-reopen",
             "boot-fail-gate-inside", "boot-double")
TSAN_CASES = ("tsan-boot-winner", "tsan-boot-double")
# Kernel-lifetime residual lines are emitted only where a bootstrap
# winner actually published a parent; the recorded count is the
# deterministic kernel-lifetime debt, the owner address is normalized.
RESIDUAL = {"boot-children-broker": 35, "boot-double": 35,
            "boot-latch-drift": 35, "boot-on": 35,
            "boot-out-qualify": 35, "boot-pin-window": 35,
            "boot-release-immune": 35, "boot-unpinned-owner": 35,
            "boot-winner-window": 35}
TSAN_RESIDUAL = {"tsan-boot-winner": 35}
EXPECTED_LOGS = {"smoke-off-bootstrap-tests.log":
                 ("SMOKE off-bootstrap ok",)}
for _s in SCENARIOS:
    lines = ()
    if _s in RESIDUAL:
        lines += ("RESIDUAL allocs=%d root=1 children=1 owner=set"
                  % RESIDUAL[_s],)
    if _s == "boot-failalloc":
        EXPECTED_LOGS["scenario-" + _s + "-tests.log"] = lines + (
            "SCENARIO boot-failalloc ok depths=35",)
    else:
        EXPECTED_LOGS["scenario-" + _s + "-tests.log"] = lines + (
            "SCENARIO " + _s + " ok",)
for _s in TSAN_CASES:
    lines = ()
    if _s in TSAN_RESIDUAL:
        lines += ("RESIDUAL allocs=%d root=1 children=1 owner=set"
                  % TSAN_RESIDUAL[_s],)
    EXPECTED_LOGS["scenario-" + _s + "-tests.log"] = lines + (
        "TSAN " + _s[len("tsan-"):] + " ok",)
# ---- R124 F16 regression log contracts (own suites, own pass lines)
for _s in R119_CASES:
    name = "regress-r119-" + _s + ".log"
    if _s == "smoke-off":
        EXPECTED_LOGS[name] = ("SMOKE off-legacy ok",)
    elif _s.startswith("needs-shared-"):
        EXPECTED_LOGS[name] = (
            "SCENARIO single-" + _s + " ok",)
    else:
        EXPECTED_LOGS[name] = ("SCENARIO " + _s + " ok",)
for _s in R119_TSAN:
    EXPECTED_LOGS["regress-r119-" + _s + ".log"] = (
        "TSAN " + _s[len("tsan-"):] + " ok",)
for _s in R122_CASES:
    name = "regress-r122-" + _s + ".log"
    if _s == "smoke-off-owner":
        EXPECTED_LOGS[name] = ("SMOKE off-owner ok",)
    else:
        EXPECTED_LOGS[name] = ("SCENARIO " + _s + " ok",)
for _s in R122_TSAN:
    EXPECTED_LOGS["regress-r122-" + _s + ".log"] = (
        "TSAN " + _s[len("tsan-"):] + " ok",)
for _s in PE_CASES:
    EXPECTED_LOGS["pe-scenario-" + _s + ".log"] = (
        "SCENARIO " + _s + " ok",)


def fail(msg):
    raise RuntimeError(msg)


def sha_path(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def inside(path, what):
    """Resolve path; reject anything escaping the project root."""
    p = Path(path)
    if not p.is_absolute():
        p = ROOT / p
    rp = p.resolve()
    try:
        rp.relative_to(ROOT)
    except ValueError:
        fail("path escapes project root (%s): %s" % (what, path))
    return rp


def load_json(path, what):
    return json.loads(inside(path, what).read_text())


def dep_paths(body):
    text = body.split(":", 1)[1].replace("\\\n", " ")
    return [d.strip() for d in text.split() if d.strip()]


def resolve_dep(dep):
    p = Path(dep)
    if not p.is_absolute():
        p = PLATFORM / dep if (PLATFORM / dep).is_file() else REPO / dep
    return p.resolve()


def patch_sections(patch_text):
    """Split a multi-file unified diff into {new_path: section_text}."""
    sections = {}
    current = None
    for line in patch_text.splitlines(keepends=True):
        if line.startswith(("diff --git ", "index ", "--- a/")):
            current = None
        elif line.startswith("+++ b/"):
            current = line[len("+++ b/"):].strip()
            sections[current] = []
        elif current is not None:
            sections[current].append(line)
    return sections


def real_round_root(round_tag):
    """Validate the round label (ASCII R<digits>) and return the real
    round dir resolved - a genuine direct child of the resolved
    _relay/rounds root, never a symlink or traversal."""
    if not re.fullmatch(r"R[0-9]+", round_tag or ""):
        fail("round must match R<digits> (got %r)" % round_tag)
    rr = (ROOT / "_relay/rounds").resolve()
    rd = rr / round_tag
    if rd.is_symlink():
        fail("round dir %s is a symlink - refusing" % rd)
    rp = rd.resolve()
    if rp.parent != rr or rp.name != round_tag:
        fail("round dir %s does not resolve to a direct child of %s"
             % (rd, rr))
    if not rp.is_dir():
        fail("round dir %s does not exist" % rd)
    return rp


def check_stage_targets(stage, targets):
    """Every canonical stage file must resolve strictly inside the
    resolved stage dir - directory-component and leaf symlink escapes
    refused."""
    for t in targets:
        t = Path(t)
        resolved = t.resolve()
        if not str(resolved).startswith(str(stage) + "/"):
            fail("stage target %s resolves outside %s" % (t, stage))
        cur = stage
        for part in t.relative_to(stage).parts:
            cur = cur / part
            if cur.is_symlink():
                fail("stage target component %s is a symlink" % cur)


def apply_patch_on_copy(target_text, section_lines):
    """Apply one file's hunk section (context verified) to in-memory
    text; returns the patched text. Rejects on any mismatch."""
    lines = target_text.splitlines(keepends=True)
    out = []
    cursor = 0
    matched = False
    for h in re.finditer(
            r"@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@\n"
            r"((?:[ \-+\\].*\n?)*)", "".join(section_lines)):
        matched = True
        start, body = int(h.group(1)) - 1, h.group(5)
        if start < cursor:
            fail("patch hunks overlap/out of order")
        out.extend(lines[cursor:start])
        i = start
        for pl in body.splitlines(keepends=True):
            tag, text = pl[0], pl[1:]
            if tag == "\\":
                continue
            if tag == " ":
                if i >= len(lines) or lines[i] != text:
                    fail("patch context mismatch at line %d" % (i + 1))
                out.append(lines[i])
                i += 1
            elif tag == "-":
                if i >= len(lines) or lines[i] != text:
                    fail("patch remove mismatch at line %d" % (i + 1))
                i += 1
            elif tag == "+":
                out.append(text)
            else:
                fail("unknown patch line tag %r" % tag)
        cursor = i
    if not matched:
        fail("no hunks found in patch section")
    out.extend(lines[cursor:])
    return "".join(out)


def audit_pe_order(pe_text):
    """Re-run the staged-PE order forensics on live text and return
    the real byte positions; the recorded audit must equal them."""
    seg = re.search(
        r"#elif defined\(BOARD_CONFIG_EXYNOS4210_I9100\)(.*?)(?:#else|#endif)",
        pe_text, re.S)
    if not seg:
        fail("staged PE has no EXYNOS4210 elif segment")
    body = seg.group(1)
    marks = {}
    for name, pat in (
            ("bootstrap", r"i9100_peripheral_parent_bootstrap\(0\)"),
            ("register_sd", r"ios7i9100_register_sd\(this\)"),
            ("register_power", r"ios7i9100_register_power\(this\)")):
        m = re.search(pat, body)
        if not m:
            fail("staged PE EXYNOS4210 branch is missing " + name)
        marks[name] = m.start()
    if not (marks["bootstrap"] < marks["register_sd"]
            < marks["register_power"]):
        fail("staged PE call order violation %r" % marks)
    hid = pe_text.find("ios7leo_register_hid_touch(this)", seg.end())
    mali = re.search(r"ios7i9100_register_mali\(this\)", pe_text)
    if hid < 0 or not mali:
        fail("staged PE lost the hid/mali tail calls")
    marks["register_hid_touch"] = hid
    marks["register_mali"] = mali.start()
    return marks


def audit_pe_decl(real_h_text, model_h_text):
    """Re-run the byte-identical class-decl audit on live bytes."""
    dmark = "class AppleARMPE:public IODTPlatformExpert {"
    real_decl = real_h_text[real_h_text.index(dmark):]
    real_decl = real_decl[:real_decl.index("};") + 2]
    model_decl = model_h_text[model_h_text.index(dmark):]
    model_decl = model_decl[:model_decl.index("};") + 2]
    norm = lambda s: "\n".join(
        x.rstrip() for x in s.strip().splitlines())
    if norm(model_decl) != norm(real_decl):
        fail("pe-model AppleARMPE class decl drifted from the real "
             "AppleARMPE.h declaration")
    return {"class": "AppleARMPE", "byte_identical": True,
            "decl_lines": real_decl.count("\n") + 1}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--round", required=True,
                    help="Relay round tag the evidence belongs to")
    ap.add_argument("--stage-dir", default=None,
                    help="Canonical staged dir (default "
                         "_relay/rounds/<round>/staged; must live "
                         "inside that round directory)")
    ap.add_argument("--model", type=Path, required=True,
                    help="Model evidence dir (manifest+binary+receipt)")
    ap.add_argument("--closure", type=Path, required=True,
                    help="This round's compile-closure json")
    ap.add_argument("--kernel", type=Path, required=True,
                    help="Link evidence dir")
    ap.add_argument("--r121-closure", type=Path,
                    default=R121_CLOSURE,
                    help="R121 closure json - explicit provenance for "
                         "the base link (kernel dfde4edb)")
    ap.add_argument("--closure-round", default="R124",
                    help="Round that OWNS the compile closure/staged "
                         "operand (default R124); the closure json's "
                         "round field must equal this")
    a = ap.parse_args()
    allowed = real_round_root(a.round)
    closure_allowed = real_round_root(a.closure_round)
    if a.stage_dir:
        STAGE = Path(a.stage_dir)
        if not STAGE.is_absolute():
            STAGE = ROOT / STAGE
        STAGE = STAGE.resolve()
    else:
        STAGE = (allowed / "staged").resolve()
    if not str(STAGE).startswith(str(allowed) + "/"):
        fail("--stage-dir must live inside _relay/rounds/" + a.round)
    check_stage_targets(STAGE, [STAGE / STAGE_UNIT, STAGE / PE_UNIT,
                                STAGE / "config/parent-bootstrap-stage.h"])

    # ---- model evidence -------------------------------------------
    mdir = inside(a.model, "model evidence")
    if not mdir.is_relative_to((REPO / "out").resolve()):
        fail("model evidence outside XNU out/: " + str(mdir))
    man = load_json(mdir / "manifest.json", "model manifest")
    if man.get("result") != "PASS" or \
            man.get("hardware_tested") is not False:
        fail("model manifest is not a successful offline record")
    live_names = set(C_SOURCES + CPP_SOURCES + UNITS +
                     (PE_UNIT,) + CONTRACT_HEADERS)
    for n in C_SOURCES + CPP_SOURCES + UNITS + (PE_UNIT,):
        hdr = Path(n).stem + ".h"
        if (PLATFORM / hdr).is_file():
            live_names.add(hdr)
    live = {n: sha_path(PLATFORM / n) for n in live_names}
    model_sources = dict(
        (n, live[n]) for n in C_SOURCES + CPP_SOURCES + UNITS +
        (PE_UNIT,))
    model_sources[PARENT_HEADER] = live[PARENT_HEADER]
    model_sources[BOOT_HEADER] = live[BOOT_HEADER]
    for n in C_SOURCES + CPP_SOURCES + UNITS + (PE_UNIT,):
        hdr = Path(n).stem + ".h"
        if (PLATFORM / hdr).is_file():
            model_sources[hdr] = live[hdr]
    if man.get("sources") != model_sources:
        fail("model source SHA drift vs live bytes")
    receipt = load_json(mdir / "receipt.json", "model receipt")
    if receipt.get("schema") != MODEL_SCHEMA:
        fail("unrecognized model receipt schema")
    if receipt.get("round") != a.round:
        fail("receipt round %r != --round %r"
             % (receipt.get("round"), a.round))
    if receipt.get("stage_dir") != str(STAGE) or \
            receipt.get("stage_dir_relative") != \
            str(STAGE.relative_to(ROOT)):
        fail("receipt stage_dir does not bind the canonical stage")
    if receipt.get("round_root") != str(allowed):
        fail("receipt round_root does not bind the real round dir")
    scratch_rel = receipt.get("scratch_dir")
    if not scratch_rel or \
            not str(scratch_rel).startswith(
                str(allowed.relative_to(ROOT)) + "/"):
        fail("receipt scratch_dir is not inside this round")
    if not isinstance(receipt.get("argv"), list):
        fail("receipt records no argv")
    cfg_rel = receipt.get("stage_config", {}).get("file")
    if not cfg_rel:
        fail("receipt binds no generated stage config")
    cfg = inside(ROOT / cfg_rel, "stage config")
    if not str(cfg).startswith(str(STAGE) + "/"):
        fail("stage config escapes the canonical stage dir")
    if not cfg.is_file() or \
            sha_path(cfg) != receipt["stage_config"].get("sha256"):
        fail("generated stage config drift vs receipt")
    cfg_text = cfg.read_text()
    if str(STAGE / STAGE_UNIT) not in cfg_text:
        fail("stage config does not point at the canonical stage")
    if "out/i9100-adapters-stage" in cfg_text or \
            "out\\i9100-adapters-stage" in cfg_text:
        fail("stage config references the fixed repo/out path")
    comp = receipt.get("compile")
    if not isinstance(comp, dict) or \
            comp.get("include_arg") != str(cfg) or \
            not isinstance(comp.get("link_argv"), list) or \
            "-include" not in comp["link_argv"] or \
            str(cfg) not in comp["link_argv"] or \
            not isinstance(comp.get("tsan_link_argv"), list) or \
            str(cfg) not in comp["tsan_link_argv"]:
        fail("receipt does not bind the actual -include compile argv")
    if not comp.get("cwd") or not comp.get("flags") or \
            not comp.get("tsan_flags"):
        fail("receipt records no real compiler cwd/flags")
    binary = mdir / "models"
    if not binary.is_file() or binary.stat().st_size == 0:
        fail("model binary missing/empty in evidence dir")
    if sha_path(binary) != receipt.get("binary_sha256"):
        fail("model binary bytes drift vs execution receipt")
    rec_bin = inside(ROOT / receipt["binary"], "receipt binary")
    if not rec_bin.is_file() or \
            sha_path(rec_bin) != receipt["binary_sha256"]:
        fail("receipt binary path does not carry the recorded bytes")
    tbinary = mdir / "models-tsan"
    if not tbinary.is_file() or \
            sha_path(tbinary) != receipt.get("binary_tsan_sha256"):
        fail("tsan binary bytes drift vs execution receipt")
    runs = receipt.get("runs")
    if not isinstance(runs, list) or not runs:
        fail("receipt records no actual subprocess runs")
    if any(r.get("exit_code") != 0 for r in runs):
        fail("receipt records a non-zero exit code")
    run_ok = trun_ok = pe_run_ok = False
    pe_bin_sha = receipt.get("pe_host", {}).get("binary_sha256")
    for r in runs:
        cmd = r.get("command") or []
        for tok in cmd:
            try:
                ran = inside(tok, "run argv")
            except RuntimeError:
                continue
            if ran.is_file():
                rsha = sha_path(ran)
                if rsha == receipt["binary_sha256"]:
                    run_ok = True
                if rsha == receipt["binary_tsan_sha256"]:
                    trun_ok = True
                if pe_bin_sha and rsha == pe_bin_sha:
                    pe_run_ok = True
    if not run_ok or not trun_ok:
        fail("receipt records no run of a bound binary")
    logs = receipt.get("scenario_logs")
    expected_tags = {"smoke-off-bootstrap"} | set(SCENARIOS) | \
        set(TSAN_CASES) | \
        {"regress-r119-" + s for s in R119_CASES + R119_TSAN} | \
        {"regress-r122-" + s for s in R122_CASES + R122_TSAN} | \
        {"pe-" + s for s in PE_CASES}
    if not isinstance(logs, dict) or set(logs) != expected_tags:
        fail("receipt scenario log set is not the exact contract")
    for tag, entry in logs.items():
        name = entry.get("log")
        lp = mdir / name
        if not lp.is_file() or sha_path(lp) != entry.get("sha256"):
            fail("scenario log %s bytes drift vs receipt" % name)
        expected = EXPECTED_LOGS.get(name)
        if expected is None or \
                tuple(lp.read_text(errors="replace").splitlines()) != \
                expected:
            fail("scenario log %s is not the verbatim pass list" % name)
    for tag in ("paired_apply_check", "paired_apply_staged",
                "delta_apply_check", "delta_apply_staged",
                "borrow_apply_check", "borrow_apply_staged",
                "bootstrap_apply_check", "bootstrap_apply_staged",
                "pe_apply_check", "pe_apply_staged"):
        entry = receipt.get(tag)
        if not isinstance(entry, dict) or entry.get("exit_code") != 0:
            fail(tag + " does not record a clean git apply")
        lp = mdir / entry.get("log", "")
        if not lp.is_file():
            fail(tag + " log missing in evidence dir")
    tst_now = sha_path(ROOT / "xnu-S2I9100/port-tests" / MODELS)
    fac_now = sha_path(ROOT / "xnu-S2I9100/port-tests" / FACADE)
    if receipt.get("models_sha256") != tst_now or \
            receipt.get("facade_sha256") != fac_now:
        fail("test/facade SHA drift vs live bytes")
    if receipt.get("parent_header_sha256") != live[PARENT_HEADER]:
        fail("parent header drift vs receipt record")
    if receipt.get("boot_header_sha256") != live[BOOT_HEADER]:
        fail("boot header drift vs receipt record")
    if receipt.get("sources") != {n: live[n] for n in
                                  set(C_SOURCES + CPP_SOURCES +
                                      CONTRACT_HEADERS)}:
        fail("receipt contract sources drift vs live bytes")

    # ---- regression binding: R119+R122 suites on THIS staged TU ---
    reg = receipt.get("regression", {})
    staged_path = STAGE / STAGE_UNIT
    if not staged_path.is_file():
        fail("canonical staged native missing")
    staged_now = sha_path(staged_path)
    if reg.get("staged_operand") != \
            str(staged_path.resolve().relative_to(ROOT)) or \
            reg.get("staged_operand_sha256") != staged_now:
        fail("regression staged operand does not bind live staged "
             "bytes")
    for suite, model_f, test_f, cases, tsan in (
            ("r119", R119_MODEL, R119_TEST,
             R119_CASES, R119_TSAN),
            ("r122", R122_MODEL, R122_TEST,
             R122_CASES, R122_TSAN)):
        srec = reg.get(suite, {})
        if srec.get("model") != "xnu-S2I9100/port-tests/" + model_f or \
                srec.get("model_sha256") != sha_path(
                    ROOT / srec["model"]) or \
                srec.get("test") != "xnu-S2I9100/port-tests/" + test_f \
                or srec.get("test_sha256") != sha_path(
                    ROOT / srec["test"]):
            fail(suite + " model/test pair drift vs live bytes")
        scfg = inside(ROOT / srec.get("cfg", ""),
                      suite + " stage config")
        if not str(scfg).startswith(str(STAGE) + "/"):
            fail(suite + " regression cfg escapes the canonical stage")
        if sha_path(scfg) != srec.get("cfg_sha256"):
            fail(suite + " regression cfg bytes drift vs receipt")
        if str(staged_path) not in scfg.read_text():
            fail(suite + " regression cfg does not name this round's "
                 "staged operand")
        if set(srec.get("cases", [])) != set(cases) or \
                set(srec.get("tsan_cases", [])) != set(tsan):
            fail(suite + " regression case set drift")
        for lkey in ("link_argv", "tsan_link_argv"):
            largv = srec.get(lkey, [])
            if "-include" not in largv or str(scfg) not in largv or \
                    not any(str(t).endswith("/" + test_f)
                            for t in largv):
                fail(suite + " " + lkey + " does not carry cfg+test")
        for bkey, bname in (("binary_sha256",
                             "models-" + suite),
                            ("binary_tsan_sha256",
                             "models-" + suite + "-tsan")):
            bp = mdir / bname
            if not bp.is_file() or sha_path(bp) != srec.get(bkey):
                fail(suite + " " + bname +
                     " bytes drift vs receipt")

    # ---- F15 PE host proof binding --------------------------------
    pe = receipt.get("pe_host", {})
    if pe.get("model") != "xnu-S2I9100/port-tests/" + PE_MODEL or \
            pe.get("model_sha256") != sha_path(ROOT / pe["model"]) or \
            pe.get("test") != "xnu-S2I9100/port-tests/" + PE_TEST or \
            pe.get("test_sha256") != sha_path(ROOT / pe["test"]):
        fail("pe model/test pair drift vs live bytes")
    pe_staged_path = STAGE / PE_UNIT
    pe_staged_now = sha_path(pe_staged_path)
    if pe.get("staged_pe") != \
            str(pe_staged_path.resolve().relative_to(ROOT)) or \
            pe.get("staged_pe_sha256") != pe_staged_now:
        fail("pe staged operand does not bind live staged PE bytes")
    if pe.get("applearmpe_header") != \
            str((PLATFORM / PE_HEADER).resolve().relative_to(ROOT)) \
            or pe.get("applearmpe_header_sha256") != \
            sha_path(PLATFORM / PE_HEADER):
        fail("pe host does not bind the live AppleARMPE.h bytes")
    if pe.get("boot_header_sha256") != live[BOOT_HEADER]:
        fail("pe host boot header record != live bytes")
    stubs = pe.get("stub_files", {})
    if not stubs or len(stubs) < 2:
        fail("pe host records no stub mirror files")
    for rel, rec_sha in stubs.items():
        sp = inside(ROOT / rel, "pe-host stub")
        if not str(sp).startswith(str(allowed) + "/"):
            fail("pe-host stub %s escapes the round root" % rel)
        if not sp.is_file() or sha_path(sp) != rec_sha:
            fail("pe-host stub %s bytes drift vs receipt" % rel)
    nmtu = inside(ROOT / pe.get("native_model_tu", ""),
                  "pe native model TU")
    if not str(nmtu).startswith(str(allowed) + "/") or \
            sha_path(nmtu) != pe.get("native_model_tu_sha256"):
        fail("pe native model TU drift vs receipt")
    if pe.get("decl_audit") != audit_pe_decl(
            (PLATFORM / PE_HEADER).read_text(),
            (ROOT / pe["model"]).read_text()):
        fail("pe class-decl audit does not re-verify on live bytes")
    pcargv = pe.get("pe_compile_argv", [])
    if not any(str(t).endswith("/" + PE_UNIT) and
               str(inside(t, "pe operand")).startswith(
                   str(STAGE) + "/")
               for t in pcargv):
        fail("pe compile argv does not carry the canonical staged "
             "PE operand")
    for want in ("-DBOARD_CONFIG_EXYNOS4210_I9100",
                 "-D__AppleARMPlatform__AppleARMPE__"):
        if want not in pcargv:
            fail("pe compile argv missing " + want)
    if not pe_run_ok:
        fail("receipt records no run of the PE host binary")
    if set(pe.get("cases", [])) != set(PE_CASES):
        fail("pe case set drift")
    peb = mdir / "models-pe"
    if not peb.is_file() or \
            sha_path(peb) != pe.get("binary_sha256"):
        fail("pe host binary bytes drift vs receipt")

    # ---- four-patch honest derivation of the staged native --------
    for patch, key in ((PATCH_PAIRED, "paired_patch_sha256"),
                       (PATCH_DELTA, "delta_patch_sha256"),
                       (PATCH_THIRD, "borrow_patch_sha256"),
                       (PATCH_FOURTH, "bootstrap_patch_sha256"),
                       (PATCH_PE, "pe_integration_patch_sha256")):
        if sha_path(patch) != receipt.get(key):
            fail("live %s bytes drift vs receipt" % patch.name)
    paired_sections = patch_sections(PATCH_PAIRED.read_text())
    if set(paired_sections) != {PLATFORM_REL + "/" + n for n in UNITS}:
        fail("paired patch file set != the two production TUs")
    for patch, tag in ((PATCH_DELTA, "delta"), (PATCH_THIRD, "borrow"),
                       (PATCH_FOURTH, "bootstrap")):
        sec = patch_sections(patch.read_text())
        if set(sec) != {PLATFORM_REL + "/" + STAGE_UNIT}:
            fail(tag + " patch file set != the native production TU")
    delta_sections = patch_sections(PATCH_DELTA.read_text())
    borrow_sections = patch_sections(PATCH_THIRD.read_text())
    boot_sections = patch_sections(PATCH_FOURTH.read_text())
    production = (PLATFORM / STAGE_UNIT).read_text()
    intermediate = apply_patch_on_copy(
        production, paired_sections[PLATFORM_REL + "/" + STAGE_UNIT])
    inter_sha = hashlib.sha256(intermediate.encode()).hexdigest()
    if inter_sha != receipt.get("r115_paired_staged_sha256"):
        fail("paired-replay SHA != receipt r115_paired_staged record")
    r115_live = R115_STAGE / STAGE_UNIT
    if not r115_live.is_file() or sha_path(r115_live) != inter_sha:
        fail("paired-replay SHA != live R115 canonical staged bytes")
    r119_bytes = apply_patch_on_copy(
        intermediate, delta_sections[PLATFORM_REL + "/" + STAGE_UNIT])
    r119_sha = hashlib.sha256(r119_bytes.encode()).hexdigest()
    if r119_sha != receipt.get("r119_single_staged_sha256"):
        fail("r119-replay SHA != receipt r119_single_staged record")
    r119_live = R119_STAGE / STAGE_UNIT
    if not r119_live.is_file() or sha_path(r119_live) != r119_sha:
        fail("r119-replay SHA != live R119 canonical staged bytes")
    r121_bytes = apply_patch_on_copy(
        r119_bytes, borrow_sections[PLATFORM_REL + "/" + STAGE_UNIT])
    r121_sha = hashlib.sha256(r121_bytes.encode()).hexdigest()
    if r121_sha != receipt.get("r121_borrow_staged_sha256"):
        fail("r121-replay SHA != receipt r121_borrow_staged record")
    r121_live = R121_STAGE / STAGE_UNIT
    if not r121_live.is_file() or sha_path(r121_live) != r121_sha:
        fail("r121-replay SHA != live R121 canonical staged bytes")
    derived = apply_patch_on_copy(
        r121_bytes, boot_sections[PLATFORM_REL + "/" + STAGE_UNIT])
    if staged_path.read_text() != derived:
        fail("staged %s is not exactly paired+delta+borrow+bootstrap "
             "replay" % STAGE_UNIT)

    # ---- staged PE: production + integration patch + order audit --
    pe_sections = patch_sections(PATCH_PE.read_text())
    if set(pe_sections) != {PLATFORM_REL + "/" + PE_UNIT}:
        fail("PE patch file set != the real AppleARMPE TU")
    pe_production = (PLATFORM / PE_UNIT).read_text()
    pe_derived = apply_patch_on_copy(
        pe_production, pe_sections[PLATFORM_REL + "/" + PE_UNIT])
    if not pe_staged_path.is_file() or \
            pe_staged_path.read_text() != pe_derived:
        fail("staged %s is not exactly production+integration replay"
             % PE_UNIT)
    pe_rec = receipt.get("pe_staged", {})
    if pe_rec.get("sha256") != pe_staged_now or \
            pe_rec.get("file") != \
            str(pe_staged_path.resolve().relative_to(ROOT)):
        fail("receipt pe_staged does not bind live staged PE bytes")
    if pe_rec.get("order_audit") != \
            audit_pe_order(pe_staged_path.read_text()):
        fail("staged PE order audit does not re-verify on live text")
    for name in UNITS + (PE_UNIT,):
        if receipt["original_sources"].get(name) != \
                sha_path(PLATFORM / name):
            fail("production %s drifted vs receipt originals" % name)
    if receipt["staged_sources"] != {STAGE_UNIT: staged_now,
                                     PE_UNIT: pe_staged_now}:
        fail("staged SHA map drift vs live staged bytes")

    # ---- compile closure: command/.d/.o bytes, dep maps ------------
    clo = load_json(a.closure, "closure json")
    if clo.get("round") != a.closure_round:
        fail("closure round %r != --closure-round %r"
             % (clo.get("round"), a.closure_round))
    closure_stage = (closure_allowed / "staged").resolve()
    for u in (STAGE_UNIT, PE_UNIT):
        if not (closure_stage / u).is_file() or \
                sha_path(closure_stage / u) != sha_path(STAGE / u):
            fail("model staged %s != closure-round canonical" % u)
    units = clo.get("units", {})
    roles = clo.get("role", {})
    if set(units) != {STAGE_UNIT, PE_UNIT} or \
            set(roles) != {STAGE_UNIT, PE_UNIT}:
        fail("closure must record exactly the native+PE units")
    if not all(str(r).startswith("replace") for r in roles.values()):
        fail("closure role must be replace")
    if clo.get("paired_patch_sha256") != sha_path(PATCH_PAIRED) or \
            clo.get("delta_patch_sha256") != sha_path(PATCH_DELTA) or \
            clo.get("borrow_patch_sha256") != sha_path(PATCH_THIRD) or \
            clo.get("bootstrap_patch_sha256") != sha_path(PATCH_FOURTH) or \
            clo.get("pe_integration_patch_sha256") != sha_path(PATCH_PE):
        fail("closure patch shas != live patch bytes")
    if clo.get("parent_header_sha256") != live[PARENT_HEADER]:
        fail("closure parent header != live bytes")
    if clo.get("boot_header_sha256") != live[BOOT_HEADER]:
        fail("closure boot header != live bytes")
    if clo.get("r115_paired_staged_sha256") != inter_sha:
        fail("closure r115 paired staged != replay/R115 live bytes")
    if clo.get("r119_single_staged_sha256") != r119_sha:
        fail("closure r119 single staged != replay/R119 live bytes")
    if clo.get("r121_borrow_staged_sha256") != r121_sha:
        fail("closure r121 borrow staged != replay/R121 live bytes")
    if clo.get("replay_sha256") != staged_now:
        fail("closure replay_sha256 != live staged bytes")
    if clo.get("replay_pe_sha256") != pe_staged_now:
        fail("closure replay_pe_sha256 != live staged PE bytes")
    if clo.get("original_sources") != \
            {STAGE_UNIT: sha_path(PLATFORM / STAGE_UNIT),
             PE_UNIT: sha_path(PLATFORM / PE_UNIT)}:
        fail("closure original_sources != live production bytes")
    if clo.get("staged_sources") != {STAGE_UNIT: staged_now,
                                     PE_UNIT: pe_staged_now}:
        fail("closure staged_sources != live staged bytes")
    if clo.get("stage_dir") != str(closure_stage.relative_to(ROOT)):
        fail("closure stage_dir drift vs closure-round canonical "
             "stage")
    if clo.get("compile_stage_dir") != \
            str(closure_stage.relative_to(ROOT)) or \
            clo.get("compile_stage_sources") != \
            {STAGE_UNIT: staged_now, PE_UNIT: pe_staged_now}:
        fail("closure compile-stage != canonical staged bytes")
    replay_dir = clo.get("replay_scratch_dir")
    if not replay_dir or not str(replay_dir).startswith(
            str(closure_allowed.relative_to(ROOT)) + "/"):
        fail("closure replay scratch is not inside the closure "
             "round root")
    if not (closure_allowed / Path(replay_dir).name).is_dir():
        fail("closure replay scratch dir missing on disk")
    evdir = inside(ROOT / clo["evidence_dir"], "closure evidence dir")
    live_gate_h = sha_path(PLATFORM / "i9100_gpio2_shared.h")
    recs = {}
    must_see_dep = {STAGE_UNIT: live_gate_h,
                    PE_UNIT: sha_path(PLATFORM / "AppleARMPE.h")}
    for unit in units:
        rec = units[unit]
        recs[unit] = rec
        if hashlib.sha256(
                json.dumps(rec["command"]).encode()).hexdigest() \
                != rec.get("command_sha256"):
            fail("%s command_sha256 does not match argv bytes" % unit)
        obj = inside(ROOT / rec["object"], unit + " object")
        if obj.parent != evdir:
            fail("%s object is not inside the closure dir" % unit)
        if sha_path(obj) != rec.get("object_sha256"):
            fail("%s object bytes drift vs closure record" % unit)
        dfile = evdir / (unit + ".d")
        if not dfile.is_file():
            fail("%s recorded .d is missing in evidence dir" % unit)
        if sha_path(dfile) != rec.get("new_dot_d_sha256"):
            fail("%s .d bytes drift vs closure record" % unit)
        real_deps = set()
        for d in dep_paths(dfile.read_text()):
            p = resolve_dep(d)
            if not p.is_file():
                fail("%s .d dep is not a real file: %s" % (unit, d))
            if ROOT in p.parents:
                real_deps.add(str(p))
        if not real_deps:
            fail("%s .d records no project dependencies" % unit)
        if real_deps != set(rec["after"]):
            fail("%s .d path set does not match recorded after-map"
                 % unit)
        before, after = rec["before"], rec["after"]
        if not before:
            fail("%s empty before-map cannot prove coverage" % unit)
        for path, recorded in after.items():
            if before.get(path) != recorded:
                fail("%s after dep not covered by identical before "
                     "hash: %s" % (unit, path))
        for tag, dep_map in (("before", before), ("after", after)):
            for path, recorded in dep_map.items():
                p = inside(path, tag + "-dep")
                if not p.is_file():
                    fail("%s %s-dep is not a real file: %s"
                         % (unit, tag, path))
                if sha_path(p) != recorded:
                    fail("%s %s dep drifted: %s" % (unit, tag, path))
        if after.get(str((closure_stage / unit).resolve())) != \
                sha_path(closure_stage / unit):
            fail("%s .d does not bind the closure-round live staged "
                 "source" % unit)
        src_ops = [t for t in rec["command"]
                   if str(t).endswith("/" + unit)]
        if src_ops != [str(closure_stage / unit)]:
            fail("%s compile argv does not carry the closure-round "
                 "canonical staged source operand" % unit)
        if any("/out/" in str(t).replace("\\", "/")
               for t in rec["command"]
               if str(t).endswith("/" + unit)):
            fail("%s compile argv references a repo out/ source" % unit)
        own_dep = {"i9100_peripheral_native.cpp":
                   "i9100_gpio2_shared.h",
                   "AppleARMPE.cpp": "AppleARMPE.h"}[unit]
        if after.get(str(PLATFORM / own_dep)) != must_see_dep[unit]:
            fail("%s own contract header dep != live bytes" % unit)
        if after.get(str(PLATFORM / BOOT_HEADER)) != \
                live[BOOT_HEADER]:
            fail("%s boot header is not a bound after dep" % unit)
        if rec.get("new_dependencies") or rec.get("unstable") or \
                rec.get("recompiled_once") is not False or \
                rec.get("stable") is not True:
            fail("%s closure is not a single stable compile" % unit)

    # ---- kernel link: kernel bytes + every frozen input ------------
    kdir = inside(a.kernel, "kernel evidence")
    if kdir != evdir:
        fail("--kernel dir does not match closure evidence dir")
    km = load_json(kdir / "manifest.json", "kernel manifest")
    if km.get("result") != "PASS" or \
            km.get("complete_kernel_link") is not True or \
            km.get("hardware_tested") is not False:
        fail("kernel manifest is not a complete offline PASS link")
    expected_sources = {STAGE_UNIT: sha_path(PLATFORM / STAGE_UNIT),
                        PE_UNIT: sha_path(PLATFORM / PE_UNIT)}
    for hn in ("i9100_peripheral_native.h", "AppleARMPE.h"):
        hdr = PLATFORM / hn
        if hdr.is_file():
            expected_sources[hn] = sha_path(hdr)
    if km.get("sources") != expected_sources:
        fail("kernel manifest sources drift vs live production bytes")
    kbin = kdir / "mach_kernel.sys"
    if sha_path(kbin) != km.get("linked_kernel_sha256"):
        fail("linked kernel bytes do not match manifest sha")
    if kbin.stat().st_size != km.get("kernel_bytes"):
        fail("linked kernel size drift vs manifest")
    for key in ("linked_kernel_sha256", "kernel_bytes",
                "total_link_objects", "replaced_objects",
                "appended_objects", "retained_peripheral_objects",
                "peripheral_objects", "base"):
        if clo.get(key) != km.get(key):
            fail("closure %s does not bind kernel manifest" % key)
    snap = load_json(kdir / "frozen-final/snapshot.json",
                     "frozen snapshot")
    inputs = snap.get("inputs", [])
    if snap.get("result") != "PASS" or not inputs:
        fail("frozen snapshot is not a PASS input list")
    if len(inputs) != km.get("total_link_objects"):
        fail("frozen input count != total_link_objects")
    seen = set()
    for i, item in enumerate(inputs):
        frozen = inside(item["frozen"], "frozen input")
        if not frozen.name.startswith("%04d-" % i):
            fail("frozen input position prefix drift at index %d" % i)
        if not frozen.is_file() or \
                frozen.stat().st_size != item["bytes"]:
            fail("frozen input size drift at index %d" % i)
        if sha_path(frozen) != item["sha256"]:
            fail("frozen input bytes drift at index %d" % i)
        src = inside(item["source"], "frozen input source")
        if not src.is_file():
            fail("frozen input source missing at index %d" % i)
        for unit in (STAGE_UNIT, PE_UNIT):
            if frozen.name.endswith(unit + ".cpo"):
                seen.add(unit)
                if sha_path(src) != item["sha256"]:
                    fail("%s object source bytes != frozen slot"
                         % unit)
                if item["sha256"] != recs[unit]["object_sha256"]:
                    fail("frozen %s slot != closure-recorded object"
                         % unit)
                if recs[unit].get("frozen_final_sha256") != \
                        item["sha256"]:
                    fail("closure frozen_final_sha256 mismatch")
    if seen != {STAGE_UNIT, PE_UNIT}:
        fail("missing frozen input slots for the replaced units")

    # ---- replace binding to the R121 base freeze -------------------
    r121 = load_json(a.r121_closure, "R121 closure json")
    if r121.get("round") != "R121":
        fail("--r121-closure is not an R121 record")
    r121_dir = inside(ROOT / r121["evidence_dir"],
                      "R121 closure evidence dir")
    replaced = km.get("replaced_objects", {})
    appended = km.get("appended_objects", {})
    if appended:
        fail("parent-bootstrap closure must append nothing")
    base_link = inside(ROOT / km["base"], "base link")
    if base_link != r121_dir:
        fail("link base != the R121 closure evidence dir")
    base_man = load_json(base_link / "manifest.json",
                         "base kernel manifest")
    if base_man.get("linked_kernel_sha256") != \
            r121.get("linked_kernel_sha256") or \
            base_man.get("kernel_bytes") != r121.get("kernel_bytes") or \
            base_man.get("total_link_objects") != \
            r121.get("total_link_objects"):
        fail("base kernel does not bind the R121 closure record")
    if set(r121.get("units", {})) != {STAGE_UNIT}:
        fail("R121 closure does not record exactly the native unit")
    base_snap = load_json(base_link / "frozen-final/snapshot.json",
                          "base frozen snapshot")
    base_inputs = base_snap.get("inputs", [])
    if snap.get("result") != "PASS" or \
            base_snap.get("result") != "PASS":
        fail("base/current frozen snapshots must both record PASS")
    if set(replaced) != {STAGE_UNIT, PE_UNIT}:
        fail("manifest replaced map drifts vs closure roles")
    prev_by_name = {Path(x["frozen"]).name: x["sha256"]
                    for x in base_inputs}
    for unit in (STAGE_UNIT, PE_UNIT):
        rep = replaced[unit]
        previous = inside(rep["previous"], "replaced previous")
        current = inside(rep["current"], "replaced current")
        if sha_path(current) != recs[unit]["object_sha256"]:
            fail("replaced current != closure-recorded object: "
                 + unit)
        if prev_by_name.get(previous.name) != sha_path(previous):
            fail("replaced previous != base frozen slot: " + unit)
    if len(inputs) != len(base_inputs):
        fail("input count drift vs base freeze (2R0A keeps 884)")
    sd_kept = False
    for i, bitem in enumerate(base_inputs):
        cur = inputs[i]
        bname = Path(bitem["frozen"]).name
        cname = Path(cur["frozen"]).name
        if any(bname.endswith(u + ".cpo")
               for u in (STAGE_UNIT, PE_UNIT)):
            if not cname.endswith(bname.split("-", 1)[1]) or \
                    not cname.startswith("%04d-" % i):
                fail("replace slot changed identity at index %d" % i)
            continue
        if (cname, cur["sha256"], cur["bytes"]) != \
                (bname, bitem["sha256"], bitem["bytes"]):
            fail("retained input slot drifted at index %d" % i)
        if bname.endswith("IOS7I9100SDMMC.cpp.cpo"):
            sd_kept = True
    if not sd_kept:
        fail("SD slot was not retained byte-identical from the base")
    print("gpio2-parent-bootstrap delivery byte-chain binding PASS "
          "(round=%s closure=%s base_r121=%s)"
          % (a.round, str(a.closure), str(km["base"])))


if __name__ == "__main__":
    main()
