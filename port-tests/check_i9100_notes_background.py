#!/usr/bin/env python3
"""Actual installer failure paths plus assembled Thumb/original Notes execution."""
import hashlib,importlib.util,json,os,struct,subprocess,sys
from datetime import datetime
from pathlib import Path
if os.environ.get('I9100_CPU_CAPPED')!='1':
 os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1];root=repo.parent
out=repo/'out'/('notes-background-check-'+datetime.now().strftime('%Y%m%d-%H%M%S'));out.mkdir()
code=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t UInt32,user_addr_t,vm_map_t,vm_map_offset_t,mach_msg_type_number_t;
typedef int kern_return_t;
typedef void *task_info_t;
struct proc{unsigned p_pid;void *task;unsigned p_idversion;char p_comm[16];uint8_t p_uuid[16];};
typedef struct proc *proc_t;
typedef struct{unsigned all_image_info_format,all_image_info_addr,all_image_info_size;}task_dyld_info_data_t;
#define KERN_SUCCESS 0
#define FALSE 0
#define VM_FLAGS_ANYWHERE 1
#define VM_OBJECT_NULL 0
#define VM_PROT_READ 1
#define VM_PROT_WRITE 2
#define VM_PROT_EXECUTE 4
#define VM_PROT_COPY 16
#define VM_PROT_ALL 7
#define VM_INHERIT_COPY 1
#define TASK_DYLD_INFO 1
#define TASK_DYLD_INFO_COUNT 3
#define TASK_DYLD_ALL_IMAGE_INFO_32 1
#define EIO 5
#define OSMemoryBarrier() __sync_synchronize()
/* Shape decoder has an independent production transaction/ARM suite. */
#define I9100_NOTES_KEYBOARD_SHAPE_H
static int i9100_notes_keyboard_shape_prepare(proc_t p,uint32_t slide){(void)p;(void)slide;return 0;}
static unsigned header=0x10000,slide=0x76c000;
static unsigned threads=1,irq,masked,preempt,enabled=1,copycount,protectcount,failcopy,failprotect,badsite,writes,removes;
static uint8_t sitebytes[8],artbytes[8],generated[168];
static uint32_t widths[3]={0x43a00000,0x43a00000,0x43a00000};
static uint8_t transformsite[12]={0x45,0xf2,4,0x20,0,0x22,0xc0,0xf2,0x7a,0x60,0,0x23};
static const uint8_t originalbytes[8]={0x42,0xf2,0x8a,0x60,0x4f,0xf0,0x7e,0x55};
static const uint8_t originalart[8]={0x10,0x46,0xc7,0xf7,0x4b,0xbe,0x00,0xbf};
static void *current_task(void){return (void*)1;}
static vm_map_t current_map(void){return 1;}
static vm_map_t get_task_map(void *t){assert(t==(void*)1);return 1;}
static unsigned get_task_numacts(void *t){assert(t==(void*)1);return threads;}
static int ml_at_interrupt_context(void){return irq;}
static int ml_get_interrupts_enabled(void){return !masked;}
static unsigned get_preemption_level(void){return preempt;}
static int PE_parse_boot_argn(const char *key,int *v,unsigned size){assert(size==4);
 *v=!strcmp(key,"i9100uicanvas")?360:!strcmp(key,"i9100hidabi")?6:enabled;return 1;}
static int OSCompareAndSwap(unsigned old,unsigned new,volatile unsigned *v){return __sync_bool_compare_and_swap(v,old,new);}
static int task_info(void *t,unsigned flavor,void *dest,mach_msg_type_number_t *count){
 assert(t==(void*)1 && flavor==1 && *count==3);
 task_dyld_info_data_t info={1,0x20000,84};memcpy(dest,&info,sizeof(info));return 0;}
