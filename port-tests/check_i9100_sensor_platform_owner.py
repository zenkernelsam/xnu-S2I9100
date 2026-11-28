#!/usr/bin/env python3
"""Host-only composition of the real sensor owner/worker/HID/endpoint/service
chain against the exact R124 staged native parent. No ARM, kernel link, QEMU,
hardware, CoreMotion or physical sensor claim."""
import hashlib,json,os,re,shutil,subprocess,sys,time
from pathlib import Path
ROOT=Path('/root/i9100d');REPO=ROOT/'xnu-S2I9100';PLATFORM=REPO/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
R124_STAGE=ROOT/'_relay/rounds/R124/staged/i9100_peripheral_native.cpp'
R124_STAGE_SHA='756001de9e4f50aebb3310db93b325db44cf9d1e91487a19f1d191038d37fe47'
REQUIRED_SCOPE={'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_sensor_platform_owner.h','iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_sensor_platform_owner.cpp','port-tests/i9100_sensor_platform_owner_test.cpp','port-tests/check_i9100_sensor_platform_owner.py','port-tests/i9100_sensor_platform_owner.json','port-tests/i9100_sensor_platform_owner_integration.patch','port-tests/i9100_peripheral_buses_build.patch'}
C_SOURCES=['i9100_gpio_broker.c','i9100_clock_gates.c','i9100_irq_registry.c','i9100_peripheral_board.c','i9100_i2c_samsung.c','i9100_uart_bluetooth.c','i9100_sdio.c','i9100_irq_cascade.c','i9100_sensors.c','i9100_sensor_hid_wire.c','i9100_sensor_hid_queue.c']
CPP_SOURCES=['i9100_sensor_worker.cpp','i9100_sensor_hid.cpp','i9100_sensor_hid_endpoint.cpp','i9100_sensor_platform_owner.cpp','i9100_gpio2_shared.cpp']
SCENARIOS=['disabled-missing-invalid','missing-parent','live-allmask-samples-close','pin-window-valid','pin-invalid-release-debt','worker-partial-recover','hid-partial-recover','collector-start-fault-cleanup','endpoint-stop-failure-debt','copy-stale-reject','release-failure-debt','client-busy-close-retry','threads','callback-reentrant','threads-open-status-close','wrong-identity-cleanup','same-address-generation','generation-limit']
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
 for name in ['i9100_sensor_platform_owner_test.cpp','i9100_sensor_hid_service_model.h','i9100_i2c_register_model.h','i9100_gpio2_shared_adapters.patch','i9100_gpio2_single_owner.patch','i9100_gpio2_parent_borrow.patch','i9100_gpio2_parent_bootstrap.patch','i9100_gpio2_parent_bootstrap_integration.patch','i9100_peripheral_buses_build.patch','i9100_sensor_hid_service_integration.patch','i9100_sensor_platform_owner_integration.patch']:
  p=REPO/'port-tests'/name;d=pt/name;d.parent.mkdir(parents=True,exist_ok=True);d.write_bytes(p.read_bytes());manifest.append({'source':str(p),'frozen':str(d),'sha256':sha(d),'bytes':d.stat().st_size})
 return manifest
