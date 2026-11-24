#!/usr/bin/env python3
"""Fixture-builder helpers for check_i9100_gpio_view_native_delivery.py
negative cases.

Builds ONE fresh clone fixture under out/gpio-view-native-fixture-*/
(copied manifests/object/.d/kernel/model files - real evidence dirs are
never touched). Historical evidence is read-only input; every mutation
lands inside the fixture.
"""
import json, shutil
from pathlib import Path
from i9100_offline_build import REPO, ROOT, PLATFORM

UNIT = "i9100_peripheral_native.cpp"


def build_fixture(dst, model_dir, kernel_dir, closure_path):
    """Fresh clone fixture; a pre-existing dst is a hard failure - the
    file is kept, never deleted (deletes go to the Windows recycle bin
    only and nothing here may unlink/rmtree)."""
    dst = Path(dst)
    if dst.exists():
        raise RuntimeError("fixture path already exists: " + str(dst))
    ev = dst / "evidence"
    (ev / "frozen-final").mkdir(parents=True)
    for name in ("manifest.json", "mach_kernel.sys",
                 UNIT + ".cpo", UNIT + ".d"):
        shutil.copy2(kernel_dir / name, ev / name)
    snap = json.loads((kernel_dir / "frozen-final/snapshot.json")
                      .read_text())
    (ev / "frozen-final/snapshot.json").write_text(json.dumps(snap))
    clo = json.loads(Path(closure_path).read_text())
    clo["evidence_dir"] = str(ev)
    clo["units"][UNIT]["object"] = str(ev / (UNIT + ".cpo"))
    (dst / "closure.json").write_text(json.dumps(clo))
    mo = dst / "model"
    mo.mkdir()
    for name in ("manifest.json", "models", "native-model-tests.log",
                 "receipt.json"):
        shutil.copy2(model_dir / name, mo / name)
    return ev, mo
