#!/usr/bin/env python3
"""Real ARM/XNU objects and frozen 887-input comparison-link evidence for the
sensor platform owner and current IOS7LeoHIDTouch companion. Comparison kernel
only: not current mainline, not zImage, NOT_DEPLOYABLE."""
import argparse,contextlib,io,json,os,re,shlex,sys,time
from pathlib import Path
import check_i9100_audio_bridge_pe_arm as arm

ROOT=Path('/root/i9100d');REPO=ROOT/'xnu-S2I9100';PLATFORM=REPO/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
BUILD=REPO/'BUILD/obj/RELEASE_ARM_EXYNOS4210_I9100';MNT='/mnt/d/Desktop/Git/ios-samsung-i9100'
TEMPLATE=REPO/'out/automation/control-20261123-030423/compile-commands.json'
LINKFLAGS=REPO/'out/automation/control-20261116-123700/link-flags.txt'
R168_EVIDENCE=ROOT/'_relay/rounds/R168/bridge-pe-arm-work-20261128T092138Z-728105/audio-bridge-pe-arm-evidence.json'
COMPANION_SOURCE=ROOT/'_relay/rounds/R173/sensor-owner-work-20261128T143130Z/stage-integration/xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7LeoHIDTouch.cpp'
OWNER_CPP=PLATFORM/'i9100_sensor_platform_owner.cpp';OWNER_H=PLATFORM/'i9100_sensor_platform_owner.h';SENSOR_INC=PLATFORM/'IOS6I9100SensorHIDService.inc'
EXPECTED_OWNER_CPP='d1d379fd2d11916022752e5f4000b1445b87fdc5e79923e6ad8543f33fc0b289'
EXPECTED_OWNER_H='68ed116b133d8891efd15364db68e41e7d29e9611d5cbe26d0c088d014821a81'
EXPECTED_COMPANION='8acef2c15f19fde62390abda21b89b8877ec169e034ee6e9e10b4627faf6c507'
EXPECTED_INC='f675653c777c8e4677a7700e32416bdcfc056770a2d84edd653281536b75402b'
EXPECTED_R168_KERNEL='b36b9c2353d59cc7c7ad809c0a7ea51601d4bbe220e6a7bdcac3025d77b82037'
REQUIRED_SCOPE={'port-tests/check_i9100_sensor_platform_owner_arm.py','port-tests/i9100_sensor_platform_owner_arm.json'}
OWNER_APIS=['_i9100_sensor_platform_owner_open','_i9100_sensor_platform_owner_status','_i9100_sensor_platform_owner_close','_i9100_sensor_platform_owner_recover_and_close']
SERVICE_APIS=['__Z31i9100_sensor_hid_service_createiP9IOServiceP16i9100_sensor_hidjPP24i9100_sensor_hid_service','__Z31i9100_sensor_hid_service_statusP24i9100_sensor_hid_servicePj','__Z32i9100_sensor_hid_service_destroyPP24i9100_sensor_hid_service']
OWNER_REFS=['_i9100_peripheral_parent_borrow','_i9100_peripheral_parent_release','_i9100_sensor_worker_create','_i9100_sensor_worker_destroy','_i9100_sensor_worker_recover_and_stop','_i9100_sensor_hid_create','_i9100_sensor_hid_destroy','_i9100_sensor_hid_recover_and_stop','__Z31i9100_sensor_hid_service_createiP9IOServiceP16i9100_sensor_hidjPP24i9100_sensor_hid_service','__Z32i9100_sensor_hid_service_destroyPP24i9100_sensor_hid_service']
COMPANION_REFS=['__Z32i9100_sensor_hid_endpoint_createiP16i9100_sensor_hidjyPP25i9100_sensor_hid_endpoint','__Z31i9100_sensor_hid_endpoint_startP25i9100_sensor_hid_endpoint','__Z33i9100_sensor_hid_endpoint_destroyPP25i9100_sensor_hid_endpoint','__Z31i9100_sensor_hid_endpoint_claimP25i9100_sensor_hid_endpointPv','__Z33i9100_sensor_hid_endpoint_unclaimP25i9100_sensor_hid_endpointPv','__Z30i9100_sensor_hid_endpoint_portP25i9100_sensor_hid_endpointPvP8ipc_portm','__Z29i9100_sensor_hid_endpoint_mapP25i9100_sensor_hid_endpointPvmPmPP18IOMemoryDescriptor','__Z32i9100_sensor_hid_endpoint_methodP25i9100_sensor_hid_endpointPvjP25IOExternalMethodArguments','_i9100_sensor_hid_hold_get','_i9100_sensor_hid_hold_put','_i9100_sensor_hid_stop']
WORKER_APIS=['_i9100_sensor_worker_create','_i9100_sensor_worker_start','_i9100_sensor_worker_stop','_i9100_sensor_worker_recover_and_stop','_i9100_sensor_worker_destroy','_i9100_sensor_worker_status']
HID_APIS=['_i9100_sensor_hid_create','_i9100_sensor_hid_start','_i9100_sensor_hid_stop','_i9100_sensor_hid_recover_and_stop','_i9100_sensor_hid_destroy','_i9100_sensor_hid_status']
ENDPOINT_APIS=['__Z32i9100_sensor_hid_endpoint_createiP16i9100_sensor_hidjyPP25i9100_sensor_hid_endpoint','__Z31i9100_sensor_hid_endpoint_startP25i9100_sensor_hid_endpoint','__Z33i9100_sensor_hid_endpoint_destroyPP25i9100_sensor_hid_endpoint']
NATIVE_APIS=['_i9100_peripheral_parent_bootstrap','_i9100_peripheral_parent_borrow','_i9100_peripheral_parent_release','_i9100_peripheral_native_i2c_open_owned']
HOOKS=['I9100_SENSOR_OWNER_MODEL_HOOK','i9100_sensor_owner_model_hook','HOST_TEST']
sha=arm.sha;sha_bytes=arm.sha_bytes;utc=arm.utc;write=arm.write;text=arm.text;mntify=arm.mntify;run=arm.run

