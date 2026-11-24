#!/usr/bin/env python3
"""Offline no-action CP session observer checks: owner-supplied CP
copies and a real EN io.lock snapshot (borrow/core/unborrow) over the
fake HC + USB device model; zero hardware, zero TX, zero CP actions."""
import argparse
from i9100_offline_build import Evidence
p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--cross-compile", action="store_true")
a = p.parse_args()
from i9100_offline_build import REPO
from i9100_emmc_dma_model import prepare as prepare_dma
e = Evidence("cp-session-offline")
e.model("i9100_cp_session_test.c",
        ["i9100_hsic_host.c", "i9100_dma_guard.c", "i9100_ehci_host.c",
         "i9100_usb_enumeration.c", "i9100_modem_sipc4.c",
         "i9100_gpio_broker.c", "i9100_peripheral_board.c",
         "i9100_modem_cp.c", "i9100_cp_session.c"],
        libraries=["pthread"])
e.model_cpp("i9100_cp_session_native_test.cpp",
            ["i9100_gpio_broker.c", "i9100_clock_gates.c",
             "i9100_irq_registry.c", "i9100_peripheral_board.c",
             "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_irq_cascade.c", "i9100_hsic_host.c",
             "i9100_dma_guard.c", "i9100_ehci_host.c",
             "i9100_usb_enumeration.c", "i9100_modem_sipc4.c",
             "i9100_modem_cp.c", "i9100_cp_session.c"],
            ["i9100_hsic_host_native.cpp", "i9100_dma_native.cpp",
             "i9100_ehci_host_native.cpp", "i9100_usb_enumeration_native.cpp",
             "i9100_cp_session_native.cpp"],
            source_overrides=prepare_dma(e),
            wrapped_functions=("i9100_hsic_host_child_read",
                               "i9100_hsic_host_child_write",
                               "i9100_usb_enum_native_borrow",
                               "i9100_usb_enum_native_unborrow"),
            extra_sdk=REPO/'port-tests/emmc-native-sdk')
if a.cross_compile:
    e.cross_compile(["i9100_cp_session.c", "i9100_cp_session_native.cpp"])
e.finish(["i9100_cp_session.c", "i9100_cp_session_native.cpp"],
         "default-OFF no-action CP observation: owner-supplied copies "
         "and an EN io.lock snapshot via real borrow/unborrow; no "
         "hardware, no TX, no CP control or protocol admission")
