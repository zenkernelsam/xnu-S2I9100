#!/usr/bin/env python3
"""Production transaction faults and assembled affine helper on original ARM."""
import hashlib,importlib.util,json,mmap,os,struct,subprocess,sys
from pathlib import Path
from datetime import datetime
if os.environ.get('I9100_CPU_CAPPED')!='1':
 os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1];root=repo.parent
out=repo/'out'/('notes-keyboard-transform-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'));out.mkdir()
body=(repo/'bsd/dev/arm/i9100_notes_background.h').read_text()
mov=body[body.index('static void i9100_notes_background_mov'):body.index('#include "i9100_notes_keyboard_transform.h"')]
fixture=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t vm_map_t,vm_map_offset_t,UInt32;typedef int kern_return_t;
struct proc {unsigned p_pid;void *task;unsigned p_idversion;};typedef struct proc*proc_t;
#define FALSE 0
#define KERN_SUCCESS 0
#define VM_PROT_READ 1
#define VM_PROT_WRITE 2
#define VM_PROT_EXECUTE 4
#define VM_PROT_COPY 16
#define VM_PROT_ALL 7
#define VM_INHERIT_COPY 1
#define VM_FLAGS_ANYWHERE 1
#define VM_OBJECT_NULL 0
#define EIO 5
#define OSMemoryBarrier() __sync_synchronize()
static unsigned threads=1,copycalls,protectcalls,failcopy,failprotect,restorefail,bad,removes;
static uint32_t slide=0x1d6f000;
static uint8_t site[12],code[388];
volatile uint32_t i9100_notes_keyboard_width_diag[12];
static const uint8_t savedsite[12]={0x45,0xf2,4,0x20,0,0x22,0xc0,0xf2,0x7a,0x60,0,0x23};
static void *current_task(void){return (void*)1;}
static vm_map_t current_map(void){return 1;}
static unsigned get_task_numacts(void*p){assert(p==(void*)1);return threads;}
static int copyin(uint32_t at,void *p,unsigned n){
 if(at==0x330333c8+slide){assert(n==12);memcpy(p,site,n);if(bad)((uint8_t*)p)[0]^=1;}
 else{assert(at==0x32f48968+slide&&n==8);uint8_t x[8]={0xf0,0xb5,3,0xaf,0x2d,0xe9,0,0x0d};memcpy(p,x,n);}return 0;}
static int copyout(const void*p,uint32_t at,unsigned n){copycalls++;
 if(at==0x100000){assert(n==388);memcpy(code,p,n);}
 else{assert(at==0x330333c8+slide&&n==8);memcpy(site,p,n);}
 return copycalls==failcopy||(restorefail&&copycalls>failcopy)?14:0;}
static int vm_map_enter(unsigned map,uint32_t *at,unsigned size,unsigned mask,unsigned flags,void *obj,unsigned off,int copy,unsigned prot,unsigned max,unsigned inh){
 assert(map==1&&size==4096);*at=0x100000;return 0;}
static int vm_map_protect(unsigned map,uint32_t lo,uint32_t hi,unsigned prot,unsigned max){
 assert(map==1&&hi==lo+4096&&!max&&(prot==5||prot==19));protectcalls++;return protectcalls==failprotect?2:0;}
