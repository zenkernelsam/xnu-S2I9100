/* SPDX-License-Identifier: BSD-2-Clause
 * i9100_gpio2_parent_bootstrap model test: the REAL quad-patched
 * i9100_peripheral_native.cpp (production + R115 paired patch + R119
 * single-owner patch + R121 parent-borrow patch + R123 parent-
 * bootstrap patch, staged/hash-bound by the checker under the round's
 * own staged/ dir, path injected via the generated stage config
 * header), linked against the REAL i9100_gpio2_shared.cpp, real
 * broker/board C sources and a real-atomic IOKit facade. Every
 * scenario runs as its own real process because the boot decisions
 * are one-shot latches per boot. The kernel-lifetime contract proven
 * here is an adapter CONTRACT proof only - the PE integration patch
 * is unapplied, production opt-in coverage stays UNKNOWN and a
 * missing/0 i9100parent keeps every legacy/single semantic verbatim. */
#include "i9100_gpio2_parent_bootstrap_model.h"
#include "i9100_gpio2_shared.h"
#include "i9100_gpio_broker.h"
#include <thread>
#include <mutex>
#include <condition_variable>
#include <stdio.h>
#include <vector>
#include <algorithm>
#include <unistd.h>
#include <sys/wait.h>

static const unsigned BANK_GPK3=21;
static IOLock *common_lock;
static uint32_t *g2(){return ad_memory[0x11000000U].data();}
static void setup()
{
 ad_memory.clear();ad_alloc_calls=ad_fail_alloc=ad_try_calls=ad_unlock_calls=0;
 ad_barriers=ad_parse_calls=ad_simple_calls=ad_active_allocations=0;
 ad_ns=0;
 ad_bootarg_shared_present=false;ad_bootarg_shared_value=0;
 ad_bootarg_single_present=false;ad_bootarg_single_value=0;
 ad_bootarg_parent_present=false;ad_bootarg_parent_value=0;
 ad_alloc_hook=ad_try_hook=ad_unlock_hook=ad_sync_hook=ad_free_hook=0;
 ad_alloc_arg=ad_try_arg=ad_unlock_arg=ad_sync_arg=ad_free_arg=0;
 ad_malloc_hook=0;ad_malloc_arg=0;
 ad_cas_observe_target=0;ad_cas_observe_hook=0;
 ad_try_log.clear();ad_unlock_log.clear();ad_alloc_log.clear();ad_seq.clear();
 ad_irq_enabled=true;ad_in_irq=false;common_lock=0;
 ad_memory[0x11000000U].resize(1024);
}
static void boot3(int shp,unsigned shv,int sgp,unsigned sgv,
                  int pp,unsigned pv)
{ad_bootarg_shared_present=shp!=0;ad_bootarg_shared_value=shv;
 ad_bootarg_single_present=sgp!=0;ad_bootarg_single_value=sgv;
 ad_bootarg_parent_present=pp!=0;ad_bootarg_parent_value=pv;}
/* A kernel-lifetime parent is EXPECTED to remain allocated at process
 * exit - record the residual counts honestly instead of asserting
 * them away (never a "cleanup" that fakes the free). */
static void note_residual()
{i9100_peripheral_native *o=(i9100_peripheral_native *)
  __sync_fetch_and_add(&single_owner,0);
 if(o)printf("RESIDUAL allocs=%u root=%u children=%u owner=set\n",
        (unsigned)ad_active_allocations,
        (unsigned)__sync_fetch_and_add(&single_root,0),
        (unsigned)__sync_fetch_and_add(&o->children,0));}
