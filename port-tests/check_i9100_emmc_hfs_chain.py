#!/usr/bin/env python3
"""R150 real-rootchain VFS/HFS host-chain builder and strict checker."""
import argparse,hashlib,json,os,shutil,subprocess,sys,time
from pathlib import Path
ROOT=Path('/mnt/d/Desktop/Git/ios-samsung-i9100')
XNU=ROOT/'xnu-S2I9100'
ROUND=ROOT/'_relay/rounds/R150'

def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def write_json(p,obj):Path(p).write_text(json.dumps(obj,indent=1,sort_keys=True)+'\n')
def run(cmd,cwd=None,env=None,timeout=120):
 r=subprocess.run([str(x) for x in cmd],cwd=str(cwd) if cwd else None,env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,timeout=timeout)
 return {'argv':[str(x) for x in cmd],'cwd':str(cwd) if cwd else str(Path.cwd()),'rc':r.returncode,
  'stdout':r.stdout.decode(errors='replace'),'stderr':r.stderr.decode(errors='replace'),
  'stdout_sha256':hashlib.sha256(r.stdout).hexdigest(),'stderr_sha256':hashlib.sha256(r.stderr).hexdigest()}
def fail(msg):raise RuntimeError(msg)
def function(text,signature):
 start=text.index(signature);brace=text.index('{',start);depth=0;quote=None;comment=None;escape=False;i=brace
 while i<len(text):
  c=text[i];n=text[i+1:i+2]
  if comment=='line':
   if c=='\n':comment=None
  elif comment=='block':
   if c=='*' and n=='/':comment=None;i+=1
  elif quote:
   if escape:escape=False
   elif c=='\\':escape=True
   elif c==quote:quote=None
  elif c=='/' and n=='/':comment='line';i+=1
  elif c=='/' and n=='*':comment='block';i+=1
  elif c in ('"',"'"):quote=c
  elif c=='{':depth+=1
  elif c=='}':
   depth-=1
   if depth==0:return text[start:i+1]
  i+=1
 raise RuntimeError('function extraction incomplete')

def copy_inputs(out):
 inp=out/'input-tree';inp.mkdir()
 copies=[(ROOT/'_relay/rounds/R150/stage',inp/'_relay/rounds/R150/stage'),
  (ROOT/'_relay/rounds/R150/dma-native-sdk',inp/'_relay/rounds/R150/dma-native-sdk'),
  (XNU/'port-tests',inp/'xnu-S2I9100/port-tests'),
  (XNU/'iokit',inp/'xnu-S2I9100/iokit'),
  (XNU/'bsd/hfs',inp/'xnu-S2I9100/bsd/hfs'),(XNU/'bsd/vfs',inp/'xnu-S2I9100/bsd/vfs'),
  (XNU/'bsd/kern',inp/'xnu-S2I9100/bsd/kern'),(XNU/'pexpert/arm',inp/'xnu-S2I9100/pexpert/arm')]
 for src,dst in copies:
  dst.parent.mkdir(parents=True,exist_ok=True);shutil.copytree(src,dst,symlinks=True)
 observer=inp/'_relay/rounds/R150/stage/worker-observer-wrapper.cpp'
 if sha(observer)!='fd72a7478abce8d295e754500221bbdb79b77edae0cba01074d814b9202698c7':fail('R150 worker observer sha mismatch')
 # Generate the renamed rootchain include BEFORE the input snapshot so the
 # exact byte copy used by the compiler is part of the frozen input closure.
 rt_src=inp/'xnu-S2I9100/port-tests/i9100_emmc_rootchain_test.cpp'
 rt_inc=inp/'xnu-S2I9100/port-tests/i9100_emmc_rootchain_test_r149.inc'
 rt=rt_src.read_text()
 if rt.count('int main(int argc,char **argv)')!=1:fail('rootchain main rename target not unique')
 rt_inc.write_text(rt.replace('int main(int argc,char **argv)','int r146_original_rootchain_main(int argc,char **argv)'))
 manifest={}
 for p in sorted(x for x in inp.rglob('*') if x.is_file()):
  manifest[str(p.relative_to(inp))]={'bytes':p.stat().st_size,'sha256':sha(p)}
 write_json(out/'input-tree-manifest.json',manifest)
 return inp,manifest

def prepare_hfs(out,inp):
 meta=json.loads((inp/'xnu-S2I9100/port-tests/i9100_hfs_boot_integration.json').read_text())
 patch=inp/'xnu-S2I9100/port-tests/i9100_hfs_boot_integration.patch'
 if sha(patch)!=meta['patch_sha256']:fail('HFS patch sha mismatch')
 tree=out/'hfs-copy';tree.mkdir()
 copied={}
 for name in dict(meta['sources'],**meta['companions']):
  src=inp/'xnu-S2I9100'/name;dst=tree/name;dst.parent.mkdir(parents=True,exist_ok=True)
  dst.write_bytes(src.read_bytes());copied[name]={'before_sha256':sha(dst),'bytes':dst.stat().st_size}
 localpatch=out/'hfs-integration.patch';localpatch.write_bytes(patch.read_bytes())
 chk=run(['git','apply','--check','--directory=hfs-copy','hfs-integration.patch'],cwd=out)
 if chk['rc']:fail('HFS patch check failed: '+chk['stderr'][-1000:])
 app=run(['git','apply','--directory=hfs-copy','hfs-integration.patch'],cwd=out)
 if app['rc']:fail('HFS patch apply failed: '+app['stderr'][-1000:])
 for name in meta['sources']:
  copied[name]['after_sha256']=sha(tree/name)
 evidence={'patch_sha256':sha(patch),'copy_patch_check':chk,'copy_patch_apply':app,'files':copied}
 return tree,evidence

