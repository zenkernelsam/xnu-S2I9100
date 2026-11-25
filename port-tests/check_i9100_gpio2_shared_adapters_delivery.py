#!/usr/bin/env python3
"""Independent byte-chain binding check for the R114 gpio2-shared
ADAPTERS delivery (the unapplied review patch pairing both real GPIO2
writers onto the R111 common gate).

R114 splits model round from closure round: the MODEL evidence is this
round's (new immutable per-round stage + explicit `-include` config,
receipt schema/3), while the ARM compile closure/kernel are REUSED
read-only from R113 (`--closure-round R113`). The checker binds the
new canonical stage == R113 canonical stage == R113 compile-stage ==
closure staged_sources by CONTENT SHA - never by path identity - and
verifies the R113-era fixed current.h survived byte-identical.

This checker does NOT trust recorded booleans. For the given round it
recomputes, from live bytes on disk:

  review patch     : receipt.patch_sha256 == live patch bytes ==
                     closure.patch_sha256; the patch is a two-file
                     unified diff over the two production TUs; every
                     hunk re-applied in-memory onto the LIVE production
                     bytes reproduces the STAGED copies byte-exactly
                     (the staged sources are honest derivations, not
                     arbitrary text), and the extracted sd2 helper .inc
                     equals the verbatim marker span re-carved out of
                     the staged SD TU.
  production state : both production TUs still hash to the recorded
                     originals (the patch is unapplied), in the receipt
                     AND the kernel manifest sources.
  model receipt    : manifest.result == PASS and hardware_tested false;
                     sources{} re-hashed against live bytes;
                     receipt.json binds the produced binary SHA, every
                     recorded run's exit code and argv, EVERY emitted
                     scenario log (exact set, verbatim pass lines),
                     the original/staged/relay SHA maps, the extract
                     record and the test/facade header SHAs.
  compile closure  : exactly the two replace roles; command_sha256 ==
                     sha256(json.dumps(command)); the .cpo and .d
                     files in the link evidence dir hash to the
                     recorded SHAs; the .d's real project-dep path set
                     equals the recorded `after` keys; EVERY after dep
                     is covered by `before` with an identical hash;
                     every recorded dep path resolves to a real file
                     inside the repo and still hashes to its recorded
                     value; the recorded `after` entry for each staged
                     source path equals the closure staged_sources map
                     and the live staged bytes; i9100_gpio2_shared.h
                     is a recorded dep hashing to live bytes.
  kernel link      : manifest.result == PASS, hardware_tested false,
                     complete_kernel_link true; mach_kernel.sys hashes
                     to linked_kernel_sha256 and is kernel_bytes long;
                     the closure's recorded kernel sha/bytes/counts and
                     replaced/appended maps equal the manifest's; every
                     frozen-final snapshot input is re-hashed/re-sized
                     from disk AND its %04d- position prefix matches
                     its index; each input's `source` exists; both
                     replaced slots carry the closure-recorded objects
                     and every base slot stays at the same index
                     byte-identically.

Every filesystem path handed to this checker or loaded from evidence
must resolve inside the project root; symlink escapes are rejected.
What this proves: byte drift or wrong binding anywhere in the recorded
chain is detected, and the staged sources are provably patch+original.
It does NOT prove the evidence was produced by an honest run, does not
re-execute compiles, and does not claim hardware correctness.
"""
import argparse, hashlib, json, re
from pathlib import Path
from i9100_offline_build import REPO, ROOT, PLATFORM