static int vm_map_remove(unsigned map,uint32_t lo,uint32_t hi,unsigned flags){assert(map==1&&lo==0x100000&&hi==lo+4096);removes++;return 0;}
static void flush_dcache(uint32_t at,unsigned n,int phys){assert((n==388||n==8)&&!phys);}
static void invalidate_icache(uint32_t at,unsigned n,int phys){flush_dcache(at,n,phys);}
'''
suffix=r'''
static void reset(void){
 threads=1;copycalls=protectcalls=failcopy=failprotect=restorefail=bad=removes=0;
 memcpy(site,savedsite,12);memset((void*)i9100_notes_keyboard_transform_diag,0,48);
 i9100_notes_keyboard_width_diag[1]=2;i9100_notes_keyboard_width_diag[2]=42;
 i9100_notes_keyboard_width_diag[3]=1;i9100_notes_keyboard_width_diag[5]=slide;
}
int main(int argc,char**argv){
 struct proc p={42,(void*)1,7};reset();assert(!i9100_notes_keyboard_transform_prepare(&p,slide));
 assert(i9100_notes_keyboard_transform_diag[1]==2&&copycalls==2&&!removes);
 FILE*f=fopen(argv[1],"wb");assert(f);fwrite(code,1,388,f);fclose(f);
 for(unsigned n=1;n<=3;n++){reset();failprotect=n;
  assert(!i9100_notes_keyboard_transform_prepare(&p,slide));
  assert(i9100_notes_keyboard_transform_diag[1]==3&&removes==1&&!memcmp(site,savedsite,12));
 }
 for(unsigned n=1;n<=2;n++){reset();failcopy=n;
  assert(!i9100_notes_keyboard_transform_prepare(&p,slide));
  assert(removes==1&&!memcmp(site,savedsite,12));
 }
 reset();failcopy=2;restorefail=1;assert(i9100_notes_keyboard_transform_prepare(&p,slide)==EIO);
 assert(i9100_notes_keyboard_transform_diag[11]==1&&!removes);
 reset();bad=1;assert(!i9100_notes_keyboard_transform_prepare(&p,slide)&&!copycalls);
 reset();threads=2;assert(!i9100_notes_keyboard_transform_prepare(&p,slide)&&!copycalls);
 puts("PASS actual transform installer, partial writes/protection rollback and unsafe restore");
}
'''
(out/'fixture.c').write_text(fixture+mov+'\n#include "i9100_notes_keyboard_transform.h"\n'+suffix)
commands=[['clang','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all',
 '-I'+str(repo/'bsd/dev/arm'),str(out/'fixture.c'),'-o',str(out/'fixture')],[str(out/'fixture'),str(out/'code.bin')],
 ['arm-none-eabi-as','-march=armv7-a',str(repo/'port-tests/notes-keyboard-transform.s'),'-o',str(out/'template.o')],
 ['arm-none-eabi-objcopy','-O','binary','-j','.text',str(out/'template.o'),str(out/'template.bin')]]
for n,cc in enumerate(commands):
 r=subprocess.run(cc,text=True,capture_output=True);(out/f'command-{n}.log').write_text(r.stdout+r.stderr);r.check_returncode()
 if r.stdout:print(r.stdout.strip())
production=(out/'code.bin').read_bytes();template=(out/'template.bin').read_bytes()
def decode_mov(at):
 values=[]
 for n in range(2):
  a,b=struct.unpack_from('<2H',production,at+n*4)
  values.append((a&15)<<12 | ((a>>10)&1)<<11 | ((b>>12)&7)<<8 | b&255)
 return values[0]|values[1]<<16
for at,va in ((0x72,0x333a0ad4),(0xa8,0x333a0ad4),(0x140,0x333a0aa4)):
 assert decode_mov(at)==va+0x1d6f000,'Original dispatch is ARM; Thumb bit would corrupt r0 output'
patches=set()
for at in (0x54,0x6a,0x72,0xa0,0xa8,0x110,0x140):patches.update(range(at,at+8))
patches.update(range(0x180,0x184))
assert len(template)==len(production)==388 and all(template[n]==production[n] for n in range(388) if n not in patches)
sys.path.insert(0,str(root/'assets/py-native-hid'))
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_HOOK_MEM_UNMAPPED,UC_HOOK_CODE
from unicorn.arm_const import *
s=importlib.util.spec_from_file_location('transform_cache',root/'uniloader-S2I9100/scripts/i9100/symbolize-ios6-stacks.py')
m=importlib.util.module_from_spec(s);s.loader.exec_module(m)
cases=[]
with (root/'assets/ios6-extract/dyld_cache6_armv7').open('rb') as f,mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as data:
 cache=m.Cache(data)
 for width,height,parentw,parenth,transform in (
  (320,216,360,216,(1,0,0,1,0,0)),
  (320,216,360,216,(1.125,0,0,1,20,0)),
  (320,216,360,216,(2,0,0,1,0,0)),
  (768,216,360,216,(1,0,0,1,0,0)),
  (320,200,360,216,(1,0,0,1,0,0)),
  (320,216,320,216,(1,0,0,1,0,0))):
  u=Uc(UC_ARCH_ARM,UC_MODE_THUMB);u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
  u.mem_map(0x100000,0x20000);emitted=bytearray(production)
  # Reverse producer's ASLR to zero to execute original unrebased cache.
  def mov32(pos,reg,v):
   for n in range(2):
    x=v>>(n*16)&65535
    struct.pack_into('<HH',emitted,pos+n*4,(0xf2c0 if n else 0xf240)|((x>>12)&15)|((x>>11&1)<<10),
     ((x>>8&7)<<12)|(reg<<8)|(x&255))
  for at,reg,va in ((0x54,12,0x32f33611),(0x6a,2,0x333a5768),(0x72,12,0x333a0ad4),
   (0xa0,2,0x333afe31),(0xa8,12,0x333a0ad4),(0x110,1,0x333afe7c),(0x140,12,0x333a0aa4)):
   mov32(at,reg,va)
  struct.pack_into('<I',emitted,0x180,0x330333d5);u.mem_write(0x100000,bytes(emitted))
  sp=0x11e000;u.reg_write(UC_ARM_REG_SP,sp);u.reg_write(UC_ARM_REG_R7,sp+0xe8)
  u.mem_write(sp+0x1c,struct.pack('<I',0x101800))
  u.reg_write(UC_ARM_REG_C1_C0_2,0xf00000);u.reg_write(UC_ARM_REG_FPEXC,0x40000000)
  rs=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,UC_ARM_REG_R4,UC_ARM_REG_R5,UC_ARM_REG_R6,UC_ARM_REG_R7,UC_ARM_REG_R8,UC_ARM_REG_R9,UC_ARM_REG_R10,UC_ARM_REG_R11,UC_ARM_REG_R12]
  ds=[globals()['UC_ARM_REG_D'+str(n)] for n in range(32)]
  for n,r in enumerate(rs):
   if r!=UC_ARM_REG_R7:u.reg_write(r,0x11000+n*4)
  u.reg_write(UC_ARM_REG_LR,0x100901)
  for n,r in enumerate(ds):u.reg_write(r,0x4000000012340000+n)
  u.reg_write(UC_ARM_REG_S0,struct.unpack('<I',struct.pack('<f',width))[0])
  u.reg_write(UC_ARM_REG_S2,struct.unpack('<I',struct.pack('<f',height))[0])
  u.reg_write(UC_ARM_REG_CPSR,0xb80f0030);u.reg_write(UC_ARM_REG_FPSCR,0x00c80013)
  u.reg_write(UC_ARM_REG_SP,sp);u.reg_write(UC_ARM_REG_LR,0x100901)
  before=[u.reg_read(r) for r in rs];fpbefore=[u.reg_read(r) for r in ds];fpscr=u.reg_read(UC_ARM_REG_FPSCR);calls=[];end=[]
  def lazy(engine,access,address,size,value,user):
   if address<0x30000000:
    raise ValueError('Unexpected memory at '+hex(address)+' pc='+hex(engine.reg_read(UC_ARM_REG_PC))+' sp='+hex(engine.reg_read(UC_ARM_REG_SP)))
   for pg in range(address&~4095,(address+size+4095)&~4095,4096):
    off=cache.offset(pg,4096);engine.mem_map(pg,4096);engine.mem_write(pg,data[off:off+4096])
   return True
  def ret(v):u.reg_write(UC_ARM_REG_R0,v);u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
  def hook(engine,address,size,user):
   if address==0x32f33610:
    assert u.reg_read(UC_ARM_REG_R0)==0x101800;ret(0x101900)
   elif address==0x333a0ad4:
    assert not u.reg_read(UC_ARM_REG_CPSR)&32,'Dispatch must enter ARM'
    sel=u.reg_read(UC_ARM_REG_R2);dst=u.reg_read(UC_ARM_REG_R0)
    if sel==0x333a5768:u.mem_write(dst,struct.pack('<4f',0,0,parentw,parenth))
    else:assert sel==0x333afe31;u.mem_write(dst,struct.pack('<6f',*transform))
    ret(dst)
   elif address==0x333a0aa4:
    assert not u.reg_read(UC_ARM_REG_CPSR)&32,'Dispatch must enter ARM'
    assert u.reg_read(UC_ARM_REG_R0)==0x101800 and u.reg_read(UC_ARM_REG_R1)==0x333afe7c
    a,b=struct.unpack('<2f',struct.pack('<2I',u.reg_read(UC_ARM_REG_R2),u.reg_read(UC_ARM_REG_R3)))
    rest=struct.unpack('<4f',u.mem_read(u.reg_read(UC_ARM_REG_SP),16))
    calls.append([a,b,*rest]);assert calls[-1]==[1.125,0,0,1,20,0]
    for r in rs[:4]+[UC_ARM_REG_R12]:u.reg_write(r,0xdead1234)
    for n in list(range(8))+list(range(16,32)):u.reg_write(ds[n],0xdead0000+n)
    u.reg_write(UC_ARM_REG_FPSCR,0x07000000);ret(0)
   elif address==0x330333d4:
    expected=list(before);expected[0]=0x067a5204;expected[2]=expected[3]=0
    assert [u.reg_read(r) for r in rs]==expected
    assert [u.reg_read(r) for r in ds]==fpbefore and u.reg_read(UC_ARM_REG_FPSCR)==fpscr
    assert u.reg_read(UC_ARM_REG_SP)==sp and u.reg_read(UC_ARM_REG_LR)==0x100901
    end.append(True);u.emu_stop()
  u.hook_add(UC_HOOK_MEM_UNMAPPED,lazy);u.hook_add(UC_HOOK_CODE,hook)
  u.emu_start(0x100001,0x100900,count=4000);assert end
  allowed=width==320 and height==216 and parentw==360 and parenth==216 and transform in ((1,0,0,1,0,0),(1.125,0,0,1,20,0))
  assert len(calls)==int(allowed)
  cases.append(dict(width=width,height=height,parent=[parentw,parenth],prior=list(transform),applied=allowed))
  # Original layout-coordinate centers move through this UIKit affine; the
  # inverse gives the original key x, without changing the keyboard tree.
  if allowed:
   for x in (15,160,305):
    screen=180+(x-160)*1.125;assert abs((screen-180)/1.125+160-x)<1e-7
(out/'result.json').write_text(json.dumps(dict(result='PASS',hardware=False,independent_assembler=True,cases=cases,
 source_sha256=hashlib.sha256((repo/'bsd/dev/arm/i9100_notes_keyboard_transform.h').read_bytes()).hexdigest(),
 limit='Actual helper ARM/ABI plus original bytes; ObjC calls modeled, actual transformed keys and inverse hit test require phone'),indent=2)+'\n')
print('EVIDENCE',out)
