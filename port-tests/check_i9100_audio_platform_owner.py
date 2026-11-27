#!/usr/bin/env python3
"""Host-only audio platform-owner evidence builder parameterized by relay round.

Compiles frozen pre-execution copies of the real owner, board, worker,
IOS6I9100AudioPCM, codec/I2S/PL330/gated/session business code and the real
host model test. Every scenario is an independent ASan/UBSan process. Exact
argv/cwd/env/exit/stdout/stderr bytes and SHA256 are captured per compile,
link and case. The parent borrow implementation remains an explicit host
fixture boundary because the production parent-borrow patch remains
unapplied. This is not ARM code, a kernel link, deployment, CoreAudio
loading or sound.
"""
import argparse,hashlib,json,os,re,shutil,subprocess,sys,time
from pathlib import Path

HERE=Path(__file__).resolve()
ROOT=HERE.parent
while ROOT!=ROOT.parent and not ((ROOT/'xnu-S2I9100/port-tests').is_dir() and (ROOT/'_relay/rounds').is_dir()):ROOT=ROOT.parent
REPO=ROOT/'xnu-S2I9100'
PLATFORM=REPO/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
PORT=REPO/'port-tests'
SDK=PORT/'offline-native-sdk'
C_SOURCES="i9100_audio_power.c i9100_audss.c i9100_mc1n2.c i9100_dma_guard.c i9100_pl330.c i9100_i2s.c i9100_pcm_stream.c i9100_gpio_broker.c i9100_clock_gates.c i9100_peripheral_board.c i9100_irq_registry.c i9100_irq_router.c i9100_pcm_ring.c i9100_pl330_ring.c i9100_audio_user_session.c".split()
CPP_SOURCES="i9100_audio_native.cpp i9100_audio_board_native.cpp i9100_audio_worker.cpp i9100_pl330_ring_native.cpp i9100_pl330_ring_mmio.cpp i9100_audio_gated.cpp IOS6I9100AudioPCM.cpp i9100_audio_platform_owner.cpp".split()
SCENARIOS="disabled-zero missing-provider-zero free-admission-owner-error open-dirty-out-reservation-release valid-live-close live-second-reject building-reentry-reject inconsistent-reject unsafe-output-reject live-client-busy-close close-failure-debt-retry constructor-partial-debt user-factory-partial-debt revocation-new-old-cleanup stale-copy-reject close-order-events provider-callback-failures post-pin-output-reject check-mutation-output-reject callback-identity-stable snapshot-immutable-status aba-generation-reject retained-service-lifetime thread-close-status-race thread-double-close-race thread-service-close-race thread-qualified-double-close thread-building-rollback-status thread-zero-handle-read-windows".split()
REQUIRED_SCOPE={
"iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_platform_owner.h",
"iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_platform_owner.cpp",
"port-tests/i9100_audio_platform_owner_test.cpp",
"port-tests/check_i9100_audio_platform_owner.py",
"port-tests/i9100_audio_platform_owner.json",
"port-tests/i9100_audio_platform_owner_integration.patch"}

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def rel(p,root=ROOT):return str(Path(p).resolve().relative_to(root.resolve())).replace('\\','/')
def copy_sources(srcroot,dstroot):
 count=0
 for src in sorted(srcroot.rglob('*')):
  if not src.is_file() or src.is_symlink() or src.suffix not in ('.c','.cpp','.h'):continue
  dst=dstroot/src.relative_to(srcroot);dst.parent.mkdir(parents=True,exist_ok=True)
  shutil.copy2(src,dst);count+=1
 return count

def run(cmd,label,out,cwd,env=None,timeout=None):
 useenv=dict(os.environ)
 if env:useenv.update(env)
 r=subprocess.run(cmd,cwd=cwd,capture_output=True,env=useenv,timeout=timeout)
 stdout=r.stdout;stderr=r.stderr
 (out/(label+'.stdout')).write_bytes(stdout)
 (out/(label+'.stderr')).write_bytes(stderr)
 return dict(label=label,argv=[str(x) for x in cmd],cwd=str(cwd),env=env or {},returncode=r.returncode,
  stdout_path=rel(out/(label+'.stdout')),stderr_path=rel(out/(label+'.stderr')),
  stdout_sha256=hashlib.sha256(stdout).hexdigest(),stderr_sha256=hashlib.sha256(stderr).hexdigest(),
  stdout_bytes=len(stdout),stderr_bytes=len(stderr))

