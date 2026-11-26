#!/usr/bin/env python3
"""R146 rootchain host-model formal checker.

Preflight-freezes the complete input closure before creating one unique output
root; copies every input byte-for-byte; reapplies seven production patches in a
fresh no-.git tree; runs the frozen independent extractor and requires all
compiled extraction bytes to match; compiles exactly 38 explicit TUs with raw
stdout/stderr and .d evidence; independently reparses dependencies into the
frozen input tree; links exactly those ordered objects; then runs 30 positive scenarios plus one real-leak negative control
as independent strict-pass processes. Host-only: no ARM, kernel link, device or
hardware deployment claim.
"""
import argparse,hashlib,json,os,shutil,subprocess,sys
from pathlib import Path,PurePosixPath

INPUT_CLOSURE_SHA256="62f2a8e0bb4e86b0c0133659e56409a28c4604d2fb4043e13c16b56f0f5e9ce9"
PROJECT_ROOT=Path('/root/i9100d')
ROUND_REL='_relay/rounds/R146'
ROUND=PROJECT_ROOT/ROUND_REL
CHECK_OUTPUT_PARENT=ROUND/'check-output'
COUNTEREXAMPLE_PARENT=ROUND/'counterexamples'
STAGE_KEY=ROUND_REL+'/stage'
BUILD_SPEC_KEY=STAGE_KEY+'/build-spec.json'
EXTRACTION_RULES_KEY=STAGE_KEY+'/extraction-rules.json'
AP='xnu-S2I9100/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
SCENARIOS=['pe-default','pe-explicit-sd','pe-rootdev-fallback','pe-parent-zero','pe-parent-illegal','pe-parent-on-first','pe-shared-illegal','pe-single-missing','pe-internal-root','chain-internal-root','chain-delayed-root','chain-negative-matrix','chain-driver-attach-fail','chain-storage-attach-fail','chain-devfs-node-fail','chain-iomalloc-failure','chain-revoke-stale-ticket','chain-duplicate-publish-rejected','pe-internal-no-contract','pe-internal-wrong-class','pe-internal-wrong-length','pe-internal-nonreviewed','pe-internal-corrupt','pe-internal-gate-zero','pe-internal-gate-missing','pe-boot-once','pe-internal-leading-star','pe-internal-wrongcase','pe-observer-selfrefuse','pe-observer-ignored-default']
EXPECTED_EXTRACTED={'bsdclient-slice.inc','bsdclient-consts.inc','bsdclient-classdecl.inc','bsdclient-initfree.inc','minorslot-decl.inc','provider-slice.inc','provider-initfree.inc','bsdmatch-helpers.inc','rootfind-slice.inc','ioservice-matching.inc','matching-impl.inc'}

class CheckFail(Exception):pass

def sha_bytes(b):return hashlib.sha256(b).hexdigest()
def sha_file(p):return sha_bytes(open(p,'rb').read())
def write_bytes(p,b):p.parent.mkdir(parents=True,exist_ok=True);open(p,'wb').write(b)
def write_text(p,t):p.parent.mkdir(parents=True,exist_ok=True);open(p,'w',encoding='utf-8',newline='\n').write(t)
def no_dupes(pairs):
 out={}
 for k,v in pairs:
  if k in out:raise ValueError('duplicate-json-key:'+str(k))
  out[k]=v
 return out
def json_loads_no_dupes(b):return json.loads(b,object_pairs_hook=no_dupes)
def load_json(p):return json_loads_no_dupes(open(p,'rb').read().decode('utf-8'))
def relkey(key):
 if not isinstance(key,str) or not key or '\\' in key or key.startswith('/') or key.startswith('~'):raise CheckFail('closure-key-invalid:'+str(key))
 pp=PurePosixPath(key)
 if any(x in ('','.','..') for x in pp.parts):raise CheckFail('closure-key-escape:'+key)
 return pp
def within(p,root):
 try:p.relative_to(root);return True
 except ValueError:return False
