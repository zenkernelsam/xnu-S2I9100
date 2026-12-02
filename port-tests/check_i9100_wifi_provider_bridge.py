#!/usr/bin/env python3
"""Offline host contract suite for the R188 Wi-Fi provider bridge: the real
bridge cpp over the real Wi-Fi platform owner, shared radio domain, native
parent chain, SDIO3 register boundary and bcm worker chain. 12 scenarios in
one process; ASan+UBSan+LSan. Firmware download executes through the
production chain against the emulated backplane; no scan, no RF transmission,
no production wpa integration: the provider descriptor fixture only models
the integrator callback contract."""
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
           "i9100_irq_router.c",
           "i9100_radio_power.c",
           "i9100_bcm4330.c", "i9100_bcm_chip.c",
           "i9100_bcm_core_download.c", "i9100_bcm_firmware.c",
           "i9100_bcm_f2.c", "i9100_bcm_boot.c",
           "i9100_wlan_control.c", "i9100_bcm_pump.c"]
# peripheral_native.cpp is intentionally NOT a separate object: the test TU
# compiles the real implementation in via i9100_native_parent_model.h (through
# the wifi owner fixture include); listing it again would duplicate every
# symbol.
cpp_sources = ["i9100_wireless_supply_arbiter.cpp",
               "i9100_radio_native.cpp",
               "i9100_radio_share.cpp",
               "i9100_bcm_worker.cpp", "i9100_bcm_irq.cpp",
               "i9100_wifi_platform_owner.cpp",
               "i9100_wifi_provider_bridge.cpp"]
e = Evidence("wifi-bridge-offline")
e.wait_idle_seconds = 60
helpers = [REPO / "port-tests/i9100_bcm_wire_model.h"]
before = {str(path.relative_to(REPO)): hashlib.sha256(path.read_bytes()).hexdigest() for path in helpers}

runs = []
orig_sub = ob.subprocess.run


def captured(command, *args, **kwargs):
    proc = orig_sub(command, *args, **kwargs)
    runs.append({"command": [str(c) for c in command],
                 "exit_code": proc.returncode})
    return proc


ob.subprocess.run = captured
try:
    e.model_cpp("i9100_wifi_provider_bridge_test.cpp", sources, cpp_sources,
                libraries=["crypto"],
                wrapped_functions=["i9100_sdio_init"],
                extra_defines=["I9100_WSA_MODEL_HOOK=1", "I9100_WIFI_OWNER_MODEL_HOOK=1"])
finally:
    ob.subprocess.run = orig_sub

if any(hashlib.sha256((REPO / name).read_bytes()).hexdigest() != digest for name, digest in before.items()):
    raise RuntimeError("Runtime fixture changed during test")
e.result["runtime_fixture_sha256"] = before

if a.cross_compile:
    e.cross_compile(sources + cpp_sources)
e.finish(sources + cpp_sources,
         "Real Wi-Fi provider bridge over the real owner/share/worker chain; "
         "firmware download executes through the production chain against the "
         "emulated backplane, no scan, no RF transmission, no production wpa "
         "integration")
print("EVIDENCE", e.out)
