#!/usr/bin/env python3
"""Independent byte-chain binding check for the R121 PARENT-BORROW
delivery (the third unapplied default-OFF delta patch adding
i9100_peripheral_parent_borrow/release - the F12-safe owner lookup
that pins the authority reservation LIVE->BORROWING before the owner
pointee is ever dereferenced).

R121 is single-round: the MODEL evidence, the THREE-patch staged
derivation and the ARM compile closure/kernel are all this round's.
The ARM baseline is the R119 link (kernel 5c95f72a, 884 inputs); R121
substitutes the native object in slot 803 only - 1R0A, SD slot 701 and
the other 883 inputs byte-identical in order. Provenance is bound
explicitly: --r119-closure points at the R119 closure json whose
evidence_dir, kernel sha/bytes are cross-checked against the base
link. F09: every compile/replay SOURCE copy lives under
_relay/rounds/R121/ - the closure must bind the canonical staged file
itself as the compiled operand, with its replay scratch inside the
round root; no repo out/ source copies are permitted or expected. The
new production header i9100_peripheral_parent.h is bound both as a
receipt input and as a real compile dependency in the .d map.

This checker does NOT trust recorded booleans. For the given round it
recomputes, from live bytes on disk:

  patch chain      : receipt.paired_patch_sha256 == live paired patch
                     == closure.paired_patch_sha256; the paired patch
                     is a two-file unified diff; receipt.delta_patch_
                     sha256 == live delta == closure.delta_patch_
                     sha256; receipt.borrow_patch_sha256 == live third
                     patch == closure.borrow_patch_sha256; both deltas
                     are single-file diffs over the native TU.
                     In-memory hunk replay: production native + paired
                     native section reproduces the intermediate bytes
                     == receipt.r115_paired_staged_sha256 == live R115
                     canonical staged; + R119 delta section reproduces
                     receipt.r119_single_staged_sha256 == live R119
                     canonical staged; + borrow section reproduces the
                     STAGED bytes exactly.
  production state : both production TUs still hash to the recorded
                     originals (nothing applied), in the receipt AND
                     the kernel manifest sources; the new parent
                     header hashes to receipt.parent_header_sha256 and
                     is a recorded closure dep.
  model receipt    : schema gpio2-parent-borrow-model-receipt/1;
                     manifest.result == PASS and hardware_tested
                     false; sources{} re-hashed; receipt binds the
                     produced binary AND tsan binary SHAs, every
                     recorded run's exit code and argv, EVERY emitted
                     scenario log (exact set, verbatim pass lines),
                     the original/intermediate/final SHA maps, the six
                     apply records, the generated stage config
                     (content + path inside stage), the actual
                     -include compile argv (asan and tsan), and the
                     test/facade SHAs.
  compile closure  : exactly one replace role; command_sha256 ==
                     sha256(json.dumps(command)); the .cpo and .d in
                     the link evidence dir hash to the recorded SHAs;
                     the .d's real project-dep path set equals the
                     recorded `after` keys; EVERY after dep is covered
                     by `before` with an identical hash; every
                     recorded dep resolves inside the project root
                     (repo AND _relay) and still hashes to its
                     recorded value; the recorded after entry for the
                     CANONICAL staged native path equals the staged SHA
                     and the live staged bytes; the new parent header
                     is a recorded after dep hashing to live bytes;
                     the recorded compile argv carries exactly the
                     canonical staged path as its source operand;
                     the closure's staged/compile-stage/replay/
                     r115-paired/r119-single SHAs all equal live bytes
                     and the replay scratch dir resolves inside the
                     round root; i9100_gpio2_shared.h is a recorded
                     dep hashing to live bytes.
  kernel link      : manifest.result == PASS, hardware_tested false,
                     complete_kernel_link true; mach_kernel.sys hashes
                     to linked_kernel_sha256 and is kernel_bytes long;
                     the closure's recorded kernel sha/bytes/counts and
                     replaced/appended maps equal the manifest's;
                     every frozen-final input is re-hashed/re-sized
                     and its %04d- prefix matches its index; each
                     input's `source` exists; the native slot carries
                     the closure-recorded object and every other slot
                     stays byte-identical vs the base freeze IN ORDER;
                     the SD slot stays byte-identical to the R119 base
                     slot; the base manifest binds the R119 closure
                     (round R119, matching evidence_dir, kernel
                     sha/bytes/counts).

Every filesystem path handed to this checker or loaded from evidence
must resolve inside the project root; symlink escapes are rejected.
What this proves: byte drift or wrong binding anywhere in the recorded
chain is detected, and the staged source is provably
production+paired+delta+borrow. It does NOT prove the evidence was
produced by an honest run, does not re-execute compiles, and does not
claim hardware correctness.
"""
import argparse, hashlib, json, re
from pathlib import Path
from i9100_offline_build import REPO, ROOT, PLATFORM