def validate_input_path(root,key):
 kp=relkey(key)
 if str(kp)!=key:raise CheckFail('closure-key-not-normalized:'+key)
 logical=root/Path(*kp.parts)
 if not logical.exists() or not logical.is_file():raise CheckFail('input-missing:'+key)
 real_root=root.resolve();real=logical.resolve()
 if not within(real,real_root):raise CheckFail('input-symlink-escape:'+key)
 if real.relative_to(real_root).as_posix()!=key:raise CheckFail('input-key-root-mismatch:'+key)
 return logical,real
def validate_outroot(value):
 if not value:raise CheckFail('outroot-required')
 p=Path(os.path.abspath(value))
 if not p.is_absolute() or p.parent!=CHECK_OUTPUT_PARENT:raise CheckFail('badoutroot:outside-R146-check-output')
 if p.exists() or p.is_symlink():raise CheckFail('badoutroot:already-exists')
 if not CHECK_OUTPUT_PARENT.exists() or not CHECK_OUTPUT_PARENT.is_dir() or CHECK_OUTPUT_PARENT.is_symlink():raise CheckFail('badoutroot:parent-invalid')
 return p
def validate_fixture_root(value):
 if value is None:return None
 p=Path(os.path.abspath(value))
 if not within(p,COUNTEREXAMPLE_PARENT) or not p.exists() or not p.is_dir() or p.is_symlink():raise CheckFail('fixture-root:invalid')
 if not within(p.resolve(),COUNTEREXAMPLE_PARENT.resolve()):raise CheckFail('fixture-root:symlink-escape')
 return p
def validate_env():
 interesting={n:os.environ.get(n,'') for n in ['ASAN_OPTIONS','LSAN_OPTIONS','UBSAN_OPTIONS']}
 bad=[n for n,v in interesting.items() if 'detect_leaks=0' in v.lower() or 'suppression' in v.lower()]
 if bad:raise CheckFail('sanitizer-environment-weakened:'+','.join(bad))
 return interesting
def validate_closure(input_root,closure_bytes):
 try:closure=json_loads_no_dupes(closure_bytes.decode('utf-8'))
 except Exception as e:raise CheckFail('input-closure-json-invalid:'+str(e))
 if closure.get('round')!='R146':raise CheckFail('input-closure-wrong-round')
 files=closure.get('files')
 if not isinstance(files,dict) or len(files)<500:raise CheckFail('input-closure-files-invalid')
 records={};seen={}
 for key,rec in files.items():
  logical,real=validate_input_path(input_root,key)
  rs=str(real)
  if rs in seen and seen[rs]!=key:raise CheckFail('input-duplicate-realpath:'+key)
  seen[rs]=key
  try:size=logical.stat().st_size;got=sha_file(logical)
  except OSError as e:raise CheckFail('input-io-error:'+key+':'+str(e))
  if size!=rec.get('bytes'):raise CheckFail('input-size-drift:'+key)
  if got!=rec.get('sha256'):raise CheckFail('input-drift:'+key)
  records[key]={'sha256':got,'bytes':size,'role':rec.get('role'),'realpath':rs}
 for required in [BUILD_SPEC_KEY,EXTRACTION_RULES_KEY,ROUND_REL+'/extract-all.py','assets/i9100-backup/mmcblk0-head1mb.img']:
  if required not in files:raise CheckFail('required-input-missing:'+required)
 return closure,records
