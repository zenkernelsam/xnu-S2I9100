#!/usr/bin/env python3
"""Negative-fixture helpers for check_i9100_gpio2_shared_delivery.py.

Builds ONE fresh clone fixture under out/gpio2-shared-delivery-test-*/
(copied manifests/object/.d/kernel/model files - real evidence dirs are
never touched), so a round runner can prove the checker passes the
honest clone and then corrupt one item at a time to require rejection.

Each case runs the unmodified checker as a subprocess. Historical
evidence is read-only input; every mutation lands inside the fixture.
"""
import hashlib, json, os, shutil, subprocess, sys, time
from pathlib import Path
from i9100_offline_build import REPO, ROOT, PLATFORM

CHECKER = ROOT / "xnu-S2I9100/port-tests/check_i9100_gpio2_shared_delivery.py"
UNIT = "i9100_gpio2_shared.cpp"


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def rel(path):
    p = Path(path)
    return p if p.is_absolute() else ROOT / p


def obj_suffix(unit):
    return ".cpo" if unit.endswith(".cpp") else ".o"


def build_fixture(dst, model_dir, kernel_dir, closure_path, units=None):
    """Fresh clone fixture; a pre-existing dst is a hard failure - the
    file is kept, never deleted (deletes go to the Windows recycle bin
    only and nothing here may unlink/rmtree). `units` defaults to the
    single append unit; multi-unit rounds pass every closure unit."""
    units = units or (UNIT,)
    dst = Path(dst)
    if dst.exists():
        raise RuntimeError("fixture path already exists: " + str(dst))
    ev = dst / "evidence"
    (ev / "frozen-final").mkdir(parents=True)
    names = ["manifest.json", "mach_kernel.sys"]
    for unit in units:
        names += [unit + obj_suffix(unit), unit + ".d"]
    for name in names:
        shutil.copy2(kernel_dir / name, ev / name)
    snap = json.loads((kernel_dir / "frozen-final/snapshot.json")
                      .read_text())
    (ev / "frozen-final/snapshot.json").write_text(json.dumps(snap))
    clo = json.loads(Path(closure_path).read_text())
    clo["evidence_dir"] = str(ev)
    for unit in units:
        clo["units"][unit]["object"] = str(ev / (unit + obj_suffix(unit)))
    (dst / "closure.json").write_text(json.dumps(clo))
    mo = dst / "model"
    mo.mkdir()
    for name in os.listdir(model_dir):
        if name == "manifest.json" or name == "models" or \
                name == "receipt.json" or name.endswith(".log"):
            shutil.copy2(model_dir / name, mo / name)
    return ev, mo