WRAPPER=r'''
static unsigned cfg_numbers[4];
void r149_c_configure(unsigned a,unsigned b,unsigned c,unsigned d)
{cfg_numbers[0]=a;cfg_numbers[1]=b;cfg_numbers[2]=c;cfg_numbers[3]=d;}
static void model_reset(void)
{
 if(covered_node.v_mountedhere){mount_t mp=covered_node.v_mountedhere;assert(mounts==1);model_mount_free(mp);}
 assert(!mounts);memset(&model,0,sizeof(model));memset(&root_mount,0,sizeof(root_mount));
 memset(&root_node,0,sizeof(root_node));memset(&covered_node,0,sizeof(covered_node));
 memset(&parent_node,0,sizeof(parent_node));memset(&device_node,0,sizeof(device_node));memset(&mounted_node,0,sizeof(mounted_node));
 memset(&fs,0,sizeof(fs));memset(&ops,0,sizeof(ops));
 strcpy(fs.vfc_name,"hfs");fs.vfc_vfsflags=VFC_VFSLOCALARGS;fs.vfc_vfsops=&ops;ops.vfs_mount=hfs_mount;
 root_mount.mnt_flag=MNT_RDONLY|MNT_ROOTFS;strcpy(root_mount.mnt_vfsstat.f_fstypename,"hfs");
 root_node.v_type=VDIR;root_node.v_mount=&root_mount;root_node.v_flag=VROOT;
 covered_node.v_type=parent_node.v_type=VDIR;covered_node.v_mount=parent_node.v_mount=&root_mount;
 device_node.v_type=VBLK;device_node.v_rdev=makedev(cfg_numbers[2],cfg_numbers[3]);
 rootdev=makedev(cfg_numbers[0],cfg_numbers[1]);model.supported=1;
 model.user_args.hfs_mask=0755;model.user_args.flags=4;
 i9100_hfs_mount_once=0;i9100_hfs_active_args=NULL;i9100_hfs_active_request=NULL;i9100_hfs_active_mount=NULL;
 i9100_hfs_data_enabled=0;memset((void *)i9100_hfs_data_diag,0,sizeof(i9100_hfs_data_diag));i9100_hfs_data_diag[0]=1;
 i9100_storage_reboot_gate=i9100_storage_reboot_ready=i9100_storage_reboot_request=0;
 memset(i9100_data_bound_numbers,0,sizeof(i9100_data_bound_numbers));memset(i9100_data_bound_tickets,0,sizeof(i9100_data_bound_tickets));
 i9100_storage_shutdown_call=NULL;system_inshutdown=model_mount_refs=0;
 memset((void *)i9100_storage_shutdown_diag,0,sizeof(i9100_storage_shutdown_diag));i9100_storage_shutdown_diag[0]=1;
 vfs_nummntops=mount_generation=0;model.mount_notifications=0;
}
void r149_c_reset_model(void){model_reset();}
static int escape_armed;
unsigned r149_c_escape_armed(void){return escape_armed;}
void r149_c_escape_now(void){if(escape_armed)longjmp(maintenance_escape,1);}
int r149_c_bootstrap(void)
{
 escape_armed=1;
 if(!setjmp(maintenance_escape)){i9100_hfs_data_bootstrap();escape_armed=0;return 0;}
 escape_armed=0;return (int)i9100_hfs_data_diag[2];
}
unsigned r149_c_diag(unsigned i){return i9100_hfs_data_diag[i];}
unsigned r149_c_lookup_calls(void){return model.lookup_calls;}
unsigned r149_c_fs_mounts(void){return model.fs_mounts;}
unsigned r149_c_unmounts(void){return model.unmounts;}
unsigned r149_c_closed(void){return model.closed;}
unsigned r149_c_work_enqueued(void){return model.work_enqueued;}
unsigned r149_c_shutdowns(void){return model.shutdowns;}
unsigned r149_c_suspends(void){return model.suspends;}
unsigned r149_c_mounts(void){return mounts;}
unsigned r149_c_copyins(void){return model.copyins;}
unsigned r149_c_maintenance(void){return model.maintenance;}
unsigned r149_c_thread_allocs(void){return model.thread_allocs;}
unsigned r149_c_timeout_calls(void){return model.timeout_calls;}
unsigned r149_c_mounted_here(void){return covered_node.v_mountedhere!=NULL;}
unsigned r149_c_device_opens(void){return device_node.opens;}
unsigned r149_c_shutdown_diag(unsigned i){return i9100_storage_shutdown_diag[i];}
void r149_c_set_root_rw(void){root_mount.mnt_flag&=~MNT_RDONLY;}
void r149_c_set_var_nonempty(void){model.nonempty=1;}
void r149_c_set_var_symlink(void){covered_node.v_type=VLNK;}
void r149_c_set_wrong_data_node(void){device_node.v_rdev=makedev(cfg_numbers[2],cfg_numbers[3]+1U);}
void r149_c_set_wrong_root_node(void){rootdev=makedev(cfg_numbers[0],cfg_numbers[1]+1U);}
void r149_c_set_journal_missing(void){model.journal_missing=1;}
void r149_c_set_unmount_error(unsigned v){model.unmount_error=v;}
void r149_c_set_suspend_error(unsigned v){model.suspend_error=v;}
void r149_c_shutdown_request(unsigned v){i9100_storage_reboot_request=v;}
void r149_c_shutdown_poll(void){i9100_storage_shutdown_poll(NULL);}
void r149_c_shutdown_worker(void){assert(model_thread_call.function);model_thread_call.function(NULL,NULL);}
int r149_c_validate_journal_disable(void)
{
 struct i9100_hfs_kernel_request request={0};uint32_t n[4];uint64_t t[2];
 if(i9100_emmc_alias_devices(n,t))return ENXIO;
 request.abi=1;request.size=sizeof(request);request.device="/dev/i9100-data";
 request.system_major=n[0];request.system_minor=n[1];request.data_major=n[2];request.data_minor=n[3];
 request.system_ticket=t[0];request.data_ticket=t[1];request.args.mask=0755;request.args.flags=4;request.args.journal_disable=1
;
 return i9100_hfs_kernel_request_validate(&request);
}
'''

def generate_model(out,hfs,inp):
 vfs_text=(hfs/'bsd/vfs/vfs_syscalls.c').read_text()
 vfs=function(vfs_text,'static int\nmount_common(')
 kpi=function((inp/'xnu-S2I9100/bsd/vfs/kpi_vfs.c').read_text(),'int \nVFS_MOUNT(')
 hfs_text=(hfs/'bsd/hfs/hfs_vfsops.c').read_text();start=hfs_text.index('int\nhfs_mount(');cut=hfs_text.index('\tcmdflags =',start)
 prologue=hfs_text[start:cut]
 model=out/'actual-vfs-model.c'
 text=('#include "i9100_emmc_hfs_chain_model.h"\n#include "i9100_hfs_mount_common.inc"\n'+kpi+'\n'+
  prologue+' (void)p;(void)hfsmp;(void)cmdflags;return model_hfs_disk_mount(mp,devvp,&args);\n}\n'+
  vfs+'\n#include "i9100_hfs_data_boot.inc"\n#include "i9100_hfs_shutdown.inc"\n'+WRAPPER)
 model.write_text(text)
 evidence={'path':str(model),'bytes':model.stat().st_size,'sha256':sha(model),
  'mount_common_sha256':hashlib.sha256(vfs.encode()).hexdigest(),'vfs_mount_sha256':hashlib.sha256(kpi.encode()).hexdigest(),
  'hfs_prologue_sha256':hashlib.sha256(prologue.encode()).hexdigest(),
  'functions':['mount_common','VFS_MOUNT','hfs_mount argument prologue'],
  'post_prologue_boundary':'model_hfs_disk_mount only; no journal replay/full hfs_mount claim'}
 return model,evidence

def dep_entries(depfile,out):
 text=Path(depfile).read_text()
 if ':' not in text:fail('depfile missing target colon '+str(depfile))
 rhs=text.split(':',1)[1].replace(chr(92)+chr(10),' ')
 tokens=[x.strip() for x in rhs.split() if x.strip()]
 entries=[];seen={}
 for token in tokens:
  p=Path(token)
  canon=Path(os.path.normpath(str(p)))
  try:resolved=canon.resolve(strict=True)
  except FileNotFoundError:fail('depfile dependency missing '+token)
  if not str(resolved).startswith(str(out.resolve())):fail('depfile dependency escaped outroot '+token)
  key=str(resolved)
  if key in seen and seen[key]['token']!=token:fail('conflicting dep alias '+token)
  ent={'token':token,'resolved':key,'bytes':resolved.stat().st_size,'sha256':sha(resolved)}
  seen[key]=ent;entries.append(ent)
 return entries,list(seen.values())

def finish_dependency_closure(records,out):
 closure={}
 for rec in records:
  dep=Path(rec['depfile'])
  if not dep.exists():fail('missing depfile '+rec['role'])
  entries,unique=dep_entries(dep,out)
  rec['dependency_count_raw']=len(entries)
  rec['dependency_count_unique']=len(unique)
  rec['dependencies']={x['resolved']:{'bytes':x['bytes'],'sha256':x['sha256']} for x in unique}
  if not rec['object_sha256'] or sha(rec['object'])!=rec['object_sha256']:fail('object readback drift '+rec['role'])
  closure[rec['role']]={'raw':len(entries),'unique':len(unique),'depfile_sha256':sha(dep)}
 write_json(out/'dependency-closure.json',closure)
 write_json(out/'compile-records.json',records)

def input_manifest(inp):
 return {str(p.relative_to(inp)):{'bytes':p.stat().st_size,'sha256':sha(p)} for p in sorted(x for x in inp.rglob('*') if x.is_file())}

