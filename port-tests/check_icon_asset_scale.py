#!/usr/bin/env python3
"""Run actual resource patch gates and failures with modeled VM/copy operations."""
import os
import subprocess
import sys
from datetime import datetime
from pathlib import Path

if os.environ.get('I9100_CPU_CAPPED') != '1':
    os.execvpe('taskset', ['taskset', '-c', '0-13', 'nice', '-n10', 'ionice', '-c2', '-n7',
                         sys.executable, '-B', __file__], dict(os.environ, I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1]
out=repo/'out'/('icon-asset-scale-check-'+datetime.now().strftime('%Y%m%d-%H%M%S'))
out.mkdir()
source=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t UInt32,vm_map_t;
typedef int kern_return_t;
struct proc {unsigned p_pid;void *task;char p_comm[16];uint8_t p_uuid[16];};typedef struct proc *proc_t;
typedef struct {uint32_t cpsr,pc;} arm_saved_state_t;
#define FALSE 0
#define KERN_SUCCESS 0
#define VM_PROT_READ 1
#define VM_PROT_WRITE 2
#define VM_PROT_EXECUTE 4
#define VM_PROT_COPY 16
#define SIGKILL 9
#define OSMemoryBarrier() __sync_synchronize()
static unsigned irq,threads=1,abi=6,canvas=360,writes,protects,kills,failwrite,failprotect,badimage;
static uint8_t bytes[2][8];
static const uint8_t originals[2][8]={{0xb9,0x68,0x82,0x46,0,0x91,0x42,0xf2},{0xb8,0x68,0x5b,0x46,0x58,0xf8,4,0x1c}};
static unsigned get_task_numacts(void *p){(void)p;return threads;}
static int ml_at_interrupt_context(void){return irq;}
static int ml_get_interrupts_enabled(void){return 1;}
static int get_preemption_level(void){return 0;}
static int PE_parse_boot_argn(const char *name,int *out,unsigned n){assert(n==4);*out=!strcmp(name,"i9100uicanvas")?canvas:abi;return 1;}
static int OSCompareAndSwap(unsigned before,unsigned after,volatile unsigned *p){if(*p!=before)return 0;*p=after;return 1;}
static vm_map_t current_map(void){return 1;}
static int vm_map_protect(vm_map_t m,uint32_t from,uint32_t to,unsigned bits,int max){
 assert(m==1 && from==0x355dd000 && to==from+4096 && max==0);
 assert(bits==(VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY) || bits==(VM_PROT_READ|VM_PROT_EXECUTE));
 protects++;return protects==failprotect?2:0;
}
static int copyin(uint32_t p,void *out,unsigned n){
 if(p==0x355da000){uint32_t h[]={0xfeedface,12,0,0,1,24,0};assert(n==28);memcpy(out,h,n);return 0;}
 if(p==0x355da01c){uint32_t c[]={27,24};assert(n==8);memcpy(out,c,n);return 0;}
 if(p==0x355da024){uint8_t u[]={0x36,0x28,0x6c,0x22,0xba,0xc9,0x3c,0x6f,0xa6,0x8c,0xa9,0xfe,0x3d,0x73,0x91,0x85};assert(n==16);memcpy(out,u,n);if(badimage)((uint8_t*)out)[0]^=1;return 0;}
 assert(n==8 && (p==0x355ddf2a || p==0x355ddf4e));memcpy(out,bytes[p==0x355ddf4e],n);return 0;
}
static int copyout(const void *in,uint32_t p,unsigned n){
 assert(n==2 && (p==0x355ddf2a || p==0x355ddf4e));writes++;
 /* A failed copy can have modified part of the destination. */
 memcpy(bytes[p==0x355ddf4e],in,n);return writes==failwrite?14:0;
}
static void flush_dcache(uint32_t p,unsigned n,int phys){assert(p==0x355dd000 && n==4096 && !phys);}
static void invalidate_icache(uint32_t p,unsigned n,int phys){flush_dcache(p,n,phys);}
static void psignal(proc_t p,int sig){(void)p;assert(sig==SIGKILL);kills++;}
#include "i9100_icon_assets.h"
static void reset(void){memset((void*)i9100_icon_assets_diag,0,sizeof(i9100_icon_assets_diag));memcpy(bytes,originals,sizeof(bytes));writes=protects=kills=failwrite=failprotect=badimage=irq=0;threads=1;}
int main(void){
 struct proc p={72,(void*)1,"lsd",{0x56,0x62,0x68,0xcf,0x71,0x7b,0x33,0x5e,0x98,0xdd,0xba,0x10,0xca,0x93,0x15,0xab}};
 arm_saved_state_t state={16,0x393cdc34};
 reset();i9100_icon_assets_prepare(&p,372,&state);
 assert(i9100_icon_assets_diag[0][0]==2 && writes==2 && protects==2 && !kills);
 assert(bytes[0][0]==2 && bytes[0][1]==0x21 && bytes[1][0]==2 && bytes[1][1]==0x20);
 assert(!memcmp(bytes[0]+2,originals[0]+2,6) && !memcmp(bytes[1]+2,originals[1]+2,6));
 i9100_icon_assets_prepare(&p,372,&state);assert(writes==2);
 reset();failwrite=2;i9100_icon_assets_prepare(&p,372,&state);
 assert(i9100_icon_assets_diag[0][0]==3 && !memcmp(bytes,originals,sizeof(bytes)) && !kills);
 reset();failprotect=2;i9100_icon_assets_prepare(&p,372,&state);assert(kills==1);
 reset();failprotect=1;i9100_icon_assets_prepare(&p,372,&state);assert(!writes && !kills);
 reset();badimage=1;i9100_icon_assets_prepare(&p,372,&state);assert(!writes && !protects);
 reset();threads=2;i9100_icon_assets_prepare(&p,372,&state);assert(!writes);
 reset();irq=1;i9100_icon_assets_prepare(&p,372,&state);assert(!writes);
 puts("PASS original image gates, two-byte scale edits, partial write rollback and protection failure handling");
}
'''
(out/'check.c').write_text(source)
subprocess.run(['clang','-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I'+str(repo/'bsd/dev/arm'),str(out/'check.c'),'-o',str(out/'check')],check=True)
subprocess.run([str(out/'check')],check=True)
print('EVIDENCE',out)
