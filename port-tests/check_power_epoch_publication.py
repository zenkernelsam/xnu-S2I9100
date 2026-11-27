#!/usr/bin/env python3
"""Check the real Power epoch publisher against IRQ-side read interleavings."""
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

if os.environ.get('I9100_CPU_CAPPED') != '1':
    os.execvpe('taskset', ['taskset', '-c', '0-13', 'nice', '-n10',
                         'ionice', '-c2', '-n7', sys.executable, '-B', __file__],
               dict(os.environ, I9100_CPU_CAPPED='1'))
root = Path(__file__).resolve().parents[1]
platform = root / 'iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform'
wrapper = (platform / 'IOS7I9100Power.cpp').read_text()
begin = wrapper.index('static void i9100_power_epoch_publish(')
end = wrapper.index('}', begin) + 1
publisher = wrapper[begin:end]
declaration_begin = wrapper.index('volatile uint32_t i9100_charge_epoch_live[')
live_declaration = wrapper[declaration_begin:wrapper.index(';',declaration_begin)+1]
output = root / 'out' / ('power-epoch-publication-' + datetime.now().strftime('%Y%m%d-%H%M%S-%f'))
output.mkdir()
fixture = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef int boolean_t;
#define FALSE 0
#define I9100_CHARGE_EPOCH_WORDS 32U
''' + 'static ' + live_declaration + r'''
static uint32_t expected[32];
static unsigned irq_enabled=1,pending,observations,invalid,barriers;
static void observe(void){
 uint32_t actual[32];for(unsigned index=0;index<32;index++)actual[index]=i9100_charge_epoch_live[index];
 observations++;if(memcmp(actual,expected,sizeof(actual)))invalid++;
}
static void barrier_observe(void){
 barriers++;if(irq_enabled)observe();else pending=1;
}
#define __sync_synchronize() barrier_observe()
#include "i9100_charge_epoch.h"
static boolean_t ml_set_interrupts_enabled(boolean_t enabled){
 boolean_t prior=irq_enabled;irq_enabled=enabled;
 if(enabled&&pending){pending=0;observe();}
 return prior;
}
''' + publisher + r'''
static void reset(unsigned enabled){
 memset((void*)i9100_charge_epoch_live,0,sizeof(i9100_charge_epoch_live));
 irq_enabled=enabled;pending=observations=invalid=barriers=0;
}
int main(void){
 assert(((uintptr_t)i9100_charge_epoch_live&127U)==0);
 struct i9100_power_state state={};
 state.ready=state.valid=state.connected=state.present=state.enabled=state.charging=1;
 state.revision=14;state.use_sub=1;state.percent=23;state.millivolts=3811;
 state.temperature_deci_c=250;state.charge_start=1;
 struct I9100ChargeEpoch epoch;
 i9100_charge_epoch_encode(&epoch,&state,1000000000ULL,7,1,900000000ULL);
 memcpy(expected,&epoch,sizeof(expected));
 reset(1);i9100_charge_epoch_publish(i9100_charge_epoch_live,&epoch);
 assert(barriers==3&&observations==3&&invalid==2&&irq_enabled==1);
 reset(1);i9100_power_epoch_publish(&epoch);
 assert(barriers==3&&observations==1&&!invalid&&!pending&&irq_enabled==1);
 reset(0);i9100_power_epoch_publish(&epoch);
 assert(barriers==3&&!observations&&pending&&irq_enabled==0);
 ml_set_interrupts_enabled(1);
 assert(observations==1&&!invalid&&!pending&&irq_enabled==1);
 assert(!memcmp((const void*)i9100_charge_epoch_live,expected,sizeof(expected)));
 puts("PASS actual aligned publisher: unprotected IRQ observes partial records; masked publication restores prior IRQ state and yields complete CRC bytes");
 return 0;
}
'''
(output / 'fixture.cpp').write_text(fixture)
arguments = ['clang++', '-std=c++11', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-pie', '-no-pie',
             '-I' + str(platform), str(output / 'fixture.cpp'), '-o', str(output / 'fixture')]
compiled = subprocess.run(arguments, capture_output=True, text=True)
(output / 'compile.log').write_text(compiled.stdout + compiled.stderr)
compiled.check_returncode()
result = subprocess.run([str(output / 'fixture')], capture_output=True, text=True)
(output / 'test.log').write_text(result.stdout + result.stderr)
result.check_returncode()
(output / 'result.json').write_text(json.dumps(dict(
    result='PASS', hardware=False, publisher_sha256=hashlib.sha256(publisher.encode()).hexdigest(),
    source_sha256=hashlib.sha256((platform / 'IOS7I9100Power.cpp').read_bytes()).hexdigest(),
    live_declaration_sha256=hashlib.sha256(live_declaration.encode()).hexdigest(),
    limit='Actual C publisher; modeled same-core IRQ reads at all three publication barriers. No multicore or wire-current claim.',
), indent=2) + '\n')
print(result.stdout.strip(), flush=True)
print('EVIDENCE', output, flush=True)
