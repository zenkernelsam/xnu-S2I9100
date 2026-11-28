#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { PMU=0x20000000U, CMU=0x21000000U, WDT=0x22000000U };
static uint32_t gate, control, reload, count;
static unsigned scenario, armed, wdt_reads, writes, barriers, count_reads;
struct write_event { uintptr_t base; unsigned offset; uint32_t value; };
static struct write_event events[32];

static uint32_t read_register(uintptr_t base, unsigned offset)
{
    if (base==CMU && offset==0xc960U)
        return scenario==1 && writes ? gate & ~(1U<<14) : gate;
    assert(base==WDT && (offset==0 || offset==4 || offset==8));
    wdt_reads++;
    if (offset==0) return scenario==2 && armed ? 0U : control;
    if (offset==4) return scenario==3 && armed ? 0U : reload;
    if (armed) {
        count_reads++;
        if (scenario==4) return 0U;
        if (scenario==5) return 6401U;
        if (scenario==6) return 6400U;
        if (scenario==7) return count_reads==1 ? 6400U : 6401U;
        if (scenario==8) {
            static const uint32_t sequence[]={3,2,1,0,6400,6399};
            assert(count_reads<=6);return sequence[count_reads-1];
        }
        if (scenario==9) return 6400U;
        if (scenario==10) return 6401U;
        if (count_reads>1) count--;
    }
    return count;
}
static void write_register(uintptr_t base, unsigned offset, uint32_t value)
{
    assert(writes<32);
    events[writes++]=(struct write_event){base,offset,value};
    if (base==CMU) { assert(offset==0xc960U);gate=value;return; }
    if (base==PMU) {
        assert((offset==0x808U && value==0x12345678U) ||
               (offset==0x80cU && value==0x12345671U));return;
    }
    assert(base==WDT);
    if (offset==0) {control=value;if(value==0xff39U)armed++;}
    else if (offset==4) reload=value;
    else {assert(offset==8);count=value;}
}
#define I9100_WDT_READ(base,offset) read_register(base,offset)
#define I9100_WDT_WRITE(base,offset,value) write_register(base,offset,value)
#define I9100_WDT_BARRIER() ((void)barriers++)
#include "../pexpert/arm/i9100_wdt_reset.h"

static void reset(unsigned which)
{
    scenario=which;gate=0x01550327U;control=0x2311U;reload=count=0;
    armed=wdt_reads=writes=barriers=count_reads=0;memset(events,0,sizeof(events));
}
int main(void)
{
    reset(0);
    uint32_t observed[3];
    assert(i9100_wdt_download_arm(0,CMU,WDT,observed)==1U && !writes && !wdt_reads);
    assert(i9100_wdt_download_arm(PMU,0,WDT,observed)==1U && !writes && !wdt_reads);
    assert(i9100_wdt_download_arm(PMU,CMU,0,observed)==1U && !writes && !wdt_reads);
    reset(0);
    assert(i9100_wdt_download_arm(PMU,CMU,WDT,observed)==0U);
    assert(gate==(0x01550327U|(1U<<14)) && control==0xff39U &&
           reload==6400U && count==6399U && armed==1U);
    assert(observed[0]==6400U && observed[1]==6399U && observed[2]==1U);
    assert(writes==7U && barriers==4U);
    assert(events[0].base==PMU && events[0].offset==0x808U);
    assert(events[1].base==PMU && events[1].offset==0x80cU);
    assert(events[2].base==CMU && events[2].offset==0xc960U);
    assert(events[3].base==WDT && events[3].value==(0x2311U&~0x25U));
    assert(events[4].offset==4U && events[5].offset==8U &&
           events[6].base==WDT && events[6].value==0xff39U);
    for (unsigned n=1;n<=7;n++) {
        reset(n);
        unsigned expected=n==1?2U:n==2?3U:n==3?4U:n<=5?5U:n==6?6U:7U;
        assert(i9100_wdt_download_arm(PMU,CMU,WDT,observed)==expected);
        if(n==1) { assert(!wdt_reads && !armed && writes==3U); }
        else { assert(armed==1U && control==0xff18U && writes==8U); }
        if(n==6) assert(observed[0]==6400U && observed[1]==6400U && observed[2]==1048576U);
    }
    reset(8);armed=1;assert(i9100_wdt_wait_reset(WDT)==1U && count_reads==6U && !writes);
    reset(9);armed=1;assert(i9100_wdt_wait_reset(WDT)==2U && count_reads==1048577U && !writes);
    reset(10);armed=1;assert(i9100_wdt_wait_reset(WDT)==3U && count_reads==1U && !writes);
    puts("PASS actual WDT helper: success, missing maps, gated read, control/reload/count failures, stopped/reversed counter; no SWRESET or unrelated MMIO");
    return 0;
}