def validate_build_spec(spec):
 if not isinstance(spec,dict) or spec.get('round')!='R146':raise CheckFail('build-spec-round')
 tus=spec.get('tus')
 if not isinstance(tus,list) or len(tus)!=38:raise CheckFail('build-spec-not-38-tus')
 if len(set(t.get('role') for t in tus))!=38:raise CheckFail('build-spec-duplicate-role')
 if spec.get('link',{}).get('expected_object_roles')!=[t.get('role') for t in tus]:raise CheckFail('build-spec-link-order-mismatch')
 for flag in ['-O1','-Wall','-Wextra','-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-sanitize-recover=all','-MMD']:
  if flag not in spec.get('flags',[]):raise CheckFail('build-spec-flag-missing:'+flag)
 if '-w' in spec.get('flags',[]):raise CheckFail('build-spec-warning-blanket')
 seen=set()
 for t in tus:
  for field in ['role','source','object','depfile','compiler','std','defines','extra_flags','include_dirs']:
   if field not in t:raise CheckFail('build-spec-field-missing:'+str(t.get('role'))+':'+field)
  relkey(t['source'])
  if t['object'] in seen or PurePosixPath(t['object']).is_absolute() or '..' in PurePosixPath(t['object']).parts:raise CheckFail('build-spec-object-invalid:'+t['role'])
  seen.add(t['object'])
  if t['compiler'] not in ('clang','clang++'):raise CheckFail('build-spec-compiler-invalid:'+t['role'])
  if 'I9100_EMMC_MATCH_ENGINE=1' not in t['defines']:raise CheckFail('build-spec-match-engine-missing:'+t['role'])
 required_wrappers={
  'i9100_emmc_native.cpp':'native-observer-wrapper.cpp',
  'i9100_emmc_worker.cpp':'worker-observer-wrapper.cpp',
  'IOS6I9100EMMCStorage.cpp':'storage-observer-wrapper.cpp',
  'IOS6I9100EMMCRaw.cpp':'raw-observer-wrapper.cpp',
  'boot':'boot-observer-wrapper.cpp'}
 for role,wrapper in required_wrappers.items():
  rec=next((x for x in tus if x.get('role')==role),None)
  if not rec or not rec.get('source','').endswith('/'+wrapper):raise CheckFail('observer-wrapper-not-linked:'+role)
 return spec
def validate_extraction_rules(rules):
 if not isinstance(rules,dict) or rules.get('round')!='R146':raise CheckFail('extraction-rules-round')
 for section in ['bsdclient','provider','rootfind']:
  if section not in rules:raise CheckFail('extraction-rules-section-missing:'+section)
 return rules
def copy_frozen(input_root,closure,outroot):
 frozen=outroot/'input-tree';copied={}
 for key in sorted(closure['files']):
  src=input_root/key;dst=frozen/key;dst.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(src,dst)
  a=sha_file(src);b=sha_file(dst)
  if a!=b:raise CheckFail('frozen-input-copy-mismatch:'+key)
  copied[key]={'sha256':b,'bytes':dst.stat().st_size}
 return frozen,copied
def runlog(argv,cwd,so,se,env=None):
 r=subprocess.run([str(x) for x in argv],cwd=cwd,env=env,capture_output=True)
 write_bytes(so,r.stdout);write_bytes(se,r.stderr)
 return r,{'argv':[str(x) for x in argv],'cwd':str(cwd),'rc':r.returncode,'stdout_sha256':sha_bytes(r.stdout),'stdout_bytes':len(r.stdout),'stderr_sha256':sha_bytes(r.stderr),'stderr_bytes':len(r.stderr),'stdout_log':str(so),'stderr_log':str(se)}
def parse_depfile(data):
 text=data.decode('utf-8',errors='strict').replace('\\\n',' ')
 if ':' not in text:raise CheckFail('depfile-target-missing')
 deps=text.split(':',1)[1];out=[];cur='';esc=False
 for ch in deps:
  if esc:cur+=ch;esc=False
  elif ch==chr(92):esc=True
  elif ch.isspace():
   if cur:out.append(cur);cur=''
  else:cur+=ch
 if esc:raise CheckFail('depfile-trailing-escape')
 if cur:out.append(cur)
 return out
def normdep(token,cwd,frozen,closure):
 p=Path(token)
 if not p.is_absolute():p=cwd/p
 logical=Path(os.path.abspath(str(p)))
 if not logical.exists() or not logical.is_file():raise CheckFail('dependency-missing:'+token)
 real=logical.resolve();rr=frozen.resolve()
 if not within(real,rr):raise CheckFail('dependency-outside-frozen-input-tree:'+token)
 key=real.relative_to(rr).as_posix();rec=closure['files'].get(key)
 if rec is None:raise CheckFail('dependency-not-in-input-closure:'+key)
 if logical.stat().st_size!=rec['bytes'] or sha_file(real)!=rec['sha256']:raise CheckFail('dependency-sha-drift:'+key)
 return key,{'sha256':rec['sha256'],'bytes':rec['bytes']}
