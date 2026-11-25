#!/usr/bin/env python3
"""R129 eMMC parent-borrow delivery checker (byte-chain closure round).

Nothing is trusted from recorded booleans, counts, names or self-reported
shas. Every receipt sha is recomputed against real bytes; host compile
transitive dependencies are re-parsed from the actual -MMD depfiles and
compared as exact sets; scenario stdout must be byte-exact PASS lines;
the R125 ARM closure .d files are parsed with a real make-style parser
and compared as exact sets against the recorded before/after maps; the
unit compile argv is compared in exact order against the frozen R125
compile-commands template with only the live->staged source substitution
allowed; the 884 frozen link inputs are bound positionally in original
order against the R124 base link.filelist snapshot bytes. Round identity:
--round R129 owns this delivery verification and all coordination writes;
--model-round R128 owns the model receipt (read-only reused evidence);
--closure-round R125 is read-only ARM evidence; --base is the exact R124
link directory. --self-test copies evidence into this round's relay
fixture dir and requires every tamper to fail for its specific reason."""
import argparse, hashlib, json, os, shutil, subprocess
from pathlib import Path
from i9100_offline_build import REPO, ROOT

PT = REPO / "port-tests"
SCENARIOS = ["gate-off", "gate-failed", "open-borrow", "peer-claims",
             "children-counts", "rejects", "unwind-order",
             "parser-fail-unwind", "alloc-depth", "close-fail-entry",
             "close-fail-inner", "close-fail-release", "irq-isr",
             "borrow-slot-qualification", "register-root-off",
             "register-gate", "register-gate-illegal",
             "register-no-contract"]
PARENT_SHA = "756001de9e4f50aebb3310db93b325db44cf9d1e91487a19f1d191038d37fe47"
FIXTURE_SHA = "879334a928bbffffc67d57b584906c03bee10f1310a88a0f1362fc6dfb3724ef"
PREREQS = ["i9100_gpio2_shared_adapters.patch", "i9100_gpio2_single_owner.patch",
           "i9100_gpio2_parent_borrow.patch", "i9100_gpio2_parent_bootstrap.patch"]
BOOT = "i9100_emmc_boot.cpp"
WRAPS = ["i9100_camera_mmio_read", "i9100_camera_mmio_write",
         "i9100_emmc_native_close", "i9100_peripheral_parent_release",
         "i9100_peripheral_native_hold_put"]
CC_SHA = "fd8aa78d99f70efb95b6cc01d9320ac6e14869ae19d4b5b290119558f1277c79"
LINK_FILELIST_SHA = "65e64751087a144c2d28b69f65130a13ae8f69a71cd320d57c135e09ae94f955"
BASE_KERNEL_SHA = "d69e671baae344ac4082c3de7605edaa162ef4111c119dd1eb533d1837866523"
BASE_KERNEL_BYTES = 8662084
BASE_DIR_NAME = "audio-client-link-20261125-174430-842384"
BOOT_SLOT = 849
RETAINED_SLOTS = {803: "i9100_peripheral_native", 817: "AppleARMPE", 701: "IOS7I9100SDMMC"}
# Fixed host source contract of the frozen R128 model checker: exact order,
# unique labels, no missing/extra/duplicate entries ever accepted.
C_SOURCES = ["i9100_emmc.c", "i9100_emmc_layout.c", "i9100_emmc_writer.c",
             "i9100_emmc_host.c", "i9100_emmc_boot_contract.c",
             "i9100_emmc_clock.c", "i9100_gpio_broker.c",
             "i9100_clock_gates.c", "i9100_irq_registry.c",
             "i9100_peripheral_board.c", "i9100_irq_cascade.c",
             "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_bluetooth_h4.c", "i9100_bcm_f2.c",
             "i9100_emmc_idmac.c", "i9100_dma_guard.c",
             "i9100_emmc_native_fixture.c"]
CPP_SOURCES = ["i9100_emmc_native.cpp", "i9100_emmc_worker.cpp",
               "i9100_camera_mmio.cpp", "IOS6I9100EMMCStorage.cpp",
               "IOS6I9100EMMCRaw.cpp", "IOS6I9100EMMCBlockDriver.cpp",
               "i9100_emmc_alias.cpp", "i9100_emmc_publication.cpp",
               "i9100_emmc_boot.cpp", "i9100_peripheral_native.cpp",
               "i9100_dma_native.cpp", "i9100_gpio2_shared.cpp"]
ALL_SOURCES = C_SOURCES + CPP_SOURCES
EXPECTED_LABELS = (["patch-replay"] + ["host-" + s for s in ALL_SOURCES]
                   + ["host-test-compile", "compile-models"])
# The frozen R128 model checker bytes (pinned: the recipe contract source).
MODEL_CHECKER_SHA = "8ef3d9bd9b01a831f9e48199a1f70729e127c4cd4566e3589b7ff03a40e4adbf"
# Canonical identity of the fixed R128 model evidence this delivery reviews.
R128_EVIDENCE_NAME = "emmc-parent-model-20261125-233606-197761"


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def fail(name):
    raise RuntimeError("delivery-binding:" + name)


def parse_depfile_bytes(raw):
    # Real make-style depfile parser: join backslash-newline continuations,
    # drop the target prefix up to the first colon, split the rest.
    text = raw.decode("utf-8")
    text = text.replace("\\\r\n", " ").replace("\\\n", " ")
    i = text.find(":")
    if i < 0:
        return []
    return sorted(set(t for t in text[i + 1:].split() if t and t != "\\"))