def compile_chain(out,inp,model):
 print('CHECKER_PLATFORM',sys.platform,'clang',shutil.which('clang'),'uname',os.uname().sysname if hasattr(os,'uname') else 'na')
 build=out/'build';logs=out/'compile-logs';build.mkdir();logs.mkdir()
 st=inp/'_relay/rounds/R150/stage';pt=inp/'xnu-S2I9100/port-tests';plat=inp/'xnu-S2I9100/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
 inc=['-I'+str(st/'pe-sdk'),'-I'+str(pt),'-I'+str(plat),'-I'+str(st),'-I'+str(st/'pe-sdk/IOKit'),'-I'+str(inp/'xnu-S2I9100/iokit')]
 cf=['-DI9100_EMMC_MATCH_ENGINE=1','-O1','-Wall','-Wextra','-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-sanitize-recover=all','-MMD']
 records=[];ordered=[]
 def comp(cc,std,src,obj,extra=()):
  cmd=[cc,std]+cf+inc+list(extra)+['-c',str(src),'-o',str(build/obj)]
  r=run(cmd,cwd=build,timeout=180)
  (logs/(obj+'.stdout')).write_text(r['stdout']);(logs/(obj+'.stderr')).write_text(r['stderr'])
  dep=build/(obj[:-2]+'.d') if obj.endswith('.o') else build/(obj+'.d')
  # clang names the depfile after -o: foo.o -> foo.d
  dep=Path(str(build/obj)[:-2]+'.d')
  rec={'role':obj,'source':str(src),'argv':r['argv'],'cwd':r['cwd'],'rc':r['rc'],
   'stdout_sha256':r['stdout_sha256'],'stderr_sha256':r['stderr_sha256'],'stderr_bytes':len(r['stderr'].encode()),
   'object':str(build/obj),'object_sha256':sha(build/obj) if (build/obj).exists() else None,
   'object_bytes':(build/obj).stat().st_size if (build/obj).exists() else 0,
   'depfile':str(dep),'depfile_sha256':sha(dep) if dep.exists() else None}
  records.append(rec)
  if r['rc']:
   write_json(out/'compile-records.json',records);fail('compile failed '+obj+': '+r['stderr'][-2000:])
  ordered.append(obj)
 cs='i9100_emmc.c i9100_emmc_layout.c i9100_emmc_writer.c i9100_emmc_host.c i9100_emmc_boot_contract.c i9100_emmc_clock.c i9100_gpio_broker.c i9100_clock_gates.c i9100_irq_registry.c i9100_peripheral_board.c i9100_irq_cascade.c i9100_i2c_samsung.c i9100_uart_bluetooth.c i9100_sdio.c i9100_bluetooth_h4.c i9100_bcm_f2.c i9100_emmc_idmac.c i9100_dma_guard.c'.split()
 for f in cs:comp('/usr/bin/clang','-std=c11',plat/f,f+'.o')
 comp('/usr/bin/clang','-std=c11',st/'r132-assets/i9100_emmc_native_fixture.c','fixture.o')
 cpps='i9100_camera_mmio.cpp IOS6I9100EMMCBlockDriver.cpp i9100_emmc_alias.cpp i9100_emmc_publication.cpp i9100_gpio2_shared.cpp i9100_emmc_clock_native.cpp'.split()
 for f in cpps:comp('/usr/bin/clang++','-std=c++14',plat/f,f+'.o')
 for role,wrapper in [('i9100_emmc_native.cpp','native-observer-wrapper.cpp'),('i9100_emmc_worker.cpp','worker-observer-wrapper.cpp'),('IOS6I9100EMMCStorage.cpp','storage-observer-wrapper.cpp'),('IOS6I9100EMMCRaw.cpp','raw-observer-wrapper.cpp')]:
  comp('/usr/bin/clang++','-std=c++14',st/wrapper,role+'.o')
 comp('/usr/bin/clang++','-std=c++14',st/'r132-assets/i9100_dma_native.cpp','dma.o')
 for name,src in [('boot',st/'boot-observer-wrapper.cpp'),('pe',st/'chain-src/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/AppleARMPE.cpp'),('parent-native',st/'parent-wrapper.cpp'),('bsd-fixture',st/'bsd-fixture.cpp'),('bsdclient',st/'bsdclient-tu.cpp'),('rootfind',st/'rootfind-tu.cpp'),('matching',st/'matching-tu.cpp')]:
  comp('/usr/bin/clang++','-std=c++14',src,name+'.o',('-DBOARD_CONFIG_EXYNOS4210_I9100=1','-Wno-unused-parameter','-Wno-unused-variable'))
 comp('/usr/bin/clang++','-std=c++14',pt/'i9100_emmc_hfs_chain_test.cpp','hfschain-test.o',('-DBOARD_CONFIG_EXYNOS4210_I9100=1','-Wno-unused-parameter','-Wno-unused-variable'))
 # The extracted production VFS/HFS C translation unit is separate C99 and
 # deliberately has no access to C++ object types beyond opaque extern-C ABI.
 hfsinc=['-I'+str(pt),'-I'+str(out/'hfs-copy/bsd/hfs'),'-I'+str(out/'hfs-copy/bsd/vfs'),'-I'+str(out/'hfs-copy/bsd/kern')]
 cmd=['/usr/bin/clang','-std=c99','-O1','-Wall','-Wextra','-Wno-unused-function','-Wno-unused-parameter','-Wno-missing-field-initializers','-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-sanitize-recover=all','-MMD']+hfsinc+['-c',str(model),'-o',str(build/'vfs-model.o')]
 r=run(cmd,cwd=build,timeout=180);(logs/'vfs-model.o.stdout').write_text(r['stdout']);(logs/'vfs-model.o.stderr').write_text(r['stderr'])
 dep=build/'vfs-model.d'
 rec={'role':'vfs-model.o','source':str(model),'argv':r['argv'],'cwd':r['cwd'],'rc':r['rc'],'stdout_sha256':r['stdout_sha256'],'stderr_sha256':r['stderr_sha256'],'stderr_bytes':len(r['stderr'].encode()),'object':str(build/'vfs-model.o'),'object_sha256':sha(build/'vfs-model.o') if (build/'vfs-model.o').exists() else None,'object_bytes':(build/'vfs-model.o').stat().st_size if (build/'vfs-model.o').exists() else 0,'depfile':str(dep),'depfile_sha256':sha(dep) if dep.exists() else None}
 records.append(rec)
 if r['rc']:
  write_json(out/'compile-records.json',records);fail('compile failed vfs-model.o: '+r['stderr'][-3000:])
 ordered.append('vfs-model.o')
 # Link in the exact reviewed rootchain order, replacing only rootchain-test
 # by the unified test and appending the extracted C VFS model TU.
 link_order=[x+'.o' for x in cs]+['fixture.o','i9100_emmc_native.cpp.o','i9100_emmc_worker.cpp.o']+[x+'.o' for x in cpps[:1]]+['IOS6I9100EMMCStorage.cpp.o','IOS6I9100EMMCRaw.cpp.o']+[x+'.o' for x in cpps[1:]]+['dma.o','boot.o','pe.o','parent-native.o','bsd-fixture.o','bsdclient.o','rootfind.o','matching.o','hfschain-test.o','vfs-model.o']
 # Compilation discovery order differs deliberately; linker uses the reviewed fixed order.
 wraps=['i9100_camera_mmio_read','i9100_camera_mmio_write','i9100_emmc_native_close','i9100_peripheral_parent_release','i9100_peripheral_native_hold_put','i9100_emmc_alias_devices','i9100_emmc_alias_seal_data','i9100_usbcdc_set_root_state','IOSleep']
 cmd=['/usr/bin/clang++','-std=c++14','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie']+sum([['-Wl,--wrap='+x] for x in wraps],[])+[str(build/x) for x in link_order]+['-o',str(out/'hfschain-tests')]
 r=run(cmd,cwd=build,timeout=240)
 (out/'link.stdout').write_text(r['stdout']);(out/'link.stderr').write_text(r['stderr'])
 link={'argv':r['argv'],'cwd':r['cwd'],'rc':r['rc'],'stdout_sha256':r['stdout_sha256'],'stderr_sha256':r['stderr_sha256'],'input_objects':link_order,'binary':str(out/'hfschain-tests'),'binary_sha256':sha(out/'hfschain-tests') if (out/'hfschain-tests').exists() else None,'binary_bytes':(out/'hfschain-tests').stat().st_size if (out/'hfschain-tests').exists() else 0}
 write_json(out/'compile-records.json',records);write_json(out/'link-record.json',link)
 if r['rc']:fail('link failed: '+r['stderr'][-4000:])
 finish_dependency_closure(records,out)
 return records,link

