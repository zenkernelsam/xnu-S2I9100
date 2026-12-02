#!/usr/bin/env python3
"""Boundary semantics of the production i9100 boot-args snapshot cache.

Compiles the real pexpert/gen/bootargs.c with BOARD_CONFIG_EXYNOS4210_I9100
against a controllable PE_boot_args() buffer and verifies: empty boot-args never
latch the cache (no premature lockout), ios7lab_vmabi defaults to 1 when missing
but honours explicit 0/1, i9100xpcdiag and i9100uicanvas hit the cache, and the
scan-without-early-break last-wins override semantics are preserved through the
cache for both the direct queries and PE_parse_boot_argn.
"""
import os,sys
if os.environ.get('I9100_CPU_CAPPED')!='1':
    os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
from pathlib import Path
from datetime import datetime
import subprocess,json
repo=Path(__file__).resolve().parents[1];out=repo/'out'/('bootargs-cache-check-'+datetime.now().strftime('%Y%m%d-%H%M%S'));out.mkdir(parents=True)

(out/'include/pexpert').mkdir(parents=True)
(out/'include/pexpert/pexpert.h').write_text(r'''
#ifndef SHIM_PEXPERT_H
#define SHIM_PEXPERT_H
#include <stdint.h>
#include <string.h>
typedef int boolean_t;
#define TRUE 1
#define FALSE 0
char *PE_boot_args(void);
boolean_t PE_parse_boot_argn(const char *arg_string,void *arg_ptr,int max_len);
boolean_t PE_imgsrc_mount_supported(void);
#endif
''')
(out/'include/pexpert/device_tree.h').write_text(r'''
#ifndef SHIM_DEVICE_TREE_H
#define SHIM_DEVICE_TREE_H
typedef void *DTEntry;
#define kSuccess 0
int DTLookupEntry(void *a,const char *b,DTEntry *c);
int DTGetProperty(DTEntry e,const char *n,void **d,unsigned int *s);
#endif
''')

harness=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <pexpert/pexpert.h>
#include <pexpert/device_tree.h>
#include <pexpert/arm/i9100_bootargs_cache.h>

/* controllable boot-args injection */
static char args_buffer[512];
char *PE_boot_args(void){return args_buffer;}
int DTLookupEntry(void *a,const char *b,DTEntry *c){(void)a;(void)b;(void)c;return -1;}
int DTGetProperty(DTEntry e,const char *n,void **d,unsigned int *s){(void)e;(void)n;(void)d;(void)s;return -1;}
int IODTGetDefault(const char *key,void *infoAddr,unsigned int infoSize){(void)key;(void)infoAddr;(void)infoSize;return -1;}

static void reset(const char *args){
 memset(&i9100_bootargs_cache,0,sizeof(i9100_bootargs_cache));
 memset(args_buffer,0,sizeof(args_buffer));
 if(args)strcpy(args_buffer,args);
}
static unsigned checks;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#v);return 1;}checks++;}while(0)

