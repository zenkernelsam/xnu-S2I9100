#!/usr/bin/env python3
"""Host-only composition of the real haptic owner/worker/Power/PWM/vibrator
chain against the exact R124 staged native parent. No ARM, kernel link, QEMU,
hardware, vibration provider or physical motor claim."""
import hashlib,json,os,re,shutil,subprocess,sys,time
from pathlib import Path
ROOT=Path('/root/i9100d');REPO=ROOT/'xnu-S2I9100';PLATFORM=REPO/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
R124_STAGE=ROOT/'_relay/rounds/R124/staged/i9100_peripheral_native.cpp'
R124_STAGE_SHA='756001de9e4f50aebb3310db93b325db44cf9d1e91487a19f1d191038d37fe47'
REQUIRED_SCOPE={'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_haptic_platform_owner.h','iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_haptic_platform_owner.cpp','port-tests/i9100_haptic_platform_owner_test.cpp','port-tests/check_i9100_haptic_platform_owner.py','port-tests/i9100_haptic_platform_owner.json','port-tests/i9100_haptic_platform_owner_integration.patch'}
C_SOURCES=['i9100_gpio_broker.c','i9100_clock_gates.c','i9100_irq_registry.c','i9100_irq_cascade.c','i9100_peripheral_board.c','i9100_i2c_samsung.c','i9100_uart_bluetooth.c','i9100_sdio.c','i9100_pwm_haptic.c','i9100_vibrator.c','i9100_power_bus.c','i9100_power.c']
CPP_SOURCES=['i9100_power_shared.cpp','i9100_haptic_worker.cpp','i9100_haptic_platform_owner.cpp','i9100_gpio2_shared.cpp']
SCENARIOS=['disabled-missing-invalid','missing-parent','live-pulse-cancel-close','pin-window-valid','pin-invalid-release-debt','provider-revoked-check','check-copy-isolated','worker-create-failure-cleanup','destroy-failure-debt-retry','release-failure-debt','revoked-repulse-no-restart','copy-stale-reject','same-address-generation','generation-limit','threads','callback-reentrant','status-overlap-protect']
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def write(p,s):p.parent.mkdir(parents=True,exist_ok=True);p.write_text(s,encoding='utf8',newline='\n')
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
 task=json.loads((canonical/'task.json').read_text())
 if task.get('round')!=round_id or task.get('task_sha256')!=sha(canonical/'task.md'):raise ValueError('task mismatch')
 if set(task.get('scope',{}).get('xnu-S2I9100',[]))!=REQUIRED_SCOPE:raise ValueError('scope mismatch')
 return round_id,canonical
def freeze_inputs(out):
 root=out/'frozen-input';platform=root/'platform';sdk=root/'offline-native-sdk';pt=root/'port-tests'
 manifest=[]
 for p in sorted(PLATFORM.iterdir()):
  if p.is_file() and p.suffix in ('.h','.c','.cpp','.inc'):
   d=platform/p.name;d.parent.mkdir(parents=True,exist_ok=True);d.write_bytes(p.read_bytes());manifest.append({'source':str(p),'frozen':str(d),'sha256':sha(d),'bytes':d.stat().st_size})
 for p in sorted((REPO/'port-tests/offline-native-sdk').rglob('*')):
  if p.is_file():
   rel=p.relative_to(REPO/'port-tests/offline-native-sdk');d=sdk/rel;d.parent.mkdir(parents=True,exist_ok=True);d.write_bytes(p.read_bytes());manifest.append({'source':str(p),'frozen':str(d),'sha256':sha(d),'bytes':d.stat().st_size})
 for name in ['i9100_haptic_platform_owner_test.cpp','i9100_power_haptic_model.h','i9100_power_test.cpp','i9100_gpio2_shared_adapters.patch','i9100_gpio2_single_owner.patch','i9100_gpio2_parent_borrow.patch','i9100_gpio2_parent_bootstrap.patch','i9100_gpio2_parent_bootstrap_integration.patch','i9100_haptic_platform_owner_integration.patch']:
  p=REPO/'port-tests'/name;d=pt/name;d.parent.mkdir(parents=True,exist_ok=True);d.write_bytes(p.read_bytes());manifest.append({'source':str(p),'frozen':str(d),'sha256':sha(d),'bytes':d.stat().st_size})
 return manifest
