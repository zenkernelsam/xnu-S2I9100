#!/usr/bin/env python3
"""R148 independent validator for the real ARM compile + frozen comparison-link closure."""
import argparse,hashlib,json,os,re,shlex,struct,sys
from pathlib import Path
ROOT=Path('/root/i9100d');REPO=ROOT/'xnu-S2I9100';ROUND=ROOT/'_relay/rounds/R148'
BASE=REPO/'out/audio-client-link-20261126-040619-402851';MNT='/mnt/d/Desktop/Git/ios-samsung-i9100'
UNITS=['i9100_peripheral_native.cpp','i9100_emmc_boot.cpp','AppleARMPE.cpp','IOS7I9100SDMMC.cpp','IOMediaBSDClient.cpp','IOKitBSDInit.cpp','vfs_syscalls.c','hfs_vfsops.c','bsd_init.c','kern_shutdown.c','i9100_usbcdc.c']
PATCHES=['i9100_gpio2_shared_adapters.patch','i9100_gpio2_single_owner.patch','i9100_gpio2_parent_borrow.patch','i9100_gpio2_parent_bootstrap.patch','i9100_emmc_parent_borrow.patch','i9100_emmc_pe_composition.patch','i9100_emmc_storage_integration.patch','i9100_hfs_boot_integration.patch']
HFS_SOURCES={'bsd/vfs/vfs_syscalls.c','bsd/hfs/hfs_vfsops.c','bsd/kern/bsd_init.c','bsd/kern/kern_shutdown.c','pexpert/arm/i9100_usbcdc.c'}
HFS_COMPANIONS={'bsd/hfs/i9100_hfs_kernel_args.h','bsd/hfs/i9100_hfs_kernel_copy.inc','bsd/vfs/i9100_hfs_mount_common.inc','bsd/vfs/i9100_hfs_data_boot.inc','bsd/kern/i9100_hfs_shutdown.inc'}
MODULE_COMPANIONS=set(HFS_COMPANIONS)|{'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_emmc_boot.h'}
EXPECTED_OBJECT_SYMBOLS={
'i9100_peripheral_native.cpp':{'_i9100_peripheral_native_create','_i9100_peripheral_native_hold_get','_i9100_gpio_view_native_export'},
'i9100_emmc_boot.cpp':{'__Z28ios6i9100_register_emmc_bootP9IOService','__Z30ios6i9100_publish_emmc_storageiP9IOServiceP17i9100_emmc_nativePP16IOS6I9100EMMCRaw','_i9100_emmc_native_open'},
'AppleARMPE.cpp':{'__ZN10AppleARMPE5startEP9IOService','__Z28ios6i9100_register_emmc_bootP9IOService'},
'IOS7I9100SDMMC.cpp':{'__ZN14IOS7I9100SDMMC5startEP9IOService','__ZN14IOS7I9100SDMMC16doAsyncReadWriteEP18IOMemoryDescriptoryyP19IOStorageAttributesP19IOStorageCompletion'},
'IOMediaBSDClient.cpp':{'__ZN16IOMediaBSDClient11createNodesEP7IOMedia','__Z23i9100_emmc_alias_commitP7IOMediay'},
'IOKitBSDInit.cpp':{'_IOFindBSDRoot','__Z26i9100_emmc_alias_copy_rootv','_i9100_usbcdc_set_root_state'},
'vfs_syscalls.c':{'_i9100_hfs_kernel_request_validate','_i9100_hfs_kernel_mount_args','_i9100_hfs_data_bootstrap','_i9100_hfs_data_shutdown','_i9100_hfs_root_required'},
'hfs_vfsops.c':{'_i9100_hfs_kernel_mount_args'},
'bsd_init.c':{'_i9100_hfs_data_bootstrap'},
'kern_shutdown.c':{'_i9100_hfs_data_shutdown','_i9100_hfs_shutdown_prepare','_i9100_hfs_root_required'},
'i9100_usbcdc.c':{'_i9100_usbcdc_set_root_state'}}
EXPECTED_KERNEL_SYMBOLS={'_i9100_hfs_kernel_request_validate','_i9100_hfs_kernel_mount_args','_i9100_hfs_data_bootstrap','_i9100_hfs_data_shutdown','_i9100_hfs_root_required'}
STAGE_INPUTS={
'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_peripheral_native.cpp','iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_emmc_boot.cpp','iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/AppleARMPE.cpp','iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/IOS7I9100SDMMC.cpp','iokit/Kernel/Storage/IOMediaBSDClient.cpp','iokit/bsddev/IOKitBSDInit.cpp','bsd/vfs/vfs_syscalls.c','bsd/hfs/hfs_vfsops.c','bsd/kern/bsd_init.c','bsd/kern/kern_shutdown.c','pexpert/arm/i9100_usbcdc.c',
'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_emmc_boot.h','bsd/hfs/i9100_hfs_kernel_args.h','bsd/hfs/i9100_hfs_kernel_copy.inc','bsd/vfs/i9100_hfs_mount_common.inc','bsd/vfs/i9100_hfs_data_boot.inc','bsd/kern/i9100_hfs_shutdown.inc'}
CONTROL_INPUTS={'compile_commands','link_flags','baseline_filelist','baseline_manifest','baseline_final_snapshot','baseline_aux_snapshot','hfs_metadata'}
BASE_SHA='085fc9cab63b36119bbd876e854f3a6d0e2eccbf4aa98fab966d83450135c931'
class Fail(Exception):pass
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def shabytes(b):return hashlib.sha256(b).hexdigest()
def require(cond,why):
 if not cond:raise Fail(why)
