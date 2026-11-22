#!/usr/bin/env python3
"""Audit retained HSIC/shared-PHY models, ARM objects, complete link and unapplied CDC integration."""
import argparse
import ast
import hashlib
import json
import re
from pathlib import Path
from i9100_offline_build import Evidence, REPO, ROOT, PLATFORM
from i9100_link_snapshot import verify


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def retained(folder):
    folder = folder.resolve()
    if not folder.is_relative_to(REPO / "out"):
        raise RuntimeError("Evidence escaped retained XNU out")
    manifest = json.loads((folder / "manifest.json").read_text())
    if manifest.get("result") != "PASS" or manifest.get("hardware_tested") is not False:
        raise RuntimeError("Require actual successful offline evidence")
    for name, expected in manifest.get("sources", {}).items():
        if sha(PLATFORM / name) != expected:
            raise RuntimeError("Evidence source drift: " + name)
    for name, expected in manifest.get("companion_headers", {}).items():
        if sha(PLATFORM / name) != expected:
            raise RuntimeError("Compiled companion ABI changed: " + name)
    if manifest.get("cross_compiled"):
        for item in json.loads((folder / "compile-commands.json").read_text()):
            source = ROOT / item["source_file"]
            if sha(source) != item["source_sha256"]:
                raise RuntimeError("ARM source changed")
            if item["module_header"] and sha(ROOT / item["module_header"]) != item["module_header_sha256"]:
                raise RuntimeError("ARM module header changed")
            if not (ROOT / item["object"]).is_file():
                raise RuntimeError("ARM object missing")
    return folder, manifest


