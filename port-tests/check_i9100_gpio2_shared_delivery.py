#!/usr/bin/env python3
"""Independent byte-chain binding check for one gpio2-shared delivery
round (R108+: the unit contract is read from the closure's own recorded
units/roles - a single C++ TU append for this module).

This checker does NOT trust recorded booleans. For the given round it
recomputes, from live bytes on disk:

  model receipt    : manifest.result == PASS and hardware_tested false;
                     sources{} re-hashed against the live production
                     .cpp/.h and the model test .cpp; receipt.json
                     (written by THIS round's real model run) binds the
                     produced binary SHA, EVERY emitted scenario log
                     (boot-once gate: each phase decision is a fresh
                     real process), the recorded exit codes 0 and the
                     actual run argv - a drifted binary or log, or a
                     receipt forged around them, fails the recompute.
                     The pass log content itself is checked verbatim,
                     not by an "OK" substring; every recorded facade
                     SDK header is re-hashed against live bytes.
  compile closure  : command_sha256 == sha256(json.dumps(command));
                     the .cpo and .d files in the link evidence dir
                     hash to object_sha256/new_dot_d_sha256; the .d's
                     real project-dep path set equals the recorded
                     `after` map keys; EVERY after dep must be covered
                     by `before` with an identical hash (before covering
                     after, not before subset of after); every recorded
                     dep path resolves to a real file inside the repo
                     and still hashes to its recorded value.
  kernel link      : manifest.result == PASS, hardware_tested false,
                     complete_kernel_link true; mach_kernel.sys hashes
                     to linked_kernel_sha256 and is kernel_bytes long;
                     the closure's recorded kernel sha/bytes/counts and
                     replaced/appended maps equal the manifest's; every
                     frozen-final snapshot input is re-hashed/re-sized
                     from disk AND its %04d- position prefix matches
                     its index; each input's `source` exists; for an
                     append round the appended object occupies NEW
                     trailing slots and every base slot stays at the
                     same index byte-identically.
  unapplied pieces : files.arm lacks the new line, the build patch
                     applies cleanly to a COPY of the real files.arm,
                     introduces the bus line and registers every
                     patched unit exactly once; builder
                     (prepare-automation.py) hashes to the integration
                     JSON source_sha256 (patch therefore unapplied),
                     objects patch_sha256 matches the patch file, the
                     objects patch applies cleanly to a COPY of the
                     builder and the patched AST enumerates a
                     peripheral_objects list equal to new_objects;
                     new_objects are unique AND equal the exact object
                     set derived from the live
                     check_i9100_peripheral_all.py C_SOURCES/CPP_SOURCES;
                     applied/hardware_enabled stay false.

Every filesystem path handed to this checker or loaded from evidence
must resolve inside the project root; symlink escapes are rejected.
What this proves: byte drift or wrong binding anywhere in the recorded
chain is detected. It does NOT prove the evidence was produced by an
honest run, does not re-execute compiles, and does not claim hardware
correctness.
"""
import argparse, ast, hashlib, json, re, sys
from pathlib import Path
from i9100_offline_build import REPO, ROOT, PLATFORM

UNIT = "i9100_gpio2_shared.cpp"
HEADER = "i9100_gpio2_shared.h"
# The delivery derives its unit contract from the closure's own
# recorded units/roles; UNIT/HEADER stay the model-receipt anchor.
MODELS = "i9100_gpio2_shared_test.cpp"
COMPILED = ("i9100_gpio2_shared.cpp",)
# manifest.sources = every compiled unit + its same-stem module header
MODEL_SOURCES = COMPILED + tuple(Path(n).stem + ".h" for n in COMPILED)
# receipt.sources = the unit set plus every contract header
RECEIPT_SOURCES = COMPILED + ("i9100_gpio2_shared.h",)
SCENARIOS = (
    "arg", "dirty-new", "dirty-legacy", "legacy-off",
    "legacy-first-enter", "on-prepare", "alloc-fail",
    "preparing-busy", "ticket-gates", "forge-owner", "overlap-owner",
    "reentry-trylock", "unlock-reentry", "irq-isr", "contend",
    "lost-update", "common-window", "prepare-race",
    "void-unlock-compat")
