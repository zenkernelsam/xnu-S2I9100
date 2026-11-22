#!/usr/bin/env python3
"""Offline shared USB-PHY provider checks (R021): the real participant/
transaction/clock-lease provider plus its native adapter and the CDC
source-copy integration model; default OFF, no hardware evidence."""
import argparse
from i9100_offline_build import Evidence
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
if a.cross_compile:
    e.cross_compile(["i9100_usb_phy_shared.c", "i9100_usb_phy_shared_native.cpp"])
e.finish(["i9100_usb_phy_shared.c", "i9100_usb_phy_shared_native.cpp"],
         "Shared USB-PHY provider: single-instance participant/lease/clock "
         "serializer for the CDC device path and the HSIC host; fixed CMU "
         "FSYS bit12/bit13 gates; opt-in CDC source-copy integration; "
         "default OFF, no enumeration or modem hardware evidence")
