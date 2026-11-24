#!/usr/bin/env python3
"""Negative-fixture test for check_i9100_cm3663_bus_delivery.py.

Builds ONE fresh clone fixture under out/cm3663-bus-delivery-test-*/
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

CHECKER = ROOT / "xnu-S2I9100/port-tests/check_i9100_cm3663_bus_delivery.py"
UNIT = "i9100_cm3663_bus.c"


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


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--round", default="R081")
    ap.add_argument("--model", type=Path, required=True)
    ap.add_argument("--closure", type=Path, required=True)
    ap.add_argument("--kernel", type=Path, required=True)
    ap.add_argument("--build-patch", type=Path, required=True)
    ap.add_argument("--files-arm", type=Path, required=True)
    ap.add_argument("--objects-json", type=Path, required=True)
    ap.add_argument("--objects-patch", type=Path, required=True)
    ap.add_argument("--builder", type=Path, required=True)
    ap.add_argument("--peripheral-all", type=Path, required=True)
    a = ap.parse_args()
    for name in ("model", "closure", "kernel", "build_patch",
                 "files_arm", "objects_json", "objects_patch", "builder",
                 "peripheral_all"):
        p = Path(getattr(a, name))
        if not p.is_absolute():
            p = ROOT / p
        setattr(a, name, p.resolve())

    fixture = REPO / "out" / ("cm3663-bus-delivery-test-%d"
                              % time.time_ns())
    ev, mo = build_fixture(fixture, a.model, a.kernel, a.closure)
    fixture_files_arm = fixture / "files.arm"
    shutil.copy2(a.files_arm, fixture_files_arm)
    fixture_builder = fixture / "builder.py"
    shutil.copy2(a.builder, fixture_builder)
    fixture_objects = fixture / "objects.json"
    shutil.copy2(a.objects_json, fixture_objects)

    canonical = {p: p.read_bytes() for p in
                 [ev / "manifest.json", ev / "frozen-final/snapshot.json",
                  fixture / "closure.json", fixture_objects,
                  mo / "manifest.json", mo / "receipt.json",
                  mo / "models", mo / "model-tests.log"]}

    def reset():
        for p, blob in canonical.items():
            p.write_bytes(blob)
        shutil.copy2(a.kernel / (UNIT + ".d"), ev / (UNIT + ".d"))
        shutil.copy2(a.builder, fixture_builder)
        shutil.copy2(a.files_arm, fixture_files_arm)

    def run(overrides=None):
        args = {"--model": str(mo),
                "--closure": str(fixture / "closure.json"),
                "--kernel": str(ev),
                "--build-patch": str(a.build_patch),
                "--files-arm": str(fixture_files_arm),
                "--objects-json": str(fixture_objects),
                "--objects-patch": str(a.objects_patch),
                "--builder": str(fixture_builder),
                "--peripheral-all": str(a.peripheral_all)}
        args.update(overrides or {})
        cmd = [sys.executable, "-B", str(CHECKER), "--round", a.round]
        for k, v in args.items():
            cmd += [k, v]
        return subprocess.run(cmd, capture_output=True, text=True)

    def jload(p):
        return json.loads(p.read_text())

    results = []

    def expect(name, ok, proc):
        good = (proc.returncode == 0) == ok
        detail = (proc.stdout + proc.stderr).strip().splitlines()
        results.append({"case": name, "expect": "pass" if ok else "reject",
                        "returncode": proc.returncode, "verdict": good,
                        "detail": detail[-1] if detail else ""})
        print("%-42s rc=%d %s" % (name, proc.returncode,
                                 "ok" if good else "UNEXPECTED"))

    def mutate_json(p, fn):
        d = jload(p)
        fn(d)
        p.write_text(json.dumps(d))

    reset()
    expect("baseline-honest-clone", True, run())

    # frozen input byte flip on a cloned object copy
    snap_p = ev / "frozen-final/snapshot.json"
    reset()
    snap = jload(snap_p)
    victim = fixture / "0042-victim-clone.o"
    shutil.copy2(rel(snap["inputs"][42]["frozen"]), victim)
    with open(victim, "r+b") as f:
        b = bytearray(f.read())
        b[0] ^= 0xFF
        f.seek(0)
        f.write(b)
    snap["inputs"][42]["frozen"] = str(victim)
    snap_p.write_text(json.dumps(snap))
    expect("frozen-input-byte-flip", False, run())

    # frozen input declared size drift
    reset()
    mutate_json(snap_p, lambda d: d["inputs"][7].__setitem__("bytes", 1))
    expect("frozen-input-size-drift", False, run())

    # frozen input position prefix drift
    reset()
    bogus = fixture / "bogus.o"
    shutil.copy2(rel(snap["inputs"][0]["frozen"]), bogus)
    mutate_json(snap_p,
                lambda d: d["inputs"][0].__setitem__("frozen", str(bogus)))
    expect("frozen-input-position-drift", False, run())

    # kernel sha / size / result tamper
    reset()
    man_p = ev / "manifest.json"
    mutate_json(man_p, lambda d: d.__setitem__("linked_kernel_sha256", "0" * 64))
    expect("kernel-sha-tamper", False, run())

    reset()
    mutate_json(man_p, lambda d: d.__setitem__("kernel_bytes", 1))
    expect("kernel-size-tamper", False, run())

    reset()
    mutate_json(man_p, lambda d: d.__setitem__("result", "FAIL"))
    expect("manifest-not-pass", False, run())

    # closure tamper: command sha / object sha / .d bytes / dep map
    reset()
    clo_p = fixture / "closure.json"
    mutate_json(clo_p, lambda d: d["units"][UNIT].__setitem__(
        "command_sha256", "f" * 64))
    expect("closure-command-sha-tamper", False, run())

    reset()
    mutate_json(clo_p, lambda d: d["units"][UNIT].__setitem__(
        "object_sha256", "0" * 64))
    expect("closure-object-sha-tamper", False, run())

    reset()
    dfile = ev / (UNIT + ".d")
    dfile.write_text(dfile.read_text() + " \n")
    expect("closure-dotd-bytes-drift", False, run())

    reset()
    def drift_after(d):
        key = next(iter(d["units"][UNIT]["after"]))
        d["units"][UNIT]["after"][key] = "0" * 64
    mutate_json(clo_p, drift_after)
    expect("closure-after-map-drift", False, run())

    # wrong binding: kernel dir is not the closure evidence dir
    reset()
    expect("kernel-dir-wrong-binding", False,
           run({"--kernel": str(a.kernel)}))

    # objects json claims applied
    reset()
    mutate_json(fixture_objects, lambda d: d.__setitem__("applied", True))
    expect("objects-claims-applied", False, run())

    # builder bytes drift vs recorded source_sha256
    reset()
    fixture_builder.write_text(fixture_builder.read_text() + "#x\n")
    expect("builder-bytes-drift", False, run())

    # files.arm copy already contains the patch line
    reset()
    fixture_files_arm.write_text(
        fixture_files_arm.read_text() +
        "iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/"
        "i9100_cm3663_bus.c standard\n")
    expect("files-arm-already-applied", False, run())

    # symlink escape: frozen path resolves outside project root
    reset()
    link = fixture / "frozen-final-link.o"
    os.symlink("/etc/hostname", link)
    mutate_json(snap_p,
                lambda d: d["inputs"][3].__setitem__("frozen", str(link)))
    expect("frozen-input-symlink-escape", False, run())

    # model manifest sources drift
    reset()
    mo_man = mo / "manifest.json"
    mutate_json(mo_man,
                lambda d: d["sources"].__setitem__(UNIT, "0" * 64))
    expect("model-source-drift", False, run())

    # --- the six R081 misses, codex labels preserved ---------------
    reset()
    def drop_before(d):
        key = next(k for k in d["units"][UNIT]["before"]
                   if k.endswith("/" + UNIT))
        del d["units"][UNIT]["before"][key]
    mutate_json(clo_p, drop_before)
    expect("missing-before-source", False, run())

    reset()
    mutate_json(clo_p, lambda d: d.__setitem__(
        "linked_kernel_sha256", "0" * 64))
    expect("closure-kernel-sha-unbound", False, run())

    reset()
    mutate_json(fixture_objects, lambda d: d["new_objects"].__setitem__(
        0, "iokit/i9100_cm3663_bus.o"))
    expect("duplicate-inventory-same-count", False, run())

    reset()
    (mo / "models").write_bytes(b"X")
    expect("model-binary-wrong-byte", False, run())

    reset()
    (mo / "model-tests.log").write_text(
        "NOT OK: ERROR failed assertions\n")
    expect("model-log-contains-NOT-OK", False, run())

    reset()
    mutate_json(man_p, lambda d: d.__setitem__("hardware_tested", True))
    expect("kernel-hardware-not-offline", False, run())

    # receipt-side forgeries around real bytes
    reset()
    rec_p = mo / "receipt.json"
    mutate_json(rec_p, lambda d: d.__setitem__("binary_sha256", "0" * 64))
    expect("receipt-binary-sha-forged", False, run())

    reset()
    (mo / "model-tests.log").write_text(
        "NOT OK: ERROR failed assertions\n")
    forged = hashlib.sha256(
        (mo / "model-tests.log").read_bytes()).hexdigest()
    mutate_json(rec_p, lambda d: d.__setitem__("log_sha256", forged))
    expect("receipt-log-sha-forged", False, run())

    # R091 pair: group-less log and a retained slot drifting from base
    reset()
    (mo / "model-tests.log").write_text("i9100_cm3663_bus_test OK\n")
    forged = hashlib.sha256(
        (mo / "model-tests.log").read_bytes()).hexdigest()
    mutate_json(rec_p, lambda d: d.__setitem__("log_sha256", forged))
    expect("model-log-no-pass-groups", False, run())

    reset()
    snap = jload(snap_p)
    slot = snap["inputs"][0]
    victim = fixture / Path(slot["frozen"]).name
    blob = bytearray(rel(slot["frozen"]).read_bytes())
    blob[0] ^= 0xFF
    victim.write_bytes(bytes(blob))
    slot["frozen"] = str(victim)
    slot["sha256"] = hashlib.sha256(bytes(blob)).hexdigest()
    slot["bytes"] = len(blob)
    snap_p.write_text(json.dumps(snap))
    expect("retained-input-drift-vs-base", False, run())

    out = fixture / "delivery-test-results.json"
    out.write_text(json.dumps(
        {"round": a.round, "fixture": str(fixture), "cases": results,
         "pass": sum(1 for r in results if r["verdict"]),
         "count": len(results)}, indent=2) + "\n")
    bad = [r["case"] for r in results if not r["verdict"]]
    print("RESULTS", out)
    if bad:
        print("FAILED cases:", bad)
        raise SystemExit(1)
    print("delivery negative-fixture PASS (%d cases)" % len(results))


if __name__ == "__main__":
    main()
