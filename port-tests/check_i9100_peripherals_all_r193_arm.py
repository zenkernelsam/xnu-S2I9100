#!/usr/bin/env python3
"""Real ARMv7 compile + comparison-link evidence for the R193 all-peripherals unified
gate: one staged AppleARMPE object carrying every wave-10 provider bridge boot
replaces baseline slot 817 of the frozen 898-input chain, aligned with the R184A formal
review standard. Comparison kernel only: not current mainline, not zImage,
NOT_DEPLOYABLE.

Three modes: builder (default, requires I9100_CPU_CAPPED=1 envelope),
--verify-report <evidence.json> (pure re-verification, zero compile),
--verify-object <object> --object-kind pe|owner|modem (pure object audit).
Wave-10 binding: the builder binds to the R193 round task.json.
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
R192_EVIDENCE=ROOT/'_relay/runs/devin-wave10-20261130/modemowner-arm-work-20261201T080027Z-226203/modemowner-arm-evidence.json'
WAVE2_MANIFEST=ROOT/'_relay/rounds/R193/task.json'
WAVE2_OUTROOT=ROOT/'_relay/runs/devin-wave10-20261130'
PE_SOURCE=ROOT/'_relay/rounds/R193/stage-integration/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/AppleARMPE.cpp'
LIVE_PE=PLATFORM/'AppleARMPE.cpp'
EXPECTED_PE='ab936d4a29440c261d360c5b62b6f12db65a3760adf5b3e53b31296c2bb1c864'
EXPECTED_LIVE_PE='2fd2b6e75c723a59e66660279835881ae3cbdab21a5481f5d3ab4ff70ed344ac'
HB_CPP=PLATFORM/'i9100_haptic_provider_bridge.cpp'
HB_H=PLATFORM/'i9100_haptic_provider_bridge.h'
EXPECTED_HB_CPP='bb28e2f2242215608942c295b7f8293af3c3b014e4bcd26d258032e669d42180'
EXPECTED_HB_H='69ede4d41de7b4ecd2e45f52acf5ba254b547ad880d13888203cc58982468b2d'
FILES_ARM=WT/'iokit/conf/files.arm'
PE_H=PLATFORM/'AppleARMPE.h'
EXPECTED_FILES_ARM='8985715c9593134756d12db8e8d99af0db3e0188247abe20237beade71626d94'
EXPECTED_PE_H='77539b5269829013ddc2f595f61572579d039af968f127531decdc03207277ea'
WSA_FROZEN=ROOT/'_relay/runs/devin-wave9b-20261130/wsa-arm-work-20261130T162805Z-55592/frozen-final/0887-i9100_wireless_supply_arbiter.cpp.cpo'
EXPECTED_WSA_OBJECT='c104bad46817caf985cb8bd60457c873ba84dd6c22e31e8880f0fffe2fbdfbe2'
EXPECTED_R192_KERNEL='5df23ee3c921c1b864126c2011e9c53777430f1356c7d1ff8c3ae6e202ed89b7'
REQUIRED_SCOPE={
 'port-tests/check_i9100_peripherals_all_r193_arm.py'}
WIFI_OWNER_APIS=['_i9100_wifi_platform_owner_open','_i9100_wifi_platform_owner_start','_i9100_wifi_platform_owner_stop','_i9100_wifi_platform_owner_status','_i9100_wifi_platform_owner_close']
CAMERA_OWNER_APIS=['_i9100_camera_platform_owner_open','_i9100_camera_platform_owner_start','_i9100_camera_platform_owner_poll','_i9100_camera_platform_owner_take_frame','_i9100_camera_platform_owner_release_frame','_i9100_camera_platform_owner_status','_i9100_camera_platform_owner_stop','_i9100_camera_platform_owner_close']
CAMERA_BRIDGE_APIS=['_i9100_camera_provider_bridge_register','_i9100_camera_provider_bridge_start','_i9100_camera_provider_bridge_status','_i9100_camera_provider_bridge_service_retain','_i9100_camera_provider_bridge_close','_i9100_camera_provider_bridge_unregister','_i9100_camera_provider_bridge_boot']
WSA_APIS=['_i9100_wireless_supply_arbiter_open','_i9100_wireless_supply_arbiter_acquire','_i9100_wireless_supply_arbiter_release','_i9100_wireless_supply_arbiter_poweroff_request','_i9100_wireless_supply_arbiter_status','_i9100_wireless_supply_arbiter_close']
HAPTIC_OWNER_APIS=['_i9100_haptic_platform_owner_open','_i9100_haptic_platform_owner_pulse','_i9100_haptic_platform_owner_cancel','_i9100_haptic_platform_owner_status','_i9100_haptic_platform_owner_close']
HAPTIC_BRIDGE_APIS=['_i9100_haptic_provider_bridge_register','_i9100_haptic_provider_bridge_start','_i9100_haptic_provider_bridge_status','_i9100_haptic_provider_bridge_service_retain','_i9100_haptic_provider_bridge_close','_i9100_haptic_provider_bridge_unregister','_i9100_haptic_provider_bridge_boot']
AUDIO_OWNER_APIS=['_i9100_audio_platform_owner_open','_i9100_audio_platform_owner_status','_i9100_audio_platform_owner_close','_i9100_audio_platform_owner_service_retain']
MODEM_OWNER_APIS=['_i9100_modem_platform_owner_open','_i9100_modem_platform_owner_start','_i9100_modem_platform_owner_en_snapshot','_i9100_modem_platform_owner_status','_i9100_modem_platform_owner_stop','_i9100_modem_platform_owner_close']
ALS_OWNER_APIS=['_i9100_als_platform_owner_open','_i9100_als_platform_owner_start','_i9100_als_platform_owner_step','_i9100_als_platform_owner_read','_i9100_als_platform_owner_status','_i9100_als_platform_owner_stop','_i9100_als_platform_owner_close']
ALS_BRIDGE_APIS=['_i9100_als_provider_bridge_register','_i9100_als_provider_bridge_start','_i9100_als_provider_bridge_status','_i9100_als_provider_bridge_service_retain','_i9100_als_provider_bridge_close','_i9100_als_provider_bridge_unregister','_i9100_als_provider_bridge_boot']
WIFI_BRIDGE_APIS=['_i9100_wifi_provider_bridge_register','_i9100_wifi_provider_bridge_start','_i9100_wifi_provider_bridge_status','_i9100_wifi_provider_bridge_service_retain','_i9100_wifi_provider_bridge_close','_i9100_wifi_provider_bridge_unregister','_i9100_wifi_provider_bridge_boot']
BT_BRIDGE_APIS=['_i9100_bt_provider_bridge_register','_i9100_bt_provider_bridge_start','_i9100_bt_provider_bridge_status','_i9100_bt_provider_bridge_service_retain','_i9100_bt_provider_bridge_close','_i9100_bt_provider_bridge_unregister','_i9100_bt_provider_bridge_boot']
BT_OWNER_APIS=['_i9100_bt_platform_owner_open','_i9100_bt_platform_owner_start','_i9100_bt_platform_owner_stop','_i9100_bt_platform_owner_status','_i9100_bt_platform_owner_close']
SHARE_APIS=['_i9100_radio_share_acquire','_i9100_radio_share_radio','_i9100_radio_share_status','_i9100_radio_share_release']
WORKER_APIS=[]
NATIVE_APIS=['_i9100_peripheral_parent_borrow','_i9100_peripheral_parent_release','_i9100_bcm_fw_kernel_sha256']
HOOKS=['I9100_HAPTIC_OWNER_MODEL_HOOK','i9100_wsa_model_hook','i9100_bt_owner_model_hook','i9100_radio_share_model_hook','I9100_WIFI_OWNER_MODEL_HOOK','i9100_wifi_owner_model_hook','i9100_wifi_bridge_model','i9100_als_owner_model_hook','i9100_als_bridge_model','I9100_CAMERA_OWNER_MODEL_HOOK','i9100_camera_owner_model_hook','i9100_camera_bridge_model','I9100_MODEM_OWNER_MODEL_HOOK','i9100_modem_owner_model_hook','HOST_TEST']
sha=arm.sha;sha_bytes=arm.sha_bytes;utc=arm.utc;write=arm.write;text=arm.text;mntify=arm.mntify;run=arm.run

def validate_context(out_root):
 if os.environ.get('I9100_CPU_CAPPED')!='1':raise ValueError('I9100_CPU_CAPPED=1 required')
 if os.environ.get('I9100_PURE_VERIFY_ONLY')=='1':raise ValueError('pure-verify-only environment refuses builder entry')
 canonical=Path(out_root).resolve() if out_root else WAVE2_OUTROOT.resolve()
 if canonical!=WAVE2_OUTROOT.resolve():raise ValueError('out root must be the wave10 evidence root')
 task=json.loads(WAVE2_MANIFEST.read_text())
 if task.get('task')!='R193-peripherals-all-gate' or set(task.get('scope',{}).get('xnu-S2I9100',[]))!=REQUIRED_SCOPE:
  raise ValueError('wave10 round task mismatch')
 return canonical,task

def kernel_summary(path):
 if not Path(path).exists():return {'macho32':False}
 m=arm.macho_symbols(path);syms=m.get('symbols',[])
 def anydef(n):return any(x['name']==n and x.get('function_defined') for x in syms)
 z=dict(m);z.pop('symbols',None)
 z.update(owner_defined={x:anydef(x) for x in WIFI_OWNER_APIS},camera_owner_defined={x:anydef(x) for x in CAMERA_OWNER_APIS},camera_bridge_defined={x:anydef(x) for x in CAMERA_BRIDGE_APIS},modem_owner_defined={x:anydef(x) for x in MODEM_OWNER_APIS},wsa_defined={x:anydef(x) for x in WSA_APIS},haptic_owner_defined={x:anydef(x) for x in HAPTIC_OWNER_APIS},haptic_bridge_defined={x:anydef(x) for x in HAPTIC_BRIDGE_APIS},audio_owner_defined={x:anydef(x) for x in AUDIO_OWNER_APIS},als_owner_defined={x:anydef(x) for x in ALS_OWNER_APIS},als_bridge_defined={x:anydef(x) for x in ALS_BRIDGE_APIS},bt_owner_defined={x:anydef(x) for x in BT_OWNER_APIS},share_defined={x:anydef(x) for x in SHARE_APIS},worker_defined={x:anydef(x) for x in WORKER_APIS},
  native_defined={x:anydef(x) for x in NATIVE_APIS},bridge_defined={x:anydef(x) for x in arm.BRIDGE_APIS},bt_bridge_defined={x:anydef(x) for x in BT_BRIDGE_APIS},wifi_bridge_defined={x:anydef(x) for x in WIFI_BRIDGE_APIS},
  pe_defined={x:anydef(x) for x in arm.PE_METHODS},
  host_hooks=sorted(x['name'] for x in syms for h in HOOKS if h in x['name']))
 return z

def object_validation(path,kind='owner'):
 if not Path(path).is_file():return {'valid':False,'error':'missing'}
 m=arm.macho_symbols(path);syms=m.get('symbols',[])
 defnames={s['name'] for s in syms if s.get('defined')}
 undef=sorted(s['name'] for s in syms if not s.get('defined'))
 hooks=sorted(s['name'] for s in syms for h in HOOKS if h in s['name'])
 want=arm.PE_METHODS if kind=='pe' else (HAPTIC_BRIDGE_APIS if kind=='hapticbridge' else (MODEM_OWNER_APIS if kind=='modem' else (CAMERA_OWNER_APIS if kind=='owner' else MODEM_OWNER_APIS)))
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
  try:checks['frozen_control_hashes']=all(sha(ci[k]['copy'])==ci[k]['copy_sha256']==ci[k]['sha256'] for k in ('compile-commands.json','link-flags.txt','r192-evidence.json'))
  except Exception:checks['frozen_control_hashes']=False
  units=e.get('compile_units',{})
  checks['compile_units_exact_owner']=isinstance(units,dict) and set(units)=={'pe','hapticbridge'}
  si=e.get('source_identity',{})
  checks['source_identity_exact']=sha(PE_SOURCE)==EXPECTED_PE and sha(LIVE_PE)==EXPECTED_LIVE_PE and sha(FILES_ARM)==EXPECTED_FILES_ARM and sha(HB_CPP)==EXPECTED_HB_CPP and sha(HB_H)==EXPECTED_HB_H and si.get('pe_source_sha256')==EXPECTED_PE and si.get('live_pe_sha256')==EXPECTED_LIVE_PE and si.get('files_arm_sha256')==EXPECTED_FILES_ARM and si.get('hb_cpp_sha256')==EXPECTED_HB_CPP and si.get('hb_h_sha256')==EXPECTED_HB_H
  checks['source_identity_matches_true']=all(si.get(k) is True for k in ('pe_source_match','live_pe_unchanged','files_arm_unchanged','staged_differs_from_live','hb_cpp_match','hb_h_match'))
  checks['source_identity_expected_consistent']=all(si.get(kk+'_expected')==v and si.get(kk+'_sha256')==v for kk,v in [('pe_source',EXPECTED_PE),('live_pe',EXPECTED_LIVE_PE),('files_arm',EXPECTED_FILES_ARM),('hb_cpp',EXPECTED_HB_CPP),('hb_h',EXPECTED_HB_H)])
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
   checks[kind+'_actual_source_frozen_identity']=u.get('source')==mntify(fcs.get('frozen','/missing')) and sha(u.get('source','/missing'))==(EXPECTED_PE if kind=='pe' else EXPECTED_HB_CPP)==fcs.get('sha256')==u.get('source_sha256')
   try:srel,_x=arm.canonical_project_readonly(u.get('source','/missing'),u.get('compile_cwd','/'))
   except Exception:srel=None
   checks[kind+'_actual_source_in_rawdeps']=bool(srel and srel in u.get('before_snapshot',{}).get('dependencies',{}) and srel in u.get('after_snapshot',{}).get('dependencies',{}))
   hname='/AppleARMPE.h' if kind=='pe' else '/i9100_haptic_provider_bridge.h'
   hits=[(kk,v) for snap in ('before_snapshot','after_snapshot') for kk,v in u.get(snap,{}).get('dependencies',{}).items() if kk.endswith(hname)]
   checks[kind+'_frozen_header_identity']=bool(hits) and all(v.get('sha256')==(EXPECTED_PE_H if kind=='pe' else EXPECTED_HB_H) and sha(v.get('copy','/missing'))==v.get('copy_sha256')==(EXPECTED_PE_H if kind=='pe' else EXPECTED_HB_H) for kk,v in hits)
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
  checks['ordered_899']=len(ordered)==899
  checks['aux2']=len(l.get('aux_inputs',[]))==2
  try:checks['ordered_hashes']=all(Path(x['frozen']).is_file() and sha(x['frozen'])==x['sha256']==x['copy_sha256'] for x in ordered)
  except Exception:checks['ordered_hashes']=False
  try:
   base=json.loads(Path(ci['r192-evidence.json']['copy']).read_text())['comparison_link']
   bo=base['ordered_inputs']
   checks['baseline_order_preserved']=[x['index'] for x in ordered[:898]]==[x['index'] for x in bo]
   checks['baseline_input_hashes']=all(ordered[i]['sha256']==bo[i]['sha256'] for i in range(898) if i!=817)
   try:
    bksha=base.get('kernel_sha256')
    checks['baseline_kernel_sha']=bool(bksha) and len(bksha)==64 and base.get('ordered_input_count')==898
   except Exception:checks['baseline_kernel_sha']=False
   checks['wsa_slot_887']=ordered[887].get('replacement_kind')=='reused-wsa' and ordered[887]['index']==887 and ordered[887]['sha256']==EXPECTED_WSA_OBJECT
   checks['bridge_slot_890_baseline']=ordered[890].get('index')==890 and ordered[890].get('replacement_kind')=='new-bt-bridge' and ordered[890].get('baseline_match') is True
   checks['cameraowner_slot_895_baseline']=ordered[895].get('index')==895 and ordered[895].get('replacement_kind')=='new-camera-owner' and ordered[895].get('baseline_match') is True
   checks['camerabridge_slot_896_baseline']=ordered[896].get('index')==896 and ordered[896].get('replacement_kind')=='new-camera-bridge' and ordered[896].get('baseline_match') is True
   checks['modemowner_slot_897_baseline']=ordered[897].get('index')==897 and ordered[897].get('replacement_kind')=='new-modem-owner' and ordered[897].get('baseline_match') is True
   checks['hapticowner_slot_886_present']=ordered[886].get('index')==886 and ordered[886].get('replacement_kind')=='new-haptic-owner' and ordered[886].get('baseline_match') is True
   checks['stagedpe_slot_817']=ordered[817].get('index')==817 and ordered[817].get('replacement_kind')=='staged-pe-all' and ordered[817].get('baseline_source') is None and sha(ordered[817]['frozen'])==units['pe']['object_sha256']==ordered[817].get('sha256')
   checks['stagedpe_single_replacement']=sum(1 for x in ordered if x.get('replacement_kind')=='staged-pe-all')==1
   checks['hapticbridge_slot_898']=ordered[898].get('index')==898 and ordered[898].get('replacement_kind')=='new-haptic-bridge' and ordered[898].get('baseline_source') is None and sha(ordered[898]['frozen'])==units['hapticbridge']['object_sha256']==ordered[898].get('sha256')
   checks['final_filelist_sha']=sha(l.get('final_filelist','/missing'))==l.get('final_filelist_sha256')
   try:
    flines=Path(l.get('final_filelist','/missing')).read_text().splitlines()
    checks['final_filelist_lines_exact']=len(flines)==len(ordered) and all(flines[i].strip()==ordered[i].get('frozen_mnt') for i in range(len(ordered)))
   except Exception:checks['final_filelist_lines_exact']=False
   flags=shlex.split(Path(ci['link-flags.txt']['copy']).read_text().strip().splitlines()[-1])
   uargs=[]
   for sym in arm.BRIDGE_APIS+arm.OWNER_APIS+WIFI_OWNER_APIS+SHARE_APIS+WSA_APIS+HAPTIC_OWNER_APIS+HAPTIC_BRIDGE_APIS+BT_OWNER_APIS+BT_BRIDGE_APIS+WIFI_BRIDGE_APIS+ALS_OWNER_APIS+ALS_BRIDGE_APIS+CAMERA_OWNER_APIS+CAMERA_BRIDGE_APIS+MODEM_OWNER_APIS+AUDIO_OWNER_APIS:uargs+=['-Wl,-u,'+sym]
   expected_link=flags+uargs+['-filelist',mntify(l.get('final_filelist','/missing'))]+[x.get('frozen_mnt') for x in l.get('aux_inputs',[])]+['-o',mntify(l.get('kernel','/missing'))]
   checks['link_command_exact_frozen_template']=l.get('command')==expected_link
   checks['link_explicit_retention_symbols']=all('-Wl,-u,'+x in (l.get('command') or []) for x in arm.BRIDGE_APIS+arm.OWNER_APIS+WIFI_OWNER_APIS+SHARE_APIS+WSA_APIS+HAPTIC_OWNER_APIS+HAPTIC_BRIDGE_APIS+BT_OWNER_APIS+BT_BRIDGE_APIS+WIFI_BRIDGE_APIS+ALS_OWNER_APIS+ALS_BRIDGE_APIS+CAMERA_OWNER_APIS+CAMERA_BRIDGE_APIS+MODEM_OWNER_APIS+AUDIO_OWNER_APIS)
  except Exception as ex:
   checks['link_command_exact_frozen_template']=False;details['link_error']=repr(ex)
  kern=Path(l.get('kernel','/missing'));ks=kernel_summary(kern) if kern.is_file() else {}
  checks['kernel_sha']=kern.is_file() and sha(kern)==l.get('kernel_sha256')
  checks['kernel_macho_arm_executable']=bool(ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2)
  for key,names in [('owner_defined',WIFI_OWNER_APIS),('camera_owner_defined',CAMERA_OWNER_APIS),('camera_bridge_defined',CAMERA_BRIDGE_APIS),('modem_owner_defined',MODEM_OWNER_APIS),('wsa_defined',WSA_APIS),('haptic_owner_defined',HAPTIC_OWNER_APIS),('haptic_bridge_defined',HAPTIC_BRIDGE_APIS),('audio_owner_defined',AUDIO_OWNER_APIS),('als_owner_defined',ALS_OWNER_APIS),('als_bridge_defined',ALS_BRIDGE_APIS),('bt_owner_defined',BT_OWNER_APIS),('bt_bridge_defined',BT_BRIDGE_APIS),('wifi_bridge_defined',WIFI_BRIDGE_APIS),('share_defined',SHARE_APIS),('worker_defined',WORKER_APIS),('native_defined',NATIVE_APIS),('bridge_defined',arm.BRIDGE_APIS),('pe_defined',arm.PE_METHODS)]:
   checks['kernel_'+key]=isinstance(ks.get(key),dict) and set(ks[key])==set(names) and all(ks[key].values())
  checks['kernel_no_host_hooks']=not ks.get('host_hooks')
  # R193 unified-gate evidence: every provider bridge boot symbol is defined in
  # the linked kernel exactly once, and the staged PE object references all six.
  try:
   pus=arm.macho_symbols(units['pe']['object']).get('symbols',[]) if units.get('pe') else []
   bootrefs=['_i9100_audio_provider_bridge_boot','_i9100_haptic_provider_bridge_boot','_i9100_bt_provider_bridge_boot','_i9100_wifi_provider_bridge_boot','_i9100_als_provider_bridge_boot','_i9100_camera_provider_bridge_boot']
   checks['stagedpe_bootrefs_all']=all(any(s['name']==b for s in pus) for b in bootrefs)
   allsyms=arm.macho_symbols(kern).get('symbols',[]) if kern.is_file() else []
   checks['kernel_no_duplicate_boots']=all(sum(1 for s in allsyms if s['name']==b and s.get('defined'))<=1 for b in bootrefs)
   undefnames={s['name'] for s in allsyms if s.get('undefined') and s.get('name','').startswith('_i9100_')}
   defnames={s['name'] for s in allsyms if s.get('defined') and s.get('name','').startswith('_i9100_')}
   checks['kernel_zero_undefined']=not (undefnames-defnames)
  except Exception:
   checks['stagedpe_bootrefs_all']=False;checks['kernel_no_duplicate_boots']=False;checks['kernel_zero_undefined']=False
  details['kernel_recomputed']={k:ks.get(k) for k in ('symbol_count','owner_defined','worker_defined','native_defined','host_hooks')}
 except Exception as ex:
  print('WIFI-ARM-VERIFY-FAIL',repr(ex));return 1
 ok=all(checks.values());print('WIFI-ARM-VERIFY-'+('PASS' if ok else 'FAIL'),json.dumps({'checks':checks,'details':details},sort_keys=True))
 return 0 if ok else 1

def verify_object_mode(path,kind):
 if kind not in ('pe','hapticbridge','owner','modem'):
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
 canonical=out/'peripheralsall-arm-evidence.json'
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
   base=json.loads((out/'controls-copy/r192-evidence.json').read_text()) if (out/'controls-copy/r192-evidence.json').is_file() else None
   write(op,Path(data['compile_units']['pe']['object']).read_bytes()[:-16]+b'\0'*16)
   data['compile_units']['pe']['object']=str(op)
   # deliberately keep original object_sha256 so corruption surfaces as owner_object_sha/valid_recomputed false (Gemini wave3 fix)
  write_json(cp,data)
  rc,log=capture_verify(cp)
  results.append({'name':name,'control_copy':str(cp),'verify_log':str(log),'verify_rc':rc,'expected_rc':1,'pass':rc==1})
  return rc
 one('missing-pe-tu',lambda d:d['compile_units'].pop('pe',None))
 def rawdep(d):
  deps=d['compile_units']['pe']['before_snapshot']['dependencies'];deps.pop(next(iter(deps)),None)
 one('pe-rawdep-entry-missing',rawdep)
 one('wrong-pe-identity-f75',lambda d:d['source_identity'].update(pe_source_sha256='0'*64,pe_source_match=True))
 def utcmut(d):
  d['compile_units']['pe']['compile']['started_utc']=d['compile_units']['pe']['compile']['ended_utc']
  d['compile_units']['pe']['before_snapshot']['capture_complete_utc_before_compile']=d['compile_units']['pe']['compile']['ended_utc']
 one('utc-order-violation-f76',utcmut)
 def ordermut(d):
  a,b=d['comparison_link']['ordered_inputs'][0],d['comparison_link']['ordered_inputs'][1]
  d['comparison_link']['ordered_inputs'][0],d['comparison_link']['ordered_inputs'][1]=b,a
 one('wrong-preserved-input-order',ordermut)
 def flagsmut(d):
  cmd=d['comparison_link']['command'];sym='-Wl,-u,'+HAPTIC_BRIDGE_APIS[0]
  d['comparison_link']['command']=[x for x in cmd if x!=sym]
 one('missing-owner-retention-flag',flagsmut)
 one('pe-object-corrupted',lambda d:None,True)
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
 out=canonical/('peripheralsall-arm-work-'+stamp);out.mkdir(parents=False,exist_ok=False)
 logs=out/'logs';objects=out/'objects';stage=out/'source-stage';depcopy=out/'dependency-copy';frozen=out/'frozen-final';faux=out/'frozen-aux'
 for d in (logs,objects,stage,depcopy,frozen,faux):d.mkdir(parents=True,exist_ok=True)
 ev={'wave':'devin-wave10-20261130','started_utc':utc(),'outroot':str(out),'zero_delete':True,'result':'INCOMPLETE','violations':[],
     'boundary':'comparison kernel only; not current mainline; not zImage; NOT_DEPLOYABLE'}
 try:
  for required in (TEMPLATE,LINKFLAGS,R192_EVIDENCE,PE_SOURCE,LIVE_PE,HB_CPP,HB_H):
   if not required.is_file():raise RuntimeError('required control missing '+str(required))
  ev['source_identity']={'pe_source_sha256':sha(PE_SOURCE),'pe_source_expected':EXPECTED_PE,'pe_source_match':sha(PE_SOURCE)==EXPECTED_PE,
    'live_pe_sha256':sha(LIVE_PE),'live_pe_expected':EXPECTED_LIVE_PE,'live_pe_unchanged':sha(LIVE_PE)==EXPECTED_LIVE_PE,
    'files_arm_sha256':sha(FILES_ARM),'files_arm_expected':EXPECTED_FILES_ARM,'files_arm_unchanged':sha(FILES_ARM)==EXPECTED_FILES_ARM,
    'staged_differs_from_live':sha(PE_SOURCE)!=sha(LIVE_PE),
    'hb_cpp_sha256':sha(HB_CPP),'hb_cpp_expected':EXPECTED_HB_CPP,'hb_cpp_match':sha(HB_CPP)==EXPECTED_HB_CPP,
    'hb_h_sha256':sha(HB_H),'hb_h_expected':EXPECTED_HB_H,'hb_h_match':sha(HB_H)==EXPECTED_HB_H}
  if not all(v for k,v in ev['source_identity'].items() if k.endswith('_match')):raise RuntimeError('source identity mismatch')
  (stage/'controls').mkdir(parents=True)
  ev['control_inputs']={}
  for n,p in [('compile-commands.json',TEMPLATE),('link-flags.txt',LINKFLAGS),('r192-evidence.json',R192_EVIDENCE)]:
   cp=stage/'controls'/n;write(cp,p.read_bytes());ev['control_inputs'][n]={'original':str(p),'copy':str(cp),'sha256':sha(p),'copy_sha256':sha(cp),'bytes':p.stat().st_size}
  platform_files=[]
  for p in sorted(PLATFORM.iterdir()):
   if p.is_file() and p.suffix in ('.h','.cpp','.inc'):
    dst=stage/'platform'/p.name;write(dst,p.read_bytes());platform_files.append({'source':str(p),'stage':str(dst),'sha256':sha(p),'bytes':p.stat().st_size})
  pe_src=stage/'pe/AppleARMPE.cpp'
  ev['platform_stage_count']=len(platform_files)
  (stage/'pe').mkdir(parents=True,exist_ok=True)
  write(pe_src,PE_SOURCE.read_bytes())
  hb_src=stage/'platform/i9100_haptic_provider_bridge.cpp'
  ev['frozen_compile_sources']={'pe':{'source':str(PE_SOURCE),'frozen':str(pe_src),'sha256':sha(pe_src)},'hapticbridge':{'source':str(HB_CPP),'frozen':str(hb_src),'sha256':sha(hb_src)}}
  cwd=BUILD/'iokit/RELEASE';env=dict(os.environ);env['PATH']=str(ROOT/'assets/i9100-toolchain/bin')+':'+env.get('PATH','')
  env.update(TC=str(ROOT/'assets/i9100-toolchain'),SDKROOT='/',LD64_WRAPPER=str(ROOT/'assets/i9100-toolchain/bin/ld64'),SRCROOT=str(WT))
  gc={};units={}
  units['pe']=arm.compile_one('pe',pe_src,'iokit/AppleARMPE.cpo',objects/'AppleARMPE.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  units['hapticbridge']=arm.compile_one('hapticbridge',hb_src,'iokit/IOS7I9100SDMMC.cpo',objects/'i9100_haptic_provider_bridge.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  units['hapticbridge']['object_validation']=object_validation(units['hapticbridge']['object'],'hapticbridge')
  units['pe']['object_validation']=object_validation(units['pe']['object'],'pe')
  for kind in ('pe','hapticbridge'):
   if units[kind]['object_validation'].get('valid') and not units[kind]['compile']['rc'] and not units[kind]['prescan']['rc']:
    units[kind]['ok']=True
  ev['compile_units']=units;ev['dependency_copy_count']=len(gc)
  bad=[k for k,u in units.items() if not u.get('ok')]
  if bad:ev['violations'].append('compile-validation:'+','.join(bad));raise RuntimeError('real ARM compile validation failed')
  base=json.loads((stage/'controls/r192-evidence.json').read_text())['comparison_link']
  bo=base['ordered_inputs'];ba=base['aux_inputs']
  if len(bo)!=898 or len(ba)!=2 or base.get('kernel_sha256')!=EXPECTED_R192_KERNEL:raise RuntimeError('R192 baseline identity mismatch')
  ordered=[]
  for x in bo:
   dst=frozen/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1])
   if x['index']==817:
    rec=freeze_copy(units['pe']['object'],dst,sha(units['pe']['object']))
    rec.update(index=817,baseline_source=None,baseline_match=True,replacement_kind='staged-pe-all')
   else:
    rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_match=x.get('baseline_match'),replacement_kind=x.get('replacement_kind'))
   ordered.append(rec)
  hbdst=frozen/'0898-i9100_haptic_provider_bridge.cpp.cpo'
  hbrec=freeze_copy(units['hapticbridge']['object'],hbdst,sha(units['hapticbridge']['object']))
  hbrec.update(index=898,baseline_source=None,replacement_kind='new-haptic-bridge');ordered.append(hbrec)
  aux=[]
  for x in ba:
   dst=faux/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1])
   rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'))
   aux.append(rec)
  if sum(1 for x in ordered[:898] if x['baseline_match'])!=898 or sum(1 for x in aux if x['baseline_match'])!=2:
   ev['violations'].append('baseline-copy-drift')
  providers={}
  for rec in ordered[:898]:
   for s in arm.macho_symbols(rec['frozen']).get('symbols',[]):
    if s['name'] in WORKER_APIS+NATIVE_APIS and s.get('defined') and s['name'] not in providers:
     providers[s['name']]={'index':rec['index'],'input':rec['frozen'],'sha256':rec['sha256']}
  missing=[x for x in WORKER_APIS+NATIVE_APIS if x not in providers]
  final_list=out/'link.filelist';text(final_list,'\n'.join(x['frozen_mnt'] for x in ordered)+'\n')
  flags=shlex.split((stage/'controls/link-flags.txt').read_text().strip().splitlines()[-1])
  kernel=out/'mach_kernel-peripheralsall.sys';auxargs=[x['frozen_mnt'] for x in aux]
  uargs=[]
  for sym in arm.BRIDGE_APIS+arm.OWNER_APIS+WIFI_OWNER_APIS+SHARE_APIS+WSA_APIS+HAPTIC_OWNER_APIS+HAPTIC_BRIDGE_APIS+BT_OWNER_APIS+BT_BRIDGE_APIS+WIFI_BRIDGE_APIS+ALS_OWNER_APIS+ALS_BRIDGE_APIS+CAMERA_OWNER_APIS+CAMERA_BRIDGE_APIS+MODEM_OWNER_APIS+AUDIO_OWNER_APIS:uargs+=['-Wl,-u,'+sym]
  linkcmd=flags+uargs+['-filelist',mntify(final_list)]+auxargs+['-o',mntify(kernel)]
  lr=run(linkcmd,BUILD,logs,'peripheralsall-comparison-link',env)
  ks=kernel_summary(kernel)
  ev['comparison_link']={'baseline_source':str(R192_EVIDENCE),'baseline_kernel_sha256':base.get('kernel_sha256'),
   'ordered_inputs':ordered,'ordered_input_count':len(ordered),'aux_inputs':aux,'final_filelist':str(final_list),
   'final_filelist_sha256':sha(final_list),'baseline_providers':providers,'missing_baseline_providers':missing,
   'command':linkcmd,'u_retention':'inherit seven audio bridge retentions and explicitly retain the bt provider bridge, bt owner, radio share, wifi platform owner and wifi provider bridge public APIs because no production caller exists yet',
   'run':lr,'kernel':str(kernel),'kernel_exists':kernel.exists(),'kernel_sha256':sha(kernel) if kernel.exists() else None,
   'kernel_bytes':kernel.stat().st_size if kernel.exists() else 0,'kernel_symbols':ks}
  okkern=bool(kernel.exists() and ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2
   and all(ks.get('owner_defined',{}).values()) and all(ks.get('camera_owner_defined',{}).values()) and all(ks.get('camera_bridge_defined',{}).values()) and all(ks.get('modem_owner_defined',{}).values()) and all(ks.get('wsa_defined',{}).values()) and all(ks.get('haptic_owner_defined',{}).values()) and all(ks.get('haptic_bridge_defined',{}).values()) and all(ks.get('audio_owner_defined',{}).values()) and all(ks.get('als_owner_defined',{}).values()) and all(ks.get('als_bridge_defined',{}).values()) and all(ks.get('bt_owner_defined',{}).values()) and all(ks.get('bt_bridge_defined',{}).values()) and all(ks.get('wifi_bridge_defined',{}).values()) and all(ks.get('share_defined',{}).values()) and all(ks.get('worker_defined',{}).values()) and all(ks.get('native_defined',{}).values())
   and all(ks.get('bridge_defined',{}).values()) and all(ks.get('pe_defined',{}).values()) and not ks.get('host_hooks'))
  if lr['rc'] or not kernel.exists() or len(ordered)!=899 or len(aux)!=2 or missing or not okkern:
   ev['violations'].append('comparison-link-validation')
  ev['result']='PASS' if not ev['violations'] else 'FAIL'
 except Exception as e:
  ev['result']='FAIL';ev['error']=repr(e)
  if 'exception' not in ev['violations']:ev['violations'].append('exception')
 ev['finished_utc']=utc();write_json(out/'peripheralsall-arm-evidence.json',ev)
 if ev['result']=='PASS':
  vrc=verify_report(out/'peripheralsall-arm-evidence.json')
  ev['pure_verify']={'report':str(out/'peripheralsall-arm-evidence.json'),'rc':vrc}
  ev['negative_controls']=negative_controls(out,ev)
  write_json(out/'peripheralsall-arm-evidence.json',ev)
  if vrc or not ev['negative_controls']['ok']:
   ev['result']='FAIL';write_json(out/'peripheralsall-arm-evidence.json',ev)
 print('PERIPHERALS-ALL-R193-ARM-CHECK-'+ev['result']);print('EVIDENCE',out)
 return 0 if ev['result']=='PASS' else 1
if __name__=='__main__':sys.exit(main())
