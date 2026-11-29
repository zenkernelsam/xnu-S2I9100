#!/usr/bin/env python3
"""F78 haptic admission-failure stop evidence: host old/new dynamic witness,
one real ARMv7 worker TU, and an 887-input comparison link replacing only
R174 slot 810. Comparison kernel only: not current mainline, not zImage,
NOT_DEPLOYABLE."""
import argparse,contextlib,io,json,os,re,shlex,sys,time
from pathlib import Path
import check_i9100_audio_bridge_pe_arm as arm

ROOT=Path('/root/i9100d');REPO=ROOT/'xnu-S2I9100';PLATFORM=REPO/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
BUILD=REPO/'BUILD/obj/RELEASE_ARM_EXYNOS4210_I9100'
TEMPLATE=REPO/'out/automation/control-20261123-030423/compile-commands.json'
LINKFLAGS=REPO/'out/automation/control-20261116-123700/link-flags.txt'
R174_EVIDENCE=ROOT/'_relay/rounds/R174/sensor-owner-arm-work-20261128T161241Z-812524/sensor-owner-arm-evidence.json'
WORKER_CPP=PLATFORM/'i9100_haptic_worker.cpp';WORKER_H=PLATFORM/'i9100_haptic_worker.h'
TEST_CPP=REPO/'port-tests/i9100_haptic_worker_test.cpp'
POWER_BUS=PLATFORM/'i9100_power_bus.c'
OLD_WORKER=ROOT/'_relay/rounds/R177/prepared-scope-before/xnu-S2I9100/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_haptic_worker.cpp'
EXPECTED_OLD_WORKER='b468b7ed768c76b1c344bf88dcadaafb5ac55becdd087f2552aa48a7d691753a'
EXPECTED_R174_KERNEL='686f5901ce4b56cc120c3a01cc2dbdf52ecea969e3ae1971a663cfd7e815de3f'
EXPECTED_SLOT=810
REQUIRED_SCOPE={'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_haptic_worker.cpp','port-tests/i9100_haptic_worker_test.cpp','port-tests/check_i9100_haptic_fault_stop.py','port-tests/i9100_haptic_fault_stop.json'}
WORKER_APIS=['_i9100_haptic_worker_create','_i9100_haptic_worker_pulse','_i9100_haptic_worker_stop','_i9100_haptic_worker_status','_i9100_haptic_worker_destroy']
POWER_APIS=['_i9100_power_haptic_open','_i9100_power_haptic_close','_i9100_power_haptic_hold_get','_i9100_power_haptic_hold_check','_i9100_power_haptic_hold_put','_i9100_power_haptic_read','_i9100_power_haptic_write','_i9100_power_haptic_rail']
VIBRATOR_APIS=['_i9100_vibrator_init','_i9100_vibrator_enable','_i9100_vibrator_pulse','_i9100_vibrator_stop','_i9100_vibrator_timeout']
PWM_APIS=['_i9100_pwm_haptic_init','_i9100_pwm_haptic_enable','_i9100_pwm_haptic_configure','_i9100_pwm_haptic_run','_i9100_pwm_haptic_release']
NATIVE_APIS=['_i9100_peripheral_native_hold_get','_i9100_peripheral_native_hold_put','_i9100_peripheral_native_irq_is_enabled','_i9100_peripheral_native_gpio','_i9100_peripheral_native_clocks']
WORKER_REFS=['_i9100_peripheral_native_hold_get','_i9100_peripheral_native_hold_put','_i9100_peripheral_native_irq_is_enabled','_i9100_power_haptic_open','_i9100_power_haptic_close','_i9100_power_haptic_hold_get','_i9100_power_haptic_hold_check','_i9100_power_haptic_hold_put','_i9100_power_haptic_read','_i9100_power_haptic_write','_i9100_power_haptic_rail','_i9100_pwm_haptic_init','_i9100_pwm_haptic_enable','_i9100_pwm_haptic_configure','_i9100_pwm_haptic_run','_i9100_pwm_haptic_release','_i9100_vibrator_init','_i9100_vibrator_enable','_i9100_vibrator_pulse','_i9100_vibrator_stop','_i9100_vibrator_timeout']
HOOKS=['HOST_TEST','I9100_HAPTIC_MODEL','i9100_haptic_worker_test','I9100_SENSOR_OWNER_MODEL_HOOK','i9100_audio_owner_model_hook']
sha=arm.sha;sha_bytes=arm.sha_bytes;utc=arm.utc;write=arm.write;text=arm.text;mntify=arm.mntify;run=arm.run

def write_json(path,obj):text(path,json.dumps(obj,indent=1,sort_keys=True)+'\n')
def validate_context(out_root):
 if os.environ.get('I9100_CPU_CAPPED')!='1':raise ValueError('I9100_CPU_CAPPED=1 required')
 round_id=os.environ.get('I9100_RELAY_ROUND','')
 if round_id not in ('R177','R178','R179'):raise ValueError('I9100_RELAY_ROUND must be R177/R178/R179')
 canonical=(ROOT/'_relay/rounds'/round_id).resolve()
 if not out_root or Path(out_root).resolve()!=canonical:raise ValueError('out root mismatch')
 task=json.loads((canonical/'task.json').read_text())
 if task.get('round')!=round_id or task.get('task_sha256')!=sha(canonical/'task.md'):raise ValueError('task mismatch')
 expected_scope=REQUIRED_SCOPE if round_id=='R177' else {'port-tests/check_i9100_haptic_fault_stop.py','port-tests/i9100_haptic_fault_stop.json'}
 if set(task.get('scope',{}).get('xnu-S2I9100',[]))!=expected_scope:raise ValueError('scope mismatch')
 if task.get('scope',{}).get('uniloader-S2I9100')!=[]:raise ValueError('uniloader scope must be empty')
 pol=task.get('build_policy',{})
 if round_id in ('R178','R179'):
  if pol.get('pure_verify_only') is not True or pol.get('host_rebuild') is not False or pol.get('new_arm') is not False or pol.get('kernel_link') is not False or pol.get('producer_round')!='R177':raise ValueError(round_id+' pure-only policy mismatch')
  raise ValueError(round_id+' is pure verify only; builder refused before mkdir/copy/compile')
 if pol.get('new_arm_tus')!=1 or pol.get('comparison_link_only') is not True or pol.get('allow_full_inventory_arm') is not False or pol.get('kernel_deployable') is not False or pol.get('hardware') is not False or pol.get('delete') is not False:raise ValueError('build policy mismatch')
 return round_id,canonical,task

def object_validation(path,kind='worker'):
 m=arm.macho_symbols(path);syms=m.get('symbols',[]);names={x['name'] for x in syms}
 defined={x['name'] for x in syms if x.get('function_defined')};undef={x['name'] for x in syms if x.get('undefined')}
 api={x:x in defined for x in WORKER_APIS};refs={x:x in undef for x in WORKER_REFS}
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
 groups={'haptic_worker_defined':WORKER_APIS,'power_haptic_defined':POWER_APIS,'vibrator_defined':VIBRATOR_APIS,'pwm_haptic_defined':PWM_APIS,'native_haptic_defined':NATIVE_APIS}
 for k,names in groups.items():z[k]={x:anydef(x) for x in names}
 z['host_hooks']=sorted(x['name'] for x in syms for h in HOOKS if h in x['name'])
 return z