def fresh_apply(evidence,frozen,outroot):
 fresh=outroot/'fresh-src';fresh.mkdir()
 targets=[AP+'/IOS7I9100SDMMC.cpp',AP+'/i9100_peripheral_native.cpp',AP+'/i9100_emmc_boot.cpp',AP+'/i9100_emmc_boot.h',AP+'/AppleARMPE.cpp','xnu-S2I9100/iokit/Kernel/Storage/IOMediaBSDClient.cpp','xnu-S2I9100/iokit/bsddev/IOKitBSDInit.cpp']
 for key in targets:
  rel=key[len('xnu-S2I9100/'):]
  dst=fresh/rel;dst.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(frozen/key,dst)
 patch_names=['i9100_gpio2_shared_adapters.patch','i9100_gpio2_single_owner.patch','i9100_gpio2_parent_borrow.patch','i9100_gpio2_parent_bootstrap.patch','i9100_emmc_parent_borrow.patch','i9100_emmc_pe_composition.patch','i9100_emmc_storage_integration.patch']
 applies=[]
 for idx,name in enumerate(patch_names,1):
  pp=frozen/'xnu-S2I9100/port-tests'/name
  r,rec=runlog(['git','apply',str(pp)],fresh,outroot/f'apply-{idx:02d}.stdout',outroot/f'apply-{idx:02d}.stderr')
  rec['patch']=name;rec['patch_sha256']=sha_file(pp);applies.append(rec)
  if r.returncode:evidence['git_apply']=applies;raise CheckFail('git-apply-rc:'+name)
 compare={}
 for key in targets:
  rel=key[len('xnu-S2I9100/'):]
  got=fresh/rel;staged=frozen/STAGE_KEY/'chain-src'/rel
  if not staged.exists():raise CheckFail('patched-staged-input-missing:'+rel)
  same=open(got,'rb').read()==open(staged,'rb').read()
  compare[rel]={'fresh_sha256':sha_file(got),'staged_sha256':sha_file(staged),'byte_equal':same}
  if not same:evidence['git_apply']={'patches':applies,'compare':compare};raise CheckFail('patched-source-byte-drift:'+rel)
 evidence['git_apply']={'patches':applies,'compare':compare}
 return fresh
def extract_and_compare(evidence,frozen,fresh,outroot):
 exout=outroot/'fresh-extracted'
 argv=[sys.executable,'-B',str(frozen/ROUND_REL/'extract-all.py'),'--fresh',str(fresh),'--frozen',str(frozen),'--rules',str(frozen/EXTRACTION_RULES_KEY),'--out',str(exout)]
 r,rec=runlog(argv,outroot,outroot/'extract.stdout',outroot/'extract.stderr')
 evidence['extract_execution']=rec
 if r.returncode:raise CheckFail('extract-rc')
 compare={}
 for name in sorted(EXPECTED_EXTRACTED):
  got=exout/name
  if not got.exists():raise CheckFail('fresh-extraction-missing:'+name)
  canon=frozen/STAGE_KEY/('matching-impl.inc' if name=='matching-impl.inc' else 'extracted/'+name)
  if not canon.exists():raise CheckFail('compiled-extraction-missing:'+name)
  gb=open(got,'rb').read();cb=open(canon,'rb').read();same=gb==cb
  compare[name]={'fresh_sha256':sha_bytes(gb),'compiled_sha256':sha_bytes(cb),'fresh_bytes':len(gb),'compiled_bytes':len(cb),'byte_equal':same}
  if not same:evidence['extraction']={'compare':compare};raise CheckFail('extraction-byte-drift:'+name)
 extra=[x.name for x in exout.iterdir() if x.is_file() and x.name not in EXPECTED_EXTRACTED and x.name!='manifest.json']
 if extra:raise CheckFail('fresh-extraction-extra-output:'+extra[0])
 evidence['extraction']={'compare':compare,'manifest_sha256':sha_file(exout/'manifest.json')}
