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
OWNER_REL='iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_platform_owner.cpp'
OWNER_H_REL='iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_platform_owner.h'
BASELINE_OWNER_CPP='8aced187bfe9732722881ad9b5d1012ada6078cda019763ef6cea358e601669a'
EXPECTED_OWNER_CPP='d890570901a4dd614275619f0d3eea72bf1e6b400d10527a6a25ded5e7fc1267'
EXPECTED_OWNER_H='1baae6e87103d3fc7c01f93467ff11e514a821e088a93683133f15167696ec53'
OWNER_COMMIT='84c3cb11eb3fba622e3a848c3082c24316b2de93'
REQUIRED_SCOPE={'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_audio_platform_owner.cpp','port-tests/check_i9100_audio_platform_owner_arm.py','port-tests/i9100_audio_platform_owner_arm.json','port-tests/i9100_audio_platform_owner.json'}
APIS=['_i9100_audio_platform_owner_open','_i9100_audio_platform_owner_status','_i9100_audio_platform_owner_close','_i9100_audio_platform_owner_service_retain']
REFS=['_i9100_audio_board_open','_i9100_audio_board_close','_i9100_audio_user_device_create','_i9100_audio_user_device_destroy','_i9100_peripheral_parent_borrow','_i9100_peripheral_parent_release','_i9100_peripheral_native_irqs']
HOOK='i9100_audio_owner_model_hook'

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
 if len(b)<28 or struct.unpack_from('<I',b,0)[0]!=0xfeedface:return {'macho32':False,'symbols':[]}
 magic,cputype,subtype,filetype,ncmds,sizeofcmds,flags=struct.unpack_from('<7I',b,0)
 pos=28;symoff=nsyms=stroff=strsize=0
 for _ in range(ncmds):
  if pos+8>len(b):break
  cmd,sz=struct.unpack_from('<II',b,pos)
  if cmd==2 and sz>=24:symoff,nsyms,stroff,strsize=struct.unpack_from('<4I',b,pos+8)
  pos+=sz
 syms=[]
 if symoff and nsyms and stroff:
  for i in range(min(nsyms,250000)):
   off=symoff+i*12
   if off+12>len(b):break
   n_strx,n_type,n_sect,n_desc,n_value=struct.unpack_from('<IBBHI',b,off)
   if n_strx and stroff+n_strx<len(b):
    end=b.find(b'\0',stroff+n_strx,min(len(b),stroff+n_strx+512))
    if end>0:
     name=b[stroff+n_strx:end].decode('utf-8','replace')
     syms.append({'name':name,'type':n_type,'sect':n_sect,'desc':n_desc,'value':n_value,'external':bool(n_type&1),'defined':bool(n_type&0x0e)})
 return {'macho32':True,'cputype':cputype,'cputype_arm12':cputype==12,'cpusubtype':subtype,'filetype':filetype,'ncmds':ncmds,'sizeofcmds':sizeofcmds,'flags':flags,'symbols':syms,'symbol_count':len(syms),'symbols_sha256':sha_bytes(('\n'.join(x['name'] for x in syms)+'\n').encode())}
def object_validation(path):
 m=macho_symbols(path);names={x['name'] for x in m.get('symbols',[])}
 defined={x['name'] for x in m.get('symbols',[]) if x['external'] and x['defined']}
 undef={x['name'] for x in m.get('symbols',[]) if x['external'] and not x['defined']}
 result={'macho32':m.get('macho32'),'cputype_arm12':m.get('cputype_arm12'),'filetype':m.get('filetype'),'symbol_count':m.get('symbol_count'),'symbols_sha256':m.get('symbols_sha256'),'api_defined':{x:x in defined for x in APIS},'required_references':{x:x in undef for x in REFS},'model_hook_symbols':sorted(x for x in names if HOOK in x)}
 result['valid']=bool(result['macho32'] and result['cputype_arm12'] and result['filetype']==1 and all(result['api_defined'].values()) and all(result['required_references'].values()) and not result['model_hook_symbols'])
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
def verify_object_mode(path):
 p=Path(path);v=object_validation(p) if p.is_file() else {'valid':False,'error':'missing'}
 out=dict(path=str(p),sha256=sha(p) if p.is_file() else None,bytes=p.stat().st_size if p.is_file() else 0,validation=v)
 print('OWNER-OBJECT-VERIFY-'+('PASS' if v.get('valid') else 'FAIL'),json.dumps(out,sort_keys=True))
 return 0 if v.get('valid') else 1
