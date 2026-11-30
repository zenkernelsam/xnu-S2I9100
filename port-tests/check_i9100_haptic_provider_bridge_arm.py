#!/usr/bin/env python3
"""Real ARMv7 compile + single-slot comparison-link evidence for the R182 haptic
provider bridge, aligned with the R174 sensor-owner formal review standard.
Comparison kernel only: not current mainline, not zImage, NOT_DEPLOYABLE.

Three modes: builder (default, requires I9100_CPU_CAPPED=1 envelope),
--verify-report <evidence.json> (pure re-verification, zero compile),
--verify-object <object> --object-kind bridge|staged-pe (pure object audit).
Wave-2 binding: no relay round exists for this unsupervised run; the builder
binds to the wave8 round task instead of a relay task.json (see runbook).
"""
import argparse,contextlib,io,json,os,re,shlex,sys,time
from pathlib import Path
sys.dont_write_bytecode=True
sys.path.insert(0,str(Path(__file__).resolve().parent))
import check_i9100_audio_bridge_pe_arm as arm

ROOT=Path('/root/i9100d')
WT=Path('/mnt/d/Desktop/Git/ios-samsung-i9100/_worktrees/peripherals/xnu-S2I9100')
PLATFORM=WT/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
BUILD=ROOT/'xnu-S2I9100/BUILD/obj/RELEASE_ARM_EXYNOS4210_I9100'
TEMPLATE=ROOT/'xnu-S2I9100/out/automation/control-20261123-030423/compile-commands.json'
LINKFLAGS=ROOT/'xnu-S2I9100/out/automation/control-20261116-123700/link-flags.txt'
R168_EVIDENCE=ROOT/'_relay/runs/devin-wave2-20261130/haptic-owner-arm-work-20261130T025859Z-734/haptic-owner-arm-evidence.json'
WAVE2_MANIFEST=ROOT/'_relay/rounds/R182/task.json'
WAVE2_OUTROOT=ROOT/'_relay/runs/devin-wave8-20261130'
OWNER_CPP=PLATFORM/'i9100_haptic_provider_bridge.cpp'
OWNER_H=PLATFORM/'i9100_haptic_provider_bridge.h'
EXPECTED_OWNER_CPP='bb28e2f2242215608942c295b7f8293af3c3b014e4bcd26d258032e669d42180'
EXPECTED_OWNER_H='69ede4d41de7b4ecd2e45f52acf5ba254b547ad880d13888203cc58982468b2d'
EXPECTED_R168_KERNEL='3c4cd4779779c8483c796dcb36913e37494d9e4a9e392973a6801436afc2bc0d'
REQUIRED_SCOPE={
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_haptic_provider_bridge.h',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_haptic_provider_bridge.cpp',
 'port-tests/i9100_haptic_provider_bridge_test.cpp',
 'port-tests/check_i9100_haptic_provider_bridge.py',
 'port-tests/check_i9100_haptic_provider_bridge_arm.py',
 'port-tests/i9100_haptic_provider_bridge_arm.json',
 'port-tests/i9100_haptic_provider_bridge_staged_pe.patch'}
OWNER_APIS=['_i9100_haptic_provider_bridge_register','_i9100_haptic_provider_bridge_start','_i9100_haptic_provider_bridge_status','_i9100_haptic_provider_bridge_service_retain','_i9100_haptic_provider_bridge_close','_i9100_haptic_provider_bridge_unregister','_i9100_haptic_provider_bridge_boot']
WORKER_APIS=['_i9100_haptic_worker_create','_i9100_haptic_worker_pulse','_i9100_haptic_worker_stop','_i9100_haptic_worker_destroy','_i9100_haptic_worker_status']
NATIVE_APIS=['_i9100_peripheral_parent_borrow','_i9100_peripheral_parent_release']
HOOKS=['I9100_HAPTIC_OWNER_MODEL_HOOK','i9100_als_owner_model_hook','HOST_TEST']
sha=arm.sha;sha_bytes=arm.sha_bytes;utc=arm.utc;write=arm.write;text=arm.text;mntify=arm.mntify;run=arm.run

def validate_context(out_root):
 if os.environ.get('I9100_CPU_CAPPED')!='1':raise ValueError('I9100_CPU_CAPPED=1 required')
 if os.environ.get('I9100_PURE_VERIFY_ONLY')=='1':raise ValueError('pure-verify-only environment refuses builder entry')
 canonical=Path(out_root).resolve() if out_root else WAVE2_OUTROOT.resolve()
 if canonical!=WAVE2_OUTROOT.resolve():raise ValueError('out root must be the wave8 evidence root')
 task=json.loads(WAVE2_MANIFEST.read_text())
 if task.get('task')!='R182-haptic-provider-bridge' or set(task.get('scope',{}).get('xnu-S2I9100',[]))!=REQUIRED_SCOPE:
  raise ValueError('wave8 round task mismatch')
 return canonical,task