PATCH_PAIRED = REPO / "port-tests/i9100_gpio2_shared_adapters.patch"
PATCH_DELTA = REPO / "port-tests/i9100_gpio2_single_owner.patch"
PATCH_THIRD = REPO / "port-tests/i9100_gpio2_parent_borrow.patch"
UNITS = ("i9100_peripheral_native.cpp", "IOS7I9100SDMMC.cpp")
STAGE_UNIT = "i9100_peripheral_native.cpp"
PARENT_HEADER = "i9100_peripheral_parent.h"
PLATFORM_REL = "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"
R115_STAGE = ROOT / "_relay/rounds/R115/staged"
R119_STAGE = ROOT / "_relay/rounds/R119/staged"
R119_CLOSURE = ROOT / "_relay/rounds/R119/r119-compile-closure.json"
MODELS = "i9100_gpio2_parent_borrow_test.cpp"
FACADE = "i9100_gpio2_parent_borrow_model.h"
MODEL_SCHEMA = "gpio2-parent-borrow-model-receipt/1"
C_SOURCES = ("i9100_gpio_broker.c", "i9100_clock_gates.c",
             "i9100_irq_registry.c", "i9100_peripheral_board.c",
             "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_irq_cascade.c")
CPP_SOURCES = ("i9100_gpio2_shared.cpp",)
CONTRACT_HEADERS = ("i9100_gpio2_shared.h", "i9100_gpio_broker.h",
                    "i9100_peripheral_native.h", PARENT_HEADER,
                    "i9100_peripheral_board.h", "i9100_clock_gates.h",
                    "i9100_irq_registry.h", "i9100_irq_cascade.h",
                    "i9100_i2c_samsung.h", "i9100_uart_bluetooth.h",
                    "i9100_sdio.h")
SCENARIOS = ("borrow-children", "borrow-out-qualify", "release-qualify",
             "borrow-window-busy", "borrow-window-real",
             "borrow-create-reentry", "borrow-retire-reentry",
             "borrow-failed-live", "borrow-failed-initial",
             "borrow-exhaust", "borrow-irq")
TSAN_CASES = ("tsan-borrow-window", "tsan-borrow-window-real",
              "tsan-retire-vs-borrow")
EXPECTED_LOGS = {"smoke-off-owner-tests.log": ("SMOKE off-owner ok",)}
for _s in SCENARIOS:
    EXPECTED_LOGS["scenario-" + _s + "-tests.log"] = (
        "SCENARIO " + _s + " ok",)