def no_dupes(pairs):
 out={}
 for k,v in pairs:
  if k in out:raise Fail('duplicate-json-key:'+str(k))
  out[k]=v
 return out
def load(p):
 try:return json.loads(Path(p).read_text(),object_pairs_hook=no_dupes)
 except Fail:raise
 except Exception as e:raise Fail('json-invalid:'+str(p)+':'+str(e))
def pp(x):
 s=str(x)
 if s.startswith(MNT):return Path('/root/i9100d'+s[len(MNT):])
 return Path(s)
def mntify(p):
 s=str(p)
 return MNT+s[len('/root/i9100d'):] if s.startswith('/root/i9100d') else s
def parse_deps(dpath):
 raw=Path(dpath).read_text(errors='replace');bs=chr(92)
 if ':' not in raw:return []
 body=raw.split(':',1)[1].replace(bs+'\n',' ')
 return [x.strip() for x in body.split() if x.strip() and x.strip()!=bs]
def canonical_project(token,cwd):
 t=str(token).replace(chr(92)+' ',' ');p=Path(t)
 if not p.is_absolute():p=Path(cwd)/p
 s=os.path.normpath(str(p))
 if s.startswith(MNT):s='/root/i9100d'+s[len(MNT):]
 s=os.path.normpath(os.path.realpath(s))
 if s.startswith(MNT):s='/root/i9100d'+s[len(MNT):]
 if not (s=='/root/i9100d' or s.startswith('/root/i9100d/')):raise Fail('dependency-outside-project:'+str(token)+'->'+s)
 q=Path(s)
 if not q.is_file():raise Fail('dependency-missing:'+str(token)+'->'+s)
 return q.relative_to(ROOT).as_posix(),q
def independent_deps(dpath,cwd):
 out={};aliases={}
 for token in parse_deps(dpath):
  rel,q=canonical_project(token,cwd)
  if rel in out:aliases.setdefault(rel,[]).append({'raw':token,'resolved':str(q),'error':None})
  else:out[rel]={'sha256':sha(q),'bytes':q.stat().st_size,'path':str(q)}
 return out,aliases
def canonical_dir(value,cwd,must_exist=True):
 t=str(value) or '.';p=Path(t)
 if not p.is_absolute():p=Path(cwd)/p
 s=os.path.normpath(str(p))
 if s.startswith(MNT):s='/root/i9100d'+s[len(MNT):]
 s=os.path.normpath(os.path.realpath(s))
 if s.startswith(MNT):s='/root/i9100d'+s[len(MNT):]
 if not (s=='/root/i9100d' or s.startswith('/root/i9100d/')):raise Fail('include-dir-outside-project:'+str(value)+'->'+s)
 q=Path(s)
 if must_exist and not q.is_dir():raise Fail('include-dir-missing:'+str(value)+'->'+s)
 if not must_exist and not q.is_dir():return (q.relative_to(ROOT).as_posix() if q!=ROOT else '.')+'#missing'
 return q.relative_to(ROOT).as_posix() if q!=ROOT else '.'
