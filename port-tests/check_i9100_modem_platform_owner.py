#!/usr/bin/env python3
"""Offline host contract suite for the R192 modem/HSIC platform owner: the
real owner cpp plus the real 7-layer native chain (usb_phy_shared/hsic/ehci/
usb_enumeration/usb_device_broker/sipc4_transport/modem_cp + cp_session
diagnostic) over the cp_session native-test hardware world compiled into the
test TU. 11 scenario groups in one process; ASan+UBSan+LSan. No hardware,
no firmware download, no production clock/PMU claim."""
import argparse, hashlib, json
from datetime import datetime, timezone
from pathlib import Path
import i9100_offline_build as ob
from i9100_offline_build import Evidence, PLATFORM, REPO
from i9100_emmc_dma_model import prepare as prepare_dma


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--cross-compile", action="store_true")
a = p.parse_args()


sources = ["i9100_gpio_broker.c", "i9100_clock_gates.c", "i9100_irq_registry.c",
           "i9100_peripheral_board.c", "i9100_i2c_samsung.c",
           "i9100_uart_bluetooth.c", "i9100_sdio.c", "i9100_irq_cascade.c",
           "i9100_hsic_host.c", "i9100_dma_guard.c", "i9100_ehci_host.c",
           "i9100_usb_enumeration.c", "i9100_usb_device_broker.c",
           "i9100_modem_sipc4.c", "i9100_sipc4_transport.c",
           "i9100_modem_cp.c", "i9100_usb_phy_shared.c", "i9100_cp_session.c"]
cpp_sources = ["i9100_dma_native.cpp", "i9100_hsic_host_native.cpp",
               "i9100_ehci_host_native.cpp", "i9100_usb_enumeration_native.cpp",
               "i9100_usb_device_broker_native.cpp",
               "i9100_sipc4_transport_native.cpp", "i9100_modem_cp_native.cpp",
               "i9100_usb_phy_shared_native.cpp", "i9100_cp_session_native.cpp",
               "i9100_modem_platform_owner.cpp"]
e = Evidence("modem-owner-offline")

runs = []
orig_sub = ob.subprocess.run


def captured(command, *args, **kwargs):
    proc = orig_sub(command, *args, **kwargs)
    runs.append({"command": [str(c) for c in command],
                 "exit_code": proc.returncode})
    return proc


ob.subprocess.run = captured
try:
    e.model_cpp("i9100_modem_platform_owner_test.cpp", sources, cpp_sources,
                source_overrides=prepare_dma(e),
                libraries=["pthread"],
                extra_sdk=REPO/'port-tests/emmc-native-sdk',
                wrapped_functions=("i9100_hsic_host_child_read",
                                   "i9100_hsic_host_child_write",
                                   "i9100_usb_enum_native_borrow",
                                   "i9100_usb_enum_native_unborrow",
                                   "i9100_hsic_host_native_close",
                                   "i9100_usb_phy_shared_native_hsic_put",
                                   "i9100_usb_phy_shared_native_close"),
                extra_defines=["I9100_MODEM_OWNER_MODEL_HOOK=1"])
finally:
    ob.subprocess.run = orig_sub

if a.cross_compile:
    e.cross_compile(cpp_sources)
e.finish(sources + cpp_sources,
         "Modem/HSIC platform owner contract; open stops at BOUND with zero PHY/HSIC/EHCI/CP contact; 058b:0041+0525:a4a7 refusal; strict reverse teardown with hsic_put gating; no hardware")

binary = e.out / "models"
log = e.out / "native-model-tests.log"
test_run = next(r for r in runs if r["command"][0].endswith("/models"))
receipt = {
    "schema": "modem-owner-model-receipt/1",
    "recorded_utc": datetime.now(timezone.utc).isoformat(),
    "runs": runs,
    "binary": str(binary.relative_to(ob.ROOT)),
    "binary_sha256": sha(binary),
    "log": str(log.relative_to(ob.ROOT)),
    "log_sha256": sha(log),
    "exit_code": test_run["exit_code"],
    "sources": {name: sha(PLATFORM / name)
                for name in sources + cpp_sources +
                           ["i9100_modem_platform_owner.h"]},
    "models_sha256": sha(REPO / "port-tests/i9100_modem_platform_owner_test.cpp"),
    "model_headers": {"i9100_cp_session_native_test.cpp": sha(REPO / "port-tests/i9100_cp_session_native_test.cpp")},
}
(e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print("RECEIPT", e.out / "receipt.json", flush=True)