def check(model_dir, closure_json, base, patch_sha, out,
          meta_path=None, stage_dir=None, round_="R129",
          closure_round="R125", model_round="R128"):
    result = []

    def req(cond, name):
        if not cond:
            fail(name)
        result.append(name)

    def resolve_under(path, root, name):
        p = Path(path).resolve()
        rp = Path(root).resolve()
        if p != rp and not str(p).startswith(str(rp) + os.sep):
            fail(name)
        return p

    out = Path(out).resolve()
    r129 = (ROOT / "_relay/rounds/R129").resolve()
    rout = (REPO / "out").resolve()
    # Preflight: every input/output path normalized and role-checked BEFORE
    # any write. Writes may only land inside this round's relay.
    if out != r129 and not str(out).startswith(str(r129) + os.sep):
        fail("out-escape")
    e = Path(model_dir).resolve()
    if not (str(e).startswith(str(rout) + os.sep) or
            str(e).startswith(str(r129) + os.sep)):
        fail("model-dir-root")
    if not (e / "receipt.json").is_file():
        fail("model-dir-missing")
    cj = Path(closure_json).resolve()
    r125r = str((ROOT / "_relay/rounds/R125").resolve()) + os.sep
    if not (str(cj).startswith(r125r) or str(cj).startswith(str(r129) + os.sep)):
        fail("closure-json-root")
    base_dir = Path(base).resolve()
    want_base = (rout / BASE_DIR_NAME).resolve()
    if base_dir != want_base:
        fail("base-exact-root")
    if not base_dir.is_dir():
        fail("base-dir")
    stage = Path(stage_dir).resolve() if stage_dir else         (ROOT / "_relay/rounds/R128/staged").resolve()
    r128r = (ROOT / "_relay/rounds/R128").resolve()
    if not (str(stage).startswith(str(r128r) + os.sep)
            or str(stage).startswith(str(r129) + os.sep)):
        fail("stage-root")

    receipt = json.loads((e / "receipt.json").read_text())
    a = json.loads(cj.read_text())
    meta = json.loads(Path(meta_path or PT / "i9100_emmc_parent_borrow.json").read_text())

    req(round_ == "R129", "round-self")
    req(model_round == "R128", "model-round-arg")
    req(closure_round == "R125", "closure-round")
    req(receipt.get("receipt") == "i9100-emmc-parent-model-receipt/4", "receipt-schema")
    req(receipt.get("round") == model_round, "model-round")
    req(receipt.get("closure_round") == "R125", "model-closure-round")
    req(a.get("round") == "R125", "audit-round")
    # metadata / patch chain
    req(sha(PT / "i9100_emmc_parent_borrow.patch") == patch_sha
        == meta["patch_sha256"] == receipt["patch_sha256"], "patch-sha")
    req(meta["applied"] is False and receipt["patch_applied"] is False, "unapplied")
    req([p["name"] for p in meta["requires"]["parent_native_patches"]] == PREREQS,
        "metadata-prereq-names")
    for p in meta["requires"]["parent_native_patches"]:
        req(sha(PT / p["name"]) == p["sha256"], "prereq-bytes-" + p["name"])
    req(meta["requires"]["parent_native_staged_sha256"] == PARENT_SHA, "metadata-parent")
    parent = resolve_under(ROOT / "_relay/rounds/R124/staged/i9100_peripheral_native.cpp",
                           ROOT / "_relay", "parent-root")
    req(sha(parent) == PARENT_SHA == receipt["parent_staged_sha256"]
        == a["parent_staged_sha256"], "parent-operand")
    for name in ("i9100_emmc_boot.cpp", "i9100_emmc_boot.h"):
        live = REPO / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform" / name
        req(sha(live) == meta["sources"]["iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/" + name],
            "live-frozen-" + name)
    # real replay: live+patch == this round stage == R125 stage
    req(sha(stage / BOOT) == receipt["staged_boot_sha256"], "staged-boot")
    req(sha(stage / "i9100_emmc_boot.h") == receipt["staged_boot_header_sha256"], "staged-booth")
    r125_stage = resolve_under(ROOT / "_relay/rounds/R125/staged",
                               ROOT / "_relay/rounds/R125", "r125-stage-root")
    req(sha(r125_stage / BOOT) == sha(stage / BOOT), "stage-equivalence")
    req(sha(r125_stage / "i9100_emmc_boot.h") == sha(stage / "i9100_emmc_boot.h"),
        "stage-hdr-equivalence")
    replay = out / "replay" / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"
    replay.mkdir(parents=True, exist_ok=True)
    for name in ("i9100_emmc_boot.cpp", "i9100_emmc_boot.h"):
        (replay / name).write_bytes(
            (REPO / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform" / name).read_bytes())
    p = subprocess.run(["git", "apply", "--unsafe-paths", "--directory=replay",
                        str(PT / "i9100_emmc_parent_borrow.patch")],
                       cwd=out, capture_output=True, text=True)
    req(p.returncode == 0, "replay-apply")
    req(sha(replay / BOOT) == sha(stage / BOOT), "replay-boot")
    req(sha(replay / "i9100_emmc_boot.h") == sha(stage / "i9100_emmc_boot.h"), "replay-booth")
    req(receipt["derived_staged"]["i9100_emmc_boot.cpp"] == sha(stage / BOOT), "derived-boot")
    # model manifest real bytes
    req(receipt["result"] == "PASS" and receipt["hardware_tested"] is False, "manifest")
    req(receipt["test_source_sha256"] == sha(PT / "i9100_emmc_parent_test.cpp"), "test-sha")
    req(receipt["model_header_sha256"] == sha(PT / "i9100_emmc_parent_model.h"), "model-sha")
    req(receipt["fixture_sha256"] == FIXTURE_SHA, "fixture-sha")
    req(sha(ROOT / "assets/i9100-backup/mmcblk0-head1mb.img") == FIXTURE_SHA, "fixture-bytes")
    req(receipt["scenario_names"] == SCENARIOS, "scenario-set")
    req(receipt["workloop_facade_sha256"] == sha(PT / "i9100_emmc_workloop_facade.inc"),
        "workloop-facade")
    for n, s in receipt["nested_fixtures"].items():
        req(sha(PT / n) == s, "nested-" + n)
    # per-compile: argv/cwd/exit/actual/object/log/real -MMD deps
    esdk = REPO / "port-tests/emmc-storage-sdk"
    sdk = REPO / "port-tests/offline-native-sdk"
    platf = REPO / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"
    common = ["-O1", "-Wall", "-Wextra", "-Werror", "-fno-pie",
              "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
              "-I" + str(esdk), "-I" + str(sdk), "-I" + str(platf)]
    compiles = [c for c in receipt["compiles"] if c.get("actual") and c["label"] not in ("compile-models", "host-test-compile")]
    # fixed source contract: exact 34-record sequence in original order -
    # patch-replay, host-<source> for the fixed 19 C + 12 CPP sources, then
    # host-test-compile and compile-models. A missing/extra/duplicate or
    # reordered record is a hard failure; the receipt can never shrink the
    # model. The frozen model-checker bytes are pinned as the recipe source.
    req(sha(PT / "check_i9100_emmc_parent.py") == MODEL_CHECKER_SHA, "model-checker-frozen")
    req([c["label"] for c in receipt["compiles"]] == EXPECTED_LABELS, "compile-label-sequence")
    req(sorted(c["source"] for c in compiles) == sorted(ALL_SOURCES)
        and len(set(c["source"] for c in compiles)) == 31, "compile-source-set")
    plat_canon = os.path.realpath(str(platf))
    obj_order = []
    wrapper_seen = False
    for c in compiles:
        label = c["label"]
        req(label == "host-" + c["source"], "compile-label-form-" + label)
        req(sha(e / (label + ".log")) == c["log_sha256"], "compile-log-" + label)
        req(os.path.realpath(str(c["cwd"])) == plat_canon, "compile-cwd-" + label)
        req(c.get("exit_code") == 0, "compile-exit-" + label)
        act = Path(c["actual"])
        req(act.is_file() and sha(act) == c["actual_sha256"], "compile-src-sha-" + label)
        # every actual input canonical-bound to its fixed role: the real
        # production platform source, the read-only R128 stage, the R128
        # wrapper/fixture/dma override copies - nothing else.
        acanon = os.path.realpath(str(act))
        if c["source"] == BOOT:
            role_ok = acanon == os.path.realpath(str(stage / BOOT))
        elif c["source"] == "i9100_peripheral_native.cpp":
            role_ok = acanon == os.path.realpath(str(
                ROOT / "_relay/rounds/R128/model-scratch" / R128_EVIDENCE_NAME / "i9100_peripheral_native.cpp"))
        elif c["source"] in ("i9100_emmc_native_fixture.c", "i9100_dma_native.cpp"):
            sub = "fixtures" if c["source"] == "i9100_emmc_native_fixture.c" else "dma"
            role_ok = acanon == os.path.realpath(str(
                ROOT / "_relay/rounds/R128/model-scratch" / R128_EVIDENCE_NAME / sub / c["source"]))
        else:
            role_ok = acanon == os.path.realpath(str(platf / c["source"]))
        req(role_ok, "compile-actual-canonical-" + label)
        req(str(act) in c["argv"], "compile-argv-src-" + label)
        av = c["argv"]
        # exact-order full recipe match against the fixed model-checker
        # recipe: compiler/std/common-flags/-MMD/-MF/dep/-c/src/-o/obj with
        # only the depfile/source/object path slots variable, and those
        # slots must be self-consistent with the record (bytes re-hashed).
        cpp = c["source"].endswith(".cpp")
        expect_fixed = (["clang++" if cpp else "clang",
                         "-std=c++11" if cpp else "-std=c99"] + common +
                        ["-MMD", "-MF"])
        objname = "host-model-" + c["source"] + ".o"
        depname = "host-" + c["source"] + ".d"
        evreal = os.path.realpath(str(rout / R128_EVIDENCE_NAME))
        objcanon = os.path.realpath(str(rout / R128_EVIDENCE_NAME / objname))
        depcanon = os.path.realpath(str(rout / R128_EVIDENCE_NAME / depname))
        req(len(av) == len(expect_fixed) + 5, "compile-argv-shape-" + label)
        if len(av) == len(expect_fixed) + 5:
            req(av[:len(expect_fixed)] == expect_fixed, "compile-argv-exact-" + label)
            tail = av[len(expect_fixed):]
            req(tail[0] == c["depfile"] and tail[1] == "-c"
                and tail[2] == c["actual"] and tail[3] == "-o"
                and os.path.realpath(tail[4]) == objcanon
                and os.path.realpath(tail[0]) == depcanon,
                "compile-argv-slots-" + label)
        obj = Path(objcanon)
        req(obj.is_file() and sha(obj) == c["object_sha256"], "compile-obj-" + label)
        obj_order.append(str(obj))
        depfile = Path(c["depfile"])
        req(os.path.realpath(str(depfile)) == depcanon, "depfile-canonical-" + label)
        req(depfile.is_file() and sha(depfile) == c["depfile_sha256"], "depfile-bytes-" + label)
        parsed = parse_depfile_bytes(depfile.read_bytes())
        recorded = sorted(set(d["path"] for d in c["dependencies"]))
        req(parsed == recorded, "dep-set-" + label)
        for d in c["dependencies"]:
            req(Path(d["path"]).is_file() and sha(d["path"]) == d["sha256"], "dep-sha-" + label)
        if c["source"] == "i9100_peripheral_native.cpp":
            wfixed = (ROOT / "_relay/rounds/R128/model-scratch" / R128_EVIDENCE_NAME / "i9100_peripheral_native.cpp").resolve()
            req(act == wfixed, "wrapper-path")
            req((ROOT / receipt["wrapper_source"]).resolve() == wfixed, "wrapper-source-field")
            req(str(parent) in act.read_text(), "wrapper-include")
            wrapper_seen = True
        if c["source"] == BOOT:
            req(act == (stage / BOOT).resolve(), "boot-stage-src")
    req(wrapper_seen, "wrapper-compiled")
    # test TU compiled once as its own object with real transitive deps
    trec = [c for c in receipt["compiles"] if c["label"] == "host-test-compile"]
    req(len(trec) == 1, "test-compile-present")
    tc = trec[0]
    testsrc = (PT / "i9100_emmc_parent_test.cpp").resolve()
    req(tc.get("exit_code") == 0, "test-exit-zero")
    req(sha(e / "host-test-compile.log") == tc["log_sha256"], "test-log-sha")
    req(os.path.realpath(str(tc["cwd"])) == plat_canon, "test-cwd-canonical")
    req(Path(tc["actual"]).resolve() == testsrc, "test-src-canonical")
    req(tc["actual_sha256"] == sha(testsrc) == receipt["test_source_sha256"], "test-src-sha")
    tav = tc["argv"]
    cpp_common = (["clang++", "-std=c++11"] + common +
                  ["-MMD", "-MF"])
    req(len(tav) == len(cpp_common) + 5, "test-argv-shape")
    if len(tav) == len(cpp_common) + 5:
        req(tav[:len(cpp_common)] == cpp_common, "test-argv-exact")
        ttail = tav[len(cpp_common):]
        evreal_t = os.path.realpath(str(rout / R128_EVIDENCE_NAME))
        req(ttail[0] == tc["depfile"] and ttail[1] == "-c"
            and ttail[2] == tc["actual"] and ttail[3] == "-o"
            and os.path.realpath(ttail[4]) == os.path.realpath(str(rout / R128_EVIDENCE_NAME / "host-model-test.o"))
            and os.path.realpath(ttail[0]) == os.path.realpath(str(rout / R128_EVIDENCE_NAME / "host-test-compile.d")),
            "test-argv-slots")
    tdep = Path(tc["depfile"])
    req(os.path.realpath(str(tdep)) == os.path.realpath(str(rout / R128_EVIDENCE_NAME / "host-test-compile.d")),
        "test-depfile-canonical")
    req(tdep.is_file() and sha(tdep) == tc["depfile_sha256"], "test-depfile-bytes")
    parsed_t = parse_depfile_bytes(tdep.read_bytes())
    req(parsed_t == sorted(set(d["path"] for d in tc["dependencies"])), "test-dep-set")
    req(any(d["path"].endswith("i9100_peripheral_parent.h") for d in tc["dependencies"])
        and any(d["path"].endswith("i9100_emmc_boot.h") for d in tc["dependencies"])
        and len(tc["dependencies"]) > 20, "test-dep-transitive")
    for d in tc["dependencies"]:
        req(Path(d["path"]).is_file() and sha(d["path"]) == d["sha256"], "test-dep-sha")
    tobj = Path(os.path.realpath(str(rout / R128_EVIDENCE_NAME / "host-model-test.o")))
    req(tobj.is_file() and sha(tobj) == tc["object_sha256"], "test-object-bytes")
    obj_order.append(str(tobj))
    # link recipe: exact-order full argv match with the fixed recipe
    link = [c for c in receipt["compiles"] if c["label"] == "compile-models"][0]
    req(link.get("exit_code") == 0, "link-exit-zero")
    req(sha(e / "compile-models.log") == link["log_sha256"], "link-log-sha")
    req(os.path.realpath(str(link["cwd"])) == plat_canon, "link-cwd-canonical")
    lav = link["argv"]
    recorded_inputs = [i["path"] for i in link["link_inputs_in_order"]]
    prefix = (["clang++", "-std=c++11"] + common + ["-no-pie"])
    suffix_wraps = ["-Wl,--wrap=" + w for w in WRAPS] + ["-lpthread"]
    expect_len = len(prefix) + len(recorded_inputs) + 2 + len(suffix_wraps)
    req(len(lav) == expect_len, "link-argv-shape")
    if len(lav) == expect_len:
        req(lav[:len(prefix)] == prefix, "link-argv-exact-head")
        mid = lav[len(prefix):len(prefix) + len(recorded_inputs)]
        req(mid == recorded_inputs, "link-object-order")
        tail2 = lav[len(prefix) + len(recorded_inputs):]
        outcanon = os.path.realpath(tail2[1]) if Path(tail2[1]).is_file() else ""
        req(tail2[0] == "-o" and Path(tail2[1]).name == "models"
            and outcanon == os.path.realpath(str(rout / R128_EVIDENCE_NAME / "models"))
            and Path(tail2[1]).is_file() and sha(tail2[1]) == link["model_binary_sha256"],
            "link-output-slot")
        req(tail2[2:] == suffix_wraps, "link-argv-exact-tail")
    req([Path(x).name for x in recorded_inputs] == [Path(x).name for x in obj_order], "link-object-order-names")
    req(recorded_inputs[-1].replace(chr(92), "/").endswith("host-model-test.o")
        and link.get("test_object", "").replace(chr(92), "/").endswith("host-model-test.o"),
        "link-test-object")
    for i in link["link_inputs_in_order"]:
        ip = Path(i["path"])
        req(ip.is_file() and sha(ip) == i["sha256"], "link-input-bytes")
        req(ip.name.startswith("host-model-")
            and os.path.realpath(str(ip)) == os.path.realpath(str(rout / R128_EVIDENCE_NAME / ip.name)),
            "link-input-canonical")
    req(link["wraps_in_order"] == WRAPS, "link-wraps")
    mb = e / "models"
    req(sha(mb) == link["model_binary_sha256"], "model-binary")
    req(sha(e / "actual-contract.bin") == receipt["actual_contract_sha256"], "contract-bin")
    # per-scenario: exact argv, real binary, byte-exact stdout
    req(len(receipt["scenario_runs"]) == len(SCENARIOS)
        and sorted(r["scenario"] for r in receipt["scenario_runs"]) == sorted(SCENARIOS),
        "scenario-runs")
    runs = {r["scenario"]: r for r in receipt["scenario_runs"]}
    for sc in SCENARIOS:
        r = runs[sc]
        req(r["exit_code"] == 0, "scenario-exit-" + sc)
        req(len(r["argv"]) == 2 and r["argv"][1] == sc, "scenario-argv-" + sc)
        binpath = Path(r["argv"][0])
        req(r.get("cwd") and Path(r["cwd"]).is_dir()
            and os.path.realpath(r["cwd"]) == os.path.realpath(str(platf)),
            "scenario-cwd-" + sc)
        # full canonical identity: the path itself must be the real models
        # binary of a genuine emmc-parent evidence run - this directory or
        # the read-only original the receipt was copied from - never just
        # a basename or self-reported sha.
        canon = os.path.realpath(str(binpath)) if binpath.is_file() else ""
        # fixed identity: the binary is either this evidence copy's own
        # models or the read-only original R128 evidence models - full
        # canonical path equality, never a forged new prefix.
        orig = os.path.realpath(str(rout / R128_EVIDENCE_NAME / "models"))
        req(binpath.is_file() and binpath.name == "models"
            and sha(binpath) == link["model_binary_sha256"]
            and canon == orig,
            "scenario-binary-" + sc)
        env = r.get("env") or {}
        fx = env.get("I9100_EMMC_HISTORICAL_SOURCE", "/nonexistent")
        req(os.path.realpath(fx) == os.path.realpath(str(ROOT / "assets/i9100-backup/mmcblk0-head1mb.img"))
            and sha(fx) == FIXTURE_SHA,
            "scenario-env-fixture-" + sc)
        rp = env.get("I9100_EMMC_BOOT_MODEL_RECORD", "")
        req(os.path.realpath(rp) == os.path.realpath(str(rout / R128_EVIDENCE_NAME / "actual-contract.bin"))
            and sha(rp) == receipt["actual_contract_sha256"],
            "scenario-env-record-" + sc)
        lp = e / ("scenario-" + sc + ".log")
        req(sha(lp) == r["log_sha256"], "scenario-log-sha-" + sc)
        req(lp.read_bytes() == ("PASS emmc-parent " + sc + "\n").encode(), "log-exact-" + sc)
    # R125 closure: base identity, kernel, filelist order
    req(a["base"].replace("\\", "/").endswith(BASE_DIR_NAME), "base-exact")
    bk = base_dir / "mach_kernel.sys"
    req(bk.is_file() and sha(bk) == BASE_KERNEL_SHA
        and bk.stat().st_size == BASE_KERNEL_BYTES, "base-kernel")
    lf = base_dir / "link.filelist"
    req(lf.is_file() and sha(lf) == LINK_FILELIST_SHA, "base-filelist-bytes")
    ordered = [Path(x).name for x in lf.read_text().split()]
    req(len(ordered) == 884, "base-filelist-884")
    evd = resolve_under(ROOT / a["evidence_dir"], rout, "evidence-root")
    req(evd.is_dir(), "evidence-dir")
    role = a["role"] if isinstance(a["role"], dict) else {x: 1 for x in a["role"]}
    rep = a["replaced_objects"]
    if not isinstance(rep, dict):
        rep = {x: {} for x in rep}
    req(set(role) == {BOOT} and set(rep) == {BOOT} and not a.get("appended_objects"), "1R0A")
    slots = rep[BOOT]
    if slots:
        prev = Path(slots["previous"]).resolve()
        cur = resolve_under(ROOT / slots["current"], rout, "slot-current")
        req(str(prev).startswith(str(base_dir)), "slot-previous-base")
        req(prev.is_file() and cur.is_file() and sha(prev) != sha(cur), "slot-bytes-differ")
    for key in ("staged_sources", "compile_stage_sources"):
        req(set(a[key]) == {BOOT} and a[key][BOOT] == sha(r125_stage / BOOT), "audit-" + key)
    req(a["original_sources"][BOOT] ==
        sha(REPO / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform" / BOOT),
        "audit-original-src")
    req(a["replay_sha256"] == sha(r125_stage / BOOT), "audit-replay")
    req(a["replay_boot_header_sha256"] == sha(r125_stage / "i9100_emmc_boot.h"), "audit-replay-h")
    req(a["borrow_patch_sha256"] == patch_sha, "audit-patch-sha")
    phdr = REPO / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_peripheral_parent.h"
    req(sha(phdr) == a["parent_header_sha256"], "parent-header")
    kb = None
    for f in evd.iterdir():
        if f.is_file() and sha(f) == a["linked_kernel_sha256"]:
            kb = f
            break
    req(kb is not None and kb.stat().st_size == a["kernel_bytes"] == 8662148, "kernel-bytes")
    req(a["total_link_objects"] == 884, "link-count")
    # unit argv: exact-order compare against frozen compile-commands template
    u = a["units"][BOOT]
    cc = evd / "compile-commands.json"
    req(cc.is_file() and sha(cc) == CC_SHA, "compile-commands-bytes")
    tmpl = json.loads(cc.read_text())[0]["arguments"]
    cmd = u["command"]
    req(len(cmd) == len(tmpl), "argv-template-len")
    live_src_suffix = "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/" + BOOT
    mismatches = [(i, x, y) for i, (x, y) in enumerate(zip(cmd, tmpl)) if x != y]
    justified = bool(mismatches)
    real_stage = os.path.realpath(str(ROOT / "_relay/rounds/R125/staged" / BOOT))
    for i, x, y in mismatches:
        # the single allowed substitution must be the full canonical real
        # R125 staged operand path - never a bare suffix or a forged prefix
        if y.endswith(live_src_suffix) and Path(x).is_file()                 and os.path.realpath(x) == real_stage:
            continue
        justified = False
    req(justified, "argv-template-exact-order")
    req(hashlib.sha256(json.dumps(cmd).encode()).hexdigest() == u["command_sha256"], "argv-sha")
    obj = Path(u["object"])
    if not obj.is_absolute():
        obj = ROOT / obj
    req(obj.is_file() and sha(obj) == u["object_sha256"], "unit-object")
    obytes = obj.read_bytes()
    req(b"_i9100_peripheral_parent_borrow" in obytes
        and b"_i9100_peripheral_parent_release" in obytes, "borrow-symbols")
    # deps: real .d parse, exact set equality with the recorded maps
    prescan = evd / (BOOT + ".prescan.d")
    newd = evd / (BOOT + ".d")
    req(prescan.is_file() and sha(prescan) == u["prescan_dot_d_sha256"], "dotd-prescan")
    req(newd.is_file() and sha(newd) == u["new_dot_d_sha256"], "dotd-new")
    plat = REPO / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"

    def resolve_deps(tokens):
        # deps come out of the real .d either absolute or relative to the
        # actual compile cwd (the platform dir); resolve before comparing.
        out = []
        for t in tokens:
            q = t if t.startswith("/") or (len(t) > 2 and t[1] == ":") else str(plat / t)
            out.append(os.path.realpath(q))
        return sorted(set(out))
    pre_deps = resolve_deps(parse_depfile_bytes(prescan.read_bytes()))
    new_deps = resolve_deps(parse_depfile_bytes(newd.read_bytes()))
    req(isinstance(u["before"], dict) and isinstance(u["after"], dict), "dep-map")
    req(sorted(u["before"].keys()) == pre_deps, "dep-before-set")
    req(sorted(u["after"].keys()) == new_deps, "dep-after-set")
    for d, s in u["after"].items():
        req(Path(d).is_file() and sha(d) == s, "dep-after-sha")
    for d, s in u["before"].items():
        req(Path(d).is_file() and sha(d) == s, "dep-before-sha")
    req(any(d.endswith("i9100_peripheral_parent.h") for d in u["after"]), "parent-dep")
    liveb = (REPO / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform" / BOOT).read_bytes()
    req(b"i9100_peripheral_parent.h" not in liveb, "parent-dep-new")
    req(b"i9100_peripheral_parent.h" in (r125_stage / BOOT).read_bytes(), "staged-has-parent-hdr")
    req(set(u.get("new_dependencies") or []) == set(u["after"]) - set(u["before"]), "dep-diff")
    req(any(d.endswith("R125/staged/" + BOOT) and s == sha(r125_stage / BOOT)
            for d, s in u["after"].items()), "dep-stage-src")
    req(u["stable"] is True, "unit-stable")
    # 884 inputs: strict positional order against the R124 base snapshot
    mans = {}
    for m in a["frozen_input_manifests"]:
        mp = Path(m).resolve() if Path(m).is_absolute() else (ROOT / m).resolve()
        if not str(mp).startswith(str(ROOT.resolve()) + os.sep):
            fail("manifest-root")
        mf = json.loads(mp.read_text())
        req(mf["result"] == "PASS", "manifest-pass")
        tag = "frozen-final" if "frozen-final" in mf["inputs"][0]["frozen"] \
            else "frozen-reference" if "frozen-reference" in mf["inputs"][0]["frozen"] \
            else "frozen-aux" if "frozen-aux" in mf["inputs"][0]["frozen"] \
            else mp.parent.name
        req(tag not in mans, "manifest-role-unique")
        mans[tag] = mf["inputs"]
    fin = mans.get("frozen-final")
    ref = mans.get("frozen-reference")
    aux = mans.get("frozen-aux")
    req(fin and ref and len(fin) == 884 and len(ref) == 884, "frozen-884")
    # the auxiliary manifest is a required third role: exactly two inputs
    # in original order, each source canonical-equal to the real R124 base
    # frozen-aux object, every byte re-read.
    req(aux is not None and len(aux) == 2, "aux-manifest-required")
    if aux and len(aux) == 2:
        auxnames = sorted(n for n in os.listdir(base_dir / "frozen-aux") if n.endswith(".o"))
        for ai, ent in enumerate(aux):
            aname = Path(ent["frozen"]).name
            req(aname == auxnames[ai], "aux-order-%d" % ai)
            asrc = Path(ent["source"])
            if not asrc.is_absolute():
                asrc = ROOT / asrc
            want_asrc = (base_dir / "frozen-aux" / aname).resolve()
            req(asrc.resolve() == want_asrc, "aux-source-canonical-%d" % ai)
            req(want_asrc.is_file() and sha(want_asrc) == ent["sha256"]
                and want_asrc.stat().st_size == ent["bytes"], "aux-source-bytes-%d" % ai)
            afz = Path(ent["frozen"])
            if not afz.is_absolute():
                afz = ROOT / afz
            req(afz.is_file() and sha(afz) == ent["sha256"]
                and afz.stat().st_size == ent["bytes"], "aux-frozen-bytes-%d" % ai)
    changed = []
    for i in range(884):
        fi, ri = fin[i], ref[i]
        fname = Path(fi["frozen"]).name
        rname = Path(ri["frozen"]).name
        req(fname == rname == ordered[i], "frozen-order-%d" % i)
        req(fname.startswith("%04d-" % i), "frozen-index-%d" % i)
        fobj = Path(fi["frozen"])
        if not fobj.is_absolute():
            fobj = ROOT / fobj
        req(fobj.is_file() and sha(fobj) == fi["sha256"]
            and fobj.stat().st_size == fi["bytes"], "frozen-bytes-%d" % i)
        fsrc = Path(fi["source"])
        if not fsrc.is_absolute():
            fsrc = ROOT / fsrc
        req(fsrc.is_file() and sha(fsrc) == fi["sha256"], "frozen-src-%d" % i)
        robj = Path(ri["frozen"])
        if not robj.is_absolute():
            robj = ROOT / robj
        req(robj.is_file() and sha(robj) == ri["sha256"], "ref-bytes-%d" % i)
        bf = base_dir / "frozen-final" / ordered[i]
        req(bf.is_file() and sha(bf) == ri["sha256"], "base-snapshot-%d" % i)
        # every reference source must be the full canonical base
        # frozen-final object at this exact position - never a fabricated
        # or merely-suffix-matching path.
        rsrc = Path(ri["source"])
        if not rsrc.is_absolute():
            rsrc = ROOT / rsrc
        req(rsrc.resolve() == bf.resolve(), "ref-source-canonical-%d" % i)
        req(rsrc.is_file() and sha(rsrc) == ri["sha256"]
            and rsrc.stat().st_size == ri["bytes"], "ref-source-bytes-%d" % i)
        if i == BOOT_SLOT:
            req(fi["sha256"] != ri["sha256"], "boot-slot-differs")
            changed.append(i)
        else:
            req(fi["sha256"] == ri["sha256"], "slot-retained-%d" % i)
    req(changed == [BOOT_SLOT], "one-slot-changed")
    req(fin[BOOT_SLOT]["sha256"] == u["frozen_final_sha256"] == u["object_sha256"],
        "boot-slot-final")
    for idx, needle in RETAINED_SLOTS.items():
        req(needle in ordered[idx] and fin[idx]["sha256"] == ref[idx]["sha256"],
            "retained-%d" % idx)
    req(not a["violations"], "no-violations")
    req(a["frozen_object_binding"].get(BOOT) is True, "frozen-bind")
    out.mkdir(parents=True, exist_ok=True)
    (out / "delivery-receipt.json").write_text(json.dumps(
        {"receipt": "i9100-emmc-parent-delivery/5", "result": "PASS",
         "round": "R129", "closure_round": "R125", "model_round": model_round, "checks": sorted(result),
         "model_evidence": str(e), "closure_json": str(closure_json),
         "kernel_sha256": a["linked_kernel_sha256"]}, indent=2) + "\n")
    print("DELIVERY-PASS", len(result), "checks bound")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--round", default="R129")
    ap.add_argument("--model-round", default="R128")
    ap.add_argument("--closure-round", default="R125")
    ap.add_argument("--model-dir", required=True)
    ap.add_argument("--closure-json", required=True)
    ap.add_argument("--base", default=str(ROOT / "xnu-S2I9100/out/audio-client-link-20261125-174430-842384"))
    ap.add_argument("--patch-sha256", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--self-test", action="store_true")
    a = ap.parse_args()
    out = Path(a.out)
    if not a.self_test:
        # never overwrite a previous run: every real-chain verification
        # writes into a fresh unique child of --out.
        import time
        fresh = out / ("delivery-" + time.strftime("%Y%m%d-%H%M%S") + "-" + str(os.getpid()))
        if fresh.exists():
            fail("delivery-fresh")
        check(a.model_dir, a.closure_json, a.base, a.patch_sha256, fresh,
              round_=a.round, closure_round=a.closure_round, model_round=a.model_round)
        print("delivery-out-child", fresh)
        return
    fixture(a, out)


def fixture(a, out):
    # F19: the exact same input/output role preflight as check() runs
    # BEFORE any fixture mkdir/copy/write. Nothing outside this round's
    # relay is ever written; inputs stay read-only.
    out = Path(out).resolve()
    r129f = (ROOT / "_relay/rounds/R129").resolve()
    if out != r129f and not str(out).startswith(str(r129f) + os.sep):
        fail("out-escape")
    msrc = Path(a.model_dir).resolve()
    rout = (REPO / "out").resolve()
    if not (str(msrc).startswith(str(rout) + os.sep) or
            str(msrc).startswith(str(r129f) + os.sep)):
        fail("model-dir-root")
    cj = Path(a.closure_json).resolve()
    r125r = str((ROOT / "_relay/rounds/R125").resolve()) + os.sep
    if not (str(cj).startswith(r125r) or str(cj).startswith(str(r129f) + os.sep)):
        fail("closure-json-root")
    import time
    base = out / ("fixture-" + time.strftime("%Y%m%d-%H%M%S"))
    if base.exists():
        fail("fixture-fresh")
    base.mkdir(parents=True)
    audit = json.loads(Path(a.closure_json).read_text())
    cases = []

    def copy_model(dest):
        d = base / dest
        d.mkdir(parents=True, exist_ok=True)
        for f in msrc.iterdir():
            if f.is_file():
                shutil.copy2(f, d / f.name)
        return d

    def run_expect(name, fn, want):
        try:
            fn()
        except RuntimeError as ex:
            if "delivery-binding:" in str(ex) and want in str(ex):
                cases.append(name)
                return
            raise RuntimeError("case %s failed for wrong reason: %s" % (name, ex))
        raise RuntimeError("case %s was accepted" % name)

    def with_audit(mut, tag):
        a2 = json.loads(json.dumps(audit))
        mut(a2)
        p = base / ("audit-" + tag + ".json")
        p.write_text(json.dumps(a2))
        return p

    def runcase(tag, mut, want, **kw):
        p = with_audit(mut, tag)
        run_expect(tag, lambda: check(str(kw.get("model", d0)), str(p),
                                      kw.get("base", a.base), a.patch_sha256,
                                      base / ("o-" + tag)), want)

    # honest copy must be accepted first
    d0 = copy_model("honest-model")
    check(str(d0), a.closure_json, a.base, a.patch_sha256, base / "honest-out",
          round_="R129", closure_round="R125")
    cases.append("honest-accept")
    # every accepted probe from R125/R126, each for its specific reason
    runcase("kernel-sha-forged", lambda x: x.update(linked_kernel_sha256="0" * 64),
            "kernel-bytes")
    runcase("object-sha-forged",
            lambda x: x["units"][BOOT].update(object_sha256="0" * 64), "unit-object")

    def mut_shrunk(x):
        after = x["units"][BOOT]["after"]
        for k in list(after.keys())[2:]:
            del after[k]
    runcase("dependency-maps-shrunk", mut_shrunk, "dep-after-set")

    def mut_flags(x):
        c = x["units"][BOOT]["command"]
        x["units"][BOOT]["command"] = [c[0], c[-1]]
    runcase("arm-argv-missing-all-build-flags", mut_flags, "argv-template")

    def mut_rev(x):
        tgt = None
        for m in x["frozen_input_manifests"]:
            cand = Path(m) if Path(m).is_absolute() else ROOT / m
            mf = json.loads(cand.read_text())
            if "frozen-final" in mf["inputs"][0]["frozen"]:
                tgt = (m, mf)
        mf = tgt[1]
        mf["inputs"] = list(reversed(mf["inputs"]))
        fp = base / "manifest-reversed.json"
        fp.write_text(json.dumps(mf))
        x["frozen_input_manifests"] = [str(fp) if m == tgt[0] else m
                                       for m in x["frozen_input_manifests"]]
    runcase("frozen-final-order-reversed", mut_rev, "frozen-order")
    runcase("base-argument-wrong-root", lambda x: None, "base-exact-root",
            base=str(ROOT / "_relay/rounds/R125/staged"))
    # synthetic pass log with honestly recomputed sha but extra content
    d_log = copy_model("model-logtamper")
    lp = d_log / "scenario-gate-off.log"
    lp.write_text("noise line\nPASS emmc-parent gate-off\n")
    rec = json.loads((d_log / "receipt.json").read_text())
    for r in rec["scenario_runs"]:
        if r["scenario"] == "gate-off":
            r["log_sha256"] = sha(lp)
    (d_log / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("synthetic-pass-line-rehashed",
               lambda: check(str(d_log), a.closure_json, a.base, a.patch_sha256,
                             base / "o-log"), "log-exact-gate-off")
    # scenario argv pointing at a nonexistent binary
    d_bin = copy_model("model-binpath")
    rec = json.loads((d_bin / "receipt.json").read_text())
    for r in rec["scenario_runs"]:
        r["argv"][0] = str(d_bin / "nonexistent-binary")
    (d_bin / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("scenario-nonexistent-binary-path",
               lambda: check(str(d_bin), a.closure_json, a.base, a.patch_sha256,
                             base / "o-bin"), "scenario-binary")
    # host link record stripped to a non-link command
    d_link = copy_model("model-badlink")
    rec = json.loads((d_link / "receipt.json").read_text())
    for c in rec["compiles"]:
        if c["label"] == "compile-models":
            c["argv"] = ["echo", "not-a-link"]
    (d_link / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("host-link-not-a-link-command",
               lambda: check(str(d_link), a.closure_json, a.base, a.patch_sha256,
                             base / "o-link"), "link-argv-shape")
    # R128 six: host compile argv stripped of std/flags/includes/-c/-o
    d_flags = copy_model("model-flagsstripped")
    rec = json.loads((d_flags / "receipt.json").read_text())
    for c in rec["compiles"]:
        if c.get("actual") and c["label"] != "compile-models":
            c["argv"] = [c["argv"][0], "-MMD", "-MF", c["depfile"], c["actual"]]
    (d_flags / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("host-flags-and-output-stripped",
               lambda: check(str(d_flags), a.closure_json, a.base, a.patch_sha256,
                             base / "o-flags"), "compile-argv-shape-")
    # R128 six: link test source swapped to the storage test
    d_swap = copy_model("model-testswap")
    rec = json.loads((d_swap / "receipt.json").read_text())
    for c in rec["compiles"]:
        if c["label"] == "host-test-compile":
            c["actual"] = str(PT / "i9100_emmc_storage_test.cpp")
    (d_swap / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("link-tests-source-swapped",
               lambda: check(str(d_swap), a.closure_json, a.base, a.patch_sha256,
                             base / "o-swap"), "test-src-canonical")
    # R128 six: scenario cwd does not exist
    d_cwd = copy_model("model-scenariocwd")
    rec = json.loads((d_cwd / "receipt.json").read_text())
    rec["scenario_runs"][0]["cwd"] = str(base / "not-existing-cwd")
    (d_cwd / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("scenario-nonexistent-cwd",
               lambda: check(str(d_cwd), a.closure_json, a.base, a.patch_sha256,
                             base / "o-cwd"), "scenario-cwd-")
    # R128 six: arm stage substitution with a nonexistent prefix path
    def mut_stageprefix(x):
        u = x["units"][BOOT]
        u["command"] = [str(base / "nonexistent-prefix/R125/staged" / BOOT)
                        if v.endswith("R125/staged/" + BOOT) else v
                        for v in u["command"]]
        import hashlib as hl
        u["command_sha256"] = hl.sha256(json.dumps(u["command"]).encode()).hexdigest()
    runcase("arm-stage-suffix-with-nonexistent-prefix", mut_stageprefix,
            "argv-template-exact-order")
    # R128 six: reference source path does not exist
    def mut_refsrc(x):
        tgt = None
        for m in x["frozen_input_manifests"]:
            cand = Path(m) if Path(m).is_absolute() else ROOT / m
            mf = json.loads(cand.read_text())
            if "frozen-reference" in mf["inputs"][0]["frozen"]:
                tgt = (m, mf)
        mf = tgt[1]
        mf["inputs"][0]["source"] = str(base / "not-existing-reference.o")
        fp = base / "manifest-badrefsrc.json"
        fp.write_text(json.dumps(mf))
        x["frozen_input_manifests"] = [str(fp) if m == tgt[0] else m
                                       for m in x["frozen_input_manifests"]]
    runcase("reference-source-nonexistent", mut_refsrc, "ref-source-canonical-0")
    # R128 six: aux manifest dropped entirely
    def mut_dropaux(x):
        x["frozen_input_manifests"] = [m for m in x["frozen_input_manifests"]
                                       if "frozen-aux" not in m]
    runcase("auxiliary-input-manifest-removed", mut_dropaux, "aux-manifest-required")
    # aux bad source bytes/path
    def mut_auxsrc(x):
        tgt = None
        for m in x["frozen_input_manifests"]:
            cand = Path(m) if Path(m).is_absolute() else ROOT / m
            mf = json.loads(cand.read_text())
            if "frozen-aux" in mf["inputs"][0]["frozen"]:
                tgt = (m, mf)
        mf = tgt[1]
        mf["inputs"][0]["source"] = str(base / "bad-aux-source.o")
        fp = base / "manifest-badauxsrc.json"
        fp.write_text(json.dumps(mf))
        x["frozen_input_manifests"] = [str(fp) if m == tgt[0] else m
                                       for m in x["frozen_input_manifests"]]
    runcase("aux-bad-source", mut_auxsrc, "aux-source-canonical-0")
    # aux reversed order
    def mut_auxrev(x):
        tgt = None
        for m in x["frozen_input_manifests"]:
            cand = Path(m) if Path(m).is_absolute() else ROOT / m
            mf = json.loads(cand.read_text())
            if "frozen-aux" in mf["inputs"][0]["frozen"]:
                tgt = (m, mf)
        mf = tgt[1]
        mf["inputs"] = list(reversed(mf["inputs"]))
        fp = base / "manifest-auxrev.json"
        fp.write_text(json.dumps(mf))
        x["frozen_input_manifests"] = [str(fp) if m == tgt[0] else m
                                       for m in x["frozen_input_manifests"]]
    runcase("aux-order-reversed", mut_auxrev, "aux-order-0")
    # R129 three: delete one host compile record and its link inputs
    d_shrunk = copy_model("model-sourceshrunk")
    rec = json.loads((d_shrunk / "receipt.json").read_text())
    rec["compiles"] = [c for c in rec["compiles"] if c["label"] != "host-i9100_emmc.c"]
    for c in rec["compiles"]:
        if c["label"] == "compile-models":
            c["link_inputs_in_order"] = [i for i in c["link_inputs_in_order"]
                                         if "host-model-i9100_emmc.c.o" not in i["path"]]
            c["argv"] = [x for x in c["argv"] if "host-model-i9100_emmc.c.o" not in x]
    (d_shrunk / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("host-source-list-shrunk",
               lambda: check(str(d_shrunk), a.closure_json, a.base, a.patch_sha256,
                             base / "o-shrunk"), "compile-label-sequence")
    # R129 three: compile cwd changed to another existing directory
    d_cwd2 = copy_model("model-compilecwd")
    rec = json.loads((d_cwd2 / "receipt.json").read_text())
    for c in rec["compiles"]:
        if c.get("actual"):
            c["cwd"] = str(d_cwd2)
    (d_cwd2 / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("host-cwd-wrong-but-exists",
               lambda: check(str(d_cwd2), a.closure_json, a.base, a.patch_sha256,
                             base / "o-cwd2"), "compile-cwd-")
    # R129 three: test exit 17 / link exit 23
    d_exit = copy_model("model-exitcodes")
    rec = json.loads((d_exit / "receipt.json").read_text())
    for c in rec["compiles"]:
        if c["label"] == "host-test-compile":
            c["exit_code"] = 17
        if c["label"] == "compile-models":
            c["exit_code"] = 23
    (d_exit / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("test-link-nonzero-exit",
               lambda: check(str(d_exit), a.closure_json, a.base, a.patch_sha256,
                             base / "o-exit"), "test-exit-zero")
    # duplicate compile record
    d_dup = copy_model("model-duprecord")
    rec = json.loads((d_dup / "receipt.json").read_text())
    rec["compiles"].insert(2, dict(rec["compiles"][1]))
    (d_dup / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("host-duplicate-record",
               lambda: check(str(d_dup), a.closure_json, a.base, a.patch_sha256,
                             base / "o-dup"), "compile-label-sequence")
    # reordered compile records
    d_order = copy_model("model-reordered")
    rec = json.loads((d_order / "receipt.json").read_text())
    hosts = [c for c in rec["compiles"] if c["label"].startswith("host-i9100_emmc")]
    if len(hosts) >= 3:
        rec["compiles"][1], rec["compiles"][2] = rec["compiles"][2], rec["compiles"][1]
    (d_order / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("host-order-changed",
               lambda: check(str(d_order), a.closure_json, a.base, a.patch_sha256,
                             base / "o-order"), "compile-label-sequence")
    # link input object path replaced by a non-object existing path
    d_badobj = copy_model("model-badobject")
    rec = json.loads((d_badobj / "receipt.json").read_text())
    for c in rec["compiles"]:
        if c["label"] == "compile-models":
            tgt = Path(c["link_inputs_in_order"][3]["path"])
            wrongdir = d_badobj / "objcopy"
            wrongdir.mkdir(exist_ok=True)
            shutil.copy2(tgt, wrongdir / tgt.name)
            c["link_inputs_in_order"][3]["path"] = str(wrongdir / tgt.name)
            c["argv"] = [str(wrongdir / tgt.name) if x == str(tgt) else x for x in c["argv"]]
    (d_badobj / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("link-bad-object-path",
               lambda: check(str(d_badobj), a.closure_json, a.base, a.patch_sha256,
                             base / "o-badobj"), "link-input-canonical")
    # test compile log sha corrupted / link log sha corrupted
    d_tlog = copy_model("model-testlog")
    rec = json.loads((d_tlog / "receipt.json").read_text())
    for c in rec["compiles"]:
        if c["label"] == "host-test-compile":
            c["log_sha256"] = "00" + c["log_sha256"][2:]
    (d_tlog / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("test-log-sha-corrupt",
               lambda: check(str(d_tlog), a.closure_json, a.base, a.patch_sha256,
                             base / "o-tlog"), "test-log-sha")
    d_llog = copy_model("model-linklog")
    rec = json.loads((d_llog / "receipt.json").read_text())
    for c in rec["compiles"]:
        if c["label"] == "compile-models":
            c["log_sha256"] = "00" + c["log_sha256"][2:]
    (d_llog / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("link-log-sha-corrupt",
               lambda: check(str(d_llog), a.closure_json, a.base, a.patch_sha256,
                             base / "o-llog"), "link-log-sha")
    # host dep list shrunk on one compile
    d_dep = copy_model("model-depshrunk")
    rec = json.loads((d_dep / "receipt.json").read_text())
    for c in rec["compiles"]:
        if c.get("dependencies"):
            c["dependencies"] = c["dependencies"][:1]
            break
    (d_dep / "receipt.json").write_text(json.dumps(rec, indent=2))
    run_expect("host-deps-shrunk",
               lambda: check(str(d_dep), a.closure_json, a.base, a.patch_sha256,
                             base / "o-dep"), "dep-set-")
    run_expect("wrong-round",
               lambda: check(str(d0), a.closure_json, a.base, a.patch_sha256,
                             base / "o-wr", round_="R999"), "round-self")
    # out escape must fail before any write happens
    try:
        check(str(d0), a.closure_json, a.base, a.patch_sha256,
              str(REPO / "out" / "escape-out"))
    except RuntimeError as ex:
        if "out-escape" not in str(ex):
            raise RuntimeError("escape case wrong reason: %s" % ex)
    else:
        raise RuntimeError("escape case accepted")
    if (REPO / "out" / "escape-out").exists():
        raise RuntimeError("escape case wrote outside the round relay")
    cases.append("out-escape-blocked")
    # mock write-guard: prove the escape rejection happens before ANY write
    # request - mkdir/write_bytes/write_text/copy2 are all recorded, none
    # may fire for an out-of-round target.
    from unittest.mock import patch
    writes = []
    orig_mkdir = Path.mkdir
    orig_wb = Path.write_bytes
    orig_wt = Path.write_text
    orig_cp = shutil.copy2

    def rec_mkdir(self, *args, **kw):
        writes.append(("mkdir", str(self)))
        return orig_mkdir(self, *args, **kw)

    def rec_wb(self, data, *args, **kw):
        writes.append(("write_bytes", str(self)))
        return orig_wb(self, data, *args, **kw)

    def rec_wt(self, data, *args, **kw):
        writes.append(("write_text", str(self)))
        return orig_wt(self, data, *args, **kw)

    def rec_cp(src, dst, *args, **kw):
        writes.append(("copy2", str(dst)))
        return orig_cp(src, dst, *args, **kw)

    writes.clear()
    with patch.object(Path, "mkdir", rec_mkdir), \
            patch.object(Path, "write_bytes", rec_wb), \
            patch.object(Path, "write_text", rec_wt), \
            patch.object(shutil, "copy2", rec_cp):
        try:
            check(str(d0), a.closure_json, a.base, a.patch_sha256,
                  str(REPO / "out" / "escape-out-mock"))
        except RuntimeError as ex:
            if "out-escape" not in str(ex):
                raise RuntimeError("mock escape wrong reason: %s" % ex)
        else:
            raise RuntimeError("mock escape case accepted")
    outside = [w for w in writes
               if not w[1].startswith(str((ROOT / "_relay/rounds/R129").resolve()))]
    if outside or not writes:
        # zero writes at all is the correct outcome for a preflight rejection;
        # any out-of-round write request is a hard failure.
        if outside:
            raise RuntimeError("out-of-round write requests: %s" % outside)
    if (REPO / "out" / "escape-out-mock").exists():
        raise RuntimeError("mock escape wrote outside the round relay")
    cases.append("cli-selftest-out-escape-mock")
    print("FIXTURE-PASS", len(cases), "cases:", " ".join(sorted(cases)))


if __name__ == "__main__":
    main()
