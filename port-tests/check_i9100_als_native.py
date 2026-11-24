#!/usr/bin/env python3
"""Offline native ALS composition model: the real six-module chain
als_native + poll + CM3663 + bridge + split + broker over the compiled
i9100_peripheral_native GPIO MMIO and an OSSynchronizeIO edge-accurate
open-drain multi-address slave (0x0c ARA / 0x11 INIT+LSB / 0x10
ALS+MSB). The wrapper is compiled as its own TU and really linked; a
runtime-mutable copy of the production bank table injects one
synthetic idle bank for the byte-level path while the production
reserved GPK2 path is asserted separately. A and B are two real
independent locks (serial IOLock vs broker gpio_lock).

Records a real execution receipt next to the manifest: every subprocess
spawned while the model is built/run is captured with its argv and real
exit code, then receipt.json binds the produced binary, the emitted
log, the compiled sources/headers and the model test source by SHA. The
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
sources = ["i9100_gpio_broker.c", "i9100_clock_gates.c",
           "i9100_irq_registry.c", "i9100_peripheral_board.c",
           "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
           "i9100_sdio.c", "i9100_irq_cascade.c",
           "i9100_i2c_gpio_split.c", "i9100_cm3663.c",
           "i9100_cm3663_bus.c", "i9100_als_poll.c"]
cpp_sources = ["i9100_als_native.cpp"]
e = Evidence("als-native-offline")

runs = []
orig_sub = ob.subprocess.run


def captured(command, *args, **kwargs):
    proc = orig_sub(command, *args, **kwargs)
    runs.append({"command": [str(c) for c in command],
                 "exit_code": proc.returncode})
    return proc


ob.subprocess.run = captured
try:
    e.model_cpp("i9100_als_native_test.cpp", sources, cpp_sources)
finally:
    ob.subprocess.run = orig_sub

if a.cross_compile:
    e.cross_compile(cpp_sources)
e.finish(sources + cpp_sources,
         "Native ALS composition; OSSynchronizeIO-edge electrical slave; synthetic idle bank is test-TU-only; no hardware")

binary = e.out / "models"
log = e.out / "native-model-tests.log"
test_run = next(r for r in runs if r["command"][0].endswith("/models"))
receipt = {
    "schema": "als-native-model-receipt/1",
    "recorded_utc": datetime.now(timezone.utc).isoformat(),
    "runs": runs,
    "binary": str(binary.relative_to(ob.ROOT)),
    "binary_sha256": sha(binary),
    "log": str(log.relative_to(ob.ROOT)),
    "log_sha256": sha(log),
    "exit_code": test_run["exit_code"],
    "sources": {name: sha(PLATFORM / name)
                for name in sources + cpp_sources +
                           ["i9100_als_native.h",
                            "i9100_gpio_view_native.h",
                            "i9100_peripheral_native.h",
                            "i9100_peripheral_native.cpp",
                            "i9100_i2c_gpio_split.h",
                            "i9100_cm3663_bus.h",
                            "i9100_als_poll.h",
                            "i9100_cm3663.h",
                            "i9100_gpio_broker.h",
                            "i9100_i2c_gpio.h",
                            "i9100_peripheral_board.h",
                            "i9100_peripheral_io.h"]},
    "models_sha256": sha(REPO / "port-tests/i9100_als_native_test.cpp"),
    "model_headers": {"i9100_als_native_model.h": sha(REPO / "port-tests/i9100_als_native_model.h")},
}
(e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print("RECEIPT", e.out / "receipt.json", flush=True)
