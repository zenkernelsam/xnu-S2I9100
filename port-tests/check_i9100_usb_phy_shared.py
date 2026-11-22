#!/usr/bin/env python3
"""Offline shared USB-PHY provider checks (R021/R022): the real participant/
transaction/clock-lease provider plus its native adapter and the CDC
source-copy integration model; default OFF, no hardware evidence."""
import argparse
import shutil
from pathlib import Path
from i9100_offline_build import Evidence, REPO, PLATFORM
p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--cross-compile", action="store_true")
a = p.parse_args()
e = Evidence("usb-phy-shared-offline")
e.wait_idle_seconds = 60
e.model("i9100_usb_phy_shared_test.c",
        ["i9100_usb_phy_shared.c"])
e.model_cpp("i9100_usb_phy_shared_native_test.cpp",
            ["i9100_gpio_broker.c", "i9100_clock_gates.c", "i9100_irq_registry.c",
             "i9100_peripheral_board.c", "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_irq_cascade.c",
             "i9100_hsic_host.c", "i9100_usb_phy_shared.c"],
            ["i9100_hsic_host_native.cpp", "i9100_usb_phy_shared_native.cpp"])
# The unapplied CDC integration patch is git-applied into a retained out/
# copy; the PATCHED usbcdc.c is then host-compiled inside the real
# caller-path test so probe/init/hardinit/UWAIT/reset behaviour is the
# production code, not a mirrored helper.
stage = e.out / "cdc-copy"
(stage / "pexpert" / "arm").mkdir(parents=True)
(stage / "iokit" / "Drivers" / "KernelBuiltIn" / "ARM" / "AppleARMPlatform").mkdir(parents=True)
for name in ("i9100_usbcdc.c", "i9100_root_wait.h", "i9100_usb_stats.h",
             "i9100_panic_log.h", "i9100_timer.h"):
    shutil.copy2(REPO / "pexpert" / "arm" / name, stage / "pexpert" / "arm" / name)
for name in ("i9100_usb_phy_shared.h", "i9100_hsic_host.h"):
    shutil.copy2(PLATFORM / name,
                 stage / "iokit" / "Drivers" / "KernelBuiltIn" / "ARM" / "AppleARMPlatform" / name)
e.run(["git", "apply", "--directory=" + str(stage), "--unsafe-paths",
       str(REPO / "port-tests" / "i9100_hsic_shared_integration.patch")],
      "cdc-patch-apply", cwd=REPO)
e.run(["clang", "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
       "-Wno-unused-variable",  # SIM fixtures leave production-only vars
       "-Wno-unused-function",  # UWAIT macro bypasses i9100_usb_wait
       "-pthread",              # CAS entry gate gets a real second thread
       "-fno-pie", "-no-pie",
       "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
       "-I" + str(e.out), "-I" + str(PLATFORM),
       str(REPO / "port-tests" / "i9100_usb_phy_cdc_native_test.c"),
       str(PLATFORM / "i9100_usb_phy_shared.c"),
       "-o", str(e.out / "cdc-models")], "compile-cdc-models")
e.run([str(e.out / "cdc-models")], "cdc-model-tests")
e.result["cdc_native_model"] = "i9100_usb_phy_cdc_native_test.c"
e.result["cdc_native_model_sha256"] = __import__("hashlib").sha256(
    (REPO / "port-tests" / "i9100_usb_phy_cdc_native_test.c").read_bytes()).hexdigest()
if a.cross_compile:
    e.cross_compile(["i9100_usb_phy_shared.c", "i9100_usb_phy_shared_native.cpp"])
e.finish(["i9100_usb_phy_shared.c", "i9100_usb_phy_shared_native.cpp"],
         "Shared USB-PHY provider: single-instance participant/lease/clock "
         "serializer for the CDC device path and the HSIC host; fixed CMU "
         "FSYS bit12/bit13 gates; opt-in CDC source-copy integration; "
         "default OFF, no enumeration or modem hardware evidence")
