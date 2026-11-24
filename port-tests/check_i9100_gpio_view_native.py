#!/usr/bin/env python3
"""Offline native GPIO view model: the real i9100_peripheral_native.cpp
compiled inside a host IOKit facade (MMIO/store model, not an I2C
electrical model) verifies the passive export contract - exact extents
and cookie, hold liveness, alias/span gates, IRQ gate, children
destroy-BUSY, allocation-failure cleanup, timing bounds and the real
GPK2 reserved claim.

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
           "i9100_sdio.c", "i9100_irq_cascade.c"]
e = Evidence("gpio-view-native-offline")

runs = []
orig_sub = ob.subprocess.run


def captured(command, *args, **kwargs):
    proc = orig_sub(command, *args, **kwargs)
    runs.append({"command": [str(c) for c in command],
                 "exit_code": proc.returncode})
    return proc


ob.subprocess.run = captured
try:
    e.model_cpp("i9100_gpio_view_native_test.cpp", sources, [])
finally:
    ob.subprocess.run = orig_sub

if a.cross_compile:
    e.cross_compile(["i9100_peripheral_native.cpp"])
e.finish(sources, "Native GPIO view passive export; facade MMIO model only, no electrical/I2C transactions, no hardware")

binary = e.out / "models"
log = e.out / "native-model-tests.log"
test_run = next(r for r in runs if r["command"][0].endswith("/models"))
receipt = {
    "schema": "gpio-view-native-model-receipt/1",
    "recorded_utc": datetime.now(timezone.utc).isoformat(),
    "runs": runs,
    "binary": str(binary.relative_to(ob.ROOT)),
    "binary_sha256": sha(binary),
    "log": str(log.relative_to(ob.ROOT)),
    "log_sha256": sha(log),
    "exit_code": test_run["exit_code"],
    "sources": {name: sha(PLATFORM / name)
                for name in sources + [
                    "i9100_gpio_broker.h", "i9100_clock_gates.h",
                    "i9100_irq_registry.h", "i9100_peripheral_board.h",
                    "i9100_i2c_samsung.h", "i9100_uart_bluetooth.h",
                    "i9100_sdio.h", "i9100_irq_cascade.h",
                    "i9100_peripheral_native.cpp", "i9100_peripheral_native.h",
                    "i9100_gpio_view_native.h", "i9100_peripheral_io.h",
                    "i9100_i2c_gpio.h", "i9100_bluetooth_h4.h",
                    "i9100_bcm_f2.h"]},
    "models_sha256": sha(REPO / "port-tests/i9100_gpio_view_native_test.cpp"),
}
# facade header lives in port-tests, not PLATFORM - bound explicitly
receipt["sources"]["port-tests/i9100_native_parent_model.h"] = sha(
    REPO / "port-tests/i9100_native_parent_model.h")
(e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print("RECEIPT", e.out / "receipt.json", flush=True)