def dep_recheck(snap,dpath,cwd):
 d=arm.depkeys_readonly(dpath,cwd);keys=set(snap.get('dependencies',{}));return {'raw_unique_count':d['unique_count'],'raw_token_count':d['token_count'],'report_count':len(keys),'keys_equal':d['keys']==keys,'errors':d['errors']}

def freeze_copy(src,dst,expected=None):
 data=Path(src).read_bytes();write(dst,data)
 return {'source':str(src),'frozen':str(dst),'frozen_mnt':mntify(dst),'bytes':len(data),'sha256':sha_bytes(data),'copy_sha256':sha(dst),'expected_sha256':expected,'baseline_match':expected==sha_bytes(data)}

def parse_f78_stdout(path):
 try:
  txt=Path(path).read_text(errors='replace')
  line=next((x for x in reversed(txt.splitlines()) if x.startswith('F78-STATE ')),None)
  if not line:return {'present':False}
  fields={}
  for k,v in re.findall(r'([A-Za-z_0-9]+)=([^ ]+)',line):
   fields[k]=v
  for k in ('pulse_rc','after_rc','status_rc','fault','active','pwm_running','pwm_fault','error','cleanup_error','deadline_ns','timer_events','pulses'):
   if k in fields:
    try:fields[k]=int(fields[k],0)
    except ValueError:pass
  return {'present':True,'line':line,'fields':fields}
 except Exception as e:return {'present':False,'error':repr(e)}

def integrate_power_bus_copy(dst):
 src=POWER_BUS.read_text(encoding='utf8')
 original_sha=sha_bytes(src.encode())
 inserts=[]
 def replace_once(label,old,new):
  nonlocal src
  if src.count(old)!=1:raise RuntimeError('power bus integration anchor not unique: '+label)
  src=src.replace(old,new,1);inserts.append(label)
 replace_once('include-shared','#include "i9100_power.h"\n','#include "i9100_power.h"\n#include "i9100_power_shared.h"\n')
 replace_once('shared-ticket-filter','I9_POWER_READY(hw,return 0);\n struct bus b=', 'I9_POWER_READY(hw,return 0);\n struct i9100_power_bus_ticket shared={0};\n if(!i9100_power_bus_enter(fuel,&shared))return 0;\n if(!i9100_power_bus_filter(&shared,slave,reg,data,count,writing)){(void)i9100_power_bus_leave(&shared);return 0;}\n struct bus b=')
 replace_once('shared-leave','hw->leave(hw->cookie);return ok;\n}','hw->leave(hw->cookie);if(!i9100_power_bus_leave(&shared))ok=0;return ok;\n}')
 replace_once('haptic-config-accessors','/* MAX8997 MUIC lives','int i9100_power_haptic_config_read(void *hw,uint8_t *value)\n{uint8_t data=0;if(!value||!transfer(hw,0,0x48,2,&data,1,0))return 0;*value=data;return 1;}\nint i9100_power_haptic_config_write(void *hw,uint8_t value)\n{return transfer(hw,0,0x48,2,&value,1,1);}\n/* MAX8997 MUIC lives')
 data=src.encode();write(dst,data)
 return {'integration':'fixture-only semantic copy of the shared-power patch because the live charging-mainline power_bus advanced; live production file is not modified','original':str(POWER_BUS),'copy':str(dst),'original_sha256':original_sha,'copy_sha256':sha_bytes(data),'bytes':len(data),'anchors':inserts,'required_markers':{x:(x in src) for x in ('i9100_power_bus_enter','i9100_power_bus_filter','i9100_power_haptic_config_read','i9100_power_haptic_config_write')}}