/* ---- scenarios ---- */
static void s_smoke_off()
{ /* i9100parent absent: bootstrap is a pure DISABLED no-op - zero
   * alloc/prepare/MMIO/pin, and a normal legacy create keeps working */
 setup();boot3(0,0,0,0,0,0);
 i9100_peripheral_native *o=0;
 assert(i9100_peripheral_parent_bootstrap(&o)==I9100_GPIO_DISABLED);
 assert(!o);   /* slot untouched */
 assert(!ad_alloc_calls&&!ad_barriers);
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_DISABLED);
 i9100_peripheral_native *c=0;
 assert(!i9100_peripheral_native_create(1,&c)&&c); /* legacy create ok */
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SMOKE off-bootstrap ok\n");
}
static void s_boot_zero()
{ /* i9100parent=0 latches OFF - a later 1 is drift, not a silent ON */
 setup();boot3(1,1,1,1,1,0);
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_DISABLED);
 assert(!ad_alloc_calls);
 ad_bootarg_parent_value=1;
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 assert(!ad_alloc_calls&&!__sync_fetch_and_add(&single_owner,0));
 printf("SCENARIO boot-zero ok\n");
}
static void s_boot_illegal()
{ /* any value other than 0/1 is a permanent FAILED record - and a
   * repeated call re-returns the recorded failure deterministically */
 setup();boot3(1,1,1,1,1,7);
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 assert(__sync_fetch_and_add(&boot_state,0)==I9100_GB_FAILED);
 assert(__sync_fetch_and_add(&boot_failure,0)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 assert(!ad_alloc_calls&&!__sync_fetch_and_add(&single_owner,0));
 printf("SCENARIO boot-illegal ok\n");
}
static void s_boot_missing_gates()
{ /* parent=1 without the strict shared=1/single=1 gate is a
   * deterministic FAILED - never a lockless fallback */
 setup();boot3(0,0,1,1,1,1);              /* shared missing */
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 assert(__sync_fetch_and_add(&boot_state,0)==I9100_GB_FAILED);
 assert(!ad_alloc_calls&&!__sync_fetch_and_add(&single_owner,0));
 printf("SCENARIO boot-missing-gates ok\n");
}
static void s_boot_missing_single()
{
 setup();boot3(1,1,0,0,1,1);              /* single missing */
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 assert(__sync_fetch_and_add(&boot_state,0)==I9100_GB_FAILED);
 assert(!ad_alloc_calls&&!__sync_fetch_and_add(&single_owner,0));
 printf("SCENARIO boot-missing-single ok\n");
}
static void s_boot_gate_off()
{ /* shared=0 / single=0 explicit OFF under parent=1: FAILED, no
   * fallback onto the legacy path */
 setup();boot3(1,0,1,1,1,1);
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 assert(__sync_fetch_and_add(&boot_state,0)==I9100_GB_FAILED);
 assert(!ad_alloc_calls);
 printf("SCENARIO boot-gate-off ok\n");
}
static void s_boot_on()
{ /* the happy path end to end: one permanent root owner whose pin
   * existed before publication; children borrow/release normally;
   * every legal destroy stays BUSY; the residual root is recorded */
 setup();boot3(1,1,1,1,1,1);
 i9100_peripheral_native *c=0;
 assert(!i9100_peripheral_parent_bootstrap(&c)&&c);
 assert((i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0)==c);
 assert(__sync_fetch_and_add(&single_root,0)==1);
 assert(__sync_fetch_and_add(&c->children,0)==1);      /* root pin */
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_LIVE);
 /* the kernel-private root hold is a REAL filled typed hold */
 assert(single_root_hold.owned&&single_root_hold.context==c&&
        single_root_hold.self==(uintptr_t)&single_root_hold);
 /* idempotent: same config returns the SAME parent, no instance 2 */
 i9100_peripheral_native *o2=0;
 assert(!i9100_peripheral_parent_bootstrap(&o2)&&o2==c);
 assert(__sync_fetch_and_add(&c->children,0)==1);
 assert(i9100_peripheral_parent_bootstrap(0)==0);
 /* normal create on the live root stays BUSY with zero alloc */
 unsigned a0=ad_alloc_calls;
 i9100_peripheral_native *o3=0;
 assert(i9100_peripheral_native_create(1,&o3)==I9100_GPIO_BUSY&&!o3);
 assert(ad_alloc_calls==a0);
 /* children borrow/release via the real safe-borrow channel */
 struct i9100_native_parent_hold h1={},h2={};
 assert(!i9100_peripheral_parent_borrow(&h1)&&h1.owned&&h1.context==c);
 assert(!i9100_peripheral_parent_borrow(&h2));
 assert(__sync_fetch_and_add(&c->children,0)==3);
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 assert(!i9100_peripheral_parent_release(&h1));
 assert(!i9100_peripheral_parent_release(&h2));
 assert(__sync_fetch_and_add(&c->children,0)==1);      /* root stays */
 /* every legal destroy - even the registered owner alias - is BUSY */
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 i9100_peripheral_native *alias=c;
 assert(i9100_peripheral_native_destroy(&alias)==I9100_GPIO_BUSY&&alias==c);
 note_residual();
 printf("SCENARIO boot-on ok\n");
}
static void s_boot_children_broker()
{ /* two real safe-borrow children share the single authority broker:
   * same-pin dedup -202, nonzero RESTORE preserves the peer, debts
   * hold destroy, the root pin is still there after all children
   * return */
 setup();boot3(1,1,1,1,1,1);
 i9100_peripheral_native *c=0;
 assert(!i9100_peripheral_parent_bootstrap(&c)&&c);
 struct i9100_native_parent_hold h1={},h2={};
 assert(!i9100_peripheral_parent_borrow(&h1));
 assert(!i9100_peripheral_parent_borrow(&h2));
 struct i9100_gpio_view v1={},v2={};
 assert(!i9100_gpio_view_native_export(&h1,&v1));
 assert(!i9100_gpio_view_native_export(&h2,&v2));
 assert(v1.broker==v2.broker);
 struct i9100_gpio_lease l1={},l2={};
 assert(!i9100_gpio_claim((i9100_gpio_broker *)v1.broker,BANK_GPK3,1U,&l1));
 assert(i9100_gpio_claim((i9100_gpio_broker *)v2.broker,BANK_GPK3,1U,&l2)==I9100_GPIO_BUSY);
 assert(!i9100_gpio_claim((i9100_gpio_broker *)v2.broker,BANK_GPK3,2U,&l2));
 assert(!i9100_gpio_function(&l1,0,2U));
 assert(!i9100_gpio_pull(&l1,0,3U));
 assert(!i9100_gpio_function(&l2,1,1U));
 assert(!i9100_gpio_pull(&l2,1,3U));
 assert(!i9100_gpio_release(&l1,I9100_GPIO_RESTORE));
 uint32_t con=g2()[0xa0/4],pud=g2()[(0xa0+8)/4];
 assert((con&0xF0U)==0x10U&&!(con&0x0FU));   /* peer pin kept, own restored */
 assert((pud&0x0CU)==0x0CU&&!(pud&0x03U));
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 assert(!i9100_gpio_release(&l2,I9100_GPIO_KEEP));
 assert(!i9100_peripheral_parent_release(&h1));
 assert(!i9100_peripheral_parent_release(&h2));
 assert(__sync_fetch_and_add(&c->children,0)==1);
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 note_residual();
 printf("SCENARIO boot-children-broker ok\n");
}
static void s_boot_unpinned_owner()
{ /* a parent published by a NORMAL create is never retrofitted:
   * bootstrap meets BUSY, the unpinned owner keeps its normal
   * destroyable lifecycle */
 setup();boot3(1,1,1,1,1,1);
 i9100_peripheral_native *c=0;
 assert(!i9100_peripheral_native_create(1,&c)&&c);
 assert(!__sync_fetch_and_add(&single_root,0));
 i9100_peripheral_native *o=0;
 assert(i9100_peripheral_parent_bootstrap(&o)==I9100_GPIO_BUSY&&!o);
 /* ...and the ordinary authority lifecycle still completes */
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 /* after the unpinned owner left, bootstrap can win cleanly */
 assert(!i9100_peripheral_parent_bootstrap(&c)&&c);
 assert(__sync_fetch_and_add(&single_root,0)==1);
 note_residual();
 printf("SCENARIO boot-unpinned-owner ok\n");
}
static void s_boot_after_legacy()
{ /* a pre-existing LEGACY decision/owner under explicit parent=1:
   * no fallback ON, deterministic FAILED, the legacy owner keeps
   * its ordinary lifecycle untouched */
 setup();boot3(0,0,0,0,0,0);
 i9100_peripheral_native *c=0;
 assert(!i9100_peripheral_native_create(1,&c)&&c);  /* legacy parent */
 ad_bootarg_parent_present=true;ad_bootarg_parent_value=1;
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 assert(__sync_fetch_and_add(&boot_state,0)==I9100_GB_FAILED);
 assert((i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0)!=c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);   /* legacy ok */
 printf("SCENARIO boot-after-legacy ok\n");
}
static void s_boot_out_qualify()
{ /* every unqualified root-handle slot is refused BEFORE any
   * reservation, allocation or parse side effect on the owner */
 setup();boot3(1,1,1,1,1,1);
 unsigned a0=ad_alloc_calls;
 union {i9100_peripheral_native *p;unsigned char b[sizeof(void *)+8];} u;
 memset(u.b,0xAA,sizeof u);unsigned char usnap[sizeof u];memcpy(usnap,u.b,sizeof u);
 i9100_peripheral_native **mis=(i9100_peripheral_native **)(u.b+1);
 assert(i9100_peripheral_parent_bootstrap(mis)==I9100_GPIO_ARGUMENT);
 assert(!memcmp(usnap,u.b,sizeof u));
 i9100_peripheral_native **wr=(i9100_peripheral_native **)(uintptr_t)(~(uintptr_t)0-sizeof(void *)+1);
 assert(i9100_peripheral_parent_bootstrap(wr)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_parent_bootstrap((i9100_peripheral_native **)&single_op)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_parent_bootstrap((i9100_peripheral_native **)&boot_state)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_parent_bootstrap((i9100_peripheral_native **)&single_root)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_parent_bootstrap((i9100_peripheral_native **)&single_root_hold)==I9100_GPIO_ARGUMENT);
 i9100_peripheral_native *o=(i9100_peripheral_native *)0x1;
 assert(i9100_peripheral_parent_bootstrap(&o)==I9100_GPIO_ARGUMENT&&o==(i9100_peripheral_native *)0x1);
 assert(ad_alloc_calls==a0);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 assert(!i9100_peripheral_parent_bootstrap(0));
 i9100_peripheral_native *c=0;
 assert(!i9100_peripheral_parent_bootstrap(&c));
 /* domain overlap: a slot inside the registered parent is refused */
 assert(i9100_peripheral_parent_bootstrap((i9100_peripheral_native **)c)==I9100_GPIO_ARGUMENT);
 note_residual();
 printf("SCENARIO boot-out-qualify ok\n");
}
static void s_boot_irq()
{
 setup();boot3(1,1,1,1,1,1);
 unsigned a0=ad_alloc_calls;
 ad_irq_enabled=false;
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 ad_irq_enabled=true;ad_in_irq=true;
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 ad_in_irq=false;
 assert(ad_alloc_calls==a0);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 /* and the OFF/no-arg IRQ refusal stays identical */
 setup();boot3(0,0,0,0,0,0);
 ad_irq_enabled=false;
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 ad_irq_enabled=true;
 assert(!ad_alloc_calls);
 printf("SCENARIO boot-irq ok\n");
}
/* R124 F14: EVERY real failure depth gets its own process. A child
 * inherits a pristine boot state (the parent never runs a decide),
 * injects the failure at call #depth, and proves the new contract:
 * a substantive construction/decide failure records boot FAILED
 * BEFORE the reservation is released, the retry deterministically
 * replays the recorded rc with ZERO new alloc/prepare/MMIO/parse,
 * owner/build/root stay 0 and every map/lock debt is unwound - the
 * only allowed residual is the common kernel gate's own lifetime
 * lock (exactly one allocation once it was taken). */
