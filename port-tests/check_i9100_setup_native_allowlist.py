#!/usr/bin/env python3
"""Full allowlist matrix for the production exec native-layout rewrite (10L/Wave 12).

Exercises the real bsd/dev/arm/i9100_setup_native_layout.h over every boundary
of the three-application dual-factor (basename + exact 16-byte LC_UUID) table:
Setup hits with or without the 360 canvas; Preferences/MobileNotes hit only at
i9100uicanvas=360 and rewrite CLASSIC=1 to '0'; SpringBoard, Calculator, and
MobileCal are rejected even with their real UUIDs at 360x600 (Wave 11 live F3/F4);
wrong UUIDs, wrong names, duplicate CLASSIC keys, missing CLASSIC and
already-native CLASSIC=0 never edit the workspace. Diagnostics fields are pinned
per case.
"""
import os,sys
if os.environ.get('I9100_CPU_CAPPED')!='1':
    os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
from pathlib import Path
from datetime import datetime
import subprocess,json
repo=Path(__file__).resolve().parents[1];out=repo/'out'/('setup-native-allowlist-'+datetime.now().strftime('%Y%m%d-%H%M%S'));out.mkdir(parents=True)

(out/'include/libkern').mkdir(parents=True,exist_ok=True)
(out/'include/libkern/OSAtomic.h').write_text('typedef uint32_t UInt32;\nstatic int OSCompareAndSwap(UInt32 a,UInt32 b,volatile UInt32 *p){return __sync_bool_compare_and_swap(p,a,b);}\n')