static int copyin(uint32_t at,void *dest,unsigned size){
 copycount++;
 if(at==0x20000){assert(size==84);uint32_t w[21]={12,1,0x21000};w[20]=slide;memcpy(dest,w,size);}
 else if(at==0x21000){assert(size==12);uint32_t w[3]={header,0,0};memcpy(dest,w,size);}
 else if(at==header){assert(size==28);uint32_t w[7]={0xfeedface,12,0,2,1,24,0};memcpy(dest,w,size);}
 else if(at==header+28){assert(size==8);uint32_t w[2]={27,24};memcpy(dest,w,size);}
 else if(at==header+36){assert(size==16);uint8_t u[16]={0xc3,0x52,0x0e,0x7c,0x48,0x73,0x36,0x21,0x9b,0x0c,0x78,0xce,0xd2,0x68,0x18,0x5d};memcpy(dest,u,size);}
 else if(at==header+0x1ba94){assert(size==8);uint8_t p[8]={0xb0,0xb5,2,0xaf,0x82,0xb0,0x42,0xf2};memcpy(dest,p,8);}
 else if(at==0x333addf1+slide){assert(size==26);memcpy(dest,"drawInRect:blendMode:alpha:",26);}
 else if(at==0x333ae22c+slide){assert(size==29);memcpy(dest,"setPreferredSharedImageScale:",29);}
 else if(at==0x3310e9c4+slide){assert(size==8);uint8_t p[8]={0x10,0x46,0x79,0xf6,0x87,0xbf,0,0xbf};memcpy(dest,p,8);}
 else if(at==0x32f85e94+slide){assert(size==8);memcpy(dest,artbytes,8);}
 else if(at==0x330333c8+slide){assert(size==12);memcpy(dest,transformsite,size);}
 else if(at==0x32f48968+slide){assert(size==8);uint8_t p[8]={0xf0,0xb5,3,0xaf,0x2d,0xe9,0,0x0d};memcpy(dest,p,size);}
 else if(at==0x32fa98f8+slide || at==0x3302f748+slide || at==0x3303b6cc+slide){
  assert(size==4);unsigned n=at==0x32fa98f8+slide?0:at==0x3302f748+slide?1:2;memcpy(dest,&widths[n],4);}
 else{assert(at==header+0x1bb4a && size==8);memcpy(dest,sitebytes,8);if(badsite)((uint8_t*)dest)[0]^=1;}
 return 0;}
static int vm_map_enter(vm_map_t map,vm_map_offset_t *at,unsigned size,unsigned mask,unsigned flags,void *obj,unsigned off,int copy,unsigned prot,unsigned max,unsigned inherit){
 (void)mask;(void)flags;(void)obj;(void)off;(void)copy;(void)prot;(void)max;(void)inherit;
 assert(map==1 && size==4096);*at=0x100000;return 0;}
static int copyout(const void *src,uint32_t at,unsigned size){
 if(at==0x32fa98f8+slide || at==0x3302f748+slide || at==0x3303b6cc+slide){
  assert(size==4);unsigned n=at==0x32fa98f8+slide?0:at==0x3302f748+slide?1:2;memcpy(&widths[n],src,4);return 0;}
 writes++;
 if(at==0x100000){assert(size==168||size==388);if(size==168)memcpy(generated,src,size);}
 else if(at==0x330333c8+slide){assert(size==8);memcpy(transformsite,src,size);}
 else if(at==0x32f85e94+slide){assert(size==8);memcpy(artbytes,src,size);}
 else{assert(at==header+0x1bb4a && size==8);memcpy(sitebytes,src,size);}
 return writes==failcopy?14:0;}
static int vm_map_protect(vm_map_t map,uint32_t begin,uint32_t end,unsigned prot,int max){
 assert(map==1 && end==begin+4096 && !max);
 assert(prot==5 || prot==19);protectcount++;return protectcount==failprotect?2:0;}
static int vm_map_remove(vm_map_t map,uint32_t begin,uint32_t end,unsigned flags){
 assert(map==1 && begin==0x100000 && end==begin+4096 && !flags);removes++;return 0;}
