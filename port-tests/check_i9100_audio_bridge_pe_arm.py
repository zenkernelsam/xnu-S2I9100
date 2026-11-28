#!/usr/bin/env python3
"""Real ARM/XNU object and frozen comparison-link evidence for the audio owner.

This builder compiles exactly one production ARM translation unit with the real
XNU armv7/Thumb compile line, freezes dependencies before compile, compares the
post-compile dependency closure, and links the R148 frozen 884-input baseline
plus this one owner object and the same two aux inputs. It is a comparison
kernel only: not a current mainline kernel, not a zImage, and not deployable.
"""
import argparse,hashlib,json,os,posixpath,re,shlex,struct,subprocess,sys,time
from pathlib import Path

ROOT=Path('/root/i9100d');REPO=ROOT/'xnu-S2I9100'
PLATFORM=REPO/'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
BUILD=REPO/'BUILD/obj/RELEASE_ARM_EXYNOS4210_I9100'
MNT='/mnt/d/Desktop/Git/ios-samsung-i9100'
BASE=ROOT/'_relay/rounds/R148/arm-work-20261127-022925-298756'
TEMPLATE=REPO/'out/automation/control-20261123-030423/compile-commands.json'
LINKFLAGS=REPO/'out/automation/control-20261116-123700/link-flags.txt'
BRIDGE_REL='iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_provider_bridge.cpp'
BRIDGE_H_REL='iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_provider_bridge.h'
EXPECTED_BRIDGE_CPP='b9752694d86d9cee61d93c7763e10597fc7a09df3bd26236dce63d387dfca4c6'
EXPECTED_BRIDGE_H='a413dd27a0372efc4f51c9e009c535ac6b2eab4b5f3e777934a639f59bce2e80'
PE_SOURCE=ROOT/'_relay/rounds/R166/provider-bridge-work-20261128T074910Z-726431/stage-integration/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/AppleARMPE.cpp'
EXPECTED_PE='a85f46a0916a2d522f4dc8c3b5fe96e95ba477ac1349b2843c31383df7b544a8'
R159_OWNER_OBJECT=ROOT/'_relay/rounds/R159/owner-arm-work-20261127T065540Z-685134/objects/i9100_audio_platform_owner.cpp.cpo'
EXPECTED_OWNER_OBJECT='9c0b37de854413fbf1c2819d6a166ca5eed5018a67ac4a0af3ed7a6703d8f044'
R159_EVIDENCE=ROOT/'_relay/rounds/R159/owner-arm-work-20261127T065540Z-685134/owner-arm-evidence.json'
REQUIRED_SCOPE={'port-tests/check_i9100_audio_bridge_pe_arm.py','port-tests/i9100_audio_bridge_pe_arm.json'}
BRIDGE_APIS=['_i9100_audio_provider_bridge_register','_i9100_audio_provider_bridge_start','_i9100_audio_provider_bridge_status','_i9100_audio_provider_bridge_service_retain','_i9100_audio_provider_bridge_close','_i9100_audio_provider_bridge_unregister','_i9100_audio_provider_bridge_boot']
OWNER_APIS=['_i9100_audio_platform_owner_open','_i9100_audio_platform_owner_status','_i9100_audio_platform_owner_close','_i9100_audio_platform_owner_service_retain']
INTEGRATION_REFS=['_i9100_peripheral_parent_bootstrap','_i9100_audio_native_open','_i9100_pcm_stream_init','_i9100_pcm_stream_enable']
PROVIDER_REFS=['_i9100_audio_board_open','_i9100_audio_board_close','_i9100_audio_user_device_create','_i9100_audio_user_device_destroy','_i9100_peripheral_parent_borrow','_i9100_peripheral_parent_release','_i9100_peripheral_native_irqs']
PE_METHODS=['__ZN10AppleARMPE4initEP12OSDictionary','__ZN10AppleARMPE5startEP9IOService','__ZN10AppleARMPE14getMachineNameEPci','__ZN10AppleARMPE12getModelNameEPci']
HOOKS=['i9100_audio_provider_bridge_test_','i9100_audio_owner_model_hook']

def sha_bytes(b):return hashlib.sha256(b).hexdigest()
def sha(p):return sha_bytes(Path(p).read_bytes())
def utc():
 ns=time.time_ns();sec=ns//1000000000
 return time.strftime('%Y-%m-%dT%H:%M:%S',time.gmtime(sec))+'.'+str(ns%1000000000).zfill(9)+'Z'
def write(p,b):p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(b)
def text(p,s):p.parent.mkdir(parents=True,exist_ok=True);p.write_text(s,encoding='utf-8',newline='\n')
def mntify(p):
 s=str(p)
 return MNT+s[len('/root/i9100d'):] if s.startswith('/root/i9100d') else s
def run(argv,cwd,out,label,env=None):
 started=utc();r=subprocess.run([str(x) for x in argv],cwd=str(cwd),env=env,stdout=subprocess.PIPE,stderr=subprocess.PIPE);ended=utc()
 so=out/(label+'.stdout');se=out/(label+'.stderr');write(so,r.stdout);write(se,r.stderr)
 return {'label':label,'argv':[str(x) for x in argv],'cwd':str(cwd),'rc':r.returncode,'started_utc':started,'ended_utc':ended,'stdout':str(so),'stdout_sha256':sha(so),'stderr':str(se),'stderr_sha256':sha(se),'stdout_bytes':len(r.stdout),'stderr_bytes':len(r.stderr),'stderr_tail':r.stderr.decode(errors='replace')[-2500:]}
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
 if not (s=='/root/i9100d' or s.startswith('/root/i9100d/')):return None,{'raw':token,'resolved':s,'error':'outside-project'}
 q=Path(s)
 if not q.is_file():return None,{'raw':token,'resolved':s,'error':'missing'}
 return q.relative_to(ROOT).as_posix(),{'raw':token,'resolved':s,'error':None}
