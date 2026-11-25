#!/usr/bin/env python3
"""Actual UUID-gated mmap observer with failures and single/multi thread data."""
import os,subprocess,sys
from pathlib import Path
from datetime import datetime
if os.environ.get('I9100_CPU_CAPPED')!='1':
 os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1];out=repo/'out'/('va-map-observation-check-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'));out.mkdir()
source=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t UInt32;
struct proc{unsigned p_pid;void*task;unsigned p_idversion;char p_comm[16];uint8_t p_uuid[16];};typedef struct proc*proc_t;
typedef struct{uint32_t r[13],sp,lr,pc,cpsr;}arm_saved_state_t;
struct mmap_args{uint32_t addr,len;int prot,flags,fd;int64_t pos;};
#define VM_PROT_READ 1
#define OSMemoryBarrier() __sync_synchronize()
static unsigned enabled=1,irq,masked,preempt,threads=10,reads,bad_uuid,failcopy;
static void*current_task(void){return(void*)1;}static void*current_thread(void){return(void*)2;}
static unsigned ml_at_interrupt_context(void){return irq;}
static unsigned ml_get_interrupts_enabled(void){return !masked;}
static unsigned get_preemption_level(void){return preempt;}
static unsigned get_task_numacts(void*p){assert(p==(void*)1);return threads;}
static int PE_parse_boot_argn(const char*n,int*v,unsigned size){assert(!strcmp(n,"i9100xpcdiag")&&size==4);*v=enabled;return 1;}
static int OSCompareAndSwap(unsigned a,unsigned b,volatile unsigned*p){return __sync_bool_compare_and_swap(p,a,b);}
static int copyin(uint32_t at,void*p,unsigned n){
 reads++;if(reads==failcopy)return 14;
 if(at==0x1400000){assert(n==28);uint32_t h[]={0xfeedface,12,0,8,1,24,0};memcpy(p,h,n);}
 else if(at==0x140001c){assert(n==8);uint32_t lc[]={27,24};memcpy(p,lc,n);}
 else{assert(at==0x1400024&&n==16);uint8_t u[]={0x5d,0x29,0x3d,0x0f,0x57,0xc5,0x39,0x17,0xa8,0x3e,0x34,0x78,0x3e,0xfc,0x7e,0x9e};memcpy(p,u,n);if(bad_uuid)((uint8_t*)p)[0]^=1;}
 return 0;}
#include "i9100_va_map_observation.h"
int main(int argc,char**argv){
 struct proc p={33,(void*)1,8,"mediaserverd",{0xaf,0x72,0x56,0x4b,0xf8,0x71,0x3f,0xb8,0xb1,0x6e,0xe6,0x4c,0x5e,0xe8,0x55,0x68}};
 struct mmap_args a={0x1400000,0x228000,5,0x12,7,0};arm_saved_state_t s={.cpsr=16,.pc=0x39900008,.lr=0x39912300};
 for(unsigned n=0;n<10;n++){
  unsigned old=reads;
  if(n==0)enabled=0;if(n==1)irq=1;if(n==2)masked=1;if(n==3)preempt=1;
  if(n==4)a.pos=4096;if(n==5)a.fd=-1;if(n==6)s.cpsr=19;
  if(n==7)strcpy(p.p_comm,"Other");if(n==8)p.p_uuid[0]^=1;
  i9100_va_map_note(&p,197,&a,0,n==9?14:0,0x1400000,&s);assert(reads==old&&!i9100_va_map_observation[3]);
  enabled=1;irq=masked=preempt=0;a.pos=0;a.fd=7;s.cpsr=16;strcpy(p.p_comm,"mediaserverd");
  if(n==8)p.p_uuid[0]^=1;
 }
 bad_uuid=1;i9100_va_map_note(&p,197,&a,0,0,0x1400000,&s);assert(!i9100_va_map_observation[3]);bad_uuid=0;
 for(unsigned n=1;n<=3;n++){reads=0;failcopy=n;i9100_va_map_note(&p,197,&a,0,0,0x1400000,&s);assert(!i9100_va_map_observation[3]);}
 failcopy=0;i9100_va_map_note(&p,197,&a,0,0,0x1400000,&s);
 assert(i9100_va_map_observation[3]==1&&i9100_va_map_observation[4+11]==10);
 threads=1;i9100_va_map_note(&p,197,&a,0,0,0x1400000,&s);assert(i9100_va_map_observation[4+16+11]==1);
 for(unsigned n=0;n<20;n++)i9100_va_map_note(&p,197,&a,0,0,0x1400000,&s);
 assert(i9100_va_map_observation[3]==8);
 FILE*f=fopen(argv[1],"wb");assert(f);fwrite((const void*)i9100_va_map_observation,1,sizeof(i9100_va_map_observation),f);fclose(f);
 puts("PASS actual exact UUID mmap observations, errors/context/no-read gates, 1/10 thread values and bounded retention");
}
'''
(out/'check.c').write_text(source)
for n,cc in enumerate((['clang','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all',
 '-I'+str(repo/'bsd/dev/arm'),str(out/'check.c'),'-o',str(out/'check')],[str(out/'check'),str(out/'map.bin')])):
 r=subprocess.run(cc,text=True,capture_output=True);(out/f'command-{n}.log').write_text(r.stdout+r.stderr);r.check_returncode()
 if r.stdout:print(r.stdout.strip())
print('EVIDENCE',out)
