#!/usr/bin/env python3
"""Actual own-task event transaction, saved-register offsets and Thumb replay."""
import json,os,struct,subprocess,sys
from pathlib import Path
from datetime import datetime
if os.environ.get('I9100_CPU_CAPPED')!='1':
 os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1];root=repo.parent
out=repo/'out'/('va-lock-events-check-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'));out.mkdir()
fixture=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "i9100_va_file_events.h"
typedef uint32_t UInt32,vm_map_t,vm_map_offset_t;typedef int kern_return_t;
typedef struct{uint32_t r[13],sp,lr,pc,cpsr;}arm_saved_state_t;
struct proc{unsigned p_pid;void*task;unsigned p_idversion;char p_comm[16];uint8_t p_uuid[16];};typedef struct proc*proc_t;
#define FALSE 0
#define KERN_SUCCESS 0
#define VM_FLAGS_ANYWHERE 1
#define VM_OBJECT_NULL 0
#define VM_PROT_READ 1
#define VM_PROT_WRITE 2
#define VM_PROT_EXECUTE 4
#define VM_PROT_COPY 16
#define VM_PROT_ALL 7
#define VM_INHERIT_COPY 1
#define SIGKILL 9
#define I9100_VA_OBJECT 0x236b04
#define I9100_VA_VTABLE 0x22b498
#define OSMemoryBarrier() __sync_synchronize()
static unsigned threads=1,writes,protects,failwrite,failprotect,killed,removes,irq,masked,preempt,restorefail,failallocate,file_enabled,bad_file;
static uint8_t sites[3][8],codebytes[384];
static uint8_t filecode[1024];
static const uint8_t initial[3][8]={{1,0x20,0xa5,0x60,0xf0,0xbd,4,0x20},{0,0x20,0xa0,0x60,4,0xf1,0xc,0},
 {1,0x20,0xc5,0xf8,8,0x80,0x20,0x70}};
static unsigned writable_pages;
static uint32_t image=0x1400000,saved[14],object[16];
static void*current_task(void){return (void*)1;}static void*current_thread(void){return(void*)0x3333;}
static vm_map_t current_map(void){return 1;}static vm_map_t get_task_map(void*p){assert(p==(void*)1);return 1;}
static unsigned get_task_numacts(void*p){assert(p==(void*)1);return threads;}
static unsigned ml_at_interrupt_context(void){return irq;}
static unsigned ml_get_interrupts_enabled(void){return !masked;}
static unsigned get_preemption_level(void){return preempt;}
static int OSCompareAndSwap(unsigned a,unsigned b,volatile unsigned*p){return __sync_bool_compare_and_swap(p,a,b);}
static int PE_parse_boot_argn(const char*n,int*p,unsigned size){assert(!strcmp(n,"i9100vafileevents")&&size==4);*p=file_enabled;return 1;}
static uint32_t i9100_va_locate(void){return image;}
static void psignal(proc_t p,int s){assert(s==9);killed++;}
static int copyin(uint32_t at,void*p,unsigned n){
 if(at==image){assert(n==28);uint32_t mh[]={0xfeedface,12,9,8,1,24,0};memcpy(p,mh,n);}
 else if(at==image+28){assert(n==8);uint32_t cmd[]={27,24};memcpy(p,cmd,n);}
 else if(at==image+36){assert(n==16);uint8_t uuid[]={0x5d,0x29,0x3d,0x0f,0x57,0xc5,0x39,0x17,0xa8,0x3e,0x34,0x78,0x3e,0xfc,0x7e,0x9e};memcpy(p,uuid,n);}
 else if(at==image+0x900){assert(n==1024);memcpy(p,filecode,n);if(bad_file)((uint8_t*)p)[0]^=1;}
 else if(at==image+0x5b324){assert(n==4);memcpy(p,i9100_va_file_branch3,n);}
 else if(at==image+0x5b64a){assert(n==4);memcpy(p,i9100_va_file_branch4,n);}
 else if(at==image+0x5b67e){assert(n==4);memcpy(p,i9100_va_file_branch5,n);}
 else if(at==image+0x5b340){assert(n==4);memcpy(p,i9100_va_file_branch6,n);}
 else if(at==image+0x5b444){assert(n==4);memcpy(p,i9100_va_file_branch7,n);}
 else if(at==image+0x1354){assert(n==8||n==4);memcpy(p,sites[0],n);}
 else if(at==image+0x1432){assert(n==8||n==4);memcpy(p,sites[1],n);}
 else if(at==image+0x3baf2){assert(n==8||n==4);memcpy(p,sites[2],n);}
 else if(at==0x70110){assert(n==56);memcpy(p,saved,56);}
 else if(at==image+I9100_VA_OBJECT){assert(n==64);memcpy(p,object,64);}
 else if(at==0x70200){assert(n==8);uint32_t pair[]={0,0x9999};memcpy(p,pair,8);}
 else return 14;
 return 0;}
