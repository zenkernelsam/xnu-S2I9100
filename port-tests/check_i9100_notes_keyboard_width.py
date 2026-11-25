#!/usr/bin/env python3
"""Actual COW transaction rollback and original ARM portrait width consumers."""
import hashlib,importlib.util,json,mmap,os,struct,subprocess,sys
from pathlib import Path
from datetime import datetime
if os.environ.get('I9100_CPU_CAPPED')!='1':
 os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1];root=repo.parent
out=repo/'out'/('notes-keyboard-width-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'));out.mkdir()
fixture=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t vm_map_t;typedef int kern_return_t;
struct proc {unsigned p_pid;void *task;unsigned p_idversion;};typedef struct proc*proc_t;
#define FALSE 0
#define KERN_SUCCESS 0
#define VM_PROT_READ 1
#define VM_PROT_WRITE 2
#define VM_PROT_EXECUTE 4
#define VM_PROT_COPY 16
#define EIO 5
#define OSMemoryBarrier() __sync_synchronize()
static unsigned threads=1,irq,masked,preempt,copycalls,protectcalls,failcopy,failprotect,restorefail,bad;
static uint32_t widths[3];static unsigned slide=0x3535000;
static void *current_task(void){return (void*)1;}
static vm_map_t current_map(void){return 1;}
static unsigned get_task_numacts(void*p){assert(p==(void*)1);return threads;}
static unsigned ml_at_interrupt_context(void){return irq;}
static unsigned ml_get_interrupts_enabled(void){return !masked;}
static unsigned get_preemption_level(void){return preempt;}
static unsigned indexof(uint32_t at){
 static const uint32_t sites[3]={0x32fa98f8,0x3302f748,0x3303b6cc};
 for(unsigned n=0;n<3;n++)if(at==sites[n]+slide)return n;assert(0);return 0;}
static int copyin(uint32_t at,void *p,unsigned n){assert(n==4);unsigned i=indexof(at);memcpy(p,&widths[i],4);if(bad&&i==1)((uint8_t*)p)[0]^=1;return 0;}
static int copyout(const void*p,uint32_t at,unsigned n){assert(n==4);copycalls++;
 unsigned i=indexof(at);memcpy(&widths[i],p,4);return (copycalls==failcopy || (restorefail&&copycalls>failcopy))?14:0;}
static int vm_map_protect(unsigned map,uint32_t lo,uint32_t hi,unsigned prot,unsigned max){
 assert(map==1&&hi==lo+4096&&!max&&(prot==5||prot==19));protectcalls++;return protectcalls==failprotect?2:0;}