def kernel_summary(path):
 if not Path(path).exists():return {'macho32':False}
 m=arm.macho_symbols(path);syms=m.get('symbols',[])
 def anydef(n):return any(x['name']==n and x.get('function_defined') for x in syms)
 z=dict(m);z.pop('symbols',None)
 z.update(owner_defined={x:anydef(x) for x in OWNER_APIS},worker_defined={x:anydef(x) for x in WORKER_APIS},
  native_defined={x:anydef(x) for x in NATIVE_APIS},bridge_defined={x:anydef(x) for x in arm.BRIDGE_APIS},
  pe_defined={x:anydef(x) for x in arm.PE_METHODS},
  host_hooks=sorted(x['name'] for x in syms for h in HOOKS if h in x['name']))
 return z

def object_validation(path):
 if not Path(path).is_file():return {'valid':False,'error':'missing'}
 m=arm.macho_symbols(path);syms=m.get('symbols',[])
 defnames={s['name'] for s in syms if s.get('defined')}
 undef=sorted(s['name'] for s in syms if not s.get('defined'))
 hooks=sorted(s['name'] for s in syms for h in HOOKS if h in s['name'])
 apis={x:(x in defnames) for x in OWNER_APIS}
 valid=bool(m.get('macho32') and m.get('cputype_arm12') and all(apis.values()) and not hooks)
 return {'valid':valid,'macho32':m.get('macho32'),'cputype_arm12':m.get('cputype_arm12'),
  'owner_apis_defined':apis,'host_hooks':hooks,'undefined_count':len(undef),
  'required_undefined_references':undef}

def dep_recheck(snap,dpath,cwd):
 d=arm.depkeys_readonly(dpath,cwd);keys=set(snap.get('dependencies',{}))
 return {'raw_unique_count':d['unique_count'],'raw_token_count':d['token_count'],'report_count':len(keys),'keys_equal':d['keys']==keys,'errors':d['errors']}

def norm_report_path(s):return s.replace('\\','/')

