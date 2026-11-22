#!/usr/bin/env python3
"""Offline Exynos4210 HSIC host power/resource-layer checks; models only,
no EHCI schedule, no USB enumeration, no modem hardware evidence."""
import argparse
from i9100_offline_build import Evidence
p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--cross-compile", action="store_true")
a = p.parse_args()
e = Evidence("hsic-host-offline")
e.wait_idle_seconds = 60
e.model("i9100_hsic_host_test.c",
        ["i9100_hsic_host.c"])
e.model_cpp("i9100_hsic_host_native_test.cpp",
            ["i9100_gpio_broker.c", "i9100_clock_gates.c", "i9100_irq_registry.c",
             "i9100_peripheral_board.c", "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_irq_cascade.c", "i9100_hsic_host.c"],
            ["i9100_hsic_host_native.cpp"])
if a.cross_compile:
    e.cross_compile(["i9100_hsic_host.c", "i9100_hsic_host_native.cpp"])
e.finish(["i9100_hsic_host.c", "i9100_hsic_host_native.cpp"],
         "Exynos4210 HSIC host power/PHY resource layer models; shared-domain "
         "serialization via injectable provider only; no EHCI schedule, no IRQ "
         "arming, no USB enumeration or modem hardware evidence")