SCENARIOS=['sd-default-nointernal','internal-mount-success','internal-shutdown-success','maint-root-rw','maint-var-nonempty','maint-var-symlink','maint-wrong-data-node','maint-rootdev-mismatch','maint-data-minor-drift','maint-ticket-invalidate','maint-journal-missing','validator-journal-disable','transfer-paused-release','seal-busy-data-open','shutdown-unmount-fail','shutdown-suspend-fail','shutdown-native-flush-fail','chain-internal-root','chain-negative-matrix','chain-lsan-negative-control']

def run_scenarios(out,binary):
 logdir=out/'scenario-logs';logdir.mkdir();rows=[]
 env0=os.environ.copy();env0['I9100_EMMC_HISTORICAL_SOURCE']='/mnt/d/Desktop/Git/ios-samsung-i9100/assets/i9100-backup/mmcblk0-head1mb.img'
 for sc in SCENARIOS:
  env=env0.copy();env['I9100_PE_EVENT_DUMP']=str(logdir/(sc+'.events.txt'))
  r=run([binary,sc],env=env,timeout=40)
  (logdir/(sc+'.stdout')).write_text(r['stdout']);(logdir/(sc+'.stderr')).write_text(r['stderr'])
  events=(logdir/(sc+'.events.txt')).read_text(errors='replace') if (logdir/(sc+'.events.txt')).exists() else ''
  row={'scenario':sc,'rc':r['rc'],'stdout':r['stdout'],'stderr':r['stderr'],'stdout_sha256':hashlib.sha256(r['stdout'].encode()).hexdigest(),'stderr_sha256':hashlib.sha256(r['stderr'].encode()).hexdigest(),'events_sha256':hashlib.sha256(events.encode()).hexdigest(),'events':events.splitlines()}
  rows.append(row)
 write_json(out/'scenario-results.json',rows)
 bad=validate_rows(rows,out,binary)
 if bad:fail('scenario validation failed: '+', '.join(bad))
 return rows

def validate_rows(rows,out=None,binary=None):
 bad=[];names=[x['scenario'] for x in rows]
 if names!=SCENARIOS:bad.append('scenario-set-not-exact')
 maint={'maint-root-rw':30,'maint-var-nonempty':39,'maint-var-symlink':16,'maint-wrong-data-node':18,'maint-rootdev-mismatch':18,'maint-data-minor-drift':18,'maint-ticket-invalidate':6,'maint-journal-missing':22}
 for row in rows:
  sc=row['scenario']
  if sc=='chain-lsan-negative-control':
   st=row['stderr']
   if row['rc']!=86:bad.append(sc+':rc-not-86')
   if row['stdout']!='':bad.append(sc+':stdout-not-empty')
   if st.count('R146_EXPLICIT_LSAN=1\n')!=1 or 'R146_EXPLICIT_LSAN=0' in st:bad.append(sc+':bad-lsan-marker')
   if 'Direct leak of 4096 byte(s) in 1 object(s)' not in st or 'SUMMARY: AddressSanitizer: 4096 byte(s) leaked in 1 allocation(s).' not in st:bad.append(sc+':not-real-4096-leak')
   if binary is not None and b'__lsan_do_recoverable_leak_check' not in Path(binary).read_bytes():bad.append(sc+':binary-lsan-missing')
   continue
  if row['rc']!=0:bad.append(sc+':rc')
  lines=row['stdout'].splitlines();want=('PASS emmc-pe '+sc) if sc.startswith('chain-') else ('PASS emmc-hfs-chain '+sc)
  if row['stdout'].count('PASS')!=1 or not lines or lines[-1]!=want:bad.append(sc+':pass-line-not-exact')
  if any(not (x.startswith('i9100 DATAFS:') or x.startswith('i9100 DATAFS shutdown:')) for x in lines[:-1]):bad.append(sc+':unexpected-pre-pass-log')
  wantst=('R146_EXPLICIT_LSAN=0\n' if sc.startswith('chain-') else 'R149_EXPLICIT_LSAN=0\n')
  if row['stderr']!=wantst:bad.append(sc+':stderr-not-exact')
 def rowof(sc):return next(x for x in rows if x['scenario']==sc)
 def ev(sc,tag):return 'EV '+tag in rowof(sc)['events']
 for sc,tag in [('internal-mount-success','r149-vfs-request-validated-hfs-disk-facet'),('internal-shutdown-success','r149-shutdown-seal-writeblocked-systemread-verified'),('seal-busy-data-open','direct-seal-busy-data-open-verified')]:
  if not ev(sc,tag):bad.append(sc+':missing-'+tag)
 for tag in ('paused-release-helper-held-verified','paused-release-caller-return-verified','transfer-buffer-refs-returned-one'):
  if not ev('transfer-paused-release',tag):bad.append('missing-'+tag)
 for sc,n in maint.items():
  row=rowof(sc);exact='EV maintenance-errno-'+str(n)
  if exact not in row['events']:bad.append(sc+':missing-exact-errno')
  if any(x.startswith('EV maintenance-errno-') and x!=exact for x in row['events']):bad.append(sc+':wrong-errno')
  if 'EV vfs-maintenance-escape' not in row['events']:bad.append(sc+':missing-escape')
 for sc in ('shutdown-unmount-fail','shutdown-suspend-fail','shutdown-native-flush-fail'):
  if not ev(sc,sc+'-resetblocked-verified'):bad.append(sc+':missing-resetblocked')
 events=[x[3:] for x in rowof('internal-shutdown-success')['events'] if x.startswith('EV ')]
 order=['vfs-close-data-before','vfs-close-data-ok','alias-seal-data-before','alias-seal-data-ok','r149-shutdown-seal-writeblocked-systemread-verified']
 pos=[]
 for tag in order:
  try:pos.append(events.index(tag))
  except ValueError:pos.append(-1)
 if min(pos)<0 or pos!=sorted(pos):bad.append('shutdown-order-invalid')
 if out is not None:write_json(out/'scenario-validation.json',{'bad':bad,'scenario_count':len(rows)})
 return bad