static int failalloc_child(unsigned depth)
{
 boot3(1,1,1,1,1,1);
 ad_fail_alloc=depth;
 int rc=i9100_peripheral_parent_bootstrap(0);
 if(!rc)_exit(10);                       /* depth did not fail */
 if(__sync_fetch_and_add(&boot_state,0)!=I9100_GB_FAILED)_exit(11);
 if(__sync_fetch_and_add(&boot_failure,0)!=rc)_exit(12);
 if(__sync_fetch_and_add(&single_op,0)!=I9100_GSOP_FREE)_exit(13);
 if(__sync_fetch_and_add(&single_owner,0))_exit(14);
 if(__sync_fetch_and_add(&single_build,0))_exit(15);
 if(__sync_fetch_and_add(&single_root,0))_exit(16);
 if(single_root_hold.owned)_exit(17);
 /* recorded failure replayed identically with the allocator, parse
  * and MMIO streams frozen - no reopen, ever */
 unsigned a=ad_alloc_calls,p=ad_parse_calls,bar=ad_barriers;
 unsigned act=ad_active_allocations.load();
 int rc2=i9100_peripheral_parent_bootstrap(0);
 if(rc2!=rc)_exit(18);
 if(ad_alloc_calls!=a||ad_parse_calls!=p||ad_barriers!=bar)_exit(19);
 if(ad_active_allocations!=act)_exit(20);
 /* residual accounting: only the common gate's lifetime lock may
  * persist - depth 1 failed inside the gate's own first lock so even
  * that is absent; deeper depths leave exactly that one pin */
 unsigned base=(depth<=1U)?0U:1U;
 if(act!=base)_exit(21);
 _exit(0);
}
static int run_depth(unsigned depth,int probe)
{
 pid_t pid=fork();
 if(pid<0)_exit(253);
 if(!pid){
  if(probe){
   boot3(1,1,1,1,1,1);
   i9100_peripheral_native *c=0;
   if(i9100_peripheral_parent_bootstrap(&c)||!c)_exit(250);
   _exit((int)ad_alloc_calls);
  }
  failalloc_child(depth);
 }
 int st=0;waitpid(pid,&st,0);
 return WIFEXITED(st)?WEXITSTATUS(st):254;
}
static void s_boot_failalloc()
{
 /* depth 0 probes the live construction alloc count so the sweep is
  * not hardcoded to a layout: every ad_allocate index 1..N gets its
  * own independent process, depth 1 being the common gate's own
  * first lock (its own dedicated failure case). */
 int n=run_depth(0,1);
 if(n<30)fprintf(stderr,"probe depth count %d\n",n);
 assert(n>=30);                          /* real full construction */
 for(unsigned d=1;d<=(unsigned)n;d++){
  int code=run_depth(d,0);
  if(code)fprintf(stderr,"depth %u child exit %d\n",d,code);
  assert(!code);                        /* child reports via exit */
 }
 printf("SCENARIO boot-failalloc ok depths=%d\n",n);
}
static void s_boot_fail_gate_inside()
{ /* the gate's first-time failure inside construction is its own
   * dedicated case: hide the shared arg while the winner is mid-
   * construction so the real in-construction gpio2_shared_decide
   * re-check fails - FAILED is latched inside the CREATING window,
   * the retry replays it with zero new alloc */
 setup();boot3(1,1,1,1,1,1);
 ad_alloc_hook=[](void*){            /* first construction lock */
  if(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_CREATING)
   ad_bootarg_shared_present=false;};
 int rc=i9100_peripheral_parent_bootstrap(0);
 ad_alloc_hook=0;
 assert(rc);
 assert(__sync_fetch_and_add(&boot_state,0)==I9100_GB_FAILED);
 assert(__sync_fetch_and_add(&boot_failure,0)==rc);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 assert(!__sync_fetch_and_add(&single_owner,0));
 unsigned a=ad_alloc_calls;
 assert(i9100_peripheral_parent_bootstrap(0)==rc);
 assert(ad_alloc_calls==a);
 printf("SCENARIO boot-fail-gate-inside ok\n");
}
static void s_boot_failed_teardown()
{ /* F11 inheritance: a FAILED boot record rejects future bootstrap
   * but can never degrade an already registered authority - a normal
   * owner created before the drift still destroys completely */
 setup();boot3(1,1,1,1,0,0);             /* no parent arg yet */
 i9100_peripheral_native *c=0;
 assert(!i9100_peripheral_native_create(1,&c)&&c);
 ad_bootarg_parent_present=true;ad_bootarg_parent_value=9;
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 assert(__sync_fetch_and_add(&boot_state,0)==I9100_GB_FAILED);
 /* the registered owner is untouched by the boot failure record */
 assert((i9100_peripheral_native *)__sync_fetch_and_add(&single_owner,0)==c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 printf("SCENARIO boot-failed-teardown ok\n");
}
static void s_boot_latch_drift()
{ /* ON latched: a flag disappearing or reversing afterwards is a
   * permanent FAILED that leaves the live root authority intact */
 setup();boot3(1,1,1,1,1,1);
 i9100_peripheral_native *c=0;
 assert(!i9100_peripheral_parent_bootstrap(&c)&&c);
 ad_bootarg_parent_present=false;           /* flag vanished */
 assert(i9100_peripheral_parent_bootstrap(0)==I9100_GPIO_ARGUMENT);
 assert(__sync_fetch_and_add(&boot_state,0)==I9100_GB_FAILED);
 /* the failed record does not touch the kernel-lifetime authority */
 assert(__sync_fetch_and_add(&single_root,0)==1);
 assert(__sync_fetch_and_add(&c->children,0)==1);
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 struct i9100_native_parent_hold h={};
 assert(!i9100_peripheral_parent_borrow(&h)); /* borrow still legal */
 assert(!i9100_peripheral_parent_release(&h));
 note_residual();
 printf("SCENARIO boot-latch-drift ok\n");
}
static void s_boot_release_immune()
{ /* forged/copied/aliased returns can never retire the permanent
   * debt: copy of the root hold, a misaligned slot, a double-return -
   * all ARGUMENT, children still >=1, destroy still BUSY */
 setup();boot3(1,1,1,1,1,1);
 i9100_peripheral_native *c=0;
 assert(!i9100_peripheral_parent_bootstrap(&c)&&c);
 struct i9100_native_parent_hold copy=single_root_hold;
 assert(i9100_peripheral_parent_release(&copy)==I9100_GPIO_ARGUMENT);
 assert(__sync_fetch_and_add(&c->children,0)==1);
 union {struct i9100_native_parent_hold h;unsigned char b[sizeof(struct i9100_native_parent_hold)+8];} u;
 memset(u.b,0,sizeof u);
 struct i9100_native_parent_hold *mis=(struct i9100_native_parent_hold *)(u.b+1);
 assert(i9100_peripheral_parent_release(mis)==I9100_GPIO_ARGUMENT);
 struct i9100_native_parent_hold h={};
 assert(!i9100_peripheral_parent_borrow(&h));
 assert(i9100_peripheral_parent_release(&h)==0);   /* legal child */
 assert(i9100_peripheral_parent_release(&h)==I9100_GPIO_ARGUMENT); /* double */
 assert(__sync_fetch_and_add(&c->children,0)==1);
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 note_residual();
 printf("SCENARIO boot-release-immune ok\n");
}
/* R124 F14 deterministic interleaves over the REAL atomics.
 * fw_*: winner parked inside the real parent_fail test_and_set - the
 * FAILED record is already written while the CREATING reservation is
 * STILL held; a competitor bootstrap is refused with the recorded
 * failure BEFORE the reservation is ever released, and an earlier
 * transient BUSY never touched the latch.
 * fr_*: competitor parked inside its real fetch_and_add right after
 * it observed op==FREE (the preempted-after-check window); the
 * winner then fails the real construction end-to-end, and the resumed
 * competitor wins the reservation but must refuse the reopen on the
 * post-reservation FAILED re-check with zero allocation. */
static std::mutex fzmu;static std::condition_variable fzcv;
static unsigned fzphase;static int fzrc;static int fzmainrc;
static void park_on_tas_failed(uintptr_t oldv)
{ /* fires inside parent_fail's real TAS on boot_state */
 if(oldv==I9100_GB_FAILED)return;
 if(fzphase)return;
 std::unique_lock<std::mutex> g(fzmu);
 if(fzphase)return;
 fzphase=1;fzcv.notify_all();
 fzcv.wait(g,[]{return fzphase==2;});
}
static void park_on_faa_free(uintptr_t oldv)
{ /* fires inside the competitor's real op-read */
 if(oldv!=I9100_GSOP_FREE)return;
 std::unique_lock<std::mutex> g(fzmu);
 if(fzphase)return;
 fzphase=1;fzcv.notify_all();
 fzcv.wait(g,[]{return fzphase==2;});
}
static int fail_body()
{ad_fail_alloc=3;return i9100_peripheral_parent_bootstrap(0);}
static void fail_winner(){fzrc=fail_body();}
static void s_boot_fail_window()
{ /* a SECOND bootstrap must be refused with the recorded failure
   * BEFORE the rollback releases the reservation - the FAILED record
   * lands inside the still-held CREATING window */
 setup();boot3(1,1,1,1,1,1);
 fzphase=0;fzrc=99;
 ad_tas_observe_target=&boot_state;
 ad_tas_observe_hook=park_on_tas_failed;
 std::thread w(fail_winner);
 {std::unique_lock<std::mutex> g(fzmu);
  fzcv.wait(g,[]{return fzphase==1;});}
 /* provably inside the window: FAILED already latched, reservation
  * still CREATING, owner still 0 */
 assert(__sync_fetch_and_add(&boot_state,0)==I9100_GB_FAILED);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_CREATING);
 assert(!__sync_fetch_and_add(&single_owner,0));
 unsigned a0=ad_alloc_calls;
 /* competitor bootstrap is refused with the RECORDED failure (the
   * construction rc itself legitimately carries -202) while the
   * reservation is still held - never a fresh construction */
 int crc=i9100_peripheral_parent_bootstrap(0);
 assert(crc&&crc==__sync_fetch_and_add(&boot_failure,0));
 /* transient reservation BUSY from a live create competitor must
  * never be mistaken for a failure */
 i9100_peripheral_native *d=0;
 assert(i9100_peripheral_native_create(1,&d)==I9100_GPIO_BUSY&&!d);
 assert(ad_alloc_calls==a0);
 {std::unique_lock<std::mutex> g(fzmu);fzphase=2;fzcv.notify_all();}
 w.join();
 ad_tas_observe_hook=0;ad_tas_observe_target=0;
 assert(fzrc);                        /* construction failure */
 assert(__sync_fetch_and_add(&boot_failure,0)==fzrc);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(crc==fzrc);                   /* identical recorded replay */
 unsigned a1=ad_alloc_calls;
 assert(i9100_peripheral_parent_bootstrap(0)==fzrc);
 assert(ad_alloc_calls==a1);          /* retry: zero new alloc */
 printf("SCENARIO boot-fail-window ok\n");
}
static void reopen_competitor()
{fzrc=i9100_peripheral_parent_bootstrap(0);}
static void s_boot_fail_reopen()
{ /* competitor read ON and observed op==FREE, then was preempted
   * exactly before its reservation CAS; the winner's real
   * construction failure lands in between - the resumed competitor
   * wins the CAS but the post-reservation re-check must refuse the
   * reopen with the recorded failure and zero allocation */
 setup();boot3(1,1,1,1,1,1);
 fzphase=0;fzrc=99;
 ad_faa_observe_target=&single_op;
 ad_faa_observe_hook=park_on_faa_free;
 std::thread c(reopen_competitor);
 {std::unique_lock<std::mutex> g(fzmu);
  fzcv.wait(g,[]{return fzphase==1;});}
 ad_faa_observe_hook=0;ad_faa_observe_target=0;
 /* competitor is parked inside bootstrap between its op-read (saw
  * FREE) and its reservation CAS - decide passed ON already */
 unsigned a0=ad_alloc_calls;
 fzmainrc=fail_body();
 {std::unique_lock<std::mutex> g(fzmu);fzphase=2;fzcv.notify_all();}
 c.join();
 assert(fzmainrc);                    /* real construction failure */
 assert(__sync_fetch_and_add(&boot_state,0)==I9100_GB_FAILED);
 assert(__sync_fetch_and_add(&boot_failure,0)==fzmainrc);
 assert(fzrc==fzmainrc);              /* competitor: recorded, not 0 */
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(!__sync_fetch_and_add(&single_root,0));
 unsigned a1=ad_alloc_calls;
 /* exactly the winner's own failed construction spent new allocs:
  * its IOMalloc plus ALL THREE lock allocations - they share one
  * statement so the failing third call does not skip the other two.
  * The resumed competitor's refused reopen allocated nothing */
 assert(a1==a0+4);
 /* the failed record still replays deterministically afterwards */
 assert(i9100_peripheral_parent_bootstrap(0)==fzmainrc);
 assert(ad_alloc_calls==a1);
 printf("SCENARIO boot-fail-reopen ok\n");
}
/* Deterministic REAL winner: the bootstrap thread runs the actual
 * i9100_peripheral_parent_bootstrap and is parked inside its real
 * construction via the malloc hook (op already CREATING); a live
 * second thread's create/bootstrap/borrow all meet zero-callback
 * BUSY. The publish-order proof uses the real CAS observer on
 * single_owner: when the 0->c write becomes visible the permanent
 * children debt ALREADY exists. */
