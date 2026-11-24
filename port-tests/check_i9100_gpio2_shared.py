#!/usr/bin/env python3
"""Offline GPIO2 shared common-lock gate model: the real production
i9100_gpio2_shared.cpp TU over a host facade whose phase CAS and IOLock
try/unlock are real __sync atomics with thread_local IRQ/ISR/thread
injection. The gate is a boot-once decision, so every scenario is its
own real process invocation - a fresh NEW control word each run.

Records a real execution receipt next to the manifest: every subprocess
spawned while the model is built/run is captured with its argv and real
exit code, then receipt.json binds the produced binary, every emitted
scenario log, the compiled sources/headers and the model test source by
SHA. The delivery checker recomputes those hashes - a drifted binary or
a log that no longer matches is rejected.
"""
import argparse, hashlib, json
from datetime import datetime, timezone
from pathlib import Path
import i9100_offline_build as ob
from i9100_offline_build import Evidence, PLATFORM, REPO


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--cross-compile", action="store_true")
a = p.parse_args()
cpp_sources = ["i9100_gpio2_shared.cpp"]
SCENARIOS = ["arg", "dirty-new", "dirty-legacy", "legacy-off",
             "legacy-first-enter", "on-prepare", "alloc-fail",
             "preparing-busy", "ticket-gates", "forge-owner",
             "overlap-owner", "reentry-trylock", "unlock-reentry",
             "irq-isr", "contend", "lost-update", "common-window",
             "prepare-race", "void-unlock-compat"]
e = Evidence("gpio2-shared-offline")

runs = []
orig_sub = ob.subprocess.run


def captured(command, *args, **kwargs):
    proc = orig_sub(command, *args, **kwargs)
    runs.append({"command": [str(c) for c in command],
                 "exit_code": proc.returncode})
    return proc


ob.subprocess.run = captured
try:
    e.model_cpp("i9100_gpio2_shared_test.cpp", [], cpp_sources,
                libraries=["pthread"])
    for name in SCENARIOS:
        e.run([str(e.out / "models"), name], "scenario-" + name + "-tests")
finally:
    ob.subprocess.run = orig_sub

if a.cross_compile:
    e.cross_compile(cpp_sources)
e.finish(cpp_sources,
         "Default-OFF boot-once GPIO2 common-lock gate; real atomic "
         "facade; no MMIO, mapping or hardware activation")

binary = e.out / "models"
sdk = REPO / "port-tests/offline-native-sdk"
receipt = {
    "schema": "gpio2-shared-model-receipt/1",
    "recorded_utc": datetime.now(timezone.utc).isoformat(),
    "runs": runs,
    "binary": str(binary.relative_to(ob.ROOT)),
    "binary_sha256": sha(binary),
    "logs": {name: {"path": str((e.out / name).relative_to(ob.ROOT)),
                    "sha256": sha(e.out / name)}
             for name in (["native-model-tests.log"] +
                          ["scenario-" + s + "-tests.log"
                           for s in SCENARIOS])},
    "exit_codes": {r["command"][-1] if len(r["command"]) > 1 else "smoke":
                   r["exit_code"]
                   for r in runs
                   if r["command"][0].endswith("/models")},
    "sources": {name: sha(PLATFORM / name)
                for name in cpp_sources + ["i9100_gpio2_shared.h"]},
    "models_sha256": sha(REPO / "port-tests/i9100_gpio2_shared_test.cpp"),
    "model_headers": {
        "i9100_gpio2_shared_model.h":
            sha(REPO / "port-tests/i9100_gpio2_shared_model.h")},
    "facade_headers": {str(f.relative_to(sdk)): sha(f)
                       for f in sorted(sdk.rglob("*.h"))},
}
(e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print("RECEIPT", e.out / "receipt.json", flush=True)