def verify_report(path):
 try:
  p=Path(path);e=json.loads(p.read_text());checks={};details={}
  checks['report_pass']=e.get('result')=='PASS'
  checks['artifact_root_matches_report']=norm_report_path(e.get('outroot','/missing'))==norm_report_path(os.path.realpath(str(p.parent)))
  details['artifact_root_matches_report']=checks['artifact_root_matches_report']
  ci=e.get('control_inputs',{})
  try:checks['frozen_control_hashes']=all(sha(ci[k]['copy'])==ci[k]['copy_sha256']==ci[k]['sha256'] for k in ('compile-commands.json','link-flags.txt','r168-evidence.json'))
  except Exception:checks['frozen_control_hashes']=False
  units=e.get('compile_units',{})
  checks['compile_units_exact_owner']=isinstance(units,dict) and set(units)=={'bridge','staged-pe'}
  si=e.get('source_identity',{})
  checks['source_identity_exact']=sha(OWNER_CPP)==EXPECTED_OWNER_CPP and sha(OWNER_H)==EXPECTED_OWNER_H and si.get('owner_cpp_sha256')==EXPECTED_OWNER_CPP and si.get('owner_h_sha256')==EXPECTED_OWNER_H and si.get('owner_cpp_expected')==EXPECTED_OWNER_CPP and si.get('owner_h_expected')==EXPECTED_OWNER_H and si.get('owner_cpp_match') is True and si.get('owner_h_match') is True
  required={'kind','source','source_sha256','compile_cwd','template_object','command','prescan_command','prescan','compile','object','object_sha256','object_bytes','depfile','depfile_sha256','prescan_depfile','prescan_depfile_sha256','before_snapshot','after_snapshot','dependency_comparison','object_validation','ok'}
  checks['compile_unit_fields_complete']=all(isinstance(u,dict) and required<=set(u) for u in units.values()) if isinstance(units,dict) else False
  for kind,u in units.items():
   for tag,rec in [('prescan',u.get('prescan',{})),('compile',u.get('compile',{}))]:
    checks[kind+'_'+tag+'_rc0']=rec.get('rc')==0
    checks[kind+'_'+tag+'_actual_argv_exact']=rec.get('argv')==(u.get('prescan_command') if tag=='prescan' else u.get('command'))
    for stream in ('stdout','stderr'):
     try:checks[kind+'_'+tag+'_'+stream+'_sha']=sha(rec[stream])==rec.get(stream+'_sha256')
     except Exception:checks[kind+'_'+tag+'_'+stream+'_sha']=False
   try:
    templates=json.loads(Path(ci['compile-commands.json']['copy']).read_text())
    tmpl=next(x for x in templates if x.get('object')==u.get('template_object'))
    expected=arm.adjust_command(tmpl['arguments'],Path(u.get('source','/missing')),Path(u.get('object','/missing')))+['-I'+str(Path(e.get('outroot','/missing'))/'source-stage/platform')]
    checks[kind+'_compile_argv_exact_frozen_template']=u.get('command')==expected
    checks[kind+'_prescan_argv_exact_frozen_template']=u.get('prescan_command')==arm.prescan_command(expected,Path((u.get('prescan_command') or ['/missing'])[-1]))
   except Exception:
    checks[kind+'_compile_argv_exact_frozen_template']=False;checks[kind+'_prescan_argv_exact_frozen_template']=False
   try:
    pe=arm.parse_utc_ns(u.get('prescan',{}).get('ended_utc'));bs=arm.parse_utc_ns(u.get('before_snapshot',{}).get('capture_started_utc'));bc=arm.parse_utc_ns(u.get('before_snapshot',{}).get('capture_complete_utc_before_compile'));cs=arm.parse_utc_ns(u.get('compile',{}).get('started_utc'));ce=arm.parse_utc_ns(u.get('compile',{}).get('ended_utc'));rs=arm.parse_utc_ns(u.get('before_snapshot',{}).get('compile_started_utc'))
    checks[kind+'_utc_capture_compile_order']=None not in (pe,bs,bc,cs,ce,rs) and pe<=bs<=bc<=cs<=ce and rs==cs
   except Exception:checks[kind+'_utc_capture_compile_order']=False
   checks[kind+'_source_sha']=sha(u.get('source','/missing'))==u.get('source_sha256')
   fcs=e.get('frozen_compile_sources',{}).get(kind,{})
   if kind=='bridge':
    checks[kind+'_actual_source_frozen_identity']=u.get('source')==mntify(fcs.get('frozen','/missing')) and sha(u.get('source','/missing'))==EXPECTED_OWNER_CPP==fcs.get('sha256')==u.get('source_sha256')
   else:
    checks[kind+'_actual_source_frozen_identity']=u.get('source')==mntify(fcs.get('frozen','/missing')) and sha(u.get('source','/missing'))==fcs.get('sha256')==u.get('source_sha256') and len(fcs.get('sha256',''))==64
   try:srel,_x=arm.canonical_project_readonly(u.get('source','/missing'),u.get('compile_cwd','/'))
   except Exception:srel=None
   checks[kind+'_actual_source_in_rawdeps']=bool(srel and srel in u.get('before_snapshot',{}).get('dependencies',{}) and srel in u.get('after_snapshot',{}).get('dependencies',{}))
   hdrname='/i9100_haptic_provider_bridge.h' if kind=='bridge' else '/AppleARMPE.h'
   hits=[v for snap in ('before_snapshot','after_snapshot') for kk,v in u.get(snap,{}).get('dependencies',{}).items() if kk.endswith(hdrname)]
   if kind=='bridge':
    checks[kind+'_frozen_header_identity']=bool(hits) and all(v.get('sha256')==EXPECTED_OWNER_H and sha(v.get('copy','/missing'))==v.get('copy_sha256')==EXPECTED_OWNER_H for v in hits)
   else:
    checks[kind+'_frozen_header_identity']=bool(hits) and all(v.get('sha256')==v.get('copy_sha256')==sha(v.get('copy','/missing')) and len(v.get('sha256',''))==64 for v in hits)
   checks[kind+'_object_sha']=sha(u.get('object','/missing'))==u.get('object_sha256')
   if kind=='bridge':
    checks[kind+'_object_valid_recomputed']=object_validation(u.get('object','/missing')).get('valid')
   else:
    psyms=arm.macho_symbols(u.get('object','/missing')).get('symbols',[]) if Path(u.get('object','/missing')).is_file() else []
    checks[kind+'_object_valid_recomputed']=bool(psyms) and any(x['name']=='_i9100_haptic_provider_bridge_boot' and not x.get('defined') for x in psyms) and any(x['name'].startswith('__ZN10AppleARMPE5start') and x.get('defined') for x in psyms)
   for snapname,dkey in [('before_snapshot','prescan_depfile'),('after_snapshot','depfile')]:
    rr=dep_recheck(u.get(snapname,{}),u.get(dkey,'/missing'),u.get('compile_cwd','/'))
    checks[kind+'_'+snapname+'_rawdep_keys']=rr['keys_equal'] and rr['raw_unique_count']==rr['report_count'] and not rr['errors']
    try:checks[kind+'_'+snapname+'_dependency_copy_bytes']=all(sha(v['original'])==v['sha256'] and sha(v['copy'])==v['copy_sha256']==v['sha256'] for v in u.get(snapname,{}).get('dependencies',{}).values())
    except Exception:checks[kind+'_'+snapname+'_dependency_copy_bytes']=False
    details[kind+'_'+snapname+'_rawdep']=rr
   dc=u.get('dependency_comparison',{})
   checks[kind+'_dep_closure_equal']=bool(dc.get('keys_equal') and dc.get('sha_equal') and not dc.get('new_dependencies') and not dc.get('missing_after_compile') and not dc.get('changed_dependencies'))
   cmd=u.get('command') or []
   checks[kind+'_arm_thumb_o1']=all(x in cmd for x in ('--target=armv7-apple-darwin','-mthumb','-O1'))
   checks[kind+'_no_host_hooks']=not any(any(h in x for h in HOOKS) for x in cmd)
  l=e.get('comparison_link',{});ordered=l.get('ordered_inputs',[])
  checks['ordered_888']=len(ordered)==888
  checks['aux2']=len(l.get('aux_inputs',[]))==2
  try:checks['ordered_hashes']=all(Path(x['frozen']).is_file() and sha(x['frozen'])==x['sha256']==x['copy_sha256'] for x in ordered)
  except Exception:checks['ordered_hashes']=False
  try:
   base=json.loads(Path(ci['r168-evidence.json']['copy']).read_text())['comparison_link']
   bo=base['ordered_inputs']
   checks['baseline_order_preserved']=[x['index'] for x in ordered[:887]]==[x['index'] for x in bo]
   checks['baseline_input_hashes']=all(ordered[i]['sha256']==bo[i]['sha256'] for i in range(887) if i!=817)
   checks['owner_slot_887']=ordered[887].get('replacement_kind')=='new-haptic-bridge' and ordered[887]['index']==887
   checks['owner_object_in_slot']=sha(ordered[887]['frozen'])==units['bridge']['object_sha256']
   checks['staged_pe_slot_817']=ordered[817].get('replacement_kind')=='staged-pe-caller' and ordered[817]['index']==817
   checks['staged_pe_object_in_slot']=sha(ordered[817]['frozen'])==units['staged-pe']['object_sha256']
   checks['final_filelist_sha']=sha(l.get('final_filelist','/missing'))==l.get('final_filelist_sha256')
   flags=shlex.split(Path(ci['link-flags.txt']['copy']).read_text().strip().splitlines()[-1])
   uargs=[]
   for sym in arm.BRIDGE_APIS+OWNER_APIS:uargs+=['-Wl,-u,'+sym]
   expected_link=flags+uargs+['-filelist',mntify(l.get('final_filelist','/missing'))]+[x.get('frozen_mnt') for x in l.get('aux_inputs',[])]+['-o',mntify(l.get('kernel','/missing'))]
   checks['link_command_exact_frozen_template']=l.get('command')==expected_link
   checks['link_explicit_retention_symbols']=all('-Wl,-u,'+x in (l.get('command') or []) for x in arm.BRIDGE_APIS+OWNER_APIS)
  except Exception as ex:
   checks['link_command_exact_frozen_template']=False;details['link_error']=repr(ex)
  kern=Path(l.get('kernel','/missing'));ks=kernel_summary(kern) if kern.is_file() else {}
  checks['kernel_sha']=kern.is_file() and sha(kern)==l.get('kernel_sha256')
  checks['kernel_macho_arm_executable']=bool(ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2)
  for key,names in [('owner_defined',OWNER_APIS),('worker_defined',WORKER_APIS),('native_defined',NATIVE_APIS),('bridge_defined',arm.BRIDGE_APIS),('pe_defined',arm.PE_METHODS)]:
   checks['kernel_'+key]=isinstance(ks.get(key),dict) and set(ks[key])==set(names) and all(ks[key].values())
  checks['kernel_no_host_hooks']=not ks.get('host_hooks')
  details['kernel_recomputed']={k:ks.get(k) for k in ('symbol_count','owner_defined','worker_defined','native_defined','host_hooks')}
 except Exception as ex:
  print('HAPTIC-BRIDGE-ARM-VERIFY-FAIL',repr(ex));return 1
 ok=all(checks.values());print('HAPTIC-BRIDGE-ARM-VERIFY-'+('PASS' if ok else 'FAIL'),json.dumps({'checks':checks,'details':details},sort_keys=True))
 return 0 if ok else 1