def integrate_power_bus_copy(dst):
 data=Path(dst).read_bytes().decode('utf8')
 inserts=[]
 def replace_once(label,anchor,replacement):
  nonlocal data
  if data.count(anchor)!=1:raise RuntimeError('power_bus anchor not unique '+label)
  data=data.replace(anchor,replacement,1);inserts.append(label)
 replace_once('include-shared','#include "i9100_power.h"\n','#include "i9100_power.h"\n#include "i9100_power_shared.h"\n')
 replace_once('shared-ticket-filter','I9_POWER_READY(hw,return 0);\n struct bus b=','I9_POWER_READY(hw,return 0);\n struct i9100_power_bus_ticket shared={0};\n if(!i9100_power_bus_enter(fuel,&shared))return 0;\n if(!i9100_power_bus_filter(&shared,slave,reg,data,count,writing)){(void)i9100_power_bus_leave(&shared);return 0;}\n struct bus b=')
 replace_once('shared-leave','hw->leave(hw->cookie);return ok;\n}','hw->leave(hw->cookie);if(!i9100_power_bus_leave(&shared))ok=0;return ok;\n}')
 replace_once('haptic-config-accessors','/* MAX8997 MUIC lives','int i9100_power_haptic_config_read(void *hw,uint8_t *value)\n{uint8_t data=0;if(!value||!transfer(hw,0,0x48,2,&data,1,0))return 0;*value=data;return 1;}\nint i9100_power_haptic_config_write(void *hw,uint8_t value)\n{return transfer(hw,0,0x48,2,&value,1,1);}\n/* MAX8997 MUIC lives')
 Path(dst).write_text(data,encoding='utf8',newline='\n')
 return {'integration':'fixture-only semantic copy of the shared-power patch because the live charging-mainline power_bus advanced; live production file is not modified','copy':str(dst),'copy_sha256':sha(dst),'bytes':Path(dst).stat().st_size,'anchors':inserts,'required_markers':{x:(x in data) for x in ('i9100_power_bus_enter','i9100_power_bus_filter','i9100_power_haptic_config_read','i9100_power_haptic_config_write')}}
def parent_wrapper():
 return '''/* generated R180 observer TU: includes exact R124 staged native bytes. */\n#include "staged/i9100_peripheral_native.cpp"\nextern "C" uintptr_t ap_parent_owner(void){return (uintptr_t)__sync_fetch_and_add(&single_owner,0);}\nextern "C" unsigned ap_parent_children(void){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o?__sync_fetch_and_add(&o->children,0):0U;}\nextern "C" int ap_parent_root(void){return (int)__sync_fetch_and_add(&single_root,0);}\nextern "C" int ap_parent_root_hold(void){return (int)__sync_fetch_and_add(&single_root_hold.owned,0);}\nextern "C" int ap_parent_boot_state(void){return (int)__sync_fetch_and_add(&boot_state,0);}\nextern "C" int ap_parent_op(void){return (int)__sync_fetch_and_add(&single_op,0);}\nextern "C" unsigned ap_parent_gpio_owner(unsigned bank,unsigned pin){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&bank<I9100_BANK_COUNT&&pin<8?__sync_fetch_and_add(&o->gpio.banks[bank].owners[pin],0):0U;}\nextern "C" unsigned ap_parent_clock_refs(unsigned gate){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&gate<I9100_GATE_COUNT?__sync_fetch_and_add(&o->clocks.gates[gate].refs,0):0U;}\n'''
def parse_nm(data):
 defined=set();undefined=set()
 for line in data.decode(errors='replace').splitlines():
  parts=line.split()
  if len(parts)>=3:
   if parts[1] in 'TtDd':defined.add(parts[2])
   elif parts[1]=='U':undefined.add(parts[2])
 return defined,undefined
