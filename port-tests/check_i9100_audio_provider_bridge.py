#!/usr/bin/env python3
"""Compile and execute the default-OFF audio provider-registration bridge with
the real owner/board/PCM chain and the real staged native parent. Host-only,
no ARM/kernel link/hardware/sound."""
import hashlib,json,os,re,shutil,subprocess,sys,time
from pathlib import Path
ROOT=Path('/root/i9100d');REPO=ROOT/'xnu-S2I9100';PLATFORM=REPO/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
R124_STAGE=ROOT/'_relay/rounds/R124/staged/i9100_peripheral_native.cpp'
R124_STAGE_SHA='756001de9e4f50aebb3310db93b325db44cf9d1e91487a19f1d191038d37fe47'
REQUIRED_SCOPE={'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_provider_bridge.h','iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_provider_bridge.cpp','port-tests/i9100_audio_provider_bridge_test.cpp','port-tests/check_i9100_audio_provider_bridge.py','port-tests/i9100_audio_provider_bridge.json','port-tests/i9100_audio_provider_bridge_integration.patch'}
C_SOURCES=['i9100_audio_power.c','i9100_audss.c','i9100_mc1n2.c','i9100_dma_guard.c','i9100_pl330.c','i9100_i2s.c','i9100_pcm_stream.c','i9100_gpio_broker.c','i9100_clock_gates.c','i9100_peripheral_board.c','i9100_irq_registry.c','i9100_irq_router.c','i9100_pcm_ring.c','i9100_pl330_ring.c','i9100_audio_user_session.c','i9100_i2c_samsung.c','i9100_uart_bluetooth.c','i9100_sdio.c','i9100_irq_cascade.c']
CPP_SOURCES=['i9100_audio_native.cpp','i9100_audio_board_native.cpp','i9100_audio_worker.cpp','i9100_pl330_ring_native.cpp','i9100_pl330_ring_mmio.cpp','i9100_audio_gated.cpp','IOS6I9100AudioPCM.cpp','i9100_audio_platform_owner.cpp','i9100_audio_provider_bridge.cpp','i9100_gpio2_shared.cpp']
SCENARIOS=['disabled-zero-actions','missing-provider-boot','malformed-descriptor','output-request-reject','register-start-close-unregister','boot-hook-valid','reentrant-start','threads','stale-copy-handle','provider-revocation-profile','unsafe-evidence-reject','board-close-debt','evidence-release-debt','user-close-debt','register-reentrant-busy','register-operation-held','register-unregister-race','generation-limit','provider-release-debt']
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def text(p,s):p.parent.mkdir(parents=True,exist_ok=True);p.write_text(s,encoding='utf8',newline='\n')
def run(argv,cwd,out,label,env=None):
 r=subprocess.run([str(x) for x in argv],cwd=str(cwd),env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
 so=out/(label+'.stdout');se=out/(label+'.stderr');so.write_bytes(r.stdout);se.write_bytes(r.stderr)
 return {'argv':[str(x) for x in argv],'cwd':str(cwd),'returncode':r.returncode,'stdout_path':str(so),'stdout_sha256':sha(so),'stdout_bytes':len(r.stdout),'stderr_path':str(se),'stderr_sha256':sha(se),'stderr_bytes':len(r.stderr)}
def validate_context(out_root):
 if os.environ.get('I9100_CPU_CAPPED')!='1':raise ValueError('I9100_CPU_CAPPED=1 required')
 round_id=os.environ.get('I9100_RELAY_ROUND','')
 if not re.fullmatch(r'R[0-9]{3}',round_id):raise ValueError('bad relay round')
 canonical=(ROOT/'_relay/rounds'/round_id).resolve()
 if Path(out_root).resolve()!=canonical:raise ValueError('out root mismatch')
 tj=canonical/'task.json';tm=canonical/'task.md';task=json.loads(tj.read_text())
 if task.get('round')!=round_id or task.get('task_sha256')!=sha(tm):raise ValueError('task mismatch')
 if set(task.get('scope',{}).get('xnu-S2I9100',[]))!=REQUIRED_SCOPE:raise ValueError('scope mismatch')
 return round_id,canonical,task
def freeze_inputs(out):
 root=out/'frozen-input';platform=root/'platform';sdk=root/'offline-native-sdk';pt=root/'port-tests';conf=root/'conf'
 for d in (platform,sdk,pt,conf):d.mkdir(parents=True,exist_ok=True)
 manifest=[]
 for p in sorted(PLATFORM.iterdir()):
  if p.is_file() and p.suffix in ('.h','.c','.cpp'):
   d=platform/p.name;d.write_bytes(p.read_bytes());manifest.append({'source':str(p),'frozen':str(d),'sha256':sha(d),'bytes':d.stat().st_size})
 for p in sorted((REPO/'port-tests/offline-native-sdk').rglob('*')):
  if p.is_file():
   rel=p.relative_to(REPO/'port-tests/offline-native-sdk');d=sdk/rel;d.parent.mkdir(parents=True,exist_ok=True);d.write_bytes(p.read_bytes());manifest.append({'source':str(p),'frozen':str(d),'sha256':sha(d),'bytes':d.stat().st_size})
 p=REPO/'iokit/conf/files.arm';d=conf/'files.arm';d.write_bytes(p.read_bytes());manifest.append({'source':str(p),'frozen':str(d),'sha256':sha(d),'bytes':d.stat().st_size})
 for name in ['i9100_audio_provider_bridge_test.cpp','i9100_gpio2_shared_adapters.patch','i9100_gpio2_single_owner.patch','i9100_gpio2_parent_borrow.patch','i9100_gpio2_parent_bootstrap.patch','i9100_gpio2_parent_bootstrap_integration.patch','i9100_audio_platform_owner_integration.patch','i9100_audio_provider_bridge_integration.patch']:
  p=REPO/'port-tests'/name;d=pt/name;d.write_bytes(p.read_bytes());manifest.append({'source':str(p),'frozen':str(d),'sha256':sha(d),'bytes':d.stat().st_size})
 return manifest
def parent_wrapper():
 return '''/* generated R162 observer TU: includes the exact R124 staged native bytes. */\n#include "staged/i9100_peripheral_native.cpp"\nextern "C" uintptr_t ap_parent_owner(void){return (uintptr_t)__sync_fetch_and_add(&single_owner,0);}\nextern "C" unsigned ap_parent_children(void){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o?__sync_fetch_and_add(&o->children,0):0U;}\nextern "C" int ap_parent_root(void){return (int)__sync_fetch_and_add(&single_root,0);}\nextern "C" int ap_parent_root_hold(void){return (int)__sync_fetch_and_add(&single_root_hold.owned,0);}\nextern "C" int ap_parent_boot_state(void){return (int)__sync_fetch_and_add(&boot_state,0);}\nextern "C" int ap_parent_op(void){return (int)__sync_fetch_and_add(&single_op,0);}\nextern "C" uintptr_t ap_parent_reg(unsigned index){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&index<MAP_COUNT?(uintptr_t)o->regs[index]:0;}\nextern "C" uintptr_t ap_parent_irqs(void){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o?(uintptr_t)&o->irqs:0;}\nextern "C" unsigned ap_parent_gpio_owner(unsigned bank,unsigned pin){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&bank<I9100_BANK_COUNT&&pin<8?__sync_fetch_and_add(&o->gpio.banks[bank].owners[pin],0):0U;}\nextern "C" unsigned ap_parent_clock_refs(unsigned gate){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&gate<I9100_GATE_COUNT?__sync_fetch_and_add(&o->clocks.gates[gate].refs,0):0U;}\nextern "C" unsigned ap_parent_i2c_live(unsigned index){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&index<3?__sync_fetch_and_add(&o->buses[index].live,0):0U;}\nextern "C" unsigned ap_parent_i2c_owner_kind(unsigned index){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&index<3&&o->buses[index].owner?o->buses[index].owner->kind:0U;}\nextern "C" unsigned ap_parent_i2c_bus_enabled(unsigned index){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&index<3?o->buses[index].bus.enabled:0U;}\n'''
def parse_nm(text_bytes):
 defined=set();undefined=set()
 for line in text_bytes.decode(errors='replace').splitlines():
  parts=line.split()
  if len(parts)>=3 and parts[1] in 'TtWw':defined.add(parts[2])
  elif len(parts)>=2 and parts[0]=='U':undefined.add(parts[1])
 return defined,undefined


PATCH_CHAIN=[
 ('r115-paired',REPO/'port-tests/i9100_gpio2_shared_adapters.patch'),
 ('r119-single',REPO/'port-tests/i9100_gpio2_single_owner.patch'),
 ('r121-borrow',REPO/'port-tests/i9100_gpio2_parent_borrow.patch'),
 ('r124-bootstrap',REPO/'port-tests/i9100_gpio2_parent_bootstrap.patch'),
 ('r124-pe',REPO/'port-tests/i9100_gpio2_parent_bootstrap_integration.patch'),
 ('owner-object',REPO/'port-tests/i9100_audio_platform_owner_integration.patch'),
 ('r165-bridge',REPO/'port-tests/i9100_audio_provider_bridge_integration.patch'),
]
FILES_ARM_REQUIRED=[
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_peripheral_native.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_gpio2_shared.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_gpio_broker.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_clock_gates.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_peripheral_board.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_irq_registry.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_irq_router.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_irq_cascade.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_i2c_samsung.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_uart_bluetooth.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_sdio.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_platform_owner.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_provider_bridge.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS6I9100AudioPCM.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_board_native.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_worker.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_native.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_gated.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_pl330_ring_native.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_pl330_ring_mmio.cpp',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_power.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audss.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_mc1n2.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_dma_guard.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_pl330.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_i2s.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_pcm_stream.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_pcm_ring.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_pl330_ring.c',
 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_user_session.c',
]
def stage_integration_validation(out):
 stage=out/'stage-integration';stage.mkdir()
 frozen_pt=out/'frozen-input/port-tests'
 patch_chain=[(label,frozen_pt/path.name) for label,path in PATCH_CHAIN]
 def copy_rel(src,rel):
  d=stage/rel;d.parent.mkdir(parents=True,exist_ok=True);d.write_bytes(src.read_bytes())
 platform_rel='iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/'
 frozen_platform=out/'frozen-input/platform'
 for name in ['IOS7I9100SDMMC.cpp','i9100_peripheral_native.cpp','AppleARMPE.cpp']:
  copy_rel(frozen_platform/name,platform_rel+name)
 copy_rel(out/'frozen-input/conf/files.arm','iokit/conf/files.arm')
 records=[]
 for label,patch in patch_chain:
  for mode in ['check','apply']:
   argv=['git','-C',str(stage),'apply']+(['--check'] if mode=='check' else [])+[str(patch)]
   rec=run(argv,stage,out,'stage-'+label+'-'+mode)
   rec['patch']=str(patch);rec['patch_sha256']=sha(patch);rec['patch_label']=label;rec['stage_mode']=mode
   records.append(rec)
   if rec['returncode']:raise RuntimeError('stage integration '+label+' '+mode+' failed')
 pe=(stage/platform_rel/'AppleARMPE.cpp').read_text(encoding='utf8')
 base=pe.index('bool AppleARMPE::start')
 pos={
  'parent_bootstrap':pe.index('i9100_peripheral_parent_bootstrap(0)',base),
  'audio_bridge_boot':pe.index('i9100_audio_provider_bridge_boot(this)',base),
  'register_sd':pe.index('ios7i9100_register_sd(this)',base),
  'register_power':pe.index('ios7i9100_register_power(this)',base),
 }
 order_ok=pos['parent_bootstrap']<pos['audio_bridge_boot']<pos['register_sd']<pos['register_power']
 files_text=(stage/'iokit/conf/files.arm').read_text(encoding='utf8')
 missing=[x for x in FILES_ARM_REQUIRED if x not in files_text]
 duplicated=[x for x in FILES_ARM_REQUIRED if files_text.count(x)!=1]
 result={'stage_dir':str(stage),'patch_order':[x[0] for x in PATCH_CHAIN],'patch_inputs':'frozen-input/port-tests copies','source_inputs':'frozen-input platform/conf copies','records':records,
  'pe_positions':pos,'pe_order_ok':order_ok,'files_arm_missing':missing,'files_arm_duplicated':duplicated,
  'files_arm_required_count':len(FILES_ARM_REQUIRED),'live_apply':False,
  'staged_pe_sha256':sha(stage/platform_rel/'AppleARMPE.cpp'),'staged_files_arm_sha256':sha(stage/'iokit/conf/files.arm'),
  'actual_staged_pe_execution':'UNVERIFIED: this round executes the real boot hook in the audio composition binary, but does not compile the full staged AppleARMPE host TU; minimum next file is a dedicated PE host mirror/unified IOService surface.'}
 if not order_ok or missing or duplicated:raise RuntimeError('stage integration content validation failed')
 return result

def main(argv=None,out_root=None):
 try:round_id,round_dir,task=validate_context(out_root or (argv[argv.index('--out-root')+1] if argv and '--out-root' in argv else None))
 except Exception as e:print('AUDIO-PROVIDER-BRIDGE-REFUSED',e);return 2
 stamp=time.strftime('%Y%m%dT%H%M%SZ',time.gmtime())+'-'+str(os.getpid());out=round_dir/('provider-bridge-work-'+stamp);out.mkdir()
 report={'round':round_id,'result':'FAIL','outdir':str(out),'task_sha256':sha(round_dir/'task.md'),'task_json':sha(round_dir/'task.json'),'host_only':True,'arm_compiled':False,'hardware_tested':False,'sound_output':False,'zero_delete':True}
 try:
  if sha(R124_STAGE)!=R124_STAGE_SHA:raise RuntimeError('R124 staged parent source hash mismatch')
  staged=out/'staged';staged.mkdir();shutil.copyfile(R124_STAGE,staged/'i9100_peripheral_native.cpp')
  report['staged_parent']={'source':str(R124_STAGE),'copy':str(staged/'i9100_peripheral_native.cpp'),'sha256':sha(staged/'i9100_peripheral_native.cpp'),'byte_diff':'identical-copy-no-source-patch'}
  manifest=freeze_inputs(out);report['input_manifest']=manifest
  wrapper=out/'audio-parent-model.cpp';text(wrapper,parent_wrapper())
  frozen=out/'frozen-input';inc=['-I'+str(frozen/'offline-native-sdk'),'-I'+str(frozen/'platform'),'-I'+str(frozen/'port-tests')]
  base=['-O1','-Wall','-Wextra','-Werror','-fno-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread','-DI9100_AUDIO_OWNER_MODEL_HOOK=1','-DI9100_AUDIO_PROVIDER_BRIDGE_HOST_TEST=1']+inc
  entries=[];objects=[]
  def comp(src,is_cpp,label):
   obj=out/(label+'.o');dep=out/(label+'.d')
   argv=(['clang++','-std=c++11'] if is_cpp else ['clang','-std=c99'])+base+['-c',str(src),'-o',str(obj),'-MD','-MF',str(dep),'-g']
   rec=run(argv,REPO/'port-tests',out,'compile-'+label);rec.update(source=str(src),source_sha256=sha(src),object=str(obj),depfile=str(dep));entries.append(rec)
   if rec['returncode']:raise RuntimeError('compile failed '+label)
   rec['object_sha256']=sha(obj);rec['object_bytes']=obj.stat().st_size;rec['depfile_sha256']=sha(dep);rec['depfile_bytes']=dep.stat().st_size
   objects.append(obj)
  for name in C_SOURCES:comp(frozen/'platform'/name,False,name)
  for name in CPP_SOURCES:comp(frozen/'platform'/name,True,name)
  comp(wrapper,True,'audio-parent-model.cpp')
  comp(frozen/'port-tests/i9100_audio_provider_bridge_test.cpp',True,'i9100_audio_provider_bridge_test.cpp')
  prod_obj=out/'i9100_audio_provider_bridge.production.o';prod_dep=out/'i9100_audio_provider_bridge.production.d'
  prod_base=[x for x in base if x!='-DI9100_AUDIO_PROVIDER_BRIDGE_HOST_TEST=1']
  prod_argv=['clang++','-std=c++11']+prod_base+['-c',str(frozen/'platform/i9100_audio_provider_bridge.cpp'),'-o',str(prod_obj),'-MD','-MF',str(prod_dep),'-g']
  prod_rec=run(prod_argv,REPO/'port-tests',out,'compile-production-bridge-no-test')
  prod_rec.update(source=str(frozen/'platform/i9100_audio_provider_bridge.cpp'),source_sha256=sha(frozen/'platform/i9100_audio_provider_bridge.cpp'),object=str(prod_obj),depfile=str(prod_dep),not_linked=True)
  entries.append(prod_rec)
  if prod_rec['returncode']:raise RuntimeError('compile failed production bridge no-test')
  prod_rec['object_sha256']=sha(prod_obj);prod_rec['object_bytes']=prod_obj.stat().st_size;prod_rec['depfile_sha256']=sha(prod_dep);prod_rec['depfile_bytes']=prod_dep.stat().st_size
  binary=out/'audio-provider-bridge-model'
  link=['clang++','-no-pie','-std=c++11','-O1','-Wall','-Wextra','-Werror','-fno-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread']+objects+['-o',str(binary)]
  lrec=run(link,REPO/'port-tests',out,'link-audio-provider-bridge')
  lrec['ordered_objects']=[{'index':i,'object':str(x),'sha256':sha(x),'bytes':x.stat().st_size} for i,x in enumerate(objects)]
  report['compile']=entries;report['link']=lrec
  if lrec['returncode']:raise RuntimeError('link failed')
  report['binary_sha256']=sha(binary);report['binary_bytes']=binary.stat().st_size
  test_bytes=(frozen/'port-tests/i9100_audio_provider_bridge_test.cpp').read_text(encoding='utf8')
  forbidden=[]
  for name in ['i9100_peripheral_native_i2c_open','i9100_peripheral_native_i2c_open_owned','i9100_peripheral_native_transport_close','i9100_peripheral_native_hold_get','i9100_peripheral_native_hold_put','i9100_peripheral_parent_borrow','i9100_peripheral_parent_release','i9100_peripheral_native_gpio','i9100_peripheral_native_clocks','i9100_peripheral_native_irqs']:
   for line in test_bytes.splitlines():
    stripped=line.strip()
    if stripped.startswith("int "+name+"(") or stripped.startswith("struct "+name+"("):forbidden.append(name)
  report['parent_facade_duplicate_scan']={'forbidden_definitions_present':forbidden,'clean':not forbidden,
   'note':'test may call real parent factories/observers but must not define duplicate parent/native transport symbols'}
  if forbidden:raise RuntimeError('duplicate parent facade definitions in test')
  if not shutil.which('nm'):raise RuntimeError('nm required for parent symbol provenance')
  wrapper_obj=out/'audio-parent-model.cpp.o';test_obj=out/'i9100_audio_provider_bridge_test.cpp.o'
  wnm=run(['nm','-a',wrapper_obj],out,out,'nm-audio-parent-model')
  tnm=run(['nm','-a',test_obj],out,out,'nm-bridge-test')
  if wnm['returncode'] or tnm['returncode']:raise RuntimeError('nm provenance failed')
  wdef,wundef=parse_nm((out/'nm-audio-parent-model.stdout').read_bytes());tdef,tundef=parse_nm((out/'nm-bridge-test.stdout').read_bytes())
  parent_api=['i9100_peripheral_native_create','i9100_peripheral_parent_bootstrap','i9100_peripheral_parent_borrow','i9100_peripheral_parent_release','i9100_peripheral_native_gpio','i9100_peripheral_native_clocks','i9100_peripheral_native_irqs','i9100_peripheral_native_hold_get','i9100_peripheral_native_hold_put','i9100_peripheral_native_i2c_open','i9100_peripheral_native_i2c_open_owned','i9100_peripheral_native_transport_close']
  missing=[x for x in parent_api if x not in wdef];test_defs=[x for x in parent_api if x in tdef]
  report['parent_symbol_provenance']={'method':'nm -a object-level definitions','wrapper_nm':wnm,'test_nm':tnm,'wrapper_defined_required':sorted(x for x in parent_api if x in wdef),'wrapper_missing_required':missing,'test_defined_parent_symbols':test_defs,'test_undefined_parent_references':sorted(x for x in parent_api if x in tundef),'clean':not missing and not test_defs}
  if missing or test_defs:raise RuntimeError('parent symbol provenance failed')
  report['parent_wrapper']={'path':str(wrapper),'sha256':sha(wrapper),'bytes':wrapper.stat().st_size,'observer_only':True,'staged_include':'staged/i9100_peripheral_native.cpp'}
  pnm=run(['nm','-a',prod_obj],out,out,'nm-production-bridge-no-test')
  if pnm['returncode']:raise RuntimeError('production bridge nm failed')
  pdef,pundef=parse_nm((out/'nm-production-bridge-no-test.stdout').read_bytes())
  hook_symbols=sorted(x for x in pdef|pundef if x.startswith('i9100_audio_provider_bridge_test_') or x.startswith('_i9100_audio_provider_bridge_test_'))
  bridge_source=(frozen/'platform/i9100_audio_provider_bridge.cpp').read_text(encoding='utf8')
  guard_present='#ifdef I9100_AUDIO_PROVIDER_BRIDGE_HOST_TEST' in bridge_source
  report['host_test_guard']={'macro':'I9100_AUDIO_PROVIDER_BRIDGE_HOST_TEST','guard_present':guard_present,'production_compile_sha256':sha(prod_obj),'production_nm':pnm,'production_hook_symbols':hook_symbols,'production_default_closed':guard_present and not hook_symbols,'production_object_not_linked':True}
  if not guard_present or hook_symbols:raise RuntimeError('host test guard production default check failed')
  cases=[]
  for sc in SCENARIOS:
   env=dict(os.environ);env['ASAN_OPTIONS']='detect_leaks=1'
   rec=run([binary,sc],out,out,'case-'+sc,env);rec['scenario']=sc;rec['pass_line']='PASS audio-provider-bridge '+sc+'\n';rec['pass_stdout_exact']=False
   try:rec['pass_stdout_exact']=(out/('case-'+sc+'.stdout')).read_bytes()==rec['pass_line'].encode()
   except Exception:pass
   cases.append(rec)
   if rec['returncode'] or rec['stderr_bytes'] or not rec['pass_stdout_exact']:raise RuntimeError('scenario failed '+sc)
  report['cases']=cases;report['scenarios']=SCENARIOS;report['case_count']=len(cases);report['passed_cases']=len(cases)
  after=[]
  for x in manifest:
   fp=Path(x['frozen']);after.append({'frozen':str(fp),'sha256':sha(fp),'bytes':fp.stat().st_size,'matches_frozen_before':sha(fp)==x['sha256'] and fp.stat().st_size==x['bytes']})
  report['input_manifest_after']=after;report['frozen_inputs_after_match']=all(x['matches_frozen_before'] for x in after)
  report['frozen_input_count']=len(manifest)
  if not report['frozen_inputs_after_match']:raise RuntimeError('frozen input drift after execution')
  report['stage_integration']=stage_integration_validation(out)
  report['result']='PASS'
 except Exception as e:report['error']=repr(e)
 text(out/'report.json',json.dumps(report,indent=1,sort_keys=True)+'\n')
 print('AUDIO-PROVIDER-BRIDGE-CHECK-'+report['result']);print('EVIDENCE',out)
 return 0 if report['result']=='PASS' else 1
if __name__=='__main__':sys.exit(main(sys.argv[1:]))