def parent_wrapper():
 return '''/* generated R172 observer TU: includes exact R124 staged native bytes. */\n#include "staged/i9100_peripheral_native.cpp"\nextern "C" uintptr_t ap_parent_owner(void){return (uintptr_t)__sync_fetch_and_add(&single_owner,0);}\nextern "C" unsigned ap_parent_children(void){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o?__sync_fetch_and_add(&o->children,0):0U;}\nextern "C" int ap_parent_root(void){return (int)__sync_fetch_and_add(&single_root,0);}\nextern "C" int ap_parent_root_hold(void){return (int)__sync_fetch_and_add(&single_root_hold.owned,0);}\nextern "C" int ap_parent_boot_state(void){return (int)__sync_fetch_and_add(&boot_state,0);}\nextern "C" int ap_parent_op(void){return (int)__sync_fetch_and_add(&single_op,0);}\nextern "C" uintptr_t ap_parent_reg(unsigned index){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&index<MAP_COUNT?(uintptr_t)o->regs[index]:0;}\nextern "C" uintptr_t ap_parent_irqs(void){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o?(uintptr_t)&o->irqs:0;}\nextern "C" unsigned ap_parent_gpio_owner(unsigned bank,unsigned pin){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&bank<I9100_BANK_COUNT&&pin<8?__sync_fetch_and_add(&o->gpio.banks[bank].owners[pin],0):0U;}\nextern "C" unsigned ap_parent_clock_refs(unsigned gate){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&gate<I9100_GATE_COUNT?__sync_fetch_and_add(&o->clocks.gates[gate].refs,0):0U;}\nextern "C" unsigned ap_parent_i2c_live(unsigned index){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&index<3?__sync_fetch_and_add(&o->buses[index].live,0):0U;}\nextern "C" unsigned ap_parent_i2c_owner_kind(unsigned index){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&index<3&&o->buses[index].owner?o->buses[index].owner->kind:0U;}\nextern "C" unsigned ap_parent_i2c_bus_enabled(unsigned index){i9100_peripheral_native *o=(i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);return o&&index<3?o->buses[index].bus.enabled:0U;}\n''' + r'''
#include <assert.h>
#include "i9100_i2c_register_model.h"
namespace sensor_card=i9100_i2c_card_model;
static i9100_i2c_samsung_io sensor_original_io[3];static unsigned sensor_wrapped_inits;static unsigned sensor_stop_stall_arm[3];
static i9100_peripheral_native *sensor_model_parent(void){return (i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0);}
static unsigned sensor_register_index(void *cookie)
{
 native_i2c *b=(native_i2c *)cookie;i9100_peripheral_native *parent=sensor_model_parent();
 assert(parent&&b->index<3&&b==&parent->buses[b->index]);return b->index;
}
static uint32_t sensor_card_read(void *cookie,unsigned off)
{
 unsigned index=sensor_register_index(cookie);i9100_peripheral_native *parent=sensor_model_parent();
 assert(parent->buses[index].controller->held&&parent->buses[index].outer->held);
 return sensor_card::read(&sensor_card::hosts[index],off);
}
static void sensor_card_write(void *cookie,unsigned off,uint32_t value)
{
 unsigned index=sensor_register_index(cookie);i9100_peripheral_native *parent=sensor_model_parent();
 assert(parent->buses[index].controller->held&&parent->buses[index].outer->held);
 sensor_card::host *h=&sensor_card::hosts[index];
 if(sensor_stop_stall_arm[index]&&off==12&&value==0&&!h->rx&&h->active&&!h->register_address&&h->address==0x19&&h->pointer==0x20)h->stalled=1;
 sensor_card::write(h,off,value);
}
static int sensor_card_lock(void *cookie)
{
 unsigned index=sensor_register_index(cookie);assert(!sensor_card::hosts[index].locked);
 int e=sensor_original_io[index].lock(cookie);if(!e)sensor_card::hosts[index].locked=1;return e;
}
static void sensor_card_unlock(void *cookie)
{
 unsigned index=sensor_register_index(cookie);assert(sensor_card::hosts[index].locked);
 sensor_card::hosts[index].locked=0;sensor_original_io[index].unlock(cookie);
}
extern "C" int __real_i9100_i2c_samsung_init(i9100_i2c_samsung *,const i9100_i2c_samsung_io *,uint32_t,uint32_t);
extern "C" int __wrap_i9100_i2c_samsung_init(i9100_i2c_samsung *b,const i9100_i2c_samsung_io *io,uint32_t pclk,uint32_t hz)
{
 unsigned index=sensor_register_index(io->cookie);sensor_wrapped_inits++;sensor_original_io[index]=*io;
 i9100_i2c_samsung_io boundary=*io;boundary.read32=sensor_card_read;boundary.write32=sensor_card_write;
 boundary.lock=sensor_card_lock;boundary.unlock=sensor_card_unlock;
 return __real_i9100_i2c_samsung_init(b,&boundary,pclk,hz);
}
extern "C" void sp_sensor_reset_cards(void){sensor_card::reset();memset(sensor_stop_stall_arm,0,sizeof(sensor_stop_stall_arm));}
extern "C" void sp_sensor_slave_drop(unsigned host,unsigned address,unsigned reg,unsigned value)
{assert(host<3&&address<128&&reg<256&&value<256);sensor_card::host *h=&sensor_card::hosts[host];h->slave_drop=1;h->slave_address=address;h->slave_register=reg;h->slave_value=value;}
extern "C" void sp_sensor_arm_stop_stall(unsigned host,unsigned on){assert(host<3);sensor_stop_stall_arm[host]=on?1U:0U;}
extern "C" void sp_sensor_set_stalled(unsigned host,unsigned on){assert(host<3);sensor_card::hosts[host].stalled=on?1U:0U;}
extern "C" void sp_sensor_put(unsigned host,unsigned address,unsigned reg,unsigned value)
{assert(host<3&&address<128&&reg<256&&value<256);sensor_card::hosts[host].data[address][reg]=(uint8_t)value;}
extern "C" unsigned sp_sensor_get(unsigned host,unsigned address,unsigned reg)
{assert(host<3&&address<128&&reg<256);return sensor_card::hosts[host].data[address][reg];}

extern "C" unsigned sp_sensor_wrapped_inits(void){return sensor_wrapped_inits;}
extern "C" unsigned sp_sensor_host_stat(unsigned host,unsigned field)
{
 assert(host<3);sensor_card::host *h=&sensor_card::hosts[host];
 switch(field){case 0:return h->reads;case 1:return h->writes;case 2:return h->starts;case 3:return h->stops;case 4:return h->active;case 5:return h->locked;case 6:return h->regs[0];case 7:return h->regs[1];case 8:return h->pointer;default:return 0;}
}
'''
def service_wrapper(model_path,inc_copy):
 text=Path(model_path).read_text()
 text=text.replace('#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS6I9100SensorHIDService.inc"','#include "frozen-service.inc"')
 text=text.replace('class IOHIDEventService : public IOService {','class IOHIDEventService;static IOHIDEventService *service_seen[16];static unsigned service_seen_count;\nclass IOHIDEventService : public IOService {')
 text=text.replace('bool attach(IOService *p) override{if(service_fail_attach)return false;registry=service_next_id++;return IOService::attach(p);}',
  'bool attach(IOService *p) override{if(service_fail_attach)return false;registry=service_next_id++;bool ok=IOService::attach(p);if(ok&&service_seen_count<16)service_seen[service_seen_count++]=this;return ok;}')
 text += r'''
extern "C" unsigned sp_service_count(void){return service_seen_count;}
extern "C" unsigned sp_service_registered(unsigned n){return n<service_seen_count&&service_seen[n]?service_seen[n]->registered:0U;}
extern "C" uint64_t sp_service_forwarded(unsigned n)
{
 if(n>=service_seen_count||!service_seen[n]||!service_seen[n]->sensorEndpoint)return 0;
 struct i9100_sensor_hid_endpoint_status st={};return i9100_sensor_hid_endpoint_status(service_seen[n]->sensorEndpoint,&st)?0:st.forwarded;
}
extern "C" int sp_claim_service(unsigned n,void *client)
{return n<service_seen_count&&service_seen[n]&&service_seen[n]->sensorEndpoint?i9100_sensor_hid_endpoint_claim(service_seen[n]->sensorEndpoint,client):I9100_SH_ARGUMENT;}
extern "C" int sp_unclaim_service(unsigned n,void *client)
{return n<service_seen_count&&service_seen[n]&&service_seen[n]->sensorEndpoint?i9100_sensor_hid_endpoint_unclaim(service_seen[n]->sensorEndpoint,client):I9100_SH_ARGUMENT;}
extern "C" int sp_open_service(unsigned n,void *client)
{
 if(n>=service_seen_count||!service_seen[n]||!service_seen[n]->sensorEndpoint)return I9100_SH_ARGUMENT;
 uint64_t zero=0;IOExternalMethodArguments a={};a.scalarInput=&zero;a.scalarInputCount=1;
 return i9100_sensor_hid_endpoint_method(service_seen[n]->sensorEndpoint,client,0,&a)==kIOReturnSuccess?0:I9100_SH_ARGUMENT;
}
extern "C" unsigned sp_service_published(unsigned n){return n<service_seen_count&&service_seen[n]?service_seen[n]->registered:0U;}
'''
 return '#include <assert.h>\n#include <string.h>\nextern "C" int ml_get_interrupts_enabled(void);\n'+text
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
 before_src=round_dir/'buses-build-before.patch'
 before_copy=stage/'buses-build-before.copy.patch';after_copy=stage/'buses-build-after.copy.patch'
 shutil.copyfile(before_src,before_copy);shutil.copyfile(frozen/'port-tests/i9100_peripheral_buses_build.patch',after_copy)
 bl=before_copy.read_text().splitlines();cl=after_copy.read_text().splitlines()
 diffs=[i for i,(a,b) in enumerate(zip(bl,cl)) if a!=b] if len(bl)==len(cl) else []
 count_only=(len(bl)==len(cl) and diffs==[2] and bl[2]=='@@ -58,6 +58,121 @@' and cl[2]=='@@ -58,6 +58,122 @@')
 normalization={'before_source':str(before_src),'before_copy':str(before_copy),'before_sha256':sha(before_copy),'after_copy':str(after_copy),'after_sha256':sha(after_copy),'line_count_before':len(bl),'line_count_after':len(cl),'different_line_indexes':diffs,'count_only_payload_unchanged':count_only}
 order=[
  ('R115_shared_adapters','i9100_gpio2_shared_adapters.patch'),
  ('R119_single_owner','i9100_gpio2_single_owner.patch'),
  ('R121_parent_borrow','i9100_gpio2_parent_borrow.patch'),
  ('R124_parent_bootstrap','i9100_gpio2_parent_bootstrap.patch'),
  ('R124_parent_bootstrap_pe','i9100_gpio2_parent_bootstrap_integration.patch'),
  ('sensor_buses_build','i9100_peripheral_buses_build.patch'),
  ('sensor_hid_service_extension','i9100_sensor_hid_service_integration.patch'),
  ('current_sensor_owner','i9100_sensor_platform_owner_integration.patch')]
 results=[]
 for label,name in order:
  pf=frozen/'port-tests'/name
  dry=run(['patch','-p1','--dry-run','-i',str(pf)],sx,out,'stage-check-'+label)
  app=run(['patch','-p1','--no-backup-if-mismatch','-i',str(pf)],sx,out,'stage-apply-'+label) if dry['returncode']==0 else {'returncode':-1}
  results.append({'label':label,'patch':name,'patch_sha256':sha(pf),'check':dry,'apply':app,'order':len(results)+1})
 chain_applied=all(x['check']['returncode']==0 and x['apply']['returncode']==0 for x in results)
 native=sx/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_peripheral_native.cpp'
 pe=sx/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/AppleARMPE.cpp'
 hid=sx/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7LeoHIDTouch.cpp'
 files_p=sx/'iokit/conf/files.arm'
 files=files_p.read_text()
 refpe=ROOT/'_relay/rounds/R124/staged/AppleARMPE.cpp'
 required=['i9100_gpio_broker.c','i9100_clock_gates.c','i9100_irq_registry.c','i9100_peripheral_board.c','i9100_i2c_samsung.c','i9100_sensors.c','i9100_peripheral_native.cpp','i9100_sensor_worker.cpp','i9100_sensor_hid_wire.c','i9100_sensor_hid_queue.c','i9100_sensor_hid.cpp','i9100_sensor_hid_endpoint.cpp','i9100_sensor_platform_owner.cpp']
 object_counts={x:files.count('iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/'+x) for x in required}
 hid_text=hid.read_text()
 native_exact=native.read_bytes()==R124_STAGE.read_bytes()
 pe_exact=pe.read_bytes()==refpe.read_bytes()
 hid_exact=(hid_text.count('#include "IOS6I9100SensorHIDService.inc"')==1 and hid_text.count('class IOHIDEventService')==1 and hid_text.count('sensorConfigure')==1)
 after=[{'copy':str(sx/rel),'sha256_after':sha(sx/rel),'bytes_after':(sx/rel).stat().st_size} for rel in targets]
 ok=(count_only and chain_applied and native_exact and pe_exact and hid_exact and all(v==1 for v in object_counts.values()))
 return {'stage_root':str(stage),'copied':copied,'bus_patch_count_normalization':normalization,'patch_order':[x[0] for x in order],'patches':results,'full_chain_replayed':chain_applied,'required_object_counts':object_counts,'native_sha256_after':sha(native),'native_matches_r124_staged':native_exact,'pe_sha256_after':sha(pe),'pe_matches_r124_staged':pe_exact,'hid_service_include_count':hid_text.count('#include "IOS6I9100SensorHIDService.inc"'),'hid_service_class_count':hid_text.count('class IOHIDEventService'),'hid_service_configure_count':hid_text.count('sensorConfigure'),'hid_service_single_original_extension':hid_exact,'after':after,'live_apply':False,'pe_hook_added':False,'default_on':False,'ok':ok}