def dep_snapshot(dpath,cwd,copyroot,global_copies):
 deps={};errors=[];aliases={}
 for token in parse_deps(dpath):
  rel,info=canonical_project(token,cwd)
  if rel is None:errors.append(info);continue
  src=ROOT/rel;data=src.read_bytes();digest=sha_bytes(data)
  if rel in deps:
   aliases.setdefault(rel,[]).append(info)
   if deps[rel]['sha256']!=digest:errors.append({'raw':token,'resolved':str(src),'error':'same-key-sha-drift'})
   continue
  copy=copyroot/rel
  if rel not in global_copies:
   copy.parent.mkdir(parents=True,exist_ok=True);copy.write_bytes(data)
   global_copies[rel]={'original':str(src),'copy':str(copy),'bytes':len(data),'sha256':digest,'copy_sha256':sha(copy)}
  elif global_copies[rel]['sha256']!=digest or sha(copy)!=digest:
   errors.append({'raw':token,'resolved':str(src),'error':'dependency-copy-drift'})
  deps[rel]={'sha256':digest,'bytes':len(data),'original':str(src),'copy':str(copy),'copy_sha256':global_copies[rel]['copy_sha256'],'first_raw':token}
 return {'dependencies':deps,'dependency_count':len(deps),'errors':errors,'aliases':aliases}
def macho_symbols(path):
 b=Path(path).read_bytes()
 if len(b)<28 or struct.unpack_from('<I',b,0)[0]!=0xfeedface:return {'macho32':False,'symbols':[],'parse_valid':False,'parse_error':'not-macho32'}
 magic,cputype,subtype,filetype,ncmds,sizeofcmds,flags=struct.unpack_from('<7I',b,0)
 errors=[];sections=[];symoff=nsyms=stroff=strsize=0
 cmdend=28+sizeofcmds
 if sizeofcmds<0 or cmdend>len(b):errors.append('load-command-region-outside-file')
 pos=28;seen=0
 while seen<ncmds and not errors:
  if pos+8>cmdend or pos+8>len(b):errors.append('truncated-load-command-header');break
  cmd,sz=struct.unpack_from('<II',b,pos)
  if sz<8 or pos+sz>cmdend or pos+sz>len(b):errors.append('load-command-size-invalid');break
  if cmd==1:
   if sz<56:errors.append('segment-command-too-small');break
   nsects=struct.unpack_from('<I',b,pos+48)[0]
   if 56+nsects*68>sz:errors.append('section-table-outside-segment-command');break
   sp=pos+56
   for si in range(nsects):
    nm=b[sp:sp+16].split(b'\0')[0].decode('utf-8','replace');reloff,nreloc=struct.unpack_from('<II',b,sp+48)
    sections.append({'name':nm,'reloff':reloff,'nreloc':nreloc,'bounds_valid':(reloff+nreloc*8<=len(b) if nreloc else True),'table_offset':sp,'segment_command_offset':pos})
    sp+=68
  elif cmd==2:
   if sz<24:errors.append('symtab-command-too-small');break
   symoff,nsyms,stroff,strsize=struct.unpack_from('<4I',b,pos+8)
  pos+=sz;seen+=1
 if not errors:
  if seen!=ncmds or pos!=cmdend:errors.append('load-command-region-mismatch')
  if symoff or nsyms or stroff or strsize:
   if symoff+nsyms*12>len(b):errors.append('symtab-outside-file')
   if stroff+strsize>len(b):errors.append('string-table-outside-file')
  if any(not x['bounds_valid'] for x in sections):errors.append('relocation-table-outside-file')
 syms=[]
 if not errors and symoff and nsyms and stroff:
  for i in range(nsyms):
   off=symoff+i*12
   if off+12>len(b):errors.append('symbol-entry-outside-file');break
   n_strx,n_type,n_sect,n_desc,n_value=struct.unpack_from('<IBBHI',b,off)
   if n_strx>=strsize or stroff+n_strx>=len(b):errors.append('symbol-string-index-outside-string-table');break
   end=b.find(b'\0',stroff+n_strx,min(len(b),stroff+strsize))
   if end<0:errors.append('unterminated-symbol-string');break
   name=b[stroff+n_strx:end].decode('utf-8','replace')
   stab=bool(n_type&0xe0);nt=n_type&0x0e;sectvalid=(n_sect!=0 and n_sect<=len(sections))
   syms.append({'name':name,'type':n_type,'n_type_masked':nt,'stab':stab,'sect':n_sect,'section_index_valid':sectvalid,'desc':n_desc,'value':n_value,'external':bool(n_type&1),'defined':bool((not stab) and nt!=0),'undefined':bool((not stab) and nt==0),'function_defined':bool((not stab) and nt==0x0e and sectvalid),'entry_offset':off})
 bounds_valid=not errors
 result={'bounds_valid':bounds_valid,'parse_valid':bounds_valid,'parse_errors':errors,'load_command_count':seen,'sections':sections,'macho32':True,'cputype':cputype,'cputype_arm12':cputype==12,'cpusubtype':subtype,'filetype':filetype,'ncmds':ncmds,'sizeofcmds':sizeofcmds,'flags':flags,'symbols':syms,'symbol_count':len(syms),'symbols_sha256':sha_bytes(('\n'.join(x['name'] for x in syms)+'\n').encode())}
 return result
