#!/usr/bin/env python3
"""Compile the actual postsig observer with adversarial task/VM/context models."""
import os,sys
if os.environ.get('I9100_CPU_CAPPED')!='1':
    os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',
        sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
from datetime import datetime
from pathlib import Path
import hashlib,subprocess
repo=Path(__file__).resolve().parents[1];original=(repo/'bsd/kern/kern_sig.c').read_text()
start=original.index('static int i9100_assets_exception_string(')
end=original.index('\n}\n#endif\n#if BOARD_CONFIG_QSD8250_LEO',start)+2
body=original[start:end]
out=repo/'out'/('assets-abort-snapshot-'+datetime.now().strftime('%Y%m%d-%H%M%S'));out.mkdir()
source=r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <errno.h>
#include <signal.h>
typedef uint32_t UInt32;
typedef uintptr_t user_addr_t;
struct proc {unsigned p_pid;void *task;char p_comm[17];};
typedef struct proc *proc_t;
typedef struct {unsigned r[13],sp,lr,pc,cpsr;} arm_saved_state_t;
static struct proc target={90,(void*)0x1234,"assetsd"},other={91,(void*)0x1234,"assetsd"};
static proc_t current=&target;
static void *task=(void*)0x1234;
static arm_saved_state_t regs;
static unsigned char memory[4096];
static int irq,interrupts=1,enabled=1,vmfail,oldslots;
static proc_t current_proc(void){return current;}
static void *current_thread(void){return (void*)0x4567;}
static void *get_threadtask(void *t){return task;}
static int ml_at_interrupt_context(void){return irq;}
static int ml_get_interrupts_enabled(void){return interrupts;}
static int PE_parse_boot_argn(const char*n,void*p,size_t z){memcpy(p,&enabled,z);return 1;}
static arm_saved_state_t *find_user_regs(void*t){return &regs;}
static int copyin(user_addr_t at,void*out,size_t n){
 if(!vmfail && n==4 && (at==0x394441f4U || at==0x394441f8U)){
  unsigned v=at==0x394441f4U?4:8;memcpy(out,&v,4);return 0;
 }
 if(vmfail || at<0x10000 || at+n>0x11000)return 14;memcpy(out,memory+at-0x10000,n);return 0;
}
static int copyinstr(user_addr_t at,char*out,size_t n,size_t*z){return 14;}
static int OSCompareAndSwap(unsigned a,unsigned b,volatile unsigned*p){if(*p!=a)return 0;*p=b;return 1;}
#define OSMemoryBarrier() ((void)0)
#define bzero(p,n) memset(p,0,n)
'''+f'#include "{repo}/pexpert/arm/i9100_abort_observation.h"\n'+r'''
static void i9100_ios6_slab_bytes(const struct I9100AbortTrace*p,int b){}
void ios7i9100_abort_publish(const struct I9100AbortTrace*p){oldslots++;}
void ios7i9100_backboard_abort_publish(const struct I9100AbortTrace*p){oldslots++;}
volatile uint32_t i9100_tccd_error_diag[36];
volatile struct I9100AbortTrace i9100_assets_abort_trace;
volatile uint32_t i9100_assets_abort_diag[277]={1,0,0,0};
volatile uint32_t i9100_assets_exception_diag[240]={1,0};
static volatile UInt32 i9100_assets_abort_guard;
'''+body+r'''
static void reset(void){
 memset((void*)i9100_assets_abort_diag,0,sizeof(i9100_assets_abort_diag));i9100_assets_abort_diag[0]=1;
 memset((void*)&i9100_assets_abort_trace,0,sizeof(i9100_assets_abort_trace));i9100_assets_abort_guard=0;
 memset((void*)i9100_assets_exception_diag,0,sizeof(i9100_assets_exception_diag));i9100_assets_exception_diag[0]=1;
 irq=vmfail=0;interrupts=enabled=1;current=&target;task=target.task;
 regs.sp=0x10000;regs.r[7]=0x10010;regs.cpsr=0x10;regs.pc=0x39201000;regs.lr=0x39202000;
 unsigned frames[6]={0x10020,0x31001001,0x10030,0x31002001,0,0x31003001};
 memset(memory,0x42,sizeof(memory));memcpy(memory+16,frames,8);memcpy(memory+32,frames+2,8);memcpy(memory+48,frames+4,8);
}
int main(void){
 reset();i9100_springboard_abort_note(&target,SIGABRT);
 assert(i9100_assets_abort_diag[1]==1 && i9100_assets_abort_diag[3]==1024);
 assert(i9100_assets_abort_trace.pid==90 && i9100_assets_abort_trace.count==3);
 assert(i9100_assets_abort_diag[17]==0x10000 && i9100_assets_abort_diag[19]==regs.pc);
 assert(!memcmp((void*)&i9100_assets_abort_diag[21],memory,1024) && !oldslots);
 current=&other;i9100_springboard_abort_note(&other,SIGABRT);assert(i9100_assets_abort_trace.pid==90);
 reset();current=&other;i9100_springboard_abort_note(&target,SIGABRT);assert(!i9100_assets_abort_diag[1]);
 reset();task=(void*)0x9999;i9100_springboard_abort_note(&target,SIGABRT);assert(!i9100_assets_abort_diag[1]);
 reset();irq=1;i9100_springboard_abort_note(&target,SIGABRT);assert(!i9100_assets_abort_diag[1]);
 reset();interrupts=0;i9100_springboard_abort_note(&target,SIGABRT);assert(!i9100_assets_abort_diag[1]);
 reset();enabled=0;i9100_springboard_abort_note(&target,SIGABRT);assert(!i9100_assets_abort_diag[1]);
 reset();regs.cpsr=0x13;i9100_springboard_abort_note(&target,SIGABRT);assert(!i9100_assets_abort_diag[1]);
 reset();i9100_springboard_abort_note(&target,SIGTERM);assert(!i9100_assets_abort_diag[1]);
 reset();vmfail=1;i9100_springboard_abort_note(&target,SIGABRT);
 assert(i9100_assets_abort_diag[1]==1 && i9100_assets_abort_diag[2]==14 && !i9100_assets_abort_diag[3]);
 reset();regs.sp=0x3fffff00;regs.r[7]=0;i9100_springboard_abort_note(&target,SIGABRT);
 assert(i9100_assets_abort_diag[1]==1 && i9100_assets_abort_diag[2]==EINVAL && !i9100_assets_abort_diag[3]);
 reset();struct I9100AbortTrace trace={0};trace.sp=0x10000;trace.count=5;
 trace.frames[0]=0x39280973;trace.frames[3]=0x38dcfa77;trace.frames[4]=0x3881c07b;
 unsigned local=((0x10180+8-96)&~15)-64,slots[16]={0};slots[5]=0x10a00;slots[6]=2;
 memcpy(memory+local-0x10000,slots,sizeof(slots));
 unsigned magic[2]={0x432b2b00,0x474e5543};memcpy(memory+0xa00,magic,8);
 unsigned ptr=0x10b80;memcpy(memory+0x9f8,&ptr,4);
 unsigned object[8]={0x3942becc,0x10c00,0x10d00};memcpy(memory+0xb80,object,sizeof(object));
 unsigned string[2]={0x3942b904,0x8c};memcpy(memory+0xc00,string,8);memcpy(memory+0xd00,string,8);
 memory[0xc08]=9;memcpy(memory+0xc09,"Exception",9);
 memory[0xd08]=12;memcpy(memory+0xd09,"model reason",12);
 i9100_assets_exception_note(&trace,0x10180);
 assert(i9100_assets_exception_diag[1] && !i9100_assets_exception_diag[2]);
 assert(i9100_assets_exception_diag[5]==0x10b80 && i9100_assets_exception_diag[8]==9 && i9100_assets_exception_diag[9]==12);
 assert(!memcmp((void*)&i9100_assets_exception_diag[48],"Exception",9));
 assert(!memcmp((void*)&i9100_assets_exception_diag[112],"model reason",12));
 trace.frames[3]++;i9100_assets_exception_note(&trace,0x10180);assert(i9100_assets_exception_diag[2]==1);
 puts("PASS actual postsig assets observer: own task/user mode, first-only publication, original registers/VM bytes, foreign task/context/disabled/signal refusal, VM-fault and stack bounds; kernel/VM backends modeled");
}
'''
(out/'test.c').write_text(source);(out/'source-function.sha256').write_text(hashlib.sha256(body.encode()).hexdigest()+'\n')
subprocess.run(['cc','-O1','-g','-fsanitize=address,undefined',str(out/'test.c'),'-o',str(out/'test')],check=True)
subprocess.run([str(out/'test')],check=True);print('EVIDENCE',out)