def staged_pe_object_validation(path):
 if not Path(path).is_file():return {'valid':False,'error':'missing'}
 m=arm.macho_symbols(path);syms=m.get('symbols',[])
 defnames={s['name'] for s in syms if s.get('defined')}
 undef={s['name'] for s in syms if not s.get('defined')}
 hooks=sorted(s['name'] for s in syms for h in HOOKS if h in s['name'])
 boot_ref='_i9100_haptic_provider_bridge_boot' in undef
 pe_start=any(x.startswith('__ZN10AppleARMPE5start') for x in defnames)
 valid=bool(m.get('macho32') and m.get('cputype_arm12') and boot_ref and pe_start and not hooks)
 return {'valid':valid,'macho32':m.get('macho32'),'cputype_arm12':m.get('cputype_arm12'),
  'boot_call_undefined_reference':boot_ref,'pe_start_defined':pe_start,'host_hooks':hooks}

def verify_object_mode(path,kind):
 if kind not in ('bridge','staged-pe'):
  print('HAPTIC-BRIDGE-ARM-OBJECT-VERIFY-FAIL',json.dumps({'path':str(path),'kind':kind,'error':'unknown-object-kind'},sort_keys=True));return 1
 if not Path(path).is_file():v={'valid':False,'error':'missing'}
 elif kind=='bridge':v=object_validation(path)
 else:v=staged_pe_object_validation(path)
 print('HAPTIC-BRIDGE-ARM-OBJECT-VERIFY-'+('PASS' if v.get('valid') else 'FAIL'),json.dumps({'path':str(path),'kind':kind,'sha256':sha(path) if Path(path).is_file() else None,'validation':v},sort_keys=True))
 return 0 if v.get('valid') else 1