def object_validation(path,kind):
 m=macho_symbols(path);syms=m.get('symbols',[]);names={x['name'] for x in syms}
 defined={x['name'] for x in syms if x['function_defined']};undef={x['name'] for x in syms if x.get('undefined')}
 if kind=='bridge':
  api={x:x in defined for x in BRIDGE_APIS};refs={'_i9100_audio_platform_owner_open':'_i9100_audio_platform_owner_open' in undef,'_i9100_audio_platform_owner_close':'_i9100_audio_platform_owner_close' in undef,'_PE_parse_boot_argn':'_PE_parse_boot_argn' in undef}
 elif kind=='pe':
  api={x:x in defined for x in PE_METHODS};refs={'_i9100_peripheral_parent_bootstrap':'_i9100_peripheral_parent_bootstrap' in undef,'_i9100_audio_provider_bridge_boot':'_i9100_audio_provider_bridge_boot' in undef}
 else:api={};refs={}
 hooks=sorted(x for x in names for h in HOOKS if h in x)
 relocs=sum(s.get('nreloc',0) for s in m.get('sections',[]))
 result={'kind':kind,'macho32':m.get('macho32'),'cputype_arm12':m.get('cputype_arm12'),'filetype':m.get('filetype'),'symbol_count':m.get('symbol_count'),'symbols_sha256':m.get('symbols_sha256'),'api_defined':api,'required_undefined_references':refs,'host_hook_symbols':hooks,'relocation_count':relocs,'np_ext_definitions':sum(1 for x in syms if x['defined'] and not x['external']),'stab_symbols':sum(1 for x in syms if x.get('stab'))}
 result['valid']=bool(result['macho32'] and m.get('parse_valid') and result['cputype_arm12'] and result['filetype']==1 and all(api.values()) and all(refs.values()) and not hooks)
 return result
def adjust_command(cmd,source,dest):
 cmd=list(cmd);base=Path(str(source)).name;hits=[i for i,x in enumerate(cmd) if x.endswith('/'+base) or x==base]
 if len(hits)!=1:
  hits=[i for i,x in enumerate(cmd) if x.endswith('IOS7I9100SDMMC.cpp')]
 if len(hits)!=1:raise RuntimeError('source operand not unique')
 cmd[hits[0]]=str(source)
 if '-o' in cmd:cmd[cmd.index('-o')+1]=str(dest)
 else:cmd+=['-o',str(dest)]
 if '-MF' in cmd:cmd[cmd.index('-MF')+1]=str(Path(str(dest)+'.d'))
 else:cmd+=['-MF',str(Path(str(dest)+'.d'))]
 return cmd
def prescan_command(cmd,pd):
 q=list(cmd)
 if '-o' in q:del q[q.index('-o'):q.index('-o')+2]
 q+=['-M','-MF',str(pd)]
 return q
def project_norm_string(s):
 s=os.path.normpath(str(s))
 if s.startswith(MNT):s='/root/i9100d'+s[len(MNT):]
 return s
def canonical_project_readonly(token,cwd):
 t=str(token).replace(chr(92)+' ',' ')
 if t.startswith('/'):q=t
 else:q=str(cwd).rstrip('/')+'/'+t
 q=posixpath.normpath(q)
 if q.startswith(MNT):q='/root/i9100d'+q[len(MNT):]
 q=posixpath.normpath(q)
 if not (q=='/root/i9100d' or q.startswith('/root/i9100d/')):return None,{'raw':token,'resolved':q,'error':'outside-project'}
 return posixpath.relpath(q,'/root/i9100d'),{'raw':token,'resolved':q,'error':None}
def depkeys_readonly(dpath,cwd):
 keys=set();errors=[];aliases={};tokens=parse_deps(dpath)
 for token in tokens:
  rel,info=canonical_project_readonly(token,cwd)
  if rel is None:errors.append(info);continue
  if rel in keys:aliases.setdefault(rel,[]).append(token)
  keys.add(rel)
 return {'keys':keys,'errors':errors,'aliases':aliases,'token_count':len(tokens),'unique_count':len(keys)}
def parse_utc_ns(s):
 m=re.fullmatch(r'(\d{4})-(\d{2})-(\d{2})T(\d{2}):(\d{2}):(\d{2})\.(\d{1,9})Z',str(s or ''))
 if not m:return None
 import datetime
 y,mo,d,h,mi,sec,frac=m.groups()
 try:base=datetime.datetime(int(y),int(mo),int(d),int(h),int(mi),int(sec),tzinfo=datetime.timezone.utc).timestamp()
 except Exception:return None
 return int(base*1000000000)+int(frac.ljust(9,'0'))
def norm_report_path(s):
 return project_norm_string(os.path.realpath(project_norm_string(s)))
def validate_context(out_root):
 if os.environ.get('I9100_CPU_CAPPED')!='1':raise ValueError('I9100_CPU_CAPPED=1 required')
 round_id=os.environ.get('I9100_RELAY_ROUND','')
 if not re.fullmatch(r'R[0-9]{3}',round_id):raise ValueError('I9100_RELAY_ROUND must be canonical')
 if not out_root:raise ValueError('explicit --out-root/main out_root required')
 given=Path(out_root)
 if not given.is_absolute():raise ValueError('out-root must be absolute')
 canonical=(ROOT/'_relay/rounds'/round_id).resolve()
 if given.resolve()!=canonical:raise ValueError('out-root does not match I9100_RELAY_ROUND')
 if not canonical.is_dir() or canonical.is_symlink():raise ValueError('round directory missing or symlinked')
 tj=canonical/'task.json';tm=canonical/'task.md'
 if not tj.is_file() or tj.is_symlink() or not tm.is_file() or tm.is_symlink():raise ValueError('task context missing or symlinked')
 task=json.loads(tj.read_text())
 if task.get('round')!=round_id:raise ValueError('task round mismatch')
 if task.get('task_sha256')!=sha(tm):raise ValueError('task sha mismatch')
 if set(task.get('scope',{}).get('xnu-S2I9100',[]))!=REQUIRED_SCOPE:raise ValueError('task scope mismatch')
 return round_id,canonical,task