def compile_all(evidence,frozen,closure,spec,outroot):
 build=outroot/'build';build.mkdir();logs=outroot/'compile-logs';tus=[];failed=[]
 for t in spec['tus']:
  src=frozen/t['source']
  if not src.exists():raise CheckFail('tu-source-missing:'+t['role'])
  obj=build/t['object'];argv=[t['compiler'],t['std']]+spec['flags']+['-D'+d for d in t['defines']]
  for inc in t['include_dirs']:
   if not (frozen/inc).is_dir():raise CheckFail('tu-include-root-missing:'+t['role']+':'+inc)
   argv+=['-I',str(frozen/inc)]
  argv+=list(t['extra_flags'])+['-c',str(src),'-o',str(obj)]
  r,rec=runlog(argv,build,logs/(t['role']+'.stdout'),logs/(t['role']+'.stderr'))
  rec.update({'role':t['role'],'source_key':t['source'],'object':str(obj),'depfile':str(build/t['depfile'])})
  if r.returncode==0:
   if not obj.exists():raise CheckFail('object-missing:'+t['role'])
   rec['object_sha256']=sha_file(obj);rec['object_bytes']=obj.stat().st_size
   dep=build/t['depfile']
   if not dep.exists():raise CheckFail('depfile-missing:'+t['role'])
   db=open(dep,'rb').read();rec['depfile_sha256']=sha_bytes(db);rec['depfile_bytes']=len(db);tokens=parse_depfile(db)
   deps={};dup=0
   for token in tokens:
    key,dr=normdep(token,build,frozen,closure)
    if key in deps:dup+=1
    deps[key]=dr
   rec['dependency_count_raw']=len(tokens);rec['dependency_count_unique']=len(deps);rec['dependency_duplicates_in_depfile']=dup;rec['dependencies']=dict(sorted(deps.items()))
  else:failed.append(t['role'])
  tus.append(rec)
 evidence['compiles']=tus
 verification=[]
 for t,rec in zip(spec['tus'],tus):
  v={'role':t['role'],'checks':{}}
  if rec.get('rc')==0:
   obj=build/t['object'];dep=build/t['depfile']
   if sha_file(obj)!=rec['object_sha256']:raise CheckFail('independent-object-readback-mismatch:'+t['role'])
   db=open(dep,'rb').read()
   if sha_bytes(db)!=rec['depfile_sha256']:raise CheckFail('independent-depfile-sha-mismatch:'+t['role'])
   deps={}
   for token in parse_depfile(db):
    key,dr=normdep(token,build,frozen,closure);deps[key]=dr
   if deps!=rec['dependencies']:raise CheckFail('independent-depfile-dependency-mismatch:'+t['role'])
   for stream in ['stdout','stderr']:
    data=open(logs/(t['role']+'.'+stream),'rb').read()
    if sha_bytes(data)!=rec[stream+'_sha256']:raise CheckFail('independent-compile-log-mismatch:'+t['role']+':'+stream)
   v['checks']={'object_sha_matches_execution_record':True,'depfile_dependency_set_exact':True,'compile_logs_match_execution_record':True};v['dependency_count_unique']=len(deps)
  verification.append(v)
 evidence['compile_independent_verification']=verification
 if failed:raise CheckFail('compile-rc:'+','.join(failed))
 return build,tus,verification
def link_binary(evidence,build,spec,tus,outroot):
 objects=[build/t['object'] for t in spec['tus']]
 if len(objects)!=38 or len(set(str(x) for x in objects))!=38:raise CheckFail('link-object-set-not-38')
 argv=['clang++']+spec['link_flags']+[str(x) for x in objects]+['-o',str(build/spec['link']['binary'])]
 lr,lrec=runlog(argv,build,outroot/'link.stdout',outroot/'link.stderr')
 lrec['input_objects']=[]
 for obj,t in zip(objects,spec['tus']):
  rec=next(x for x in tus if x['role']==t['role']);actual=sha_file(obj)
  lrec['input_objects'].append({'path':str(obj),'role':t['role'],'sha256':actual,'compile_object_sha256':rec['object_sha256'],'match':actual==rec['object_sha256']})
  if actual!=rec['object_sha256']:raise CheckFail('link-input-sha-mismatch:'+t['role'])
 evidence['link']=lrec
 if lr.returncode:raise CheckFail('link-rc')
 binary=build/spec['link']['binary']
 if not binary.exists():raise CheckFail('binary-missing')
 bsha=sha_file(binary);evidence['binary']={'path':str(binary),'sha256':bsha,'bytes':binary.stat().st_size}
 return binary,bsha