PATCH = REPO / "port-tests/i9100_gpio2_shared_adapters.patch"
UNITS = ("i9100_peripheral_native.cpp", "IOS7I9100SDMMC.cpp")
PLATFORM_REL = "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"
# The R114 model stage lives inside THIS round; the ARM closure is
# R113's (reused read-only - zero new ARM this round). R113's canonical
# staged copies are the content origin; R113's compile-stage under
# repo/out is what the frozen .d deps actually name.
COPY_ORIGIN = ROOT / "_relay/rounds/R113/staged"
COMPILE_STAGE = REPO / "out/i9100-gpio2-adapters-r113-src"
LEGACY_CFG = REPO / "out/i9100-adapters-stage/current.h"
LEGACY_MODEL = REPO / "out/gpio2-shared-adapters-offline-20261125-053848-938834"
MARK_BEGIN = ">>> i9100_sd2_gpio2_setup extract begin >>>"
MARK_END = "<<< i9100_sd2_gpio2_setup extract end <<<"
MODELS = "i9100_gpio2_shared_adapters_test.cpp"
FACADE = "i9100_gpio2_shared_adapters_model.h"
MODEL_SCHEMA = "gpio2-shared-adapters-model-receipt/3"
C_SOURCES = ("i9100_gpio_broker.c", "i9100_clock_gates.c",
             "i9100_irq_registry.c", "i9100_peripheral_board.c",
             "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_irq_cascade.c")
CPP_SOURCES = ("i9100_gpio2_shared.cpp",)
CONTRACT_HEADERS = ("i9100_gpio2_shared.h", "i9100_gpio_broker.h",
                    "i9100_peripheral_native.h",
                    "i9100_peripheral_board.h", "i9100_clock_gates.h",
                    "i9100_irq_registry.h", "i9100_irq_cascade.h",
                    "i9100_i2c_samsung.h", "i9100_uart_bluetooth.h",
                    "i9100_sdio.h")
SCENARIOS = ("reserved", "sd-first", "native-first", "invalid-boot",
             "enable-after-off", "allocfail", "nested", "contend-same",
             "contend-two", "sd-vs-native", "irqoff-isr", "unlock-window",
             "acq-window", "retiring-window", "unlock-wrongthread",
             "off-legacy-unlock", "isr-create", "mapfail", "destroy-held",
             "prepare-held", "sd-fields-off", "sd-fields-on", "leak")
