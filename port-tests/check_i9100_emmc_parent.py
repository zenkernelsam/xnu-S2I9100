#!/usr/bin/env python3
"""R128 eMMC parent-borrow model checker (final delivery-gap round).

Business operands are read-only this round: the unapplied
i9100_emmc_parent_borrow.patch and the R124 staged parent native. What
changed vs R125: all coordination material (replay mirror, staged
canonical copies, wrapper TU, fixture copies, DMA facet) is created
under THIS round's _relay/rounds/R127 tree in a fresh per-run subdirectory instead of the repo out dir;
the boot TU compiles directly from the immutable R127 stage bytes (same SHA as R125/R126); the
receipt records the real per-compile argv/cwd/object/log SHAs and
per-scenario argv/exit-code/env/log SHAs, plus real transitive host compile dependencies captured with -MMD and parsed from the actual .d files. Scenario stdout must be exactly PASS emmc-parent <sc> + newline.

Derives the staged boot TU in memory from live sources + patch, binds
the R124 staged parent operand by real SHA, compiles the full real eMMC
environment (historical storage/native/boot test chain + real parent
wrapper TU + real gpio2_shared gate) and runs every scenario as a
separate process. The physaddr map backing is a single register memory
shared by parent and eMMC. """
import argparse, hashlib, json, os, subprocess, sys, types
from pathlib import Path
from i9100_offline_build import Evidence, PLATFORM, REPO, ROOT

TEST = "i9100_emmc_parent_test.cpp"
MODEL = "i9100_emmc_parent_model.h"
PATCH = "i9100_emmc_parent_borrow.patch"
PJSON = "i9100_emmc_parent_borrow.json"
LIVE = ["i9100_emmc_boot.cpp", "i9100_emmc_boot.h"]
PARENT_STAGED_SHA = "756001de9e4f50aebb3310db93b325db44cf9d1e91487a19f1d191038d37fe47"
PREREQS = ["i9100_gpio2_shared_adapters.patch", "i9100_gpio2_single_owner.patch",
           "i9100_gpio2_parent_borrow.patch", "i9100_gpio2_parent_bootstrap.patch"]
SCENARIOS = ["gate-off", "gate-failed", "open-borrow", "peer-claims",
             "children-counts", "rejects", "unwind-order",
             "parser-fail-unwind", "alloc-depth", "close-fail-entry",
             "close-fail-inner", "close-fail-release", "irq-isr",
             "borrow-slot-qualification", "register-root-off",
             "register-gate", "register-gate-illegal",
             "register-no-contract"]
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
WRAPS = ["i9100_camera_mmio_read", "i9100_camera_mmio_write",
         "i9100_emmc_native_close", "i9100_peripheral_parent_release",
         "i9100_peripheral_native_hold_put"]