def run_scenarios(evidence,frozen,binary,bsha,outroot):
 (outroot/'scenario-logs').mkdir()
 srecs=[];sfail=[]
 for sc in SCENARIOS:
  env=os.environ.copy();env['I9100_EMMC_HISTORICAL_SOURCE']=str(frozen/'assets/i9100-backup/mmcblk0-head1mb.img');env['I9100_PE_EVENT_DUMP']=str(outroot/'scenario-logs'/(sc+'.events.txt'))
  r,rec=runlog([binary,sc],outroot,outroot/'scenario-logs'/(sc+'.stdout'),outroot/'scenario-logs'/(sc+'.stderr'),env=env)
  expected=('PASS emmc-pe '+sc+'\n').encode()
  marker=b'R146_EXPLICIT_LSAN=0\n'
  ok=r.returncode==0 and r.stdout==expected and r.stderr==marker
  evp=outroot/'scenario-logs'/(sc+'.events.txt')
  rec.update({'scenario':sc,'binary_sha256':bsha,'strict_pass':ok,'classification':'normal-explicit-lsan-clean','explicit_lsan_marker_count':r.stderr.count(b'R146_EXPLICIT_LSAN='),'explicit_lsan_result_zero':r.stderr==marker,'stdout_exact_pass_line':r.stdout==expected,'event_log':str(evp),'event_log_sha256':sha_file(evp) if evp.exists() else None})
  if not ok:
   rec['stdout_tail']=r.stdout.decode(errors='replace')[-300:];rec['stderr_tail']=r.stderr.decode(errors='replace')[-500:];sfail.append(sc)
  srecs.append(rec)
 evidence['scenarios']=srecs
 negrecs=[];negfail=[]
 for sc in ['chain-lsan-negative-control']:
  env=os.environ.copy();env['I9100_EMMC_HISTORICAL_SOURCE']=str(frozen/'assets/i9100-backup/mmcblk0-head1mb.img');env['I9100_PE_EVENT_DUMP']=str(outroot/'scenario-logs'/(sc+'.events.txt'))
  r,rec=runlog([binary,sc],outroot,outroot/'scenario-logs'/(sc+'.stdout'),outroot/'scenario-logs'/(sc+'.stderr'),env=env)
  lines=r.stderr.splitlines();marks=[x for x in lines if x.startswith(b'R146_EXPLICIT_LSAN=')]
  leaknum=None
  if marks:
   try:leaknum=int(marks[0].split(b'=',1)[1])
   except Exception:leaknum=None
  ok=r.returncode!=0 and b'PASS emmc-pe' not in r.stdout and len(marks)==1 and leaknum not in (None,0) and b'leaked in' in r.stderr
  rec.update({'scenario':sc,'binary_sha256':bsha,'expected_leak_rejected':ok,'classification':'expected-leak-rejected','explicit_lsan_marker_count':len(marks),'explicit_lsan_result':leaknum,'stdout':r.stdout.decode(errors='replace'),'stderr_tail':r.stderr.decode(errors='replace')[-800:]})
  if not ok:negfail.append(sc)
  negrecs.append(rec)
 evidence['negative_controls']=negrecs
 evidence['summary']={'total':len(SCENARIOS),'pass':len(SCENARIOS)-len(sfail),'failed':sfail,'negative_controls_total':1,'negative_controls_pass':1-len(negfail),'negative_controls_failed':negfail,'strict_pass_line':True,'explicit_lsan_once_per_process':True,'stderr_exact_lsan_zero_marker_required':True,'asan_ubsan_enabled':True,'exactly_38_tus':True,'observer_wrappers_replace_original_objects':True,'host_only_not_kernel_link':True}
 if sfail:raise CheckFail('scenarios:'+','.join(sfail))
 if negfail:raise CheckFail('negative-controls:'+','.join(negfail))
def perform(evidence,frozen,closure,spec,rules,outroot):
 fresh=fresh_apply(evidence,frozen,outroot)
 extract_and_compare(evidence,frozen,fresh,outroot)
 build,tus,verification=compile_all(evidence,frozen,closure,spec,outroot)
 binary,bsha=link_binary(evidence,build,spec,tus,outroot)
 be={'round':'R146','tus':tus,'independent_verification':verification,'link':evidence['link'],'binary':evidence['binary'],'exactly_38_tus':True}
 write_text(outroot/'build-evidence.json',json.dumps(be,indent=1,sort_keys=True)+'\n')
 evidence['build_evidence_file']={'path':str(outroot/'build-evidence.json'),'sha256':sha_file(outroot/'build-evidence.json'),'bytes':(outroot/'build-evidence.json').stat().st_size}
 run_scenarios(evidence,frozen,binary,bsha,outroot)