def main():
 round_id,round_dir=validate_context(ROOT/'_relay/rounds'/os.environ.get('I9100_RELAY_ROUND',''))
 stamp=time.strftime('%Y%m%dT%H%M%SZ',time.gmtime());out=round_dir/('sensor-owner-work-'+stamp);out.mkdir()
 report={'round':round_id,'result':'FAIL','outdir':str(out),'host_only':True,'arm_compiled':False,'hardware_tested':False,'coremotion_tested':False,'sound_tested':False}
 try:
  if sha(R124_STAGE)!=R124_STAGE_SHA:raise RuntimeError('R124 staged parent hash mismatch')
  staged=out/'staged';staged.mkdir();shutil.copyfile(R124_STAGE,staged/'i9100_peripheral_native.cpp')
  report['staged_parent']={'source':str(R124_STAGE),'copy':str(staged/'i9100_peripheral_native.cpp'),'sha256':sha(staged/'i9100_peripheral_native.cpp'),'byte_diff':'identical-copy-no-source-patch'}
  manifest=freeze_inputs(out);report['input_manifest']=manifest
  frozen=out/'frozen-input'
  shutil.copyfile(frozen/'platform/IOS6I9100SensorHIDService.inc',out/'frozen-service.inc')
  pw=out/'sensor-parent-model.cpp';write(pw,parent_wrapper())
  sw=out/'sensor-service-model.cpp';write(sw,service_wrapper(frozen/'port-tests/i9100_sensor_hid_service_model.h',out/'frozen-service.inc'))
  inc=['-I'+str(frozen),'-I'+str(frozen/'offline-native-sdk'),'-I'+str(frozen/'platform'),'-I'+str(frozen/'port-tests')]
  base=['-O1','-Wall','-Wextra','-Werror','-fno-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread','-DI9100_SENSOR_OWNER_MODEL_HOOK=1']+inc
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
  comp(pw,True,'sensor-parent-model.cpp')
  comp(sw,True,'sensor-service-model.cpp')
  comp(frozen/'port-tests/i9100_sensor_platform_owner_test.cpp',True,'i9100_sensor_platform_owner_test.cpp')
  binary=out/'sensor-platform-owner-model'
  link=['clang++','-no-pie','-std=c++11','-O1','-Wall','-Wextra','-Werror','-fno-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-pthread']+objects+['-Wl,--wrap=i9100_i2c_samsung_init','-o',str(binary)]
  lrec=run(link,REPO/'port-tests',out,'link-sensor-owner')
  lrec['ordered_objects']=[{'index':i,'object':str(x),'sha256':sha(x),'bytes':x.stat().st_size} for i,x in enumerate(objects)]
  report['compile']=entries;report['link']=lrec
  if lrec['returncode']:raise RuntimeError('link failed')
  report['binary_sha256']=sha(binary);report['binary_bytes']=binary.stat().st_size
  wnm=run(['nm','-a',out/'sensor-parent-model.cpp.o'],out,out,'nm-parent-model')
  snm=run(['nm','-a',out/'sensor-service-model.cpp.o'],out,out,'nm-service-model')
  tnm=run(['nm','-a',out/'i9100_sensor_platform_owner_test.cpp.o'],out,out,'nm-owner-test')
  if wnm['returncode'] or snm['returncode'] or tnm['returncode']:raise RuntimeError('nm failed')
  wdef,wundef=parse_nm((out/'nm-parent-model.stdout').read_bytes());sdef,sundef=parse_nm((out/'nm-service-model.stdout').read_bytes());tdef,tundef=parse_nm((out/'nm-owner-test.stdout').read_bytes())
  parent_api=['i9100_peripheral_native_create','i9100_peripheral_parent_bootstrap','i9100_peripheral_parent_borrow','i9100_peripheral_parent_release','i9100_peripheral_native_i2c_open_owned']
  service_api=['_Z31i9100_sensor_hid_service_createiP9IOServiceP16i9100_sensor_hidjPP24i9100_sensor_hid_service','_Z32i9100_sensor_hid_service_destroyPP24i9100_sensor_hid_service','_Z31i9100_sensor_hid_service_statusP24i9100_sensor_hid_servicePj']
  report['symbol_provenance']={'parent_defined_in_wrapper':sorted(x for x in parent_api if x in wdef),'parent_missing':sorted(x for x in parent_api if x not in wdef),'parent_defined_in_test':sorted(x for x in parent_api if x in tdef),'service_defined_in_wrapper':sorted(x for x in service_api if x in sdef),'service_missing':sorted(x for x in service_api if x not in sdef),'service_defined_in_test':sorted(x for x in service_api if x in tdef)}
  if any(x not in wdef for x in parent_api) or any(x in tdef for x in parent_api) or any(x not in sdef for x in service_api) or any(x in tdef for x in service_api):raise RuntimeError('symbol provenance failed')
  cases=[]
  for sc in SCENARIOS:
   env=dict(os.environ);env['ASAN_OPTIONS']='detect_leaks=1'+(':quarantine_size_mb=0:thread_local_quarantine_size_kb=0' if sc=='same-address-generation' else '')
   rec=run([binary,sc],out,out,'case-'+sc,env);rec['scenario']=sc;rec['pass_line']='PASS sensor-platform-owner '+sc+'\n'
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
 print('SENSOR-PLATFORM-OWNER-CHECK-'+report['result']);print('EVIDENCE',out)
 return 0 if report['result']=='PASS' else 1
if __name__=='__main__':sys.exit(main())
