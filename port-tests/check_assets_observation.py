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
#include <sys/mman.h>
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
static int enabled=1,irq=0,preempt=0,copy_calls=0,decision_copies=0;
static user_addr_t watched_decision;
static int ml_at_interrupt_context(void){return irq;}
static int ml_get_interrupts_enabled(void){return 1;}
static int get_preemption_level(void){return preempt;}
static int PE_parse_boot_argn(const char *n,void *v,size_t z){assert(z==sizeof(int));memcpy(v,&enabled,z);return 1;}
static void *current_thread(void){return (void *)0x5678;}
static int OSCompareAndSwap(unsigned a,unsigned b,volatile unsigned*p){if(*p!=a)return 0;*p=b;return 1;}
#define OSMemoryBarrier() ((void)0)
static int copyin(user_addr_t p,void *out,size_t n){copy_calls++;if(p==watched_decision && watched_decision)decision_copies++;if(p<=1)return 14;memcpy(out,(void*)p,n);return 0;}
static int copyinstr(user_addr_t p,void *out,size_t n,size_t *copied){
 copy_calls++;if(p<=1)return 14;size_t z=strlen((char*)p)+1;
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
 /* Actual ARM32 ABI places pointers in low words of 64-bit fields.
  * Use low-address pages to exercise the real observer without truncation. */
 char *page=mmap(0,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_32BIT,-1,0);
 assert(page!=MAP_FAILED && (uintptr_t)page<=UINT32_MAX);
 strcpy(page,"file-write-data");strcpy(page+128,"/var/mobile/Media/PhotoData/Photos.sqlite");
 watched_decision=(uintptr_t)(page+512);
 uint32_t query[12]={0};query[0]=watched_decision;query[2]=asset.p_pid;
 query[4]=(uintptr_t)page;query[6]=1;query[8]=(uintptr_t)(page+128);query[10]=2;
 struct __mac_syscall_args qmac={(uintptr_t)"Sandbox",2,(uintptr_t)query};
 uint32_t original_query[12];memcpy(original_query,query,sizeof(query));
 i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,1,0,0,&ss);
 assert(!i9100_assets_query_diag[3] && !decision_copies);
 i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);
 assert(i9100_assets_query_diag[3]==1 && !decision_copies && !memcmp(query,original_query,sizeof(query)));
 r=&i9100_assets_query_diag[4];assert(r[6]==103 && r[15]==7 && r[22]==1);
 assert(!strcmp((char *)&r[28],"file-write-data") && !strcmp((char *)&r[44],page+128));
 assert(i9100_assets_query_first_failure[0]==1);
 uint32_t query_first[80];memcpy(query_first,(void*)i9100_assets_query_first_failure,sizeof(query_first));
 *(uint64_t*)(page+512)=1;
 i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,0,0,&ss);
 r=&i9100_assets_query_diag[4+80];assert(r[15]==15 && r[76]==1 && r[77]==0 && decision_copies==1);
 assert(!memcmp(query_first,(void*)i9100_assets_query_first_failure,sizeof(query_first)));
 query[5]=1;query[9]=1;query[1]=1;
 i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,0,0,&ss);
 r=&i9100_assets_query_diag[4+160];assert(r[15]==1 && !r[28] && !r[44] && decision_copies==1);
 qmac.arg=1;i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);
 r=&i9100_assets_query_diag[4+240];assert(r[11]==14 && r[15]==0);
 qmac.arg=(uintptr_t)query;query[5]=query[9]=query[1]=0;query[4]=1;
 i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);
 r=&i9100_assets_query_diag[4+320];assert(r[12]==14 && !(r[15]&2));
 unsigned query_before=i9100_assets_query_diag[3];qmac.policy=(uintptr_t)"Other";
 i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);
 assert(i9100_assets_query_diag[3]==query_before);
 qmac.policy=(uintptr_t)"Sandbox";strcpy(page,"file-read-data");query[4]=(uintptr_t)page;
 query_before=i9100_assets_query_diag[3];copies=copy_calls;
 enabled=0;i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);enabled=1;
 irq=1;i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);irq=0;
 preempt=1;i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);preempt=0;
 i9100_assets_note(&asset,SYS___mac_syscall,0,14,2,14,0,&ss);
 assert(i9100_assets_query_diag[3]==query_before && copy_calls==copies);
 struct proc other=asset;strcpy(other.p_comm,"Preferences");
 i9100_assets_note(&other,SYS___mac_syscall,&qmac,0,2,103,0,&ss);
 assert(i9100_assets_query_diag[3]==query_before && copy_calls==copies);
 i9100_assets_query_guard=1;i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);
 assert(i9100_assets_query_diag[3]==query_before);i9100_assets_query_guard=0;
 memset(page+128,'a',180);page[308]=0;
 i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);
 r=&i9100_assets_query_diag[4+((i9100_assets_query_diag[3]-1)&15)*80];
 assert(r[13]==63 && !(r[15]&4) && ((const char *)&r[44])[127]==0);
 strcpy(page+128,"/var/mobile/Media/PhotoData/Photos.sqlite");query[6]=6;
 i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);
 r=&i9100_assets_query_diag[4+((i9100_assets_query_diag[3]-1)&15)*80];
 assert(!(r[15]&4) && !r[44]);query[6]=1;
 query_before=i9100_assets_query_diag[3];
 for(unsigned n=0;n<20;n++)i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);
 assert(i9100_assets_query_diag[3]==query_before+20 && !memcmp(query_first,(void*)i9100_assets_query_first_failure,sizeof(query_first)));
 i9100_assets_query_diag[3]=UINT32_MAX;i9100_assets_note(&asset,SYS___mac_syscall,&qmac,0,2,103,0,&ss);
 assert(i9100_assets_query_diag[3]==UINT32_MAX && !i9100_assets_query_guard);
 puts("PASS actual assets observer: exact target/parent spawn, unchanged args, preserved first MAC error, exit intent, bounded stderr, context/argument/guard refusals and saturation; syscall/copy/atomic backends modeled");
}
'''
(out/'test.c').write_text(source)
subprocess.run(['cc','-O1','-g','-fsanitize=address,undefined',str(out/'test.c'),'-o',str(out/'test')],check=True)
subprocess.run([str(out/'test')],check=True)
print('EVIDENCE',out)