def main(argv=None):
 ap=argparse.ArgumentParser();ap.add_argument('--outroot',required=True);ap.add_argument('--fixture-root',default=None);args=ap.parse_args(argv)
 try:
  outroot=validate_outroot(args.outroot);fixture=validate_fixture_root(args.fixture_root);env=validate_env()
  cpath=ROUND/'input-closure.json'
  if not cpath.exists():raise CheckFail('input-closure-missing')
  cbytes=open(cpath,'rb').read()
  if sha_bytes(cbytes)!=INPUT_CLOSURE_SHA256:raise CheckFail('input-closure-sha-drift')
  input_root=PROJECT_ROOT;fixture_mode=False
  if fixture is not None:
   fcl=fixture/'input-closure.json'
   if not fcl.exists() or open(fcl,'rb').read()!=cbytes:raise CheckFail('fixture-closure-not-identical')
   input_root=fixture;fixture_mode=True
  closure,inputs=validate_closure(input_root,cbytes)
  spec=validate_build_spec(load_json(input_root/BUILD_SPEC_KEY));rules=validate_extraction_rules(load_json(input_root/EXTRACTION_RULES_KEY))
 except CheckFail as e:print('ROOTCHAIN-CHECK-FAIL',str(e));return 1
 except Exception as e:print('ROOTCHAIN-CHECK-FAIL preflight-unexpected:'+repr(e));return 1
 try:os.mkdir(outroot)
 except Exception as e:print('ROOTCHAIN-CHECK-FAIL outroot-mkdir:'+str(e));return 1
 write_bytes(outroot/'input-closure.json',cbytes)
 checker_bytes=open(Path(__file__),'rb').read();write_bytes(outroot/'checker-copy.py',checker_bytes)
 evidence={'round':'R146','checker':'xnu-S2I9100/port-tests/check_i9100_emmc_rootchain.py','checker_copy':{'path':str(outroot/'checker-copy.py'),'sha256':sha_bytes(checker_bytes),'bytes':len(checker_bytes),'byte_equal_to_invoked_checker':open(outroot/'checker-copy.py','rb').read()==checker_bytes},'input_closure_sha256':INPUT_CLOSURE_SHA256,'input_closure_copy':{'path':str(outroot/'input-closure.json'),'sha256':sha_file(outroot/'input-closure.json'),'bytes':(outroot/'input-closure.json').stat().st_size,'byte_equal_to_validated_closure':open(outroot/'input-closure.json','rb').read()==cbytes},'input_count':len(closure['files']),'inputs':inputs,'outroot':str(outroot),'fixture_mode':fixture_mode,'fixture_root':str(fixture) if fixture else None,'sanitizer_environment':env,'host_only_not_kernel_link':True}
 try:
  frozen,copied=copy_frozen(input_root,closure,outroot);evidence['frozen_input_copies']=copied;perform(evidence,frozen,closure,spec,rules,outroot)
 except CheckFail as e:
  evidence['failure']=str(e);write_text(outroot/'check-report.json',json.dumps(evidence,indent=1,sort_keys=True)+'\n');print('ROOTCHAIN-CHECK-FAIL',str(e));return 1
 except Exception as e:
  evidence['failure']='unexpected:'+repr(e);write_text(outroot/'check-report.json',json.dumps(evidence,indent=1,sort_keys=True)+'\n');print('ROOTCHAIN-CHECK-FAIL','unexpected:'+repr(e));return 1
 write_text(outroot/'check-report.json',json.dumps(evidence,indent=1,sort_keys=True)+'\n')
 print('ROOTCHAIN-MODEL 30/30 PASS')
 print('ROOTCHAIN-LSAN-NEGATIVE-CONTROL PASS')
 print('ROOTCHAIN-CHECK-PASS')
 return 0
if __name__=='__main__':sys.exit(main())