# boot-once gate: the smoke log plus one verbatim pass line per case
EXPECTED_LOGS = {"native-model-tests.log": ("PASS SMOKE",)}
for _s in SCENARIOS:
    EXPECTED_LOGS["scenario-" + _s + "-tests.log"] = (
        "PASS " + _s.upper().replace("-", "_"),)
FILES_ARM_LINE = ("iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/"
                  "i9100_gpio2_shared.cpp optional iokitcpp")
OBJECT_NAME = "iokit/i9100_gpio2_shared.cpo"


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
    """Extract dep paths from .d body text (after the first colon)."""
    text = body.split(":", 1)[1].replace("\\\n", " ")
    return [d.strip() for d in text.split() if d.strip()]


def resolve_dep(dep):
    p = Path(dep)
    if not p.is_absolute():
        p = PLATFORM / dep if (PLATFORM / dep).is_file() else REPO / dep
    return p.resolve()


def apply_patch_on_copy(target_text, patch_text, must_add):
    """Minimal unified-diff application to an in-memory copy.

    Every hunk must apply at its recorded position (context verified);
    returns the patched text. Rejects on any mismatch.
    """
    lines = target_text.splitlines(keepends=True)
    out = []
    cursor = 0
    hunks = re.finditer(
        r"@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@\n((?:[ \-+\\].*\n?)*)",
        patch_text)
    matched = False
    for h in hunks:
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
                    fail("patch context mismatch at line %d: %r vs %r"
                         % (i + 1, lines[i] if i < len(lines) else None,
                            text))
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
        fail("no hunks found in patch")
    out.extend(lines[cursor:])
    patched = "".join(out)
    if must_add not in patched:
        fail("patched copy does not introduce the expected line")
    return patched


def patch_added_lines(patch_text, prefix):
    return sorted({pl[1:].strip() for pl in patch_text.splitlines()
                   if pl.startswith("+" + prefix)})