def validate_context(out_root):
 if os.environ.get('I9100_CPU_CAPPED')!='1':raise ValueError('I9100_CPU_CAPPED=1 required')
 round_id=os.environ.get('I9100_RELAY_ROUND','')
 if not re.fullmatch(r'R[0-9]{3}',round_id):raise ValueError('bad relay round')
 canonical=(ROOT/'_relay/rounds'/round_id).resolve()
 if Path(out_root).resolve()!=canonical:raise ValueError('out root mismatch')
 task=json.loads((canonical/'task.json').read_text())
 if task.get('round')!=round_id or task.get('task_sha256')!=sha(canonical/'task.md'):raise ValueError('task mismatch')
 if set(task.get('scope',{}).get('xnu-S2I9100',[]))!=REQUIRED_SCOPE:raise ValueError('scope mismatch')
 if task.get('build_policy',{}).get('pure_verify_only') is True:raise ValueError('pure_verify_only task refuses builder entry; use --verify-report/--verify-object')
 return round_id,canonical,task

def object_validation(path,kind):
 m=arm.macho_symbols(path);syms=m.get('symbols',[]);names={x['name'] for x in syms}
 defined={x['name'] for x in syms if x.get('function_defined')};undef={x['name'] for x in syms if x.get('undefined')}
 if kind=='owner':api={x:x in defined for x in OWNER_APIS};refs={x:x in undef for x in OWNER_REFS}
 elif kind=='companion':api={x:x in defined for x in SERVICE_APIS};refs={x:x in undef for x in COMPANION_REFS}
 else:api={};refs={}
 hooks=sorted(x for x in names for h in HOOKS if h in x)
 relocs=sum(s.get('nreloc',0) for s in m.get('sections',[]))
 r={'kind':kind,'macho32':m.get('macho32'),'parse_valid':m.get('parse_valid'),'parse_errors':m.get('parse_errors'),'cputype_arm12':m.get('cputype_arm12'),'filetype':m.get('filetype'),'symbol_count':m.get('symbol_count'),'symbols_sha256':m.get('symbols_sha256'),'api_defined':api,'required_undefined_references':refs,'host_hook_symbols':hooks,'relocation_count':relocs,'np_ext_definitions':sum(1 for x in syms if x['defined'] and not x['external']),'stab_symbols':sum(1 for x in syms if x.get('stab'))}
 r['valid']=bool(r['macho32'] and r['parse_valid'] and r['cputype_arm12'] and r['filetype']==1 and all(api.values()) and all(refs.values()) and not hooks)
 return r

def kernel_summary(path):
 if not Path(path).exists():return {'macho32':False}
 m=arm.macho_symbols(path);syms=m.get('symbols',[])
 def anydef(n):return any(x['name']==n and x.get('function_defined') for x in syms)
 z=dict(m);z.pop('symbols',None)
 groups={'owner_defined':OWNER_APIS,'service_defined':SERVICE_APIS,'worker_defined':WORKER_APIS,'hid_defined':HID_APIS,'endpoint_defined':ENDPOINT_APIS,'native_defined':NATIVE_APIS,'audio_bridge_defined':arm.BRIDGE_APIS,'pe_defined':arm.PE_METHODS}
 for k,names in groups.items():z[k]={x:anydef(x) for x in names}
 z['host_hooks']=sorted(x['name'] for x in syms for h in HOOKS if h in x['name'])
 return z