def verify_report(path):
 try:
  p=Path(path);e=json.loads(p.read_text());checks={};details={}
  u=e.get('owner_compile',{});l=e.get('comparison_link',{})
  verifier_round=os.environ.get('I9100_RELAY_ROUND','')
  checks['report_pass']=e.get('result')=='PASS'
  checks['producer_round_r159']=e.get('round')=='R159'
  checks['verifier_round_current_canonical']=bool(re.fullmatch(r'R[0-9]{3}',verifier_round))
  checks['producer_verifier_distinct']=e.get('round')=='R159' and verifier_round!='R159' and checks['verifier_round_current_canonical']
  details['producer_round']=e.get('round');details['verifier_round']=verifier_round
  outroot_norm=norm_report_path(e.get('outroot','/missing'))
  parent_norm=project_norm_string(os.path.realpath(str(p.parent)))
  checks['artifact_root_matches_report']=outroot_norm==parent_norm
  checks['artifact_root_producer_round']=outroot_norm.startswith('/root/i9100d/_relay/rounds/R159/')
  details['artifact_root_recomputed']=outroot_norm
  for tag,rec in [('prescan',u.get('prescan',{})),('compile',u.get('compile',{})),('link',l.get('run',{}))]:
   checks[tag+'_rc0']=rec.get('rc')==0
   for stream in ('stdout','stderr'):
    fp=rec.get(stream);hk=stream+'_sha256'
    try:checks[tag+'_'+stream+'_sha']=fp is not None and sha(fp)==rec.get(hk)
    except Exception:checks[tag+'_'+stream+'_sha']=False
  checks['compile_argv_sha']=sha_bytes(json.dumps(u.get('command')).encode())==u.get('command_sha256')
  ci=e.get('control_inputs',{})
  checks['frozen_compile_link_controls']=all(k in ci and sha(ci[k]['copy'])==ci[k]['copy_sha256']==ci[k]['sha256'] for k in ('compile_commands','link_flags','baseline_final_snapshot','baseline_aux_snapshot'))
  try:
   templates=json.loads(Path(ci['compile_commands']['copy']).read_text())
   tmpl=next(x for x in templates if x.get('object')=='iokit/IOS7I9100SDMMC.cpo')
   expected=adjust_command(tmpl['arguments'],Path(u.get('source','/missing')),Path(u.get('object','/missing')))
   expected+=['-I'+str(Path(e.get('outroot','/missing'))/'source-stage/platform')]
   predf=Path(u.get('prescan_command',['/missing'])[-1]) if u.get('prescan_command') else Path('/missing')
   expected_pre=prescan_command(expected,predf)
   checks['compile_argv_exact_frozen_template']=u.get('command')==expected
   checks['prescan_argv_exact_frozen_template']=u.get('prescan_command')==expected_pre
  except Exception:
   checks['compile_argv_exact_frozen_template']=False;checks['prescan_argv_exact_frozen_template']=False
  cmd=u.get('command') or []
  # F65: the producer's reconstructed command is evidence only when the
  # actual subprocess argv records are bound to it byte-for-byte (and remain
  # equivalent after explicit project alias normalization).  Keep both raw
  # values in details so a normalized alias can never erase the original.
  def norm_argv(argv,cwd):
   out=[]
   for x in argv or []:
    y=str(x)
    if y.startswith('/'):
     z=project_norm_string(y)
     if not z.startswith('/root/i9100d/') and not posixpath.isabs(z):
      z=project_norm_string(posixpath.join(str(cwd or ''),y))
     out.append(z)
    else:out.append(y)
   return out
  run_bindings={}
  for tag,expect,rec in [('compile',cmd,u.get('compile',{})),('prescan',u.get('prescan_command') or [],u.get('prescan',{})),('link',l.get('command') or [],l.get('run',{}))]:
   actual=rec.get('argv') or []
   raw_exact=actual==expect
   nactual=norm_argv(actual,rec.get('cwd'));nexpect=norm_argv(expect,rec.get('cwd'))
   alias_equal=nactual==nexpect
   checks[tag+'_actual_run_argv_exact_recomputed_command']=bool(raw_exact)
   checks[tag+'_actual_run_argv_project_alias_consistent']=bool(raw_exact or alias_equal)
   run_bindings[tag]={'actual_len':len(actual),'expected_len':len(expect),'raw_exact':raw_exact,'alias_equal':alias_equal,
    'actual_argv':actual,'expected_argv':expect,'normalized_actual':nactual,'normalized_expected':nexpect}
  details['actual_run_argv_bindings']=run_bindings
  checks['compile_required_flags']=('--target=armv7-apple-darwin' in cmd) and ('-mthumb' in cmd) and ('-O1' in cmd) and ('-MD' in cmd)
  checks['compile_no_model_hook']=not any('I9100_AUDIO_OWNER_MODEL_HOOK' in x for x in cmd)
  try:
   checks['compile_object_operand']=cmd[cmd.index('-o')+1]==u.get('object')
   checks['compile_source_operand']=u.get('source') in cmd
   mfidx=len(cmd)-1-cmd[::-1].index('-MF');checks['compile_depfile_operand']=cmd[mfidx+1]==u.get('depfile')
  except Exception:
   checks['compile_object_operand']=False;checks['compile_source_operand']=False;checks['compile_depfile_operand']=False
  badinc=[]
  for x in cmd:
   if x.startswith('-I'):
    inc=x[2:]
    if inc and inc!='.':
     n=project_norm_string(inc)
     if not n.startswith('/root/i9100d/'):badinc.append(inc)
  checks['compile_include_closure_project_bound']=not badinc and not any(x.startswith('-I/usr/include') or x.startswith('-I/usr/local/include') for x in cmd)
  details['compile_include_outside_project']=badinc
  try:
   cwdn=project_norm_string(u.get('compile_cwd',''))
   checks['compile_cwd_bound']=cwdn.endswith('/xnu-S2I9100/BUILD/obj/RELEASE_ARM_EXYNOS4210_I9100/iokit/RELEASE') and project_norm_string(u.get('compile',{}).get('cwd',''))==cwdn and project_norm_string(u.get('prescan',{}).get('cwd',''))==cwdn
  except Exception:checks['compile_cwd_bound']=False
  times={
   'prescan_started':parse_utc_ns(u.get('prescan',{}).get('started_utc')),
   'prescan_ended':parse_utc_ns(u.get('prescan',{}).get('ended_utc')),
   'capture_started':parse_utc_ns(u.get('before_snapshot',{}).get('capture_started_utc')),
   'capture_complete':parse_utc_ns(u.get('before_snapshot',{}).get('capture_complete_utc_before_compile')),
   'compile_started':parse_utc_ns(u.get('before_snapshot',{}).get('compile_started_utc')),
   'compile_ended':parse_utc_ns(u.get('compile',{}).get('ended_utc'))}
  order=['prescan_started','prescan_ended','capture_started','capture_complete','compile_started','compile_ended']
  checks['precompile_time_fields_parseable']=all(times[k] is not None for k in order)
  checks['precompile_capture_order']=checks['precompile_time_fields_parseable'] and all(times[order[i]]<times[order[i+1]] for i in range(len(order)-1)) and times['compile_started']==parse_utc_ns(u.get('compile',{}).get('started_utc'))
  details['precompile_times_ns']={k:times[k] for k in order}
  try:checks['source_sha']=sha(u.get('source'))==u.get('source_sha256')==EXPECTED_OWNER_CPP
  except Exception:checks['source_sha']=False
  deps=u.get('before_snapshot',{}).get('dependencies',{})
  depok=True;copycount=0
  for rel,rec in deps.items():
   try:
    copycount+=1;depok=depok and sha(rec['copy'])==rec['sha256']==rec['copy_sha256'] and Path(rec['copy']).stat().st_size==rec['bytes']
   except Exception:depok=False
  checks['dependency_copy_count']=copycount==u.get('dependency_copy_count') and copycount>0
  checks['dependency_copy_bytes']=depok
  before=u.get('before_snapshot',{}).get('dependencies',{});after=u.get('after_snapshot',{}).get('dependencies',{})
  checks['dependency_keyset_equal_recomputed']=set(before)==set(after)
  checks['dependency_sha_equal_recomputed']=set(before)==set(after) and all(before[k].get('sha256')==after[k].get('sha256') for k in before)
  try:
   depfile=Path(u.get('depfile','/missing'))
   predf=Path(u.get('prescan_command',['/missing'])[-1]) if u.get('prescan_command') else Path('/missing')
   checks['raw_depfile_sha']=depfile.is_file() and sha(depfile)==u.get('depfile_sha256')
   checks['raw_prescan_depfile_sha']=predf.is_file() and sha(predf)==u.get('prescan_depfile_sha256')
   rp=depkeys_readonly(predf,u.get('compile_cwd','')) if predf.is_file() else {'keys':set(),'errors':['missing'],'token_count':0,'unique_count':0}
   rc=depkeys_readonly(depfile,u.get('compile_cwd','')) if depfile.is_file() else {'keys':set(),'errors':['missing'],'token_count':0,'unique_count':0}
   details['raw_prescan_dependency_count']=rp['unique_count'];details['raw_compile_dependency_count']=rc['unique_count'];details['raw_dependency_token_counts']={'prescan':rp['token_count'],'compile':rc['token_count']}
   checks['raw_dep_tokens_resolved']=not rp['errors'] and not rc['errors'] and rp['unique_count']>0 and rc['unique_count']>0
   checks['raw_prescan_keyset_matches_report']=rp['keys']==set(before)
   checks['raw_compile_keyset_matches_report']=rc['keys']==set(after)
   checks['raw_prescan_compile_keysets_equal']=rp['keys']==rc['keys']
  except Exception:
   checks['raw_depfile_sha']=False;checks['raw_prescan_depfile_sha']=False;checks['raw_dep_tokens_resolved']=False;checks['raw_prescan_keyset_matches_report']=False;checks['raw_compile_keyset_matches_report']=False;checks['raw_prescan_compile_keysets_equal']=False
  try:
   scopy=Path(outroot_norm)/'dependency-copy'/OWNER_REL
   checks['explicit_source_copy_sha']=scopy.is_file() and sha(scopy)==u.get('source_copy_sha256')==EXPECTED_OWNER_CPP
  except Exception:checks['explicit_source_copy_sha']=False
  hkeys=[k for k in before if k.endswith('/i9100_audio_platform_owner.h')]
  try:checks['owner_header_copy_sha']=len(hkeys)==1 and sha(before[hkeys[0]]['copy'])==before[hkeys[0]]['sha256']==EXPECTED_OWNER_H
  except Exception:checks['owner_header_copy_sha']=False
  details['owner_header_dependency_key']=hkeys
  obj=Path(u.get('object','/missing'));ov=object_validation(obj) if obj.is_file() else {'valid':False}
  checks['object_sha']=obj.is_file() and sha(obj)==u.get('object_sha256') and obj.stat().st_size==u.get('object_bytes')
  checks['object_macho_arm_recomputed']=bool(ov.get('valid'))
  details['object_validation_recomputed']=ov
  fsnap=json.loads((BASE/'frozen-final/snapshot.json').read_text());asnap=json.loads((BASE/'frozen-aux/snapshot.json').read_text())
  ordered=l.get('ordered_inputs',[]);aux=l.get('aux_inputs',[])
  inputok=len(ordered)==885;baseok=len(ordered)==885
  for i,x in enumerate(ordered[:884]):
   try:
    expect=fsnap['inputs'][i];fp=Path(x['frozen']);actual=sha(fp) if fp.is_file() else 'missing'
    good=x.get('index')==i and actual==x.get('sha256')==expect.get('sha256')==x.get('copy_sha256') and fp.stat().st_size==x.get('bytes')==expect.get('bytes')
    baseok=baseok and good
   except Exception:baseok=False
  try:
   ox=ordered[884];of=Path(ox['frozen']);inputok=inputok and ox.get('index')==884 and ox.get('added_owner_object') is True and of.is_file() and sha(of)==ox.get('sha256')==u.get('object_sha256')
  except Exception:inputok=False
  checks['ordered_inputs_885']=len(ordered)==885
  checks['baseline_884_bytes_order_recomputed']=bool(baseok)
  checks['owner_input_bound_recomputed']=bool(inputok)
  auxok=len(aux)==2
  for i,x in enumerate(aux):
   try:
    expect=asnap['inputs'][i];fp=Path(x['frozen']);auxok=auxok and x.get('index')==i and fp.is_file() and sha(fp)==x.get('sha256')==expect.get('sha256')==x.get('copy_sha256')
   except Exception:auxok=False
  checks['aux_2_bytes_order_recomputed']=bool(auxok)
  try:
   lines=Path(l.get('final_filelist','/missing')).read_text().splitlines();checks['filelist_order_recomputed']=lines==[x.get('frozen_mnt') for x in ordered] and sha(l['final_filelist'])==l.get('final_filelist_sha256')
  except Exception:checks['filelist_order_recomputed']=False
  try:
   lcmd=l.get('command') or [];largv=l.get('run',{}).get('argv') or []
   fl=mntify(l.get('final_filelist','/missing'))
   checks['link_filelist_operand_recomputed']='-filelist' in lcmd and lcmd[lcmd.index('-filelist')+1]==fl and largv==lcmd
   auxmnt=[x.get('frozen_mnt') for x in l.get('aux_inputs',[])]
   checks['link_aux_operands_recomputed']=len(auxmnt)==2 and all(x in lcmd for x in auxmnt)
   checks['link_output_operand_recomputed']='-o' in lcmd and lcmd[lcmd.index('-o')+1]==mntify(l.get('kernel','/missing'))
  except Exception:
   checks['link_filelist_operand_recomputed']=False;checks['link_aux_operands_recomputed']=False;checks['link_output_operand_recomputed']=False
  providers={}
  if len(ordered)>=884:
   for rec in ordered[:884]:
    try:
     for sym in macho_symbols(rec['frozen']).get('symbols',[]):
      if sym['name'] in REFS and sym['external'] and sym['defined'] and sym['name'] not in providers:providers[sym['name']]={'index':rec['index'],'input':rec['frozen'],'sha256':rec['sha256']}
    except Exception:pass
  checks['baseline_providers_recomputed']=all(x in providers for x in REFS)
  details['baseline_providers_recomputed']=providers
  kern=Path(l.get('kernel','/missing'));km=macho_symbols(kern) if kern.is_file() else {'macho32':False,'symbols':[]};names={x['name'] for x in km.get('symbols',[])}
  checks['kernel_sha']=kern.is_file() and sha(kern)==l.get('kernel_sha256') and kern.stat().st_size==l.get('kernel_bytes')
  checks['kernel_macho_executable_recomputed']=bool(km.get('macho32') and km.get('cputype_arm12') and km.get('filetype')==2)
  checks['kernel_api_symbols_recomputed']=all(any(y['name']==x and y['defined'] for y in km.get('symbols',[])) for x in APIS)
  checks['kernel_provider_symbols_recomputed']=all(any(y['name']==x and y['defined'] for y in km.get('symbols',[])) for x in REFS)
  details['kernel_symbol_count_recomputed']=km.get('symbol_count');details['kernel_api_present']={x:x in names for x in APIS};details['kernel_provider_present']={x:x in names for x in REFS};details['kernel_api_defined']={x:any(y['name']==x and y['defined'] for y in km.get('symbols',[])) for x in APIS};details['kernel_provider_defined']={x:any(y['name']==x and y['defined'] for y in km.get('symbols',[])) for x in REFS}
 except Exception as ex:
  print('AUDIO-OWNER-ARM-VERIFY-FAIL',repr(ex));return 1
 ok=all(checks.values());print('AUDIO-OWNER-ARM-VERIFY-'+('PASS' if ok else 'FAIL'),json.dumps({'checks':checks,'details':details},sort_keys=True))
 return 0 if ok else 1