def validate_context(out_root):
 if os.environ.get('I9100_CPU_CAPPED')!='1':raise ValueError('I9100_CPU_CAPPED=1 required; run through the round wrapper')
 round_id=os.environ.get('I9100_RELAY_ROUND','')
 if not re.fullmatch(r'R[0-9]{3}',round_id):raise ValueError('I9100_RELAY_ROUND must be a canonical relay round')
 if out_root is None:raise ValueError('explicit --out-root/main out_root is required')
 given=Path(out_root)
 if not given.is_absolute():raise ValueError('out-root must be absolute')
 canonical=(ROOT/'_relay/rounds'/round_id).resolve()
 if given.resolve()!=canonical:raise ValueError('out-root does not match I9100_RELAY_ROUND')
 if not canonical.is_dir() or canonical.is_symlink():raise ValueError('verified round directory missing or symlinked')
 task_json=canonical/'task.json';task_md=canonical/'task.md'
 if not task_json.is_file() or task_json.is_symlink():raise ValueError('round task.json missing or symlinked')
 if not task_md.is_file() or task_md.is_symlink():raise ValueError('round task.md missing or symlinked')
 task=json.loads(task_json.read_text(encoding='utf8'))
 if task.get('round')!=round_id:raise ValueError('task.json round mismatch')
 if task.get('task_sha256')!=sha(task_md):raise ValueError('task.json does not identify the round task.md bytes')
 scope=set(task.get('scope',{}).get('xnu-S2I9100',[]))
 if scope!=REQUIRED_SCOPE:raise ValueError('task.json scope does not identify the six audio owner candidate paths')
 return round_id,canonical,task

def pass_lines_ok(name,stdout_bytes):
 text=stdout_bytes.decode('utf8','replace');expected='PASS audio-owner '+name
 lines=text.splitlines()
 if name=='aba-generation-reject':
  return len(lines)==2 and re.fullmatch(r'ABA stale=0x[0-9a-f]+ next=0x[0-9a-f]+ gen=[0-9]+/[0-9]+',lines[0] or '') is not None and lines[1]==expected and text.endswith('\n')
 return text==expected+'\n'