static void flush_dcache(uint32_t at,unsigned n,int phys){assert(n==4&&!phys);indexof(at);}
static void invalidate_icache(uint32_t at,unsigned n,int phys){flush_dcache(at,n,phys);}
#include "i9100_notes_keyboard_width.h"
static void reset(void){
 threads=1;irq=masked=preempt=copycalls=protectcalls=failcopy=failprotect=restorefail=bad=0;
 for(unsigned n=0;n<3;n++)widths[n]=0x43a00000;
 memset((void*)i9100_notes_keyboard_width_diag,0,sizeof(i9100_notes_keyboard_width_diag));
}
int main(void){
 struct proc p={42,(void*)1,7};
 reset();assert(!i9100_notes_keyboard_width_prepare(&p,slide));
 assert(copycalls==3&&protectcalls==6&&i9100_notes_keyboard_width_diag[1]==2);
 for(unsigned n=0;n<3;n++)assert(widths[n]==0x43b40000);
 for(unsigned n=1;n<=6;n++){reset();failprotect=n;
  assert(!i9100_notes_keyboard_width_prepare(&p,slide));assert(i9100_notes_keyboard_width_diag[1]==3);
  for(unsigned i=0;i<3;i++)assert(widths[i]==0x43a00000);
 }
 for(unsigned n=1;n<=3;n++){reset();failcopy=n;
  assert(!i9100_notes_keyboard_width_prepare(&p,slide));assert(i9100_notes_keyboard_width_diag[1]==3);
  for(unsigned i=0;i<3;i++)assert(widths[i]==0x43a00000);
 }
 reset();failcopy=1;restorefail=1;assert(i9100_notes_keyboard_width_prepare(&p,slide)==EIO);
 assert(i9100_notes_keyboard_width_diag[11]&&i9100_notes_keyboard_width_diag[10]);
 reset();bad=1;assert(!i9100_notes_keyboard_width_prepare(&p,slide)&&!copycalls&&!protectcalls);
 for(unsigned n=0;n<6;n++){reset();if(n==0)threads=2;if(n==1)irq=1;if(n==2)masked=1;if(n==3)preempt=1;
  if(n==4)p.task=(void*)2;
  assert(!i9100_notes_keyboard_width_prepare(&p,slide+(n==5))&&!copycalls&&!protectcalls);p.task=(void*)1;
 }
 puts("PASS actual COW partial-write/protection rollback, unsafe restore error and context/original gates");
}
'''
(out/'fixture.c').write_text(fixture)
for n,command in enumerate((['clang','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all',
 '-I'+str(repo/'bsd/dev/arm'),str(out/'fixture.c'),'-o',str(out/'fixture')],[str(out/'fixture')])):
 r=subprocess.run(command,text=True,capture_output=True);(out/f'command-{n}.log').write_text(r.stdout+r.stderr);r.check_returncode()
 print(r.stdout.strip())
sys.path.insert(0,str(root/'assets/py-native-hid'))
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_HOOK_MEM_UNMAPPED,UC_HOOK_CODE
from unicorn.arm_const import *
s=importlib.util.spec_from_file_location('keyboard_width_cache',root/'uniloader-S2I9100/scripts/i9100/symbolize-ios6-stacks.py')
m=importlib.util.module_from_spec(s);s.loader.exec_module(m)
sites=(0x32fa98f8,0x3302f748,0x3303b6cc);cases=[]
with (root/'assets/ios6-extract/dyld_cache6_armv7').open('rb') as stream,mmap.mmap(stream.fileno(),0,access=mmap.ACCESS_READ) as data:
 cache=m.Cache(data)
 for at in sites:assert struct.unpack_from('<I',data,cache.offset(at,4))[0]==0x43a00000
 for patched in (False,True):
  for entry in (0x32fa986c,0x3302f504,0x3303b5ec):
   for idiom in (0,1):
    u=Uc(UC_ARCH_ARM,UC_MODE_THUMB);u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
    u.mem_map(0x100000,0x20000);stack=0x11f000;stop=0x100100
    u.reg_write(UC_ARM_REG_SP,stack);u.reg_write(UC_ARM_REG_LR,stop|1)
    u.reg_write(UC_ARM_REG_C1_C0_2,0xf00000);u.reg_write(UC_ARM_REG_FPEXC,0x40000000)
    u.reg_write(UC_ARM_REG_R0,0x101000);u.reg_write(UC_ARM_REG_R1,0x102000)
    u.reg_write(UC_ARM_REG_R2,0);u.reg_write(UC_ARM_REG_R3,1);u.mem_write(stack,struct.pack('<I',0x103000))
    def lazy(engine,access,address,size,value,user):
     for pg in range(address&~4095,(address+size+4095)&~4095,4096):
      off=cache.offset(pg,4096);engine.mem_map(pg,4096);engine.mem_write(pg,data[off:off+4096])
      if patched:
       for at in sites:
        if pg<=at<pg+4096:engine.mem_write(at,struct.pack('<I',0x43b40000))
     return True
    def finish(v):u.reg_write(UC_ARM_REG_R0,v);u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
    def hook(engine,address,size,user):
     if address==0x333a0aa4:
      sel=u.reg_read(UC_ARM_REG_R1)
      values={0x36bd5e9c:0x104000,0x36bd5eaa:idiom,0x333d1182:0,0x333d11e2:0}
      assert sel in values,hex(sel);finish(values[sel])
     elif address==0x32fa9900:
      u.reg_write(UC_ARM_REG_D0,struct.unpack('<Q',struct.pack('<2f',216.,216.))[0]);u.reg_write(UC_ARM_REG_PC,u.reg_read(UC_ARM_REG_LR))
    u.hook_add(UC_HOOK_MEM_UNMAPPED,lazy);u.hook_add(UC_HOOK_CODE,hook)
    u.emu_start(entry|1,stop,count=10000);assert u.reg_read(UC_ARM_REG_PC)==stop
    width=struct.unpack('<f',struct.pack('<I',u.reg_read(UC_ARM_REG_R0)))[0] if entry==0x3303b5ec else struct.unpack('<f',u.mem_read(0x101000,4))[0]
    assert width==(768. if idiom else 360. if patched else 320.),(hex(entry),width)
    cases.append(dict(patched=patched,entry=hex(entry),idiom=idiom,width=width))
(out/'result.json').write_text(json.dumps(dict(result='PASS',hardware=False,cases=cases,
 source_sha256=hashlib.sha256((repo/'bsd/dev/arm/i9100_notes_keyboard_width.h').read_bytes()).hexdigest(),
 limit='Actual original ARM width consumers, ObjC/height boundaries modeled; live keyboard relayout and typing pending'),indent=2)+'\n')
print('EVIDENCE',out)
