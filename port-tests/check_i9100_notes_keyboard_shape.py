#!/usr/bin/env python3
"""Actual single-task decoded-shape installer, partial writes and rollback."""
import hashlib,json,os,subprocess,sys
from datetime import datetime
from pathlib import Path
if os.environ.get('I9100_CPU_CAPPED')!='1':
 os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1]
out=repo/'out'/('notes-keyboard-shape-check-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'));out.mkdir()
fixture=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t UInt32,vm_map_t,vm_map_offset_t;typedef int kern_return_t;
struct proc{unsigned p_pid;void*task;unsigned p_idversion;};typedef struct proc*proc_t;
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
#define EIO 5
#define OSMemoryBarrier() __sync_synchronize()
static uint32_t i9100_notes_keyboard_width_diag[12];
static unsigned slide=0x1000,threads=1,irq,masked,preempt,writes,protects,failwrite,failprotect,bad,restorefail,removed;
static uint8_t site[2][8],code[316],geometry[326];
static const uint8_t original[2][8]={{0x20,0x46,0xbd,0xe8,0,0x0d,0xf0,0xbd},
 {0x02,0xb0,0xbd,0xe8,0,0x0d,0xf0,0xbd}};
static void*current_task(void){return(void*)1;}
static vm_map_t current_map(void){return 1;}
static vm_map_t get_task_map(void*p){assert(p==(void*)1);return 1;}
static unsigned get_task_numacts(void*p){assert(p==(void*)1);return threads;}
static unsigned ml_at_interrupt_context(void){return irq;}
static unsigned ml_get_interrupts_enabled(void){return !masked;}
static unsigned get_preemption_level(void){return preempt;}
static unsigned site_index(uint32_t at){assert(at==0x331ef448+slide||at==0x33030af0+slide);return at==0x33030af0+slide;}
static int copyin(uint32_t at,void*p,unsigned n){unsigned index=site_index(at);assert(n==8);memcpy(p,site[index],8);if(bad==index+1)((uint8_t*)p)[0]^=1;return 0;}
static int copyout(const void*p,uint32_t at,unsigned n){writes++;
 if(at==0x100000){assert(n==sizeof(code));memcpy(code,p,n);}
 else if(at==0x100200){assert(n==sizeof(geometry));memcpy(geometry,p,n);}
 else{assert(n==8);memcpy(site[site_index(at)],p,n);}
 return writes==failwrite||(restorefail&&writes>failwrite)?14:0;}
static int vm_map_enter(vm_map_t m,uint32_t*at,unsigned n,unsigned mask,unsigned flags,void*obj,unsigned off,int copy,unsigned prot,unsigned max,unsigned inherit){assert(m==1&&n==4096);*at=0x100000;return 0;}
static int vm_map_protect(vm_map_t m,uint32_t lo,uint32_t hi,unsigned prot,unsigned max){assert(m==1&&hi==lo+4096&&!max&&(prot==5||prot==19));protects++;return protects==failprotect?2:0;}
static int vm_map_remove(vm_map_t m,uint32_t lo,uint32_t hi,unsigned flags){assert(m==1&&lo==0x100000&&hi==lo+4096);removed++;return 0;}
static void flush_dcache(uint32_t at,unsigned n,int p){assert(!p&&(n==512+sizeof(geometry)||n==8));}
static void invalidate_icache(uint32_t at,unsigned n,int p){flush_dcache(at,n,p);}
#include "i9100_notes_keyboard_shape.h"
static void reset(void){
 memcpy(site,original,sizeof(site));threads=1;irq=masked=preempt=writes=protects=failwrite=failprotect=bad=restorefail=removed=0;
 memset((void*)i9100_notes_keyboard_shape_diag,0,48);i9100_notes_keyboard_shape_diag[0]=2;
 i9100_notes_keyboard_width_diag[1]=2;i9100_notes_keyboard_width_diag[2]=42;i9100_notes_keyboard_width_diag[3]=1;i9100_notes_keyboard_width_diag[5]=slide;
}
int main(int argc,char**argv){
 struct proc p={42,(void*)1,7};reset();
 assert(!i9100_notes_keyboard_shape_prepare(&p,slide)&&i9100_notes_keyboard_shape_diag[1]==2&&writes==4&&!removed);
 static const uint32_t installed[2][2]={{0xf000f8dfU,0x100001U},{0xf000f8dfU,0x100201U}};
 assert(!memcmp(site,installed,sizeof(site))&&i9100_notes_keyboard_shape_diag[9]==3);
 FILE*f=fopen(argv[1],"wb");assert(f);fwrite(code,1,sizeof(code),f);fwrite(geometry,1,sizeof(geometry),f);fclose(f);
 for(unsigned n=1;n<=5;n++){reset();failprotect=n;assert(!i9100_notes_keyboard_shape_prepare(&p,slide));
  assert(i9100_notes_keyboard_shape_diag[1]==3&&removed==1&&!memcmp(site,original,sizeof(site)));}
 for(unsigned n=1;n<=4;n++){reset();failwrite=n;assert(!i9100_notes_keyboard_shape_prepare(&p,slide));
  assert(i9100_notes_keyboard_shape_diag[1]==3&&removed==1&&!memcmp(site,original,sizeof(site)));}
 reset();failwrite=4;restorefail=1;assert(i9100_notes_keyboard_shape_prepare(&p,slide)==EIO&&!removed);
 for(unsigned n=0;n<5;n++){reset();if(n==0)threads=2;if(n==1)irq=1;if(n==2)masked=1;if(n==3)preempt=1;if(n==4)i9100_notes_keyboard_width_diag[2]++;
  assert(!i9100_notes_keyboard_shape_prepare(&p,slide)&&!writes&&!protects);}
 for(unsigned n=1;n<=2;n++){reset();bad=n;assert(!i9100_notes_keyboard_shape_prepare(&p,slide)&&!writes&&!protects);}
 puts("PASS dual shape installer, 9 rollback faults, unsafe restore and task/context/width refusals");
}
'''
(out/'fixture.c').write_text(fixture)
for index,argv in enumerate((
 ['clang','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(repo/'bsd/dev/arm'),str(out/'fixture.c'),'-o',str(out/'fixture')],
 [str(out/'fixture'),str(out/'code.bin')],
 ['arm-none-eabi-as','-march=armv7-a',str(repo/'port-tests/notes-keyboard-shape.s'),'-o',str(out/'template.o')],
 ['arm-none-eabi-objcopy','-O','binary','-j','.text',str(out/'template.o'),str(out/'template.bin')],
 ['arm-none-eabi-as','-march=armv7-a','--defsym','shape_role=2',str(repo/'port-tests/notes-keyboard-shape.s'),'-o',str(out/'geometry.o')],
 ['arm-none-eabi-objcopy','-O','binary','-j','.text',str(out/'geometry.o'),str(out/'geometry.bin')])):
 r=subprocess.run(argv,capture_output=True,text=True);(out/f'command-{index}.log').write_text(r.stdout+r.stderr);r.check_returncode()
 if r.stdout:print(r.stdout.strip())
assert (out/'code.bin').read_bytes()==(out/'template.bin').read_bytes()+(out/'geometry.bin').read_bytes()[:-2]
(out/'result.json').write_text(json.dumps(dict(result='PASS',hardware=False,
 header_sha256=hashlib.sha256((repo/'bsd/dev/arm/i9100_notes_keyboard_shape.h').read_bytes()).hexdigest(),
 template_sha256=hashlib.sha256((out/'code.bin').read_bytes()).hexdigest()),indent=2)+'\n')
print('EVIDENCE',out)
