#!/usr/bin/env python3
"""Exercise the actual signal/exit observers; no signal suppression or device."""
import hashlib,json,os,subprocess,sys
from datetime import datetime
from pathlib import Path
if os.environ.get('I9100_CPU_CAPPED')!='1':
 os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',
  sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1]
out=repo/'out'/('notes-signal-check-'+datetime.now().strftime('%Y%m%d-%H%M%S'));out.mkdir()
def function(path,name):
 text=path.read_text();start=text.index('static void '+name+'(')
 brace=text.index('{',start);depth=1;end=brace+1
 while depth:
  depth+=(text[end]=='{')-(text[end]=='}');end+=1
 return text[start:end]
signals=repo/'bsd/kern/kern_sig.c';exits=repo/'bsd/kern/kern_exit.c'
source=r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
typedef uint32_t UInt32;
struct task{unsigned kernel;void *process;};typedef struct task *task_t;
struct proc{int p_pid;unsigned p_idversion;task_t task;unsigned p_lflag,p_flag,p_csflags;char p_comm[16];};
typedef struct proc *proc_t;
struct thread{task_t task;};typedef struct thread *thread_t;
struct uthread{unsigned uu_exception,uu_code,uu_subcode;};
typedef struct{unsigned pc,lr,cpsr;}arm_saved_state_t;
#define PROC_NULL ((proc_t)0)
#define TASK_NULL ((task_t)0)
#define P_LEXIT 1
#define P_REBOOT 2
#define SIGTERM 15
#define SIGKILL 9
#define SIGABRT 6
#define OSMemoryBarrier() __sync_synchronize()
#define WIFSIGNALED(v) ((v)&127)
#define WTERMSIG(v) ((v)&127)
#define WIFEXITED(v) (!WIFSIGNALED(v))
#define WEXITSTATUS(v) ((v)>>8)
static unsigned irq,enabled=1,oldsignals,oldexits,earlyexits,mediarequests;
static struct task target_task,source_task,kernel_task={1,0};
static struct thread selfthread;
static arm_saved_state_t state={0x31234567,0x37654321,16};
static task_t current;
volatile uint32_t i9100_init_term_diag[1+16*13],i9100_media_signal_diag[1+8*13];
volatile uint32_t i9100_notes_signal_diag[1+16*16],i9100_notes_exit_diag[1+8*12];
volatile uint32_t i9100_media_lifecycle_diag[1+8*10],i9100_mdns_lifecycle_diag[1+8*9];
unsigned vm_page_free_count=12345;
static int PE_parse_boot_argn(const char *n,int *v,unsigned size){
 assert(!strcmp(n,"i9100xpcdiag") && size==4);*v=enabled;return 1;}
static unsigned ml_at_interrupt_context(void){return irq;}
static task_t current_task(void){return current;}
static thread_t current_thread(void){return &selfthread;}
static task_t get_threadtask(thread_t t){return t->task;}
static unsigned is_kerneltask(task_t t){return t->kernel;}
static void *get_bsdtask_info(task_t t){return t->process;}
static void *find_user_regs(thread_t t){(void)t;return &state;}
static int OSCompareAndSwap(unsigned a,unsigned b,volatile unsigned *p){return __sync_bool_compare_and_swap(p,a,b);}
static void i9100_media_kill_note(proc_t p,arm_saved_state_t *s,int signum,unsigned flavor){
 (void)p;(void)s;(void)signum;(void)flavor;mediarequests++;}
static void ios7i9100_signal_request(unsigned a,unsigned b,unsigned c,unsigned d,const char *n,unsigned e,unsigned f,unsigned g,unsigned h,unsigned i){
 (void)a;(void)b;(void)c;(void)d;(void)n;(void)e;(void)f;(void)g;(void)h;(void)i;oldsignals++;}