static std::mutex bwmu;static std::condition_variable bwcv;
static unsigned bwphase;static int bwrc;
static i9100_peripheral_native *bwout;
static void park_in_malloc(void *)
{ /* fire only inside the construction window */
 if(__sync_fetch_and_add(&single_op,0)!=I9100_GSOP_CREATING)return;
 std::unique_lock<std::mutex> g(bwmu);
 if(bwphase)return;
 bwphase=1;bwcv.notify_all();
 bwcv.wait(g,[]{return bwphase==2;});
}
static void observe_owner_publish(uintptr_t oldv,uintptr_t newv)
{ /* fires right after the real 0->c owner CAS: the permanent pin
   * must already be visible */
 if(oldv||!newv)return;
 i9100_peripheral_native *c=(i9100_peripheral_native *)newv;
 assert(__sync_fetch_and_add(&c->children,0)>=1);
 assert(single_root_hold.owned&&single_root_hold.context==c);
}
static void boot_winner(){bwrc=i9100_peripheral_parent_bootstrap(&bwout);}
static void boot_winner_window_impl()
{
 setup();boot3(1,1,1,1,1,1);
 bwphase=0;bwrc=99;bwout=0;
 ad_malloc_hook=park_in_malloc;
 ad_cas_observe_target=&single_owner;
 ad_cas_observe_hook=observe_owner_publish;
 std::thread winner(boot_winner);
 {std::unique_lock<std::mutex> g(bwmu);
  bwcv.wait(g,[]{return bwphase==1;});}
 /* the REAL bootstrap winner is provably parked inside construction
  * holding CREATING - all competitors meet BUSY, zero callbacks */
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_CREATING);
 unsigned a0=ad_alloc_calls,b0=ad_barriers;
 i9100_peripheral_native *d=0,*o=0;
 struct i9100_native_parent_hold loser={};
 assert(i9100_peripheral_native_create(1,&d)==I9100_GPIO_BUSY&&!d);
 assert(i9100_peripheral_parent_bootstrap(&o)==I9100_GPIO_BUSY&&!o);
 assert(i9100_peripheral_parent_borrow(&loser)==I9100_GPIO_BUSY);
 assert(!loser.context&&!loser.self&&!loser.owned);
 assert(ad_alloc_calls==a0&&ad_barriers==b0);
 {std::unique_lock<std::mutex> g(bwmu);bwphase=2;bwcv.notify_all();}
 winner.join();
 ad_malloc_hook=0;ad_cas_observe_hook=0;ad_cas_observe_target=0;
 assert(bwrc==0&&bwout);
 assert(__sync_fetch_and_add(&single_root,0)==1);
 assert(__sync_fetch_and_add(&bwout->children,0)==1);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_LIVE);
 note_residual();
}
static void s_boot_winner_window()
{boot_winner_window_impl();printf("SCENARIO boot-winner-window ok\n");}
/* R124 F16: park the REAL bootstrap winner inside the actual
 * children 0->1 CAS of the kernel-lifetime root hold_get (observed
 * through ad_observed_cas - no production hook). While the typed
 * debt is already visible but the owner is still unpublished, every
 * live-thread bootstrap/create/borrow/destroy is refused with zero
 * new alloc/prepare/MMIO; resume lets the real hold fill, the real
 * publish CAS expose the owner with the debt+root_hold already
 * readable, and the alias refusals stay intact. */