def main(argv=None,out_root=None):
 parser=argparse.ArgumentParser(description=__doc__)
 parser.add_argument('--out-root')
 args=parser.parse_args(argv)
 try:
  round_id,round_dir,task=validate_context(out_root or args.out_root)
 except Exception as e:
  print('AUDIO-PLATFORM-OWNER-CHECK-REFUSED',e)
  return 2
 stamp=time.strftime('%Y%m%dT%H%M%SZ',time.gmtime())+'-'+str(os.getpid())
 out=round_dir/'check-output'/('audio-owner-'+stamp)
 out.mkdir(parents=True,exist_ok=False)
 frozen=out/'frozen-input';fplatform=frozen/'platform';fport=frozen/'port-tests';fsdk=frozen/'offline-native-sdk'
 platform_count=copy_sources(PLATFORM,fplatform)
 port_count=copy_sources(PORT,fport)
 shutil.copytree(SDK,fsdk)
 input_manifest={}
 for root in (fplatform,fport,fsdk):
  for p in sorted(root.rglob('*')):
   if p.is_file():input_manifest[rel(p,out)]=sha(p)
 common=['-O1','-Wall','-Wextra','-Werror','-fno-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread','-DI9100_AUDIO_OWNER_MODEL_HOOK=1','-I'+str(fsdk),'-I'+str(fplatform)]
 report=dict(result='INCOMPLETE',round=round_id,outdir=rel(out),task_json=rel(round_dir/'task.json'),task_sha256=task.get('task_sha256'),host_only=True,arm_compiled=False,hardware_tested=False,
  parent_boundary='host fixture forwards i9100_peripheral_parent_borrow/release to typed parent hold primitives; production parent-borrow patch remains unapplied',
  frozen_input_counts=dict(platform=platform_count,port_tests=port_count),input_manifest=input_manifest,
  c_sources=C_SOURCES,cpp_sources=CPP_SOURCES,scenarios=SCENARIOS,compile=[],sdk_headers={})
 for p in sorted(fsdk.rglob('*.h')):report['sdk_headers'][str(p.relative_to(fsdk)).replace('\\','/')]=sha(p)
 objects=[]
 try:
  for source in C_SOURCES+CPP_SOURCES:
   cpp=source.endswith('.cpp');obj=out/(source+'.o');dep=out/(source+'.d')
   cmd=['clang++' if cpp else 'clang','-std=c++11' if cpp else '-std=c99',*common,'-c',str(fplatform/source),'-o',str(obj),'-MD','-MF',str(dep),'-g','-I'+str(fport)]
   rec=run(cmd,'compile-'+source,out,fplatform);rec.update(source=source,frozen_source=rel(fplatform/source),source_sha256=sha(fplatform/source),object=rel(obj),object_sha256=None,depfile=rel(dep),depfile_sha256=None)
   if rec['returncode']:
    report['compile'].append(rec);raise RuntimeError('compile failed '+source)
   rec['object_sha256']=sha(obj);rec['depfile_sha256']=sha(dep);report['compile'].append(rec);objects.append(str(obj))
  testsrc=fport/'i9100_audio_platform_owner_test.cpp';testobj=out/'i9100_audio_platform_owner_test.o';testdep=out/'i9100_audio_platform_owner_test.d'
  cmd=['clang++','-std=c++11',*common,'-c',str(testsrc),'-o',str(testobj),'-MD','-MF',str(testdep),'-g','-I'+str(fport)]
  rec=run(cmd,'compile-i9100_audio_platform_owner_test.cpp',out,fplatform)
  rec.update(source='port-tests/i9100_audio_platform_owner_test.cpp',frozen_source=rel(testsrc),source_sha256=sha(testsrc),object=rel(testobj),object_sha256=None,depfile=rel(testdep),depfile_sha256=None)
  if rec['returncode']:
   report['compile'].append(rec);raise RuntimeError('test compile failed')
  rec['object_sha256']=sha(testobj);rec['depfile_sha256']=sha(testdep);report['compile'].append(rec)
  binary=out/'audio-owner-model'
  cmd=['clang++','-std=c++11',*common,'-no-pie',str(testobj),*objects,'-o',str(binary),'-Wl,--wrap=i9100_audio_user_device_destroy','-Wl,--wrap=i9100_audio_board_close']
  link=run(cmd,'link-audio-owner-model',out,fplatform)
  if link['returncode']:
   report['link']=link;raise RuntimeError('link failed')
  link.update(binary=rel(binary),binary_sha256=sha(binary),ordered_inputs=[rel(Path(x)) for x in [testobj]+[Path(x) for x in objects]])
  report['link']=link;report['binary_sha256']=link['binary_sha256']
  cases=[]
  for name in SCENARIOS:
   env={'ASAN_OPTIONS':'quarantine_size_mb=0:thread_local_quarantine_size_kb=0:detect_leaks=1'} if name=='aba-generation-reject' else {'ASAN_OPTIONS':'detect_leaks=1'}
   rec=run([str(binary),name],'case-'+name,out,out,env=env,timeout=30)
   stdout=(out/('case-'+name+'.stdout')).read_bytes();stderr=(out/('case-'+name+'.stderr')).read_bytes()
   rec.update(scenario=name,pass_line='PASS audio-owner '+name,pass_stdout_exact=pass_lines_ok(name,stdout))
   if rec['returncode'] or not rec['pass_stdout_exact'] or stderr:
    cases.append(rec);report['cases']=cases;raise RuntimeError('scenario failed '+name)
   cases.append(rec)
  report['cases']=cases
  after_manifest={}
  for root in (fplatform,fport,fsdk):
   for p in sorted(root.rglob('*')):
    if p.is_file():after_manifest[rel(p,out)]=sha(p)
  report['input_manifest_after']=after_manifest
  if after_manifest!=input_manifest:raise RuntimeError('frozen input changed during execution')
  report.update(result='PASS',marker='AUDIO-PLATFORM-OWNER-CHECK-PASS',scope='host-only owner/board/worker/user-device lifecycle evidence; no ARM compile/kernel link/QEMU/hardware/CoreAudio/sound')
  (out/'report.json').write_text(json.dumps(report,indent=2,sort_keys=True)+'\n')
  print('AUDIO-PLATFORM-OWNER-CHECK-PASS')
  print('EVIDENCE',out)
 except Exception as e:
  report['error']=str(e)
  (out/'report.json').write_text(json.dumps(report,indent=2,sort_keys=True)+'\n')
  print('AUDIO-PLATFORM-OWNER-CHECK-FAIL',e)
  return 1
 return 0
if __name__=='__main__':sys.exit(main())