def compile_one(kind,source,template_object,obj,logs,cwd,env,depcopy,global_copies,stage):
 templates=json.loads((stage/'controls/compile-commands.json').read_text())
 tmpl=next(x for x in templates if x.get('object')==template_object)
 cmd=arm.adjust_command(tmpl['arguments'],source,obj);cmd+=['-I'+str(stage/'platform')]
 if any(any(h in x for h in HOOKS) for x in cmd):raise RuntimeError(kind+' host/test hook leaked')
 pd=Path(str(obj)+'.prescan.d');pc=arm.prescan_command(cmd,pd)
 pre=run(pc,cwd,logs,'prescan-'+kind,env)
 before_started=utc();before=arm.dep_snapshot(pd,cwd,depcopy,global_copies) if pd.exists() else {'dependencies':{},'errors':[{'error':'missing-prescan-d'}],'aliases':{}}
 before_complete=utc();comp=run(cmd,cwd,logs,'cross-'+kind,env)
 dfile=Path(str(obj)+'.d');after=arm.dep_snapshot(dfile,cwd,depcopy,global_copies) if dfile.exists() else {'dependencies':{},'errors':[{'error':'missing-compile-d'}],'aliases':{}}
 bd=before['dependencies'];ad=after['dependencies'];new=sorted(set(ad)-set(bd));missing=sorted(set(bd)-set(ad));changed=sorted(k for k in set(bd)&set(ad) if bd[k]['sha256']!=ad[k]['sha256'])
 ov=object_validation(obj,kind) if obj.exists() else {'valid':False,'error':'missing'}
 return {'kind':kind,'source':str(source),'source_sha256':sha(source),'compile_cwd':str(cwd),'template_object':template_object,'command':cmd,'command_sha256':sha_bytes(json.dumps(cmd).encode()),'prescan_command':pc,'prescan':pre,'before_snapshot':{'capture_started_utc':before_started,'capture_complete_utc_before_compile':before_complete,'compile_started_utc':comp['started_utc'],**before},'compile':comp,'object':str(obj),'object_sha256':sha(obj) if obj.exists() else None,'object_bytes':obj.stat().st_size if obj.exists() else 0,'depfile':str(dfile),'depfile_sha256':sha(dfile) if dfile.exists() else None,'prescan_depfile':str(pd),'prescan_depfile_sha256':sha(pd) if pd.exists() else None,'after_snapshot':after,'dependency_comparison':{'keys_equal':set(bd)==set(ad),'sha_equal':not changed and set(bd)==set(ad),'new_dependencies':new,'missing_after_compile':missing,'changed_dependencies':changed,'before_count':len(bd),'after_count':len(ad)},'object_validation':ov,'ok':bool(not pre['rc'] and not comp['rc'] and obj.exists() and ov.get('valid') and not new and not missing and not changed and not before['errors'] and not after['errors'])}

def dep_recheck(snap,dpath,cwd):
 d=arm.depkeys_readonly(dpath,cwd);keys=set(snap.get('dependencies',{}));return {'raw_unique_count':d['unique_count'],'raw_token_count':d['token_count'],'report_count':len(keys),'keys_equal':d['keys']==keys,'errors':d['errors']}

def artifact_root_matches(e,p):
 return Path(e.get('outroot','/missing')).resolve()==Path(p).parent.resolve()