source=r'''
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
struct componentname {char *cn_nameptr;int cn_namelen;};
struct nameidata {struct componentname ni_cnd;};
struct image_params {char *ip_strings,*ip_endargv,*ip_endenvv,*ip_strendp;int ip_envc,ip_argspace,ip_strspace;struct nameidata *ip_ndp;};
static int enabled=1,abi=6,canvas=360,canvas_present=1;
static int PE_parse_boot_argn(const char *key,void *dest,int size){
 assert(size==4);
 if(!strcmp(key,"i9100setupnative"))*(int *)dest=enabled;
 else if(!strcmp(key,"i9100hidabi"))*(int *)dest=abi;
 else if(!strcmp(key,"i9100uicanvas")){if(!canvas_present)return 0;*(int *)dest=canvas;}
 else return 0;
 return 1;
}
#include "bsd/dev/arm/i9100_setup_native_layout.h"

static const uint8_t uuids[3][16]={
 {0x58,0x0d,0xfd,0x1e,0xdb,0xd5,0x3d,0x33,0x84,0x4b,0xca,0x66,0x35,0xc0,0xb3,0xcd}, /* Setup */
 {0x6e,0x85,0xe1,0x69,0x5d,0xae,0x3b,0x05,0xaf,0x77,0xdd,0x6d,0x68,0xc0,0x88,0x99}, /* Preferences */
 {0xc3,0x52,0x0e,0x7c,0x48,0x73,0x36,0x21,0x9b,0x0c,0x78,0xce,0xd2,0x68,0x18,0x5d}, /* MobileNotes */
};
static const char *names[3]={"Setup","Preferences","MobileNotes"};
static const int namelen[3]={5,11,11};
/* Real UUIDs for strictly excluded applications (SpringBoard + Wave 11 F3/F4). */
static const uint8_t calculator_uuid[16]={0x71,0xfc,0xdc,0x28,0x91,0xd4,0x3c,0x98,0xb5,0xe6,0xcf,0x9c,0xce,0x04,0x76,0xd5};
static const uint8_t mobilecal_uuid[16]={0xa6,0x2f,0xb3,0xb9,0x7a,0xd5,0x38,0x46,0x85,0xd1,0xc4,0x52,0x09,0x42,0x09,0x8e};
/* genuine-looking SpringBoard uuid supplied for strict-exclusion proof */
static const uint8_t springboard_uuid[16]={0xbd,0x1d,0x77,0xd1,0x54,0xef,0x3d,0xff,0xbb,0x53,0xd8,0x93,0x37,0xc8,0xa0,0x8f};

static unsigned checks;
/* returns after running one scenario; verifies workspace bytes, change count and the pinned diag field expectations */
static void run(const char *name,int len,const uint8_t *uuid,const char *input,size_t length,int count,
    const char *expected,int expect_changed,int matched,int d4,int d5,int d8,int canvas_val,int canvas_pres){
 char workspace[256],before[256];memset(workspace,0xa5,sizeof(workspace));memcpy(workspace,input,length);memcpy(before,workspace,sizeof(workspace));
 struct nameidata nd;nd.ni_cnd.cn_nameptr=(char *)name;nd.ni_cnd.cn_namelen=len;
 struct image_params ip={workspace,workspace,workspace+length,workspace+length,count,999,888,&nd};
 enabled=1;abi=6;canvas=canvas_val;canvas_present=canvas_pres;
 memset((void *)i9100_setup_native_layout_diag,0,sizeof(i9100_setup_native_layout_diag));i9100_setup_native_layout_diag[0]=1;
 i9100_setup_native_layout(&ip,uuid,4);
 assert(ip.ip_argspace==999 && ip.ip_strspace==888 && ip.ip_envc==count);
 assert(!memcmp(workspace+length,before+length,sizeof(workspace)-length));
 assert(!memcmp(workspace,expected,length));
 assert(i9100_setup_native_layout_diag[3]==(unsigned)expect_changed);
 assert(i9100_setup_native_layout_diag[1]==(unsigned)matched);
 assert(i9100_setup_native_layout_diag[4]==(unsigned)d4);
 assert(i9100_setup_native_layout_diag[5]==(unsigned)d5);
 assert(i9100_setup_native_layout_diag[8]==(unsigned)d8);
 checks++;
}

int main(void){
 const char *hit_in="HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0";
 const char *hit_out="HOME=/var/mobile\0CLASSIC=0\0PATH=/bin\0";
 /* every allowlisted application hits and rewrites at canvas 360 */
 for(int a=0;a<3;a++)run(names[a],namelen[a],uuids[a],hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_out,1,1,0,0,0,360,1);
 /* Setup is canvas-independent: absent key and non-360 both still hit */
 run("Setup",5,uuids[0],hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_out,1,1,0,0,0,0,0);
 run("Setup",5,uuids[0],hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_out,1,1,0,0,0,480,1);
 /* Preferences & MobileNotes are rejected off-canvas: key absent, zero, non-360 */
 for(int a=1;a<3;a++){
  run(names[a],namelen[a],uuids[a],hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_in,0,0,0,0,0,0,0);
  run(names[a],namelen[a],uuids[a],hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_in,0,0,0,0,0,480,1);
  run(names[a],namelen[a],uuids[a],hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_in,0,0,0,0,0,359,1);
 }
 /* SpringBoard, Calculator (F4), and MobileCal (F3) are strictly excluded */
 run("SpringBoard",11,springboard_uuid,hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_in,0,0,0,0,0,360,1);
 run("Calculator",10,calculator_uuid,hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_in,0,0,0,0,0,360,1);
 run("MobileCal",9,mobilecal_uuid,hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_in,0,0,0,0,0,360,1);
 /* uuid mismatch rejects for every application (flip one byte) */
 for(int a=0;a<3;a++){
  uint8_t bad[16];memcpy(bad,uuids[a],16);bad[7]^=1;
  run(names[a],namelen[a],bad,hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_in,0,0,0,0,0,360,1);
 }
 /* same-length wrong basename rejects */
 run("PreferenceX",11,uuids[1],hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_in,0,0,0,0,0,360,1);
 run("MobileNoteX",11,uuids[2],hit_in,sizeof("HOME=/var/mobile\0CLASSIC=1\0PATH=/bin\0")-1,3,hit_in,0,0,0,0,0,360,1);
 /* duplicate CLASSIC keys: diag[8], workspace preserved */
 for(int a=0;a<3;a++)run(names[a],namelen[a],uuids[a],"CLASSIC=1\0CLASSIC=0\0",sizeof("CLASSIC=1\0CLASSIC=0\0")-1,2,"CLASSIC=1\0CLASSIC=0\0",0,1,0,0,1,360,1);
 /* missing CLASSIC: diag[4], unchanged; already CLASSIC=0: diag[5], unchanged */
 for(int a=0;a<3;a++){
  run(names[a],namelen[a],uuids[a],"HOME=/var/mobile\0",sizeof("HOME=/var/mobile\0")-1,1,"HOME=/var/mobile\0",0,1,1,0,0,360,1);
  run(names[a],namelen[a],uuids[a],"CLASSIC=0\0",sizeof("CLASSIC=0\0")-1,1,"CLASSIC=0\0",0,1,0,1,0,360,1);
 }
 /* other values never edited */
 run("Preferences",11,uuids[1],"CLASSIC=2\0",sizeof("CLASSIC=2\0")-1,1,"CLASSIC=2\0",0,1,0,0,0,360,1);
 run("MobileNotes",11,uuids[2],"CLASSIC=10\0",sizeof("CLASSIC=10\0")-1,1,"CLASSIC=10\0",0,1,0,0,0,360,1);
 printf("PASS %u allowlist matrix cases: three apps hit-at-360, Setup canvas-independent, SpringBoard/Calculator/MobileCal strictly excluded, uuid/name mismatch, duplicate/missing/already-native boundaries\n",checks);
 return 0;
}
'''
(out/'production.c').write_text(source)
for n,cmd in enumerate((['clang','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
    '-I'+str(out/'include'),'-I'+str(repo),str(out/'production.c'),'-o',str(out/'production')],['setarch','-R',str(out/'production')])):
    r=subprocess.run(cmd,text=True,capture_output=True);(out/f'command-{n}.log').write_text(r.stdout+r.stderr)
    if r.returncode:print(r.stderr[-3000:],file=sys.stderr);r.check_returncode()
    if r.stdout:print(r.stdout.strip(),flush=True)
(out/'result.json').write_text(json.dumps(dict(result='PASS',scope='production allowlist matrix over three applications (Calculator/MobileCal excluded post-Wave 11 live F3/F4); hardware not qualified'),indent=2)+'\n')
print('EVIDENCE',out,flush=True)