CANONICAL_POSIX='/mnt/d/Desktop/Git/ios-samsung-i9100/_relay/rounds/R150/check-output/hfschain-r150-probe2'
CANONICAL_VERIFY_PARTS=('..','_relay','rounds','R150','check-output','hfschain-r150-probe2')
FIXTURE_VERIFY_PREFIX=('..','_relay','rounds','R151','verify-fixtures')
FIXED_RECEIPTS={
 'hfs-chain-report.json':'16fe7812c9b12e766ee8bb53f1a28854c3b063ed61d563b9f24ce668845526c4',
 'input-tree-manifest.json':'477a70a32c4cb8786a7490459a3e91d26d1b1859b5f1438d2f2c3ab02b9e45c6',
 'input-tree-readback-manifest.json':'477a70a32c4cb8786a7490459a3e91d26d1b1859b5f1438d2f2c3ab02b9e45c6',
 'compile-records.json':'230643f7313150c0fb8cc224e04d98dd5ad8dde0fe9b052eabdbd13e7218a4d6',
 'link-record.json':'5459c2e4722bd357dccb0e477077a367f565656a4f50185a605f98dab7ca4932',
 'dependency-closure.json':'f9322d35729fcfe3d7792d4d711d0f3eb3e0e82f91a36caf1bb516edc8feb751',
 'scenario-results.json':'53ab790ecd4eb4f92a1dcc697f1132ac53eb35e2c76a58e0dfdb06cc7463e366',
 'scenario-validation.json':'61172c270d10fd7f84bb78483ed9db808e2b3b9d01e9eaa6e6dec8db4c47ba44',
 'actual-vfs-model.c':'82afc6bce014efacc9d9217add6860af018155a5877c68c11360a60802a453ba',
 'hfschain-tests':'0deb4e0a3b38c30e1a8db41385fd930fa92a3bf0e9e9e7de8774878c4c6871cf',
 'hfs-integration.patch':'b978f7e8c77dc52ff3b86a298eea6b915ca694d5a9f2e03eca781c431cd9df34',
 'live-hfs-source-readback.json':'cb6d5ca6a2f08c0ac14cb8c2de325f7631610a28c622139821d00bce16b250d6',
 'link.stdout':'e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855',
 'link.stderr':'e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855'}

def load_json_strict(path):
 def unique(pairs):
  out={}
  for k,v in pairs:
   if k in out:raise ValueError('duplicate JSON key '+str(k)+' in '+str(path))
   out[k]=v
  return out
 try:return json.loads(Path(path).read_text(encoding='utf-8'),object_pairs_hook=unique)
 except ValueError as e:fail('strict JSON rejected: '+str(e))

def artifact_path(out,value,what):
 s=str(value)
 if s.startswith(CANONICAL_POSIX):s=str(out)+s[len(CANONICAL_POSIX):]
 elif s.startswith('/mnt/d/Desktop/Git/ios-samsung-i9100/'):
  fail(what+' absolute path outside canonical artifact root')
 p=Path(s)
 if not p.is_absolute():p=out/p
 try:rp=p.resolve(strict=True)
 except (FileNotFoundError,RuntimeError,OSError):fail(what+' missing or unresolvable: '+str(value))
 root=out.resolve()
 if rp!=root and root not in rp.parents:fail(what+' escaped artifact root: '+str(value))
 if rp.is_symlink():fail(what+' symlink rejected: '+str(value))
 return rp

def rebase_token(out,token,what):
 if not token or token.isspace():fail(what+' empty token')
 if not token.startswith(CANONICAL_POSIX):fail(what+' token outside canonical root: '+token)
 return artifact_path(out,token,what)

def valid_verify_root(arg):
 rel=Path(arg)
 if rel.is_absolute():fail('verify outroot must be project-relative')
 parts=rel.parts
 ok=parts==CANONICAL_VERIFY_PARTS or (len(parts)==6 and parts[:5]==FIXTURE_VERIFY_PREFIX)
 if not ok:fail('verify outroot must be canonical R150 or ../_relay/rounds/R151/verify-fixtures/<name>')
 if any(x in ('','.','..') for x in parts[1:]):fail('verify outroot component invalid')
 probe=Path.cwd()
 for part in rel.parts:
  probe=probe/part
  if probe.is_symlink():fail('verify outroot symlink component rejected')
 out=(Path.cwd()/rel).resolve()
 project=ROOT.resolve()
 if project!=out and project not in out.parents:fail('verify outroot escaped project')
 if not out.exists() or not out.is_dir() or out.is_symlink():fail('verify outroot missing/not real directory')
 return out

def valid_outroot(arg,must_exist):
 if must_exist:return valid_verify_root(arg)
 rel=Path(arg)
 if rel.is_absolute() or len(rel.parts)!=6 or rel.parts[:5]!=('..','_relay','rounds','R151','check-output'):
  fail('builder outroot must be ../_relay/rounds/R151/check-output/<unique>')
 rd=(Path.cwd()/'../_relay/rounds/R151').resolve();exp=(ROOT/'_relay/rounds/R151').resolve()
 if rd!=exp or not rd.is_dir() or rd.is_symlink():fail('round realpath mismatch')
 od=rd/'check-output'
 if od.exists() and (od.is_symlink() or not od.is_dir()):fail('check-output not real directory')
 out=(Path.cwd()/rel).resolve()
 if out.parent!=od.resolve():fail('outroot parent mismatch')
 if out.exists():fail('outroot existence mismatch')
 return out