def stage_integration(out,frozen,round_dir):
 stage=out/'stage-integration';sx=stage/'xnu';sx.mkdir(parents=True)
 targets=[
  'iokit/conf/files.arm',
  'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7I9100SDMMC.cpp',
  'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_peripheral_native.cpp',
  'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/AppleARMPE.cpp',
  'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7LeoHIDTouch.cpp']
 copied=[]
 for rel in targets:
  src=REPO/rel;dst=sx/rel;dst.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(src,dst)
  copied.append({'source':str(src),'copy':str(dst),'sha256_before':sha(dst),'bytes_before':dst.stat().st_size})
 order=[
  ('R115_shared_adapters','i9100_gpio2_shared_adapters.patch'),
  ('R119_single_owner','i9100_gpio2_single_owner.patch'),
  ('R121_parent_borrow','i9100_gpio2_parent_borrow.patch'),
  ('R124_parent_bootstrap','i9100_gpio2_parent_bootstrap.patch'),
  ('R124_parent_bootstrap_pe','i9100_gpio2_parent_bootstrap_integration.patch'),
  ('current_haptic_owner','i9100_haptic_platform_owner_integration.patch')]
 results=[]
 for label,name in order:
  pf=frozen/'port-tests'/name
  dry=run(['patch','-p1','--dry-run','-i',str(pf)],sx,out,'stage-check-'+label)
  app=run(['patch','-p1','--no-backup-if-mismatch','-i',str(pf)],sx,out,'stage-apply-'+label) if dry['returncode']==0 else {'returncode':-1}
  results.append({'label':label,'patch':name,'patch_sha256':sha(pf),'check':dry,'apply':app,'order':len(results)+1})
 chain_applied=all(x['check']['returncode']==0 and x['apply']['returncode']==0 for x in results)
 native=sx/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_peripheral_native.cpp'
 pe=sx/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/AppleARMPE.cpp'
 files_p=sx/'iokit/conf/files.arm'
 files=files_p.read_text()
 refpe=ROOT/'_relay/rounds/R124/staged/AppleARMPE.cpp'
 owner_obj='iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_haptic_platform_owner.cpp'
 native_exact=native.read_bytes()==R124_STAGE.read_bytes()
 pe_exact=pe.read_bytes()==refpe.read_bytes()
 owner_count=files.count(owner_obj)
 after=[{'copy':str(sx/rel),'sha256_after':sha(sx/rel),'bytes_after':(sx/rel).stat().st_size} for rel in targets]
 ok=(chain_applied and native_exact and pe_exact and owner_count==1)
 return {'stage_root':str(stage),'copied':copied,'patch_order':[x[0] for x in order],'patches':results,'full_chain_replayed':chain_applied,'owner_object_count':owner_count,'native_sha256_after':sha(native),'native_matches_r124_staged':native_exact,'pe_sha256_after':sha(pe),'pe_matches_r124_staged':pe_exact,'after':after,'live_apply':False,'pe_hook_added':False,'default_on':False,'ok':ok}

