#!/usr/bin/env python3
"""Check the actual boot-copy helper without USB, time or PMIC callbacks."""
import hashlib,json,os,subprocess,sys
from datetime import datetime
from pathlib import Path
if os.environ.get("I9100_CPU_CAPPED")!="1":
 os.execvpe("taskset",["taskset","-c","0-13","nice","-n10","ionice","-c2","-n7",sys.executable,"-B",__file__],
            dict(os.environ,I9100_CPU_CAPPED="1"))
repo=Path(__file__).resolve().parents[1]
out=repo/"out"/("previous-charge-usb-check-"+datetime.now().strftime("%Y%m%d-%H%M%S"))
out.mkdir()
source=r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "i9100_previous_charge_usb.h"
int main(void){
 uint32_t page[1024],original[1024],output[70];
 for(unsigned n=0;n<1024;n++)page[n]=0x87654321U+n;
 for(unsigned r=0;r<2;r++){
  unsigned o=(r?0x400:0x300)/4;
  page[o]=0x55533949;page[o+1]=1;page[o+2]=128;page[o+3]=r+7;
 }
 memcpy(original,page,sizeof(page));
 output[0]=output[69]=0xaabbccdd;
 i9100_previous_charge_usb_capture(output+1,page);
 assert(output[0]==0xaabbccdd && output[69]==0xaabbccdd);
 assert(output[1]==1 && output[2]==1 && output[3]==1 && output[4]==3);
 assert(!memcmp(output+5,page+0x300/4,128));
 assert(!memcmp(output+37,page+0x400/4,128));
 assert(!memcmp(page,original,sizeof(page)));
 /* A torn/invalid record must be preserved for host CRC/schema rejection,
    not repaired or substituted with the other record. */
 page[0x300/4]=0;
 i9100_previous_charge_usb_capture(output+1,page);
 assert(output[4]==2 && !memcmp(output+5,page+0x300/4,128));
 i9100_previous_charge_usb_capture(output+1,0);
 assert(output[1]==1 && output[2]==1 && !output[3] && !output[4]);
 for(unsigned n=5;n<69;n++)assert(!output[n]);
 return 0;
}
'''
(out/"check.c").write_text(source)
commands=[["clang","-O1","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",
 "-fno-sanitize-recover=all","-I"+str(repo/"pexpert/arm"),str(out/"check.c"),"-o",str(out/"check")],
 [str(out/"check")]]
for n,command in enumerate(commands):
 result=subprocess.run(command,text=True,capture_output=True)
 (out/f"command-{n}.log").write_text(result.stdout+result.stderr)
 result.check_returncode()
report=dict(result="PASS",hardware=False,commands=commands,
 header_sha256=hashlib.sha256((repo/"pexpert/arm/i9100_previous_charge_usb.h").read_bytes()).hexdigest(),
 limit="Actual boot-copy C, fixed offsets, exact preservation and unmapped page; not physical retention evidence")
(out/"result.json").write_text(json.dumps(report,indent=2)+"\n")
print("PASS",out)