static void flush_dcache(uint32_t at,unsigned size,int phys){assert(!phys && (size==168||size==388||size==8||size==4));(void)at;}
static void invalidate_icache(uint32_t at,unsigned size,int phys){flush_dcache(at,size,phys);}
#include "i9100_notes_background.h"
static void reset(void){
 memset((void*)i9100_notes_background_diag,0,sizeof(i9100_notes_background_diag));i9100_notes_background_diag[0]=2;i9100_notes_background_guard=0;
 for(unsigned n=0;n<3;n++)widths[n]=0x43a00000;
 uint8_t tx[12]={0x45,0xf2,4,0x20,0,0x22,0xc0,0xf2,0x7a,0x60,0,0x23};memcpy(transformsite,tx,12);
 threads=enabled=1;irq=masked=preempt=copycount=protectcount=failcopy=failprotect=badsite=writes=removes=0;memcpy(sitebytes,originalbytes,8);memcpy(artbytes,originalart,8);}
int main(int argc,char **argv){
 assert(argc==2);struct proc p={42,(void*)1,7,"MobileNotes",{0xc3,0x52,0x0e,0x7c,0x48,0x73,0x36,0x21,0x9b,0x0c,0x78,0xce,0xd2,0x68,0x18,0x5d}};
 reset();assert(!i9100_notes_background_prepare(&p,0x399e8e00,16));
 assert(i9100_notes_background_diag[1]==2 && i9100_notes_background_diag[15]==1 &&
  writes==3 && !removes);
 FILE *f=fopen(argv[1],"wb");assert(f);assert(fwrite(generated,1,168,f)==168);fclose(f);
 i9100_notes_background_prepare(&p,0x399e8e00,16);assert(writes==3);
 for(unsigned mode=0;mode<7;mode++){reset();
  if(mode==0)threads=2;if(mode==1)irq=1;if(mode==2)masked=1;
  if(mode==3)preempt=1;if(mode==4)enabled=0;
  if(mode==5)p.p_uuid[0]^=1;if(mode==6)strcpy(p.p_comm,"Other");
  assert(!i9100_notes_background_prepare(&p,0x399e8e00,16) && !writes && !copycount);
  if(mode==5)p.p_uuid[0]^=1;strcpy(p.p_comm,"MobileNotes");
 }
 reset();badsite=1;assert(!i9100_notes_background_prepare(&p,0x399e8e00,16) && !writes);
 reset();failcopy=1;assert(!i9100_notes_background_prepare(&p,0x399e8e00,16) && removes==1 && !memcmp(sitebytes,originalbytes,8));
 reset();failcopy=2;assert(!i9100_notes_background_prepare(&p,0x399e8e00,16) && removes==1 && !memcmp(sitebytes,originalbytes,8));
 reset();failprotect=1;assert(!i9100_notes_background_prepare(&p,0x399e8e00,16) && removes==1 && writes==1);
 reset();failprotect=2;assert(!i9100_notes_background_prepare(&p,0x399e8e00,16) && removes==1 && writes==1);
 reset();failprotect=3;assert(!i9100_notes_background_prepare(&p,0x399e8e00,16) && removes==1 && !memcmp(sitebytes,originalbytes,8));
 reset();failcopy=3;assert(!i9100_notes_background_prepare(&p,0x399e8e00,16) && removes==1 && !memcmp(sitebytes,originalbytes,8) && !memcmp(artbytes,originalart,8));
 for(unsigned n=4;n<=5;n++){
  reset();failprotect=n;assert(!i9100_notes_background_prepare(&p,0x399e8e00,16) && removes==1 &&
   !memcmp(sitebytes,originalbytes,8) && !memcmp(artbytes,originalart,8));
 }
 puts("PASS actual Notes installer: identity/context gates, one-shot success, copy/protection rollback and retained failures");
}
'''
(out/'check.c').write_text(code)
for n,cmd in enumerate((['clang','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all',
 '-I'+str(repo/'bsd/dev/arm'),str(out/'check.c'),'-o',str(out/'check')],
 [str(out/'check'),str(out/'code.bin')],
 ['arm-none-eabi-as','-march=armv7-a',str(repo/'port-tests/notes-navbar-template.s'),'-o',str(out/'template.o')],
 ['arm-none-eabi-objcopy','-O','binary','-j','.text',str(out/'template.o'),str(out/'template.bin')])):
 r=subprocess.run(cmd,text=True,capture_output=True);(out/f'command-{n}.log').write_text(r.stdout+r.stderr);r.check_returncode()
 if r.stdout:print(r.stdout.strip())
production=(out/'code.bin').read_bytes();template=(out/'template.bin').read_bytes()
assert len(production)==168 and len(template)==64
patches=set()
for at in (30,42,54):patches.update(range(at,at+8))
assert all(production[n]==template[n] for n in range(64) if n not in patches)
sys.path.insert(0,str(root/'assets/py-native-hid'))
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_HOOK_CODE,UC_HOOK_MEM_UNMAPPED
from unicorn.arm_const import *
spec=importlib.util.spec_from_file_location('notes_abi_original',root/'uniloader-S2I9100/scripts/i9100/objc-image.py')
image_module=importlib.util.module_from_spec(spec);spec.loader.exec_module(image_module)
image=image_module.MachImage(root/'research/ios6-app-display-code-20261123/MobileNotes','c3520e7c487336219b0c78ced268185d')
slide=0x76c000;header=0x10000;bias=header-image.base;results=[]
for rect in ((0.,0.,360.,44.),(0.,0.,480.,32.),(0.,0.,320.,44.)):
 u=Uc(UC_ARCH_ARM,UC_MODE_THUMB);u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
 for va,extent,off,size in image.segments:
  if size:
   at=va+bias;pg=at&~4095;u.mem_map(pg,((at+extent+4095)&~4095)-pg);u.mem_write(at,image.data[off:off+size])
 u.mem_map(0x100000,0x10000);u.mem_write(0x100000,production[:64])
 u.mem_map(0x200000,0x20000);u.mem_map((0x333addf1+slide)&~4095,4096)
 u.mem_write(0x333addf1+slide,b'drawInRect:blendMode:alpha:\0')
 u.mem_write(0x1cb4a+bias,struct.pack('<2I',0xf002f8df,0x100001))
 for at,ptr in ((0x2f194,0x201000),(0x2f1e8,0x201010)):
  u.mem_write(at+bias,struct.pack('<I',ptr));u.mem_write(ptr,bytes(8))
 u.mem_write(0x201000,struct.pack('<I',0x202000));u.mem_write(0x34dac+bias,struct.pack('<I',0x203000))
 stack=0x21f000;stop=0x200100
 u.reg_write(UC_ARM_REG_SP,stack);u.reg_write(UC_ARM_REG_LR,stop|1)
 u.reg_write(UC_ARM_REG_R0,0x202000);u.reg_write(UC_ARM_REG_R1,0)
 u.reg_write(UC_ARM_REG_R2,struct.unpack('<I',struct.pack('<f',rect[0]))[0])
 u.reg_write(UC_ARM_REG_R3,struct.unpack('<I',struct.pack('<f',rect[1]))[0])
 u.mem_write(stack,struct.pack('<2fI',rect[2],rect[3],0));calls=[];trace=[]
 def finish(value):u.reg_write(UC_ARM_REG_R0,value);u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
 def hook(uc,address,size,user):
  trace.append((hex(address),hex(uc.reg_read(UC_ARM_REG_R12)),hex(uc.reg_read(UC_ARM_REG_LR))))
  if len(trace)>32:trace.pop(0)
  if address in (0x2ef90+bias,0x2ef94+bias,0x2efa0+bias,0x25640+bias):finish(uc.reg_read(UC_ARM_REG_R0));return
  if address!=0x2ef84+bias:return
  sel=uc.reg_read(UC_ARM_REG_R1)
  if sel==0x333addf1+slide:
   sp=uc.reg_read(UC_ARM_REG_SP)
   values=(uc.reg_read(UC_ARM_REG_R2),uc.reg_read(UC_ARM_REG_R3),*struct.unpack('<2I',uc.mem_read(sp,8)))
   seen=struct.unpack('<4f',struct.pack('<4I',*values))
   assert seen==rect and sp%8==0 and struct.unpack('<If',uc.mem_read(sp+8,8))==(17,1.)
   assert uc.reg_read(UC_ARM_REG_R0)==0x204000
   calls.append(dict(rectangle=seen,blend=17,alpha=1.0,aligned=True));finish(0);return
  # Original on-disk selrefs retain their unbound image addresses. The
  # method's PC-relative loads move with the mapped code, but its modeled
  # objc_msgSend boundary resolves the original selector string.
  name=image.string(sel)
  if name=='statusBarOrientation':finish(1 if rect[2]!=480 else 3)
  elif name=='_deviceSpecificImageNamed:':finish(0x204000)
  else:raise ValueError('Unexpected selector '+name)
 u.hook_add(UC_HOOK_CODE,hook)
 try:u.emu_start(0x1ca95+bias,stop,count=10000)
 except Exception:
  print('ARM_STOP',hex(u.reg_read(UC_ARM_REG_PC)),bytes(u.mem_read(u.reg_read(UC_ARM_REG_PC),8)).hex(),calls,trace,flush=True)
  raise
 assert u.reg_read(UC_ARM_REG_PC)==stop and u.reg_read(UC_ARM_REG_SP)==stack and len(calls)==1
 results.extend(calls)
subprocess.run(['arm-none-eabi-as','-march=armv7-a','-mfpu=neon',str(repo/'port-tests/notes-artwork-template.s'),'-o',str(out/'art-template.o')],check=True)
subprocess.run(['arm-none-eabi-objcopy','-O','binary','-j','.text',str(out/'art-template.o'),str(out/'art-template.bin')],check=True)
arttemplate=(out/'art-template.bin').read_bytes();assert len(arttemplate)==104
artproduction=production[64:]
patched=set(range(32,48))|set(range(52,60))|set(range(100,104))
assert all(arttemplate[n]==artproduction[n] for n in range(104) if n not in patched)
cache_spec=importlib.util.spec_from_file_location('notes_artwork_abi_cache',root/'uniloader-S2I9100/scripts/i9100/symbolize-ios6-stacks.py')
cache_module=importlib.util.module_from_spec(cache_spec);cache_spec.loader.exec_module(cache_module)
import mmap
artcases=[]
with (root/'assets/ios6-extract/dyld_cache6_armv7').open('rb') as stream,mmap.mmap(stream.fileno(),0,access=mmap.ACCESS_READ) as data:
 cache=cache_module.Cache(data)
 for slide in (0,0x76c000):
  u=Uc(UC_ARCH_ARM,UC_MODE_THUMB);u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
  u.mem_map(0x100000,0x10000);u.mem_map(0x200000,0x20000)
  emitted=bytearray(artproduction)
  # Replay the actual producer for this ASLR value, never reuse wrong slide.
  def mov32(pos,reg,val):
   for n in range(2):
    v=(val>>(n*16))&65535
    struct.pack_into('<HH',emitted,pos+n*4,(0xf2c0 if n else 0xf240)|((v>>12)&15)|(((v>>11)&1)<<10),
     (((v>>8)&7)<<12)|(reg<<8)|(v&255))
  mov32(32,0,0x397e78b0+slide);mov32(40,1,0x333ae22c+slide);mov32(52,12,0x3310e9c5+slide)
  struct.pack_into('<I',emitted,100,0x32f4db31+slide);u.mem_write(0x100000,bytes(emitted))
  def lazy(uc,access,address,size,value,user):
   for pg in range(address&~4095,(address+size+4095)&~4095,4096):
    off=cache.offset(pg-slide,4096);uc.mem_map(pg,4096);uc.mem_write(pg,data[off:off+4096])
   return True
  u.hook_add(UC_HOOK_MEM_UNMAPPED,lazy)
  rs=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,UC_ARM_REG_R4,UC_ARM_REG_R5,
      UC_ARM_REG_R6,UC_ARM_REG_R7,UC_ARM_REG_R8,UC_ARM_REG_R9,UC_ARM_REG_R10,UC_ARM_REG_R11,UC_ARM_REG_R12]
  ds=[globals()['UC_ARM_REG_D'+str(i)] for i in range(32)]
  for n,r in enumerate(rs):u.reg_write(r,0x31000+n*4)
  u.reg_write(UC_ARM_REG_R2,0x201000);u.mem_write(0x201000,b'original-image-argument\0')
  u.reg_write(UC_ARM_REG_CPSR,0xb80f0030);u.reg_write(UC_ARM_REG_FPSCR,0x00c80013)
  u.reg_write(UC_ARM_REG_SP,0x21f000);u.reg_write(UC_ARM_REG_LR,0x200101)
  u.reg_write(UC_ARM_REG_C1_C0_2,0xf00000);u.reg_write(UC_ARM_REG_FPEXC,0x40000000)
  for n,r in enumerate(ds):u.reg_write(r,0x4000000012340000+n)
  before=[u.reg_read(r) for r in rs];fpbefore=[u.reg_read(r) for r in ds]
  fpscrbefore=u.reg_read(UC_ARM_REG_FPSCR);cpsrbefore=u.reg_read(UC_ARM_REG_CPSR)
  calls=[];returned=[]
  def art_hook(uc,address,size,user):
   if address==0x3310e9c4+slide:
    assert uc.reg_read(UC_ARM_REG_R0)==0x397e78b0+slide and uc.reg_read(UC_ARM_REG_R1)==0x333ae22c+slide
    assert uc.reg_read(UC_ARM_REG_R2)==0x40000000 and uc.reg_read(UC_ARM_REG_SP)%8==0
    calls.append('original-setPreferredSharedImageScale2');return
   if address==0x333a0aa4+slide:
    # Let the original API instructions dispatch; only ObjC callees modeled.
    # Cache selref contents are original, unrebased addresses in this
    # read-only model; executable PC-relative loads already move with ASLR.
    sel=uc.reg_read(UC_ARM_REG_R1)
    if sel==0x36bd6417:uc.reg_write(UC_ARM_REG_R0,0x202000)
    elif sel==0x333cf679:
     assert uc.reg_read(UC_ARM_REG_R2)==0x40000000
     for r in rs[:4]+[UC_ARM_REG_R12]:uc.reg_write(r,0xdead1234)
     for n in list(range(8))+list(range(16,32)):uc.reg_write(ds[n],0x50000000+n)
     uc.reg_write(UC_ARM_REG_FPSCR,0x07000000)
    else:raise ValueError('Unexpected artwork setter selector '+hex(sel))
    uc.reg_write(UC_ARM_REG_PC,uc.reg_read(UC_ARM_REG_LR))
   if address==0x32f4db30+slide:
    expected=list(before);expected[0]=before[2]
    assert [uc.reg_read(r) for r in rs]==expected
    assert [uc.reg_read(r) for r in ds]==fpbefore
    assert uc.reg_read(UC_ARM_REG_FPSCR)==fpscrbefore and uc.reg_read(UC_ARM_REG_SP)==0x21f000,(hex(uc.reg_read(UC_ARM_REG_FPSCR)),hex(uc.reg_read(UC_ARM_REG_SP)))
    assert (uc.reg_read(UC_ARM_REG_CPSR)&0xf80f0000)==(cpsrbefore&0xf80f0000)
    assert uc.reg_read(UC_ARM_REG_LR)==0x200101
    returned.append(True);uc.emu_stop()
  u.hook_add(UC_HOOK_CODE,art_hook)
  try:u.emu_start(0x100001,0x200100,count=2000)
  except Exception:
   print('ART_STOP',hex(u.reg_read(UC_ARM_REG_PC)),hex(u.reg_read(UC_ARM_REG_SP)),[hex(u.reg_read(r)) for r in rs],calls,flush=True)
   raise
  assert returned and len(calls)==1
  artcases.append(dict(slide=slide,original_api=True,caller_gpr_fp_stack_preserved=True))
(out/'result.json').write_text(json.dumps(dict(result='PASS',hardware=False,independent_assembler=True,
 production_source_sha256=hashlib.sha256((repo/'bsd/dev/arm/i9100_notes_background.h').read_bytes()).hexdigest(),
 native_cases=results,artwork_cases=artcases,limit='Original Notes and UIImage setter plus generated Thumb; ObjC/rendering boundaries modeled, actual buttons still required'),indent=2)+'\n')
print('PASS assembled production trampoline with original Notes rect/blend/alpha/stack return',out)