def ast_list(text, name):
    """literal_eval of every `name = [...]` assignment in the source."""
    tree = ast.parse(text)
    found = []
    for node in ast.walk(tree):
        if isinstance(node, ast.Assign):
            for tgt in node.targets:
                if isinstance(tgt, ast.Name) and tgt.id == name:
                    found.append(ast.literal_eval(node.value))
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--round", required=True,
                    help="Relay round tag the MODEL evidence belongs to")
    ap.add_argument("--closure-round", default=None,
                    help="Relay round the closure/kernel evidence was "
                         "produced in (default: same as --round); "
                         "fixture-only rounds bind a historical "
                         "closure explicitly instead of recompiling")
    ap.add_argument("--model", type=Path, required=True,
                    help="Model evidence dir (manifest + binary + receipt)")
    ap.add_argument("--closure", type=Path, required=True)
    ap.add_argument("--kernel", type=Path, required=True,
                    help="Link evidence dir")
    ap.add_argument("--build-patch", type=Path, required=True)
    ap.add_argument("--files-arm", type=Path, required=True)
    ap.add_argument("--objects-json", type=Path, required=True)
    ap.add_argument("--objects-patch", type=Path, required=True)
    ap.add_argument("--builder", type=Path, required=True,
                    help="prepare-automation.py the objects patch targets")
    ap.add_argument("--peripheral-all", type=Path, required=True,
                    help="check_i9100_peripheral_all.py defining the "
                         "expected object set")
    a = ap.parse_args()

    # ---- model evidence: source+header -> binary/log/exit receipt --
    mdir = inside(a.model, "model evidence")
    if not mdir.is_relative_to((REPO / "out").resolve()):
        fail("model evidence outside XNU out/: " + str(mdir))
    man = load_json(mdir / "manifest.json", "model manifest")
    if man.get("result") != "PASS" or man.get("hardware_tested") is not False:
        fail("model manifest is not a successful offline record")
    tst_now = sha_path(ROOT / "xnu-S2I9100/port-tests" / MODELS)
    live = {n: sha_path(PLATFORM / n)
            for n in set(MODEL_SOURCES) | set(RECEIPT_SOURCES)}
    receipt_sources = {n: live[n] for n in RECEIPT_SOURCES}
    model_sources = {n: live[n] for n in MODEL_SOURCES}
    if man.get("sources") != model_sources:
        fail("model source/header SHA drift vs live bytes")
    if man.get("native_model") != MODELS or \
            man.get("native_model_sha256") != tst_now:
        fail("model test source drift vs live bytes")
    nm_artifact = inside(ROOT / (man.get("native_model_artifact") or ""),
                         "native model artifact")
    if not nm_artifact.is_file() or \
            sha_path(nm_artifact) != \
            man.get("native_model_artifact_sha256"):
        fail("native model artifact does not carry recorded bytes")
    receipt = load_json(mdir / "receipt.json", "model receipt")
    if receipt.get("schema") != "gpio2-shared-model-receipt/1":
        fail("unrecognized model receipt schema")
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
    run_ok = False
    for r in runs:
        if r.get("exit_code") == 0 and r.get("command"):
            try:
                ran = inside(r["command"][0], "run argv0")
            except RuntimeError:
                continue
            if ran.is_file() and \
                    sha_path(ran) == receipt["binary_sha256"]:
                run_ok = True
    if not run_ok:
        fail("receipt records no successful run of the bound binary")
    # every recorded scenario log must carry the recorded bytes AND the
    # verbatim pass line for that boot's decision
    logs = receipt.get("logs")
    if not isinstance(logs, dict) or set(logs) != set(EXPECTED_LOGS):
        fail("receipt log set is not the exact scenario contract")
    for name, expected in EXPECTED_LOGS.items():
        lp = mdir / name
        if not lp.is_file() or \
                sha_path(lp) != logs[name].get("sha256"):
            fail("scenario log %s bytes drift vs receipt" % name)
        rec_lp = inside(ROOT / logs[name]["path"],
                        "receipt log " + name)
        if not rec_lp.is_file() or \
                sha_path(rec_lp) != logs[name]["sha256"]:
            fail("receipt log path %s not the recorded bytes" % name)
        text = lp.read_text(errors="replace")
        if tuple(text.splitlines()) != expected:
            fail("scenario log %s is not the verbatim pass list" % name)
        if "NOT OK" in text or re.search(
                r"\b(FAIL|ERROR|Assertion)\b", text):
            fail("scenario log %s carries failure markers" % name)
    exits = receipt.get("exit_codes")
    if not isinstance(exits, dict) or \
            any(v != 0 for v in exits.values()) or \
            len(exits) != len(SCENARIOS) + 1:
        fail("receipt exit codes are not 0 for every real invocation")
    if receipt.get("sources") != receipt_sources or \
            receipt.get("models_sha256") != tst_now:
        fail("receipt source/header/test SHA drift vs live bytes")
    for hdr, recorded in receipt.get("model_headers", {}).items():
        p = inside(ROOT / "xnu-S2I9100/port-tests" / hdr,
                   "model header " + hdr)
        if not p.is_file() or sha_path(p) != recorded:
            fail("model header %s drift vs live bytes" % hdr)
    sdk_dir = ROOT / "xnu-S2I9100/port-tests/offline-native-sdk"
    for rel, recorded in receipt.get("facade_headers", {}).items():
        p = inside(sdk_dir / rel, "facade header " + rel)
        if not p.is_file() or sha_path(p) != recorded:
            fail("facade header %s drift vs live bytes" % rel)

    closure_round = a.closure_round or a.round

    # ---- compile closure: command/.d/.o bytes, dep maps ------------
    clo = load_json(a.closure, "closure json")
    if clo.get("round") != closure_round:
        fail("closure round %r != --closure-round %r"
             % (clo.get("round"), closure_round))
    units = clo.get("units", {})
    roles = clo.get("role", {})
    if not units or set(units) != set(roles) or \
            set(roles.values()) - {"replace", "append"}:
        fail("closure must record a non-empty units/role contract")
    replace_units = {u for u, r in roles.items() if r == "replace"}
    append_units = {u for u, r in roles.items() if r == "append"}
    obj_suffix = {u: ".cpo" if u.endswith(".cpp") else ".o"
                  for u in units}
    evdir = inside(ROOT / clo["evidence_dir"], "closure evidence dir")
    live_src = {n: sha_path(PLATFORM / n) for n in units}
    live_hdr = {n: sha_path(PLATFORM / (Path(n).stem + ".h"))
                for n in units}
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
        if after.get(str(PLATFORM / unit)) != live_src[unit]:
            fail("%s recorded source dep hash != live source" % unit)
        if after.get(str(PLATFORM / (Path(unit).stem + ".h"))) != \
                live_hdr[unit]:
            fail("%s recorded header dep hash != live header" % unit)

    # ---- kernel link: kernel bytes + every frozen input ------------
    kdir = inside(a.kernel, "kernel evidence")
    if kdir != evdir:
        fail("--kernel dir does not match closure evidence dir")
    km = load_json(kdir / "manifest.json", "kernel manifest")
    if km.get("result") != "PASS" or \
            km.get("complete_kernel_link") is not True or \
            km.get("hardware_tested") is not False:
        fail("kernel manifest is not a complete offline PASS link")
    expected_sources = dict(live_src)
    expected_sources.update({Path(u).stem + ".h": live_hdr[u]
                             for u in units})
    if km.get("sources") != expected_sources:
        fail("kernel manifest sources drift vs live bytes")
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
                    fail("%s object source bytes != frozen slot"
                         % unit)
                if item["sha256"] != urec["object_sha256"]:
                    fail("frozen %s slot != closure-recorded object"
                         % unit)
                if urec.get("frozen_final_sha256") != item["sha256"]:
                    fail("%s closure frozen_final_sha256 mismatch"
                         % unit)
    if seen_units != set(units):
        fail("missing frozen input slots for: %s"
             % (set(units) - seen_units,))

    # ---- replace/append binding to the base freeze ------------------
    # A self-consistent manifest is never enough: every retained input
    # slot must equal, in order and byte-exact, what the BASE link's own
    # frozen snapshot recorded (source path + sha256 + size).
    replaced = km.get("replaced_objects", {})
    appended = km.get("appended_objects", {})
    base_snap = load_json(
        inside(ROOT / km["base"], "base link") /
        "frozen-final/snapshot.json", "base frozen snapshot")
    base_inputs = base_snap.get("inputs", [])
    if snap.get("result") != "PASS" or base_snap.get("result") != "PASS":
        fail("base/current frozen snapshots must both record PASS")

    if set(replaced) != replace_units or set(appended) != append_units:
        fail("manifest replaced/appended maps drift vs closure roles")
    # replace binding: `previous` must hash to the base frozen slot's
    # recorded bytes; `current` must be the closure-recorded object.
    prev_by_name = {Path(x["frozen"]).name: x["sha256"]
                    for x in base_inputs}
    for unit in replace_units:
        rep = replaced[unit]
        previous = inside(rep["previous"], "replaced previous")
        current = inside(rep["current"], "replaced current")
        if sha_path(current) != recs[unit]["object_sha256"]:
            fail("%s replaced current != closure-recorded object" % unit)
        if prev_by_name.get(previous.name) != sha_path(previous):
            fail("%s replaced previous != base frozen slot" % unit)
    # append binding: each appended path must be the closure-recorded
    # object and every appended object occupies a NEW trailing slot.
    for unit in append_units:
        entry = appended[unit]
        app_obj = inside(entry["current"] if isinstance(entry, dict)
                         else entry, "appended object")
        if sha_path(app_obj) != recs[unit]["object_sha256"]:
            fail("%s appended object != closure-recorded object" % unit)
    if len(inputs) != len(base_inputs) + len(append_units):
        fail("input count drift vs base freeze + appended units")
    for i, item in enumerate(inputs[len(base_inputs):]):
        if not any(Path(item["frozen"]).name.endswith(u + obj_suffix[u])
                   for u in append_units):
            fail("trailing frozen slot %d is not an appended object" % i)
    # in-order retained check: every base slot must sit at the same
    # index byte-identically, except replace slots which keep their
    # name but carry the new object bytes.
    replace_by_slot = {u + obj_suffix[u]: u for u in replace_units}
    for i, bitem in enumerate(base_inputs):
        cur = inputs[i]
        bname = Path(bitem["frozen"]).name
        match = next((u for u in replace_by_slot
                      if bname.endswith(u)), None)
        if match is not None:
            if Path(cur["frozen"]).name != bname:
                fail("replace slot changed identity at index %d" % i)
            if cur["sha256"] != recs[replace_by_slot[match]][
                    "object_sha256"]:
                fail("replace slot does not carry the new object")
        else:
            if (Path(cur["frozen"]).name, cur["sha256"], cur["bytes"]) \
                    != (bname, bitem["sha256"], bitem["bytes"]):
                fail("retained input slot drifted at index %d" % i)

    # ---- unapplied build patch (on copy) ---------------------------
    farm = inside(a.files_arm, "files.arm")
    farm_text = farm.read_text()
    if FILES_ARM_LINE in farm_text:
        fail("build patch line already applied to live files.arm")
    bp = inside(a.build_patch, "build patch").read_text()
    patched_farm = apply_patch_on_copy(farm_text, bp,
                                     FILES_ARM_LINE + "\n")
    for line in patch_added_lines(bp, "iokit/"):
        if patched_farm.count("\n" + line + "\n") != 1 and \
                not patched_farm.startswith(line + "\n"):
            fail("files.arm registration not exactly once: " + line)

    # ---- unapplied objects integration (on copy) -------------------
    objects = load_json(a.objects_json, "objects integration json")
    if objects.get("applied") or objects.get("hardware_enabled"):
        fail("objects integration claims applied/hardware_enabled")
    new_objects = objects.get("new_objects", [])
    if OBJECT_NAME not in new_objects:
        fail("objects manifest missing " + OBJECT_NAME)
    if len(new_objects) != len(set(new_objects)):
        fail("objects manifest new_objects are not unique")
    if len(new_objects) != km.get("peripheral_objects"):
        fail("objects manifest count != kernel peripheral_objects")
    pa = inside(a.peripheral_all, "peripheral-all checker")
    pa_src = pa.read_text()
    c_srcs = ast_list(pa_src, "C_SOURCES")
    cpp_srcs = ast_list(pa_src, "CPP_SOURCES")
    if len(c_srcs) != 1 or len(cpp_srcs) != 1:
        fail("peripheral-all must define exactly one C/CPP_SOURCES each")
    expected = {"iokit/" + Path(s).stem + ".o" for s in c_srcs[0]} | \
               {"iokit/" + Path(s).stem + ".cpo" for s in cpp_srcs[0]}
    if set(new_objects) != expected:
        fail("new_objects != C_SOURCES+CPP_SOURCES derived object set")
    builder = inside(a.builder, "builder")
    builder_text = builder.read_text()
    if sha_path(builder) != objects.get("source_sha256"):
        fail("builder bytes drift vs integration source_sha256 "
             "(patch may have been applied)")
    op = inside(a.objects_patch, "objects patch")
    if sha_path(op) != objects.get("patch_sha256"):
        fail("objects patch bytes drift vs recorded patch_sha256")
    patched_builder = apply_patch_on_copy(
        builder_text, op.read_text(), "'" + OBJECT_NAME + "'")
    plists = ast_list(patched_builder, "peripheral_objects")
    if len(plists) != 1:
        fail("patched builder must define exactly one peripheral_objects")
    if sorted(plists[0]) != sorted(new_objects):
        fail("patched builder peripheral_objects != manifest new_objects")

    print("gpio2-shared delivery byte-chain binding PASS "
          "(model_round=%s closure_round=%s declared_source=%s)"
          % (a.round, closure_round, str(a.closure)))


if __name__ == "__main__":
    main()