def freeze_copy(src,dst,expected=None):
 data=Path(src).read_bytes();write(dst,data)
 return {'source':str(src),'frozen':str(dst),'frozen_mnt':mntify(dst),'bytes':len(data),'sha256':sha_bytes(data),'copy_sha256':sha(dst),'expected_sha256':expected,'baseline_match':expected==sha_bytes(data)}

def compile_one(kind,source,template_object,obj,logs,cwd,env,depcopy,global_copies,stage):
 templates=json.loads((stage/'controls/compile-commands.json').read_text())
 tmpl=next(x for x in templates if x.get('object')==template_object)
 cmd=adjust_command(tmpl['arguments'],source,obj);cmd+=['-I'+str(stage/'platform')]
 if any(any(h in x for h in HOOKS) or 'HOST_TEST' in x for x in cmd):raise RuntimeError(kind+' host/test hook leaked')
 pd=Path(str(obj)+'.prescan.d');pc=prescan_command(cmd,pd)
 pre=run(pc,cwd,logs,'prescan-'+kind,env)
 before_started=utc();before=dep_snapshot(pd,cwd,depcopy,global_copies) if pd.exists() else {'dependencies':{},'errors':[{'error':'missing-prescan-d'}],'aliases':{}}
 before_complete=utc();comp=run(cmd,cwd,logs,'cross-'+kind,env)
 dfile=Path(str(obj)+'.d');after=dep_snapshot(dfile,cwd,depcopy,global_copies) if dfile.exists() else {'dependencies':{},'errors':[{'error':'missing-compile-d'}],'aliases':{}}
 bd=before['dependencies'];ad=after['dependencies'];new=sorted(set(ad)-set(bd));missing=sorted(set(bd)-set(ad));changed=sorted(k for k in set(bd)&set(ad) if bd[k]['sha256']!=ad[k]['sha256'])
 ov=object_validation(obj,kind) if obj.exists() else {'valid':False,'error':'missing'}
 return {'kind':kind,'source':str(source),'source_sha256':sha(source),'compile_cwd':str(cwd),'template_object':template_object,'command':cmd,'command_sha256':sha_bytes(json.dumps(cmd).encode()),'prescan_command':pc,'prescan':pre,'before_snapshot':{'capture_started_utc':before_started,'capture_complete_utc_before_compile':before_complete,'compile_started_utc':comp['started_utc'],**before},'compile':comp,'object':str(obj),'object_sha256':sha(obj) if obj.exists() else None,'object_bytes':obj.stat().st_size if obj.exists() else 0,'depfile':str(dfile),'depfile_sha256':sha(dfile) if dfile.exists() else None,'prescan_depfile':str(pd),'prescan_depfile_sha256':sha(pd) if pd.exists() else None,'after_snapshot':after,'dependency_comparison':{'keys_equal':set(bd)==set(ad),'sha_equal':not changed and set(bd)==set(ad),'new_dependencies':new,'missing_after_compile':missing,'changed_dependencies':changed,'before_count':len(bd),'after_count':len(ad)},'object_validation':ov,'ok':bool(not pre['rc'] and not comp['rc'] and obj.exists() and ov.get('valid') and not new and not missing and not changed and not before['errors'] and not after['errors'])}

def kernel_summary(path):
 if not Path(path).exists():return {'macho32':False}
 m=macho_symbols(path);syms=m.get('symbols',[])
 def anydef(n):return any(x['name']==n and x.get('function_defined') for x in syms)
 z=dict(m);z.pop('symbols',None)
 z.update(bridge_defined={x:anydef(x) for x in BRIDGE_APIS},owner_defined={x:anydef(x) for x in OWNER_APIS},provider_defined={x:anydef(x) for x in PROVIDER_REFS},integration_defined={x:anydef(x) for x in INTEGRATION_REFS},pe_defined={x:anydef(x) for x in PE_METHODS},host_hooks=sorted(x['name'] for x in syms for h in HOOKS if h in x['name']))
 return z

def verify_object_mode(path,kind=None):
 p=Path(path);kind=kind or ('bridge' if 'audio_provider_bridge' in p.name else 'pe')
 v=object_validation(p,kind) if p.is_file() else {'valid':False,'error':'missing'}
 print('AUDIO-BRIDGE-PE-OBJECT-VERIFY-'+('PASS' if v.get('valid') else 'FAIL'),json.dumps({'path':str(p),'sha256':sha(p) if p.is_file() else None,'bytes':p.stat().st_size if p.is_file() else 0,'validation':v},sort_keys=True))
 return 0 if v.get('valid') else 1

def dep_recheck(snap,dpath,cwd):
 d=depkeys_readonly(dpath,cwd);keys=set(snap.get('dependencies',{}));return {'raw_unique_count':d['unique_count'],'raw_token_count':d['token_count'],'report_count':len(keys),'keys_equal':d['keys']==keys,'errors':d['errors']}