def freeze_copy(src,dst,expected=None):
 data=Path(src).read_bytes();write(dst,data)
 return {'source':str(src),'frozen':str(dst),'frozen_mnt':mntify(dst),'bytes':len(data),'sha256':sha_bytes(data),'copy_sha256':sha(dst),'expected_sha256':expected,'baseline_match':expected==sha_bytes(data)}

def write_json(path,obj):text(path,json.dumps(obj,indent=1,sort_keys=True)+'\n')

def negative_controls(out,ev):
 cdir=out/'negative-controls';cdir.mkdir();results=[]
 canonical=out/'haptic-bridge-arm-evidence.json'
 def capture_verify(cp):
  buf=io.StringIO()
  with contextlib.redirect_stdout(buf):rc=verify_report(cp)
  log=cdir/(cp.stem+'.verify.stdout');write(log,buf.getvalue().encode())
  return rc,log
 rc,log=capture_verify(canonical)
 results.append({'name':'canonical-original','control_copy':str(canonical),'verify_log':str(log),'verify_rc':rc,'expected_rc':0,'pass':rc==0})
 def one(name,mutate,object_swap=False):
  data=json.loads(canonical.read_text());mutate(data)
  cp=cdir/(name+'.json')
  if object_swap:
   op=cdir/(name+'.object')
   base=json.loads((out/'controls-copy/r168-evidence.json').read_text()) if (out/'controls-copy/r168-evidence.json').is_file() else None
   write(op,Path(data['compile_units']['bridge']['object']).read_bytes()[:-16]+b'\0'*16)
   data['compile_units']['bridge']['object']=str(op)
   # deliberately keep original object_sha256 so corruption surfaces as owner_object_sha/valid_recomputed false (Gemini wave3 fix)
  write_json(cp,data)
  rc,log=capture_verify(cp)
  results.append({'name':name,'control_copy':str(cp),'verify_log':str(log),'verify_rc':rc,'expected_rc':1,'pass':rc==1})
  return rc
 one('missing-owner-tu',lambda d:d['compile_units'].pop('bridge',None))
 def rawdep(d):
  deps=d['compile_units']['bridge']['before_snapshot']['dependencies'];deps.pop(next(iter(deps)),None)
 one('owner-rawdep-entry-missing',rawdep)
 one('wrong-owner-identity-f75',lambda d:d['source_identity'].update(owner_cpp_sha256='0'*64,owner_cpp_match=True))
 def utcmut(d):
  d['compile_units']['bridge']['compile']['started_utc']=d['compile_units']['bridge']['compile']['ended_utc']
  d['compile_units']['bridge']['before_snapshot']['capture_complete_utc_before_compile']=d['compile_units']['bridge']['compile']['ended_utc']
 one('utc-order-violation-f76',utcmut)
 def ordermut(d):
  a,b=d['comparison_link']['ordered_inputs'][0],d['comparison_link']['ordered_inputs'][1]
  d['comparison_link']['ordered_inputs'][0],d['comparison_link']['ordered_inputs'][1]=b,a
 one('wrong-preserved-input-order',ordermut)
 def flagsmut(d):
  cmd=d['comparison_link']['command'];sym='-Wl,-u,'+OWNER_APIS[0]
  d['comparison_link']['command']=[x for x in cmd if x!=sym]
 one('missing-owner-retention-flag',flagsmut)
 one('owner-object-corrupted',lambda d:None,True)
 def pe_corrupt(d):
  op=cdir/'staged-pe-object-corrupted.object'
  write(op,Path(d['compile_units']['staged-pe']['object']).read_bytes()[:-16]+b'\0'*16)
  d['compile_units']['staged-pe']['object']=str(op)
  # deliberately keep original object_sha256 so corruption surfaces as staged-pe object sha/recompute false
 one('staged-pe-object-corrupted',pe_corrupt)
 ok=all(x['pass'] for x in results)
 return {'results':results,'ok':ok,'canonical_rc':results[0]['verify_rc'],'negative_controls_count':len(results)-1,'negative_controls_rc1_count':sum(1 for x in results[1:] if x['verify_rc']==1),'note':'mutations are JSON/object copies only; zero deletion'}