for _s in TSAN_CASES:
    EXPECTED_LOGS["scenario-" + _s + "-tests.log"] = (
        "TSAN " + _s[len("tsan-"):] + " ok",)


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
    ap.add_argument("--r119-closure", type=Path,
                    default=R119_CLOSURE,
                    help="R119 closure json - explicit provenance for "
                         "the base link (kernel 5c95f72a)")
    ap.add_argument("--closure-round", default="R121",
                    help="Round that OWNS the compile closure/staged "
                         "operand (default R121); the model receipt "
                         "round (--round) and the closure round are "
                         "verified as separate identities - the "
                         "closure json's round field must equal this")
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
    check_stage_targets(STAGE, [STAGE / STAGE_UNIT,
                                STAGE / "config/parent-borrow-stage.h"])

    # ---- model evidence -------------------------------------------
    mdir = inside(a.model, "model evidence")
    if not mdir.is_relative_to((REPO / "out").resolve()):
        fail("model evidence outside XNU out/: " + str(mdir))
    man = load_json(mdir / "manifest.json", "model manifest")
    if man.get("result") != "PASS" or \
            man.get("hardware_tested") is not False:
        fail("model manifest is not a successful offline record")
    live = {n: sha_path(PLATFORM / n)
            for n in set(C_SOURCES + CPP_SOURCES + UNITS +
                         CONTRACT_HEADERS)}
    model_sources = dict(
        (n, live[n]) for n in C_SOURCES + CPP_SOURCES + UNITS)
    model_sources[PARENT_HEADER] = live[PARENT_HEADER]
    for n in C_SOURCES + CPP_SOURCES + UNITS:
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
    run_ok = trun_ok = False
    for r in runs:
        cmd = r.get("command") or []
        for tok in cmd:
            try:
                ran = inside(tok, "run argv")
            except RuntimeError:
                continue
            if ran.is_file() and \
                    sha_path(ran) == receipt["binary_sha256"]:
                run_ok = True
            if ran.is_file() and \
                    sha_path(ran) == receipt["binary_tsan_sha256"]:
                trun_ok = True
    if not run_ok or not trun_ok:
        fail("receipt records no run of a bound binary")
    logs = receipt.get("scenario_logs")
    expected_tags = {"smoke-off-owner"} | set(SCENARIOS) | set(TSAN_CASES)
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
                "borrow_apply_check", "borrow_apply_staged"):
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
        fail("new parent header drift vs receipt record")
    if receipt.get("sources") != {n: live[n] for n in
                                  set(C_SOURCES + CPP_SOURCES +
                                      CONTRACT_HEADERS)}:
        fail("receipt contract sources drift vs live bytes")

    # ---- three-patch honest derivation of the staged native -------
    if sha_path(PATCH_PAIRED) != receipt.get("paired_patch_sha256"):
        fail("live paired patch bytes drift vs receipt")
    if sha_path(PATCH_DELTA) != receipt.get("delta_patch_sha256"):
        fail("live delta patch bytes drift vs receipt")
    if sha_path(PATCH_THIRD) != receipt.get("borrow_patch_sha256"):
        fail("live borrow patch bytes drift vs receipt")
    paired_sections = patch_sections(PATCH_PAIRED.read_text())
    if set(paired_sections) != {PLATFORM_REL + "/" + n for n in UNITS}:
        fail("paired patch file set != the two production TUs")
    for patch, tag in ((PATCH_DELTA, "delta"), (PATCH_THIRD, "borrow")):
        sec = patch_sections(patch.read_text())
        if set(sec) != {PLATFORM_REL + "/" + STAGE_UNIT}:
            fail(tag + " patch file set != the native production TU")
    delta_sections = patch_sections(PATCH_DELTA.read_text())
    borrow_sections = patch_sections(PATCH_THIRD.read_text())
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
    derived = apply_patch_on_copy(
        r119_bytes, borrow_sections[PLATFORM_REL + "/" + STAGE_UNIT])
    staged_path = STAGE / STAGE_UNIT
    if not staged_path.is_file() or \
            staged_path.read_text() != derived:
        fail("staged %s is not exactly paired+delta+borrow replay"
             % STAGE_UNIT)
    staged_now = sha_path(staged_path)
    if receipt["original_sources"].get(STAGE_UNIT) != \
            sha_path(PLATFORM / STAGE_UNIT):
        fail("production %s drifted vs receipt originals" % STAGE_UNIT)
    if receipt["original_sources"].get("IOS7I9100SDMMC.cpp") != \
            sha_path(PLATFORM / "IOS7I9100SDMMC.cpp"):
        fail("production SD TU drifted vs receipt originals")
    if receipt["staged_sources"].get(STAGE_UNIT) != staged_now:
        fail("staged SHA map drift vs live staged bytes")

    # ---- compile closure: command/.d/.o bytes, dep maps ------------
    # model_round and closure_round are separate identities: the
    # closure json belongs to --closure-round (its recorded stage
    # dir/replay scratch live under THAT round), while this round's
    # canonical staged source must carry byte-identical content.
    clo = load_json(a.closure, "closure json")
    if clo.get("round") != a.closure_round:
        fail("closure round %r != --closure-round %r"
             % (clo.get("round"), a.closure_round))
    closure_stage = (closure_allowed / "staged").resolve()
    if not (closure_stage / STAGE_UNIT).is_file() or \
            sha_path(closure_stage / STAGE_UNIT) != \
            sha_path(STAGE / STAGE_UNIT):
        fail("model staged bytes != closure-round canonical staged")
    units = clo.get("units", {})
    roles = clo.get("role", {})
    if set(units) != {STAGE_UNIT} or set(roles) != {STAGE_UNIT}:
        fail("closure must record exactly the native unit")
    if not all(str(r).startswith("replace") for r in roles.values()):
        fail("closure role must be replace")
    if clo.get("paired_patch_sha256") != sha_path(PATCH_PAIRED) or \
            clo.get("delta_patch_sha256") != sha_path(PATCH_DELTA) or \
            clo.get("borrow_patch_sha256") != sha_path(PATCH_THIRD):
        fail("closure patch shas != live patch bytes")
    if clo.get("parent_header_sha256") != live[PARENT_HEADER]:
        fail("closure parent header != live bytes")
    if clo.get("r115_paired_staged_sha256") != inter_sha:
        fail("closure r115 paired staged != replay/R115 live bytes")
    if clo.get("r119_single_staged_sha256") != r119_sha:
        fail("closure r119 single staged != replay/R119 live bytes")
    if clo.get("replay_sha256") != staged_now:
        fail("closure replay_sha256 != live staged bytes")
    if clo.get("original_sources") != \
            {STAGE_UNIT: sha_path(PLATFORM / STAGE_UNIT)}:
        fail("closure original_sources != live production bytes")
    if clo.get("staged_sources") != {STAGE_UNIT: staged_now}:
        fail("closure staged_sources != live staged bytes")
    if clo.get("stage_dir") != str(closure_stage.relative_to(ROOT)):
        fail("closure stage_dir drift vs closure-round canonical "
             "stage")
    # The closure round compiles ITS canonical staged file IN PLACE:
    # the recorded compile-stage dir/sources must be that round's
    # canonical stage and the replay scratch must live inside the
    # CLOSURE round root - no repo out/ source copy anywhere.
    if clo.get("compile_stage_dir") != \
            str(closure_stage.relative_to(ROOT)) or \
            clo.get("compile_stage_sources") != \
            {STAGE_UNIT: staged_now}:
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
                staged_now:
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
        if after.get(str(PLATFORM / "i9100_gpio2_shared.h")) != \
                live_gate_h:
            fail("%s gate header dep != live bytes" % unit)
        if after.get(str(PLATFORM / PARENT_HEADER)) != \
                live[PARENT_HEADER]:
            fail("%s parent header is not a bound after dep" % unit)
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
    expected_sources = {STAGE_UNIT: sha_path(PLATFORM / STAGE_UNIT)}
    hdr = PLATFORM / "i9100_peripheral_native.h"
    if hdr.is_file():
        expected_sources["i9100_peripheral_native.h"] = sha_path(hdr)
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
    seen_native = False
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
        if frozen.name.endswith(STAGE_UNIT + ".cpo"):
            seen_native = True
            if sha_path(src) != item["sha256"]:
                fail("native object source bytes != frozen slot")
            if item["sha256"] != recs[STAGE_UNIT]["object_sha256"]:
                fail("frozen native slot != closure-recorded object")
            if recs[STAGE_UNIT].get("frozen_final_sha256") != \
                    item["sha256"]:
                fail("closure frozen_final_sha256 mismatch")
    if not seen_native:
        fail("missing frozen input slot for the native unit")

    # ---- replace binding to the R119 base freeze -------------------
    r119 = load_json(a.r119_closure, "R119 closure json")
    if r119.get("round") != "R119":
        fail("--r119-closure is not an R119 record")
    r119_dir = inside(ROOT / r119["evidence_dir"],
                      "R119 closure evidence dir")
    replaced = km.get("replaced_objects", {})
    appended = km.get("appended_objects", {})
    if appended:
        fail("parent-borrow closure must append nothing")
    base_link = inside(ROOT / km["base"], "base link")
    if base_link != r119_dir:
        fail("link base != the R119 closure evidence dir")
    base_man = load_json(base_link / "manifest.json",
                         "base kernel manifest")
    if base_man.get("linked_kernel_sha256") != \
            r119.get("linked_kernel_sha256") or \
            base_man.get("kernel_bytes") != r119.get("kernel_bytes") or \
            base_man.get("total_link_objects") != \
            r119.get("total_link_objects"):
        fail("base kernel does not bind the R119 closure record")
    if set(r119.get("units", {})) != {STAGE_UNIT}:
        fail("R119 closure does not record exactly the native unit")
    base_snap = load_json(base_link / "frozen-final/snapshot.json",
                          "base frozen snapshot")
    base_inputs = base_snap.get("inputs", [])
    if snap.get("result") != "PASS" or \
            base_snap.get("result") != "PASS":
        fail("base/current frozen snapshots must both record PASS")
    if set(replaced) != {STAGE_UNIT}:
        fail("manifest replaced map drifts vs closure roles")
    prev_by_name = {Path(x["frozen"]).name: x["sha256"]
                    for x in base_inputs}
    rep = replaced[STAGE_UNIT]
    previous = inside(rep["previous"], "replaced previous")
    current = inside(rep["current"], "replaced current")
    if sha_path(current) != recs[STAGE_UNIT]["object_sha256"]:
        fail("replaced current != closure-recorded object")
    if prev_by_name.get(previous.name) != sha_path(previous):
        fail("replaced previous != base frozen slot")
    if len(inputs) != len(base_inputs):
        fail("input count drift vs base freeze (1R0A keeps 884)")
    sd_kept = False
    for i, bitem in enumerate(base_inputs):
        cur = inputs[i]
        bname = Path(bitem["frozen"]).name
        cname = Path(cur["frozen"]).name
        if bname.endswith(STAGE_UNIT + ".cpo"):
            if not cname.endswith(STAGE_UNIT + ".cpo") or \
                    not cname.startswith("%04d-" % i):
                fail("replace slot changed identity at index %d" % i)
            if cur["sha256"] != recs[STAGE_UNIT]["object_sha256"]:
                fail("replace slot does not carry the new object")
            continue
        if (cname, cur["sha256"], cur["bytes"]) != \
                (bname, bitem["sha256"], bitem["bytes"]):
            fail("retained input slot drifted at index %d" % i)
        if bname.endswith("IOS7I9100SDMMC.cpp.cpo"):
            sd_kept = True
    if not sd_kept:
        fail("SD slot was not retained byte-identical from the base")
    print("gpio2-parent-borrow delivery byte-chain binding PASS "
          "(round=%s closure=%s base_r119=%s)"
          % (a.round, str(a.closure), str(km["base"])))


if __name__ == "__main__":
    main()
