#!/usr/bin/env python3
"""Verify the production FIMD blank/restore owner without panel reprogramming."""
import os,sys,subprocess,hashlib,json
from pathlib import Path
from datetime import datetime
if os.environ.get('I9100_CPU_CAPPED')!='1':
 os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
root=Path(__file__).resolve().parents[1];out=root/'out'/('display-power-check-'+datetime.now().strftime('%Y%m%d-%H%M%S'));out.mkdir()
platform=root/'pexpert/arm/pe_exynos4210_i9100.c'
platform_text=platform.read_text()
def platform_function(name):
 prefixes=('static uint32_t '+name+'(','static void '+name+'(')
 start=next(platform_text.index(prefix) for prefix in prefixes if prefix in platform_text)
 begin=platform_text.index('{',start);end=begin+1;depth=1
 while depth:
  depth+=(platform_text[end]=='{')-(platform_text[end]=='}');end+=1
 return platform_text[start:end]
callbacks='\n'.join(platform_function(name) for name in
 ('i9100_display_map_read','i9100_display_map_write','i9100_display_map_sync'))
barrier='__asm__ volatile("dsb sy" ::: "memory");'
assert barrier in callbacks
# Only the ARM barrier receives a host facade. Native field loads, stores
# and trigger submission come from the current actual platform callback.
host_callbacks=callbacks.replace(barrier,'model_barrier();')
source=r'''
#include <assert.h>
#include <stdio.h>
#include "i9100_display_power.h"
struct model {uint32_t reg;unsigned writes,syncs,drop;};
static uint32_t read_reg(void*c){return ((struct model*)c)->reg;}
static void write_reg(void*c,uint32_t v){struct model*m=c;m->writes++;if(!m->drop)m->reg=v;}
static void sync_reg(void*c){((struct model*)c)->syncs++;}
int main(void){
 struct model m={0x80010203U,0,0,0};struct i9100_display_power_state s={0};
 struct i9100_display_power_io io={&m,read_reg,write_reg,sync_reg};
 assert(i9100_display_power_change(&s,&io,3)==1&&!m.writes);
 assert(i9100_display_power_change(0,&io,0)==1&&!m.writes);
 assert(!i9100_display_power_change(&s,&io,0)&&m.reg==0x81000000U&&s.blanked&&s.saved_map==0x80010203U);
 assert(!i9100_display_power_change(&s,&io,0)&&m.writes==1&&s.saved_map==0x80010203U);
 assert(!i9100_display_power_change(&s,&io,2)&&m.reg==0x80010203U&&!s.blanked);
 assert(!i9100_display_power_change(&s,&io,1)&&m.writes==2);
 m.drop=1;assert(i9100_display_power_change(&s,&io,0)==4&&!s.blanked&&m.reg==0x80010203U);
 m.drop=0;assert(!i9100_display_power_change(&s,&io,0));
 m.reg=0x22000000U;unsigned writes=m.writes;
 assert(i9100_display_power_change(&s,&io,1)==3&&m.writes==writes&&s.blanked);
 m.reg=s.owned_map;m.drop=1;assert(i9100_display_power_change(&s,&io,1)==4&&s.blanked);
 m.drop=0;assert(!i9100_display_power_change(&s,&io,1)&&!s.blanked&&m.reg==0x80010203U);
 assert(m.syncs==m.writes);
 puts("PASS native WINMAP black mapping, preserved reserved bits, repeated requests, owner loss and failed-write restore");
}
'''
(out/'check.c').write_text(source)
for cmd,name in [(['clang','-std=c99','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined','-I'+str(root/'pexpert/arm'),str(out/'check.c'),'-o',str(out/'check')],'compile'),([str(out/'check')],'result')]:
 r=subprocess.run(cmd,text=True,capture_output=True);(out/(name+'.log')).write_text(r.stdout+r.stderr);r.check_returncode()
 if name=='result':print(r.stdout.strip())
print('EVIDENCE',out)
backend=r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "i9100_display_power.h"
static uint32_t fimd[0x400/4];
static unsigned barriers,submissions;
static uint32_t submitted_map;
static void model_barrier(void){barriers++;}
'''+host_callbacks+r'''
static void observe_sync(void*cookie){
 i9100_display_map_sync(cookie);
 if(fimd[0x1a4/4]==3){submissions++;submitted_map=fimd[0x180/4];fimd[0x1a4/4]=0;}
}
int main(void){
 struct i9100_display_power_state state={0};
 struct i9100_display_power_io io={fimd+0x180/4,
  i9100_display_map_read,i9100_display_map_write,observe_sync};
 fimd[0x180/4]=submitted_map=0x80010203U;
 assert(!i9100_display_power_change(&state,&io,0));
 assert(submitted_map==0x81000000U && submissions==1);
 assert(!i9100_display_power_change(&state,&io,0) && submissions==1);
 assert(!i9100_display_power_change(&state,&io,1));
 assert(submitted_map==0x80010203U && submissions==2);
 assert(!i9100_display_power_change(&state,&io,2) && submissions==2);
 assert(!i9100_display_power_change(&state,&io,0) && submissions==3);
 fimd[0x180/4]=0x22000000U;
 assert(i9100_display_power_change(&state,&io,1)==3 && submissions==3);
 fimd[0x180/4]=state.owned_map;
 assert(!i9100_display_power_change(&state,&io,2));
 assert(submitted_map==0x80010203U && submissions==4);
 assert(i9100_display_power_change(&state,&io,3)==1 && submissions==4);
 assert(barriers>=submissions);
 puts("PASS actual platform read/write/sync callbacks: I80-submitted black and unchanged-image wake, idempotence and foreign-owner refusal; ARM barriers and I80 hardware are explicit host facades");
}
'''
(out/'backend.c').write_text(backend)
for cmd,name in [(['clang','-std=c99','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined','-I'+str(root/'pexpert/arm'),str(out/'backend.c'),'-o',str(out/'backend')],'backend-compile'),([str(out/'backend')],'backend-result')]:
 r=subprocess.run(cmd,text=True,capture_output=True);(out/(name+'.log')).write_text(r.stdout+r.stderr)
 if r.returncode:print(r.stderr,file=sys.stderr);r.check_returncode()
 if name=='backend-result':print(r.stdout.strip())
(out/'result.json').write_text(json.dumps(dict(result='PASS',hardware=False,
 source_sha256={str(p.relative_to(root)):hashlib.sha256(p.read_bytes()).hexdigest() for p in
 (platform,root/'pexpert/arm/i9100_display_power.h',Path(__file__).resolve())},
 actual_backend_callbacks=True,barrier_facade=True,i80_facade=True,
 scope='Original owner cases plus actual platform callbacks with requested registers separate from submitted I80 image; no real screen or keypress'),indent=2)+'\n')
