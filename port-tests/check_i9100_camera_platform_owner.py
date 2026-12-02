#!/usr/bin/env python3
"""Offline host contract suite for the R190 camera platform owner: the real
owner cpp plus the real camera native chain (engine_io/csis/fimc/
video_layout/dma_guard/mmio/native) over the native-test electrical/MMIO
fixture compiled into the test TU. 13 scenarios in one process;
ASan+UBSan+LSan. Records the same execution-receipt discipline as the
native suite. No hardware, no sensor init, no production clock/PMU claim."""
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


sources = ["i9100_camera_engine_io.c", "i9100_csis.c", "i9100_fimc.c",
           "i9100_video_layout.c", "i9100_dma_guard.c"]
cpp_sources = ["i9100_camera_native.cpp", "i9100_camera_mmio.cpp",
               "i9100_camera_platform_owner.cpp"]
e = Evidence("camera-owner-offline")

runs = []
orig_sub = ob.subprocess.run


def captured(command, *args, **kwargs):
    proc = orig_sub(command, *args, **kwargs)
    runs.append({"command": [str(c) for c in command],
                 "exit_code": proc.returncode})
    return proc


ob.subprocess.run = captured
try:
    e.model_cpp("i9100_camera_platform_owner_test.cpp", sources, cpp_sources,
                wrapped_functions=("i9100_camera_mmio_read",
                                   "i9100_camera_mmio_write"),
                extra_defines=["I9100_CAMERA_OWNER_MODEL_HOOK=1"])
finally:
    ob.subprocess.run = orig_sub

if a.cross_compile:
    e.cross_compile(cpp_sources)
e.finish(sources + cpp_sources,
         "Camera platform owner contract; open stops at BOUND with zero MMIO/DMA contact; borrowed-frame BUSY debt; native-open failure native_owned retention; no hardware")

binary = e.out / "models"
log = e.out / "native-model-tests.log"
test_run = next(r for r in runs if r["command"][0].endswith("/models"))
receipt = {
    "schema": "camera-owner-model-receipt/1",
    "recorded_utc": datetime.now(timezone.utc).isoformat(),
    "runs": runs,
    "binary": str(binary.relative_to(ob.ROOT)),
    "binary_sha256": sha(binary),
    "log": str(log.relative_to(ob.ROOT)),
    "log_sha256": sha(log),
    "exit_code": test_run["exit_code"],
    "sources": {name: sha(PLATFORM / name)
                for name in sources + cpp_sources +
                           ["i9100_camera_platform_owner.h",
                            "i9100_camera_native.h",
                            "i9100_csis.h",
                            "i9100_fimc.h",
                            "i9100_video_layout.h",
                            "i9100_dma_guard.h",
                            "i9100_camera_engine_io.h",
                            "i9100_camera_protocol.h"]},
    "models_sha256": sha(REPO / "port-tests/i9100_camera_platform_owner_test.cpp"),
    "model_headers": {"i9100_camera_native_test.cpp": sha(REPO / "port-tests/i9100_camera_native_test.cpp")},
}
(e.out / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
print("RECEIPT", e.out / "receipt.json", flush=True)
