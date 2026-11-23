#!/usr/bin/env python3
"""Run the real assetsd observer against explicit syscall/copy/context models."""
import os,sys
if os.environ.get('I9100_CPU_CAPPED')!='1':
    os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',
        sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
from datetime import datetime
from pathlib import Path
import subprocess
repo=Path(__file__).resolve().parents[1]
out=repo/'out'/('assets-observation-'+datetime.now().strftime('%Y%m%d-%H%M%S'));out.mkdir()
source=r'''
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
typedef uint32_t UInt32;
typedef uintptr_t user_addr_t;
struct proc {unsigned p_pid,p_idversion;void *task;char p_comm[17];};
typedef struct proc *proc_t;
typedef struct {unsigned pc,lr;} arm_saved_state_t;
struct execve_args {user_addr_t fname,argp,envp;};
struct posix_spawn_args {user_addr_t pid,path,adesc,argv,envp;};
struct __mac_syscall_args {user_addr_t policy;int call;user_addr_t arg;};
struct exit_args {int rval;};
struct write_args {int fd;user_addr_t cbuf;size_t nbyte;};
struct open_args {user_addr_t path;int flags,mode;};
struct stat64_args {user_addr_t path;};
struct lstat64_args {user_addr_t path;};
struct access_args {user_addr_t path;};
struct mkdir_args {user_addr_t path;};
struct flock_args {int fd,how;};
struct fcntl_args {int fd,cmd;};
enum {SYS_execve=59,SYS_posix_spawn=244,SYS___mac_syscall=381,SYS_exit=1,SYS_write=4,SYS_write_nocancel=397};
enum {SYS_open=5,SYS_open_nocancel=398,SYS_stat64=338,SYS_lstat64=340,SYS_access=33,SYS_mkdir=136,SYS_flock=131,SYS_fcntl=92,SYS_fcntl_nocancel=406};
static int enabled=1,irq=0,preempt=0,copy_calls=0;
static int ml_at_interrupt_context(void){return irq;}
static int ml_get_interrupts_enabled(void){return 1;}
static int get_preemption_level(void){return preempt;}
static int PE_parse_boot_argn(const char *n,void *v,size_t z){assert(z==sizeof(int));memcpy(v,&enabled,z);return 1;}
static void *current_thread(void){return (void *)0x5678;}
static int OSCompareAndSwap(unsigned a,unsigned b,volatile unsigned*p){if(*p!=a)return 0;*p=b;return 1;}
#define OSMemoryBarrier() ((void)0)
static int copyin(user_addr_t p,void *out,size_t n){copy_calls++;if(!p)return 14;memcpy(out,(void*)p,n);return 0;}
static int copyinstr(user_addr_t p,void *out,size_t n,size_t *copied){
 copy_calls++;if(!p)return 14;size_t z=strlen((char*)p)+1;
 if(z>n){memcpy(out,(void*)p,n);return 63;}memcpy(out,(void*)p,z);*copied=z;return 0;
}
'''+f'#include "{repo}/bsd/dev/arm/i9100_assets_observation.h"\n'+r'''
int main(void){
 struct proc asset={99,102,(void*)0x1234,"assetsd"},parent={1,1,(void*)0x2345,"launchd"};
 arm_saved_state_t ss={0x10000,0x20000};
 const char *path="/System/Library/Frameworks/AssetsLibrary.framework/Support/assetsd";
 assert(i9100_assets_name_match("assetsd") && !i9100_assets_name_match("assetsd.extra"));
 assert(i9100_assets_path_match(path) && !i9100_assets_path_match("/tmp/assetsd"));
 unsigned child=123;struct posix_spawn_args spawn={(uintptr_t)&child,(uintptr_t)path,0,0,0};
 struct posix_spawn_args original=spawn;
 i9100_assets_note(&parent,SYS_posix_spawn,&spawn,0,1,0,0,&ss);
 i9100_assets_note(&parent,SYS_posix_spawn,&spawn,0,2,0,0,&ss);
 assert(i9100_assets_diag[3]==2 && !memcmp(&spawn,&original,sizeof(spawn)));
 const volatile uint32_t *r=&i9100_assets_diag[4+48];
 assert(r[1]==1 && r[2]==1 && r[6]==2 && r[7]==0 && r[12]==123);
 assert(!strcmp((const char*)&r[28],path));
 int oldcopies=copy_calls;struct posix_spawn_args replaced={1,1,0,0,0};
 i9100_assets_note(&asset,SYS_posix_spawn,&replaced,0,2,0,0,&ss);
 assert(copy_calls==oldcopies && i9100_assets_diag[3]==3);
 r=&i9100_assets_diag[4+2*48];assert(r[11]==1 && r[13]==0);
 struct __mac_syscall_args mac={(uintptr_t)"Sandbox",1,0};
 i9100_assets_note(&asset,SYS___mac_syscall,&mac,0,2,103,0,&ss);
 assert(i9100_assets_first_failure[0]==4 && i9100_assets_first_failure[1]==99);
 assert(i9100_assets_first_failure[7]==103 && i9100_assets_first_failure[11]==1);
 assert(!strcmp((const char*)&i9100_assets_first_failure[20],"Sandbox"));
 uint32_t first[48];memcpy(first,(void*)i9100_assets_first_failure,sizeof(first));
 i9100_assets_note(&asset,SYS___mac_syscall,&mac,0,2,22,0,&ss);
 assert(!memcmp(first,(void*)i9100_assets_first_failure,sizeof(first)));
 struct exit_args exit={2};i9100_assets_note(&asset,SYS_exit,&exit,0,1,0,0,&ss);
 r=&i9100_assets_diag[4+5*48];assert(r[6]==1 && r[11]==2);
 char text[120];memset(text,'x',sizeof(text));struct write_args w={2,(uintptr_t)text,sizeof(text)};
 i9100_assets_note(&asset,SYS_write,&w,0,2,0,120,&ss);
 r=&i9100_assets_diag[4+6*48];assert(r[11]==79 && ((const char*)&r[28])[79]==0);
 unsigned before=i9100_assets_diag[3];enabled=0;int copies=copy_calls;
 i9100_assets_note(&asset,SYS_exit,&exit,0,1,0,0,&ss);assert(i9100_assets_diag[3]==before && copy_calls==copies);
 enabled=1;irq=1;i9100_assets_note(&asset,SYS_exit,&exit,0,1,0,0,&ss);irq=0;
 preempt=1;i9100_assets_note(&asset,SYS_exit,&exit,0,1,0,0,&ss);preempt=0;
 assert(i9100_assets_diag[3]==before && copy_calls==copies);
 i9100_assets_note(&asset,SYS___mac_syscall,0,14,2,14,0,&ss);assert(copy_calls==copies);
 before=i9100_assets_diag[3];i9100_assets_guard=1;
 i9100_assets_note(&asset,SYS_exit,&exit,0,1,0,0,&ss);assert(i9100_assets_diag[3]==before);
 i9100_assets_guard=0;
 for(unsigned n=0;n<80;n++)i9100_assets_note(&asset,SYS_exit,&exit,0,1,0,0,&ss);
 unsigned sequence=i9100_assets_diag[3];assert(sequence==before+80);
 assert(i9100_assets_diag[4+((sequence-1)&63)*48]==sequence);
 i9100_assets_diag[3]=UINT32_MAX;i9100_assets_note(&asset,SYS_exit,&exit,0,1,0,0,&ss);
 assert(i9100_assets_diag[3]==UINT32_MAX && !i9100_assets_guard);
 i9100_assets_diag[3]=0;struct open_args op={(uintptr_t)"/var/mobile/Media/PhotoData/Photos.sqlite",0x202,0600};
 struct open_args saved=op;i9100_assets_note(&asset,SYS_open,&op,0,2,30,0,&ss);
 assert(!memcmp(&op,&saved,sizeof(op)) && i9100_assets_diag[3]==1);
 r=&i9100_assets_diag[4];assert(r[7]==30 && r[11]==0x202 && !strcmp((const char*)&r[28],(char*)op.path));
 struct flock_args fl={9,2};i9100_assets_note(&asset,SYS_flock,&fl,0,2,45,0,&ss);
 r=&i9100_assets_diag[4+48];assert(r[11]==9 && r[12]==2 && r[7]==45);
 puts("PASS actual assets observer: exact target/parent spawn, unchanged args, preserved first MAC error, exit intent, bounded stderr, context/argument/guard refusals and saturation; syscall/copy/atomic backends modeled");
}
'''
(out/'test.c').write_text(source)
subprocess.run(['cc','-O1','-g','-fsanitize=address,undefined',str(out/'test.c'),'-o',str(out/'test')],check=True)
subprocess.run([str(out/'test')],check=True)
print('EVIDENCE',out)