def object_name(path):
    return re.sub(r"^(?:[0-9]{4}-)+", "", Path(path).name)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--model", action="append", type=Path, required=True,
                   help="Retained HSIC or shared-PHY model evidence directory")
    p.add_argument("--kernel", type=Path, required=True)
    p.add_argument("--patch-check", type=Path, required=True)
    a = p.parse_args()
    e = Evidence("hsic-delivery")
    e.wait_idle_seconds = 60
    models = {}
    for supplied in a.model:
        folder, m = retained(supplied)
        found = False
        for key, hash_key in (("models", "models_sha256"), ("native_model", "native_model_sha256")):
            if m.get(key):
                found = True
                if sha(REPO / "port-tests" / m[key]) != m[hash_key]:
                    raise RuntimeError("Model code changed")
        if not found:
            raise RuntimeError("Not a model proof")
        for name, expected in m.get("facade_headers", {}).items():
            if sha(REPO / "port-tests/offline-native-sdk" / name) != expected:
                raise RuntimeError("Host facade changed")
        for name, expected in m.get("nested_fixtures", {}).items():
            if sha(REPO / "port-tests" / name) != expected:
                raise RuntimeError("Nested model fixture changed")
        # CDC recovery .inc bodies are compiled/executed inside the shared-PHY
        # suites; pin every recorded fixture hash to the current copy.
        for name, expected in m.get("cdc_integration_fixtures", {}).items():
            if sha(REPO / "port-tests" / name) != expected:
                raise RuntimeError("CDC integration fixture changed: " + name)
        if m.get("native_model_artifact_sha256") and sha(ROOT / m["native_model_artifact"]) != m["native_model_artifact_sha256"]:
            raise RuntimeError("Retained native model binary changed")
        if m.get("model_artifact_sha256") and sha(folder / "models") != m["model_artifact_sha256"]:
            raise RuntimeError("Retained model executable changed")
        models[str(folder.relative_to(ROOT))] = sha(folder / "manifest.json")
    kernel_folder, kernel = retained(a.kernel)
    if not kernel.get("complete_kernel_link") or sha(kernel_folder / "mach_kernel.sys") != kernel["linked_kernel_sha256"]:
        raise RuntimeError("Complete kernel changed")
    for name in kernel["frozen_input_manifests"]:
        verify(ROOT / name)
    inputs = (kernel_folder / "link.filelist").read_text().splitlines()
    groups = {}
    for node in ast.parse((REPO / "port-tests/check_i9100_peripheral_all.py").read_text()).body:
        if isinstance(node, ast.Assign) and isinstance(node.targets[0], ast.Name) and node.targets[0].id in ("C_SOURCES", "CPP_SOURCES"):
            groups[node.targets[0].id] = ast.literal_eval(node.value)
    names = groups["C_SOURCES"] + groups["CPP_SOURCES"]
    if len(names) != len(set(names)) or kernel["new_objects"] != len(names) or kernel["reference_objects"] + kernel["new_objects"] != len(inputs):
        raise RuntimeError("Full peripheral inventory mismatch")
    for name in names:
        kind = ".cpo" if name.endswith(".cpp") else ".o"
        suffixes = (name + kind, Path(name).stem + kind)
        if sum(object_name(path) in suffixes for path in inputs) != 1:
            raise RuntimeError("Complete link object missing or duplicate: " + name)
    # Match every delivered HSIC/PHY byte to a current source compile, then
    # compare that exact object with the final frozen input.
    compile_items = []
    cursor = kernel_folder
    seen = set()
    needed = {name for name in names if name.startswith(("i9100_hsic_", "i9100_usb_phy_"))}
    for _ in range(32):
        if cursor in seen:
            raise RuntimeError("Cyclic complete reference")
        seen.add(cursor)
        compile_items += json.loads((cursor / "compile-commands.json").read_text())
        if needed.issubset({x["source"] for x in compile_items}):
            break
        record = json.loads((cursor / "manifest.json").read_text())
        if not record.get("base"):
            break
        cursor = (ROOT / record["base"]).resolve()
        if not cursor.is_relative_to(REPO / "out"):
            raise RuntimeError("Full reference escaped project out")
    else:
        raise RuntimeError("Incomplete reference ancestry")
    for name in sorted(needed):
        candidates = [x for x in compile_items if x["source"] == name]
        if not candidates:
            raise RuntimeError("HSIC/PHY compile proof missing: " + name)
        chosen = candidates[0]
        if sha(PLATFORM / name) != chosen["source_sha256"]:
            raise RuntimeError("Current HSIC/PHY code was not linked: " + name)
        if chosen["module_header"] and sha(ROOT / chosen["module_header"]) != chosen["module_header_sha256"]:
            raise RuntimeError("Current HSIC/PHY header was not compiled")
        kind = ".cpo" if name.endswith(".cpp") else ".o"
        matching = [path for path in inputs if object_name(path) in (name + kind, Path(name).stem + kind)]
        if len(matching) != 1 or sha(matching[0]) != sha(ROOT / chosen["object"]):
            raise RuntimeError("Frozen HSIC/PHY input differs from actual compiled object")
    # The opt-in CDC recovery patch stays unapplied; every recorded pin must
    # still describe the current source copies.
    record = json.loads((REPO / "port-tests/i9100_hsic_shared_integration.json").read_text())
    if record.get("applied") or record.get("hardware_enabled"):
        raise RuntimeError("CDC integration silently became production")
    if sha(REPO / "port-tests/i9100_hsic_shared_integration.patch") != record["patch_sha256"]:
        raise RuntimeError("CDC integration patch drift")
    for name, expected in {**record["sources"], **record["companions"]}.items():
        if sha(REPO / name) != expected:
            raise RuntimeError("CDC integration source pin drift: " + name)
    patch_folder, joint = retained(a.patch_check)
    for name, expected in joint["live_source_sha256"].items():
        if sha(REPO / name) != expected:
            raise RuntimeError("Live platform changed after patch check")
    for name, expected in joint["integration_patch_sha256"].items():
        if sha(REPO / name) != expected:
            raise RuntimeError("Unapplied XNU patch drift")
    if joint["object_count"] != len(names) or joint["live_tree_modified"]:
        raise RuntimeError("Bad joint-copy integration")
    source = ROOT / "uniloader-S2I9100/scripts/i9100/prepare-automation.py"
    patch = ROOT / "uniloader-S2I9100/scripts/i9100/peripheral-offline-objects-integration.patch"
    record = json.loads(patch.with_suffix(".json").read_text())
    objects = ["iokit/" + Path(n).stem + (".cpo" if n.endswith(".cpp") else ".o") for n in names]
    if sha(source) != record["source_sha256"] or sha(patch) != record["patch_sha256"] or record["new_objects"] != objects or record["applied"]:
        raise RuntimeError("Current loader patch is stale or applied")
    loader = ROOT / "uniloader-S2I9100"
    tree = loader / "out" / e.out.name / "builder-copy"
    target = tree / "scripts/i9100/prepare-automation.py"
    target.parent.mkdir(parents=True)
    target.write_bytes(source.read_bytes())
    e.run(["git", "apply", "--check", str(patch)], "loader-live-apply-check", cwd=loader)
    e.run(["git", "apply", "--directory=" + str(tree.relative_to(loader)), str(patch)], "loader-copy-apply", cwd=loader)
    lists = [ast.literal_eval(n.value) for n in ast.walk(ast.parse(target.read_text())) if isinstance(n, ast.Assign)
             and any(isinstance(t, ast.Name) and t.id == "peripheral_objects" for t in n.targets)]
    if lists != [objects] or sha(source) != record["source_sha256"]:
        raise RuntimeError("Patched builder inventory mismatch or live drift")
    e.result.update(model_proofs=models,
                    validated_kernel=dict(path=str(kernel_folder.relative_to(ROOT)), bytes=(kernel_folder / "mach_kernel.sys").stat().st_size,
                                          sha256=kernel["linked_kernel_sha256"], objects=len(inputs), peripherals=len(names)),
                    cdc_integration_patch_sha256=sha(REPO / "port-tests/i9100_hsic_shared_integration.patch"),
                    joint_patch_proof_sha256=sha(patch_folder / "manifest.json"),
                    loader_source_sha256=record["source_sha256"], loader_patch_sha256=record["patch_sha256"],
                    live_builder_modified=False)
    e.finish([], "Current HSIC/shared-PHY cores/native/ARM objects, frozen full kernel, unapplied opt-in CDC recovery integration; no hardware")


if __name__ == "__main__":
    main()
