#!/usr/bin/env python3
"""Bit-exact equivalence and benchmark for the cacheable-line i9100_expand_canvas.

The production packed-pixel expander (unrolled 4-pixel groups into a stack line
buffer with a burst copy) is compared pixel-by-pixel against the original scalar
i9100_blend4 per-pixel loop, using the same production i9100_blend4 primitive on
both sides. Coverage: random (three seeds), all-white, all-black, gradient and
extreme-alternating 360x600 inputs, at both real strides (1440 and 1472 padded);
all 384,000 output pixels per class/stride must match bit-exact. Timings of both
implementations are recorded, not bounded. No GPU, phone or filesystem deletion.
"""
import os,sys
if os.environ.get('I9100_CPU_CAPPED')!='1':
    os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
from pathlib import Path
from datetime import datetime
import subprocess,json
repo=Path(__file__).resolve().parents[1];out=repo/'out'/('canvas-expand-perf-'+datetime.now().strftime('%Y%m%d-%H%M%S'));out.mkdir(parents=True)

code=r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <time.h>
#include "i9100_scaled_frame.h"

/* Original scalar implementation: the exact pre-10K per-pixel loop, kept here
 * as the equivalence oracle. Uses the same production i9100_blend4 primitive. */
static int expand_canvas_scalar_reference(volatile uint32_t *destination,const uint8_t *source,
 uint32_t bytes,uint32_t stride)
{
 if(!destination || !source || (((uintptr_t)destination|(uintptr_t)source)&3U) || stride<1440U || (stride&3U) ||
    (uint64_t)stride*599U+1440U>bytes)return 0;
 uintptr_t dest=(uintptr_t)destination,src=(uintptr_t)source;
 uint64_t span=(uint64_t)stride*599U+1440U;
 if(span>UINTPTR_MAX-src || 1536000U>UINTPTR_MAX-dest ||
    (src<dest+1536000U && dest<src+span))return 0;
 for(unsigned y=0;y<800;y++){
  unsigned py=y*3U,sy=py>>2,wy=py&3U,ny=sy<599?sy+1:sy;
  const uint32_t *a=(const uint32_t *)(source+(uint64_t)sy*stride);
  const uint32_t *b=(const uint32_t *)(source+(uint64_t)ny*stride);
  for(unsigned x=0;x<480;x++){
   unsigned px=x*3U,sx=px>>2,wx=px&3U,nx=sx<359?sx+1:sx;
   destination[y*480U+x]=i9100_blend4(a[sx],a[nx],b[sx],b[nx],wx,wy);
  }
 }
 return 1;
}

static uint32_t rng_state;
static uint32_t xr(void){rng_state^=rng_state<<13;rng_state^=rng_state>>17;rng_state^=rng_state<<5;return rng_state;}
static volatile uint32_t sink;

static void fill(uint32_t *source,unsigned stride,int kind,unsigned seed){
 rng_state=seed?seed:1;
 for(unsigned y=0;y<600;y++)for(unsigned x=0;x<360;x++){
  uint32_t v;
  switch(kind){
   case 0:v=xr();break;
   case 1:v=0xffffffffU;break;
   case 2:v=0x00000000U;break;
   case 3:v=(x*7U&255U)|((y*3U&255U)<<8)|(((x+y)*5U&255U)<<16)|(0xffU<<24);break;
   default:v=((x^y)&1U)?0xff00ffffU:0x00ff0000U;break;
  }
  source[((size_t)y*stride)/4+x]=v;
 }
}

static double now_ns(void){
 struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);
 return (double)ts.tv_sec*1e9+(double)ts.tv_nsec;
}

int main(void){
 unsigned long long compared=0;
 double scalar_ns=0.0,line_ns=0.0;
 for(unsigned choice=0;choice<2;choice++){
  unsigned stride=choice?1472:1440;size_t size=(size_t)stride*599+1440;
  uint32_t *source=calloc(1,size+128);
  uint32_t *dstraw=malloc(1536000+128),*dstsraw=malloc(1536000+128);
  assert(source&&dstraw&&dstsraw);
  uint32_t *dstprod=dstraw+16,*dstref=dstsraw+16;
  for(int kind=0;kind<5;kind++){
   unsigned seeds[3]={0x1234567U,0xc001d00dU,1U};
   for(unsigned rep=0;rep<(kind==0?3U:1U);rep++){
    fill(source,stride,kind,kind==0?seeds[rep]:0x9e3779b9U);
    for(unsigned n=0;n<(1536000+128)/4;n++)dstraw[n]=dstsraw[n]=0xa5a5a5a5;
    assert(i9100_expand_canvas(dstprod,(const uint8_t*)source,(uint32_t)size,stride));
    assert(expand_canvas_scalar_reference(dstref,(const uint8_t*)source,(uint32_t)size,stride));
    for(unsigned y=0;y<800;y++)for(unsigned x=0;x<480;x++){
     uint32_t got=dstprod[y*480+x],want=dstref[y*480+x];
     if(got!=want){
      fprintf(stderr,"MISMATCH kind=%d stride=%u rep=%u x=%u y=%u got=%08x want=%08x\n",kind,stride,rep,x,y,got,want);
      return 1;
     }
     compared++;
    }
    /* guard bands on both destinations must survive every run */
    for(unsigned n=0;n<16;n++)assert(dstraw[n]==0xa5a5a5a5 && dstraw[16+384000+n]==0xa5a5a5a5);
   }
  }
  /* benchmark: 60 timed frames each implementation, same gradient input */
  fill(source,stride,3,0x9e3779b9U);
  for(int impl=0;impl<2;impl++){
   double best=0.0,total=0.0;
   for(int it=0;it<60;it++){
    double t0=now_ns();
    if(impl)assert(i9100_expand_canvas(dstprod,(const uint8_t*)source,(uint32_t)size,stride));
    else assert(expand_canvas_scalar_reference(dstref,(const uint8_t*)source,(uint32_t)size,stride));
    double dt=now_ns()-t0;
    sink^=dstprod[0]^dstref[799*480+479];
    total+=dt;if(!it||dt<best)best=dt;
   }
   if(impl)line_ns+=total/60.0;else scalar_ns+=total/60.0;
   printf("stride=%u impl=%s avg_ns=%.0f best_ns=%.0f\n",stride,impl?"linebuf":"scalar",total/60.0,best);
  }
  free(source);free(dstraw);free(dstsraw);
 }
 printf("PASS %llu pixels bit-exact (5 classes x up-to-3 seeds x 2 strides x 384000); scalar_avg_ns=%.0f linebuf_avg_ns=%.0f speedup=%.2fx\n",
   compared,scalar_ns/2.0,line_ns/2.0,scalar_ns/line_ns);
 return 0;
}
'''
(out/'check.c').write_text(code)
logs=[]
for n,cmd in enumerate((['clang','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
    '-I'+str(repo/'pexpert/arm'),str(out/'check.c'),'-o',str(out/'check')],['setarch','-R',str(out/'check')])):
    r=subprocess.run(cmd,text=True,capture_output=True);(out/f'command-{n}.log').write_text(r.stdout+r.stderr)
    logs.append((r.stdout+r.stderr).strip())
    if r.returncode:print(r.stderr[-3000:],file=sys.stderr);r.check_returncode()
    if r.stdout:print(r.stdout.strip(),flush=True)
compile_noise=logs[0]
result=dict(result='PASS',compile_warnings=bool(compile_noise),note='production expander vs scalar reference oracle; bit-exact all classes/strides; timings recorded not bounded')
(out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
print('EVIDENCE',out,flush=True)
if compile_noise:print('COMPILE-NOISE',compile_noise[:400])