static void i9100_early_exit_note(proc_t p,int rv,thread_t t,struct uthread *u){(void)p;(void)rv;(void)t;(void)u;earlyexits++;}
static unsigned i9100_mdns_observation_role(const char *name){return !strcmp(name,"mDNSResponder");}
static void ios7i9100_process_exit(unsigned a,unsigned b,unsigned c,unsigned d,unsigned e,unsigned f,unsigned g,unsigned h,unsigned i,unsigned j){
 (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;(void)j;oldexits++;}
'''
source+=function(signals,'i9100_springboard_signal_note')+'\n'
source+=function(exits,'i9100_springboard_exit_note')+'\n'
source+=r'''
static void reset(void){
 memset((void*)i9100_notes_signal_diag,0,sizeof(i9100_notes_signal_diag));
 memset((void*)i9100_notes_exit_diag,0,sizeof(i9100_notes_exit_diag));
 irq=oldsignals=oldexits=earlyexits=mediarequests=0;enabled=1;state.cpsr=16;
}
int main(void){
 struct proc target={42,7,&target_task,0,0,0x123,"MobileNotes"};
 struct proc sender={59,3,&source_task,0,0,0,"SpringBoard"};
 target_task.process=&target;source_task.process=&sender;current=&source_task;selfthread.task=current;
 reset();struct proc before=target;
 i9100_springboard_signal_note(&target,SIGKILL,0x80012345,2);
 const volatile uint32_t *r=i9100_notes_signal_diag+1;
 assert(i9100_notes_signal_diag[0]==1 && r[0]==42 && r[1]==9 && r[2]==59);
 assert(r[3]==state.pc && r[4]==state.lr && r[5]==0x80012345 && !r[6] && r[7]==2);
 assert(!memcmp((const void*)(r+8),"SpringBoard",11) && r[13]==7 && r[15]==1);
 assert(!memcmp(&target,&before,sizeof(target)) && !oldsignals && !mediarequests);
 reset();irq=1;i9100_springboard_signal_note(&target,SIGKILL,0x80012345,0);
 assert(!r[2] && !r[3] && !r[4] && r[6] && !memcmp((const void*)(r+8),"kernel",6));
 reset();current=&kernel_task;selfthread.task=current;i9100_springboard_signal_note(&target,SIGKILL,1,0);
 assert(!r[2] && !r[3] && !r[4]);
 reset();current=&source_task;selfthread.task=current;state.cpsr=19;
 i9100_springboard_signal_note(&target,SIGKILL,1,0);assert(r[2]==59 && !r[3] && !r[4]);
 for(unsigned n=0;n<7;n++){
  reset();struct proc p=target;
  if(n==0)enabled=0;if(n==1)p.p_lflag=P_LEXIT;if(n==2)p.p_flag=P_REBOOT;
  if(n==3)p.task=0;if(n==4)p.task=&kernel_task;if(n==5)strcpy(p.p_comm,"Other");
  i9100_springboard_signal_note(n==6?0:&p,SIGKILL,1,0);assert(!i9100_notes_signal_diag[0]);
 }
 reset();i9100_springboard_signal_note(&target,2,1,0);assert(!i9100_notes_signal_diag[0]);
 reset();for(unsigned n=0;n<20;n++)i9100_springboard_signal_note(&target,9,1,0);
 assert(i9100_notes_signal_diag[0]==16);
 reset();strcpy(target.p_comm,"SpringBoard");i9100_springboard_signal_note(&target,9,1,0);
 assert(oldsignals==1 && !i9100_notes_signal_diag[0]);strcpy(target.p_comm,"MobileNotes");
 struct uthread ut={1,2,3};
 reset();current=&source_task;selfthread.task=current;
 i9100_springboard_exit_note(&target,9,&selfthread,&ut);
 r=i9100_notes_exit_diag+1;
 assert(r[0]==42 && r[1]==7 && r[3]==9 && !r[4] && !r[5] && !r[6] && !r[7]);
 assert(r[8]==0x123 && r[9]==12345 && r[11]==1 && earlyexits==1 && !oldexits);
 reset();selfthread.task=&target_task;i9100_springboard_exit_note(&target,6,&selfthread,&ut);
 assert(r[4] && r[5]==1 && r[6]==2 && r[7]==3);
 reset();enabled=0;i9100_springboard_exit_note(&target,9,&selfthread,&ut);assert(!i9100_notes_exit_diag[0]);
 reset();for(unsigned n=0;n<12;n++)i9100_springboard_exit_note(&target,9,&selfthread,&ut);
 assert(i9100_notes_exit_diag[0]==8);
 reset();strcpy(target.p_comm,"SpringBoard");i9100_springboard_exit_note(&target,9,&selfthread,&ut);
 assert(oldexits==1 && !i9100_notes_exit_diag[0]);
 puts("PASS actual signal/exit observers: Notes target identity, IRQ foreign context, disabled/exiting guards, bounded tables and unchanged existing callbacks");
}
'''
(out/'check.c').write_text(source)
commands=[['clang','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined',
 '-fno-sanitize-recover=all',str(out/'check.c'),'-o',str(out/'check')],[str(out/'check')]]
for n,cmd in enumerate(commands):
 r=subprocess.run(cmd,text=True,capture_output=True)
 (out/f'command-{n}.log').write_text(r.stdout+r.stderr);r.check_returncode()
 if r.stdout:print(r.stdout.strip())
(out/'result.json').write_text(json.dumps(dict(result='PASS',hardware=False,
 sources={str(p.relative_to(repo)):hashlib.sha256(p.read_bytes()).hexdigest() for p in (signals,exits)},
 limit='Actual observer functions extracted verbatim, task/signal context modeled; does not identify current phone kill sender'),indent=2)+'\n')
print('EVIDENCE',out)