def compile_host(out,logs,env):
 hoststage=out/'host-stage';objdir=out/'host-objects';bindir=out/'host-binaries'
 for d in (hoststage,objdir,bindir):d.mkdir(parents=True,exist_ok=False)
 integration=integrate_power_bus_copy(hoststage/'i9100_power_bus.c')
 c_sources=['i9100_gpio_broker.c','i9100_clock_gates.c','i9100_irq_registry.c','i9100_irq_cascade.c','i9100_peripheral_board.c','i9100_i2c_samsung.c','i9100_uart_bluetooth.c','i9100_sdio.c','i9100_pwm_haptic.c','i9100_vibrator.c','i9100_power_bus.c','i9100_power.c']
 cpp_sources=['i9100_power_shared.cpp']
 frozen={}
 for name in c_sources+cpp_sources:
  if name=='i9100_power_bus.c':continue
  src=PLATFORM/name;dst=hoststage/name;write(dst,src.read_bytes());frozen[name]={'source':str(src),'frozen':str(dst),'sha256':sha(src),'copy_sha256':sha(dst),'bytes':src.stat().st_size}
 frozen['i9100_power_bus.c']={'source':str(POWER_BUS),'frozen':str(hoststage/'i9100_power_bus.c'),'sha256':integration['original_sha256'],'copy_sha256':integration['copy_sha256'],'bytes':integration['bytes'],'integrated_fixture':True}
 old_src=hoststage/'old-worker/i9100_haptic_worker.cpp';new_src=hoststage/'new-worker/i9100_haptic_worker.cpp';test_src=hoststage/'i9100_haptic_worker_test.cpp'
 write(old_src,OLD_WORKER.read_bytes());write(new_src,WORKER_CPP.read_bytes());write(test_src,TEST_CPP.read_bytes())
 variants={'old':old_src,'new':new_src}
 common=['-O1','-Wall','-Wextra','-Werror','-fno-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(REPO/'port-tests/offline-native-sdk'),'-I'+str(REPO/'port-tests'),'-I'+str(PLATFORM)]
 commands=[];objects=[]
 def compile_one(label,src,dst,cpp):
  cmd=[('clang++' if cpp else 'clang'),('-std=c++11' if cpp else '-std=c99'),*common,'-c',str(src),'-o',str(dst)]
  rr=run(cmd,REPO,logs,label,env);rr.update(source=str(src),source_sha256=sha(src),object=str(dst),object_sha256=sha(dst) if dst.exists() else None,object_bytes=dst.stat().st_size if dst.exists() else 0)
  commands.append(rr)
  if rr['rc']:raise RuntimeError(label+' failed')
  objects.append(str(dst));return dst
 for name in c_sources:compile_one('host-c-'+name,frozen[name]['frozen'],objdir/(name+'.o'),False)
 for name in cpp_sources:compile_one('host-cpp-'+name,frozen[name]['frozen'],objdir/(name+'.o'),True)
 test_obj=compile_one('host-test-object',test_src,objdir/'i9100_haptic_worker_test.cpp.o',True)
 worker_objs={}
 for kind,src in variants.items():
  worker_objs[kind]=compile_one('host-'+kind+'-worker-object',src,objdir/(kind+'-i9100_haptic_worker.cpp.o'),True)
 common_objects=[str(objdir/(name+'.o')) for name in c_sources+cpp_sources]
 binaries={}
 for kind,wobj in worker_objs.items():
  binary=bindir/('haptic-fault-stop-'+kind)
  cmd=['clang++','-std=c++11',*common,'-no-pie',str(test_obj),*common_objects,str(wobj),'-o',str(binary),'-lpthread']
  rr=run(cmd,REPO,logs,'host-link-'+kind,env);rr.update(binary=str(binary),binary_sha256=sha(binary) if binary.exists() else None,binary_bytes=binary.stat().st_size if binary.exists() else 0,worker_source=str(variants[kind]),worker_sha256=sha(variants[kind]),test_source=str(test_src),test_sha256=sha(test_src))
  commands.append(rr)
  if rr['rc']:raise RuntimeError('host link '+kind+' failed')
  binaries[kind]=rr
 def run_case(kind,label,args):
  rr=run([str(bindir/('haptic-fault-stop-'+kind)),*args],REPO,logs,label,env);rr['f78']=parse_f78_stdout(rr['stdout']);return rr
 runs={}
 runs['old_f78_counterexample']=run_case('old','run-old-f78-counterexample',['--scenario','f78-revoked-repulse'])
 runs['new_f78_revoked_repulse']=run_case('new','run-new-f78-revoked-repulse',['--scenario','f78-revoked-repulse'])
 runs['new_f78_stop_drop']=run_case('new','run-new-f78-stop-drop',['--scenario','f78-revoked-stop-drop'])
 runs['new_f78_initial_rail_on']=run_case('new','run-new-f78-initial-rail-on',['--scenario','f78-initial-rail-on'])
 runs['new_full_suite']=run_case('new','run-new-full-suite',[])
 return {'integration_copy':integration,'frozen_sources':frozen,'test_source':{'source':str(TEST_CPP),'frozen':str(test_src),'sha256':sha(TEST_CPP),'copy_sha256':sha(test_src)},'worker_sources':{'old':{'source':str(OLD_WORKER),'frozen':str(old_src),'sha256':sha(OLD_WORKER),'copy_sha256':sha(old_src)},'new':{'source':str(WORKER_CPP),'frozen':str(new_src),'sha256':sha(WORKER_CPP),'copy_sha256':sha(new_src)}},'compile_commands':commands,'objects':objects,'test_object':str(test_obj),'worker_objects':{k:str(v) for k,v in worker_objs.items()},'binaries':binaries,'runs':runs}


HOST_C_SOURCES=['i9100_gpio_broker.c','i9100_clock_gates.c','i9100_irq_registry.c','i9100_irq_cascade.c','i9100_peripheral_board.c','i9100_i2c_samsung.c','i9100_uart_bluetooth.c','i9100_sdio.c','i9100_pwm_haptic.c','i9100_vibrator.c','i9100_power_bus.c','i9100_power.c']
HOST_CPP_SOURCES=['i9100_power_shared.cpp']
HOST_COMMON=['-O1','-Wall','-Wextra','-Werror','-fno-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I/root/i9100d/xnu-S2I9100/port-tests/offline-native-sdk','-I/root/i9100d/xnu-S2I9100/port-tests','-I/root/i9100d/xnu-S2I9100/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform']
HOST_OBJECT_LABELS=['host-c-'+x for x in HOST_C_SOURCES]+['host-cpp-'+x for x in HOST_CPP_SOURCES]+['host-test-object','host-old-worker-object','host-new-worker-object']
HOST_LABELS=HOST_OBJECT_LABELS+['host-link-old','host-link-new']
HOST_RUN_EXPECTATIONS={
 'old_f78_counterexample':('old','run-old-f78-counterexample',['--scenario','f78-revoked-repulse'],1),
 'new_f78_revoked_repulse':('new','run-new-f78-revoked-repulse',['--scenario','f78-revoked-repulse'],0),
 'new_f78_stop_drop':('new','run-new-f78-stop-drop',['--scenario','f78-revoked-stop-drop'],0),
 'new_f78_initial_rail_on':('new','run-new-f78-initial-rail-on',['--scenario','f78-initial-rail-on'],0),
 'new_full_suite':('new','run-new-full-suite',[],0)}

def file_sha_bytes_ok(path,expected_sha,expected_bytes):
 try:
  data=Path(path).read_bytes();return len(data)==expected_bytes and sha_bytes(data)==expected_sha
 except Exception:return False

def log_binding_ok(rec):
 return file_sha_bytes_ok(rec.get('stdout','/missing'),rec.get('stdout_sha256'),rec.get('stdout_bytes')) and file_sha_bytes_ok(rec.get('stderr','/missing'),rec.get('stderr_sha256'),rec.get('stderr_bytes'))

def sha_or_none(path):
 try:return sha(path)
 except Exception:return None

def role_path(value):
 if not isinstance(value,(str,Path)) or not str(value):return None
 text=str(value)
 if not text.startswith('/'):return None
 for prefix in ('/root/i9100d','/mnt/d/Desktop/Git/ios-samsung-i9100'):
  if text==prefix:return '/'
  if text.startswith(prefix+'/'):return text[len(prefix):]
 return text

def role_path_is(value,expected):
 return role_path(value) is not None and role_path(value)==role_path(expected)

def transformed_power_bus_bytes():
 src=POWER_BUS.read_text(encoding='utf8')
 def rep(old,new):
  nonlocal src
  if src.count(old)!=1:raise ValueError('power anchor missing')
  src=src.replace(old,new,1)
 rep('#include "i9100_power.h"\n','#include "i9100_power.h"\n#include "i9100_power_shared.h"\n')
 rep('I9_POWER_READY(hw,return 0);\n struct bus b=','I9_POWER_READY(hw,return 0);\n struct i9100_power_bus_ticket shared={0};\n if(!i9100_power_bus_enter(fuel,&shared))return 0;\n if(!i9100_power_bus_filter(&shared,slave,reg,data,count,writing)){(void)i9100_power_bus_leave(&shared);return 0;}\n struct bus b=')
 rep('hw->leave(hw->cookie);return ok;\n}','hw->leave(hw->cookie);if(!i9100_power_bus_leave(&shared))ok=0;return ok;\n}')
 rep('/* MAX8997 MUIC lives','int i9100_power_haptic_config_read(void *hw,uint8_t *value)\n{uint8_t data=0;if(!value||!transfer(hw,0,0x48,2,&data,1,0))return 0;*value=data;return 1;}\nint i9100_power_haptic_config_write(void *hw,uint8_t value)\n{return transfer(hw,0,0x48,2,&value,1,1);}\n/* MAX8997 MUIC lives')
 return src.encode()

def host_evidence_checks(host,outroot):
 checks={};details={};errors=[];out=Path(outroot);hoststage=out/'host-stage';frozen=host.get('frozen_sources',{});integration=host.get('integration_copy',{})
 public_source_role_errors=[];public_frozen_role_errors=[]
 checks['host_frozen_exact_13_sources']=set(frozen)==set(HOST_C_SOURCES+HOST_CPP_SOURCES)
 for name in HOST_C_SOURCES+HOST_CPP_SOURCES:
  rec=frozen.get(name,{})
  if not role_path_is(rec.get('source'),PLATFORM/name):public_source_role_errors.append(name)
  if not role_path_is(rec.get('frozen'),hoststage/name):public_frozen_role_errors.append(name)
  if name=='i9100_power_bus.c':
   try:expected=transformed_power_bus_bytes()
   except Exception as ex:expected=b'';errors.append('powerbus-transform:'+repr(ex))
   try:frozen_bytes=Path(rec.get('frozen','/missing')).read_bytes()
   except Exception:frozen_bytes=b''
   ok=bool(expected and frozen_bytes==expected and sha_bytes(expected)==rec.get('copy_sha256')==integration.get('copy_sha256') and sha(POWER_BUS)==rec.get('sha256')==integration.get('original_sha256'))
   ok=ok and integration.get('anchors')==['include-shared','shared-ticket-filter','shared-leave','haptic-config-accessors'] and all(integration.get('required_markers',{}).values())
  else:
   source_sha=sha_or_none(rec.get('source'));frozen_sha=sha_or_none(rec.get('frozen'))
   ok=bool(rec) and bool(source_sha) and source_sha==rec.get('sha256') and bool(frozen_sha) and frozen_sha==rec.get('copy_sha256')==rec.get('sha256')
  if not ok:errors.append('frozen:'+name)
 checks['host_frozen_source_copy_bytes_exact']=not any(x.startswith('frozen:') or x.startswith('powerbus-') for x in errors)
 checks['host_public_source_role_paths_exact']=not public_source_role_errors
 checks['host_public_frozen_role_paths_exact']=not public_frozen_role_errors
 ts=host.get('test_source',{});ws=host.get('worker_sources',{})
 test_frozen_sha=sha_or_none(ts.get('frozen'));old_frozen_sha=sha_or_none(ws.get('old',{}).get('frozen'));new_frozen_sha=sha_or_none(ws.get('new',{}).get('frozen'))
 checks['host_test_source_exact']=sha(TEST_CPP)==ts.get('sha256')==ts.get('copy_sha256') and ts.get('source')==str(TEST_CPP) and bool(test_frozen_sha) and test_frozen_sha==ts.get('copy_sha256')
 checks['host_old_worker_fixed_dispatch_source']=ws.get('old',{}).get('source')==str(OLD_WORKER) and sha(OLD_WORKER)==EXPECTED_OLD_WORKER==ws.get('old',{}).get('sha256')==ws.get('old',{}).get('copy_sha256') and old_frozen_sha==EXPECTED_OLD_WORKER
 checks['host_new_worker_current_source']=ws.get('new',{}).get('source')==str(WORKER_CPP) and sha(WORKER_CPP)==ws.get('new',{}).get('sha256')==ws.get('new',{}).get('copy_sha256') and new_frozen_sha==sha(WORKER_CPP)
 checks['host_test_frozen_role_path_exact']=role_path_is(ts.get('frozen'),hoststage/'i9100_haptic_worker_test.cpp')
 checks['host_worker_frozen_role_paths_exact']=role_path_is(ws.get('old',{}).get('frozen'),hoststage/'old-worker/i9100_haptic_worker.cpp') and role_path_is(ws.get('new',{}).get('frozen'),hoststage/'new-worker/i9100_haptic_worker.cpp')
 checks['host_integration_role_paths_exact']=role_path_is(integration.get('original'),POWER_BUS) and role_path_is(integration.get('copy'),hoststage/'i9100_power_bus.c')
 commands=host.get('compile_commands',[]);bylabel={x.get('label'):x for x in commands if isinstance(x,dict)}
 checks['host_compile_link_exact_18_ordered_records']=len(commands)==18 and [x.get('label') for x in commands]==HOST_LABELS
 compile_objects=[];compile_errors=[]
 for label in HOST_OBJECT_LABELS:
  rec=bylabel.get(label,{})
  if label.startswith('host-c-'):name=label[7:];cpp=False;source=Path(frozen.get(name,{}).get('frozen','/missing'));obj=out/'host-objects'/(name+'.o')
  elif label.startswith('host-cpp-'):name=label[9:];cpp=True;source=Path(frozen.get(name,{}).get('frozen','/missing'));obj=out/'host-objects'/(name+'.o')
  elif label=='host-test-object':cpp=True;source=Path(ts.get('frozen','/missing'));obj=out/'host-objects'/'i9100_haptic_worker_test.cpp.o'
  else:kind='old' if label=='host-old-worker-object' else 'new';cpp=True;source=Path(ws.get(kind,{}).get('frozen','/missing'));obj=out/'host-objects'/(kind+'-i9100_haptic_worker.cpp.o')
  compile_objects.append(str(obj));expected=[('clang++' if cpp else 'clang'),('-std=c++11' if cpp else '-std=c99'),*HOST_COMMON,'-c',str(source),'-o',str(obj)]
  actual_source_sha=sha_or_none(source)
  if not(rec.get('argv')==expected and rec.get('cwd')==str(REPO) and rec.get('source')==str(source) and bool(actual_source_sha) and actual_source_sha==rec.get('source_sha256') and rec.get('object')==str(obj) and file_sha_bytes_ok(obj,rec.get('object_sha256'),rec.get('object_bytes')) and rec.get('rc')==0 and log_binding_ok(rec)):compile_errors.append(label)
 checks['host_compile_16_records_exact_binding']=not compile_errors
 checks['host_objects_exact_16_ordered']=len(host.get('objects',[]))==16 and len(set(host.get('objects',[])))==16 and host.get('objects')==compile_objects
 common_objects=[str(out/'host-objects'/(x+'.o')) for x in HOST_C_SOURCES+HOST_CPP_SOURCES];testobj=str(out/'host-objects'/'i9100_haptic_worker_test.cpp.o');link_errors=[]
 for kind in ('old','new'):
  label='host-link-'+kind;rec=bylabel.get(label,{});binary=out/'host-binaries'/('haptic-fault-stop-'+kind);wobj=str(out/'host-objects'/(kind+'-i9100_haptic_worker.cpp.o'))
  expected=['clang++','-std=c++11',*HOST_COMMON,'-no-pie',testobj,*common_objects,wobj,'-o',str(binary),'-lpthread']
  if not(rec.get('argv')==expected and rec.get('cwd')==str(REPO) and rec.get('binary')==str(binary) and file_sha_bytes_ok(binary,rec.get('binary_sha256'),rec.get('binary_bytes')) and rec.get('worker_source')==ws.get(kind,{}).get('frozen') and rec.get('worker_sha256')==ws.get(kind,{}).get('copy_sha256') and rec.get('test_source')==ts.get('frozen') and rec.get('test_sha256')==ts.get('copy_sha256') and rec.get('rc')==0 and log_binding_ok(rec) and host.get('binaries',{}).get(kind)==rec):link_errors.append(label)
 checks['host_link_2_records_exact_binding']=not link_errors and set(host.get('binaries',{}))=={'old','new'}
 runs=host.get('runs',{});run_errors=[];parsed={}
 checks['host_runs_exact_five_roles']=set(runs)==set(HOST_RUN_EXPECTATIONS)
 for key,(kind,label,tail,rc) in HOST_RUN_EXPECTATIONS.items():
  rec=runs.get(key,{});binary=str(host.get('binaries',{}).get(kind,{}).get('binary','/missing'));reparsed=parse_f78_stdout(rec.get('stdout','/missing'));parsed[key]=reparsed
  if not(rec.get('argv')==[binary,*tail] and rec.get('label')==label and rec.get('cwd')==str(REPO) and rec.get('rc')==rc and log_binding_ok(rec) and reparsed==rec.get('f78') and reparsed.get('present') is True):run_errors.append(key)
 checks['host_run_5_records_exact_binding']=not run_errors
 checks['host_raw_dependency_closure_not_claimed']=not host.get('raw_dependency_closure') and not host.get('raw_dependencies_complete')
 details.update(frozen_errors=errors,public_source_role_errors=public_source_role_errors,public_frozen_role_errors=public_frozen_role_errors,compile_errors=compile_errors,link_errors=link_errors,run_errors=run_errors,reparsed_f78=parsed)
 return checks,details

def host_checks(host):
 old=host['runs']['old_f78_counterexample'];new=host['runs']['new_f78_revoked_repulse'];drop=host['runs']['new_f78_stop_drop'];rail=host['runs']['new_f78_initial_rail_on'];full=host['runs']['new_full_suite']
 of=old.get('f78',{}).get('fields',{});nf=new.get('f78',{}).get('fields',{});df=drop.get('f78',{}).get('fields',{});rf=rail.get('f78',{}).get('fields',{})
 checks={
  'old_counterexample_rc_nonzero':old.get('rc')!=0,
  'old_counterexample_state_retained_output':bool(of.get('pulse_rc')==-1304 and of.get('fault')==1 and of.get('active')==1 and of.get('pwm_running')==1 and of.get('error')==-1304 and of.get('cleanup_error')==0 and of.get('config')=='0xc3' and of.get('rail')=='0xe8' and of.get('deadline_ns',0)>0 and of.get('timer_events')==0),
  'new_f78_rc0':new.get('rc')==0,
  'new_f78_stopped':bool(nf.get('pulse_rc')==-1304 and nf.get('after_rc')==-521 and nf.get('fault')==1 and nf.get('active')==0 and nf.get('pwm_running')==0 and nf.get('error')==-1304 and nf.get('cleanup_error')==0 and nf.get('config')=='0x83' and nf.get('rail')=='0x28' and nf.get('deadline_ns')==0 and nf.get('timer_events')==0),
  'stop_drop_rc0':drop.get('rc')==0,
  'stop_drop_debt_split':bool(df.get('pulse_rc')==-1304 and df.get('error')==-1304 and df.get('cleanup_error')==-523 and df.get('active')==1 and df.get('pwm_running')==1 and df.get('pwm_fault')==1 and df.get('timer_events')==0),
  'initial_rail_on_rc0':rail.get('rc')==0,
  'initial_rail_on_restored':bool(rf.get('rail')=='0xe8' and rf.get('active')==0 and rf.get('pwm_running')==0 and rf.get('cleanup_error')==0),
  'new_full_suite_rc0':full.get('rc')==0,
  'old_worker_exact_dispatch_snapshot':host['worker_sources']['old']['sha256']==EXPECTED_OLD_WORKER==host['worker_sources']['old']['copy_sha256'],
  'same_new_test_source_both_binaries':host['binaries']['old'].get('test_sha256')==host['binaries']['new'].get('test_sha256')==sha(TEST_CPP),
 }
 return checks

def compile_arm_worker(source,obj,logs,cwd,env,depcopy,global_copies,stage):
 templates=json.loads((stage/'controls/compile-commands.json').read_text())
 tmpl=next(x for x in templates if x.get('object')=='iokit/IOS7I9100SDMMC.cpo')
 cmd=arm.adjust_command(tmpl['arguments'],source,obj);cmd+=['-I'+str(stage/'platform')]
 if any(any(h in x for h in HOOKS) for x in cmd):raise RuntimeError('worker host/test hook leaked')
 pd=Path(str(obj)+'.prescan.d');pc=arm.prescan_command(cmd,pd)
 pre=run(pc,cwd,logs,'prescan-worker',env)
 before_started=utc();before=arm.dep_snapshot(pd,cwd,depcopy,global_copies) if pd.exists() else {'dependencies':{},'errors':[{'error':'missing-prescan-d'}],'aliases':{}}
 before_complete=utc();comp=run(cmd,cwd,logs,'cross-worker',env)
 dfile=Path(str(obj)+'.d');after=arm.dep_snapshot(dfile,cwd,depcopy,global_copies) if dfile.exists() else {'dependencies':{},'errors':[{'error':'missing-compile-d'}],'aliases':{}}
 bd=before['dependencies'];ad=after['dependencies'];new=sorted(set(ad)-set(bd));missing=sorted(set(bd)-set(ad));changed=sorted(k for k in set(bd)&set(ad) if bd[k]['sha256']!=ad[k]['sha256'])
 ov=object_validation(obj,'worker') if obj.exists() else {'valid':False,'error':'missing'}
 return {'kind':'worker','source':str(source),'source_sha256':sha(source),'compile_cwd':str(cwd),'template_object':'iokit/IOS7I9100SDMMC.cpo','command':cmd,'command_sha256':sha_bytes(json.dumps(cmd).encode()),'prescan_command':pc,'prescan':pre,'before_snapshot':{'capture_started_utc':before_started,'capture_complete_utc_before_compile':before_complete,'compile_started_utc':comp['started_utc'],**before},'compile':comp,'object':str(obj),'object_sha256':sha(obj) if obj.exists() else None,'object_bytes':obj.stat().st_size if obj.exists() else 0,'depfile':str(dfile),'depfile_sha256':sha(dfile) if dfile.exists() else None,'prescan_depfile':str(pd),'prescan_depfile_sha256':sha(pd) if pd.exists() else None,'after_snapshot':after,'dependency_comparison':{'keys_equal':set(bd)==set(ad),'sha_equal':not changed and set(bd)==set(ad),'new_dependencies':new,'missing_after_compile':missing,'changed_dependencies':changed,'before_count':len(bd),'after_count':len(ad)},'object_validation':ov,'ok':bool(not pre['rc'] and not comp['rc'] and obj.exists() and ov.get('valid') and not new and not missing and not changed and not before['errors'] and not after['errors'])}

def artifact_root_matches(e,p):
 return Path(e.get('outroot','/missing')).resolve()==Path(p).parent.resolve()

def verify_report(path):
 try:
  p=Path(path);e=json.loads(p.read_text());checks={};details={}
  checks['report_pass']=e.get('result')=='PASS';checks['producer_round_r177']=e.get('round')=='R177'
  checks['artifact_root_matches_report']=artifact_root_matches(e,p)
  ci=e.get('control_inputs',{})
  checks['frozen_control_hashes']=all(k in ci and sha(ci[k]['copy'])==ci[k]['copy_sha256']==ci[k]['sha256'] for k in ('compile-commands.json','link-flags.txt','r174-evidence.json'))
  si=e.get('source_identity',{})
  checks['source_identity_exact']=sha(WORKER_CPP)==si.get('current_worker_sha256') and sha(WORKER_H)==si.get('worker_h_sha256') and sha(TEST_CPP)==si.get('test_sha256') and si.get('old_worker_sha256')==EXPECTED_OLD_WORKER and sha(OLD_WORKER)==EXPECTED_OLD_WORKER
  host=e.get('host',{});checks['host_present']=bool(host)
  hv,hd=host_evidence_checks(host,e.get('outroot','/missing'));checks.update(hv);details['host_evidence']=hd
  try:
   hc=host_checks(host);checks.update(('host_'+k,v) for k,v in hc.items());details['host_checks']=hc
   checks['host_dynamic_matrix_evaluable']=True
  except Exception as ex:
   checks['host_dynamic_matrix_evaluable']=False;details['host_checks_error']=repr(ex)
  unit=e.get('compile_units',{}).get('worker',{})
  required={'kind','source','source_sha256','compile_cwd','template_object','command','prescan_command','prescan','compile','object','object_sha256','object_bytes','depfile','depfile_sha256','prescan_depfile','prescan_depfile_sha256','before_snapshot','after_snapshot','dependency_comparison','object_validation','ok'}
  checks['compile_unit_exact_worker']=set(e.get('compile_units',{}))=={'worker'} and isinstance(unit,dict) and required<=set(unit)
  for tag,rec in [('prescan',unit.get('prescan',{})),('compile',unit.get('compile',{}))]:
   checks['worker_'+tag+'_rc0']=rec.get('rc')==0
   checks['worker_'+tag+'_actual_argv_exact']=rec.get('argv')==(unit.get('prescan_command') if tag=='prescan' else unit.get('command'))
   for stream in ('stdout','stderr'):
    try:checks['worker_'+tag+'_'+stream+'_sha']=sha(rec[stream])==rec.get(stream+'_sha256')
    except Exception:checks['worker_'+tag+'_'+stream+'_sha']=False
  try:
   templates=json.loads(Path(ci['compile-commands.json']['copy']).read_text());tmpl=next(x for x in templates if x.get('object')==unit.get('template_object'))
   expected=arm.adjust_command(tmpl['arguments'],Path(unit.get('source','/missing')),Path(unit.get('object','/missing')))+['-I'+str(Path(e.get('outroot','/missing'))/'source-stage/platform')]
   checks['worker_compile_argv_exact_frozen_template']=unit.get('command')==expected
   checks['worker_prescan_argv_exact_frozen_template']=unit.get('prescan_command')==arm.prescan_command(expected,Path((unit.get('prescan_command') or ['/missing'])[-1]))
  except Exception:
   checks['worker_compile_argv_exact_frozen_template']=False;checks['worker_prescan_argv_exact_frozen_template']=False
  try:
   pe=arm.parse_utc_ns(unit.get('prescan',{}).get('ended_utc'));bs=arm.parse_utc_ns(unit.get('before_snapshot',{}).get('capture_started_utc'));bc=arm.parse_utc_ns(unit.get('before_snapshot',{}).get('capture_complete_utc_before_compile'));cs=arm.parse_utc_ns(unit.get('compile',{}).get('started_utc'));ce=arm.parse_utc_ns(unit.get('compile',{}).get('ended_utc'));rs=arm.parse_utc_ns(unit.get('before_snapshot',{}).get('compile_started_utc'))
   checks['worker_utc_capture_compile_order']=None not in (pe,bs,bc,cs,ce,rs) and pe<=bs<=bc<=cs<=ce and rs==cs
  except Exception:checks['worker_utc_capture_compile_order']=False
  checks['worker_source_sha']=sha(unit.get('source','/missing'))==unit.get('source_sha256')==si.get('current_worker_sha256')
  try:srel,_x=arm.canonical_project_readonly(unit.get('source','/missing'),unit.get('compile_cwd','/'))
  except Exception:srel=None
  checks['worker_actual_source_in_rawdeps']=bool(srel and srel in unit.get('before_snapshot',{}).get('dependencies',{}) and srel in unit.get('after_snapshot',{}).get('dependencies',{}))
  hits=[v for snap in ('before_snapshot','after_snapshot') for kk,v in unit.get(snap,{}).get('dependencies',{}).items() if kk.endswith('/i9100_haptic_worker.h')]
  checks['worker_frozen_header_identity']=bool(hits) and all(v.get('sha256')==si.get('worker_h_sha256') and sha(v.get('copy','/missing'))==v.get('copy_sha256')==v.get('sha256') for v in hits)
  checks['worker_object_sha']=sha(unit.get('object','/missing'))==unit.get('object_sha256')
  checks['worker_object_valid_recomputed']=object_validation(unit.get('object','/missing'),'worker').get('valid')
  for snapname,dkey in [('before_snapshot','prescan_depfile'),('after_snapshot','depfile')]:
   rr=dep_recheck(unit.get(snapname,{}),unit.get(dkey,'/missing'),unit.get('compile_cwd','/'))
   checks['worker_'+snapname+'_rawdep_keys']=rr['keys_equal'] and rr['raw_unique_count']==rr['report_count'] and not rr['errors']
   try:checks['worker_'+snapname+'_dependency_copy_bytes']=all(sha(v['original'])==v['sha256'] and sha(v['copy'])==v['copy_sha256']==v['sha256'] for v in unit.get(snapname,{}).get('dependencies',{}).values())
   except Exception:checks['worker_'+snapname+'_dependency_copy_bytes']=False
   details['worker_'+snapname+'_rawdep']=rr
  dc=unit.get('dependency_comparison',{});checks['worker_dep_closure_equal']=bool(dc.get('keys_equal') and dc.get('sha_equal') and not dc.get('new_dependencies') and not dc.get('missing_after_compile') and not dc.get('changed_dependencies'))
  cmd=unit.get('command') or [];checks['worker_arm_thumb_o1']=all(x in cmd for x in ('--target=armv7-apple-darwin','-mthumb','-O1'));checks['worker_no_host_hooks']=not any(any(h in x for h in HOOKS) for x in cmd)
  l=e.get('comparison_link',{});ordered=l.get('ordered_inputs',[]);checks['ordered_887']=len(ordered)==887;checks['aux2']=len(l.get('aux_inputs',[]))==2
  checks['ordered_hashes']=all(Path(x['frozen']).is_file() and sha(x['frozen'])==x['sha256']==x['copy_sha256'] for x in ordered)
  base=json.loads(Path(ci['r174-evidence.json']['copy']).read_text())['comparison_link'];bo=base['ordered_inputs'];ba=base['aux_inputs']
  checks['baseline887_aux2_frozen']=len(bo)==887 and len(ba)==2 and base.get('kernel_sha256')==EXPECTED_R174_KERNEL
  hits810=[x for x in bo if x.get('index')==EXPECTED_SLOT and 'i9100_haptic_worker.cpp.cpo' in Path((x.get('frozen') or '')).name]
  checks['unique_baseline_haptic_slot810']=len(hits810)==1 and hits810[0].get('sha256')=='3a6a2bbc1c1958aa30b83d85d323b01779ec605e682ba994474341eb54c8c2d0' and l.get('baseline_haptic_slot')==EXPECTED_SLOT
  checks['baseline_order_sha_exact']=len(bo)==887 and all(ordered[x['index']].get('sha256')==x['sha256'] and ordered[x['index']].get('replacement_kind')=='baseline' for x in bo if x['index']!=EXPECTED_SLOT) and sum(1 for x in ordered if x.get('replacement_kind')=='baseline')==886
  checks['aux2_frozen_exact']=len(ba)==2 and all(l['aux_inputs'][x['index']].get('sha256')==x['sha256'] for x in ba)
  rep=[x for x in ordered if x.get('replacement_kind')=='new-haptic-worker']
  checks['unique_haptic_replacement_slot810']=len(rep)==1 and rep[0].get('index')==EXPECTED_SLOT and rep[0].get('sha256')==unit.get('object_sha256')
  try:checks['filelist_exact_order']=Path(l.get('final_filelist','/missing')).read_text().splitlines()==[x['frozen_mnt'] for x in ordered]
  except Exception:checks['filelist_exact_order']=False
  checks['link_actual_argv_exact']=l.get('run',{}).get('argv')==l.get('command');checks['link_rc0']=l.get('run',{}).get('rc')==0
  try:
   flags=shlex.split(Path(ci['link-flags.txt']['copy']).read_text().strip().splitlines()[-1])
   baseu=[x for x in base.get('command',[]) if x.startswith('-Wl,-u,')]
   uargs=baseu+['-Wl,-u,'+s for s in WORKER_APIS]
   expected_link=flags+uargs+['-filelist',mntify(l.get('final_filelist','/missing'))]+[x.get('frozen_mnt') for x in l.get('aux_inputs',[])]+['-o',mntify(l.get('kernel','/missing'))]
   checks['link_command_exact_frozen_template']=l.get('command')==expected_link
   checks['link_explicit_retention_symbols']=all('-Wl,-u,'+x in (l.get('command') or []) for x in WORKER_APIS)
   checks['link_inherited_baseline_retentions']=all(x in (l.get('command') or []) for x in baseu)
  except Exception:checks['link_command_exact_frozen_template']=False
  kern=Path(l.get('kernel','/missing'));ks=kernel_summary(kern) if kern.is_file() else {}
  checks['kernel_sha']=kern.is_file() and sha(kern)==l.get('kernel_sha256')
  checks['kernel_macho_arm_executable']=bool(ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2)
  for key,names in [('haptic_worker_defined',WORKER_APIS),('power_haptic_defined',POWER_APIS),('vibrator_defined',VIBRATOR_APIS),('pwm_haptic_defined',PWM_APIS),('native_haptic_defined',NATIVE_APIS)]:
   checks['kernel_'+key]=isinstance(ks.get(key),dict) and set(ks[key])==set(names) and all(ks[key].values())
  checks['kernel_no_host_hooks']=not ks.get('host_hooks')
  details['kernel_recomputed']={k:ks.get(k) for k in ('symbol_count','haptic_worker_defined','power_haptic_defined','host_hooks')}
 except Exception as ex:
  print('HAPTIC-F78-ARM-VERIFY-FAIL',repr(ex));return 1
 ok=all(checks.values());print('HAPTIC-F78-ARM-VERIFY-'+('PASS' if ok else 'FAIL'),json.dumps({'checks':checks,'details':details},sort_keys=True))
 return 0 if ok else 1

def verify_object_mode(path,kind):
 if kind not in (None,'worker'):
  print('HAPTIC-F78-OBJECT-VERIFY-FAIL',json.dumps({'path':str(path),'kind':kind,'error':'unknown-object-kind'},sort_keys=True));return 1
 v=object_validation(path,'worker') if Path(path).is_file() else {'valid':False,'error':'missing'}
 print('HAPTIC-F78-OBJECT-VERIFY-'+('PASS' if v.get('valid') else 'FAIL'),json.dumps({'path':str(path),'sha256':sha(path) if Path(path).is_file() else None,'validation':v},sort_keys=True))
 return 0 if v.get('valid') else 1

def negative_controls(out,ev):
 cdir=out/'negative-controls';cdir.mkdir();results=[];canonical=out/'haptic-fault-stop-evidence.json'
 def capture_verify(cp):
  buf=io.StringIO()
  with contextlib.redirect_stdout(buf):rc=verify_report(cp)
  log=cdir/(cp.stem+'.verify.stdout');write(log,buf.getvalue().encode())
  return rc,log
 rc,log=capture_verify(canonical)
 results.append({'name':'canonical-original','control_copy':str(canonical),'verify_log':str(log),'verify_rc':rc,'expected_rc':0,'pass':rc==0})
 def one(name,mutate,object_corrupt=False):
  data=json.loads(canonical.read_text());mutate(data)
  if object_corrupt:
   op=cdir/(name+'.object');write(op,Path(data['compile_units']['worker']['object']).read_bytes()[:16]);data['compile_units']['worker']['object']=str(op);data['compile_units']['worker']['object_sha256']=sha(op)
  cp=out/(name+'.json');write_json(cp,data)
  rc,log=capture_verify(cp)
  results.append({'name':name,'control_copy':str(cp),'verify_log':str(log),'verify_rc':rc,'expected_rc':1,'pass':rc==1})
  return rc
 one('missing-worker-tu',lambda d:d['compile_units'].pop('worker',None))
 def rawdep(d):
  deps=d['compile_units']['worker']['before_snapshot']['dependencies'];deps.pop(next(iter(deps)),None)
 one('worker-rawdep-entry-missing',rawdep)
 one('wrong-haptic-slot',lambda d:d['comparison_link']['ordered_inputs'][810].update(index=811))
 one('old-counterexample-pass-mutation',lambda d:d['host']['runs']['old_f78_counterexample'].update(rc=0))
 def flagsmut(d):
  cmd=d['comparison_link']['command'];sym='-Wl,-u,'+WORKER_APIS[0];d['comparison_link']['command']=[x for x in cmd if x!=sym]
 one('missing-worker-retention-flag',flagsmut)
 one('worker-object-truncated',lambda d:None,True)
 ok=all(x['pass'] for x in results)
 return {'results':results,'ok':ok,'note':'mutations are JSON/object copies only; zero deletion; mutation reports stay in the canonical artifact root so artifact-root checking is not the tested mutation'}

def main(argv=None,out_root=None):
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--out-root');ap.add_argument('--verify-report');ap.add_argument('--verify-object');ap.add_argument('--object-kind')
 a=ap.parse_args(argv)
 if a.verify_report:return verify_report(a.verify_report)
 if a.verify_object:return verify_object_mode(a.verify_object,a.object_kind)
 try:round_id,round_dir,task=validate_context(out_root or a.out_root)
 except Exception as e:print('HAPTIC-F78-CHECK-REFUSED',e);return 2
 stamp=time.strftime('%Y%m%dT%H%M%SZ',time.gmtime())+'-'+str(os.getpid())
 out=round_dir/('haptic-fault-stop-work-'+stamp);out.mkdir(parents=False,exist_ok=False)
 logs=out/'logs';objects=out/'objects';stage=out/'source-stage';depcopy=out/'dependency-copy';frozen=out/'frozen-final';faux=out/'frozen-aux'
 for d in (logs,objects,stage,depcopy,frozen,faux):d.mkdir(parents=True,exist_ok=True)
 ev={'round':round_id,'started_utc':utc(),'outroot':str(out),'zero_delete':True,'host_rebuild':True,'arm_translation_units_compiled':0,'result':'INCOMPLETE','violations':[],'boundary':'comparison kernel only; not current mainline; not zImage; NOT_DEPLOYABLE','hardware_tested':False}
 try:
  for required in (TEMPLATE,LINKFLAGS,R174_EVIDENCE,WORKER_CPP,WORKER_H,TEST_CPP,OLD_WORKER):
   if not required.is_file():raise RuntimeError('required control missing '+str(required))
  ev['source_identity']={'old_worker_sha256':sha(OLD_WORKER),'old_worker_expected':EXPECTED_OLD_WORKER,'old_worker_match':sha(OLD_WORKER)==EXPECTED_OLD_WORKER,'current_worker_sha256':sha(WORKER_CPP),'current_worker_differs_from_old':sha(WORKER_CPP)!=EXPECTED_OLD_WORKER,'worker_h_sha256':sha(WORKER_H),'test_sha256':sha(TEST_CPP)}
  if not ev['source_identity']['old_worker_match'] or not ev['source_identity']['current_worker_differs_from_old']:raise RuntimeError('source identity mismatch')
  (stage/'controls').mkdir(parents=True)
  ev['control_inputs']={}
  for n,p in [('compile-commands.json',TEMPLATE),('link-flags.txt',LINKFLAGS),('r174-evidence.json',R174_EVIDENCE)]:
   cp=stage/'controls'/n;write(cp,p.read_bytes());ev['control_inputs'][n]={'original':str(p),'copy':str(cp),'sha256':sha(p),'copy_sha256':sha(cp),'bytes':p.stat().st_size}
  ev['host']=compile_host(out,logs,dict(os.environ))
  hchecks=host_checks(ev['host']);ev['host_checks']=hchecks
  if not all(hchecks.values()):ev['violations'].append('host-dynamic-validation');raise RuntimeError('host dynamic validation failed')
  platform_files=[]
  for p in sorted(PLATFORM.iterdir()):
   if p.is_file() and p.suffix in ('.h','.cpp','.inc'):
    dst=stage/'platform'/p.name;write(dst,p.read_bytes());platform_files.append({'source':str(p),'stage':str(dst),'sha256':sha(p),'bytes':p.stat().st_size})
  worker_src=stage/'platform/i9100_haptic_worker.cpp'
  ev['platform_stage_count']=len(platform_files)
  ev['frozen_compile_sources']={'worker':{'source':str(WORKER_CPP),'frozen':str(worker_src),'sha256':sha(worker_src)},'worker_h':{'source':str(WORKER_H),'frozen':str(stage/'platform/i9100_haptic_worker.h'),'sha256':sha(stage/'platform/i9100_haptic_worker.h')}}
  cwd=BUILD/'iokit/RELEASE';env=dict(os.environ);env['PATH']=str(ROOT/'assets/i9100-toolchain/bin')+':'+env.get('PATH','')
  env.update(TC=str(ROOT/'assets/i9100-toolchain'),SDKROOT='/',LD64_WRAPPER=str(ROOT/'assets/i9100-toolchain/bin/ld64'),SRCROOT=str(REPO),OBJROOT=str(REPO/'BUILD/obj'),SYMROOT=str(REPO/'BUILD/sym'),DSTROOT=str(REPO/'BUILD/dst'),KERNEL_CONFIG='RELEASE',ARCH_CONFIG='ARM',MACHINE_CONFIG='EXYNOS4210_I9100',TARGET_CONFIGS='RELEASE ARM EXYNOS4210_I9100',TARGET=str(BUILD))
  gc={};unit=compile_arm_worker(worker_src,objects/'i9100_haptic_worker.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  ev['compile_units']={'worker':unit};ev['dependency_copy_count']=len(gc);ev['arm_translation_units_compiled']=1
  if not unit.get('ok'):ev['violations'].append('arm-compile-validation');raise RuntimeError('real ARM worker compile validation failed')
  base=json.loads((stage/'controls/r174-evidence.json').read_text())['comparison_link'];bo=base['ordered_inputs'];ba=base['aux_inputs']
  if len(bo)!=887 or len(ba)!=2 or base.get('kernel_sha256')!=EXPECTED_R174_KERNEL:raise RuntimeError('R174 baseline identity/count mismatch')
  hits=[x for x in bo if x.get('index')==EXPECTED_SLOT and 'i9100_haptic_worker.cpp.cpo' in Path((x.get('frozen') or '')).name]
  if len(hits)!=1:raise RuntimeError('baseline haptic worker slot810 not unique')
  slot=hits[0]['index'];ordered=[]
  for x in bo:
   if x['index']==slot:
    dst=frozen/(str(x['index']).zfill(4)+'-i9100_haptic_worker.cpp.cpo');rec=freeze_copy(unit['object'],dst,sha(unit['object']));rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'),baseline_sha256=x['sha256'],replacement_kind='new-haptic-worker',replaces_baseline_object=True)
   else:
    dst=frozen/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1]);rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'),replacement_kind='baseline')
   ordered.append(rec)
  aux=[]
  for x in ba:
   dst=faux/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1]);rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x.get('baseline_source'),baseline_frozen=x.get('frozen'));aux.append(rec)
  if sum(1 for x in ordered if x['replacement_kind']=='baseline' and x['baseline_match'])!=886 or sum(1 for x in aux if x['baseline_match'])!=2:ev['violations'].append('baseline-copy-drift')
  providers={}
  scan_symbols=WORKER_APIS+POWER_APIS+VIBRATOR_APIS+PWM_APIS+NATIVE_APIS
  for rec in ordered:
   for s in arm.macho_symbols(rec['frozen']).get('symbols',[]):
    if s['name'] in scan_symbols and s['defined'] and s['name'] not in providers:providers[s['name']]={'index':rec['index'],'input':rec['frozen'],'sha256':rec['sha256']}
  missing=[x for x in scan_symbols if x not in providers]
  final_list=out/'link.filelist';text(final_list,'\n'.join(x['frozen_mnt'] for x in ordered)+'\n')
  flags=shlex.split((stage/'controls/link-flags.txt').read_text().strip().splitlines()[-1]);kernel=out/'mach_kernel-haptic-f78.sys';auxargs=[x['frozen_mnt'] for x in aux]
  baseu=[x for x in base.get('command',[]) if x.startswith('-Wl,-u,')]
  uargs=baseu+['-Wl,-u,'+sym for sym in WORKER_APIS]
  linkcmd=flags+uargs+['-filelist',mntify(final_list)]+auxargs+['-o',mntify(kernel)]
  lr=run(linkcmd,BUILD,logs,'haptic-f78-comparison-link',env);ks=kernel_summary(kernel)
  ev['comparison_link']={'baseline_source':str(R174_EVIDENCE),'baseline_kernel_sha256':base.get('kernel_sha256'),'baseline_haptic_slot':slot,'baseline_haptic_object_sha256':hits[0]['sha256'],'ordered_inputs':ordered,'ordered_input_count':len(ordered),'aux_inputs':aux,'final_filelist':str(final_list),'final_filelist_sha256':sha(final_list),'baseline_providers':providers,'missing_baseline_providers':missing,'command':linkcmd,'u_retention':'inherit eleven R174 bridge/sensor retentions and explicitly retain five haptic worker public APIs because no production caller exists yet','run':lr,'kernel':str(kernel),'kernel_exists':kernel.exists(),'kernel_sha256':sha(kernel) if kernel.exists() else None,'kernel_bytes':kernel.stat().st_size if kernel.exists() else 0,'kernel_symbols':ks}
  okkern=bool(kernel.exists() and ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2 and all(ks.get('haptic_worker_defined',{}).values()) and all(ks.get('power_haptic_defined',{}).values()) and all(ks.get('vibrator_defined',{}).values()) and all(ks.get('pwm_haptic_defined',{}).values()) and all(ks.get('native_haptic_defined',{}).values()) and not ks.get('host_hooks'))
  if lr['rc'] or not kernel.exists() or len(ordered)!=887 or len(aux)!=2 or missing or not okkern:ev['violations'].append('comparison-link-validation')
  ev['result']='PASS' if not ev['violations'] else 'FAIL'
 except Exception as e:
  ev['result']='FAIL';ev['error']=repr(e);ev['violations'].append('exception')
 ev['finished_utc']=utc();write_json(out/'haptic-fault-stop-evidence.json',ev)
 if ev['result']=='PASS':
  vrc=verify_report(out/'haptic-fault-stop-evidence.json');ev['pure_verify']={'report':str(out/'haptic-fault-stop-evidence.json'),'rc':vrc}
  ev['negative_controls']=negative_controls(out,ev)
  write_json(out/'haptic-fault-stop-evidence.json',ev)
  if vrc or not ev['negative_controls']['ok']:ev['result']='FAIL';write_json(out/'haptic-fault-stop-evidence.json',ev)
 print('HAPTIC-F78-CHECK-'+ev['result']);print('EVIDENCE',out)
 return 0 if ev['result']=='PASS' else 1
if __name__=='__main__':sys.exit(main())