def verify_only(out):
 out=out.resolve()
 if any(x.is_symlink() for x in out.rglob('*')):fail('artifact tree symlink rejected')
 # Fixed canonical receipts are checked before parsing. This prevents a
 # source+manifest rewrite from self-approving a different input closure.
 for rel,want in FIXED_RECEIPTS.items():
  p=out/rel
  if not p.is_file() or sha(p)!=want:fail('fixed receipt missing/sha mismatch '+rel)
 expected_top=set(FIXED_RECEIPTS)|{'build','compile-logs','hfs-copy','input-tree','scenario-logs'}
 actual_top={x.name for x in out.iterdir()}
 if actual_top!=expected_top:fail('top-level artifact set mismatch')
 rep=load_json_strict(out/'hfs-chain-report.json')
 man=load_json_strict(out/'input-tree-manifest.json')
 rb=load_json_strict(out/'input-tree-readback-manifest.json')
 recs=load_json_strict(out/'compile-records.json')
 link=load_json_strict(out/'link-record.json')
 depclosure=load_json_strict(out/'dependency-closure.json')
 rows=load_json_strict(out/'scenario-results.json')
 scenario_validation=load_json_strict(out/'scenario-validation.json')
 live_hfs=load_json_strict(out/'live-hfs-source-readback.json')
 if rep.get('round')!='R150' or rep.get('result')!='HFS-CHAIN-CHECK-PASS':fail('canonical report identity invalid')
 if rep.get('compile_count')!=39 or rep.get('scenario_count')!=20:fail('canonical report counts invalid')
 if rep.get('outroot')!=CANONICAL_POSIX:fail('canonical report outroot identity mismatch')
 if rep.get('input_files')!=len(man):fail('canonical report input file count mismatch')
 if scenario_validation!={'bad':[],'scenario_count':20}:fail('scenario validation receipt not exact')
 if man!=rb:fail('input manifest/readback mismatch')
 inp=(out/'input-tree').resolve()
 actual={str(x.relative_to(inp)):{'bytes':x.stat().st_size,'sha256':sha(x)} for x in sorted(inp.rglob('*')) if x.is_file()}
 if actual!=man:fail('input tree drift or incomplete manifest')
 if not man or any(not v.get('sha256') or v.get('bytes') is None for v in man.values()):fail('empty or malformed input manifest')
 # Freeze the reviewed build-time candidate identities explicitly. The R151
 # verifier is a later verification revision and never claims to have produced
 # these objects.
 frozen={'xnu-S2I9100/port-tests/i9100_emmc_hfs_chain_model.h':'5ad547b529a3278de949445733ff3c80662fcc46190f957b78f43a7221831906',
  'xnu-S2I9100/port-tests/i9100_emmc_hfs_chain_test.cpp':'9aa24e64307168b0301004339cb01479a36a3ab7dd27ebc9abec09745e8fbd86',
  'xnu-S2I9100/port-tests/check_i9100_emmc_hfs_chain.py':'646913f1ec6f65d95ecf135aa80423eeeab546493080b53579dcb2791b1e424c',
  '_relay/rounds/R150/stage/worker-observer-wrapper.cpp':'fd72a7478abce8d295e754500221bbdb79b77edae0cba01074d814b9202698c7'}
 for k,h in frozen.items():
  if man.get(k,{}).get('sha256')!=h:fail('frozen input identity mismatch '+k)
 if rep.get('live_candidate_hashes',{}).get('candidate_checker_sha256')!=frozen['xnu-S2I9100/port-tests/check_i9100_emmc_hfs_chain.py']:fail('producer checker identity mismatch')
 expected_live={'candidate_checker_sha256':frozen['xnu-S2I9100/port-tests/check_i9100_emmc_hfs_chain.py'],'candidate_model_sha256':frozen['xnu-S2I9100/port-tests/i9100_emmc_hfs_chain_model.h'],'candidate_test_sha256':frozen['xnu-S2I9100/port-tests/i9100_emmc_hfs_chain_test.cpp'],'input_checker_sha256':frozen['xnu-S2I9100/port-tests/check_i9100_emmc_hfs_chain.py'],'input_model_sha256':frozen['xnu-S2I9100/port-tests/i9100_emmc_hfs_chain_model.h'],'input_test_sha256':frozen['xnu-S2I9100/port-tests/i9100_emmc_hfs_chain_test.cpp']}
 if rep.get('live_candidate_hashes')!=expected_live:fail('live candidate/input identity mismatch')
 cs='i9100_emmc.c i9100_emmc_layout.c i9100_emmc_writer.c i9100_emmc_host.c i9100_emmc_boot_contract.c i9100_emmc_clock.c i9100_gpio_broker.c i9100_clock_gates.c i9100_irq_registry.c i9100_peripheral_board.c i9100_irq_cascade.c i9100_i2c_samsung.c i9100_uart_bluetooth.c i9100_sdio.c i9100_bluetooth_h4.c i9100_bcm_f2.c i9100_emmc_idmac.c i9100_dma_guard.c'.split()
 cpps='i9100_camera_mmio.cpp IOS6I9100EMMCBlockDriver.cpp i9100_emmc_alias.cpp i9100_emmc_publication.cpp i9100_gpio2_shared.cpp i9100_emmc_clock_native.cpp'.split()
 expected_link=[x+'.o' for x in cs]+['fixture.o','i9100_emmc_native.cpp.o','i9100_emmc_worker.cpp.o']+[x+'.o' for x in cpps[:1]]+['IOS6I9100EMMCStorage.cpp.o','IOS6I9100EMMCRaw.cpp.o']+[x+'.o' for x in cpps[1:]]+['dma.o','boot.o','pe.o','parent-native.o','bsd-fixture.o','bsdclient.o','rootfind.o','matching.o','hfschain-test.o','vfs-model.o']
 if len(recs)!=39 or sorted(x['role'] for x in recs)!=sorted(expected_link) or len({x['role'] for x in recs})!=39:fail('compile role set mismatch')
 if set(depclosure)!=set(expected_link):fail('dependency closure role set mismatch')
 build=(out/'build').resolve();logs=(out/'compile-logs').resolve()
 expected_build=set();expected_logs=set();byrole={}
 def parse_dep(dep,rec):
  text=dep.read_text(encoding='utf-8')
  if ':' not in text:fail('depfile target colon missing '+rec['role'])
  rhs=text.split(':',1)[1].replace(chr(92)+chr(10),' ')
  tokens=[x.strip() for x in rhs.split() if x.strip()]
  if not tokens:fail('depfile empty '+rec['role'])
  seen={}
  for token in tokens:
   rp=rebase_token(out,token,'dependency '+rec['role'])
   if rp!=out/'actual-vfs-model.c' and inp not in rp.parents and (out/'hfs-copy').resolve() not in rp.parents:
    fail('dependency root outside input/hfs/generated closure '+rec['role'])
   seen[str(rp)]={'bytes':rp.stat().st_size,'sha256':sha(rp)}
  return tokens,seen
 for rec in recs:
  role=rec.get('role','')
  if not role or '/' in role or chr(92) in role or not role.endswith('.o'):fail('bad compile role')
  byrole[role]=rec
  if rec.get('rc')!=0:fail('compile rc nonzero '+role)
  obj=artifact_path(out,rec.get('object'),'object '+role);dep=artifact_path(out,rec.get('depfile'),'depfile '+role)
  if obj.parent!=build or obj.name!=role:fail('object path/role mismatch '+role)
  if dep.parent!=build or dep.name!=role[:-2]+'.d':fail('depfile path/role mismatch '+role)
  if sha(obj)!=rec.get('object_sha256') or obj.stat().st_size!=rec.get('object_bytes'):fail('object hash/bytes mismatch '+role)
  ob=obj.read_bytes()
  if not (ob[:4]==bytes([0x7f,69,76,70]) and ob[4]==2 and ob[5]==1 and ob[6]==1 and ob[16:18]==bytes([1,0]) and ob[18:20]==bytes([0x3e,0])):fail('object is not x86_64 host relocatable ELF '+role)
  if sha(dep)!=rec.get('depfile_sha256'):fail('depfile hash mismatch '+role)
  expected_build.add(obj.name);expected_build.add(dep.name)
  stdout=logs/(role+'.stdout');stderr=logs/(role+'.stderr')
  if not stdout.is_file() or not stderr.is_file():fail('compile rawlog missing '+role)
  if sha(stdout)!=rec.get('stdout_sha256') or sha(stderr)!=rec.get('stderr_sha256'):fail('compile rawlog hash mismatch '+role)
  if stdout.stat().st_size!=0:fail('compile stdout bytes nonzero '+role)
  if stderr.stat().st_size!=rec.get('stderr_bytes'):fail('compile stderr bytes mismatch '+role)
  expected_logs.add(stdout.name);expected_logs.add(stderr.name)
  argv=rec.get('argv')
  if not isinstance(argv,list) or len(argv)<8:fail('compile argv malformed '+role)
  if argv[0] not in ('/usr/bin/clang','/usr/bin/clang++'):fail('compiler identity mismatch '+role)
  for flag in ('-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-MMD'):
   if argv.count(flag)!=1:fail('compile flag missing/dup '+role+' '+flag)
  if rec.get('cwd')!=CANONICAL_POSIX+'/build':fail('compile cwd mismatch '+role)
  if '-c' not in argv or '-o' not in argv:fail('compile argv missing c/o '+role)
  ci=argv.index('-c');oi=argv.index('-o')
  if ci+2!=oi or oi+1>=len(argv):fail('compile argv ordering invalid '+role)
  src=artifact_path(out,argv[ci+1],'source '+role);outobj=artifact_path(out,argv[oi+1],'output '+role)
  if outobj!=obj or str(src)!=str(artifact_path(out,rec.get('source'),'recorded source '+role)):fail('compile source/output binding mismatch '+role)
  for a in argv:
   if a.startswith('-I'+CANONICAL_POSIX):artifact_path(out,a[2:],'include '+role)
   elif a.startswith(CANONICAL_POSIX):artifact_path(out,a,'argv path '+role)
   elif a.startswith('-I'):fail('include outside canonical root '+role)
  if role=='vfs-model.o':
   if src!=(out/'actual-vfs-model.c').resolve():fail('vfs source is not generated model')
   if argv[1]!='-std=c99':fail('vfs dialect mismatch')
  else:
   if inp not in src.parents:fail('compile source outside input tree '+role)
   rel=str(src.relative_to(inp))
   if rel not in man or man[rel]['sha256']!=sha(src):fail('compile source not in closed input map '+role)
  tokens,deps=parse_dep(dep,rec)
  if len(tokens)!=rec.get('dependency_count_raw') or len(deps)!=rec.get('dependency_count_unique'):fail('dependency count mismatch '+role)
  recorded={str(artifact_path(out,k,'recorded dependency '+role)):v for k,v in rec.get('dependencies',{}).items()}
  if recorded!=deps:fail('raw dep closure mismatch '+role)
  if str(src) not in deps:fail('compiled source missing from raw .d '+role)
  clo=depclosure.get(role)
  if not clo or clo.get('raw')!=len(tokens) or clo.get('unique')!=len(deps) or clo.get('depfile_sha256')!=sha(dep):fail('dependency closure summary mismatch '+role)
 actual_build={str(x.relative_to(build)) for x in build.rglob('*') if x.is_file()}
 actual_logs={str(x.relative_to(logs)) for x in logs.rglob('*') if x.is_file()}
 if actual_build!=expected_build or actual_logs!=expected_logs:fail('build/log exact file set mismatch')
 # Ordered link closure: object names, argv positions, flags, wraps and binary
 # are all rebound to the same artifact root. A length-only 39-entry list or
 # UNBOUND placeholder is rejected here.
 if link.get('input_objects')!=expected_link:fail('link input order mismatch')
 wraps=['i9100_camera_mmio_read','i9100_camera_mmio_write','i9100_emmc_native_close','i9100_peripheral_parent_release','i9100_peripheral_native_hold_put','i9100_emmc_alias_devices','i9100_emmc_alias_seal_data','i9100_usbcdc_set_root_state','IOSleep']
 expected_argv=['/usr/bin/clang++','-std=c++14','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie']+sum([['-Wl,--wrap='+x] for x in wraps],[])+[str(build/x) for x in expected_link]+['-o',str(out/'hfschain-tests')]
 rebased_argv=[(str(out)+x[len(CANONICAL_POSIX):]) if isinstance(x,str) and x.startswith(CANONICAL_POSIX) else x for x in link.get('argv',[])]
 if rebased_argv!=expected_argv:fail('link argv/ordered inputs mismatch')
 if link.get('cwd')!=CANONICAL_POSIX+'/build':fail('link cwd mismatch')
 if link.get('rc')!=0:fail('link rc nonzero')
 for name in expected_link:
  if sha(build/name)!=byrole[name]['object_sha256']:fail('link input object sha mismatch '+name)
 for f,key in [('link.stdout','stdout_sha256'),('link.stderr','stderr_sha256')]:
  p=out/f
  if not p.is_file() or sha(p)!=link.get(key):fail('link rawlog hash mismatch '+f)
  if p.stat().st_size!=0:fail('link rawlog bytes nonzero '+f)
 binary=out/'hfschain-tests';bb=binary.read_bytes()
 if artifact_path(out,link.get('binary'),'linked binary')!=binary:fail('link binary path mismatch')
 if sha(binary)!=link.get('binary_sha256') or binary.stat().st_size!=link.get('binary_bytes'):fail('binary hash/bytes mismatch')
 if link.get('binary_sha256')!=rep.get('link',{}).get('binary_sha256'):fail('report/link binary sha mismatch')
 if not (bb[:4]==bytes([0x7f,69,76,70]) and bb[4]==2 and bb[5]==1 and bb[6]==1 and bb[18:20]==bytes([0x3e,0])):fail('binary is not x86_64 host ELF')
 if bb.startswith(bytes([0xfe,0xed,0xfa])) or bb.startswith(bytes([0xcf,0xfa,0xed,0xfe])):fail('Mach-O kernel binary rejected')
 if b'__lsan_do_recoverable_leak_check' not in bb:fail('binary LSan runtime symbol missing')
 # HFS source/patch/company closure and generated production extraction.
 hfsev=rep.get('hfs_patch',{})
 if hfsev.get('patch_sha256')!=sha(out/'hfs-integration.patch'):fail('HFS patch identity mismatch')
 for key in ('copy_patch_check','copy_patch_apply'):
  rec=hfsev.get(key,{})
  if rec.get('rc')!=0 or rec.get('cwd')!=CANONICAL_POSIX:fail('HFS patch log identity/cwd mismatch '+key)
  if hashlib.sha256(rec.get('stdout','').encode()).hexdigest()!=rec.get('stdout_sha256') or hashlib.sha256(rec.get('stderr','').encode()).hexdigest()!=rec.get('stderr_sha256'):fail('HFS patch rawlog hash mismatch '+key)
 hroot=(out/'hfs-copy').resolve();hfiles=hfsev.get('files',{})
 actual_h={str(x.relative_to(hroot)) for x in hroot.rglob('*') if x.is_file()}
 if actual_h!=set(hfiles):fail('hfs-copy exact file set mismatch')
 for name,info in hfiles.items():
  p=hroot/name
  want=info.get('after_sha256',info.get('before_sha256'))
  if sha(p)!=want:fail('hfs-copy file hash mismatch '+name)
  key='xnu-S2I9100/'+name
  if key not in man or man[key]['sha256']!=info.get('before_sha256') or man[key]['bytes']!=info.get('bytes'):fail('hfs source before identity not closed in input manifest '+name)
  if 'after_sha256' not in info and p.stat().st_size!=info.get('bytes'):fail('unpatched hfs companion bytes mismatch '+name)
  if live_hfs.get(name)!=info.get('before_sha256'):fail('live HFS source readback mismatch '+name)
 gen=rep.get('generated_model',{})
 model=artifact_path(out,gen.get('path'),'generated model')
 if model!=(out/'actual-vfs-model.c').resolve():fail('generated model path mismatch')
 if sha(model)!=gen.get('sha256') or model.stat().st_size!=gen.get('bytes'):fail('generated model hash/bytes mismatch')
 vfs_text=(hroot/'bsd/vfs/vfs_syscalls.c').read_text(encoding='utf-8')
 vfs=function(vfs_text,'static int\nmount_common(')
 kpi=function((inp/'xnu-S2I9100/bsd/vfs/kpi_vfs.c').read_text(encoding='utf-8'),'int \nVFS_MOUNT(')
 hfs_text=(hroot/'bsd/hfs/hfs_vfsops.c').read_text(encoding='utf-8');start=hfs_text.index('int\nhfs_mount(');cut=hfs_text.index('\tcmdflags =',start)
 prologue=hfs_text[start:cut]
 if hashlib.sha256(vfs.encode()).hexdigest()!=gen.get('mount_common_sha256'):fail('reextracted mount_common hash mismatch')
 if hashlib.sha256(kpi.encode()).hexdigest()!=gen.get('vfs_mount_sha256'):fail('reextracted VFS_MOUNT hash mismatch')
 if hashlib.sha256(prologue.encode()).hexdigest()!=gen.get('hfs_prologue_sha256'):fail('reextracted HFS prologue hash mismatch')
 checker_src=(inp/'xnu-S2I9100/port-tests/check_i9100_emmc_hfs_chain.py').read_text(encoding='utf-8')
 marker="WRAPPER=r'''";wa=checker_src.index(marker)+len(marker);wb=checker_src.index("'''",wa);build_wrapper=checker_src[wa:wb]
 if len(build_wrapper)!=4682 or hashlib.sha256(build_wrapper.encode()).hexdigest()!='b365f917d14a68ed62fb3cb6c7f3cbb327ec8966424ebc618ea90d06aab508d6':fail('frozen builder WRAPPER identity mismatch')
 expected_text=('#include "i9100_emmc_hfs_chain_model.h"\n#include "i9100_hfs_mount_common.inc"\n'+kpi+'\n'+
  prologue+' (void)p;(void)hfsmp;(void)cmdflags;return model_hfs_disk_mount(mp,devvp,&args);\n}\n'+
  vfs+'\n#include "i9100_hfs_data_boot.inc"\n#include "i9100_hfs_shutdown.inc"\n'+build_wrapper)
 if expected_text.encode()!=model.read_bytes():fail('generated source composition mismatch')
 if gen.get('functions')!=['mount_common','VFS_MOUNT','hfs_mount argument prologue']:fail('generated function evidence mismatch')
 if gen.get('post_prologue_boundary')!='model_hfs_disk_mount only; no journal replay/full hfs_mount claim':fail('generated boundary mismatch')
 # Scenario rows and raw files are byte-bound before semantic validation.
 logdir=(out/'scenario-logs').resolve()
 expected_logs=set()
 for row in rows:
  sc=row.get('scenario','')
  for suffix in ('stdout','stderr','events.txt'):
   p=logdir/(sc+'.'+suffix);expected_logs.add(p.name)
   if not p.is_file():fail('scenario rawlog missing '+sc+'.'+suffix)
  so=(logdir/(sc+'.stdout')).read_bytes();se=(logdir/(sc+'.stderr')).read_bytes();evb=(logdir/(sc+'.events.txt')).read_bytes()
  if so.decode(errors='replace')!=row.get('stdout') or se.decode(errors='replace')!=row.get('stderr'):fail('scenario rawlog content mismatch '+sc)
  if hashlib.sha256(so).hexdigest()!=row.get('stdout_sha256') or hashlib.sha256(se).hexdigest()!=row.get('stderr_sha256'):fail('scenario rawlog sha mismatch '+sc)
  if hashlib.sha256(evb).hexdigest()!=row.get('events_sha256') or evb.decode(errors='replace').splitlines()!=row.get('events'):fail('scenario event bytes/rows mismatch '+sc)
 if {str(x.relative_to(logdir)) for x in logdir.rglob('*') if x.is_file()}!=expected_logs:fail('scenario log exact file set mismatch')
 bad=validate_rows(rows,None,binary)
 if bad:fail('scenario semantic validation failed: '+', '.join(bad))
 print('HFS-CHAIN-VERIFY-PASS')
 print('verified_scenarios',len(rows),'compile_tus',len(recs),'binary',link['binary_sha256'])
 print('canonical_builder_checker','646913f1ec6f65d95ecf135aa80423eeeab546493080b53579dcb2791b1e424c','verifier_revision','R151')
 return 0

