#!/usr/bin/env python3
"""Offline CM3663 ALS-only protocol model: wire order, budgets, FSM and fault contracts.

Records a real execution receipt next to the manifest: every subprocess
spawned while the model is built/run is captured with its argv and real
exit code, then receipt.json binds the produced binary, the emitted
log, the compiled sources/header and the model test source by SHA. The
delivery checker recomputes those hashes - a drifted binary or a log
that no longer matches is rejected.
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
sources = ["i9100_cm3663.c"]
e = Evidence("cm3663-offline")

runs = []
orig_sub = ob.subprocess.run


def captured(command, *args, **kwargs):
    proc = orig_sub(command, *args, **kwargs)
    runs.append({"command": [str(c) for c in command],
                 "exit_code": proc.returncode})
    return proc


ob.subprocess.run = captured
try:
    e.model("i9100_cm3663_test.c", sources)
finally:
    ob.subprocess.run = orig_sub

if a.cross_compile:
    e.cross_compile(sources)
e.finish(sources, "CM3663 ALS-only wire protocol; no hardware/vled/PS/IRQ/HID test")

binary = e.out / "models"
log = e.out / "model-tests.log"
test_run = next(r for r in runs if r["command"][0].endswith("/models"))
receipt = {
    "schema": "cm3663-model-receipt/1",
    "recorded_utc": datetime.now(timezone.utc).isoformat(),
    "runs": runs,
    "binary": str(binary.relative_to(ob.ROOT)),
    "binary_sha256": sha(binary),
    "log": str(log.relative_to(ob.ROOT)),
    "log_sha256": sha(log),
    "exit_code": test_run["exit_code"],
    "sources": {name: sha(PLATFORM / name)
                for name in sources + ["i9100_cm3663.h"]},
    "models_sha256": sha(REPO / "port-tests/i9100_cm3663_test.c"),
}
(e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print("RECEIPT", e.out / "receipt.json", flush=True)
