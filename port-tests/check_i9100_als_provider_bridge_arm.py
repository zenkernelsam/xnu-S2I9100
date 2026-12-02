#!/usr/bin/env python3
"""Real ARMv7 compile + comparison-link evidence for the R189 ALS provider
bridge registration facade over the R183 ALS platform owner.
The ALS owner object was never mainstreamed from the wave7 parallel
lineage, so this chain adds two objects: the owner at slot 893 and the
bridge at slot 894 (895 inputs over the 893-entry R188 baseline), aligned with the R184A formal
review standard. Comparison kernel only: not current mainline, not zImage,
NOT_DEPLOYABLE.

Three modes: builder (default, requires I9100_CPU_CAPPED=1 envelope),
--verify-report <evidence.json> (pure re-verification, zero compile),
--verify-object <object> --object-kind owner|bridge|share (pure object audit).
Wave-10 binding: the builder binds to the R189 round task.json.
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
R188_EVIDENCE=ROOT/'_relay/runs/devin-wave10-20261130/wifibridge-arm-work-20261201T043059Z-219298/wifibridge-arm-evidence.json'
WAVE2_MANIFEST=ROOT/'_relay/rounds/R189/task.json'
WAVE2_OUTROOT=ROOT/'_relay/runs/devin-wave10-20261130'
OWNER_CPP=PLATFORM/'i9100_als_platform_owner.cpp'
OWNER_H=PLATFORM/'i9100_als_platform_owner.h'
EXPECTED_OWNER_CPP='036b3cea8aa610c635c6a0b6bdf3802548587f8678212dd69a0e1fd099956d4b'
EXPECTED_OWNER_H='cbb1650be3e7df28415bf4179855c5589daf59d8964e59f7efecf8a2e2617b3a'
SHARE_CPP=PLATFORM/'i9100_radio_share.cpp'
SHARE_H=PLATFORM/'i9100_radio_share.h'
EXPECTED_SHARE_CPP='8f1ba3eb0fe1ea630d3e4a40b02af40381549d38a763208a27c1120ac9ebdb98'
EXPECTED_SHARE_H='f4d6f318ff0fa1ebbae64fadd86a5be28836767f46e2433fcbc7428fce69a705'
WSA_FROZEN=ROOT/'_relay/runs/devin-wave9b-20261130/wsa-arm-work-20261130T162805Z-55592/frozen-final/0887-i9100_wireless_supply_arbiter.cpp.cpo'
EXPECTED_WSA_OBJECT='c104bad46817caf985cb8bd60457c873ba84dd6c22e31e8880f0fffe2fbdfbe2'
EXPECTED_R188_KERNEL='72cf6b3f84d1a2bd7b78c26c6176aff1751977d9dd3d891ae55c1a4f33d4fa58'
BRIDGE_CPP=PLATFORM/'i9100_als_provider_bridge.cpp'
BRIDGE_H=PLATFORM/'i9100_als_provider_bridge.h'
EXPECTED_BRIDGE_CPP='2576e46622fb8da3831cb3f40c06c9a7691317f40e587293e331da14322c66b3'
EXPECTED_BRIDGE_H='9bbd4d165667849f0d52f85985dae1786266d49243f0a73a9be4564ea21a0a5c'
REQUIRED_SCOPE={
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_als_provider_bridge.h',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_als_provider_bridge.cpp',
 'port-tests/i9100_als_provider_bridge_test.cpp',
 'port-tests/check_i9100_als_provider_bridge.py',
 'port-tests/check_i9100_als_provider_bridge_arm.py'}
OWNER_APIS=['_i9100_wifi_platform_owner_open','_i9100_wifi_platform_owner_start','_i9100_wifi_platform_owner_stop','_i9100_wifi_platform_owner_status','_i9100_wifi_platform_owner_close']
WIFI_BRIDGE_APIS=['_i9100_wifi_provider_bridge_register','_i9100_wifi_provider_bridge_start','_i9100_wifi_provider_bridge_status','_i9100_wifi_provider_bridge_service_retain','_i9100_wifi_provider_bridge_close','_i9100_wifi_provider_bridge_unregister','_i9100_wifi_provider_bridge_boot']
ALS_OWNER_APIS=['_i9100_als_platform_owner_open','_i9100_als_platform_owner_start','_i9100_als_platform_owner_step','_i9100_als_platform_owner_read','_i9100_als_platform_owner_status','_i9100_als_platform_owner_stop','_i9100_als_platform_owner_close']
ALS_BRIDGE_APIS=['_i9100_als_provider_bridge_register','_i9100_als_provider_bridge_start','_i9100_als_provider_bridge_status','_i9100_als_provider_bridge_service_retain','_i9100_als_provider_bridge_close','_i9100_als_provider_bridge_unregister','_i9100_als_provider_bridge_boot']
UNIT_META={'owner':{'ecpp':EXPECTED_OWNER_CPP,'eh':EXPECTED_OWNER_H,'suffix':'/i9100_als_platform_owner.h'},
           'bridge':{'ecpp':EXPECTED_BRIDGE_CPP,'eh':EXPECTED_BRIDGE_H,'suffix':'/i9100_als_provider_bridge.h'}}
BT_BRIDGE_APIS=['_i9100_bt_provider_bridge_register','_i9100_bt_provider_bridge_start','_i9100_bt_provider_bridge_status','_i9100_bt_provider_bridge_service_retain','_i9100_bt_provider_bridge_close','_i9100_bt_provider_bridge_unregister','_i9100_bt_provider_bridge_boot']
BT_OWNER_APIS=['_i9100_bt_platform_owner_open','_i9100_bt_platform_owner_start','_i9100_bt_platform_owner_stop','_i9100_bt_platform_owner_status','_i9100_bt_platform_owner_close']
SHARE_APIS=['_i9100_radio_share_acquire','_i9100_radio_share_radio','_i9100_radio_share_status','_i9100_radio_share_release']
WORKER_APIS=[]
NATIVE_APIS=['_i9100_peripheral_parent_borrow','_i9100_peripheral_parent_release','_i9100_bcm_fw_kernel_sha256']
HOOKS=['I9100_HAPTIC_OWNER_MODEL_HOOK','i9100_wsa_model_hook','i9100_bt_owner_model_hook','i9100_radio_share_model_hook','I9100_WIFI_OWNER_MODEL_HOOK','i9100_wifi_owner_model_hook','i9100_wifi_bridge_model','i9100_als_owner_model_hook','i9100_als_bridge_model','I9100_ALS_OWNER_MODEL_HOOK','HOST_TEST']
sha=arm.sha;sha_bytes=arm.sha_bytes;utc=arm.utc;write=arm.write;text=arm.text;mntify=arm.mntify;run=arm.run

def validate_context(out_root):
 if os.environ.get('I9100_CPU_CAPPED')!='1':raise ValueError('I9100_CPU_CAPPED=1 required')
 if os.environ.get('I9100_PURE_VERIFY_ONLY')=='1':raise ValueError('pure-verify-only environment refuses builder entry')
 canonical=Path(out_root).resolve() if out_root else WAVE2_OUTROOT.resolve()
 if canonical!=WAVE2_OUTROOT.resolve():raise ValueError('out root must be the wave10 evidence root')
 task=json.loads(WAVE2_MANIFEST.read_text())
 if task.get('task')!='R189-als-provider-bridge' or set(task.get('scope',{}).get('xnu-S2I9100',[]))!=REQUIRED_SCOPE:
  raise ValueError('wave10 round task mismatch')
 return canonical,task

def kernel_summary(path):
 if not Path(path).exists():return {'macho32':False}
 m=arm.macho_symbols(path);syms=m.get('symbols',[])
 def anydef(n):return any(x['name']==n and x.get('function_defined') for x in syms)
 z=dict(m);z.pop('symbols',None)
 z.update(owner_defined={x:anydef(x) for x in OWNER_APIS},bt_owner_defined={x:anydef(x) for x in BT_OWNER_APIS},share_defined={x:anydef(x) for x in SHARE_APIS},worker_defined={x:anydef(x) for x in WORKER_APIS},
  native_defined={x:anydef(x) for x in NATIVE_APIS},bridge_defined={x:anydef(x) for x in arm.BRIDGE_APIS},bt_bridge_defined={x:anydef(x) for x in BT_BRIDGE_APIS},wifi_bridge_defined={x:anydef(x) for x in WIFI_BRIDGE_APIS},als_owner_defined={x:anydef(x) for x in ALS_OWNER_APIS},als_bridge_defined={x:anydef(x) for x in ALS_BRIDGE_APIS},
  pe_defined={x:anydef(x) for x in arm.PE_METHODS},
  host_hooks=sorted(x['name'] for x in syms for h in HOOKS if h in x['name']))
 return z

def object_validation(path,kind='owner'):
 if not Path(path).is_file():return {'valid':False,'error':'missing'}
 m=arm.macho_symbols(path);syms=m.get('symbols',[])
 defnames={s['name'] for s in syms if s.get('defined')}
 undef=sorted(s['name'] for s in syms if not s.get('defined'))
 hooks=sorted(s['name'] for s in syms for h in HOOKS if h in s['name'])
 want=SHARE_APIS if kind=='share' else (ALS_OWNER_APIS if kind=='owner' else ALS_BRIDGE_APIS)
 apis={x:(x in defnames) for x in want}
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
  try:checks['frozen_control_hashes']=all(sha(ci[k]['copy'])==ci[k]['copy_sha256']==ci[k]['sha256'] for k in ('compile-commands.json','link-flags.txt','r188-evidence.json'))
  except Exception:checks['frozen_control_hashes']=False
  units=e.get('compile_units',{})
  checks['compile_units_exact_owner']=isinstance(units,dict) and set(units)=={'owner','bridge'}
  si=e.get('source_identity',{})
  checks['source_identity_exact']=sha(OWNER_CPP)==EXPECTED_OWNER_CPP and sha(OWNER_H)==EXPECTED_OWNER_H and sha(BRIDGE_CPP)==EXPECTED_BRIDGE_CPP and sha(BRIDGE_H)==EXPECTED_BRIDGE_H and sha(SHARE_CPP)==EXPECTED_SHARE_CPP and sha(SHARE_H)==EXPECTED_SHARE_H and si.get('owner_cpp_sha256')==EXPECTED_OWNER_CPP and si.get('owner_h_sha256')==EXPECTED_OWNER_H and si.get('bridge_cpp_sha256')==EXPECTED_BRIDGE_CPP and si.get('bridge_h_sha256')==EXPECTED_BRIDGE_H and si.get('share_cpp_sha256')==EXPECTED_SHARE_CPP and si.get('share_h_sha256')==EXPECTED_SHARE_H
  checks['source_identity_matches_true']=all(si.get(k) is True for k in ('owner_cpp_match','owner_h_match','bridge_cpp_match','bridge_h_match','share_cpp_match','share_h_match'))
  checks['source_identity_expected_consistent']=all(si.get(kk+'_expected')==v and si.get(kk+'_sha256')==v for kk,v in [('owner_cpp',EXPECTED_OWNER_CPP),('owner_h',EXPECTED_OWNER_H),('bridge_cpp',EXPECTED_BRIDGE_CPP),('bridge_h',EXPECTED_BRIDGE_H),('share_cpp',EXPECTED_SHARE_CPP),('share_h',EXPECTED_SHARE_H)])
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
   checks[kind+'_actual_source_frozen_identity']=u.get('source')==mntify(fcs.get('frozen','/missing')) and sha(u.get('source','/missing'))==UNIT_META[kind]['ecpp']==fcs.get('sha256')==u.get('source_sha256')
   try:srel,_x=arm.canonical_project_readonly(u.get('source','/missing'),u.get('compile_cwd','/'))
   except Exception:srel=None
   checks[kind+'_actual_source_in_rawdeps']=bool(srel and srel in u.get('before_snapshot',{}).get('dependencies',{}) and srel in u.get('after_snapshot',{}).get('dependencies',{}))
   hits=[(kk,v) for snap in ('before_snapshot','after_snapshot') for kk,v in u.get(snap,{}).get('dependencies',{}).items() if kk.endswith(UNIT_META[kind]['suffix'])]
   checks[kind+'_frozen_header_identity']=bool(hits) and all(v.get('sha256')==UNIT_META[kind]['eh'] and sha(v.get('copy','/missing'))==v.get('copy_sha256')==UNIT_META[kind]['eh'] for kk,v in hits)
   checks[kind+'_object_sha']=sha(u.get('object','/missing'))==u.get('object_sha256')
   checks[kind+'_object_valid_recomputed']=object_validation(u.get('object','/missing'),kind).get('valid')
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
  checks['ordered_895']=len(ordered)==895
  checks['aux2']=len(l.get('aux_inputs',[]))==2
  try:checks['ordered_hashes']=all(Path(x['frozen']).is_file() and sha(x['frozen'])==x['sha256']==x['copy_sha256'] for x in ordered)
  except Exception:checks['ordered_hashes']=False
  try:
   base=json.loads(Path(ci['r188-evidence.json']['copy']).read_text())['comparison_link']
   bo=base['ordered_inputs']
   checks['baseline_order_preserved']=[x['index'] for x in ordered[:893]]==[x['index'] for x in bo]
   checks['baseline_input_hashes']=all(ordered[i]['sha256']==bo[i]['sha256'] for i in range(893))
   try:
    bksha=base.get('kernel_sha256')
    checks['baseline_kernel_sha']=bool(bksha) and len(bksha)==64 and base.get('ordered_input_count')==893
   except Exception:checks['baseline_kernel_sha']=False
   checks['wsa_slot_887']=ordered[887].get('replacement_kind')=='reused-wsa' and ordered[887]['index']==887 and ordered[887]['sha256']==EXPECTED_WSA_OBJECT
   checks['bridge_slot_890_baseline']=ordered[890].get('index')==890 and ordered[890].get('replacement_kind')=='new-bt-bridge' and ordered[890].get('baseline_match') is True
   checks['wifi_slot_891_baseline']=ordered[891].get('index')==891 and ordered[891].get('replacement_kind')=='new-wifi-owner' and ordered[891].get('baseline_match') is True
   checks['wifibridge_slot_892_baseline']=ordered[892].get('index')==892 and ordered[892].get('replacement_kind')=='new-wifi-bridge' and ordered[892].get('baseline_match') is True
   checks['alsowner_slot_893']=ordered[893].get('index')==893 and ordered[893].get('replacement_kind')=='new-als-owner' and ordered[893].get('baseline_match') is True and ordered[893].get('baseline_source') is None and sha(ordered[893]['frozen'])==units['owner']['object_sha256']==ordered[893].get('sha256')
   checks['alsbridge_slot_894']=ordered[894].get('index')==894 and ordered[894].get('replacement_kind')=='new-als-bridge' and ordered[894].get('baseline_match') is True and ordered[894].get('baseline_source') is None and sha(ordered[894]['frozen'])==units['bridge']['object_sha256']==ordered[894].get('sha256')
   checks['final_filelist_sha']=sha(l.get('final_filelist','/missing'))==l.get('final_filelist_sha256')
   try:
    flines=Path(l.get('final_filelist','/missing')).read_text().splitlines()
    checks['final_filelist_lines_exact']=len(flines)==len(ordered) and all(flines[i].strip()==ordered[i].get('frozen_mnt') for i in range(len(ordered)))
   except Exception:checks['final_filelist_lines_exact']=False
   flags=shlex.split(Path(ci['link-flags.txt']['copy']).read_text().strip().splitlines()[-1])
   uargs=[]
   for sym in arm.BRIDGE_APIS+OWNER_APIS+SHARE_APIS+BT_OWNER_APIS+BT_BRIDGE_APIS+WIFI_BRIDGE_APIS+ALS_OWNER_APIS+ALS_BRIDGE_APIS:uargs+=['-Wl,-u,'+sym]
   expected_link=flags+uargs+['-filelist',mntify(l.get('final_filelist','/missing'))]+[x.get('frozen_mnt') for x in l.get('aux_inputs',[])]+['-o',mntify(l.get('kernel','/missing'))]
   checks['link_command_exact_frozen_template']=l.get('command')==expected_link
   checks['link_explicit_retention_symbols']=all('-Wl,-u,'+x in (l.get('command') or []) for x in arm.BRIDGE_APIS+OWNER_APIS+SHARE_APIS+BT_OWNER_APIS+BT_BRIDGE_APIS+WIFI_BRIDGE_APIS+ALS_OWNER_APIS+ALS_BRIDGE_APIS)
  except Exception as ex:
   checks['link_command_exact_frozen_template']=False;details['link_error']=repr(ex)
  kern=Path(l.get('kernel','/missing'));ks=kernel_summary(kern) if kern.is_file() else {}
  checks['kernel_sha']=kern.is_file() and sha(kern)==l.get('kernel_sha256')
  checks['kernel_macho_arm_executable']=bool(ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2)
  for key,names in [('owner_defined',OWNER_APIS),('bt_owner_defined',BT_OWNER_APIS),('bt_bridge_defined',BT_BRIDGE_APIS),('wifi_bridge_defined',WIFI_BRIDGE_APIS),('als_owner_defined',ALS_OWNER_APIS),('als_bridge_defined',ALS_BRIDGE_APIS),('share_defined',SHARE_APIS),('worker_defined',WORKER_APIS),('native_defined',NATIVE_APIS),('bridge_defined',arm.BRIDGE_APIS),('pe_defined',arm.PE_METHODS)]:
   checks['kernel_'+key]=isinstance(ks.get(key),dict) and set(ks[key])==set(names) and all(ks[key].values())
  checks['kernel_no_host_hooks']=not ks.get('host_hooks')
  details['kernel_recomputed']={k:ks.get(k) for k in ('symbol_count','owner_defined','worker_defined','native_defined','host_hooks')}
 except Exception as ex:
  print('WIFI-ARM-VERIFY-FAIL',repr(ex));return 1
 ok=all(checks.values());print('WIFI-ARM-VERIFY-'+('PASS' if ok else 'FAIL'),json.dumps({'checks':checks,'details':details},sort_keys=True))
 return 0 if ok else 1

def verify_object_mode(path,kind):
 if kind not in ('owner','bridge','share'):
  print('WIFI-ARM-OBJECT-VERIFY-FAIL',json.dumps({'path':str(path),'kind':kind,'error':'unknown-object-kind'},sort_keys=True));return 1
 v=object_validation(path,kind) if Path(path).is_file() else {'valid':False,'error':'missing'}
 print('WIFI-ARM-OBJECT-VERIFY-'+('PASS' if v.get('valid') else 'FAIL'),json.dumps({'path':str(path),'sha256':sha(path) if Path(path).is_file() else None,'validation':v},sort_keys=True))
 return 0 if v.get('valid') else 1

def freeze_copy(src,dst,expected=None):
 data=Path(src).read_bytes();write(dst,data)
 return {'source':str(src),'frozen':str(dst),'frozen_mnt':mntify(dst),'bytes':len(data),'sha256':sha_bytes(data),'copy_sha256':sha(dst),'expected_sha256':expected,'baseline_match':expected==sha_bytes(data)}

def write_json(path,obj):text(path,json.dumps(obj,indent=1,sort_keys=True)+'\n')

def negative_controls(out,ev):
 cdir=out/'negative-controls';cdir.mkdir();results=[]
 canonical=out/'alsbridge-arm-evidence.json'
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
   base=json.loads((out/'controls-copy/r188-evidence.json').read_text()) if (out/'controls-copy/r188-evidence.json').is_file() else None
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
 one('wrong-owner-identity-f75',lambda d:d['source_identity'].update(bridge_cpp_sha256='0'*64,bridge_cpp_match=True))
 def utcmut(d):
  d['compile_units']['bridge']['compile']['started_utc']=d['compile_units']['bridge']['compile']['ended_utc']
  d['compile_units']['bridge']['before_snapshot']['capture_complete_utc_before_compile']=d['compile_units']['bridge']['compile']['ended_utc']
 one('utc-order-violation-f76',utcmut)
 def ordermut(d):
  a,b=d['comparison_link']['ordered_inputs'][0],d['comparison_link']['ordered_inputs'][1]
  d['comparison_link']['ordered_inputs'][0],d['comparison_link']['ordered_inputs'][1]=b,a
 one('wrong-preserved-input-order',ordermut)
 def flagsmut(d):
  cmd=d['comparison_link']['command'];sym='-Wl,-u,'+ALS_BRIDGE_APIS[0]
  d['comparison_link']['command']=[x for x in cmd if x!=sym]
 one('missing-owner-retention-flag',flagsmut)
 one('owner-object-corrupted',lambda d:None,True)
 ok=all(x['pass'] for x in results)
 return {'results':results,'ok':ok,'note':'mutations are JSON/object copies only; zero deletion'}

def main(argv=None):
 ap=argparse.ArgumentParser(description=__doc__)
 ap.add_argument('--out-root');ap.add_argument('--verify-report');ap.add_argument('--verify-object');ap.add_argument('--object-kind')
 a=ap.parse_args(argv)
 if a.verify_report:return verify_report(a.verify_report)
 if a.verify_object:return verify_object_mode(a.verify_object,a.object_kind)
 try:canonical,task=validate_context(a.out_root)
 except Exception as e:print('WIFI-ARM-CHECK-REFUSED',e);return 2
 stamp=time.strftime('%Y%m%dT%H%M%SZ',time.gmtime())+'-'+str(os.getpid())
 out=canonical/('alsbridge-arm-work-'+stamp);out.mkdir(parents=False,exist_ok=False)
 logs=out/'logs';objects=out/'objects';stage=out/'source-stage';depcopy=out/'dependency-copy';frozen=out/'frozen-final';faux=out/'frozen-aux'
 for d in (logs,objects,stage,depcopy,frozen,faux):d.mkdir(parents=True,exist_ok=True)
 ev={'wave':'devin-wave10-20261130','started_utc':utc(),'outroot':str(out),'zero_delete':True,'result':'INCOMPLETE','violations':[],
     'boundary':'comparison kernel only; not current mainline; not zImage; NOT_DEPLOYABLE'}
 try:
  for required in (TEMPLATE,LINKFLAGS,R188_EVIDENCE,OWNER_CPP,OWNER_H,BRIDGE_CPP,BRIDGE_H):
   if not required.is_file():raise RuntimeError('required control missing '+str(required))
  ev['source_identity']={'owner_cpp_sha256':sha(OWNER_CPP),'owner_cpp_expected':EXPECTED_OWNER_CPP,'owner_cpp_match':sha(OWNER_CPP)==EXPECTED_OWNER_CPP,
    'owner_h_sha256':sha(OWNER_H),'owner_h_expected':EXPECTED_OWNER_H,'owner_h_match':sha(OWNER_H)==EXPECTED_OWNER_H,
    'bridge_cpp_sha256':sha(BRIDGE_CPP),'bridge_cpp_expected':EXPECTED_BRIDGE_CPP,'bridge_cpp_match':sha(BRIDGE_CPP)==EXPECTED_BRIDGE_CPP,
    'bridge_h_sha256':sha(BRIDGE_H),'bridge_h_expected':EXPECTED_BRIDGE_H,'bridge_h_match':sha(BRIDGE_H)==EXPECTED_BRIDGE_H,
    'share_cpp_sha256':sha(SHARE_CPP),'share_cpp_expected':EXPECTED_SHARE_CPP,'share_cpp_match':sha(SHARE_CPP)==EXPECTED_SHARE_CPP,
    'share_h_sha256':sha(SHARE_H),'share_h_expected':EXPECTED_SHARE_H,'share_h_match':sha(SHARE_H)==EXPECTED_SHARE_H}
  if not all(v for k,v in ev['source_identity'].items() if k.endswith('_match')):raise RuntimeError('source identity mismatch')
  (stage/'controls').mkdir(parents=True)
  ev['control_inputs']={}
  for n,p in [('compile-commands.json',TEMPLATE),('link-flags.txt',LINKFLAGS),('r188-evidence.json',R188_EVIDENCE)]:
   cp=stage/'controls'/n;write(cp,p.read_bytes());ev['control_inputs'][n]={'original':str(p),'copy':str(cp),'sha256':sha(p),'copy_sha256':sha(cp),'bytes':p.stat().st_size}
  platform_files=[]
  for p in sorted(PLATFORM.iterdir()):
   if p.is_file() and p.suffix in ('.h','.cpp','.inc'):
    dst=stage/'platform'/p.name;write(dst,p.read_bytes());platform_files.append({'source':str(p),'stage':str(dst),'sha256':sha(p),'bytes':p.stat().st_size})
  owner_src=stage/'platform/i9100_als_platform_owner.cpp'
  bridge_src=stage/'platform/i9100_als_provider_bridge.cpp'
  ev['platform_stage_count']=len(platform_files)
  ev['frozen_compile_sources']={'owner':{'source':str(OWNER_CPP),'frozen':str(owner_src),'sha256':sha(owner_src)},'bridge':{'source':str(BRIDGE_CPP),'frozen':str(bridge_src),'sha256':sha(bridge_src)}}
  cwd=BUILD/'iokit/RELEASE';env=dict(os.environ);env['PATH']=str(ROOT/'assets/i9100-toolchain/bin')+':'+env.get('PATH','')
  env.update(TC=str(ROOT/'assets/i9100-toolchain'),SDKROOT='/',LD64_WRAPPER=str(ROOT/'assets/i9100-toolchain/bin/ld64'),SRCROOT=str(WT))
  gc={};units={}
  units['owner']=arm.compile_one('owner',owner_src,'iokit/IOS7I9100SDMMC.cpo',objects/'i9100_als_platform_owner.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  units['bridge']=arm.compile_one('bridge',bridge_src,'iokit/IOS7I9100SDMMC.cpo',objects/'i9100_als_provider_bridge.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  units['owner']['object_validation']=object_validation(units['owner']['object'],'owner')
  units['bridge']['object_validation']=object_validation(units['bridge']['object'],'bridge')
  for kind in ('owner','bridge'):
   if units[kind]['object_validation'].get('valid') and not units[kind]['compile']['rc'] and not units[kind]['prescan']['rc']:
    units[kind]['ok']=True
  ev['compile_units']=units;ev['dependency_copy_count']=len(gc)
  bad=[k for k,u in units.items() if not u.get('ok')]
  if bad:ev['violations'].append('compile-validation:'+','.join(bad));raise RuntimeError('real ARM compile validation failed')
  base=json.loads((stage/'controls/r188-evidence.json').read_text())['comparison_link']
  bo=base['ordered_inputs'];ba=base['aux_inputs']
  if len(bo)!=893 or len(ba)!=2 or base.get('kernel_sha256')!=EXPECTED_R188_KERNEL:raise RuntimeError('R188 baseline identity mismatch')
  ordered=[]
  for x in bo:
   dst=frozen/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1])
   rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_match=x.get('baseline_match'),replacement_kind=x.get('replacement_kind'))
   ordered.append(rec)
  odst=frozen/'0893-i9100_als_platform_owner.cpp.cpo'
  orec=freeze_copy(units['owner']['object'],odst,sha(units['owner']['object']))
  orec.update(index=893,baseline_source=None,replacement_kind='new-als-owner');ordered.append(orec)
  bdst=frozen/'0894-i9100_als_provider_bridge.cpp.cpo'
  orec=freeze_copy(units['bridge']['object'],bdst,sha(units['bridge']['object']))
  orec.update(index=894,baseline_source=None,replacement_kind='new-als-bridge');ordered.append(orec)
  aux=[]
  for x in ba:
   dst=faux/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1])
   rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'))
   aux.append(rec)
  if sum(1 for x in ordered[:893] if x['baseline_match'])!=893 or sum(1 for x in aux if x['baseline_match'])!=2:
   ev['violations'].append('baseline-copy-drift')
  providers={}
  for rec in ordered[:893]:
   for s in arm.macho_symbols(rec['frozen']).get('symbols',[]):
    if s['name'] in WORKER_APIS+NATIVE_APIS and s.get('defined') and s['name'] not in providers:
     providers[s['name']]={'index':rec['index'],'input':rec['frozen'],'sha256':rec['sha256']}
  missing=[x for x in WORKER_APIS+NATIVE_APIS if x not in providers]
  final_list=out/'link.filelist';text(final_list,'\n'.join(x['frozen_mnt'] for x in ordered)+'\n')
  flags=shlex.split((stage/'controls/link-flags.txt').read_text().strip().splitlines()[-1])
  kernel=out/'mach_kernel-alsbridge.sys';auxargs=[x['frozen_mnt'] for x in aux]
  uargs=[]
  for sym in arm.BRIDGE_APIS+OWNER_APIS+SHARE_APIS+BT_OWNER_APIS+BT_BRIDGE_APIS+WIFI_BRIDGE_APIS+ALS_OWNER_APIS+ALS_BRIDGE_APIS:uargs+=['-Wl,-u,'+sym]
  linkcmd=flags+uargs+['-filelist',mntify(final_list)]+auxargs+['-o',mntify(kernel)]
  lr=run(linkcmd,BUILD,logs,'wifi-comparison-link',env)
  ks=kernel_summary(kernel)
  ev['comparison_link']={'baseline_source':str(R188_EVIDENCE),'baseline_kernel_sha256':base.get('kernel_sha256'),
   'ordered_inputs':ordered,'ordered_input_count':len(ordered),'aux_inputs':aux,'final_filelist':str(final_list),
   'final_filelist_sha256':sha(final_list),'baseline_providers':providers,'missing_baseline_providers':missing,
   'command':linkcmd,'u_retention':'inherit seven audio bridge retentions and explicitly retain the bt provider bridge, bt owner, radio share, wifi platform owner, wifi provider bridge, als platform owner and als provider bridge public APIs because no production caller exists yet',
   'run':lr,'kernel':str(kernel),'kernel_exists':kernel.exists(),'kernel_sha256':sha(kernel) if kernel.exists() else None,
   'kernel_bytes':kernel.stat().st_size if kernel.exists() else 0,'kernel_symbols':ks}
  okkern=bool(kernel.exists() and ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2
   and all(ks.get('owner_defined',{}).values()) and all(ks.get('bt_owner_defined',{}).values()) and all(ks.get('bt_bridge_defined',{}).values()) and all(ks.get('wifi_bridge_defined',{}).values()) and all(ks.get('als_owner_defined',{}).values()) and all(ks.get('als_bridge_defined',{}).values()) and all(ks.get('share_defined',{}).values()) and all(ks.get('worker_defined',{}).values()) and all(ks.get('native_defined',{}).values())
   and all(ks.get('bridge_defined',{}).values()) and all(ks.get('pe_defined',{}).values()) and not ks.get('host_hooks'))
  if lr['rc'] or not kernel.exists() or len(ordered)!=895 or len(aux)!=2 or missing or not okkern:
   ev['violations'].append('comparison-link-validation')
  ev['result']='PASS' if not ev['violations'] else 'FAIL'
 except Exception as e:
  ev['result']='FAIL';ev['error']=repr(e)
  if 'exception' not in ev['violations']:ev['violations'].append('exception')
 ev['finished_utc']=utc();write_json(out/'alsbridge-arm-evidence.json',ev)
 if ev['result']=='PASS':
  vrc=verify_report(out/'alsbridge-arm-evidence.json')
  ev['pure_verify']={'report':str(out/'alsbridge-arm-evidence.json'),'rc':vrc}
  ev['negative_controls']=negative_controls(out,ev)
  write_json(out/'alsbridge-arm-evidence.json',ev)
  if vrc or not ev['negative_controls']['ok']:
   ev['result']='FAIL';write_json(out/'alsbridge-arm-evidence.json',ev)
 print('WIFI-ARM-CHECK-'+ev['result']);print('EVIDENCE',out)
 return 0 if ev['result']=='PASS' else 1
if __name__=='__main__':sys.exit(main())