def main():
 round_id,round_dir=validate_context(ROOT/'_relay/rounds'/os.environ.get('I9100_RELAY_ROUND',''))
 stamp=time.strftime('%Y%m%dT%H%M%SZ',time.gmtime());out=round_dir/('haptic-owner-work-'+stamp);out.mkdir()
 report={'round':round_id,'result':'FAIL','outdir':str(out),'host_only':True,'arm_compiled':False,'hardware_tested':False,'motor_tested':False,'vibration_provider_tested':False}
 try:
  if sha(R124_STAGE)!=R124_STAGE_SHA:raise RuntimeError('R124 staged parent hash mismatch')
  staged=out/'staged';staged.mkdir();shutil.copyfile(R124_STAGE,staged/'i9100_peripheral_native.cpp')
  report['staged_parent']={'source':str(R124_STAGE),'copy':str(staged/'i9100_peripheral_native.cpp'),'sha256':sha(staged/'i9100_peripheral_native.cpp'),'byte_diff':'identical-copy-no-source-patch'}
  manifest=freeze_inputs(out)
  frozen=out/'frozen-input'
  integration=integrate_power_bus_copy(frozen/'platform/i9100_power_bus.c')
  report['power_bus_integration']=integration
  for x in manifest:
   if x['frozen'].endswith('platform/i9100_power_bus.c'):
    x['integrated_fixture']=True;x['sha256']=integration['copy_sha256'];x['bytes']=integration['bytes']
  report['input_manifest']=manifest
  pw=out/'haptic-parent-model.cpp';write(pw,parent_wrapper())
  inc=['-I'+str(frozen),'-I'+str(frozen/'offline-native-sdk'),'-I'+str(frozen/'platform'),'-I'+str(frozen/'port-tests')]
  base=['-O1','-Wall','-Wextra','-Werror','-fno-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread','-DI9100_HAPTIC_OWNER_MODEL_HOOK=1']+inc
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
  comp(pw,True,'haptic-parent-model.cpp')
  comp(frozen/'port-tests/i9100_haptic_platform_owner_test.cpp',True,'i9100_haptic_platform_owner_test.cpp')
  binary=out/'haptic-platform-owner-model'
  link=['clang++','-no-pie','-std=c++11','-O1','-Wall','-Wextra','-Werror','-fno-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread']+objects+['-o',str(binary)]
  lrec=run(link,REPO/'port-tests',out,'link-haptic-owner')
  lrec['ordered_objects']=[{'index':i,'object':str(x),'sha256':sha(x),'bytes':x.stat().st_size} for i,x in enumerate(objects)]
  report['compile']=entries;report['link']=lrec
  if lrec['returncode']:raise RuntimeError('link failed')
  report['binary_sha256']=sha(binary);report['binary_bytes']=binary.stat().st_size
  wnm=run(['nm','-a',out/'haptic-parent-model.cpp.o'],out,out,'nm-parent-model')
  tnm=run(['nm','-a',out/'i9100_haptic_platform_owner_test.cpp.o'],out,out,'nm-owner-test')
  if wnm['returncode'] or tnm['returncode']:raise RuntimeError('nm failed')
  wdef,wundef=parse_nm((out/'nm-parent-model.stdout').read_bytes());tdef,tundef=parse_nm((out/'nm-owner-test.stdout').read_bytes())
  parent_api=['i9100_peripheral_native_create','i9100_peripheral_parent_bootstrap','i9100_peripheral_parent_borrow','i9100_peripheral_parent_release']
  report['symbol_provenance']={'parent_defined_in_wrapper':sorted(x for x in parent_api if x in wdef),'parent_missing':sorted(x for x in parent_api if x not in wdef),'parent_defined_in_test':sorted(x for x in parent_api if x in tdef)}
  if any(x not in wdef for x in parent_api) or any(x in tdef for x in parent_api):raise RuntimeError('symbol provenance failed')
  cases=[]
  for sc in SCENARIOS:
   env=dict(os.environ);env['ASAN_OPTIONS']='detect_leaks=1'+(':quarantine_size_mb=0:thread_local_quarantine_size_kb=0' if sc=='same-address-generation' else '')
   rec=run([binary,'--scenario',sc],out,out,'case-'+sc,env);rec['scenario']=sc;rec['pass_line']='PASS haptic-platform-owner '+sc+'\n'
   rec['pass_stdout_exact']=(out/('case-'+sc+'.stdout')).read_bytes()==rec['pass_line'].encode()
   cases.append(rec)
   if rec['returncode'] or rec['stderr_bytes'] or not rec['pass_stdout_exact']:raise RuntimeError('scenario failed '+sc)
  report['cases']=cases;report['case_count']=len(cases);report['passed_cases']=len(cases)
  after=[]
  for x in manifest:
   fp=Path(x['frozen']);after.append({'frozen':str(fp),'sha256':sha(fp),'bytes':fp.stat().st_size,'matches_frozen_before':sha(fp)==x['sha256'] and fp.stat().st_size==x['bytes']})
  report['input_manifest_after']=after;report['frozen_inputs_after_match']=all(x['matches_frozen_before'] for x in after);report['frozen_input_count']=len(manifest)
  if not report['frozen_inputs_after_match']:raise RuntimeError('frozen input drift after execution')
  report['stage_integration']=stage_integration(out,frozen,round_dir)
  if not report['stage_integration']['ok']:raise RuntimeError('stage integration content validation failed')
  report['result']='PASS'
 except Exception as e:report['error']=repr(e)
 write(out/'report.json',json.dumps(report,indent=1,sort_keys=True)+'\n')
 print('HAPTIC-PLATFORM-OWNER-CHECK-'+report['result']);print('EVIDENCE',out)
 return 0 if report['result']=='PASS' else 1
if __name__=='__main__':sys.exit(main())
