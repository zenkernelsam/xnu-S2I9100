#!/usr/bin/env python3
"""R143 root-discovery forensic model checker.

The checker validates the complete frozen input closure before creating the
requested unique output directory.  It then copies every frozen input into that
directory, reapplies the real storage patch in a fresh no-.git tree, reextracts
all compiled slices with explicit frozen boundary rules, builds exactly six
TUs, independently parses every raw .d file, links exactly those six objects,
and runs the 19 scenarios as independent strict-pass processes.  It is a
host-only model check: not ARM, not a kernel link, not rootwait/PE validation.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path, PurePosixPath

INPUT_CLOSURE_SHA256 = "4e01c18cab88377ed8bdfbdc11315347ec273493431ceb2ca7ba41841f937205"
MODEL_SHA256 = "696dd281f00191ffc31f98d3771f5e9fcb04332f0509ce2688949ee7974410f6"
TEST_SHA256 = "83e38c169c8d29988a58c4a8b634492dc0f897d5daa13d4c7aa2adb050110943"

PROJECT_ROOT = Path('/root/i9100d')
ROUND_REL = '_relay/rounds/R143'
ROUND = PROJECT_ROOT / ROUND_REL
CHECK_OUTPUT_PARENT = ROUND / 'check-output'
COUNTEREXAMPLE_PARENT = ROUND / 'counterexamples'
STAGE_KEY = ROUND_REL + '/stage'
EXTRACTION_RULES_KEY = STAGE_KEY + '/extraction-rules.json'
BUILD_SPEC_KEY = STAGE_KEY + '/build-spec.json'

SCENARIOS = [
 "internal-system-first","internal-data-first","internal-long-wait-no-reset",
 "internal-invalidate-reselect","repeat-rootfind-balanced","iomalloc-failure-nomemory",
 "nonemmc-bsdname-control","generic-hfs-control",
 "panic-withdrawn-before-pin","matching-alloc-failure-panic"
]
NORMAL_SCENARIOS = SCENARIOS[:8]
FATAL_SCENARIOS = {
 "panic-withdrawn-before-pin": "panic: i9100 internal volume pair withdrawn before root selection\n",
 "matching-alloc-failure-panic": "panic: i9100 root matching allocation failed\n",
}
EXPECTED_ROLES = ['bsdfixture','runtime','bsdclient','provider','test','alias','rootfind']
AP = 'xnu-S2I9100/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
REQUIRED_PRODUCTION_HEADERS = [
'i9100_emmc_native.h','i9100_emmc_writer.h','i9100_emmc.h','i9100_emmc_layout.h',
'i9100_emmc_host.h','i9100_peripheral_native.h','i9100_peripheral_board.h',
'i9100_gpio_broker.h','i9100_clock_gates.h','i9100_peripheral_io.h','i9100_i2c_gpio.h',
'i9100_irq_registry.h','i9100_irq_cascade.h','i9100_uart_bluetooth.h','i9100_bluetooth_h4.h',
'i9100_bcm_f2.h','i9100_sdio.h','i9100_bcm4330.h','i9100_emmc_sdr.h','i9100_emmc_idmac.h',
'i9100_dma_guard.h','i9100_emmc_worker.h']

class CheckFail(Exception):
    pass

def sha_bytes(data):
    return hashlib.sha256(data).hexdigest()

def sha_file(p):
    return sha_bytes(open(p, 'rb').read())

def write_bytes(p, data):
    p.parent.mkdir(parents=True, exist_ok=True)
    open(p, 'wb').write(data)

def write_text(p, text):
    p.parent.mkdir(parents=True, exist_ok=True)
    open(p, 'w', encoding='utf-8', newline='\n').write(text)

def no_duplicates_object(pairs):
    out = {}
    for k, v in pairs:
        if k in out:
            raise ValueError('duplicate-json-key:' + str(k))
        out[k] = v
    return out

def json_loads_no_dupes(data):
    return json.loads(data, object_pairs_hook=no_duplicates_object)

def relkey(key):
    if not isinstance(key, str) or not key:
        raise CheckFail('closure-key-invalid-type')
    if '\\' in key or key.startswith('/') or key.startswith('~'):
        raise CheckFail('closure-key-escape:' + key)
    parts = PurePosixPath(key).parts
    if not parts or any(x in ('', '.', '..') for x in parts):
        raise CheckFail('closure-key-escape:' + key)
    return PurePosixPath(key)

def is_within(path, root):
    try:
        path.relative_to(root)
        return True
    except ValueError:
        return False

def validate_existing_input_path(root, key):
    keyp = relkey(key)
    logical = root / Path(*keyp.parts)
    if not logical.exists():
        raise CheckFail('input-missing:' + key)
    if not logical.is_file():
        raise CheckFail('input-not-file:' + key)
    real_root = root.resolve()
    real = logical.resolve()
    if not is_within(real, real_root):
        raise CheckFail('input-symlink-escape:' + key)
    mapped = real.relative_to(real_root).as_posix()
    if mapped != key:
        raise CheckFail('input-key-root-mismatch:' + key + '->' + mapped)
    return logical, real

def validate_outroot(value):
    if not value:
        raise CheckFail('outroot-required')
    p = Path(value)
    if not p.is_absolute():
        raise CheckFail('badoutroot:not-absolute')
    # Do not resolve a nonexistent leaf through a symlink; compare normalized
    # lexical parent first, then require the existing parent itself is real.
    norm = Path(os.path.abspath(str(p)))
    if norm.parent != CHECK_OUTPUT_PARENT:
        raise CheckFail('badoutroot:outside-R143-check-output')
    if norm.exists() or norm.is_symlink():
        raise CheckFail('badoutroot:already-exists')
    if not CHECK_OUTPUT_PARENT.exists():
        raise CheckFail('badoutroot:parent-missing')
    if not CHECK_OUTPUT_PARENT.is_dir() or CHECK_OUTPUT_PARENT.is_symlink():
        raise CheckFail('badoutroot:parent-not-real-directory')
    return norm

def validate_fixture_root(value):
    if value is None:
        return None
    p = Path(value)
    if not p.is_absolute():
        raise CheckFail('fixture-root:not-absolute')
    norm = Path(os.path.abspath(str(p)))
    if not is_within(norm, COUNTEREXAMPLE_PARENT):
        raise CheckFail('fixture-root:outside-counterexamples')
    if not norm.exists() or not norm.is_dir() or norm.is_symlink():
        raise CheckFail('fixture-root:not-real-directory')
    real_parent = COUNTEREXAMPLE_PARENT.resolve()
    real_norm = norm.resolve()
    if not is_within(real_norm, real_parent):
        raise CheckFail('fixture-root:symlink-escape')
    return norm

def validate_environment():
    bad = []
    interesting = {}
    for name in ['ASAN_OPTIONS','LSAN_OPTIONS','UBSAN_OPTIONS']:
        value = os.environ.get(name, '')
        interesting[name] = value
        low = value.lower()
        if 'detect_leaks=0' in low or 'suppression' in low:
            bad.append(name)
    if bad:
        raise CheckFail('sanitizer-environment-weakened:' + ','.join(bad))
    return interesting

def validate_closure_and_inputs(input_root, closure_bytes):
    try:
        closure = json_loads_no_dupes(closure_bytes.decode('utf-8'))
    except Exception as e:
        raise CheckFail('input-closure-json-invalid:' + str(e))
    if closure.get('round') != 'R143':
        raise CheckFail('input-closure-wrong-round')
    files = closure.get('files')
    pairs = closure.get('pairs')
    if not isinstance(files, dict) or not files:
        raise CheckFail('input-closure-files-missing')
    if not isinstance(pairs, list) or not pairs:
        raise CheckFail('input-closure-pairs-missing')
    seen_real = {}
    records = {}
    for key, rec in files.items():
        keyp = relkey(key)
        if str(keyp) != key:
            raise CheckFail('closure-key-not-normalized:' + key)
        if not isinstance(rec, dict):
            raise CheckFail('closure-record-invalid:' + key)
        logical, real = validate_existing_input_path(input_root, key)
        rs = str(real)
        if rs in seen_real and seen_real[rs] != key:
            raise CheckFail('input-duplicate-realpath:' + key + ':' + seen_real[rs])
        seen_real[rs] = key
        try:
            size = logical.stat().st_size
            got = sha_file(logical)
        except OSError as e:
            raise CheckFail('input-io-error:' + key + ':' + str(e))
        if size != rec.get('bytes'):
            raise CheckFail('input-size-drift:' + key)
        if got != rec.get('sha256'):
            raise CheckFail('input-drift:' + key)
        records[key] = {'sha256': got, 'bytes': size, 'role': rec.get('role'), 'realpath': rs}
    for pair in pairs:
        if not isinstance(pair, dict):
            raise CheckFail('closure-pair-invalid')
        c = pair.get('canonical'); s = pair.get('staged')
        if c not in files or s not in files:
            raise CheckFail('closure-pair-key-missing')
        if files[c]['sha256'] != files[s]['sha256']:
            raise CheckFail('staged-source-differs:' + s)
        if pair.get('sha256') != files[c]['sha256'] or pair.get('byte_equal') is not True:
            raise CheckFail('closure-pair-metadata-mismatch:' + s)
    model_key = 'xnu-S2I9100/port-tests/i9100_emmc_rootfind_model.h'
    test_key = 'xnu-S2I9100/port-tests/i9100_emmc_rootfind_test.cpp'
    if files.get(model_key, {}).get('sha256') != MODEL_SHA256:
        raise CheckFail('model-sha-not-frozen')
    if files.get(test_key, {}).get('sha256') != TEST_SHA256:
        raise CheckFail('test-sha-not-frozen')
    for required in [BUILD_SPEC_KEY, EXTRACTION_RULES_KEY]:
        if required not in files:
            raise CheckFail('required-rule-input-missing:' + required)
    return closure, records

def validate_build_spec(spec):
    if not isinstance(spec, dict) or spec.get('round') != 'R143':
        raise CheckFail('build-spec-invalid-round')
    tus = spec.get('tus')
    if not isinstance(tus, list) or len(tus) != 7:
        raise CheckFail('build-spec-not-exactly-seven-tus')
    roles = [t.get('role') for t in tus if isinstance(t, dict)]
    if roles != EXPECTED_ROLES or len(set(roles)) != 7:
        raise CheckFail('build-spec-role-mismatch')
    flags = spec.get('flags')
    if not isinstance(flags, list):
        raise CheckFail('build-spec-flags-missing')
    for flag in ['-O1','-Wall','-Wextra','-fsanitize=address,undefined','-fno-omit-frame-pointer','-std=c++14','-MMD']:
        if flag not in flags:
            raise CheckFail('build-spec-flag-missing:' + flag)
    if '-w' in flags:
        raise CheckFail('build-spec-warning-blanket')
    link = spec.get('link')
    if not isinstance(link, dict) or link.get('expected_object_roles') != EXPECTED_ROLES:
        raise CheckFail('build-spec-link-role-mismatch')
    seen_objects = set()
    for t in tus:
        for field in ['role','source','object','depfile','include_dirs','defines']:
            if field not in t:
                raise CheckFail('build-spec-tu-field-missing:' + str(t.get('role')) + ':' + field)
        relkey(t['source'])
        if PurePosixPath(t['object']).is_absolute() or '..' in PurePosixPath(t['object']).parts:
            raise CheckFail('build-spec-object-escape:' + t['role'])
        if PurePosixPath(t['depfile']).is_absolute() or '..' in PurePosixPath(t['depfile']).parts:
            raise CheckFail('build-spec-depfile-escape:' + t['role'])
        if t['object'] in seen_objects:
            raise CheckFail('build-spec-duplicate-object:' + t['object'])
        seen_objects.add(t['object'])
        if not isinstance(t['include_dirs'], list) or not t['include_dirs']:
            raise CheckFail('build-spec-include-dirs-invalid:' + t['role'])
        for inc in t['include_dirs']:
            relkey(inc)
        if not isinstance(t['defines'], list):
            raise CheckFail('build-spec-defines-invalid:' + t['role'])
    return spec

def validate_extraction_rules(rules):
    if not isinstance(rules, dict) or rules.get('round') != 'R143':
        raise CheckFail('extraction-rules-invalid-round')
    if 'bsdclient' not in rules or 'provider' not in rules or 'rootfind' not in rules:
        raise CheckFail('extraction-rules-section-missing')
    b = rules['bsdclient']; p = rules['provider']
    for k in ['decl_start','decl_globals','client_order','tables_start','tables_end_after','globals_impl_regex','consts_start','consts_end','header_class_start','initfree','minorslot_start']:
        if k not in b:
            raise CheckFail('extraction-rules-bsdclient-missing:' + k)
    for k in ['slice','initfree']:
        if k not in p:
            raise CheckFail('extraction-rules-provider-missing:' + k)
    rf = rules['rootfind']
    for k in ['bsd_helpers_start','bsd_helpers_end','root_start','root_end','ioservice_markers']:
        if k not in rf:
            raise CheckFail('extraction-rules-rootfind-missing:' + k)
    if not isinstance(rf['ioservice_markers'], list) or len(rf['ioservice_markers']) != 4:
        raise CheckFail('extraction-rules-rootfind-markers-invalid')
    return rules

def copy_frozen_inputs(input_root, closure, outroot):
    frozen_root = outroot / 'input-tree'
    copied = {}
    for key in sorted(closure['files']):
        src = input_root / key
        dst = frozen_root / key
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
        ssha = sha_file(src); dsha = sha_file(dst)
        if ssha != dsha:
            raise CheckFail('frozen-input-copy-mismatch:' + key)
        copied[key] = {'sha256': dsha, 'bytes': dst.stat().st_size}
    return frozen_root, copied

def grab(lines, sig):
    a = next(i for i, l in enumerate(lines) if l.startswith(sig))
    depth = 0
    for k in range(a, len(lines)):
        depth += lines[k].count('{') - lines[k].count('}')
        if k > a and depth == 0 and '{' in ''.join(lines[a:k+1]):
            return ''.join(lines[a:k+1]), a+1, k+1
    raise KeyError(sig)

def extract_bsdclient(patched, hdr, rules):
    lines = open(patched, encoding='utf-8').read().splitlines(keepends=True)
    br = rules['bsdclient']
    def find(sig):
        for i, l in enumerate(lines):
            if l.startswith(sig):
                return i
        raise KeyError(sig)
    d0 = next(i for i, l in enumerate(lines) if l.startswith(br['decl_start']))
    d1 = next(i for i, l in enumerate(lines) if l.startswith(br['decl_globals']))
    decl = ''.join(lines[d0:d1+1])
    order = list(br['client_order'])
    if len(order) < 2:
        raise CheckFail('extraction-rules-client-order-too-short')
    body = []
    for a, b in zip(order, order[1:]):
        aa = find(a); bb = find(b)
        body.append(''.join(lines[aa:bb]))
    t0 = find(br['tables_start'])
    g0 = find(br['tables_end_after'])
    depth = 0; done = None
    for k in range(g0, len(lines)):
        depth += lines[k].count('{') - lines[k].count('}')
        if k > g0 and depth == 0 and '{' in ''.join(lines[g0:k+1]):
            done = k+1; break
    if done is None:
        raise CheckFail('extraction-tables-boundary-missing')
    tables = ''.join(lines[t0:done])
    rgx = re.compile(br['globals_impl_regex'])
    gcand = [i for i, l in enumerate(lines) if rgx.match(l)]
    if not gcand:
        raise CheckFail('extraction-globals-boundary-missing')
    gstart = min(gcand); gend = max(gcand)
    depth = 0; gendfull = None
    for k in range(gend, len(lines)):
        depth += lines[k].count('{') - lines[k].count('}')
        if depth == 0 and '{' in ''.join(lines[gend:k+1]):
            gendfull = k+1; break
    if gendfull is None:
        raise CheckFail('extraction-globals-end-missing')
    globimpl = ''.join(lines[gstart:gendfull])
    slice_text = decl + '\n' + '\n'.join(body) + '\n' + globimpl + '\n' + tables
    c0 = next(i for i, l in enumerate(lines) if l.startswith(br['consts_start']))
    c1 = next(i for i, l in enumerate(lines) if l.startswith(br['consts_end']))
    consts = ''.join(lines[c0:c1+1])
    hlines = open(hdr, encoding='utf-8').read().splitlines(keepends=True)
    h0 = next(i for i, l in enumerate(hlines) if l.startswith(br['header_class_start']))
    depth = 0; hend = None
    for k in range(h0, len(hlines)):
        depth += hlines[k].count('{') - hlines[k].count('}')
        if depth == 0 and hlines[k].strip().startswith('};'):
            hend = k+1; break
    if hend is None:
        raise CheckFail('extraction-classdecl-end-missing')
    cls = ''.join(hlines[h0:hend])
    initfree = []
    for sig in br['initfree']:
        initfree.append((sig,) + grab(lines, sig))
    initfree_text = '\n'.join(t for _, t, _, _ in initfree)
    ms0 = slice_text.index(br['minorslot_start'])
    ms1 = slice_text.index('};', ms0) + 3
    minorslot = slice_text[ms0:ms1]
    outputs = {
        'bsdclient-slice.inc': slice_text,
        'bsdclient-consts.inc': consts,
        'bsdclient-classdecl.inc': cls,
        'bsdclient-initfree.inc': initfree_text,
        'minorslot-decl.inc': minorslot,
    }
    boundaries = {
        'decl_lines': [d0+1, d1+1], 'consts_lines': [c0+1, c1+1],
        'classdecl_header_lines': [h0+1, hend], 'tables_lines': [t0+1, done],
        'globals_lines': [gstart+1, gendfull],
        'initfree': {s.split('::')[1].split('(')[0]: [a, b] for s, t, a, b in initfree},
    }
    return outputs, boundaries

def extract_provider(provider_src, rules):
    lines = open(provider_src, encoding='utf-8').read().splitlines(keepends=True)
    pr = rules['provider']
    funcs = []
    for sig in pr['slice']:
        funcs.append((sig,) + grab(lines, sig))
    initfree = []
    for sig in pr['initfree']:
        initfree.append((sig,) + grab(lines, sig))
    return {
        'provider-slice.inc': '\n'.join(t for _, t, _, _ in funcs),
        'provider-initfree.inc': '\n'.join(t for _, t, _, _ in initfree),
    }, {
        'validateMedia_lines': [funcs[0][2], funcs[0][3]],
        'sealData_lines': [funcs[1][2], funcs[1][3]],
        'init_lines': [initfree[0][2], initfree[0][3]],
        'free_lines': [initfree[1][2], initfree[1][3]],
    }

def extract_braced_function(src, marker):
    i = src.index(marker)
    j = src.index('{', i)
    depth = 0
    k = j
    in_s = False
    in_c = False
    esc = False
    while k < len(src):
        ch = src[k]
        if in_s:
            if esc:
                esc = False
            elif ch == chr(92):
                esc = True
            elif ch == in_s:
                in_s = False
        elif in_c:
            if in_c == '//' and ch == '\n':
                in_c = False
            elif in_c == '/*' and src[k-1:k+1] == '*/':
                in_c = False
        else:
            if ch in ('"', "'"):
                in_s = ch
            elif src.startswith('//', k):
                in_c = '//'
            elif src.startswith('/*', k):
                in_c = '/*'
            elif ch == '{':
                depth += 1
            elif ch == '}':
                depth -= 1
                if depth == 0:
                    return src[i:k+1] + '\n'
        k += 1
    raise CheckFail('rootfind-extraction-unclosed:' + marker)


def extract_rootfind(patched_bsdinit, ioservice_src, rules):
    text = open(patched_bsdinit, encoding='utf-8').read()
    svc = open(ioservice_src, encoding='utf-8').read()
    rf = rules['rootfind']
    try:
        hstart = text.index(rf['bsd_helpers_start'])
        hend = text.index(rf['bsd_helpers_end'], hstart)
        rstart = text.index(rf['root_start'])
        rend = text.index(rf['root_end'], rstart)
    except ValueError as e:
        raise CheckFail('rootfind-extraction-boundary-missing:' + str(e))
    helpers = text[hstart:hend]
    root = text[rstart:rend]
    parts = []
    try:
        for marker in rf['ioservice_markers']:
            parts.append(extract_braced_function(svc, marker))
    except ValueError as e:
        raise CheckFail('ioservice-matching-boundary-missing:' + str(e))
    lineofs = {
        'bsd_helper_lines': [text[:hstart].count('\n') + 1, text[:hend].count('\n') + 1],
        'rootfind_lines': [text[:rstart].count('\n') + 1, text[:rend].count('\n') + 1],
    }
    return {
        'bsdmatch-helpers.inc': helpers,
        'rootfind-slice.inc': root,
        'ioservice-matching.inc': '\n'.join(parts),
    }, lineofs


def parse_depfile_bytes(data):
    text = data.decode('utf-8', errors='strict')
    text = text.replace('\\\n', ' ')
    if ':' not in text:
        raise CheckFail('depfile-target-missing')
    deps = text.split(':', 1)[1]
    out = []
    cur = ''
    esc = False
    for ch in deps:
        if esc:
            cur += ch
            esc = False
        elif ch == '\\':
            esc = True
        elif ch.isspace():
            if cur:
                out.append(cur)
                cur = ''
        else:
            cur += ch
    if esc:
        raise CheckFail('depfile-trailing-escape')
    if cur:
        out.append(cur)
    return out

def normalize_dep(token, cwd, frozen_root, closure):
    if not token:
        raise CheckFail('dependency-empty-token')
    p = Path(token)
    if not p.is_absolute():
        p = cwd / p
    logical = Path(os.path.abspath(str(p)))
    if not logical.exists():
        raise CheckFail('dependency-missing:' + token)
    if not logical.is_file():
        raise CheckFail('dependency-not-file:' + token)
    real = logical.resolve()
    rootreal = frozen_root.resolve()
    if not is_within(real, rootreal):
        raise CheckFail('dependency-outside-frozen-input-tree:' + token)
    key = real.relative_to(rootreal).as_posix()
    if not key.startswith(STAGE_KEY + '/'):
        raise CheckFail('dependency-not-r142-staged-copy:' + key)
    rec = closure['files'].get(key)
    if rec is None:
        raise CheckFail('dependency-not-in-input-closure:' + key)
    if logical.stat().st_size != rec['bytes']:
        raise CheckFail('dependency-size-drift:' + key)
    got = sha_file(real)
    if got != rec['sha256']:
        raise CheckFail('dependency-sha-drift:' + key)
    return key, {'sha256': got, 'bytes': rec['bytes']}

def load_json_file_no_dupes(path):
    return json_loads_no_dupes(open(path, 'rb').read().decode('utf-8'))

def run_and_log(argv, cwd, stdout_path, stderr_path):
    r = subprocess.run(argv, cwd=cwd, capture_output=True)
    write_bytes(stdout_path, r.stdout)
    write_bytes(stderr_path, r.stderr)
    return r, {
        'argv': [str(x) for x in argv], 'cwd': str(cwd), 'rc': r.returncode,
        'stdout_sha256': sha_bytes(r.stdout), 'stdout_bytes': len(r.stdout),
        'stderr_sha256': sha_bytes(r.stderr), 'stderr_bytes': len(r.stderr),
        'stdout_log': str(stdout_path), 'stderr_log': str(stderr_path),
    }

def perform_check(evidence, frozen_root, closure, build_spec, extraction_rules, outroot):
    # Fresh no-.git patch application.  Full raw streams are preserved in the
    # unique output tree, as are the patched outputs themselves.
    fresh = outroot / 'fresh-src'
    (fresh / 'iokit/Kernel/Storage').mkdir(parents=True, exist_ok=True)
    (fresh / 'iokit/bsddev').mkdir(parents=True, exist_ok=True)
    base_client_key = 'xnu-S2I9100/iokit/Kernel/Storage/IOMediaBSDClient.cpp'
    base_bsdinit_key = 'xnu-S2I9100/iokit/bsddev/IOKitBSDInit.cpp'
    patch_key = 'xnu-S2I9100/port-tests/i9100_emmc_storage_integration.patch'
    shutil.copyfile(frozen_root / base_client_key, fresh / 'iokit/Kernel/Storage/IOMediaBSDClient.cpp')
    shutil.copyfile(frozen_root / base_bsdinit_key, fresh / 'iokit/bsddev/IOKitBSDInit.cpp')
    apply_argv = ['git', 'apply', str(frozen_root / patch_key)]
    ar, apply_rec = run_and_log(apply_argv, fresh, outroot / 'apply.stdout', outroot / 'apply.stderr')
    apply_rec.update({
        'base_IOMediaBSDClient_sha256': sha_file(frozen_root / base_client_key),
        'base_IOKitBSDInit_sha256': sha_file(frozen_root / base_bsdinit_key),
        'patch_sha256': sha_file(frozen_root / patch_key),
    })
    evidence['git_apply'] = apply_rec
    if ar.returncode != 0:
        raise CheckFail('git-apply-rc')
    patched = fresh / 'iokit/Kernel/Storage/IOMediaBSDClient.cpp'
    apply_rec['patched_IOMediaBSDClient_sha256'] = sha_file(patched)
    apply_rec['patched_IOKitBSDInit_sha256'] = sha_file(fresh / 'iokit/bsddev/IOKitBSDInit.cpp')

    bsd_outputs, bsd_bounds = extract_bsdclient(
        patched,
        frozen_root / 'xnu-S2I9100/iokit/IOKit/storage/IOMediaBSDClient.h',
        extraction_rules)
    prov_outputs, prov_bounds = extract_provider(
        frozen_root / (AP + '/IOS6I9100EMMCStorage.cpp'), extraction_rules)
    root_outputs, root_bounds = extract_rootfind(
        fresh / 'iokit/bsddev/IOKitBSDInit.cpp',
        frozen_root / 'xnu-S2I9100/iokit/Kernel/IOService.cpp',
        extraction_rules)
    fresh_out = {}
    fresh_out.update(bsd_outputs)
    fresh_out.update(prov_outputs)
    fresh_out.update(root_outputs)
    compare = {}
    for name, text in sorted(fresh_out.items()):
        encoded = text.encode('utf-8')
        write_bytes(outroot / 'fresh-extracted' / name, encoded)
        canon_key = STAGE_KEY + '/extracted/' + name
        canon = frozen_root / canon_key
        if not canon.exists():
            raise CheckFail('compiled-extraction-missing:' + name)
        canon_bytes = open(canon, 'rb').read()
        same = canon_bytes == encoded
        compare[name] = {
            'fresh_sha256': sha_bytes(encoded), 'compiled_sha256': sha_bytes(canon_bytes),
            'fresh_bytes': len(encoded), 'compiled_bytes': len(canon_bytes), 'byte_equal': same,
        }
        if not same:
            evidence['extraction'] = {'compare': compare, 'bsd_boundaries': bsd_bounds, 'provider_boundaries': prov_bounds, 'rootfind_boundaries': root_bounds}
            raise CheckFail('extraction-byte-drift:' + name)
    if set(compare) != {'bsdclient-slice.inc','bsdclient-consts.inc','bsdclient-classdecl.inc','bsdclient-initfree.inc','minorslot-decl.inc','provider-slice.inc','provider-initfree.inc','bsdmatch-helpers.inc','rootfind-slice.inc','ioservice-matching.inc'}:
        raise CheckFail('extraction-output-set-mismatch')
    evidence['extraction'] = {'compare': compare, 'bsd_boundaries': bsd_bounds, 'provider_boundaries': prov_bounds, 'rootfind_boundaries': root_bounds}

    builddir = outroot / 'build'
    builddir.mkdir(exist_ok=False)
    compile_dir = outroot / 'compile-logs'
    tus = []
    compile_failed = []
    for tu in build_spec['tus']:
        role = tu['role']
        src_key = tu['source']
        if src_key not in closure['files']:
            raise CheckFail('tu-source-not-in-closure:' + role)
        src = frozen_root / src_key
        obj = builddir / tu['object']
        argv = ['g++'] + list(build_spec['flags'])
        for define in tu['defines']:
            argv.append('-D' + define)
        for inc in tu['include_dirs']:
            if not (frozen_root / inc).is_dir():
                raise CheckFail('tu-include-root-missing:' + role + ':' + inc)
            argv.extend(['-I', str(frozen_root / inc)])
        argv.extend(['-c', str(src), '-o', str(obj)])
        r, rec = run_and_log(argv, builddir, compile_dir / (role + '.stdout'), compile_dir / (role + '.stderr'))
        rec['role'] = role
        rec['source_key'] = src_key
        rec['object'] = str(obj)
        rec['depfile'] = str(builddir / tu['depfile'])
        if r.returncode == 0:
            if not obj.exists():
                raise CheckFail('object-missing:' + role)
            rec['object_sha256'] = sha_file(obj)
            rec['object_bytes'] = obj.stat().st_size
            dep = builddir / tu['depfile']
            if not dep.exists():
                raise CheckFail('depfile-missing:' + role)
            dep_bytes = open(dep, 'rb').read()
            rec['depfile_sha256'] = sha_bytes(dep_bytes)
            rec['depfile_bytes'] = len(dep_bytes)
            try:
                tokens = parse_depfile_bytes(dep_bytes)
            except CheckFail as e:
                raise CheckFail('depfile-parse:' + role + ':' + str(e))
            deps = {}
            duplicates = 0
            for token in tokens:
                key, drec = normalize_dep(token, builddir, frozen_root, closure)
                if key in deps:
                    duplicates += 1
                deps[key] = drec
            rec['dependency_count_raw'] = len(tokens)
            rec['dependency_count_unique'] = len(deps)
            rec['dependency_duplicates_in_depfile'] = duplicates
            rec['dependencies'] = dict(sorted(deps.items()))
        else:
            compile_failed.append(role)
        tus.append(rec)
    evidence['compiles'] = tus

    # Independent readback verification: after compilation is complete, reread
    # every raw object/.d/log artifact from disk and compare it with the
    # execution record.  Dependency parsing here does not filter by extension;
    # every token must normalize into the frozen input tree and closure.
    verification = []
    for spec, rec in zip(build_spec['tus'], tus):
        role = spec['role']
        v = {'role': role, 'checks': {}}
        if rec.get('rc') == 0:
            obj = builddir / spec['object']
            dep = builddir / spec['depfile']
            obj_sha = sha_file(obj) if obj.exists() else None
            v['checks']['object_sha_matches_execution_record'] = obj_sha == rec.get('object_sha256')
            if obj_sha != rec.get('object_sha256'):
                raise CheckFail('independent-object-readback-mismatch:' + role)
            if not dep.exists():
                raise CheckFail('independent-depfile-missing:' + role)
            dep_bytes = open(dep, 'rb').read()
            if sha_bytes(dep_bytes) != rec.get('depfile_sha256'):
                raise CheckFail('independent-depfile-sha-mismatch:' + role)
            tokens = parse_depfile_bytes(dep_bytes)
            deps = {}
            for token in tokens:
                key, drec = normalize_dep(token, builddir, frozen_root, closure)
                deps[key] = drec
            if deps != rec.get('dependencies'):
                raise CheckFail('independent-depfile-dependency-mismatch:' + role)
            v['checks']['depfile_dependency_set_exact'] = True
            v['dependency_count_unique'] = len(deps)
            for stream in ['stdout','stderr']:
                lp = compile_dir / (role + '.' + stream)
                data = open(lp, 'rb').read()
                if sha_bytes(data) != rec.get(stream + '_sha256'):
                    raise CheckFail('independent-compile-log-mismatch:' + role + ':' + stream)
            v['checks']['compile_logs_match_execution_record'] = True
        verification.append(v)
    evidence['compile_independent_verification'] = verification
    if compile_failed:
        partial = {'round': 'R143', 'tus': tus, 'independent_verification': verification, 'failed': compile_failed}
        write_text(outroot / 'build-evidence.json', json.dumps(partial, indent=1, sort_keys=True) + '\n')
        evidence['build_evidence_file'] = {'path': str(outroot / 'build-evidence.json'), 'sha256': sha_file(outroot / 'build-evidence.json'), 'partial_compile_failure': True}
        raise CheckFail('compile-rc:' + ','.join(compile_failed))

    required_header_keys = [STAGE_KEY + '/shadow/' + AP + '/' + h for h in REQUIRED_PRODUCTION_HEADERS]
    for role in ['provider','test','alias']:
        rec = next(t for t in tus if t['role'] == role)
        missing = [k for k in required_header_keys if k not in rec['dependencies']]
        if missing:
            raise CheckFail('actual-production-header-dep-missing:' + role + ':' + missing[0])
    for needle in ['bsdclient-slice.inc','bsdclient-consts.inc','bsdclient-classdecl.inc','bsdclient-initfree.inc']:
        key = STAGE_KEY + '/extracted/' + needle
        rec = next(t for t in tus if t['role'] == 'bsdclient')
        if key not in rec['dependencies']:
            raise CheckFail('bsdclient-real-dep-missing:' + needle)
    testrec = next(t for t in tus if t['role'] == 'test')
    for needle in ['minorslot-decl.inc','bsdclient-classdecl.inc']:
        key = STAGE_KEY + '/shadow/_relay/rounds/R141/extracted/' + needle
        if key not in testrec['dependencies']:
            raise CheckFail('test-real-shadow-dep-missing:' + needle)
    for needle in ['i9100_emmc_rootfind_model.h','i9100_emmc_rootfind_test.cpp','i9100_emmc_bsd_alias_test.cpp']:
        key = STAGE_KEY + '/shadow/xnu-S2I9100/port-tests/' + needle
        if key not in testrec['dependencies']:
            raise CheckFail('test-rootfind-dep-missing:' + needle)
    rootrec = next(t for t in tus if t['role'] == 'rootfind')
    for needle in ['ioservice-matching.inc','bsdmatch-helpers.inc','rootfind-slice.inc']:
        key = STAGE_KEY + '/extracted/' + needle
        if key not in rootrec['dependencies']:
            raise CheckFail('rootfind-real-dep-missing:' + needle)
    if STAGE_KEY + '/i9100_root_wait.h' not in rootrec['dependencies']:
        raise CheckFail('rootfind-rootwait-header-dep-missing')

    objects = [builddir / t['object'] for t in build_spec['tus']]
    object_records = {str(builddir / t['object']): next(x for x in tus if x['role'] == t['role']) for t in build_spec['tus']}
    if len(objects) != 7 or len(set(str(x) for x in objects)) != 7:
        raise CheckFail('link-object-set-not-exactly-seven')
    link_argv = ['g++'] + list(build_spec['link_flags']) + [str(x) for x in objects] + ['-o', str(builddir / build_spec['link']['binary'])]
    lr, link_rec = run_and_log(link_argv, builddir, outroot / 'link.stdout', outroot / 'link.stderr')
    link_rec['input_objects'] = []
    for obj in objects:
        if not obj.exists():
            raise CheckFail('link-input-missing:' + str(obj))
        orec = object_records[str(obj)]
        actual = sha_file(obj)
        link_rec['input_objects'].append({'path': str(obj), 'role': orec['role'], 'sha256': actual, 'compile_object_sha256': orec['object_sha256'], 'match': actual == orec['object_sha256']})
        if actual != orec['object_sha256']:
            raise CheckFail('link-input-sha-mismatch:' + orec['role'])
    evidence['link'] = link_rec
    if lr.returncode != 0:
        raise CheckFail('link-rc')
    binary = builddir / build_spec['link']['binary']
    if not binary.exists():
        raise CheckFail('binary-missing')
    binary_sha = sha_file(binary)
    evidence['binary'] = {'path': str(binary), 'sha256': binary_sha, 'bytes': binary.stat().st_size}

    build_evidence = {
        'round': 'R143', 'build_spec_key': BUILD_SPEC_KEY,
        'build_spec_sha256': closure['files'][BUILD_SPEC_KEY]['sha256'],
        'tus': tus, 'independent_verification': verification,
        'link': link_rec, 'binary': evidence['binary'],
        'exactly_seven_tus': True,
    }
    write_text(outroot / 'build-evidence.json', json.dumps(build_evidence, indent=1, sort_keys=True) + '\n')
    evidence['build_evidence_file'] = {
        'path': str(outroot / 'build-evidence.json'),
        'sha256': sha_file(outroot / 'build-evidence.json'),
        'bytes': (outroot / 'build-evidence.json').stat().st_size,
    }

    scenario_recs = []
    failed = []
    for scenario in SCENARIOS:
        sr, srec = run_and_log([str(binary), scenario], outroot,
                               outroot / 'scenario-logs' / (scenario + '.stdout'),
                               outroot / 'scenario-logs' / (scenario + '.stderr'))
        expected = ('PASS ' + scenario + '\n').encode()
        if scenario in FATAL_SCENARIOS:
            fatal_expected = FATAL_SCENARIOS[scenario].encode()
            ok = sr.returncode != 0 and sr.stdout == b'' and sr.stderr == fatal_expected
            classification = 'expected-fatal-panic'
        else:
            ok = sr.returncode == 0 and sr.stdout == expected and sr.stderr == b''
            classification = 'normal-leakfree'
        srec.update({'scenario': scenario, 'binary_sha256': binary_sha, 'strict_pass': ok, 'classification': classification})
        if not ok:
            srec['stdout_tail'] = sr.stdout.decode(errors='replace')[-300:]
            srec['stderr_tail'] = sr.stderr.decode(errors='replace')[-500:]
            failed.append(scenario)
        scenario_recs.append(srec)
    evidence['scenarios'] = scenario_recs
    evidence['summary'] = {
        'total': len(SCENARIOS), 'pass': len(SCENARIOS) - len(failed), 'failed': failed, 'normal_expected': len(NORMAL_SCENARIOS), 'fatal_expected': len(FATAL_SCENARIOS),
        'strict_pass_line': True, 'stderr_zero_required': True,
        'asan_ubsan_enabled': True, 'exactly_seven_tus': True,
        'host_only_not_kernel_link': True,
    }
    if failed:
        raise CheckFail('scenarios:' + ','.join(failed))

def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument('--outroot', required=True)
    parser.add_argument('--fixture-root', default=None,
        help='counterexample-only complete input tree under R143/counterexamples; closure bytes must be identical')
    args = parser.parse_args(argv)
    try:
        outroot = validate_outroot(args.outroot)
        fixture = validate_fixture_root(args.fixture_root)
        env_interesting = validate_environment()
        canonical_closure_path = ROUND / 'input-closure.json'
        if not canonical_closure_path.exists():
            raise CheckFail('input-closure-missing')
        canonical_closure_bytes = open(canonical_closure_path, 'rb').read()
        if sha_bytes(canonical_closure_bytes) != INPUT_CLOSURE_SHA256:
            raise CheckFail('input-closure-sha-drift')
        input_root = PROJECT_ROOT
        closure_bytes = canonical_closure_bytes
        fixture_mode = False
        if fixture is not None:
            fixture_closure = fixture / 'input-closure.json'
            if not fixture_closure.exists():
                raise CheckFail('fixture-input-closure-missing')
            fixture_bytes = open(fixture_closure, 'rb').read()
            if fixture_bytes != canonical_closure_bytes:
                raise CheckFail('fixture-closure-not-identical')
            input_root = fixture
            closure_bytes = fixture_bytes
            fixture_mode = True
        closure, input_records = validate_closure_and_inputs(input_root, closure_bytes)
        build_spec = load_json_file_no_dupes(input_root / BUILD_SPEC_KEY)
        extraction_rules = load_json_file_no_dupes(input_root / EXTRACTION_RULES_KEY)
        validate_build_spec(build_spec)
        validate_extraction_rules(extraction_rules)
    except CheckFail as e:
        print('ROOTFIND-CHECK-FAIL', str(e))
        return 1
    except Exception as e:
        print('ROOTFIND-CHECK-FAIL preflight-unexpected:' + repr(e))
        return 1

    # Validation is complete before this single creation of the caller-selected
    # unique output root.  Parents are pre-existing coordination directories;
    # os.mkdir (not exist_ok) makes any accidental reuse a hard failure.
    try:
        os.mkdir(outroot)
    except Exception as e:
        print('ROOTFIND-CHECK-FAIL outroot-mkdir:' + str(e))
        return 1

    write_bytes(outroot / 'input-closure.json', closure_bytes)
    closure_copy = {
        'path': str(outroot / 'input-closure.json'),
        'sha256': sha_file(outroot / 'input-closure.json'),
        'bytes': (outroot / 'input-closure.json').stat().st_size,
        'byte_equal_to_validated_closure': open(outroot / 'input-closure.json', 'rb').read() == closure_bytes,
    }
    checker_source_bytes = open(Path(__file__), 'rb').read()
    write_bytes(outroot / 'checker-copy.py', checker_source_bytes)
    checker_copy = {
        'path': str(outroot / 'checker-copy.py'),
        'sha256': sha_bytes(checker_source_bytes),
        'bytes': len(checker_source_bytes),
        'byte_equal_to_invoked_checker': open(outroot / 'checker-copy.py', 'rb').read() == checker_source_bytes,
    }
    evidence = {
        'round': 'R143',
        'checker': 'xnu-S2I9100/port-tests/check_i9100_emmc_rootfind.py',
        'checker_copy': checker_copy,
        'input_closure_sha256': INPUT_CLOSURE_SHA256,
        'input_closure_copy': closure_copy,
        'input_count': len(closure['files']),
        'pair_count': len(closure['pairs']),
        'inputs': input_records,
        'outroot': str(outroot),
        'fixture_mode': fixture_mode,
        'fixture_root': str(fixture) if fixture is not None else None,
        'sanitizer_environment': env_interesting,
        'host_only_not_kernel_link': True,
    }
    try:
        frozen_root, copied = copy_frozen_inputs(input_root, closure, outroot)
        evidence['frozen_input_copies'] = copied
        perform_check(evidence, frozen_root, closure, build_spec, extraction_rules, outroot)
    except CheckFail as e:
        evidence['failure'] = str(e)
        write_text(outroot / 'check-report.json', json.dumps(evidence, indent=1, sort_keys=True) + '\n')
        print('ROOTFIND-CHECK-FAIL', str(e))
        return 1
    except Exception as e:
        evidence['failure'] = 'unexpected:' + repr(e)
        write_text(outroot / 'check-report.json', json.dumps(evidence, indent=1, sort_keys=True) + '\n')
        print('ROOTFIND-CHECK-FAIL', 'unexpected:' + repr(e))
        return 1
    write_text(outroot / 'check-report.json', json.dumps(evidence, indent=1, sort_keys=True) + '\n')
    print('ROOTFIND-MODEL 8/8 normal PASS, 2/2 expected-fatal panic classified')
    print('ROOTFIND-CHECK-PASS')
    return 0

if __name__ == '__main__':
    sys.exit(main())