def verify_report(path):
 try:
  p=Path(path);e=json.loads(p.read_text());checks={};details={}
  checks['report_pass']=e.get('result')=='PASS';checks['producer_round_r168']=e.get('round')=='R168'
  checks['artifact_root_matches_report']=norm_report_path(e.get('outroot','/missing'))==project_norm_string(os.path.realpath(str(p.parent)));details['artifact_root_matches_report']=checks['artifact_root_matches_report'];checks['artifact_root_exists_and_r168_producer']=Path(e.get('outroot','/missing')).is_dir() and '/R168/' in norm_report_path(e.get('outroot','/missing'))
  ci=e.get('control_inputs',{})
  checks['frozen_control_hashes']=all(k in ci and sha(ci[k]['copy'])==ci[k]['copy_sha256']==ci[k]['sha256'] for k in ('compile-commands.json','link-flags.txt','baseline-final-snapshot.json','baseline-aux-snapshot.json','r159-owner-evidence.json'))
  units=e.get('compile_units',{})
  checks['compile_units_exact_bridge_pe']=isinstance(units,dict) and set(units)=={'bridge','pe'} and len(units)==2
  si=e.get('source_identity',{})
  checks['source_identity_exact']=sha(REPO/BRIDGE_REL)==EXPECTED_BRIDGE_CPP and sha(REPO/BRIDGE_H_REL)==EXPECTED_BRIDGE_H and sha(PE_SOURCE)==EXPECTED_PE and si.get('bridge_cpp_sha256')==EXPECTED_BRIDGE_CPP and si.get('bridge_h_sha256')==EXPECTED_BRIDGE_H and si.get('pe_source_sha256')==EXPECTED_PE and si.get('owner_object_sha256')==EXPECTED_OWNER_OBJECT and all(si.get(x) is True for x in ('bridge_cpp_match','bridge_h_match','pe_match','owner_object_match'))
  required_unit_fields={'kind','source','source_sha256','compile_cwd','template_object','command','prescan_command','prescan','compile','object','object_sha256','object_bytes','depfile','depfile_sha256','prescan_depfile','prescan_depfile_sha256','before_snapshot','after_snapshot','dependency_comparison','object_validation','ok'}
  checks['compile_unit_fields_complete']=all(isinstance(u,dict) and required_unit_fields<=set(u) for u in units.values()) if isinstance(units,dict) else False
  for kind,u in e.get('compile_units',{}).items():
   for tag,rec in [('prescan',u.get('prescan',{})),('compile',u.get('compile',{}))]:
    checks[kind+'_'+tag+'_rc0']=rec.get('rc')==0
    for stream in ('stdout','stderr'):
     try:checks[kind+'_'+tag+'_'+stream+'_sha']=sha(rec[stream])==rec.get(stream+'_sha256')
     except Exception:checks[kind+'_'+tag+'_'+stream+'_sha']=False
   checks[kind+'_actual_compile_argv_exact']=u.get('compile',{}).get('argv')==u.get('command')
   try:
    templates=json.loads(Path(ci['compile-commands.json']['copy']).read_text());tmpl=next(x for x in templates if x.get('object')==u.get('template_object'))
    expected=adjust_command(tmpl['arguments'],Path(u.get('source','/missing')),Path(u.get('object','/missing')))+['-I'+str(Path(e.get('outroot','/missing'))/'source-stage/platform')]
    checks[kind+'_compile_argv_exact_frozen_template']=u.get('command')==expected
    checks[kind+'_prescan_argv_exact_frozen_template']=u.get('prescan_command')==prescan_command(expected,Path((u.get('prescan_command') or ['/missing'])[-1]))
   except Exception:
    checks[kind+'_compile_argv_exact_frozen_template']=False;checks[kind+'_prescan_argv_exact_frozen_template']=False
   checks[kind+'_actual_prescan_argv_exact']=u.get('prescan',{}).get('argv')==u.get('prescan_command')
   checks[kind+'_source_sha']=sha(u.get('source','/missing'))==u.get('source_sha256')
   fcs=e.get('frozen_compile_sources',{}).get(kind,{});expected_cpp=EXPECTED_BRIDGE_CPP if kind=='bridge' else EXPECTED_PE
   checks[kind+'_actual_source_frozen_identity']=u.get('source')==mntify(fcs.get('frozen','/missing')) and sha(u.get('source','/missing'))==expected_cpp==fcs.get('sha256')
   try:srel,_x=canonical_project_readonly(u.get('source','/missing'),u.get('compile_cwd','/'))
   except Exception:srel=None
   checks[kind+'_actual_source_in_rawdeps']=bool(srel and srel in u.get('before_snapshot',{}).get('dependencies',{}) and srel in u.get('after_snapshot',{}).get('dependencies',{}))
   if kind=='bridge':
    hdrhits=[v for snap in ('before_snapshot','after_snapshot') for kk,v in u.get(snap,{}).get('dependencies',{}).items() if kk.endswith('/i9100_audio_provider_bridge.h')]
    checks['bridge_frozen_header_identity']=bool(hdrhits) and all(v.get('sha256')==EXPECTED_BRIDGE_H and sha(v.get('copy','/missing'))==v.get('copy_sha256')==EXPECTED_BRIDGE_H for v in hdrhits)
   checks[kind+'_object_sha']=sha(u.get('object','/missing'))==u.get('object_sha256')
   checks[kind+'_object_valid_recomputed']=object_validation(u.get('object','/missing'),kind).get('valid')
   for snapname,dkey in [('before_snapshot','prescan_depfile'),('after_snapshot','depfile')]:
    rr=dep_recheck(u.get(snapname,{}),u.get(dkey,'/missing'),u.get('compile_cwd','/'))
    checks[kind+'_'+snapname+'_rawdep_keys']=rr['keys_equal'] and rr['raw_unique_count']==rr['report_count'] and not rr['errors']
    try:checks[kind+'_'+snapname+'_dependency_copy_bytes']=all(sha(v['original'])==v['sha256'] and sha(v['copy'])==v['copy_sha256']==v['sha256'] for v in u.get(snapname,{}).get('dependencies',{}).values())
    except Exception:checks[kind+'_'+snapname+'_dependency_copy_bytes']=False
    details[kind+'_'+snapname+'_rawdep']=rr
   dc=u.get('dependency_comparison',{});checks[kind+'_dep_closure_equal']=bool(dc.get('keys_equal') and dc.get('sha_equal') and not dc.get('new_dependencies') and not dc.get('missing_after_compile') and not dc.get('changed_dependencies'))
   cmd=u.get('command') or [];checks[kind+'_arm_thumb_o1']=all(x in cmd for x in ('--target=armv7-apple-darwin','-mthumb','-O1'));checks[kind+'_no_host_hooks']=not any(any(h in x for h in HOOKS) or 'HOST_TEST' in x for x in cmd)
  l=e.get('comparison_link',{});ordered=l.get('ordered_inputs',[]);checks['ordered_886']=len(ordered)==886;checks['aux2']=len(l.get('aux_inputs',[]))==2
  checks['ordered_hashes']=all(Path(x['frozen']).is_file() and sha(x['frozen'])==x['sha256']==x['copy_sha256'] for x in ordered)
  try:
   fs=json.loads(Path(ci['baseline-final-snapshot.json']['copy']).read_text())['inputs'];au=json.loads(Path(ci['baseline-aux-snapshot.json']['copy']).read_text())['inputs']
   pehits=[x for x in fs if 'AppleARMPE.cpp.cpo' in Path(x.get('frozen','')).name or 'AppleARMPE.cpp.cpo' in Path(x.get('source','')).name]
   checks['baseline884_frozen_rebuilt']=len(fs)==884 and len(pehits)==1 and pehits[0]['index']==l.get('baseline_pe_slot')==817 and pehits[0]['sha256']=='042b108f440fd853c947b5d87de92dc04930f8ca1f4c4e2b3d8dfe4e9aff35ad'
   checks['baseline_order_sha_exact']=all(ordered[x['index']].get('sha256')==x['sha256'] and ordered[x['index']].get('baseline_source')==x.get('source') for x in fs if x['index']!=817) and len([x for x in ordered[:884] if x.get('replacement_kind')=='baseline'])==883
   checks['aux2_frozen_exact']=len(au)==2 and len(l.get('aux_inputs',[]))==2 and all(l['aux_inputs'][x['index']].get('sha256')==x['sha256'] and l['aux_inputs'][x['index']].get('baseline_source')==x.get('source') for x in au)
  except Exception:
   checks['baseline884_frozen_rebuilt']=False;checks['baseline_order_sha_exact']=False;checks['aux2_frozen_exact']=False
  pe_repl=[x for x in ordered if x.get('replacement_kind')=='staged-pe'];owner=[x for x in ordered if x.get('replacement_kind')=='r159-owner'];bridge=[x for x in ordered if x.get('replacement_kind')=='new-bridge']
  checks['unique_pe_replacement']=len(pe_repl)==1 and pe_repl[0].get('index')==l.get('baseline_pe_slot')
  checks['owner_index884']=len(owner)==1 and owner[0].get('index')==884 and owner[0].get('sha256')==EXPECTED_OWNER_OBJECT
  checks['bridge_index885']=len(bridge)==1 and bridge[0].get('index')==885
  checks['ordered_slot_object_sha_binding']=bool(pe_repl and owner and bridge and pe_repl[0].get('sha256')==units.get('pe',{}).get('object_sha256') and owner[0].get('sha256')==EXPECTED_OWNER_OBJECT and bridge[0].get('sha256')==units.get('bridge',{}).get('object_sha256'))
  try:
   lines=Path(l.get('final_filelist','/missing')).read_text().splitlines();checks['filelist_exact_order']=lines==[x['frozen_mnt'] for x in ordered]
  except Exception:checks['filelist_exact_order']=False
  checks['link_actual_argv_exact']=l.get('run',{}).get('argv')==l.get('command');checks['link_rc0']=l.get('run',{}).get('rc')==0
  try:
   lc=l.get('command') or [];checks['link_filelist_output_aux_operands']=('-filelist' in lc and lc[lc.index('-filelist')+1]==mntify(l.get('final_filelist','/missing')) and '-o' in lc and lc[lc.index('-o')+1]==mntify(l.get('kernel','/missing')) and all(x.get('frozen_mnt') in lc for x in l.get('aux_inputs',[])))
   checks['link_explicit_bridge_u_symbols']=all('-Wl,-u,'+x in lc for x in BRIDGE_APIS)
   flags=shlex.split(Path(ci['link-flags.txt']['copy']).read_text().strip().splitlines()[-1]);uargs=[]
   for sym in BRIDGE_APIS:uargs+=['-Wl,-u,'+sym]
   expected_link=flags+uargs+['-filelist',mntify(l.get('final_filelist','/missing'))]+[x.get('frozen_mnt') for x in l.get('aux_inputs',[])]+['-o',mntify(l.get('kernel','/missing'))]
   checks['link_command_exact_frozen_template']=lc==expected_link
  except Exception:checks['link_filelist_output_aux_operands']=False;checks['link_explicit_bridge_u_symbols']=False;checks['link_command_exact_frozen_template']=False
  kern=Path(l.get('kernel','/missing'));ks=kernel_summary(kern) if kern.is_file() else {}
  checks['kernel_sha']=kern.is_file() and sha(kern)==l.get('kernel_sha256')
  checks['kernel_macho_arm_executable']=bool(ks.get('macho32') and ks.get('parse_valid') and ks.get('cputype_arm12') and ks.get('filetype')==2)
  checks['kernel_bridge_defined']=isinstance(ks.get('bridge_defined'),dict) and set(ks['bridge_defined'])==set(BRIDGE_APIS) and len(ks['bridge_defined'])==len(BRIDGE_APIS) and all(v is True for v in ks['bridge_defined'].values())
  reqmaps={'owner_defined':set(OWNER_APIS),'provider_defined':set(PROVIDER_REFS),'integration_defined':set(INTEGRATION_REFS),'pe_defined':set(PE_METHODS)}
  checks['kernel_owner_provider_pe_defined']=all(isinstance(ks.get(k),dict) and set(ks[k])==want and len(ks[k])==len(want) and all(v is True for v in ks[k].values()) for k,want in reqmaps.items())
  checks['kernel_no_host_hooks']=not ks.get('host_hooks')
  details['kernel_recomputed']={k:ks.get(k) for k in ('symbol_count','bridge_defined','owner_defined','provider_defined','pe_defined','host_hooks')}
 except Exception as ex:
  print('AUDIO-BRIDGE-PE-ARM-VERIFY-FAIL',repr(ex));return 1
 ok=all(checks.values());print('AUDIO-BRIDGE-PE-ARM-VERIFY-'+('PASS' if ok else 'FAIL'),json.dumps({'checks':checks,'details':details},sort_keys=True))
 return 0 if ok else 1