EXPECTED_LOGS = {"native-model-tests.log": ("SMOKE off-legacy ok",)}
for _s in SCENARIOS:
    EXPECTED_LOGS["scenario-" + _s + "-tests.log"] = (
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


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--round", required=True,
                    help="Relay round tag the MODEL evidence belongs to")
    ap.add_argument("--closure-round", default=None,
                    help="Relay round the closure/kernel evidence was "
                         "produced in (default: same as --round)")
    ap.add_argument("--stage-dir", default=None,
                    help="Canonical staged dir (default "
                         "_relay/rounds/<round>/staged; must live "
                         "inside that round directory)")
    ap.add_argument("--model", type=Path, required=True,
                    help="Model evidence dir (manifest+binary+receipt)")
    ap.add_argument("--closure", type=Path, required=True)
    ap.add_argument("--kernel", type=Path, required=True,
                    help="Link evidence dir")
    ap.add_argument("--legacy-model", type=Path, default=LEGACY_MODEL,
                    help="R113 model evidence dir: its receipt binds "
                         "the legacy fixed current.h SHA, which must "
                         "still match live bytes")
    a = ap.parse_args()
    if a.closure_round and \
            not re.fullmatch(r"R[0-9]+", a.closure_round):
        fail("closure-round must match R<digits> (got %r)"
             % a.closure_round)
    allowed = real_round_root(a.round)
    if a.stage_dir:
        STAGE = Path(a.stage_dir)
        if not STAGE.is_absolute():
            STAGE = ROOT / STAGE
        STAGE = STAGE.resolve()
    else:
        STAGE = (allowed / "staged").resolve()
    if not str(STAGE).startswith(str(allowed) + "/"):
        fail("--stage-dir must live inside _relay/rounds/" + a.round)
    check_stage_targets(STAGE, [STAGE / n for n in UNITS] +
                        [STAGE / "i9100_sd2_gpio2_setup.inc",
                         STAGE / "config/adapters-stage.h"])

    # ---- model evidence -------------------------------------------
    mdir = inside(a.model, "model evidence")
    if not mdir.is_relative_to((REPO / "out").resolve()):
        fail("model evidence outside XNU out/: " + str(mdir))
    man = load_json(mdir / "manifest.json", "model manifest")
    if man.get("result") != "PASS" or man.get("hardware_tested") is not False:
        fail("model manifest is not a successful offline record")
    live = {n: sha_path(PLATFORM / n)
            for n in set(C_SOURCES + CPP_SOURCES + UNITS +
                         CONTRACT_HEADERS)}
    model_sources = dict(
        (n, live[n]) for n in C_SOURCES + CPP_SOURCES + UNITS)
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
    if not isinstance(receipt.get("argv"), list) or \
            "--round" not in [str(v) for v in receipt["argv"]] or \
            a.round not in [str(v) for v in receipt["argv"]]:
        fail("receipt argv does not record the actual --round call")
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
    if str(STAGE / "i9100_peripheral_native.cpp") not in cfg_text or \
            str(STAGE / "i9100_sd2_gpio2_setup.inc") not in cfg_text:
        fail("stage config does not point at the canonical stage")
    if "out/i9100-adapters-stage" in cfg_text or \
            "out\\i9100-adapters-stage" in cfg_text:
        fail("stage config still references the fixed repo/out path")
    comp = receipt.get("compile")
    if not isinstance(comp, dict) or \
            comp.get("include_arg") != str(cfg) or \
            not isinstance(comp.get("link_argv"), list) or \
            "-include" not in comp["link_argv"] or \
            str(cfg) not in comp["link_argv"]:
        fail("receipt does not bind the actual -include compile argv")
    if not comp.get("cwd") or not comp.get("flags"):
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
    runs = receipt.get("runs")
    if not isinstance(runs, list) or not runs:
        fail("receipt records no actual subprocess runs")
    if any(r.get("exit_code") != 0 for r in runs):
        fail("receipt records a non-zero exit code")
    run_ok = False
    for r in runs:
        cmd = r.get("command") or []
        if not cmd:
            continue
        try:
            ran = inside(cmd[0], "run argv0")
        except RuntimeError:
            continue
        if ran.is_file() and \
                sha_path(ran) == receipt["binary_sha256"]:
            run_ok = True
    if not run_ok:
        fail("receipt records no run of the bound binary")
    logs = receipt.get("scenario_logs")
    if not isinstance(logs, dict) or set(logs) != set(SCENARIOS) | {"smoke"}:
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
    for tag in ("patch_apply_check", "patch_apply_staged"):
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
    if receipt.get("sources") != {n: live[n] for n in
                                  set(C_SOURCES + CPP_SOURCES +
                                      CONTRACT_HEADERS)}:
        fail("receipt contract sources drift vs live bytes")

    # ---- review patch: honest derivation of every staged copy ------
    if sha_path(PATCH) != receipt.get("patch_sha256"):
        fail("live patch bytes drift vs receipt")
    patch_text = PATCH.read_text()
    sections = patch_sections(patch_text)
    expect_paths = {PLATFORM_REL + "/" + n for n in UNITS}
    if set(sections) != expect_paths:
        fail("patch file set != the two production TUs")
    staged_now = {}
    for name in UNITS:
        section = sections[PLATFORM_REL + "/" + name]
        original = (PLATFORM / name).read_text()
        derived = apply_patch_on_copy(original, section)
        staged_path = STAGE / name
        if not staged_path.is_file() or \
                staged_path.read_text() != derived:
            fail("staged %s is not exactly original+patch" % name)
        staged_now[name] = hashlib.sha256(
            staged_path.read_bytes()).hexdigest()
        if receipt["original_sources"].get(name) != \
                sha_path(PLATFORM / name):
            fail("production %s drifted vs receipt originals" % name)
        if receipt["staged_sources"].get(name) != staged_now[name]:
            fail("staged SHA map drift for " + name)
    # extract: the .inc must equal the verbatim marker span re-carved
    # out of the canonical staged SD TU (single round location now)
    sd_text = (STAGE / "IOS7I9100SDMMC.cpp").read_text()
    begin = sd_text.index("/* " + MARK_BEGIN)
    endmark = MARK_END + " */"
    inc_text = sd_text[begin:sd_text.index(endmark) + len(endmark)]
    ext = receipt.get("extract", {})
    inc_path = STAGE / "i9100_sd2_gpio2_setup.inc"
    if ext.get("file") != str(inc_path.relative_to(ROOT)) or \
            not inc_path.is_file() or \
            sha_path(inc_path) != ext.get("sha256") or \
            inc_text != inc_path.read_text():
        fail("extracted sd2 helper is not the verbatim marker span")

    closure_round = a.closure_round or a.round

    # ---- compile closure: command/.d/.o bytes, dep maps ------------
    clo = load_json(a.closure, "closure json")
    if clo.get("round") != closure_round:
        fail("closure round %r != --closure-round %r"
             % (clo.get("round"), closure_round))
    units = clo.get("units", {})
    roles = clo.get("role", {})
    if set(units) != set(UNITS) or set(units) != set(roles):
        fail("closure must record exactly the two adapter units")
    if not all(str(r).startswith("replace") for r in roles.values()):
        fail("closure roles must both be replace")
    if clo.get("patch_sha256") != sha_path(PATCH):
        fail("closure patch sha != live patch bytes")
    if clo.get("original_sources") != \
            {n: sha_path(PLATFORM / n) for n in UNITS}:
        fail("closure original_sources != live production bytes")
    if clo.get("staged_sources") != staged_now:
        fail("closure staged_sources != live staged bytes")
    # The closure's stage_dir binds the HISTORICAL R113 canonical
    # stage (its own round), not this round's copy.
    if clo.get("stage_dir") != str(COPY_ORIGIN.relative_to(ROOT)):
        fail("closure stage_dir drift vs the R113 canonical stage")
    # Content equality, never path identity: this round's canonical ==
    # R113 canonical == R113 compile-stage == closure recorded.
    origin_now = {u: sha_path(COPY_ORIGIN / u)
                  for u in UNITS if (COPY_ORIGIN / u).is_file()}
    if set(origin_now) != set(UNITS) or origin_now != staged_now:
        fail("R114 staged copies drift vs R113 canonical bytes")
    compile_now = {u: sha_path(COMPILE_STAGE / u)
                   for u in UNITS if (COMPILE_STAGE / u).is_file()}
    if set(compile_now) != set(UNITS) or \
            compile_now != staged_now or \
            clo.get("compile_stage_sources") != compile_now or \
            clo.get("compile_stage_dir") != \
            str(COMPILE_STAGE.relative_to(ROOT)):
        fail("compile-stage copies diverged from canonical staged")
    # The R113-era fixed current.h must have survived byte-identical:
    # bound through the R113 receipt's own stage_config record.
    leg = load_json(a.legacy_model / "receipt.json",
                    "legacy R113 model receipt")
    leg_cfg = leg.get("stage_config", {})
    if not leg_cfg.get("sha256") or \
            sha_path(LEGACY_CFG) != leg_cfg["sha256"]:
        fail("legacy fixed current.h drifted - old evidence invalidated")
    if LEGACY_CFG.name not in str(leg_cfg.get("file")) or \
            "out/i9100-adapters-stage" not in \
            str(leg_cfg.get("file")):
        fail("legacy receipt does not bind the fixed current.h path")
    obj_suffix = {u: ".cpo" for u in units}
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
            if REPO in p.parents:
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
        if after.get(str((COMPILE_STAGE / unit).resolve())) != \
                staged_now[unit]:
            fail("%s .d does not bind the live staged source" % unit)
        if after.get(str(PLATFORM / "i9100_gpio2_shared.h")) != \
                live_gate_h:
            fail("%s gate header dep != live bytes" % unit)

    # ---- kernel link: kernel bytes + every frozen input ------------
    kdir = inside(a.kernel, "kernel evidence")
    if kdir != evdir:
        fail("--kernel dir does not match closure evidence dir")
    km = load_json(kdir / "manifest.json", "kernel manifest")
    if km.get("result") != "PASS" or \
            km.get("complete_kernel_link") is not True or \
            km.get("hardware_tested") is not False:
        fail("kernel manifest is not a complete offline PASS link")
    expected_sources = {n: sha_path(PLATFORM / n) for n in UNITS}
    hdr = PLATFORM / "i9100_peripheral_native.h"
    if (PLATFORM / "i9100_peripheral_native.h").is_file():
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
    snap = load_json(kdir / "frozen-final/snapshot.json", "frozen snapshot")
    inputs = snap.get("inputs", [])
    if snap.get("result") != "PASS" or not inputs:
        fail("frozen snapshot is not a PASS input list")
    if len(inputs) != km.get("total_link_objects"):
        fail("frozen input count != total_link_objects")
    seen_units = set()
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
        for unit in units:
            if frozen.name.endswith(unit + obj_suffix[unit]):
                urec = recs[unit]
                seen_units.add(unit)
                if sha_path(src) != item["sha256"]:
                    fail("%s object source bytes != frozen slot" % unit)
                if item["sha256"] != urec["object_sha256"]:
                    fail("frozen %s slot != closure-recorded object"
                         % unit)
                if urec.get("frozen_final_sha256") != item["sha256"]:
                    fail("%s closure frozen_final_sha256 mismatch"
                         % unit)
    if seen_units != set(units):
        fail("missing frozen input slots for: %s"
             % (set(units) - seen_units,))

    # ---- replace binding to the base freeze ------------------------
    replaced = km.get("replaced_objects", {})
    appended = km.get("appended_objects", {})
    if appended:
        fail("adapter closure must append nothing")
    base_snap = load_json(
        inside(ROOT / km["base"], "base link") /
        "frozen-final/snapshot.json", "base frozen snapshot")
    base_inputs = base_snap.get("inputs", [])
    if snap.get("result") != "PASS" or base_snap.get("result") != "PASS":
        fail("base/current frozen snapshots must both record PASS")
    if set(replaced) != set(units):
        fail("manifest replaced map drifts vs closure roles")
    prev_by_name = {Path(x["frozen"]).name: x["sha256"]
                    for x in base_inputs}
    for unit in units:
        rep = replaced[unit]
        previous = inside(rep["previous"], "replaced previous")
        current = inside(rep["current"], "replaced current")
        if sha_path(current) != recs[unit]["object_sha256"]:
            fail("%s replaced current != closure-recorded object" % unit)
        if prev_by_name.get(previous.name) != sha_path(previous):
            fail("%s replaced previous != base frozen slot" % unit)
    if len(inputs) != len(base_inputs):
        fail("input count drift vs base freeze (2R0A keeps 884)")
    def slot_unit(bname):
        for u in units:
            if bname.endswith(u + obj_suffix[u]) or \
                    bname.endswith(Path(u).stem + obj_suffix[u]):
                return u
        return None
    for i, bitem in enumerate(base_inputs):
        cur = inputs[i]
        bname = Path(bitem["frozen"]).name
        match = slot_unit(bname)
        if match is not None:
            cname = Path(cur["frozen"]).name
            if slot_unit(cname) != match or \
                    not cname.startswith("%04d-" % i):
                fail("replace slot changed identity at index %d" % i)
            if cur["sha256"] != recs[match]["object_sha256"]:
                fail("replace slot does not carry the new object")
        else:
            if (Path(cur["frozen"]).name, cur["sha256"], cur["bytes"]) \
                    != (bname, bitem["sha256"], bitem["bytes"]):
                fail("retained input slot drifted at index %d" % i)

    print("gpio2-shared-adapters delivery byte-chain binding PASS "
          "(model_round=%s closure_round=%s declared_source=%s)"
          % (a.round, closure_round, str(a.closure)))


if __name__ == "__main__":
    main()