def verify_report(path):
 try:
  p=Path(path);e=json.loads(p.read_text());checks={};details={}
  checks['report_pass']=e.get('result')=='PASS';checks['producer_round_r174']=e.get('round')=='R174'
  checks['artifact_root_matches_report']=artifact_root_matches(e,p)
  ci=e.get('control_inputs',{})
  checks['frozen_control_hashes']=all(k in ci and sha(ci[k]['copy'])==ci[k]['copy_sha256']==ci[k]['sha256'] for k in ('compile-commands.json','link-flags.txt','r168-evidence.json'))
  units=e.get('compile_units',{})
  checks['compile_units_exact_owner_companion']=isinstance(units,dict) and set(units)=={'owner','companion'} and len(units)==2
  si=e.get('source_identity',{})
  checks['source_identity_exact']=sha(OWNER_CPP)==EXPECTED_OWNER_CPP and sha(OWNER_H)==EXPECTED_OWNER_H and sha(COMPANION_SOURCE)==EXPECTED_COMPANION and sha(SENSOR_INC)==EXPECTED_INC and si.get('owner_cpp_sha256')==EXPECTED_OWNER_CPP and si.get('owner_h_sha256')==EXPECTED_OWNER_H and si.get('companion_sha256')==EXPECTED_COMPANION and si.get('inc_sha256')==EXPECTED_INC and si.get('owner_cpp_expected')==EXPECTED_OWNER_CPP and si.get('owner_h_expected')==EXPECTED_OWNER_H and si.get('companion_expected')==EXPECTED_COMPANION and si.get('inc_expected')==EXPECTED_INC and all(si.get(x) is True for x in ('owner_cpp_match','owner_h_match','companion_match','inc_match'))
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
    templates=json.loads(Path(ci['compile-commands.json']['copy']).read_text());tmpl=next(x for x in templates if x.get('object')==u.get('template_object'))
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
   fcs=e.get('frozen_compile_sources',{}).get(kind,{});expected_src=EXPECTED_OWNER_CPP if kind=='owner' else EXPECTED_COMPANION
   checks[kind+'_actual_source_frozen_identity']=u.get('source')==mntify(fcs.get('frozen','/missing')) and u.get('source')==mntify(u.get('source','/missing')) and sha(u.get('source','/missing'))==expected_src==fcs.get('sha256')==u.get('source_sha256')
   try:srel,_x=arm.canonical_project_readonly(u.get('source','/missing'),u.get('compile_cwd','/'))
   except Exception:srel=None
   checks[kind+'_actual_source_in_rawdeps']=bool(srel and srel in u.get('before_snapshot',{}).get('dependencies',{}) and srel in u.get('after_snapshot',{}).get('dependencies',{}))
   depname='i9100_sensor_platform_owner.h' if kind=='owner' else 'IOS6I9100SensorHIDService.inc';expected_dep=EXPECTED_OWNER_H if kind=='owner' else EXPECTED_INC
   hits=[v for snap in ('before_snapshot','after_snapshot') for kk,v in u.get(snap,{}).get('dependencies',{}).items() if kk.endswith('/'+depname)]
   checks[kind+'_frozen_header_inc_identity']=bool(hits) and all(v.get('sha256')==expected_dep and sha(v.get('copy','/missing'))==v.get('copy_sha256')==expected_dep for v in hits)
   checks[kind+'_object_sha']=sha(u.get('object','/missing'))==u.get('object_sha256')
   checks[kind+'_object_valid_recomputed']=object_validation(u.get('object','/missing'),kind).get('valid')
   for snapname,dkey in [('before_snapshot','prescan_depfile'),('after_snapshot','depfile')]:
    rr=dep_recheck(u.get(snapname,{}),u.get(dkey,'/missing'),u.get('compile_cwd','/'))
    checks[kind+'_'+snapname+'_rawdep_keys']=rr['keys_equal'] and rr['raw_unique_count']==rr['report_count'] and not rr['errors']
    try:checks[kind+'_'+snapname+'_dependency_copy_bytes']=all(sha(v['original'])==v['sha256'] and sha(v['copy'])==v['copy_sha256']==v['sha256'] for v in u.get(snapname,{}).get('dependencies',{}).values())
    except Exception:checks[kind+'_'+snapname+'_dependency_copy_bytes']=False
    details[kind+'_'+snapname+'_rawdep']=rr
   dc=u.get('dependency_comparison',{});checks[kind+'_dep_closure_equal']=bool(dc.get('keys_equal') and dc.get('sha_equal') and not dc.get('new_dependencies') and not dc.get('missing_after_compile') and not dc.get('changed_dependencies'))
   cmd=u.get('command') or [];checks[kind+'_arm_thumb_o1']=all(x in cmd for x in ('--target=armv7-apple-darwin','-mthumb','-O1'));checks[kind+'_no_host_hooks']=not any(any(h in x for h in HOOKS) for x in cmd)
  l=e.get('comparison_link',{});ordered=l.get('ordered_inputs',[]);checks['ordered_887']=len(ordered)==887;checks['aux2']=len(l.get('aux_inputs',[]))==2
  checks['ordered_hashes']=all(Path(x['frozen']).is_file() and sha(x['frozen'])==x['sha256']==x['copy_sha256'] for x in ordered)
  base=json.loads(Path(ci['r168-evidence.json']['copy']).read_text())['comparison_link'];bo=base['ordered_inputs'];ba=base['aux_inputs']
  checks['baseline886_aux2_frozen_rebuilt']=len(bo)==886 and len(ba)==2 and base.get('kernel_sha256')==EXPECTED_R168_KERNEL
  hidhits=[x for x in bo if 'IOS7LeoHIDTouch.cpp.cpo' in Path((x.get('frozen') or '')).name or 'IOS7LeoHIDTouch.cpp.cpo' in Path((x.get('baseline_source') or '')).name]
  checks['unique_baseline_hid_slot']=len(hidhits)==1 and hidhits[0]['index']==l.get('baseline_hid_slot')
  checks['baseline_order_sha_exact']=len(bo)==886 and all(ordered[x['index']].get('sha256')==x['sha256'] and ordered[x['index']].get('replacement_kind')=='baseline' for x in bo if x['index']!=l.get('baseline_hid_slot')) and sum(1 for x in ordered[:886] if x.get('replacement_kind')=='baseline')==885
  checks['aux2_frozen_exact']=len(ba)==2 and all(l['aux_inputs'][x['index']].get('sha256')==x['sha256'] for x in ba)
  comp=[x for x in ordered if x.get('replacement_kind')=='current-companion'];own=[x for x in ordered if x.get('replacement_kind')=='new-sensor-owner']
  checks['unique_companion_replacement']=len(comp)==1 and comp[0].get('index')==l.get('baseline_hid_slot') and comp[0].get('sha256')==units.get('companion',{}).get('object_sha256')
  checks['owner_index886']=len(own)==1 and own[0].get('index')==886 and own[0].get('sha256')==units.get('owner',{}).get('object_sha256')
  try:checks['filelist_exact_order']=Path(l.get('final_filelist','/missing')).read_text().splitlines()==[x['frozen_mnt'] for x in ordered]
  except Exception:checks['filelist_exact_order']=False
  checks['link_actual_argv_exact']=l.get('run',{}).get('argv')==l.get('command');checks['link_rc0']=l.get('run',{}).get('rc')==0
  try:
   flags=shlex.split(Path(ci['link-flags.txt']['copy']).read_text().strip().splitlines()[-1]);uargs=[]
   for sym in arm.BRIDGE_APIS+OWNER_APIS:uargs+=['-Wl,-u,'+sym]
   expected_link=flags+uargs+['-filelist',mntify(l.get('final_filelist','/missing'))]+[x.get('frozen_mnt') for x in l.get('aux_inputs',[])]+['-o',mntify(l.get('kernel','/missing'))]
   checks['link_command_exact_frozen_template']=l.get('command')==expected_link
   checks['link_explicit_retention_symbols']=all('-Wl,-u,'+x in (l.get('command') or []) for x in arm.BRIDGE_APIS+OWNER_APIS)
  except Exception:checks['link_command_exact_frozen_template']=False;checks['link_explicit_retention_symbols']=False
  kern=Path(l.get('kernel','/missing'));ks=kernel_summary(kern) if kern.is_file() else {}
  checks['kernel_sha']=kern.is_file() and sha(kern)==l.get('kernel_sha256')
  checks['kernel_macho_arm_executable']=bool(ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2)
  for key,names in [('owner_defined',OWNER_APIS),('service_defined',SERVICE_APIS),('worker_defined',WORKER_APIS),('hid_defined',HID_APIS),('endpoint_defined',ENDPOINT_APIS),('native_defined',NATIVE_APIS),('audio_bridge_defined',arm.BRIDGE_APIS),('pe_defined',arm.PE_METHODS)]:
   checks['kernel_'+key]=isinstance(ks.get(key),dict) and set(ks[key])==set(names) and all(ks[key].values())
  checks['kernel_no_host_hooks']=not ks.get('host_hooks')
  details['kernel_recomputed']={k:ks.get(k) for k in ('symbol_count','owner_defined','service_defined','worker_defined','native_defined','host_hooks')}
 except Exception as ex:
  print('SENSOR-OWNER-ARM-VERIFY-FAIL',repr(ex));return 1
 ok=all(checks.values());print('SENSOR-OWNER-ARM-VERIFY-'+('PASS' if ok else 'FAIL'),json.dumps({'checks':checks,'details':details},sort_keys=True))
 return 0 if ok else 1

