#!/usr/bin/env python3
"""Exercise the production watchdog helper's ordering and failed readbacks."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from datetime import datetime,timezone

if os.environ.get('I9100_CPU_CAPPED')!='1':
    os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',
        sys.executable,__file__,*sys.argv[1:]],dict(os.environ,I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1]
output=repo/'out'/('wdt-reset-check-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
output.mkdir(parents=True)
source=repo/'port-tests/i9100_wdt_reset_test.c'
header=repo/'pexpert/arm/i9100_wdt_reset.h'
sha=lambda p:hashlib.sha256(Path(p).read_bytes()).hexdigest()
before={str(p):sha(p) for p in (source,header)}
argv=['gcc','-std=c11','-O1','-g','-Wall','-Wextra','-Werror',
    '-fsanitize=address,undefined','-fno-sanitize-recover=all',str(source),'-o',str(output/'test')]
with (output/'compile.log').open('xb') as f:
    code=subprocess.run(argv,stdin=subprocess.DEVNULL,stdout=f,stderr=subprocess.STDOUT).returncode
if code:raise SystemExit(f'compile failed {code}: {output}')
with (output/'test.log').open('xb') as f:
    code=subprocess.run([str(output/'test')],stdin=subprocess.DEVNULL,stdout=f,stderr=subprocess.STDOUT).returncode
assert before=={str(p):sha(p) for p in (source,header)}
report=dict(time=datetime.now(timezone.utc).isoformat(),result='PASS' if code==0 else 'FAIL',
    hardware=False,output=str(output),compile_argv=argv,exit_code=code,source_sha256=before,
    test_sha256=sha(output/'test'),log_sha256=sha(output/'test.log'),
    limit='Actual C helper ordering/faults only; no watchdog timing, reset-route or charging measurement')
(output/'result.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
print(json.dumps(report,indent=2),flush=True)
raise SystemExit(code)