static std::mutex pwmu;static std::condition_variable pwcv;
static unsigned pwphase;
static void park_at_first_lock(void *)
{ /* inside the winner's first construction IOLockAlloc */
 if(__sync_fetch_and_add(&single_op,0)!=I9100_GSOP_CREATING)return;
 std::unique_lock<std::mutex> g(pwmu);
 if(pwphase)return;
 pwphase=1;pwcv.notify_all();
 pwcv.wait(g,[]{return pwphase==2;});
}
static void park_on_children_cas(uintptr_t oldv,uintptr_t newv)
{ /* inside the real children 0->1 CAS of the root hold_get */
 if(oldv!=0||newv!=1)return;
 std::unique_lock<std::mutex> g(pwmu);
 if(pwphase!=2)return;
 pwphase=3;pwcv.notify_all();
 pwcv.wait(g,[]{return pwphase==4;});
}
static void s_boot_pin_window()
{
 setup();boot3(1,1,1,1,1,1);
 pwphase=0;bwrc=99;bwout=0;
 ad_alloc_hook=park_at_first_lock;
 std::thread w(boot_winner);
 {std::unique_lock<std::mutex> g(pwmu);
  pwcv.wait(g,[]{return pwphase==1;});}
 /* winner parked mid-construction: single_build names the context */
 i9100_peripheral_native *c=(i9100_peripheral_native *)
  __sync_fetch_and_add(&single_build,0);
 assert(c);
 ad_cas_observe_target=&c->children;
 ad_cas_observe_hook=park_on_children_cas;
 {std::unique_lock<std::mutex> g(pwmu);pwphase=2;pwcv.notify_all();
  pwcv.wait(g,[]{return pwphase==3;});}
 ad_alloc_hook=0;
 /* INSIDE the real pin window: children debt already committed while
  * owner/root/hold fields are still unpublished */
 assert(__sync_fetch_and_add(&c->children,0)==1);
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(!__sync_fetch_and_add(&single_root,0));
 assert(!single_root_hold.owned);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_CREATING);
 unsigned a0=ad_alloc_calls,b0=ad_barriers;
 i9100_peripheral_native *d=0,*o=0;
 struct i9100_native_parent_hold loser={};
 assert(i9100_peripheral_native_create(1,&d)==I9100_GPIO_BUSY&&!d);
 assert(i9100_peripheral_parent_bootstrap(&o)==I9100_GPIO_BUSY&&!o);
 assert(i9100_peripheral_parent_borrow(&loser)==I9100_GPIO_BUSY);
 i9100_peripheral_native *victim=c;
 assert(i9100_peripheral_native_destroy(&victim)==I9100_GPIO_BUSY&&
        victim==c);
 assert(!loser.context&&!loser.self&&!loser.owned);
 assert(ad_alloc_calls==a0&&ad_barriers==b0);
 /* resume: the real hold fields fill, then the real owner publish
  * (re-observed) finds the debt+root_hold already visible */
 ad_cas_observe_target=&single_owner;
 ad_cas_observe_hook=observe_owner_publish;
 {std::unique_lock<std::mutex> g(pwmu);pwphase=4;pwcv.notify_all();}
 w.join();
 ad_cas_observe_hook=0;ad_cas_observe_target=0;
 assert(bwrc==0&&bwout==c);
 assert(__sync_fetch_and_add(&single_root,0)==1);
 assert(__sync_fetch_and_add(&c->children,0)==1);
 assert(single_root_hold.owned&&single_root_hold.context==c&&
        single_root_hold.self==(uintptr_t)&single_root_hold);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_LIVE);
 /* alias refusals: the kernel-private root hold can never be
  * returned through the child channel - control cell, copied and
  * aliased forms all refused */
 assert(i9100_peripheral_parent_release(&single_root_hold)
        ==I9100_GPIO_ARGUMENT);
 struct i9100_native_parent_hold copy=single_root_hold;
 assert(i9100_peripheral_parent_release(&copy)==I9100_GPIO_ARGUMENT);
 assert(__sync_fetch_and_add(&c->children,0)==1);
 note_residual();
 printf("SCENARIO boot-pin-window ok\n");
}
static void s_boot_double()
{ /* two real concurrent bootstraps: exactly one winner, the loser a
   * BUSY (or an idempotent same-parent return if it arrived after
   * publication - never a second instance) */
 setup();boot3(1,1,1,1,1,1);
 std::atomic<int> done{0};
 std::atomic<int> r1{99},r2{99};
 i9100_peripheral_native *o1=0,*o2=0;
 std::thread t1([&]{r1=i9100_peripheral_parent_bootstrap(&o1);done++;});
 std::thread t2([&]{r2=i9100_peripheral_parent_bootstrap(&o2);done++;});
 t1.join();t2.join();
 assert(done==2);
 int ok=(r1==0)+(r2==0);
 /* the loser may meet the reservation BUSY (-202), the decide-in-
  * flight BUSY (-621) or arrive post-publish for the idempotent
  * same-parent return - never a second instance, never a failure
  * other than a plain busy */
 assert(ok>=1);
 assert(r1==0||r1==I9100_GPIO_BUSY||r1==I9100_GSH_BUSY);
 assert(r2==0||r2==I9100_GPIO_BUSY||r2==I9100_GSH_BUSY);
 i9100_peripheral_native *o=(i9100_peripheral_native *)
   __sync_fetch_and_add(&single_owner,0);
 assert(o);                                   /* exactly one parent */
 if(r1==0)assert(o1==o);
 if(r2==0)assert(o2==o);
 assert(__sync_fetch_and_add(&o->children,0)==1);
 note_residual();
 printf("SCENARIO boot-double ok\n");
}
/* ---- TSan cases ---- */
static void tsan_boot_winner()
{boot_winner_window_impl();printf("TSAN boot-winner ok\n");}
static void tsan_boot_double()
{setup();boot3(1,1,1,1,1,1);
 std::atomic<int> r1{99},r2{99};
 i9100_peripheral_native *o1=0,*o2=0;
 std::thread t1([&]{r1=i9100_peripheral_parent_bootstrap(&o1);});
 std::thread t2([&]{r2=i9100_peripheral_parent_bootstrap(&o2);});
 t1.join();t2.join();
 int ok=(r1==0)+(r2==0);
 assert(ok>=1);
 assert(r1==0||r1==I9100_GPIO_BUSY||r1==I9100_GSH_BUSY);
 assert(r2==0||r2==I9100_GPIO_BUSY||r2==I9100_GSH_BUSY);
 assert(__sync_fetch_and_add(&single_root,0)==1);
 printf("TSAN boot-double ok\n");}