def builder_preflight_failclosed():
 # R151 is a verification revision. Before any mkdir/copy/compiler, prove the
 # complete live input trees against the fixed R150 input-map profile. Because
 # the live checker/json are intentionally the newer verification revision,
 # production building necessarily fails closed here rather than resealing or
 # emitting a confusing new object set in a zero-new-compile round.
 cman=ROOT/'_relay/rounds/R150/check-output/hfschain-r150-probe2/input-tree-manifest.json'
 if sha(cman)!=FIXED_RECEIPTS['input-tree-manifest.json']:fail('fixed input-map profile receipt mismatch')
 man=load_json_strict(cman)
 pairs=[(ROOT/'_relay/rounds/R150/stage','_relay/rounds/R150/stage'),(ROOT/'_relay/rounds/R150/dma-native-sdk','_relay/rounds/R150/dma-native-sdk'),
  (XNU/'port-tests','xnu-S2I9100/port-tests'),(XNU/'iokit','xnu-S2I9100/iokit'),(XNU/'bsd/hfs','xnu-S2I9100/bsd/hfs'),
  (XNU/'bsd/vfs','xnu-S2I9100/bsd/vfs'),(XNU/'bsd/kern','xnu-S2I9100/bsd/kern'),(XNU/'pexpert/arm','xnu-S2I9100/pexpert/arm')]
 mism=[]
 for base,prefix in pairs:
  if not base.is_dir() or base.is_symlink():mism.append(prefix+':root-missing')
  actual={prefix+'/'+str(x.relative_to(base)):{'bytes':x.stat().st_size,'sha256':sha(x)} for x in sorted(base.rglob('*')) if x.is_file()} if base.is_dir() else {}
  expected={k:v for k,v in man.items() if (k==prefix or k.startswith(prefix+'/')) and not k.endswith('i9100_emmc_rootchain_test_r149.inc')}
  if actual!=expected:
   missing=sorted(set(expected)-set(actual))[:3];extra=sorted(set(actual)-set(expected))[:3]
   changed=sorted(k for k in set(actual)&set(expected) if actual[k]!=expected[k])[:5]
   mism.append(prefix+':missing'+str(missing)+':extra'+str(extra)+':changed'+str(changed))
 if mism:fail('builder input preflight failed before write '+ ';'.join(mism))
 fail('builder disabled in R151 verification revision; no new host compile permitted')