def freeze_copy(src,dst,expected=None):
 data=Path(src).read_bytes();write(dst,data)
 return {'source':str(src),'frozen':str(dst),'frozen_mnt':mntify(dst),'bytes':len(data),'sha256':sha_bytes(data),'copy_sha256':sha(dst),'expected_sha256':expected,'baseline_match':expected==sha_bytes(data)}
def main(argv=None,out_root=None):
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--out-root');ap.add_argument('--verify-report');ap.add_argument('--verify-object')
 a=ap.parse_args(argv)
 if a.verify_report:return verify_report(a.verify_report)
 if a.verify_object:return verify_object_mode(a.verify_object)
 try:round_id,round_dir,task=validate_context(out_root or a.out_root)
 except Exception as e:
  print('AUDIO-OWNER-ARM-CHECK-REFUSED',e);return 2
 stamp=time.strftime('%Y%m%dT%H%M%SZ',time.gmtime())+'-'+str(os.getpid())
 out=round_dir/('owner-arm-work-'+stamp);out.mkdir(parents=False,exist_ok=False)
 logs=out/'logs';objects=out/'objects';stage=out/'source-stage';depcopy=out/'dependency-copy';frozen=out/'frozen-final';faux=out/'frozen-aux';controls=out/'frozen-controls'
 for d in (logs,objects,stage,depcopy,frozen,faux,controls):d.mkdir(parents=True,exist_ok=True)
 ev={'round':round_id,'started_utc':utc(),'outroot':str(out),'zero_delete':True,'host_rebuild':False,'result':'INCOMPLETE','violations':[],'baseline':{'path':str(BASE),'sha256':sha(BASE/'arm-chain-evidence.json')}}
 try:
  for required in (TEMPLATE,LINKFLAGS,BASE/'frozen-final/snapshot.json',BASE/'frozen-aux/snapshot.json'):
   if not required.is_file():raise RuntimeError('required control missing '+str(required))
  live=REPO/OWNER_REL;liveh=REPO/OWNER_H_REL
  ev['owner_source_identity']={'baseline_commit':OWNER_COMMIT,'baseline_owner_cpp_sha256':BASELINE_OWNER_CPP,'candidate_owner_cpp_sha256':sha(live),'candidate_owner_cpp_expected':EXPECTED_OWNER_CPP,'candidate_owner_cpp_match':sha(live)==EXPECTED_OWNER_CPP,'candidate_differs_from_baseline':sha(live)!=BASELINE_OWNER_CPP,'owner_h_sha256':sha(liveh),'owner_h_expected':EXPECTED_OWNER_H,'owner_h_match':sha(liveh)==EXPECTED_OWNER_H,'semantic_delta':'UINT32_MAX comparison replaced by explicit uint32_t all-ones expression only'}
  if not (ev['owner_source_identity']['candidate_owner_cpp_match'] and ev['owner_source_identity']['owner_h_match']):raise RuntimeError('owner source/header bytes differ from the validated R159 candidate identity')
  platform_files=[]
  for p in sorted(PLATFORM.iterdir()):
   if p.is_file() and (p.suffix in ('.h','.cpp') or p.name=='i9100_audio_platform_owner.cpp'):
    dst=stage/'platform'/p.name;write(dst,p.read_bytes());platform_files.append({'source':str(p),'stage':str(dst),'sha256':sha(p),'bytes':p.stat().st_size})
  ev['platform_stage']=platform_files
  control_sources={'compile_commands':TEMPLATE,'link_flags':LINKFLAGS,'baseline_final_snapshot':BASE/'frozen-final/snapshot.json','baseline_aux_snapshot':BASE/'frozen-aux/snapshot.json'}
  control_copies={};ev['control_inputs']={}
  for cname,csrc in control_sources.items():
   cdst=controls/(cname+'-'+csrc.name);write(cdst,csrc.read_bytes());control_copies[cname]=cdst;ev['control_inputs'][cname]={'original':str(csrc),'copy':str(cdst),'sha256':sha(csrc),'copy_sha256':sha(cdst),'bytes':csrc.stat().st_size}
  templates=json.loads(control_copies['compile_commands'].read_text());tmpl=next(x for x in templates if x['object']=='iokit/IOS7I9100SDMMC.cpo')
  source=stage/'platform/i9100_audio_platform_owner.cpp';obj=objects/'i9100_audio_platform_owner.cpp.cpo'
  cmd=adjust_command(tmpl['arguments'],source,obj);cmd+=['-I'+str(stage/'platform')]
  if any('I9100_AUDIO_OWNER_MODEL_HOOK' in x for x in cmd):raise RuntimeError('model hook macro leaked into ARM compile')
  cwd=BUILD/'iokit/RELEASE';env=dict(os.environ);env['PATH']=str(ROOT/'assets/i9100-toolchain/bin')+':'+env.get('PATH','')
  env.update(TC=str(ROOT/'assets/i9100-toolchain'),SDKROOT='/',LD64_WRAPPER=str(ROOT/'assets/i9100-toolchain/bin/ld64'),SRCROOT=str(REPO),OBJROOT=str(REPO/'BUILD/obj'),SYMROOT=str(REPO/'BUILD/sym'),DSTROOT=str(REPO/'BUILD/dst'),KERNEL_CONFIG='RELEASE',ARCH_CONFIG='ARM',MACHINE_CONFIG='EXYNOS4210_I9100',TARGET_CONFIGS='RELEASE ARM EXYNOS4210_I9100',TARGET=str(BUILD))
  pd=Path(str(obj)+'.prescan.d');pc=prescan_command(cmd,pd)
  pre=run(pc,cwd,logs,'prescan-owner',env)
  before_started=utc();global_copies={}
  scopy=depcopy/OWNER_REL;scopy.parent.mkdir(parents=True,exist_ok=True);scopy.write_bytes(source.read_bytes())
  before=dep_snapshot(pd,cwd,depcopy,global_copies) if pd.exists() else {'dependencies':{},'dependency_count':0,'errors':[{'error':'missing-prescan-d'}],'aliases':{}}
  before_complete=utc();comp=run(cmd,cwd,logs,'cross-owner',env)
  dfile=Path(str(obj)+'.d');after=dep_snapshot(dfile,cwd,depcopy,global_copies) if dfile.exists() else {'dependencies':{},'dependency_count':0,'errors':[{'error':'missing-compile-d'}],'aliases':{}}
  bdeps=before['dependencies'];adeps=after['dependencies'];newdeps=sorted(set(adeps)-set(bdeps));missing=sorted(set(bdeps)-set(adeps));changed=sorted(k for k in set(bdeps)&set(adeps) if bdeps[k]['sha256']!=adeps[k]['sha256'])
  ov=object_validation(obj) if obj.exists() else {'valid':False,'error':'missing-object'}
  ev['owner_compile']={'source':str(source),'source_rel':OWNER_REL,'source_sha256':sha(source),'source_copy_sha256':sha(scopy),'compile_cwd':str(cwd),'template_object':tmpl['object'],'command':cmd,'command_sha256':sha_bytes(json.dumps(cmd).encode()),'prescan_command':pc,'prescan':pre,'before_snapshot':{'capture_started_utc':before_started,'capture_complete_utc_before_compile':before_complete,'compile_started_utc':comp['started_utc'],**before},'compile':comp,'object':str(obj),'object_sha256':sha(obj) if obj.exists() else None,'object_bytes':obj.stat().st_size if obj.exists() else 0,'depfile':str(dfile),'depfile_sha256':sha(dfile) if dfile.exists() else None,'prescan_depfile_sha256':sha(pd) if pd.exists() else None,'after_snapshot':after,'dependency_comparison':{'keys_equal':set(bdeps)==set(adeps),'sha_equal':not changed and set(bdeps)==set(adeps),'new_dependencies':newdeps,'missing_after_compile':missing,'changed_dependencies':changed,'before_count':len(bdeps),'after_count':len(adeps)},'object_validation':ov,'dependency_copy_count':len(global_copies)}
  if pre['rc'] or comp['rc'] or not obj.exists() or not ov.get('valid') or newdeps or missing or changed or before['errors'] or after['errors']:ev['violations'].append('owner-compile-validation')
  if 'owner-compile-validation' in ev['violations']:
   ev['comparison_link']={'performed':False,'reason':'real owner ARM compile/object validation failed; comparison link refused before freezing baseline inputs'}
   raise RuntimeError('owner compile validation failed before comparison link')
  fsnap=json.loads(control_copies['baseline_final_snapshot'].read_text());asnap=json.loads(control_copies['baseline_aux_snapshot'].read_text())
  if len(fsnap['inputs'])!=884 or len(asnap['inputs'])!=2:raise RuntimeError('baseline input counts mismatch')
  ordered=[]
  for x in fsnap['inputs']:
   src=Path(x['frozen']);dst=frozen/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1])
   rec=freeze_copy(src,dst,x['sha256']);rec['index']=x['index'];rec['baseline_source']=x['source'];ordered.append(rec)
  ownerdst=frozen/'0884-i9100_audio_platform_owner.cpp.cpo';orec=freeze_copy(obj,ownerdst,sha(obj));orec['index']=884;orec['baseline_source']=None;orec['added_owner_object']=True;ordered.append(orec)
  aux=[]
  for x in asnap['inputs']:
   dst=faux/(str(x['index']).zfill(4)+'-'+Path(x['frozen']).name.split('-',1)[-1]);rec=freeze_copy(Path(x['frozen']),dst,x['sha256']);rec['index']=x['index'];rec['baseline_source']=x['source'];aux.append(rec)
  if sum(1 for x in ordered[:884] if x['baseline_match'])!=884 or sum(1 for x in aux if x['baseline_match'])!=2:ev['violations'].append('baseline-copy-drift')
  providers={}
  for rec in ordered[:884]:
   ms=macho_symbols(rec['frozen'])
   for s in ms.get('symbols',[]):
    if s['name'] in REFS and s['external'] and s['defined'] and s['name'] not in providers:providers[s['name']]={'index':rec['index'],'input':rec['frozen'],'sha256':rec['sha256']}
  missing_providers=[x for x in REFS if x not in providers]
  if missing_providers:ev['violations'].append('baseline-missing-providers:'+','.join(missing_providers))
  final_list=out/'link.filelist';text(final_list,'\n'.join(x['frozen_mnt'] for x in ordered)+'\n')
  flags=shlex.split(control_copies['link_flags'].read_text().strip().splitlines()[-1]);kernel=out/'mach_kernel-owner.sys'
  auxargs=[x['frozen_mnt'] for x in aux];basecmd=flags+['-filelist',mntify(final_list)]+auxargs+['-o',mntify(kernel)]
  lr=run(basecmd,BUILD,logs,'owner-comparison-link',env);linkcmd=basecmd;retained_note='not-needed'
  def kernel_symbol_summary(path):
   if not path.exists():return {'macho32':False,'api_present':{x:False for x in APIS},'provider_present':{x:False for x in REFS}}
   m=macho_symbols(path);names={s['name'] for s in m.get('symbols',[])}
   z=dict(m);z.pop('symbols',None);z.update(api_present={x:x in names for x in APIS},provider_present={x:x in names for x in REFS},api_defined={x:any(y['name']==x and y['defined'] for y in m.get('symbols',[])) for x in APIS},provider_defined={x:any(y['name']==x and y['defined'] for y in m.get('symbols',[])) for x in REFS})
   return z
  ksum=kernel_symbol_summary(kernel)
  if lr['rc']==0 and kernel.exists() and not all(ksum.get('api_present',{}).values()):
   uargs=[]
   for sym in APIS:uargs+=['-Wl,-u,'+sym]
   linkcmd=flags+uargs+['-filelist',mntify(final_list)]+auxargs+['-o',mntify(kernel)]
   lr2=run(linkcmd,BUILD,logs,'owner-comparison-link-u-retained',env);lr2['first_attempt_rc']=lr['rc'];lr2['first_attempt_missing_apis']={k:v for k,v in ksum.get('api_present',{}).items() if not v};lr=lr2;retained_note='explicit-Wl-u-owner-apis-after-first-missing';ksum=kernel_symbol_summary(kernel)
  ev['comparison_link']={'baseline_source':str(BASE),'ordered_inputs':ordered,'ordered_input_count':len(ordered),'aux_inputs':aux,'final_filelist':str(final_list),'final_filelist_sha256':sha(final_list),'baseline_providers':providers,'missing_baseline_providers':missing_providers,'command':linkcmd,'argv_diff_from_baseline':'none' if retained_note=='not-needed' else 'added -Wl,-u for four owner APIs after first link omitted them','u_retention':retained_note,'run':lr,'kernel':str(kernel),'kernel_exists':kernel.exists(),'kernel_sha256':sha(kernel) if kernel.exists() else None,'kernel_bytes':kernel.stat().st_size if kernel.exists() else 0,'kernel_symbols':ksum}
  if lr['rc'] or not kernel.exists() or len(ordered)!=885 or len(aux)!=2 or missing_providers or not all(ksum.get('api_defined',{}).values()) or not all(ksum.get('provider_defined',{}).values()) or not ksum.get('cputype_arm12') or ksum.get('filetype')!=2:ev['violations'].append('comparison-link-validation')
  ev['result']='PASS' if not ev['violations'] else 'FAIL'
 except Exception as e:
  ev['result']='FAIL';ev['error']=repr(e);ev['violations'].append('exception')
 ev['finished_utc']=utc();text(out/'owner-arm-evidence.json',json.dumps(ev,indent=1,sort_keys=True)+'\n')
 print('AUDIO-OWNER-ARM-CHECK-'+ev['result'])
 print('EVIDENCE',out)
 return 0 if ev['result']=='PASS' else 1
if __name__=='__main__':sys.exit(main())