def macho(path):
 b=Path(path).read_bytes()
 if len(b)<28 or struct.unpack_from('<I',b,0)[0]!=0xfeedface:return {'macho32':False}
 magic,cputype,subtype,filetype,ncmds,sizeofcmds,flags=struct.unpack_from('<7I',b,0)
 syms=[];symoff=nsyms=stroff=0;pos=28
 for _ in range(ncmds):
  if pos+8>len(b):break
  cmd,sz=struct.unpack_from('<II',b,pos)
  if cmd==2 and sz>=24:symoff,nsyms,stroff,strsize=struct.unpack_from('<4I',b,pos+8)
  pos+=sz
 if symoff and nsyms and stroff:
  for i in range(min(nsyms,30000)):
   off=symoff+i*12
   if off+12>len(b):break
   n_strx=struct.unpack_from('<I',b,off)[0]
   if n_strx and stroff+n_strx<len(b):
    end=b.find(b'\0',stroff+n_strx,min(len(b),stroff+n_strx+512))
    if end>0:syms.append(b[stroff+n_strx:end].decode('utf-8','replace'))
 return {'macho32':True,'cputype':cputype,'cputype_arm12':cputype==12,'cpusubtype':subtype,'filetype':filetype,'ncmds':ncmds,'sizeofcmds':sizeofcmds,'flags':flags,'symbol_count':len(syms),'symbols':syms,'symbols_sha256':shabytes(('\n'.join(syms)+'\n').encode())}
