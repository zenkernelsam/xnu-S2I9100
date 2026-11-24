#!/usr/bin/env python3
"""Negative-fixture test for check_i9100_als_poll_delivery.py.

Builds ONE fresh clone fixture under out/als-poll-delivery-test-*/
(copied manifests/object/.d/kernel/model files - real evidence dirs are
never touched), proves the checker passes the honest clone, then
corrupts one item at a time and requires rejection:

  frozen input byte flip / size drift / position-prefix drift
  kernel sha / size / result tamper
  closure command_sha / object_sha / .d bytes / after-map drift
  kernel dir bound to a different evidence dir (wrong binding)
  objects json applied=true / builder sha drift
  files.arm copy already containing the patch line
  symlink escape: a frozen path resolving outside the project root

Each case runs the unmodified checker as a subprocess. Historical
evidence is read-only input; every mutation lands inside the fixture.
"""
import argparse, hashlib, json, os, shutil, subprocess, sys, time
from pathlib import Path
from i9100_offline_build import REPO, ROOT, PLATFORM

CHECKER = ROOT / "xnu-S2I9100/port-tests/check_i9100_als_poll_delivery.py"
UNIT = "i9100_als_poll.c"


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def rel(path):
    p = Path(path)
    return p if p.is_absolute() else ROOT / p


def build_fixture(dst, model_dir, kernel_dir, closure_path):
    """Fresh clone fixture; a pre-existing dst is a hard failure - the
    file is kept, never deleted (deletes go to the Windows recycle bin
    only and nothing here may unlink/rmtree)."""
    dst = Path(dst)
    if dst.exists():
        raise RuntimeError("fixture path already exists: " + str(dst))
    ev = dst / "evidence"
    (ev / "frozen-final").mkdir(parents=True)
    for name in ("manifest.json", "mach_kernel.sys", UNIT + ".o",
                 UNIT + ".d"):
        shutil.copy2(kernel_dir / name, ev / name)
    snap = json.loads((kernel_dir / "frozen-final/snapshot.json")
                      .read_text())
    (ev / "frozen-final/snapshot.json").write_text(json.dumps(snap))
    clo = json.loads(Path(closure_path).read_text())
    clo["evidence_dir"] = str(ev)
    clo["units"][UNIT]["object"] = str(ev / (UNIT + ".o"))
    (dst / "closure.json").write_text(json.dumps(clo))
    mo = dst / "model"
    mo.mkdir()
    for name in ("manifest.json", "models", "model-tests.log",
                 "receipt.json"):
        shutil.copy2(model_dir / name, mo / name)
    return ev, mo



