#!/usr/bin/env python3
"""Offline host contract suite for the R184A wireless shared-supply arbiter:
the real arbiter cpp plus the real single-authority peripheral parent chain.
25 scenarios in one process; ASan+UBSan+LSan. Same execution-receipt
discipline as the ALS owner suite. No hardware, no regulator driver, no
electrical verification claim: wiring_verified/electrical_verified stay 0."""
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
cpp_sources = ["i9100_peripheral_native.cpp", "i9100_wireless_supply_arbiter.cpp"]
e = Evidence("wsa-offline")

runs = []
orig_sub = ob.subprocess.run


def captured(command, *args, **kwargs):
    proc = orig_sub(command, *args, **kwargs)
    runs.append({"command": [str(c) for c in command],
                 "exit_code": proc.returncode})
    return proc


ob.subprocess.run = captured
try:
    e.model_cpp("i9100_wireless_supply_arbiter_test.cpp", sources, cpp_sources,
                extra_defines=["I9100_WSA_MODEL_HOOK=1"])
finally:
    ob.subprocess.run = orig_sub

if a.cross_compile:
    e.cross_compile(cpp_sources)
e.finish(sources + cpp_sources,
         "wireless shared-supply arbiter contract; hard invariant power-off count zero while external-SD lease held; no hardware")

binary = e.out / "models"
log = e.out / "native-model-tests.log"
test_run = next(r for r in runs if r["command"][0].endswith("/models"))
receipt = {
    "schema": "wsa-model-receipt/1",
    "recorded_utc": datetime.now(timezone.utc).isoformat(),
    "runs": runs,
    "binary": str(binary.relative_to(ob.ROOT)),
    "binary_sha256": sha(binary),
    "log": str(log.relative_to(ob.ROOT)),
    "log_sha256": sha(log),
    "exit_code": test_run["exit_code"],
    "sources": {name: sha(PLATFORM / name)
                for name in sources + cpp_sources +
                           ["i9100_wireless_supply_arbiter.h",
                            "i9100_peripheral_parent.h",
                            "i9100_peripheral_native.h"]},
    "models_sha256": sha(REPO / "port-tests/i9100_wireless_supply_arbiter_test.cpp"),
}
(e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print("RECEIPT", e.out / "receipt.json", flush=True)