def main():
 ap=argparse.ArgumentParser();ap.add_argument('--outroot',required=True);ap.add_argument('--verify',action='store_true');a=ap.parse_args()
 try:out=valid_outroot(a.outroot,a.verify)
 except Exception as e:print('HFS-CHAIN-CHECK-FAIL '+str(e),file=sys.stderr);return 2
 if a.verify:return verify_only(out)
 builder_preflight_failclosed()
 out.mkdir()
 inp,manifest=copy_inputs(out)
 hfs,hfs_evidence=prepare_hfs(out,inp)
 model,model_evidence=generate_model(out,hfs,inp)
 records,link=compile_chain(out,inp,model)
 rows=run_scenarios(out,link['binary'])
 after_manifest=input_manifest(inp)
 if after_manifest!=manifest:fail('input-tree changed during build/run')
 write_json(out/'input-tree-readback-manifest.json',after_manifest)
 live_sources={}
 for name,info in hfs_evidence['files'].items():
  live=XNU/name
  live_sources[name]=sha(live)
  if live_sources[name]!=info['before_sha256']:fail('live HFS source/companion modified '+name)
 write_json(out/'live-hfs-source-readback.json',live_sources)
 live_checks={
  'candidate_model_sha256':sha(XNU/'port-tests/i9100_emmc_hfs_chain_model.h'),
  'candidate_test_sha256':sha(XNU/'port-tests/i9100_emmc_hfs_chain_test.cpp'),
  'candidate_checker_sha256':sha(XNU/'port-tests/check_i9100_emmc_hfs_chain.py'),
  'input_model_sha256':sha(inp/'xnu-S2I9100/port-tests/i9100_emmc_hfs_chain_model.h'),
  'input_test_sha256':sha(inp/'xnu-S2I9100/port-tests/i9100_emmc_hfs_chain_test.cpp'),
  'input_checker_sha256':sha(inp/'xnu-S2I9100/port-tests/check_i9100_emmc_hfs_chain.py')}
 if live_checks['candidate_model_sha256']!=live_checks['input_model_sha256'] or live_checks['candidate_test_sha256']!=live_checks['input_test_sha256'] or live_checks['candidate_checker_sha256']!=live_checks['input_checker_sha256']:
  fail('candidate/input-tree byte mismatch')
 report={'result':'HFS-CHAIN-CHECK-PASS','round':'R150','outroot':str(out),'input_files':len(manifest),
  'hfs_patch':hfs_evidence,'generated_model':model_evidence,'compile_count':len(records),'link':link,
  'scenario_count':len(rows),'scenarios':SCENARIOS,'live_candidate_hashes':live_checks,
  'boundary':{'host_only':True,'arm_objects':0,'kernel_link':False,'qemu':False,'hardware':False,'persistence':False,
   'post_hfs_prologue':'model_hfs_disk_mount disk facet only','journal_replay':False,'full_hfs_mount':False,
   'stale_generation':'invalidate/ticket and minor-identity drift verified; full media regeneration unsupported in one-process host chain'},
  'exact_numbering':'alias numbers/minors/tickets are read from production IOMediaBSDClient resource pair in every internal scenario'}
 write_json(out/'hfs-chain-report.json',report)
 print('HFS-CHAIN-CHECK-PASS')
 print('scenarios',len(rows),'compile_tus',len(records),'binary',link['binary_sha256'])
 return 0
if __name__=='__main__':
 try:raise SystemExit(main())
 except Exception as e:
  print('HFS-CHAIN-CHECK-FAIL',str(e),file=sys.stderr);raise SystemExit(1)