int main(int argc,char **argv)
{
 if(argc<2){fprintf(stderr,"need case\n");return 2;}
 struct {const char *name;void (*fn)(void);} cases[]={
 {"smoke-off-bootstrap",s_smoke_off},
 {"boot-zero",s_boot_zero},
 {"boot-illegal",s_boot_illegal},
 {"boot-missing-gates",s_boot_missing_gates},
 {"boot-missing-single",s_boot_missing_single},
 {"boot-gate-off",s_boot_gate_off},
 {"boot-on",s_boot_on},
 {"boot-children-broker",s_boot_children_broker},
 {"boot-unpinned-owner",s_boot_unpinned_owner},
 {"boot-after-legacy",s_boot_after_legacy},
 {"boot-out-qualify",s_boot_out_qualify},
 {"boot-irq",s_boot_irq},
 {"boot-failalloc",s_boot_failalloc},
 {"boot-failed-teardown",s_boot_failed_teardown},
 {"boot-latch-drift",s_boot_latch_drift},
 {"boot-release-immune",s_boot_release_immune},
 {"boot-winner-window",s_boot_winner_window},
 {"boot-pin-window",s_boot_pin_window},
 {"boot-fail-window",s_boot_fail_window},
 {"boot-fail-reopen",s_boot_fail_reopen},
 {"boot-fail-gate-inside",s_boot_fail_gate_inside},
 {"boot-double",s_boot_double},
 {"tsan-boot-winner",tsan_boot_winner},
 {"tsan-boot-double",tsan_boot_double}};
 for(unsigned n=0;n<sizeof(cases)/sizeof(cases[0]);n++)
  if(!strcmp(argv[1],cases[n].name)){cases[n].fn();return 0;}
 fprintf(stderr,"unknown case %s\n",argv[1]);return 2;
}