def main(argv=None,out_root=None):
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--out-root');ap.add_argument('--verify-report');ap.add_argument('--verify-object');ap.add_argument('--object-kind')
 a=ap.parse_args(argv)
 if a.verify_report:return verify_report(a.verify_report)
 if a.verify_object:return verify_object_mode(a.verify_object,a.object_kind)
 try:round_id,round_dir,task=validate_context(out_root or a.out_root)
 except Exception as e:print('AUDIO-BRIDGE-PE-ARM-CHECK-REFUSED',e);return 2
 stamp=time.strftime('%Y%m%dT%H%M%SZ',time.gmtime())+'-'+str(os.getpid())
 out=round_dir/('bridge-pe-arm-work-'+stamp);out.mkdir(parents=False,exist_ok=False)
 logs=out/'logs';objects=out/'objects';stage=out/'source-stage';depcopy=out/'dependency-copy';frozen=out/'frozen-final';faux=out/'frozen-aux';controls=out/'frozen-controls'
 for d in (logs,objects,stage,depcopy,frozen,faux,controls):d.mkdir(parents=True,exist_ok=True)
 ev={'round':round_id,'started_utc':utc(),'outroot':str(out),'zero_delete':True,'host_rebuild':False,'result':'INCOMPLETE','violations':[],'boundary':'comparison kernel only; not current mainline; not zImage; NOT_DEPLOYABLE'}
 try:
  for required in (TEMPLATE,LINKFLAGS,BASE/'frozen-final/snapshot.json',BASE/'frozen-aux/snapshot.json',PE_SOURCE,R159_OWNER_OBJECT,R159_EVIDENCE):
   if not required.is_file():raise RuntimeError('required control missing '+str(required))
  liveb=REPO/BRIDGE_REL;livebh=REPO/BRIDGE_H_REL
  ev['source_identity']={'bridge_cpp_sha256':sha(liveb),'bridge_cpp_expected':EXPECTED_BRIDGE_CPP,'bridge_cpp_match':sha(liveb)==EXPECTED_BRIDGE_CPP,'bridge_h_sha256':sha(livebh),'bridge_h_expected':EXPECTED_BRIDGE_H,'bridge_h_match':sha(livebh)==EXPECTED_BRIDGE_H,'pe_source_sha256':sha(PE_SOURCE),'pe_source_expected':EXPECTED_PE,'pe_match':sha(PE_SOURCE)==EXPECTED_PE,'owner_object_sha256':sha(R159_OWNER_OBJECT),'owner_object_expected':EXPECTED_OWNER_OBJECT,'owner_object_match':sha(R159_OWNER_OBJECT)==EXPECTED_OWNER_OBJECT}
  if not all(v for k,v in ev['source_identity'].items() if k.endswith('_match')):raise RuntimeError('source identity mismatch')
  (stage/'controls').mkdir(parents=True)
  ev['control_inputs']={}
  for n,p in [('compile-commands.json',TEMPLATE),('link-flags.txt',LINKFLAGS),('baseline-final-snapshot.json',BASE/'frozen-final/snapshot.json'),('baseline-aux-snapshot.json',BASE/'frozen-aux/snapshot.json'),('r159-owner-evidence.json',R159_EVIDENCE)]:
   cp=stage/'controls'/n;write(cp,p.read_bytes());ev['control_inputs'][n]={'original':str(p),'copy':str(cp),'sha256':sha(p),'copy_sha256':sha(cp),'bytes':p.stat().st_size}
  platform_files=[]
  for p in sorted(PLATFORM.iterdir()):
   if p.is_file() and p.suffix in ('.h','.cpp'):
    dst=stage/'platform'/p.name;write(dst,p.read_bytes());platform_files.append({'source':str(p),'stage':str(dst),'sha256':sha(p),'bytes':p.stat().st_size})
  ev['platform_stage_count']=len(platform_files)
  bridge_src=stage/'platform/i9100_audio_provider_bridge.cpp';pe_src=stage/'pe/AppleARMPE.cpp';write(pe_src,PE_SOURCE.read_bytes())
  ev['frozen_compile_sources']={'bridge':{'source':str(liveb),'frozen':str(bridge_src),'sha256':sha(bridge_src)},'pe':{'source':str(PE_SOURCE),'frozen':str(pe_src),'sha256':sha(pe_src)}}
  cwd=BUILD/'iokit/RELEASE';env=dict(os.environ);env['PATH']=str(ROOT/'assets/i9100-toolchain/bin')+':'+env.get('PATH','')
  env.update(TC=str(ROOT/'assets/i9100-toolchain'),SDKROOT='/',LD64_WRAPPER=str(ROOT/'assets/i9100-toolchain/bin/ld64'),SRCROOT=str(REPO),OBJROOT=str(REPO/'BUILD/obj'),SYMROOT=str(REPO/'BUILD/sym'),DSTROOT=str(REPO/'BUILD/dst'),KERNEL_CONFIG='RELEASE',ARCH_CONFIG='ARM',MACHINE_CONFIG='EXYNOS4210_I9100',TARGET_CONFIGS='RELEASE ARM EXYNOS4210_I9100',TARGET=str(BUILD))
  gc={};units={}
  units['bridge']=compile_one('bridge',bridge_src,'iokit/IOS7I9100SDMMC.cpo',objects/'i9100_audio_provider_bridge.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  units['pe']=compile_one('pe',pe_src,'iokit/AppleARMPE.cpo',objects/'AppleARMPE.cpp.cpo',logs,cwd,env,depcopy,gc,stage)
  ev['compile_units']=units;ev['dependency_copy_count']=len(gc)
  bad=[k for k,u in units.items() if not u.get('ok')]
  if bad:
   ev['violations'].append('compile-validation:'+','.join(bad));raise RuntimeError('real ARM compile validation failed '+','.join(bad))
  fsnap=json.loads((stage/'controls/baseline-final-snapshot.json').read_text());asnap=json.loads((stage/'controls/baseline-aux-snapshot.json').read_text())
  if len(fsnap['inputs'])!=884 or len(asnap['inputs'])!=2:raise RuntimeError('baseline input counts mismatch')
  pehits=[x for x in fsnap['inputs'] if 'AppleARMPE.cpp.cpo' in Path(x['frozen']).name or 'AppleARMPE.cpp.cpo' in Path(x.get('source','')).name]
  if len(pehits)!=1:raise RuntimeError('baseline AppleARMPE slot not unique')
  peslot=pehits[0]['index'];ordered=[]
  for x in fsnap['inputs']:
   if x['index']==peslot:
    dst=frozen/(str(x['index']).zfill(4)+'-AppleARMPE.cpp.cpo');rec=freeze_copy(units['pe']['object'],dst,sha(units['pe']['object']));rec.update(index=x['index'],baseline_source=x['source'],baseline_sha256=x['sha256'],replacement_kind='staged-pe',replaces_baseline_object=True)
   else:
    dst=frozen/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1]);rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x['source'],replacement_kind='baseline')
   ordered.append(rec)
  odst=frozen/'0884-i9100_audio_platform_owner.cpp.cpo';orec=freeze_copy(R159_OWNER_OBJECT,odst,EXPECTED_OWNER_OBJECT);orec.update(index=884,baseline_source=str(R159_OWNER_OBJECT),replacement_kind='r159-owner');ordered.append(orec)
  bdst=frozen/'0885-i9100_audio_provider_bridge.cpp.cpo';brec=freeze_copy(units['bridge']['object'],bdst,sha(units['bridge']['object']));brec.update(index=885,baseline_source=None,replacement_kind='new-bridge');ordered.append(brec)
  aux=[]
  for x in asnap['inputs']:
   dst=faux/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1]);rec=freeze_copy(x['frozen'],dst,x['sha256']);rec.update(index=x['index'],baseline_source=x['source']);aux.append(rec)
  if sum(1 for x in ordered if x['replacement_kind']=='baseline' and x['baseline_match'])!=883 or sum(1 for x in aux if x['baseline_match'])!=2:ev['violations'].append('baseline-copy-drift')
  providers={}
  for rec in ordered:
   for s in macho_symbols(rec['frozen']).get('symbols',[]):
    if s['name'] in PROVIDER_REFS+INTEGRATION_REFS and s['defined'] and s['name'] not in providers:providers[s['name']]={'index':rec['index'],'input':rec['frozen'],'sha256':rec['sha256']}
  missing=[x for x in PROVIDER_REFS+INTEGRATION_REFS if x not in providers]
  final_list=out/'link.filelist';text(final_list,'\n'.join(x['frozen_mnt'] for x in ordered)+'\n')
  flags=shlex.split((stage/'controls/link-flags.txt').read_text().strip().splitlines()[-1]);kernel=out/'mach_kernel-bridge-pe.sys';auxargs=[x['frozen_mnt'] for x in aux]
  uargs=[]
  for sym in BRIDGE_APIS:uargs+=['-Wl,-u,'+sym]
  linkcmd=flags+uargs+['-filelist',mntify(final_list)]+auxargs+['-o',mntify(kernel)]
  lr=run(linkcmd,BUILD,logs,'bridge-pe-comparison-link',env);ks=kernel_summary(kernel)
  ev['comparison_link']={'baseline_source':str(BASE),'baseline_pe_slot':peslot,'baseline_pe_object_sha256':pehits[0]['sha256'],'ordered_inputs':ordered,'ordered_input_count':len(ordered),'aux_inputs':aux,'final_filelist':str(final_list),'final_filelist_sha256':sha(final_list),'baseline_providers':providers,'missing_baseline_providers':missing,'command':linkcmd,'u_retention':'explicit -Wl,-u for seven public bridge APIs from first command because no production caller exists yet','run':lr,'kernel':str(kernel),'kernel_exists':kernel.exists(),'kernel_sha256':sha(kernel) if kernel.exists() else None,'kernel_bytes':kernel.stat().st_size if kernel.exists() else 0,'kernel_symbols':ks}
  okkern=bool(kernel.exists() and ks.get('macho32') and ks.get('cputype_arm12') and ks.get('filetype')==2 and all(ks.get('bridge_defined',{}).values()) and all(ks.get('owner_defined',{}).values()) and all(ks.get('provider_defined',{}).values()) and all(ks.get('integration_defined',{}).values()) and all(ks.get('pe_defined',{}).values()) and not ks.get('host_hooks'))
  if lr['rc'] or not kernel.exists() or len(ordered)!=886 or len(aux)!=2 or missing or not okkern:ev['violations'].append('comparison-link-validation')
  ev['result']='PASS' if not ev['violations'] else 'FAIL'
 except Exception as e:
  ev['result']='FAIL';ev['error']=repr(e);ev['violations'].append('exception')
 ev['finished_utc']=utc();text(out/'audio-bridge-pe-arm-evidence.json',json.dumps(ev,indent=1,sort_keys=True)+'\n')
 print('AUDIO-BRIDGE-PE-ARM-CHECK-'+ev['result']);print('EVIDENCE',out)
 return 0 if ev['result']=='PASS' else 1
if __name__=='__main__':sys.exit(main())