def object_name(path):return re.sub(r'^(?:[0-9]{4}-)+','',Path(path).name)
def validate(ev,epath):
 require(ev.get('round')=='R148','wrong-round')
 require(ev.get('result')=='PASS','evidence-result-not-pass')
 require(not ev.get('violations'),'violations-present')
 out=pp(ev.get('outroot',''));require(out.is_dir() and str(out).startswith(str(ROUND)+'/'),'outroot-not-current-round')
 # Controls are copied into the current round and still match readonly originals.
 require(set(ev.get('control_inputs',{}))==CONTROL_INPUTS,'control-input-set-mismatch')
 for name,c in ev.get('control_inputs',{}).items():
  orig=pp(c.get('original',''));copy=pp(c.get('copy',''))
  require(str(copy).startswith(str(out)+'/'),'control-copy-outside:'+name)
  require(orig.is_file() and copy.is_file(),'control-missing:'+name)
  require(sha(orig)==c.get('sha256') and sha(copy)==c.get('copy_sha256') and sha(orig)==sha(copy),'control-sha-drift:'+name)
 # Patch order, exact rc/log SHA, and live patch identity.
 applies=ev.get('patch_apply',[]);require([x.get('patch') for x in applies]==PATCHES,'patch-order-or-count-mismatch')
 for x in applies:
  require(x.get('rc')==0,'patch-nonzero:'+x.get('patch','?'))
  pc=pp(x.get('patch_copy',''));live=REPO/'port-tests'/x['patch']
  require(pc.is_file() and live.is_file() and sha(pc)==x.get('patch_sha256') and sha(live)==sha(pc),'patch-sha-drift:'+x['patch'])
  require(pp(x.get('stdout','')).is_file() and sha(pp(x.get('stdout','')))==x.get('stdout_sha256'),'patch-stdout-sha-drift:'+x['patch'])
  require(pp(x.get('stderr','')).is_file() and sha(pp(x.get('stderr','')))==x.get('stderr_sha256'),'patch-stderr-sha-drift:'+x['patch'])
 # Exact HFS metadata closure; empty dictionaries/all(true-on-empty) are invalid.
 hm=ev.get('hfs_metadata',{})
 require(set(hm.get('sources',{}))==HFS_SOURCES,'hfs-source-set-not-exact5')
 require(set(hm.get('companions',{}))==HFS_COMPANIONS,'hfs-companion-set-not-exact5')
 require(hm.get('exact5sources') is True and hm.get('exact5companions') is True,'hfs-exactness-bool-mismatch')
 require(hm.get('patch_sha_matches') is True,'hfs-patch-sha-mismatch')
 require(len(hm.get('source_sha_matches',{}))==5 and all(hm['source_sha_matches'].values()),'hfs-source-sha-mismatch')
 require(len(hm.get('companion_sha_matches',{}))==5 and all(hm['companion_sha_matches'].values()),'hfs-companion-sha-mismatch')
 # Environment binding is explicit and internally reproducible.
 envb=ev.get('environment_binding',{})
 expenv={'SDKROOT':'/','SRCROOT':'/root/i9100d/xnu-S2I9100','OBJROOT':'/root/i9100d/xnu-S2I9100/BUILD/obj','SYMROOT':'/root/i9100d/xnu-S2I9100/BUILD/sym','DSTROOT':'/root/i9100d/xnu-S2I9100/BUILD/dst','KERNEL_CONFIG':'RELEASE','ARCH_CONFIG':'ARM','MACHINE_CONFIG':'EXYNOS4210_I9100','TARGET_CONFIGS':'RELEASE ARM EXYNOS4210_I9100','TARGET':'/root/i9100d/xnu-S2I9100/BUILD/obj/RELEASE_ARM_EXYNOS4210_I9100'}
 for k,v in expenv.items():require(envb.get(k)==v,'environment-binding-mismatch:'+k)
 require(envb.get('PATH') and shabytes(envb['PATH'].encode())==envb.get('PATH_SHA256'),'environment-path-sha-mismatch')
 # Stage before/after identity: live source remains the pre-patch input; stage holds patched bytes.
 before=ev.get('stage_inputs_before_patch',{});after=ev.get('stage_sources_after_patch',{})
 require(set(before)==STAGE_INPUTS,'stage-before-set-mismatch')
 require(set(after)==STAGE_INPUTS,'stage-after-set-mismatch')
 for rel,rec in before.items():
  live=REPO/rel;st=pp(rec.get('stage',''))
  require(live.is_file() and st.is_file(),'stage-input-missing:'+rel)
  require(sha(live)==rec.get('before_sha256'),'live-source-preimage-drift:'+rel)
  require(rel in after and sha(st)==after[rel].get('sha256'),'stage-after-sha-drift:'+rel)
 units=ev.get('compile_units',{});require(sorted(units)==sorted(UNITS),'compile-unit-set-mismatch')
 unitproof={}
 for name in UNITS:
  u=units[name]
  require(u.get('prescan',{}).get('rc')==0,'prescan-rc:'+name)
  require(u.get('compile',{}).get('rc')==0,'compile-rc:'+name)
  src=pp(u.get('source',''));obj=pp(u.get('object',''));dep=pp(u.get('depfile',''));pd=pp(u.get('prescan_depfile',''))
  for p,what in [(src,'source'),(obj,'object'),(dep,'depfile'),(pd,'prescan-depfile')]:require(p.is_file(),what+'-missing:'+name)
  require(sha(src)==u.get('source_sha256'),'source-sha-drift:'+name)
  require(sha(obj)==u.get('object_sha256'),'object-sha-drift:'+name)
  require(sha(dep)==u.get('depfile_sha256'),'depfile-sha-drift:'+name)
  require(sha(pd)==u.get('prescan_depfile_sha256'),'prescan-depfile-sha-drift:'+name)
  for phase in ('prescan','compile'):
   r=u[phase]
   require(pp(r.get('stdout','')).is_file() and sha(pp(r.get('stdout','')))==r.get('stdout_sha256'),phase+'-stdout-sha-drift:'+name)
   require(pp(r.get('stderr','')).is_file() and sha(pp(r.get('stderr','')))==r.get('stderr_sha256'),phase+'-stderr-sha-drift:'+name)
  cmd=u.get('command',[]);pc=u.get('prescan_command',[]);joined=' '.join(cmd)
  require('--target=armv7-apple-darwin' in cmd and '-mthumb' in cmd and '-O1' in cmd,'not-arm-o1-command:'+name)
  require('-MD' in cmd,'compile-md-missing:'+name)
  require(u.get('command_sha256')==shabytes(json.dumps(cmd).encode()),'command-sha-mismatch:'+name)
  require(u.get('compile',{}).get('argv')==cmd,'compile-argv-not-command:'+name)
  require(u.get('prescan',{}).get('argv')==pc,'prescan-argv-not-command:'+name)
  require(str(src).startswith(str(out)+'/production-stage/'),'source-not-current-stage:'+name)
  require(u.get('source_rel') in after and sha(src)==after[u.get('source_rel')].get('sha256'),'source-not-patched-stage-sha:'+name)
  require(str(src) in cmd and str(obj) in cmd,'command-not-bound-to-source-object:'+name)
  mfs=[i for i,x in enumerate(cmd[:-1]) if x=='-MF'];require(mfs and cmd[mfs[-1]+1]==str(dep),'compile-mf-not-depfile:'+name)
  pmfs=[i for i,x in enumerate(pc[:-1]) if x=='-MF'];require('-M' in pc and '-o' not in pc and pmfs and pc[pmfs[-1]+1]==str(pd),'prescan-mf-not-depfile:'+name)
  require(u.get('compile',{}).get('cwd')==u.get('compile_cwd'),'compile-cwd-mismatch:'+name)
  require(Path(u.get('compile_cwd','')).is_dir() and 'BUILD/obj/RELEASE_ARM_EXYNOS4210_I9100' in u.get('compile_cwd',''),'compile-cwd-not-target-release:'+name)
  require('x86_64' not in joined and 'elf' not in joined.lower(),'host-output-suspect:'+name)
  # Independently reparse both raw depfiles using the real compile cwd.
  raw_pre,alias_pre=independent_deps(pd,u.get('compile_cwd'))
  raw_post,alias_post=independent_deps(dep,u.get('compile_cwd'))
  bs=u.get('before_snapshot',{});af=u.get('after_snapshot',{});bd=bs.get('dependencies',{});ad=af.get('dependencies',{})
  require(bs.get('capture_complete_utc_before_compile','')<u.get('compile',{}).get('started_utc',''),'before-snapshot-not-before-compile:'+name)
  require('.' in bs.get('capture_complete_utc_before_compile','') and '.' in u.get('compile',{}).get('started_utc',''),'timestamps-not-high-resolution:'+name)
  require(af.get('source_sha256_after_compile')==sha(src)==u.get('source_sha256')==bs.get('source_sha256'),'source-before-after-sha-drift:'+name)
  sc=bs.get('source_copy',{});scopy=pp(sc.get('copy',''))
  require(sc.get('original')==str(src) and str(scopy).startswith(str(out)+'/'),'source-copy-binding-mismatch:'+name)
  require(scopy.is_file() and sha(scopy)==sc.get('sha256')==sc.get('copy_sha256')==sha(src),'source-copy-sha-drift:'+name)
  require(sc.get('capture_complete_utc_before_compile','')<u.get('compile',{}).get('started_utc',''),'source-copy-not-before-compile:'+name)
  require(set(bs.get('module_companions',{}))==MODULE_COMPANIONS,'module-companion-set-mismatch:'+name)
  for rel,mc in bs.get('module_companions',{}).items():
   cp=pp(mc.get('copy',''));orig=pp(mc.get('original',''))
   require(str(cp).startswith(str(out)+'/') and cp.is_file() and orig.is_file(),'module-companion-copy-missing:'+name+':'+rel)
   require(sha(cp)==mc.get('sha256')==mc.get('copy_sha256')==sha(orig),'module-companion-copy-sha-drift:'+name+':'+rel)
  require([x.get('patch') for x in bs.get('patch_identity',[])]==PATCHES,'before-patch-order-mismatch:'+name)
  for x in bs.get('patch_identity',[]):
   cp=pp(x.get('copy',''));require(cp.is_file() and sha(cp)==x.get('sha256')==x.get('copy_sha256'),'before-patch-copy-sha-drift:'+name+':'+x.get('patch','?'))
  require(raw_pre and raw_post,'empty-dependency-map:'+name)
  require(not bs.get('errors') and not af.get('errors'),'dependency-resolution-errors:'+name)
  # Raw depfiles may spell one real header both directly and through ../.
  # Canonical keys must remain unique; every recorded alias must resolve to
  # the same canonical project file and SHA. Duplicate JSON keys themselves
  # are already rejected by the strict loader.
  for snap,raw in ((bs,raw_pre),(af,raw_post)):
   for rel,items in snap.get('aliases',{}).items():
    require(rel in snap.get('dependencies',{}),'dependency-alias-key-missing:'+name+':'+rel)
    for item in items:
     require(item.get('error') is None and item.get('resolved')==snap['dependencies'][rel].get('original'),'dependency-alias-identity-mismatch:'+name+':'+rel)
  includes=[cmd[i+1] for i,x in enumerate(cmd[:-1]) if x=='-include']
  require(includes,'include-force-missing:'+name)
  for inc in includes:
   irel,iq=canonical_project(inc,u.get('compile_cwd'))
   require(irel in raw_pre,'include-not-in-raw-prescan:'+name+':'+inc)
  idirs=[]
  for i,x in enumerate(cmd):
   if x=='-I' and i+1<len(cmd):idirs.append(cmd[i+1])
   elif x.startswith('-I') and len(x)>2:idirs.append(x[2:])
  require(idirs,'include-paths-missing:'+name)
  irels=[canonical_dir(x,u.get('compile_cwd'),False) for x in idirs]
  cwdrel=canonical_dir('.',u.get('compile_cwd'))
  require(irels and irels[0]==cwdrel,'include-priority-not-compile-cwd-first:'+name)
  require(cwdrel in irels,'include-dot-not-compile-cwd:'+name)
  require(any(x.startswith('xnu-S2I9100/BUILD/obj/EXPORT_HDRS') and not x.endswith('#missing') for x in irels),'export-headers-not-in-include-path:'+name)
  require(bs.get('aliases',{})==alias_pre,'before-alias-map-not-raw:'+name)
  require(af.get('aliases',{})==alias_post,'after-alias-map-not-raw:'+name)
  require(set(bd)==set(raw_pre),'before-map-not-raw-prescan:'+name)
  require(set(ad)==set(raw_post),'after-map-not-raw-compile:'+name)
  for rel,x in raw_pre.items():
   require(bd[rel].get('sha256')==x['sha256'],'before-dep-sha-not-raw:'+name+':'+rel)
  for rel,x in raw_post.items():
   require(ad[rel].get('sha256')==x['sha256'],'after-dep-sha-not-raw:'+name+':'+rel)
  dc=u.get('dependency_comparison',{})
  require(set(bd)==set(ad),'before-after-keyset-drift:'+name)
  require(all(bd[k]['sha256']==ad[k]['sha256'] for k in bd),'before-after-sha-drift:'+name)
  require(dc.get('keys_equal') is True and dc.get('sha_equal') is True,'dependency-comparison-bool-mismatch:'+name)
  require(not dc.get('new_dependencies') and not dc.get('missing_after_compile') and not dc.get('changed_dependencies'),'dependency-comparison-lists-nonempty:'+name)
  # Every dependency byte copy exists in the current round and matches original/copy SHA.
  for rel,x in bd.items():
   copy=pp(x.get('copy',''))
   require(str(copy).startswith(str(out)+'/'),'dependency-copy-outside:'+name+':'+rel)
   require(copy.is_file(),'dependency-copy-missing:'+name+':'+rel)
   require(sha(copy)==x.get('sha256') and sha(copy)==x.get('copy_sha256'),'dependency-copy-sha-drift:'+name+':'+rel)
  mi=macho(obj);require(mi.get('macho32') and mi.get('cputype_arm12') and mi.get('filetype')==1,'object-not-macho-arm12-filetype1:'+name)
  em=u.get('macho',{})
  for k in ('cputype','cpusubtype','filetype','ncmds','sizeofcmds','flags','symbol_count','symbols_sha256'):
   require(em.get(k)==mi.get(k),'object-macho-field-mismatch:'+name+':'+k)
  missing_symbols=EXPECTED_OBJECT_SYMBOLS[name]-set(mi.get('symbols',[]))
  require(not missing_symbols,'object-hook-symbols-missing:'+name+':'+','.join(sorted(missing_symbols)))
  unitproof[name]={'object_sha256':sha(obj),'dependency_count':len(bd),'symbols_sha256':mi['symbols_sha256'],'symbol_count':mi['symbol_count']}
 # Baseline input bytes are independently recomputed from the baseline filelist and frozen snapshot.
 require(sha(BASE/'mach_kernel.sys')==BASE_SHA,'baseline-kernel-drift')
 base_lines=(BASE/'link.filelist').read_text().splitlines();require(len(base_lines)==884,'baseline-filelist-not-884')
 base_snap=load(BASE/'frozen-final/snapshot.json');base_exp=[x['sha256'] for x in base_snap.get('inputs',[])];require(len(base_exp)==884,'baseline-snapshot-not-884')
 base_actual=[]
 for line in base_lines:base_actual.append(sha(pp(line)))
 require(base_actual==base_exp,'baseline-input-bytes-drift')
 require(ev.get('baseline_input_sha_matches')==884,'baseline-input-match-count-mismatch')
 bu=ev.get('baseline_uuid',{})
 require(bu.get('performed') is True and bu.get('match') is True,'baseline-reproduction-not-matching')
 nf=pp(bu.get('normalized_file',''));require(nf.is_file() and sha(nf)==bu.get('normalized_sha256')==BASE_SHA,'baseline-normalized-sha-drift')
 link=ev.get('link',{});require(link.get('run',{}).get('rc')==0,'link-rc-nonzero')
 slots=link.get('slots',{});require(sorted(slots)==sorted(UNITS),'slot-set-mismatch')
 for name in UNITS:
  suffix=name+('.cpo' if name.endswith('.cpp') else '.o');standard=Path(name).stem+('.cpo' if name.endswith('.cpp') else '.o')
  hits=[i for i,p in enumerate(base_lines) if object_name(p) in (suffix,standard)]
  require(len(hits)==1,'slot-not-unique:'+name)
  require(slots[name].get('index')==hits[0],'slot-index-mismatch:'+name)
  require(slots[name].get('previous_sha256')==base_exp[hits[0]],'slot-previous-sha-mismatch:'+name)
  require(slots[name].get('new_object_sha256')==unitproof[name]['object_sha256'],'slot-new-object-sha-mismatch:'+name)
 fsnap=load(pp(link.get('frozen_final_snapshot','')));inputs=fsnap.get('inputs',[]);require(len(inputs)==884,'frozen-final-snapshot-not-884')
 retained=0;repl=0
 repl_indexes={slots[n]['index'] for n in UNITS}
 for i,rec in enumerate(inputs):
  frozen=pp(rec.get('frozen',''));require(frozen.is_file(),'frozen-input-missing:'+str(i))
  require(sha(frozen)==rec.get('sha256'),'frozen-input-sha-drift:'+str(i))
  require(rec.get('index')==i,'frozen-input-index-order-drift:'+str(i))
  if i in repl_indexes:
   unit=next(n for n in UNITS if slots[n]['index']==i)
   require(rec['sha256']==unitproof[unit]['object_sha256'],'replacement-frozen-not-new-object:'+unit)
   require(rec['sha256']!=base_exp[i],'replacement-frozen-not-changed:'+unit);repl+=1
  else:
   require(rec['sha256']==base_exp[i],'retained-frozen-input-drift:'+str(i));retained+=1
 require(retained==873 and repl==11,'retained-replacement-count-mismatch')
 require(link.get('retained_inputs_byte_identical')==873 and link.get('replacement_inputs')==11 and link.get('replacement_inputs_bound')==11,'link-count-fields-mismatch')
 asnap=load(pp(link.get('frozen_aux_snapshot','')));aux=asnap.get('inputs',[]);require(len(aux)==2,'aux-snapshot-not-2')
 require(aux[0]['frozen'].endswith('version.o') and aux[1]['frozen'].endswith('lastkernelconstructor.o'),'aux-name-order-mismatch')
 base_aux=json.loads((BASE/'frozen-aux/snapshot.json').read_text())['inputs']
 for i in range(2):
  p=pp(aux[i]['frozen']);bp=ROOT/base_aux[i]['frozen']
  require(p.is_file() and bp.is_file() and sha(p)==aux[i]['sha256']==sha(bp),'aux-sha-or-order-drift:'+str(i))
 fl=pp(link.get('final_filelist',''));require(fl.is_file() and sha(fl)==link.get('final_filelist_sha256'),'final-filelist-sha-drift')
 expect_lines=[x.get('frozen_mnt') for x in inputs]
 require(fl.read_text().splitlines()==expect_lines,'final-filelist-content-order-drift')
 flags=shlex.split((REPO/'out/automation/control-20261116-123700/link-flags.txt').read_text().strip().splitlines()[-1])
 kernel=pp(link.get('kernel',''));expected=flags+['-filelist',mntify(fl)]+[x['frozen_mnt'] for x in aux]+['-o',mntify(kernel)]
 require(link.get('command')==expected,'link-command-not-reconstructed')
 require(link.get('run',{}).get('argv')==expected,'link-run-argv-not-reconstructed')
 for phase in ('run',):
  r=link[phase];require(pp(r.get('stdout','')).is_file() and sha(pp(r.get('stdout','')))==r.get('stdout_sha256'),'link-stdout-sha-drift')
  require(pp(r.get('stderr','')).is_file() and sha(pp(r.get('stderr','')))==r.get('stderr_sha256'),'link-stderr-sha-drift')
 require(kernel.is_file() and sha(kernel)==link.get('kernel_sha256'),'kernel-sha-drift')
 require(kernel.stat().st_size==link.get('kernel_bytes') and kernel.stat().st_size>0,'kernel-bytes-mismatch')
 km=macho(kernel);require(km.get('macho32') and km.get('cputype_arm12') and km.get('filetype')==2,'kernel-not-macho-arm12-filetype2')
 em=link.get('macho',{})
 for k in ('cputype','cpusubtype','filetype','ncmds','sizeofcmds','flags','symbol_count','symbols_sha256'):
  require(em.get(k)==km.get(k),'kernel-macho-field-mismatch:'+k)
 missing_kernel=EXPECTED_KERNEL_SYMBOLS-set(km.get('symbols',[]))
 require(not missing_kernel,'kernel-hook-symbols-missing:'+','.join(sorted(missing_kernel)))
 return {'validation':'PASS','evidence':str(epath),'outroot':str(out),'kernel_sha256':sha(kernel),'kernel_bytes':kernel.stat().st_size,'units':unitproof,'retained':retained,'replacement':repl,'aux':len(aux)}
def evidence_path(arg):
 if arg:return Path(arg)
 ptr=ROUND/'latest-arm-evidence-pointer.json';require(ptr.is_file(),'latest-evidence-pointer-missing')
 d=load(ptr);require(d.get('result')=='PASS','latest-evidence-not-pass')
 return Path(d.get('evidence',''))
def main():
 ap=argparse.ArgumentParser();ap.add_argument('--evidence');a=ap.parse_args()
 try:
  ep=evidence_path(a.evidence);require(ep.is_file(),'evidence-missing:'+str(ep));ev=load(ep);proof=validate(ev,ep)
 except Fail as e:
  print('ARM-CHAIN-CHECK-FAIL',e);return 1
 print('ARM-CHAIN-CHECK-PASS')
 print('ARM-CHAIN-KERNEL',proof['kernel_sha256'],proof['kernel_bytes'])
 print('ARM-CHAIN-UNITS 11/11 SLOTS 11/884 RETAINED 873/884 AUX 2')
 return 0
if __name__=='__main__':sys.exit(main())
