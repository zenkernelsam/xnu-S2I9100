#!/usr/bin/env python3
"""Run the actual decoded-block transform and compare all original-file bytes."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from datetime import datetime

if os.environ.get('I9100_CPU_CAPPED')!='1':
    os.execvpe('taskset',['taskset','-c','0-13','nice','-n10','ionice','-c2','-n7',
        sys.executable,'-B',__file__],dict(os.environ,I9100_CPU_CAPPED='1'))
repo=Path(__file__).resolve().parents[1];root=repo.parent
work=repo/'out'/('va-file-events-check-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
work.mkdir()
original=root/'research/original-va-loader-20261125/VirtualAudio'
reference=root/'research/va-exception-common-20261126/patched-plugin.bin'
assert hashlib.sha256(original.read_bytes()).hexdigest()=='685b05b76a12189e4dd1d67600d20ea28dd83a2695c3e96f1ef3ec47a9683212'
source=r'''
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "i9100_va_file_events.h"
static uint8_t block[65536],before[65536];
int main(int argc,char**argv){
 FILE*input=fopen(argv[1],"rb");assert(input);FILE*out=fopen(argv[2],"wb");assert(out);
 unsigned chunk=0;
 while(1){
  unsigned bytes=fread(block,1,65536,input);if(!bytes)break;
  memcpy(before,block,bytes);
  uint8_t hash[32]={0};
  if(chunk==0 || chunk==3 || chunk==5)memcpy(hash,chunk==0?i9100_va_file_hash0:chunk==3?i9100_va_file_hash3:i9100_va_file_hash5,32);
  for(unsigned n=0;n<32;n++){
   uint8_t bad[32];memcpy(bad,hash,32);bad[n]^=1;
   assert(!i9100_va_file_events_transform(block,bytes,chunk,bad));
   assert(!memcmp(block,before,bytes));
  }
  assert(!i9100_va_file_events_transform(block,bytes-1,chunk,hash));assert(!memcmp(block,before,bytes));
  int transformed=i9100_va_file_events_transform(block,bytes,chunk,hash);
  assert(transformed==(chunk==0 || chunk==3 || chunk==5));
  assert(fwrite(block,1,bytes,out)==bytes);
  chunk++;
 }
 assert(chunk==37);fclose(input);fclose(out);
 assert(!i9100_va_file_events_transform(NULL,65536,0,i9100_va_file_hash0));
 assert(!i9100_va_file_events_transform(block,65536,0,NULL));
 puts("PASS actual transform: 32 bad digest bytes/chunk, partial blocks, other chunks and nulls preserve original bytes");
}
'''
(work/'check.c').write_text(source)
commands=[
 ['clang','-O1','-g','-fno-pie','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all',
  '-I'+str(repo/'bsd/dev/arm'),str(work/'check.c'),'-o',str(work/'check')],
 [str(work/'check'),str(original),str(work/'transformed.bin')]
]
for index,argv in enumerate(commands):
    run=subprocess.run(argv,capture_output=True,text=True)
    (work/f'command-{index}.log').write_text(run.stdout+run.stderr)
    run.check_returncode()
    if run.stdout:print(run.stdout.strip())
actual=(work/'transformed.bin').read_bytes()
assert actual==reference.read_bytes()
# File page order and split reads cannot alter a deterministic transformed block.
pieces=[]
for start in range(0,len(actual),4096):
    pieces.append((start,actual[start:start+4096]))
reverse=bytearray(len(actual))
for start,block in reversed(pieces):reverse[start:start+len(block)]=block
assert reverse==actual
report=dict(result='ACTUAL_DECODED_FILE_TRANSFORM_PASS',hardware=False,
    header_sha256=hashlib.sha256((repo/'bsd/dev/arm/i9100_va_file_events.h').read_bytes()).hexdigest(),
    actual_sha256=hashlib.sha256(actual).hexdigest(),reference_sha256=hashlib.sha256(reference.read_bytes()).hexdigest(),
    original_sha256=hashlib.sha256(original.read_bytes()).hexdigest(),
    limit='C transform is executed with verified original blocks and supplied digest; no live vnode admission or hashing implementation claimed')
(work/'result.json').write_text(json.dumps(report,indent=2)+'\n')
print('EVIDENCE',work)