static int copyout(const void*p,uint32_t at,unsigned n){
 writes++;if(at==image+0x24d000){assert(n==384);memcpy(codebytes,p,n);}
 else if(at==image+0x1354){assert(n==4);memcpy(sites[0],p,4);}
 else if(at==image+0x1432){assert(n==8);memcpy(sites[1],p,8);}
 else{assert(at==image+0x3baf2&&n==8);memcpy(sites[2],p,8);}
 return writes==failwrite || (restorefail&&writes>failwrite)?14:0;}
static int vm_map_enter(unsigned m,uint32_t *at,unsigned n,unsigned mask,unsigned flags,void*obj,unsigned off,int copy,unsigned prot,unsigned max,unsigned inh){
 assert(m==1&&n==4096&&*at==image+0x24d000);return failallocate?3:0;}
static int vm_map_protect(unsigned m,uint32_t begin,uint32_t end,unsigned prot,unsigned max){
 assert(m==1&&end==begin+4096&&!max&&(prot==5||prot==19));protects++;
 if(protects==failprotect)return 2;
 unsigned page=begin==image+0x1000?1:begin==image+0x3b000?2:0;
 if(page){if(prot==19)writable_pages|=page;else writable_pages&=~page;}
 return 0;}
static int vm_map_remove(unsigned m,uint32_t begin,uint32_t end,unsigned flags){assert(begin==image+0x24d000);removes++;return 0;}
static void flush_dcache(uint32_t at,unsigned n,unsigned p){assert((n==4||n==8||n==384)&&!p);}
static void invalidate_icache(uint32_t at,unsigned n,unsigned p){flush_dcache(at,n,p);}
#include "i9100_va_lock_events.h"
static void reset(void){
 memset((void*)i9100_va_events_install,0,sizeof(i9100_va_events_install));
 i9100_va_events_install[0]=1;
 memset((void*)i9100_va_lock_events,0,sizeof(i9100_va_lock_events));
 threads=1;writes=protects=failwrite=failprotect=killed=removes=irq=masked=preempt=restorefail=writable_pages=failallocate=file_enabled=bad_file=0;
 memcpy(sites,initial,24);memset(object,0,sizeof(object));object[0]=image+I9100_VA_VTABLE;object[3]=0x4d555458;
}
int main(int argc,char**argv){
 struct proc p={33,(void*)1,8};reset();i9100_va_events_prepare(&p,image);
 assert(i9100_va_events_install[1]==2&&writes==4&&!killed&&!writable_pages&&i9100_va_events_install[9]==7);FILE*f=fopen(argv[1],"wb");assert(f);fwrite(codebytes,1,384,f);fclose(f);
 f=fopen(argv[2],"wb");assert(f);fwrite(sites,1,24,f);fclose(f);
 uint32_t branch;assert(!i9100_va_event_branch(0x1000,0x4000000,&branch));
 assert(sites[0][4]==0xf0&&sites[0][5]==0xbd&&sites[0][6]==4&&sites[0][7]==0x20);
 unsigned before=writes;i9100_va_events_prepare(&p,image);assert(writes==before);
 arm_saved_state_t s={.sp=0x70000,.pc=0x164d028,.cpsr=16};s.r[0]=1;
 memset(saved,0,sizeof(saved));saved[4]=image+I9100_VA_OBJECT;saved[5]=0x8888;saved[7]=0x70200;saved[13]=0x9999;
 i9100_va_event_note(&p,20,&s);assert(i9100_va_lock_events[0]==1&&i9100_va_lock_events[4+8]==0x8888&&i9100_va_lock_events[4+14]==1);
 f=fopen(argv[3],"wb");assert(f);fwrite((const void*)i9100_va_events_install,1,sizeof(i9100_va_events_install),f);fclose(f);
 f=fopen(argv[4],"wb");assert(f);fwrite((const void*)i9100_va_lock_events,1,sizeof(i9100_va_lock_events),f);fclose(f);
 for(unsigned n=0;n<4;n++){unsigned old=i9100_va_lock_events[0];
  if(n==0)irq=1;if(n==1)masked=1;if(n==2)preempt=1;if(n==3)s.pc+=2;
  i9100_va_event_note(&p,20,&s);assert(i9100_va_lock_events[0]==old);irq=masked=preempt=0;
 }
 s.r[0]=3;s.pc=0x164d128;saved[4]=0x5555;saved[5]=image+I9100_VA_OBJECT;saved[8]=0xaaaa;
 i9100_va_event_note(&p,20,&s);
 assert(i9100_va_lock_events[0]==2&&i9100_va_lock_events[4+64+8]==0xaaaa&&i9100_va_lock_events[4+64+6]==image+I9100_VA_OBJECT);
 f=fopen(argv[5],"wb");assert(f);fwrite((const void*)i9100_va_lock_events,1,sizeof(i9100_va_lock_events),f);fclose(f);
 saved[5]=0x5555;unsigned count=i9100_va_lock_events[0];i9100_va_event_note(&p,20,&s);assert(i9100_va_lock_events[0]==count);
 for(unsigned n=1;n<=4;n++){reset();failwrite=n;i9100_va_events_prepare(&p,image);
  assert(i9100_va_events_install[1]==3&&removes==1&&!killed&&!writable_pages&&!memcmp(sites,initial,sizeof(sites)));
 }
 for(unsigned n=1;n<=5;n++){reset();failprotect=n;i9100_va_events_prepare(&p,image);
  assert(i9100_va_events_install[1]==3&&removes==1&&!killed&&!writable_pages&&!memcmp(sites,initial,sizeof(sites)));
 }
 reset();failallocate=1;i9100_va_events_prepare(&p,image);assert(!writes&&!protects&&!removes&&!killed&&i9100_va_events_install[1]==3);
 for(unsigned n=0;n<3;n++){reset();sites[n][0]^=1;i9100_va_events_prepare(&p,image);assert(!writes&&!protects&&!removes&&!killed);}
 reset();threads=2;i9100_va_events_prepare(&p,image);assert(!writes);
 for(unsigned n=4;n<=5;n++){reset();failwrite=2;failprotect=n;i9100_va_events_prepare(&p,image);
  assert(killed==1&&i9100_va_events_install[10]!=0);
 }
 reset();failwrite=2;restorefail=1;i9100_va_events_prepare(&p,image);
 assert(killed==1&&!removes&&i9100_va_events_install[11]==1);
 /* Already mapped immutable file events admit an identity with 10 threads,
  * without any copyout, allocation or protection change. */
 reset();threads=10;file_enabled=1;strcpy(p.p_comm,"mediaserverd");
 uint8_t uuid[16]={0xaf,0x72,0x56,0x4b,0xf8,0x71,0x3f,0xb8,0xb1,0x6e,0xe6,0x4c,0x5e,0xe8,0x55,0x68};memcpy(p.p_uuid,uuid,16);
 memcpy(filecode,i9100_va_file_event_code,1024);
 memcpy(sites[0],i9100_va_file_branch0,4);memcpy(sites[1],i9100_va_file_branch1,4);memcpy(sites[2],i9100_va_file_branch2,4);
 s.r[0]=3;s.pc=image+0xa28;saved[4]=0x5555;saved[5]=image+I9100_VA_OBJECT;saved[8]=0xaaaa;
 bad_file=1;i9100_va_event_note(&p,20,&s);assert(i9100_va_events_install[1]==0&&!i9100_va_lock_events[0]);
 bad_file=0;file_enabled=0;i9100_va_event_note(&p,20,&s);assert(!i9100_va_events_install[1]);
 file_enabled=1;s.pc+=2;i9100_va_event_note(&p,20,&s);assert(!i9100_va_events_install[1]);s.pc-=2;
 i9100_va_event_note(&p,20,&s);
 assert(i9100_va_events_install[1]==2&&i9100_va_events_install[15]==1&&i9100_va_lock_events[0]==1&&!writes&&!protects);
 assert(i9100_va_lock_events[4+8]==0xaaaa);
 s.r[0]=4;s.pc=image+0xaa8;saved[0]=0x555888;
 i9100_va_event_note(&p,20,&s);assert(i9100_va_lock_events[0]==2&&i9100_va_lock_events[4+64+7]==0x555888);
 s.r[0]=5;s.pc=image+0xb28;
 i9100_va_event_note(&p,20,&s);assert(i9100_va_lock_events[0]==3);
 s.r[0]=6;s.pc=image+0xba8;
 i9100_va_event_note(&p,20,&s);assert(i9100_va_lock_events[0]==4);
 object[0]=object[3]=0;s.r[0]=4;s.pc=image+0xaa8;
 i9100_va_event_note(&p,20,&s);assert(i9100_va_lock_events[0]==5&&i9100_va_lock_events[4+4*64+15]==2);
 s.r[0]=1;s.pc=image+0x928;saved[4]=image+I9100_VA_OBJECT;
 i9100_va_event_note(&p,20,&s);assert(i9100_va_lock_events[0]==5);
 f=fopen(argv[6],"wb");assert(f);fwrite((const void*)i9100_va_events_install,1,64,f);fclose(f);
 p.p_idversion++;unsigned old_count=i9100_va_lock_events[0];i9100_va_event_note(&p,20,&s);assert(i9100_va_lock_events[0]==old_count);
 puts("PASS actual event installer and saved frame scope, rollback and unsafe-context refusal");
}
'''
(out/'fixture.c').write_text(fixture)
for n,cc in enumerate((['clang','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all',
 '-I'+str(repo/'bsd/dev/arm'),str(out/'fixture.c'),'-o',str(out/'fixture')],[str(out/'fixture'),str(out/'code.bin'),str(out/'sites.bin'),str(out/'install.bin'),str(out/'events.bin'),str(out/'events-trylock.bin'),str(out/'file-install.bin')],
 ['arm-none-eabi-as','-march=armv7-a',str(repo/'port-tests/va-lock-event.s'),'-o',str(out/'template.o')],
 ['arm-none-eabi-objcopy','-O','binary','-j','.text',str(out/'template.o'),str(out/'template.bin')])):
 r=subprocess.run(cc,capture_output=True,text=True);(out/f'command-{n}.log').write_text(r.stdout+r.stderr);r.check_returncode()
 if r.stdout:print(r.stdout.strip())
production=(out/'code.bin').read_bytes();template=(out/'template.bin').read_bytes()
assert production[:72]==template[:72] and production[72:78]==template[72:78]
original=(root/'research/audio-20261113/VirtualAudio').read_bytes()
count=struct.unpack_from('<I',original,16)[0];at=28;segments=[]
for _ in range(count):
 cmd,size=struct.unpack_from('<2I',original,at)
 if cmd==1:segments.append(struct.unpack_from('<4I',original,at+24))
 at+=size
def read_original(va,n):
 for start,extent,off,size in segments:
  if start<=va and va+n<=start+size:return original[off+va-start:off+va-start+n]
 raise ValueError('Original plugin range absent')
assert read_original(0x1354,6)==production[72:78]
assert read_original(0x1432,8)==production[200:208]
assert read_original(0x3baf2,8)==production[328:336]
sys.path.insert(0,str(root/'assets/py-native-hid'))
from capstone import Cs,CS_ARCH_ARM,CS_MODE_THUMB
branch=list(Cs(CS_ARCH_ARM,CS_MODE_THUMB).disasm((out/'sites.bin').read_bytes()[:4],0x1401354))
assert len(branch)==1 and branch[0].mnemonic=='b.w' and branch[0].op_str=='#0x164d000'
assert (out/'sites.bin').read_bytes()[4:8]==read_original(0x1358,4)
from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_HOOK_CODE
from unicorn.arm_const import *
cases=[]
for phase in (1,2,3):
 u=Uc(UC_ARCH_ARM,UC_MODE_THUMB);u.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
 u.mem_map(0x100000,0x10000);u.mem_map(0x1401000,4096);u.mem_map(0x143b000,4096);u.mem_write(0x100000,production)
 stop=0x100400;sp=0x10f000;obj=0x100800
 rs=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,UC_ARM_REG_R4,UC_ARM_REG_R5,UC_ARM_REG_R6,UC_ARM_REG_R7,UC_ARM_REG_R8,UC_ARM_REG_R9,UC_ARM_REG_R10,UC_ARM_REG_R11,UC_ARM_REG_R12]
 ds=[globals()['UC_ARM_REG_D'+str(n)] for n in range(32)]
 u.reg_write(UC_ARM_REG_CPSR,0xb80f0030);u.reg_write(UC_ARM_REG_SP,sp);u.reg_write(UC_ARM_REG_LR,stop|1)
 u.reg_write(UC_ARM_REG_C1_C0_2,0xf00000);u.reg_write(UC_ARM_REG_FPEXC,0x40000000)
 for n,r in enumerate(rs):u.reg_write(r,0x11000+n*4)
 u.reg_write(UC_ARM_REG_R4,obj);u.reg_write(UC_ARM_REG_R5,0xabcdef);u.reg_write(UC_ARM_REG_FPSCR,0x00c80013)
 if phase==3:
  u.reg_write(UC_ARM_REG_R4,obj+32);u.reg_write(UC_ARM_REG_R5,obj);u.reg_write(UC_ARM_REG_R8,0xabcdef)
 for n,r in enumerate(ds):u.reg_write(r,0x4000000012340000+n)
 u.mem_write(sp,struct.pack('<5I',0x40,0x50,0x60,0x70,stop|1))
 before=[u.reg_read(r) for r in rs];fps=[u.reg_read(r) for r in ds];fpscr=u.reg_read(UC_ARM_REG_FPSCR);svc=[]
 def hook(engine,address,size,user):
  if address==0x100000+(phase-1)*128+38:
   assert engine.reg_read(UC_ARM_REG_R0)==phase and engine.reg_read(UC_ARM_REG_R12)==20
   frame=engine.reg_read(UC_ARM_REG_SP)
   assert frame==sp-328 and list(struct.unpack('<14I',engine.mem_read(frame+272,56)))==before+[stop|1]
   svc.append(True);engine.reg_write(UC_ARM_REG_R0,33);engine.reg_write(UC_ARM_REG_PC,(address+2)|1)
  elif address==0x140143a:
   assert phase==2 and engine.reg_read(UC_ARM_REG_R0)==obj+12
   assert struct.unpack('<I',engine.mem_read(obj+8,4))[0]==0
   engine.emu_stop()
  elif address==0x143bafa:
   assert phase==3 and engine.reg_read(UC_ARM_REG_R0)==1
   assert struct.unpack('<I',engine.mem_read(obj+8,4))[0]==0xabcdef
   assert bytes(engine.mem_read(obj+32,1))==b'\x01'
   engine.emu_stop()
 u.hook_add(UC_HOOK_CODE,hook)
 try:u.emu_start(0x100001+(phase-1)*128,stop,count=1000)
 except Exception:
  print('NATIVE_STOP',phase,hex(u.reg_read(UC_ARM_REG_PC)),hex(u.reg_read(UC_ARM_REG_SP)),svc,flush=True);raise
 assert svc and [u.reg_read(r) for r in ds]==fps and u.reg_read(UC_ARM_REG_FPSCR)==fpscr
 if phase==1:
  assert u.reg_read(UC_ARM_REG_PC)==stop and u.reg_read(UC_ARM_REG_R0)==1
  assert struct.unpack('<I',u.mem_read(obj+8,4))[0]==0xabcdef and u.reg_read(UC_ARM_REG_SP)==sp+20
 else:assert u.reg_read(UC_ARM_REG_SP)==sp
 cases.append(dict(phase=phase,original_owner_effect=True,saved_offset=272,stack_delta=328,fp_preserved=True))
(out/'result.json').write_text(json.dumps(dict(result='PASS',hardware=False,cases=cases,
 limit='Actual producer and native prefix/displaced instructions; SVC boundary modeled, real target event admission still pending'),indent=2)+'\n')
print('EVIDENCE',out)
