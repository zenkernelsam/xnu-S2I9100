#!/usr/bin/env python3
"""Offline USB-enumeration checks: fake-HC + fake USB device answer
model over the real EHCI control chain and protected collect; no
hardware, no CP traffic, no bulk/interrupt claims."""
import argparse
from i9100_offline_build import Evidence
p = argparse.ArgumentParser(description=__doc__)
p.add_argument("--cross-compile", action="store_true")
a = p.parse_args()
from i9100_offline_build import REPO
from i9100_emmc_dma_model import prepare as prepare_dma
e = Evidence("usb-enum-offline")
e.wait_idle_seconds = 60
e.model("i9100_usb_enumeration_test.c",
        ["i9100_hsic_host.c", "i9100_dma_guard.c", "i9100_ehci_host.c",
         "i9100_usb_enumeration.c", "i9100_modem_sipc4.c"])
e.model_cpp("i9100_usb_enumeration_native_test.cpp",
            ["i9100_gpio_broker.c", "i9100_clock_gates.c", "i9100_irq_registry.c",
             "i9100_peripheral_board.c", "i9100_i2c_samsung.c", "i9100_uart_bluetooth.c",
             "i9100_sdio.c", "i9100_irq_cascade.c", "i9100_hsic_host.c",
             "i9100_dma_guard.c", "i9100_ehci_host.c", "i9100_usb_enumeration.c",
             "i9100_modem_sipc4.c"],
            ["i9100_hsic_host_native.cpp", "i9100_dma_native.cpp",
             "i9100_ehci_host_native.cpp", "i9100_usb_enumeration_native.cpp"],
            source_overrides=prepare_dma(e),
            wrapped_functions=("i9100_hsic_host_child_read",
                               "i9100_hsic_host_child_write"),
            extra_sdk=REPO/'port-tests/emmc-native-sdk')
if a.cross_compile:
    e.cross_compile(["i9100_hsic_host.c", "i9100_ehci_host.c",
                     "i9100_usb_enumeration.c", "i9100_modem_sipc4.c",
                     "i9100_hsic_host_native.cpp", "i9100_ehci_host_native.cpp",
                     "i9100_usb_enumeration_native.cpp"])
e.finish(["i9100_hsic_host.c", "i9100_ehci_host.c", "i9100_usb_enumeration.c",
          "i9100_hsic_host_native.cpp", "i9100_ehci_host_native.cpp",
          "i9100_usb_enumeration_native.cpp"],
         "default-OFF USB enumeration consumer over the real EHCI "
         "control engine: port qualify + reset, address0/SET_ADDRESS "
         "with settle proof, bounded descriptor fetch/parse, protected "
         "collect; fake device answers SETUP through real qTD DMA; "
         "no hardware, no bulk/CP/RIL evidence")