def main(argv=None):
 ap=argparse.ArgumentParser(description=__doc__)
 ap.add_argument('--out-root');ap.add_argument('--verify-report');ap.add_argument('--verify-object');ap.add_argument('--object-kind')
 a=ap.parse_args(argv)
 if a.verify_report:return verify_report(a.verify_report)
 if a.verify_object:return verify_object_mode(a.verify_object,a.object_kind)
 try:canonical,task=validate_context(a.out_root)
 except Exception as e:print('HAPTIC-BRIDGE-ARM-CHECK-REFUSED',e);return 2
 stamp=time.strftime('%Y%m%dT%H%M%SZ',time.gmtime())+'-'+str(os.getpid())
 out=canonical/('haptic-bridge-arm-work-'+stamp);out.mkdir(parents=False,exist_ok=False)
 logs=out/'logs';objects=out/'objects';stage=out/'source-stage';depcopy=out/'dependency-copy';frozen=out/'frozen-final';faux=out/'frozen-aux'
 for d in (logs,objects,stage,depcopy,frozen,faux):d.mkdir(parents=True,exist_ok=True)
 ev={'wave':'devin-wave8-20261130','started_utc':utc(),'outroot':str(out),'zero_delete':True,'result':'INCOMPLETE','violations':[],
     'boundary':'comparison kernel only; not current mainline; not zImage; NOT_DEPLOYABLE'}
 try:
  for required in (TEMPLATE,LINKFLAGS,R168_EVIDENCE,OWNER_CPP,OWNER_H):
   if not required.is_file():raise RuntimeError('required control missing '+str(required))
  ev['source_identity']={'owner_cpp_sha256':sha(OWNER_CPP),'owner_cpp_expected':EXPECTED_OWNER_CPP,'owner_cpp_match':sha(OWNER_CPP)==EXPECTED_OWNER_CPP,
   'owner_h_sha256':sha(OWNER_H),'owner_h_expected':EXPECTED_OWNER_H,'owner_h_match':sha(OWNER_H)==EXPECTED_OWNER_H}
  if not all(v for k,v in ev['source_identity'].items() if k.endswith('_match')):raise RuntimeError('source identity mismatch')
  (stage/'controls').mkdir(parents=True)
  ev['control_inputs']={}
  for n,p in [('compile-commands.json',TEMPLATE),('link-flags.txt',LINKFLAGS),('r168-evidence.json',R168_EVIDENCE)]:
   cp=stage/'controls'/n;write(cp,p.read_bytes());ev['control_inputs'][n]={'original':str(p),'copy':str(cp),'sha256':sha(p),'copy_sha256':sha(cp),'bytes':p.stat().st_size}
  platform_files=[]
  for p in sorted(PLATFORM.iterdir()):
   if p.is_file() and p.suffix in ('.h','.cpp','.inc'):
    dst=stage/'platform'/p.name;write(dst,p.read_bytes());platform_files.append({'source':str(p),'stage':str(dst),'sha256':sha(p),'bytes':p.stat().st_size})
  owner_src=stage/'platform/i9100_haptic_provider_bridge.cpp'
  ev['platform_stage_count']=len(platform_files)
  # staged PE caller: verbatim copy of AppleARMPE.cpp inside the stage tree
  # plus exactly one boot call site - live files are never touched
  pe_live=PLATFORM/'AppleARMPE.cpp'
  pe_text=pe_live.read_text()
  anchor='    registerService();'
  assert anchor in pe_text and 'i9100_haptic_provider_bridge_boot' not in pe_text
  decl='extern "C" int i9100_haptic_provider_bridge_boot(class IOService *);\n\n'
  call=anchor+'\n\n    /* staged R182 caller: boot the registered haptic provider bridge.\n     * default-OFF bridge: bounded no-op without registered provider+boot-arg. */\n    i9100_haptic_provider_bridge_boot(this);'
  pe_staged=decl+pe_text.replace(anchor,call,1)
  pe_src=stage/'platform/AppleARMPE_staged.cpp'
  write(pe_src,pe_staged.encode())
  ev['frozen_compile_sources']={'bridge':{'source':str(OWNER_CPP),'frozen':str(owner_src),'sha256':sha(owner_src)},
   'staged-pe':{'source':str(pe_live),'frozen':str(pe_src),'sha256':sha(pe_src),'staged_from_sha256':sha(pe_live),'transformation':'verbatim copy + extern decl + one boot call after registerService(); live AppleARMPE.cpp untouched'}}
  cwd=BUILD/'iokit/RELEASE';env=dict(os.environ);env['PATH']=str(ROOT/'assets/i9100-toolchain/bin')+':'+env.get('PATH','')
  env.update(TC=str(ROOT/'assets/i9100-toolchain'),SDKROOT='/',LD64_WRAPPER=str(ROOT/'assets/i9100-toolchain/bin/ld64'),SRCROOT=str(WT),OBJROOT=str(WT/'BUILD/obj'),SYMROOT=str(WT/'BUILD/sym'),DSTROOT=str(WT/'BUILD/dst'),KERNEL_CONFIG='RELEASE',ARCH_CONFIG='ARM',MACHINE_CONFIG='EXYNOS4210_I9100',TARGET_CONFIGS='RELEASE ARM EXYNOS4210_I9100',TARGET=str(BUILD))
  gc={};units={}
  units['bridge']=arm.compile_one('bridge',owner_src,'iokit/IOS7I9100SDMMC.cpo',objects/'i9100_haptic_provider_bridge.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  units['bridge']['object_validation']=object_validation(units['bridge']['object'])
  if units['bridge']['object_validation'].get('valid') and not units['bridge']['compile']['rc'] and not units['bridge']['prescan']['rc']:
   units['bridge']['ok']=True
  units['staged-pe']=arm.compile_one('staged-pe',pe_src,'iokit/IOS7I9100SDMMC.cpo',objects/'AppleARMPE_staged.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  pe_syms=arm.macho_symbols(units['staged-pe']['object']).get('symbols',[]) if Path(units['staged-pe']['object']).is_file() else []
  boot_ref=any(x['name']=='_i9100_haptic_provider_bridge_boot' and not x.get('defined') for x in pe_syms)
  pe_start=any(x['name'].startswith('__ZN10AppleARMPE5start') and x.get('defined') for x in pe_syms)
  units['staged-pe']['object_validation']={'valid':bool(boot_ref and pe_start),'boot_call_referenced':boot_ref,'pe_start_defined':pe_start}
  if units['staged-pe']['object_validation'].get('valid') and not units['staged-pe']['compile']['rc'] and not units['staged-pe']['prescan']['rc']:
   units['staged-pe']['ok']=True
  ev['compile_units']=units;ev['dependency_copy_count']=len(gc)
  bad=[k for k,u in units.items() if not u.get('ok')]
  if bad:ev['violations'].append('compile-validation:'+','.join(bad));raise RuntimeError('real ARM compile validation failed')
  base=json.loads((stage/'controls/r168-evidence.json').read_text())['comparison_link']
  bo=base['ordered_inputs'];ba=base['aux_inputs']
  if len(bo)!=887 or len(ba)!=2 or base.get('kernel_sha256')!=EXPECTED_R168_KERNEL:raise RuntimeError('R168 baseline identity/count mismatch')
  ordered=[]
  for x in bo:
   if x['index']==817:
    # staged-pe replacement: the caller-patched AppleARMPE object takes the
    # real object's slot; the baseline original is never present in the link
    dst=frozen/'0817-AppleARMPE_staged.cpp.cpo'
    rec=freeze_copy(units['staged-pe']['object'],dst,sha(units['staged-pe']['object']))
    rec.update(index=817,baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'),replacement_kind='staged-pe-caller',replaced_baseline_sha256=x['sha256'])
    ordered.append(rec);continue
   dst=frozen/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1])
   rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'),replacement_kind='baseline')
   ordered.append(rec)
  odst=frozen/'0887-i9100_haptic_provider_bridge.cpp.cpo'
  orec=freeze_copy(units['bridge']['object'],odst,sha(units['bridge']['object']))
  orec.update(index=887,baseline_source=None,replacement_kind='new-haptic-bridge');ordered.append(orec)
  aux=[]
  for x in ba:
   dst=faux/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1])
   rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'))
   aux.append(rec)
  if sum(1 for x in ordered[:887] if x['replacement_kind'] in ('baseline','new-haptic-owner') and x['baseline_match'])!=886 or sum(1 for x in aux if x['baseline_match'])!=2:
   ev['violations'].append('baseline-copy-drift')
  providers={}
  for rec in ordered[:887]:
   for s in arm.macho_symbols(rec['frozen']).get('symbols',[]):
    if s['name'] in WORKER_APIS+NATIVE_APIS and s.get('defined') and s['name'] not in providers:
     providers[s['name']]={'index':rec['index'],'input':rec['frozen'],'sha256':rec['sha256']}
  missing=[x for x in WORKER_APIS+NATIVE_APIS if x not in providers]
  final_list=out/'link.filelist';text(final_list,'\n'.join(x['frozen_mnt'] for x in ordered)+'\n')
  flags=shlex.split((stage/'controls/link-flags.txt').read_text().strip().splitlines()[-1])
  kernel=out/'mach_kernel-haptic-bridge.sys';auxargs=[x['frozen_mnt'] for x in aux]
  uargs=[]
  for sym in arm.BRIDGE_APIS+OWNER_APIS:uargs+=['-Wl,-u,'+sym]
  linkcmd=flags+uargs+['-filelist',mntify(final_list)]+auxargs+['-o',mntify(kernel)]
  lr=run(linkcmd,BUILD,logs,'als-owner-comparison-link',env)
  ks=kernel_summary(kernel)
  ev['comparison_link']={'baseline_source':str(R168_EVIDENCE),'baseline_kernel_sha256':base.get('kernel_sha256'),
   'ordered_inputs':ordered,'ordered_input_count':len(ordered),'aux_inputs':aux,'final_filelist':str(final_list),
   'final_filelist_sha256':sha(final_list),'baseline_providers':providers,'missing_baseline_providers':missing,
   'command':linkcmd,'u_retention':'inherit seven audio bridge retentions and explicitly retain seven haptic provider bridge public APIs because no production caller exists yet',
   'run':lr,'kernel':str(kernel),'kernel_exists':kernel.exists(),'kernel_sha256':sha(kernel) if kernel.exists() else None,
   'kernel_bytes':kernel.stat().st_size if kernel.exists() else 0,'kernel_symbols':ks}
  okkern=bool(kernel.exists() and ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2
   and all(ks.get('owner_defined',{}).values()) and all(ks.get('worker_defined',{}).values()) and all(ks.get('native_defined',{}).values())
   and all(ks.get('bridge_defined',{}).values()) and all(ks.get('pe_defined',{}).values()) and not ks.get('host_hooks'))
  if lr['rc'] or not kernel.exists() or len(ordered)!=888 or len(aux)!=2 or missing or not okkern:
   ev['violations'].append('comparison-link-validation')
  ev['result']='PASS' if not ev['violations'] else 'FAIL'
 except Exception as e:
  ev['result']='FAIL';ev['error']=repr(e)
  if 'exception' not in ev['violations']:ev['violations'].append('exception')
 ev['finished_utc']=utc();write_json(out/'haptic-bridge-arm-evidence.json',ev)
 if ev['result']=='PASS':
  vrc=verify_report(out/'haptic-bridge-arm-evidence.json')
  ev['pure_verify']={'report':str(out/'haptic-bridge-arm-evidence.json'),'rc':vrc}
  ev['negative_controls']=negative_controls(out,ev)
  write_json(out/'haptic-bridge-arm-evidence.json',ev)
  if vrc or not ev['negative_controls']['ok']:
   ev['result']='FAIL';write_json(out/'haptic-bridge-arm-evidence.json',ev)
 print('HAPTIC-BRIDGE-ARM-CHECK-'+ev['result']);print('EVIDENCE',out)
 return 0 if ev['result']=='PASS' else 1
if __name__=='__main__':sys.exit(main())