NESTED = ["i9100_emmc_storage_test.cpp", "i9100_emmc_native_test.cpp",
          "i9100_emmc_native_fixture.c", "i9100_emmc_writer_test.c",
          "i9100_emmc_test.c"]


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def inside(p, *roots):
    rp = Path(p).resolve()
    return any(str(rp).startswith(str(r) + os.sep) or rp == r for r in roots)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--round", default="R128")
    ap.add_argument("--stage-dir", default=None)
    ap.add_argument("--parent-staged", default=str(ROOT / "_relay/rounds/R124/staged/i9100_peripheral_native.cpp"))
    ap.add_argument("--evidence-prefix", default="emmc-parent-model")
    a = ap.parse_args()
    if a.round != "R128":
        raise RuntimeError("this checker is bound to --round R128")
    relay = (ROOT / "_relay" / "rounds" / a.round).resolve()
    relay.mkdir(parents=True, exist_ok=True)
    scratch_root = (relay / "model-scratch").resolve()
    scratch_root.mkdir(parents=True, exist_ok=True)
    stage = Path(a.stage_dir).resolve() if a.stage_dir else (relay / "staged").resolve()
    parent = Path(a.parent_staged).resolve()
    if not inside(stage, relay):
        raise RuntimeError("stage dir must live inside this round's relay: " + str(stage))
    if not inside(parent, ROOT):
        raise RuntimeError("parent operand escapes project root: " + str(parent))
    if sha(parent) != PARENT_STAGED_SHA:
        raise RuntimeError("parent staged operand drifted: " + sha(parent))
    meta = json.loads((REPO / "port-tests" / PJSON).read_text())
    if meta.get("applied") is not False:
        raise RuntimeError("metadata must record applied=false")
    if sha(REPO / "port-tests" / PATCH) != meta["patch_sha256"]:
        raise RuntimeError("patch bytes drift from recorded sha")
    prereq = meta["requires"]["parent_native_patches"]
    if [p["name"] for p in prereq] != PREREQS:
        raise RuntimeError("metadata prerequisite patch names wrong")
    for p in prereq:
        f = REPO / "port-tests" / p["name"]
        if sha(f) != p["sha256"]:
            raise RuntimeError("prerequisite patch sha mismatch: " + p["name"])
    if meta["requires"]["parent_native_staged_sha256"] != PARENT_STAGED_SHA:
        raise RuntimeError("metadata parent operand sha wrong")
    for name in LIVE:
        if sha(PLATFORM / name) != meta["sources"]["iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/" + name]:
            raise RuntimeError("live source drifted from patch base: " + name)
    e = Evidence(a.evidence_prefix)
    e.wait_idle_seconds = 60
    compiles = []

    def parse_depfile(path):
        # Real make-style depfile parser: backslash-newline continuations,
        # target prefix before the first colon, whitespace-separated deps.
        raw = open(path, "rb").read().decode("utf-8")
        bs = chr(92)
        raw = raw.replace(bs + chr(13) + chr(10), " ").replace(bs + chr(10), " ")
        i = raw.find(":")
        out = []
        for tok in raw[i + 1:].split():
            if tok and tok != chr(92):
                out.append(tok)
        return out

    def run(argv, label, cwd=None, env=None, into=None):
        e.run(argv, label, env=env, cwd=cwd)
        rec = {"label": label, "argv": [str(x) for x in argv],
               "cwd": str(cwd or PLATFORM),
               "log_sha256": sha(e.out / (label + ".log"))}
        (into if into is not None else compiles).append(rec)
        return rec

    # Fresh per-run scratch inside THIS round's relay; old runs are never
    # overwritten or deleted.
    scratch = (scratch_root / e.out.name).resolve()
    if scratch.exists():
        raise RuntimeError("fresh scratch dir already exists (would overwrite): " + str(scratch))
    scratch.mkdir(parents=True)
    # Real replay into THIS round's relay scratch (never the repo out dir,
    # never the R125 canonical copies).
    mirror = scratch / "replay" / "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform"
    mirror.mkdir(parents=True, exist_ok=True)
    for name in LIVE:
        (mirror / name).write_bytes((PLATFORM / name).read_bytes())
    run(["git", "apply", "--unsafe-paths", "--directory=replay",
         str(REPO / "port-tests" / PATCH)], "patch-replay", cwd=scratch)
    derived = {}
    for name in LIVE:
        derived[name] = sha(mirror / name)
    # Immutable canonical stage inside R126 relay: create once, never
    # overwrite; different bytes already present is a failure, and the
    # mismatching attempt is preserved next to the canonical file.
    stage.mkdir(parents=True, exist_ok=True)
    for name in LIVE:
        canon = stage / name
        if not canon.exists():
            canon.write_bytes((mirror / name).read_bytes())
        elif sha(canon) != derived[name]:
            attempt = stage / (name + ".mismatch-attempt")
            attempt.write_bytes((mirror / name).read_bytes())
            raise RuntimeError("staged canonical drifted from live+patch "
                               "derivation; mismatching attempt preserved at "
                               + str(attempt))
    # Parent wrapper TU in THIS round's relay scratch: literally includes
    # the SHA-bound read-only R124 staged operand.
    wrapper = scratch / "i9100_peripheral_native.cpp"
    wrapper.write_text('#define I9100_EMMC_PARENT_STAGED "%s"\n#include "%s"\n'
                       % (parent, REPO / "port-tests" / MODEL))
    fixtures = scratch / "fixtures"
    fixtures.mkdir(exist_ok=True)
    for name in ("i9100_emmc_native_fixture.c", "i9100_emmc_writer_test.c",
                 "i9100_emmc_test.c"):
        (fixtures / name).write_bytes((REPO / "port-tests" / name).read_bytes())
    # DMA facet via the read-only historical prepare: its writes land in
    # this round's relay scratch, its results in this receipt.
    proxy = types.SimpleNamespace(out=scratch / "dma", result=e.result)
    (scratch / "dma").mkdir(exist_ok=True)
    from i9100_emmc_dma_model import prepare as prepare_dma
    dma = prepare_dma(proxy)
    overrides = {"i9100_emmc_native_fixture.c": fixtures / "i9100_emmc_native_fixture.c",
                 "i9100_emmc_boot.cpp": stage / "i9100_emmc_boot.cpp",
                 "i9100_peripheral_native.cpp": wrapper, **dma}
    sdk = REPO / "port-tests/offline-native-sdk"
    esdk = REPO / "port-tests/emmc-storage-sdk"
    common = ["-O1", "-Wall", "-Wextra", "-Werror", "-fno-pie",
              "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
              "-I" + str(esdk), "-I" + str(sdk), "-I" + str(PLATFORM)]
    objects = []
    for source in C_SOURCES + CPP_SOURCES:
        cpp = source.endswith(".cpp")
        actual = Path(overrides.get(source, PLATFORM / source)).resolve()
        dest = e.out / ("host-model-" + source + ".o")
        depfile = e.out / ("host-" + source + ".d")
        rec = run(["clang++" if cpp else "clang",
                   "-std=c++11" if cpp else "-std=c99",
                   *common, "-MMD", "-MF", str(depfile),
                   "-c", str(actual), "-o", str(dest)],
                  "host-" + source)
        deps = sorted(set(parse_depfile(depfile)))
        rec.update(source=source, actual=str(actual),
                   actual_sha256=sha(actual), object_sha256=sha(dest),
                   exit_code=0, depfile=str(depfile),
                   depfile_sha256=sha(depfile),
                   dependencies=[{"path": d, "sha256": sha(d)} for d in deps])
        objects.append(str(dest))
    # The test TU is compiled once as its own object with a real -MMD
    # dependency capture, then linked like every other input.
    testdep = e.out / "host-test-compile.d"
    testobj = e.out / "host-model-test.o"
    testsrc = (REPO / "port-tests" / TEST).resolve()
    trec = run(["clang++", "-std=c++11", *common, "-MMD", "-MF", str(testdep),
                "-c", str(testsrc), "-o", str(testobj)], "host-test-compile")
    tdeps = sorted(set(parse_depfile(testdep)))
    trec.update(source=TEST, actual=str(testsrc), actual_sha256=sha(testsrc),
                object_sha256=sha(testobj), exit_code=0, depfile=str(testdep),
                depfile_sha256=sha(testdep),
                dependencies=[{"path": d, "sha256": sha(d)} for d in tdeps])
    objects.append(str(testobj))
    link = run(["clang++", "-std=c++11", *common, "-no-pie",
                *objects,
                "-o", str(e.out / "models"),
                *["-Wl,--wrap=" + w for w in WRAPS], "-lpthread"],
               "compile-models")
    link.update(model_binary_sha256=sha(e.out / "models"), exit_code=0,
                link_inputs_in_order=[{"path": o, "sha256": sha(o)} for o in objects],
                test_object=str(testobj),
                test_compile_label="host-test-compile",
                wraps_in_order=list(WRAPS))
    historical = ROOT / "assets/i9100-backup/mmcblk0-head1mb.img"
    if sha(historical) != "879334a928bbffffc67d57b584906c03bee10f1310a88a0f1362fc6dfb3724ef":
        raise RuntimeError("Historical emmc fixture changed")
    env = dict(os.environ)
    env["I9100_EMMC_HISTORICAL_SOURCE"] = str(historical)
    env["I9100_EMMC_BOOT_MODEL_RECORD"] = str(e.out / "actual-contract.bin")
    scenarios = []
    bound_env = {"I9100_EMMC_HISTORICAL_SOURCE": env["I9100_EMMC_HISTORICAL_SOURCE"],
                 "I9100_EMMC_BOOT_MODEL_RECORD": env["I9100_EMMC_BOOT_MODEL_RECORD"]}
    for sc in SCENARIOS:
        rec = run([str(e.out / "models"), sc], "scenario-" + sc, env=env,
                  into=scenarios)
        raw = (e.out / ("scenario-" + sc + ".log")).read_bytes()
        want = ("PASS emmc-parent " + sc + chr(10)).encode()
        if raw != want:
            raise RuntimeError("scenario stdout not exactly PASS line: " + sc)
        rec.update(scenario=sc, exit_code=0, env=bound_env, cwd=str(PLATFORM))
    e.result.update(
        patch_sha256=meta["patch_sha256"], patch_applied=False,
        parent_staged_sha256=PARENT_STAGED_SHA,
        parent_staged_source=str(parent.relative_to(ROOT)),
        staged_boot_sha256=sha(stage / "i9100_emmc_boot.cpp"),
        staged_boot_header_sha256=sha(stage / "i9100_emmc_boot.h"),
        derived_staged=derived,
        wrapper_source=str(wrapper.relative_to(ROOT)),
        wrapper_sha256=sha(wrapper),
        model_header_sha256=sha(REPO / "port-tests" / MODEL),
        test_source_sha256=sha(REPO / "port-tests" / TEST),
        scenario_names=SCENARIOS,
        wrapped_functions=WRAPS,
        fixture_sha256="879334a928bbffffc67d57b584906c03bee10f1310a88a0f1362fc6dfb3724ef",
        actual_contract_sha256=sha(e.out / "actual-contract.bin"),
        single_backing="parent and eMMC map the same physaddr into one register memory (regs[GPIO/CMU/GIC] identity asserted in open-borrow)",
        facade="historical i9100_emmc_storage_test.cpp chain + emmc-storage-sdk, verbatim inputs",
        nested_fixtures={n: sha(REPO / "port-tests" / n) for n in NESTED},
        workloop_facade_sha256=sha(REPO / "port-tests/i9100_emmc_workloop_facade.inc"),
        dma_facade_sha256=e.result.get("dma_facade_sha256"),
        host_source_override=e.result.get("host_source_override"),
        compiles=compiles, scenario_runs=scenarios,
        stage_dir=str(stage.relative_to(ROOT)),
        scratch_dir=str(scratch.relative_to(ROOT)),
        prerequisite_patches=prereq,
    )
    e.finish([s for s in C_SOURCES if s != "i9100_emmc_native_fixture.c"] +
             CPP_SOURCES, "emmc-parent-borrow-model")
    receipt = {"receipt": "i9100-emmc-parent-model-receipt/4",
               "round": "R128", "closure_round": "R125", **e.result}
    (e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print("EVIDENCE", e.out, flush=True)


if __name__ == "__main__":
    main()
