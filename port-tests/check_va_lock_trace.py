#!/usr/bin/env python3
"""Exercise the original-image VirtualAudio observer without touching a device."""
import os
import subprocess
import sys
from datetime import datetime
from pathlib import Path

if os.environ.get('I9100_CPU_CAPPED') != '1':
    os.execvpe('taskset', ['taskset', '-c', '0-13', 'nice', '-n10', 'ionice', '-c2', '-n7',
                         sys.executable, '-B', __file__], dict(os.environ, I9100_CPU_CAPPED='1'))

repo = Path(__file__).resolve().parents[1]
out = repo / 'out' / ('va-lock-trace-check-' + datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
out.mkdir()
source = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t UInt32, mach_msg_type_number_t;
typedef struct { uint32_t r[13], sp, lr, pc, cpsr; } arm_saved_state_t;
typedef struct proc { int p_pid, p_idversion; void *task; char p_comm[16]; uint8_t p_uuid[16]; } *proc_t;
typedef struct { uint32_t all_image_info_addr, all_image_info_size, all_image_info_format; } task_dyld_info_data_t;
typedef void *task_info_t;
#define TASK_DYLD_INFO 17
#define TASK_DYLD_INFO_COUNT 3
#define TASK_DYLD_ALL_IMAGE_INFO_32 0
#define KERN_SUCCESS 0
#define OSMemoryBarrier() __sync_synchronize()
/* This fixture tests the retained read observer; the independent event
 * installer and native prefix have their production fixture. */
#define I9100_VA_LOCK_EVENTS_H
static void i9100_va_events_prepare(proc_t p,uint32_t image){(void)p;(void)image;}
static unsigned enabled=1,reads,bad_uuid,owner=123,task_cookie,stackcopies;
static const uint8_t image_uuid[16]={0x5d,0x29,0x3d,0x0f,0x57,0xc5,0x39,0x17,0xa8,0x3e,0x34,0x78,0x3e,0xfc,0x7e,0x9e};
static void *current_task(void){return &task_cookie;}
static void *current_thread(void){return current_task();}
static unsigned get_task_numacts(void *task){assert(task==current_task());return 2;}
static int ml_at_interrupt_context(void){return 0;}
static int ml_get_interrupts_enabled(void){return 1;}
static int get_preemption_level(void){return 0;}
static int PE_parse_boot_argn(const char *name,int *out,unsigned n){assert(!strcmp(name,"i9100xpcdiag") && n==4);*out=enabled;return 1;}
static int OSCompareAndSwap(unsigned old,unsigned new,volatile unsigned *value){if(*value!=old)return 0;*value=new;return 1;}
static int task_info(void *task,int type,task_info_t data,mach_msg_type_number_t *n){
 assert(task==current_task() && type==TASK_DYLD_INFO && *n==TASK_DYLD_INFO_COUNT);
 *(task_dyld_info_data_t *)data=(task_dyld_info_data_t){0x10000,84,TASK_DYLD_ALL_IMAGE_INFO_32};return 0;
}
static int copyin(uint32_t va,void *out,unsigned n){
 reads++;
 switch(va){
 case 0x10000: {uint32_t data[]={12,1,0x20000};assert(n==sizeof(data));memcpy(out,data,n);return 0;}
 case 0x20000: {uint32_t data[]={0x1400000,0x30000,0};assert(n==sizeof(data));memcpy(out,data,n);return 0;}
 case 0x30000: {
  const char path[]="/Library/Audio/Plug-Ins/HAL/VirtualAudio.plugin/VirtualAudio";
  assert(n==sizeof(path));memcpy(out,path,n);return 0;
 }
 case 0x1400000: {uint32_t data[]={0xfeedface,12,0,8,1,24,0};assert(n==sizeof(data));memcpy(out,data,n);return 0;}
 case 0x140001c: {uint32_t data[]={27,24};assert(n==sizeof(data));memcpy(out,data,n);return 0;}
 case 0x1400024: assert(n==16);memcpy(out,image_uuid,n);if(bad_uuid)((uint8_t*)out)[0]^=1;return 0;
 case 0x1636b04: {uint32_t data[23]={0};data[0]=0x162b498;data[2]=owner?0x40000:0;
  data[3]=0x4d555458;data[11]=owner;assert(n==sizeof(data));memcpy(out,data,n);return 0;}
 default:
  if(va>=0x70200&&va<0x70400&&n==8){uint32_t pair[]={va+16,0x1401bc9};memcpy(out,pair,n);return 0;}
  if(n==512&&va>=0x70000&&va<0x70400){memset(out,0xa5,n);stackcopies++;return 0;}
  return 14;
 }
}
#include "i9100_va_lock_trace.h"
int main(int argc,char **argv){
 assert(argc==3);
 struct proc storage={33,1,0,"mediaserverd",{0}};
 proc_t p=&storage;p->task=current_task();
 const uint8_t uuid[]={0xaf,0x72,0x56,0x4b,0xf8,0x71,0x3f,0xb8,0xb1,0x6e,0xe6,0x4c,0x5e,0xe8,0x55,0x68};
 memcpy(p->p_uuid,uuid,16);
 arm_saved_state_t state={.sp=0x70000,.cpsr=16};state.r[7]=0x70200;
 enabled=0;i9100_va_note(p,301,&state);assert(!reads);
 enabled=1;bad_uuid=1;i9100_va_note(p,301,&state);assert(!i9100_va_lock_trace[0]);
 i9100_va_search_calls=0;bad_uuid=0;i9100_va_note(p,301,&state);
 assert(i9100_va_lock_trace[0]==1 && i9100_va_lock_trace[8]==0x1400000);
 assert(i9100_va_lock_trace[1]==2 && i9100_va_lock_trace[3]==40 && i9100_va_lock_trace[12+14]==24);
 assert(i9100_va_lock_trace[12+8]==123 && i9100_va_lock_trace[12+16]==0x1401bc9);
 assert(i9100_va_first_stack[0]==1&&i9100_va_first_stack[13]==24&&i9100_va_first_stack[14]==12&&stackcopies==12);
 assert(i9100_va_first_stack[88]==0x70200&&i9100_va_first_stack[91]==0x70080&&i9100_va_first_stack[93]==512);
 uint32_t earliest[sizeof(i9100_va_first_stack)/4];memcpy(earliest,(const void*)i9100_va_first_stack,sizeof(earliest));
 FILE *first=fopen(argv[2],"wb");assert(first);fwrite(earliest,1,sizeof(earliest),first);fclose(first);
 i9100_va_note(p,301,&state);assert(i9100_va_lock_trace[0]==1);
 owner=0;i9100_va_note(p,301,&state);assert(i9100_va_lock_trace[0]==2 && !i9100_va_lock_trace[12+I9100_VA_STRIDE+8]);
 p->p_idversion++;unsigned previous=reads;i9100_va_note(p,301,&state);assert(reads==previous);
 p->p_idversion--;for(unsigned n=0;n<60;n++){owner=n+1;i9100_va_note(p,301,&state);}
 assert(i9100_va_lock_trace[0]==32);
 assert(!memcmp(earliest,(const void*)i9100_va_first_stack,sizeof(earliest))&&stackcopies==12);
 i9100_va_lock_trace[0]=i9100_va_lock_trace[4]=i9100_va_lock_trace[7]=i9100_va_lock_trace[8]=0;
 i9100_va_search_calls=0;
 memset((void*)i9100_va_first_stack,0,sizeof(i9100_va_first_stack));stackcopies=0;owner=123;
 state.sp=0x701f0;state.r[7]=0x70200;i9100_va_note(p,301,&state);
 assert(i9100_va_first_stack[14]==12&&i9100_va_first_stack[92]==UINT32_MAX&&i9100_va_first_stack[93]==0&&stackcopies==0);
 fputs("PASS earliest native FP chain and bounded 512B slots retained across later owners\n",stdout);
 FILE *f=fopen(argv[1],"wb");assert(f);fwrite((const void*)i9100_va_lock_trace,1,sizeof(i9100_va_lock_trace),f);fclose(f);
 puts("PASS exact plugin identity, disabled gate, owner transitions, reused identity rejection and bounded retention");
}
'''
(out / 'check.c').write_text(source)
subprocess.run(['clang', '-O1', '-g', '-fno-pie', '-no-pie', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', '-I' + str(repo / 'bsd/dev/arm'), str(out / 'check.c'),
                '-o', str(out / 'check')], check=True)
subprocess.run([str(out / 'check'), str(out / 'trace.bin'), str(out / 'first-stack.bin')], check=True)
print('EVIDENCE', out)