def verify_object_mode(path,kind):
 if kind not in ('owner','companion'):
  print('SENSOR-OWNER-ARM-OBJECT-VERIFY-FAIL',json.dumps({'path':str(path),'kind':kind,'error':'unknown-object-kind'},sort_keys=True));return 1
 v=object_validation(path,kind) if Path(path).is_file() else {'valid':False,'error':'missing'}
 print('SENSOR-OWNER-ARM-OBJECT-VERIFY-'+('PASS' if v.get('valid') else 'FAIL'),json.dumps({'path':str(path),'sha256':sha(path) if Path(path).is_file() else None,'validation':v},sort_keys=True))
 return 0 if v.get('valid') else 1

def freeze_copy(src,dst,expected=None):
 data=Path(src).read_bytes();write(dst,data)
 return {'source':str(src),'frozen':str(dst),'frozen_mnt':mntify(dst),'bytes':len(data),'sha256':sha_bytes(data),'copy_sha256':sha(dst),'expected_sha256':expected,'baseline_match':expected==sha_bytes(data)}

def write_json(path,obj):text(path,json.dumps(obj,indent=1,sort_keys=True)+'\n')

def negative_controls(out,ev):
 cdir=out/'negative-controls';cdir.mkdir();results=[]
 canonical=out/'sensor-owner-arm-evidence.json'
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
   op=cdir/(name+'.object');write(op,Path(data['compile_units']['companion']['object']).read_bytes());data['compile_units']['owner']['object']=str(op);data['compile_units']['owner']['object_sha256']=sha(op)
  write_json(cp,data)
  rc,log=capture_verify(cp)
  results.append({'name':name,'control_copy':str(cp),'verify_log':str(log),'verify_rc':rc,'expected_rc':1,'pass':rc==1})
  return rc
 one('missing-owner-tu',lambda d:d['compile_units'].pop('owner',None))
 def rawdep(d):
  deps=d['compile_units']['owner']['before_snapshot']['dependencies'];deps.pop(next(iter(deps)),None)
 one('owner-rawdep-entry-missing',rawdep)
 one('wrong-companion-identity',lambda d:d['source_identity'].update(companion_sha256='0'*64,companion_match=True))
 def ordermut(d):
  a,b=d['comparison_link']['ordered_inputs'][0],d['comparison_link']['ordered_inputs'][1];d['comparison_link']['ordered_inputs'][0],d['comparison_link']['ordered_inputs'][1]=b,a
 one('wrong-preserved-input-order',ordermut)
 def flagsmut(d):
  cmd=d['comparison_link']['command'];sym='-Wl,-u,'+OWNER_APIS[0];d['comparison_link']['command']=[x for x in cmd if x!=sym]
 one('missing-owner-retention-flag',flagsmut)
 one('owner-object-missing-api',lambda d:None,True)
 ok=all(x['pass'] for x in results)
 return {'results':results,'ok':ok,'note':'mutations are JSON/object copies only; zero deletion; copied roots also exercise artifact-root guard'}

