#!/usr/bin/env python3
"""Offline host contract suite for the R186 BT provider bridge: the real
bridge cpp over the real owner cpp, shared radio domain, native radio,
worker chain and peripheral parent chain. 11 scenarios in one process;
ASan+UBSan+LSan. No hardware, no production BTServer integration: the
provider descriptor fixture only models the integrator callback contract."""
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
           "i9100_radio_power.c", "i9100_bluetooth_h4.c",
           "i9100_bt_boot.c", "i9100_bt_probe.c", "i9100_bt_acl.c",
           "i9100_bt_stream.c"]
# peripheral_native.cpp is intentionally NOT a separate object: the test TU
# compiles the real implementation in via i9100_native_parent_model.h (through
# the radio native fixture); listing it again would duplicate every symbol.
cpp_sources = ["i9100_wireless_supply_arbiter.cpp",
               "i9100_radio_native.cpp",
               "i9100_bt_worker.cpp", "i9100_radio_share.cpp",
               "i9100_bt_platform_owner.cpp",
               "i9100_bt_provider_bridge.cpp"]
e = Evidence("bt-bridge-offline")

runs = []
orig_sub = ob.subprocess.run


def captured(command, *args, **kwargs):
    proc = orig_sub(command, *args, **kwargs)
    runs.append({"command": [str(c) for c in command],
                 "exit_code": proc.returncode})
    return proc


ob.subprocess.run = captured
try:
    e.model_cpp("i9100_bt_provider_bridge_test.cpp", sources, cpp_sources,
                libraries=["crypto"],
                wrapped_functions=["i9100_uart_bt_init"],
                extra_defines=["I9100_WSA_MODEL_HOOK=1","I9100_BT_OWNER_MODEL_HOOK=1"])
finally:
    ob.subprocess.run = orig_sub

if a.cross_compile:
    e.cross_compile(sources + cpp_sources)
e.finish(sources + cpp_sources,
         "Real BT provider bridge over the real owner/share/worker chain; "
         "production BTServer integration and controller RF qualification "
         "remain outside host evidence")
print("EVIDENCE", e.out)