int main(void){
 /* 1. empty boot-args: early calls fall back and NEVER latch the snapshot */
 reset("");
 assert(i9100_bootargs_xpcdiag_enabled()==0);
 assert(i9100_bootargs_vmabi_enabled()==1);
 assert(i9100_bootargs_uicanvas_value()==0);
 CHECK(i9100_bootargs_cache.ready!=2U);
 /* late population must still be picked up: no premature lockout */
 strcpy(args_buffer,"i9100xpcdiag=1");
 assert(i9100_bootargs_xpcdiag_enabled()==1);
 CHECK(i9100_bootargs_cache.ready==2U);

 /* 2. ios7lab_vmabi missing -> default 1 (cache ready, key absent) */
 reset("i9100xpcdiag=1");
 assert(i9100_bootargs_vmabi_enabled()==1);checks++;
 /* 3. explicit ios7lab_vmabi=0 -> 0 ; =1 -> 1 */
 reset("ios7lab_vmabi=0");
 assert(i9100_bootargs_vmabi_enabled()==0);checks++;
 reset("ios7lab_vmabi=1");
 assert(i9100_bootargs_vmabi_enabled()==1);checks++;

 /* 4. xpcdiag/uicanvas cache hits */
 reset("i9100xpcdiag=0");
 assert(i9100_bootargs_xpcdiag_enabled()==0);checks++;
 reset("i9100xpcdiag=1 i9100uicanvas=360");
 assert(i9100_bootargs_xpcdiag_enabled()==1);
 assert(i9100_bootargs_uicanvas_value()==360);checks++;
 reset("i9100xpcdiag=2");
 assert(i9100_bootargs_xpcdiag_enabled()==0);checks++;
 reset("i9100uicanvas=480");
 assert(i9100_bootargs_uicanvas_value()==480);checks++;

 /* 5. last-wins override semantics preserved through the cache */
 reset("i9100uicanvas=480 i9100uicanvas=360");
 assert(i9100_bootargs_uicanvas_value()==360);checks++;
 int v=0;assert(PE_parse_boot_argn("i9100uicanvas",&v,4) && v==360);checks++;
 reset("i9100uicanvas=360 i9100uicanvas=480");
 assert(i9100_bootargs_uicanvas_value()==480);checks++;
 v=0;assert(PE_parse_boot_argn("i9100uicanvas",&v,4) && v==480);checks++;
 reset("i9100xpcdiag=1 i9100xpcdiag=0");
 assert(i9100_bootargs_xpcdiag_enabled()==0);checks++;
 reset("ios7lab_vmabi=0 ios7lab_vmabi=1");
 assert(i9100_bootargs_vmabi_enabled()==1);checks++;

 /* 6. PE_parse_boot_argn cache-path parity: present/absent keys */
 reset("i9100uicanvas=360");
 v=0;assert(PE_parse_boot_argn("i9100uicanvas",&v,4) && v==360);checks++;
 assert(!PE_parse_boot_argn("i9100xpcdiag",&v,4));checks++;
 assert(!PE_parse_boot_argn("ios7lab_vmabi",&v,4));checks++;
 /* non-cache keys fall through to the raw scanner with identical semantics */
 reset("serial=1 i9100uicanvas=360 serial=3");
 v=0;assert(PE_parse_boot_argn("serial",&v,4) && v==3);checks++;
 assert(!PE_parse_boot_argn("nosuchkey",&v,4));checks++;

 /* 7. empty-args uncached raw scan still works after population (mixed use) */
 reset("i9100hidabi=6");
 v=0;assert(PE_parse_boot_argn("i9100hidabi",&v,4) && v==6);checks++;
 v=0;assert(PE_parse_boot_argn("i9100lsuitimeout",&v,4)==0);checks++;

 printf("PASS %u boundary checks: no empty-latch, vmabi default/explicit, xpcdiag/uicanvas cache hits, last-wins parity\n",checks);
 return 0;
}
'''
(out/'harness.c').write_text(harness)
steps=[
 ['clang','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
  '-DBOARD_CONFIG_EXYNOS4210_I9100=1','-DCONFIG_EMBEDDED=1',
  '-I'+str(out/'include'),'-I'+str(repo),
  str(out/'harness.c'),str(repo/'pexpert/gen/bootargs.c'),'-o',str(out/'check')],
 ['setarch','-R',str(out/'check')],
]
for n,cmd in enumerate(steps):
    r=subprocess.run(cmd,text=True,capture_output=True);(out/f'command-{n}.log').write_text(r.stdout+r.stderr)
    if r.returncode:print(r.stderr[-3000:],file=sys.stderr);r.check_returncode()
    if r.stdout:print(r.stdout.strip(),flush=True)
(out/'result.json').write_text(json.dumps(dict(result='PASS',scope='production bootargs.c snapshot cache boundary semantics; hardware not qualified'),indent=2)+'\n')
print('EVIDENCE',out,flush=True)