def main(argv=None,out_root=None):
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--out-root');ap.add_argument('--verify-report');ap.add_argument('--verify-object');ap.add_argument('--object-kind')
 a=ap.parse_args(argv)
 if a.verify_report:return verify_report(a.verify_report)
 if a.verify_object:return verify_object_mode(a.verify_object,a.object_kind)
 try:round_id,round_dir,task=validate_context(out_root or a.out_root)
 except Exception as e:print('SENSOR-OWNER-ARM-CHECK-REFUSED',e);return 2
 stamp=time.strftime('%Y%m%dT%H%M%SZ',time.gmtime())+'-'+str(os.getpid())
 out=round_dir/('sensor-owner-arm-work-'+stamp);out.mkdir(parents=False,exist_ok=False)
 logs=out/'logs';objects=out/'objects';stage=out/'source-stage';depcopy=out/'dependency-copy';frozen=out/'frozen-final';faux=out/'frozen-aux'
 for d in (logs,objects,stage,depcopy,frozen,faux):d.mkdir(parents=True,exist_ok=True)
 ev={'round':round_id,'started_utc':utc(),'outroot':str(out),'zero_delete':True,'host_rebuild':False,'result':'INCOMPLETE','violations':[],'boundary':'comparison kernel only; not current mainline; not zImage; NOT_DEPLOYABLE'}
 try:
  for required in (TEMPLATE,LINKFLAGS,R168_EVIDENCE,OWNER_CPP,OWNER_H,COMPANION_SOURCE,SENSOR_INC):
   if not required.is_file():raise RuntimeError('required control missing '+str(required))
  ev['source_identity']={'owner_cpp_sha256':sha(OWNER_CPP),'owner_cpp_expected':EXPECTED_OWNER_CPP,'owner_cpp_match':sha(OWNER_CPP)==EXPECTED_OWNER_CPP,'owner_h_sha256':sha(OWNER_H),'owner_h_expected':EXPECTED_OWNER_H,'owner_h_match':sha(OWNER_H)==EXPECTED_OWNER_H,'companion_sha256':sha(COMPANION_SOURCE),'companion_expected':EXPECTED_COMPANION,'companion_match':sha(COMPANION_SOURCE)==EXPECTED_COMPANION,'inc_sha256':sha(SENSOR_INC),'inc_expected':EXPECTED_INC,'inc_match':sha(SENSOR_INC)==EXPECTED_INC}
  if not all(v for k,v in ev['source_identity'].items() if k.endswith('_match')):raise RuntimeError('source identity mismatch')
  (stage/'controls').mkdir(parents=True)
  ev['control_inputs']={}
  for n,p in [('compile-commands.json',TEMPLATE),('link-flags.txt',LINKFLAGS),('r168-evidence.json',R168_EVIDENCE)]:
   cp=stage/'controls'/n;write(cp,p.read_bytes());ev['control_inputs'][n]={'original':str(p),'copy':str(cp),'sha256':sha(p),'copy_sha256':sha(cp),'bytes':p.stat().st_size}
  platform_files=[]
  for p in sorted(PLATFORM.iterdir()):
   if p.is_file() and p.suffix in ('.h','.cpp','.inc'):
    dst=stage/'platform'/p.name;write(dst,p.read_bytes());platform_files.append({'source':str(p),'stage':str(dst),'sha256':sha(p),'bytes':p.stat().st_size})
  companion_src=stage/'platform/IOS7LeoHIDTouch.cpp';write(companion_src,COMPANION_SOURCE.read_bytes())
  inc_src=stage/'platform/IOS6I9100SensorHIDService.inc';write(inc_src,SENSOR_INC.read_bytes())
  owner_src=stage/'platform/i9100_sensor_platform_owner.cpp'
  ev['platform_stage_count']=len(platform_files)
  ev['frozen_compile_sources']={'owner':{'source':str(OWNER_CPP),'frozen':str(owner_src),'sha256':sha(owner_src)},'companion':{'source':str(COMPANION_SOURCE),'frozen':str(companion_src),'sha256':sha(companion_src)},'sensor_inc':{'source':str(SENSOR_INC),'frozen':str(inc_src),'sha256':sha(inc_src)}}
  cwd=BUILD/'iokit/RELEASE';env=dict(os.environ);env['PATH']=str(ROOT/'assets/i9100-toolchain/bin')+':'+env.get('PATH','')
  env.update(TC=str(ROOT/'assets/i9100-toolchain'),SDKROOT='/',LD64_WRAPPER=str(ROOT/'assets/i9100-toolchain/bin/ld64'),SRCROOT=str(REPO),OBJROOT=str(REPO/'BUILD/obj'),SYMROOT=str(REPO/'BUILD/sym'),DSTROOT=str(REPO/'BUILD/dst'),KERNEL_CONFIG='RELEASE',ARCH_CONFIG='ARM',MACHINE_CONFIG='EXYNOS4210_I9100',TARGET_CONFIGS='RELEASE ARM EXYNOS4210_I9100',TARGET=str(BUILD))
  gc={};units={}
  units['owner']=compile_one('owner',owner_src,'iokit/IOS7I9100SDMMC.cpo',objects/'i9100_sensor_platform_owner.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  units['companion']=compile_one('companion',companion_src,'iokit/IOS7LeoHIDTouch.cpo',objects/'IOS7LeoHIDTouch.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  ev['compile_units']=units;ev['dependency_copy_count']=len(gc)
  bad=[k for k,u in units.items() if not u.get('ok')]
  if bad:ev['violations'].append('compile-validation:'+','.join(bad));raise RuntimeError('real ARM compile validation failed '+','.join(bad))
  base=json.loads((stage/'controls/r168-evidence.json').read_text())['comparison_link'];bo=base['ordered_inputs'];ba=base['aux_inputs']
  if len(bo)!=886 or len(ba)!=2 or base.get('kernel_sha256')!=EXPECTED_R168_KERNEL:raise RuntimeError('R168 baseline identity/count mismatch')
  hidhits=[x for x in bo if 'IOS7LeoHIDTouch.cpp.cpo' in Path((x.get('frozen') or '')).name or 'IOS7LeoHIDTouch.cpp.cpo' in Path((x.get('baseline_source') or '')).name]
  if len(hidhits)!=1:raise RuntimeError('baseline IOS7LeoHIDTouch slot not unique')
  hidslot=hidhits[0]['index'];ordered=[]
  for x in bo:
   if x['index']==hidslot:
    dst=frozen/(str(x['index']).zfill(4)+'-IOS7LeoHIDTouch.cpp.cpo');rec=freeze_copy(units['companion']['object'],dst,sha(units['companion']['object']));rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'),baseline_sha256=x['sha256'],replacement_kind='current-companion',replaces_baseline_object=True)
   else:
    dst=frozen/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1]);rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'),replacement_kind='baseline')
   ordered.append(rec)
  odst=frozen/'0886-i9100_sensor_platform_owner.cpp.cpo';orec=freeze_copy(units['owner']['object'],odst,sha(units['owner']['object']));orec.update(index=886,baseline_source=None,replacement_kind='new-sensor-owner');ordered.append(orec)
  aux=[]
  for x in ba:
   dst=faux/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1]);rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'));aux.append(rec)
  if sum(1 for x in ordered[:886] if x['replacement_kind']=='baseline' and x['baseline_match'])!=885 or sum(1 for x in aux if x['baseline_match'])!=2:ev['violations'].append('baseline-copy-drift')
  providers={}
  for rec in ordered:
   for s in arm.macho_symbols(rec['frozen']).get('symbols',[]):
    if s['name'] in WORKER_APIS+HID_APIS+ENDPOINT_APIS+NATIVE_APIS and s['defined'] and s['name'] not in providers:providers[s['name']]={'index':rec['index'],'input':rec['frozen'],'sha256':rec['sha256']}
  missing=[x for x in WORKER_APIS+HID_APIS+ENDPOINT_APIS+NATIVE_APIS if x not in providers]
  final_list=out/'link.filelist';text(final_list,'\n'.join(x['frozen_mnt'] for x in ordered)+'\n')
  flags=shlex.split((stage/'controls/link-flags.txt').read_text().strip().splitlines()[-1]);kernel=out/'mach_kernel-sensor-owner.sys';auxargs=[x['frozen_mnt'] for x in aux]
  uargs=[]
  for sym in arm.BRIDGE_APIS+OWNER_APIS:uargs+=['-Wl,-u,'+sym]
  linkcmd=flags+uargs+['-filelist',mntify(final_list)]+auxargs+['-o',mntify(kernel)]
  lr=run(linkcmd,BUILD,logs,'sensor-owner-comparison-link',env);ks=kernel_summary(kernel)
  ev['comparison_link']={'baseline_source':str(R168_EVIDENCE),'baseline_kernel_sha256':base.get('kernel_sha256'),'baseline_hid_slot':hidslot,'baseline_hid_object_sha256':hidhits[0]['sha256'],'ordered_inputs':ordered,'ordered_input_count':len(ordered),'aux_inputs':aux,'final_filelist':str(final_list),'final_filelist_sha256':sha(final_list),'baseline_providers':providers,'missing_baseline_providers':missing,'command':linkcmd,'u_retention':'inherit seven audio bridge retentions and explicitly retain four sensor owner public APIs because no production caller exists yet','run':lr,'kernel':str(kernel),'kernel_exists':kernel.exists(),'kernel_sha256':sha(kernel) if kernel.exists() else None,'kernel_bytes':kernel.stat().st_size if kernel.exists() else 0,'kernel_symbols':ks}
  okkern=bool(kernel.exists() and ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2 and all(ks.get('owner_defined',{}).values()) and all(ks.get('service_defined',{}).values()) and all(ks.get('worker_defined',{}).values()) and all(ks.get('hid_defined',{}).values()) and all(ks.get('endpoint_defined',{}).values()) and all(ks.get('native_defined',{}).values()) and all(ks.get('audio_bridge_defined',{}).values()) and all(ks.get('pe_defined',{}).values()) and not ks.get('host_hooks'))
  if lr['rc'] or not kernel.exists() or len(ordered)!=887 or len(aux)!=2 or missing or not okkern:ev['violations'].append('comparison-link-validation')
  ev['result']='PASS' if not ev['violations'] else 'FAIL'
 except Exception as e:
  ev['result']='FAIL';ev['error']=repr(e);ev['violations'].append('exception')
 ev['finished_utc']=utc();write_json(out/'sensor-owner-arm-evidence.json',ev)
 if ev['result']=='PASS':
  vrc=verify_report(out/'sensor-owner-arm-evidence.json');ev['pure_verify']={'report':str(out/'sensor-owner-arm-evidence.json'),'rc':vrc}
  ev['negative_controls']=negative_controls(out,ev)
  write_json(out/'sensor-owner-arm-evidence.json',ev)
  if vrc or not ev['negative_controls']['ok']:ev['result']='FAIL';write_json(out/'sensor-owner-arm-evidence.json',ev)
 print('SENSOR-OWNER-ARM-CHECK-'+ev['result']);print('EVIDENCE',out)
 return 0 if ev['result']=='PASS' else 1
if __name__=='__main__':sys.exit(main())
