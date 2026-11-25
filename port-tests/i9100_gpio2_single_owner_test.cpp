/* SPDX-License-Identifier: BSD-2-Clause
 * i9100_gpio2_single_owner model test: the REAL delta-patched
 * i9100_peripheral_native.cpp (production + R115 paired patch + R118
 * single-owner patch, staged/hash-bound by the checker under the
 * round's own staged/ dir, path injected via the generated stage
 * config header), linked against the REAL i9100_gpio2_shared.cpp,
 * real broker/board C sources and a real-atomic IOKit facade. Every
 * scenario runs as its own real process because both boot decisions
 * are one-shot per boot. The single-authority contract proven here is
 * an adapter CONTRACT proof only - production opt-in coverage stays
 * UNKNOWN and OFF keeps the R115 multiple-parent semantics verbatim
 * (the cross-broker duplicate-claim boundary documented in R116
 * remains real under OFF). */
#include "i9100_gpio2_single_owner_model.h"
#include "i9100_gpio2_shared.h"
#include "i9100_gpio_broker.h"
#include <thread>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <stdio.h>
#include <vector>
#include <algorithm>

static const unsigned BANK_GPK2=20,BANK_GPK3=21;
static IOLock *common_lock;
static uint32_t *g2(){return ad_memory[0x11000000U].data();}
static int seqpos(unsigned tag,void *p,unsigned skip)
{
 unsigned n=0;
 for(unsigned i=0;i<ad_seq.size();i++)
  if(ad_seq[i].first==tag&&ad_seq[i].second==p&&n++==skip)return (int)i;
 return -1;
}
static void setup()
{
 ad_memory.clear();ad_alloc_calls=ad_fail_alloc=ad_try_calls=ad_unlock_calls=0;
 ad_barriers=ad_parse_calls=ad_simple_calls=ad_active_allocations=0;
 ad_ns=0;
 ad_bootarg_shared_present=false;ad_bootarg_shared_value=0;
 ad_bootarg_single_present=false;ad_bootarg_single_value=0;
 ad_alloc_hook=ad_try_hook=ad_unlock_hook=ad_sync_hook=ad_free_hook=0;
 ad_alloc_arg=ad_try_arg=ad_unlock_arg=ad_sync_arg=ad_free_arg=0;
 ad_malloc_hook=0;ad_malloc_arg=0;
 ad_try_log.clear();ad_unlock_log.clear();ad_alloc_log.clear();ad_seq.clear();
 ad_irq_enabled=true;ad_in_irq=false;common_lock=0;
 ad_memory[0x11000000U].resize(1024);
}
static void boot2(int shp,unsigned shv,int sgp,unsigned sgv)
{ad_bootarg_shared_present=shp!=0;ad_bootarg_shared_value=shv;
 ad_bootarg_single_present=sgp!=0;ad_bootarg_single_value=sgv;}
static void reset_single()
{ /* the authority cells are kernel-lifetime: they persist across
   * setup() inside one process, so a multi-boot scenario resets them
   * explicitly to model a real reboot - but ONLY after proving the
   * previous lifecycle fully settled its real debts: the registered
   * owner was revoked, nothing is left constructing and the
   * reservation is FREE. A leftover owner/build/op means the outer
   * teardown never finished - reset must never hide that. */
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(!__sync_fetch_and_add(&single_build,0));
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 single_state=I9100_GSO_NEW;
 single_latch=0;single_failure=0;
}
static i9100_peripheral_native *parent()
{i9100_peripheral_native *c=0;assert(!i9100_peripheral_native_create(1,&c)&&c);return c;}
/* SINGLE armed: the gate IOLock is allocated inside the first
 * single_decide -> prepare, BEFORE any context lock - it is the first
 * entry. LEGACY: the gate allocates at the create-internal decide,
 * after all context locks - the last entry of create one. */
static void capture_common(int single_args)
{assert(!ad_alloc_log.empty());
 common_lock=(IOLock *)(single_args?ad_alloc_log.front():ad_alloc_log.back());}
static int broker_rmw(i9100_peripheral_native *c)
{
 struct i9100_gpio_broker *b=i9100_peripheral_native_gpio(c);
 struct i9100_gpio_lease l={};
 int e=i9100_gpio_claim(b,BANK_GPK3,1U,&l);
 if(e)return e;
 e=i9100_gpio_function(&l,0,2U);
 int r=i9100_gpio_release(&l,I9100_GPIO_KEEP);
 return e?e:r;
}
static void order_native(i9100_peripheral_native *c)
{
 assert(seqpos(AD_EV_TRY,c->gpio_lock,0)<seqpos(AD_EV_TRY,common_lock,0));
 assert(seqpos(AD_EV_UNLOCK,common_lock,0)<seqpos(AD_EV_UNLOCK,c->gpio_lock,0));
}
/* ---- scenarios ---- */
static void s_smoke_off()
{ /* OFF (no args): LEGACY semantics - two live parents coexist and the
   * R116 duplicate-claim boundary is honestly still there */
 setup();boot2(0,0,0,0);
 i9100_peripheral_native *c1=parent(),*c2=parent();
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 struct i9100_gpio_broker *b1=i9100_peripheral_native_gpio(c1);
 struct i9100_gpio_broker *b2=i9100_peripheral_native_gpio(c2);
 assert(b1!=b2);
 struct i9100_gpio_lease l1={},l2={};
 assert(!i9100_gpio_claim(b1,BANK_GPK3,1U,&l1));
 assert(!i9100_gpio_claim(b2,BANK_GPK3,1U,&l2)); /* OFF boundary: dup stays */
 assert(!i9100_gpio_release(&l2,I9100_GPIO_KEEP));
 assert(!i9100_gpio_release(&l1,I9100_GPIO_KEEP));
 assert(!i9100_peripheral_native_destroy(&c1)&&!c1);
 assert(!i9100_peripheral_native_destroy(&c2)&&!c2);
 printf("SMOKE off-legacy ok\n");
}
static void s_single_on()
{ /* single=1+shared=1: one authority; second create BUSY zero-alloc;
   * alias slot refused; claim works on the authority */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c1=parent();capture_common(1);
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 order_native(c1);
 struct i9100_gpio_broker *b1=i9100_peripheral_native_gpio(c1);
 struct i9100_gpio_lease l={};
 assert(!i9100_gpio_claim(b1,BANK_GPK3,1U,&l));
 unsigned a0=ad_alloc_calls;uint32_t before[4];memcpy(before,g2()+0xa0/4,16);
 i9100_peripheral_native *c2=0;
 assert(i9100_peripheral_native_create(1,&c2)==I9100_GPIO_BUSY&&!c2);
 assert(ad_alloc_calls==a0);      /* zero allocation under LIVE */
 assert(!memcmp(before,g2()+0xa0/4,16)); /* zero MMIO under LIVE */
 i9100_peripheral_native *alias=c1;
 assert(i9100_peripheral_native_create(1,&alias)==I9100_GPIO_ARGUMENT);
 assert(alias==c1);               /* registered owner slot untouched */
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 assert(!i9100_gpio_release(&l,I9100_GPIO_KEEP));
 assert(!i9100_peripheral_native_destroy(&c1)&&!c1);
 assert(!i9100_peripheral_native_create(1,&c2)&&c2); /* FREE after real teardown */
 assert(!i9100_peripheral_native_destroy(&c2)&&!c2);
 printf("SCENARIO single-on ok\n");
}
static void s_single_second_busy()
{ /* labeled receipt case: second create under LIVE = BUSY, counters
   * and MMIO frozen */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c1=parent();capture_common(1);
 assert(i9100_peripheral_native_gpio(c1)!=0);
 unsigned a0=ad_alloc_calls,t0=ad_try_calls,u0=ad_unlock_calls;
 i9100_peripheral_native *c2=(i9100_peripheral_native *)0;
 assert(i9100_peripheral_native_create(1,&c2)==I9100_GPIO_BUSY);
 assert(ad_alloc_calls==a0&&ad_try_calls==t0&&ad_unlock_calls==u0&&!c2);
 printf("SCENARIO single-second-busy ok\n");
}
static void s_single_same_broker()
{ /* same-parent duplicate claim still the REAL -202 */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 struct i9100_gpio_broker *b=i9100_peripheral_native_gpio(c);
 struct i9100_gpio_lease l1={},l2={};
 assert(!i9100_gpio_claim(b,BANK_GPK3,1U,&l1));
 assert(i9100_gpio_claim(b,BANK_GPK3,1U,&l2)==I9100_GPIO_BUSY);
 assert(!i9100_gpio_release(&l1,I9100_GPIO_KEEP));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO single-same-broker ok\n");
}
static void s_single_invalid()
{ /* i9100gpio2single=5: permanent FAILED, recorded failure, zero alloc */
 setup();boot2(1,1,1,5);
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)==I9100_GPIO_ARGUMENT&&!c);
 assert(ad_alloc_calls==0);
 assert(i9100_peripheral_native_create(1,&c)==I9100_GPIO_ARGUMENT&&!c);
 assert(ad_alloc_calls==0);
 printf("SCENARIO single-invalid ok\n");
}
static void s_single_needs_shared_missing()
{ /* single=1 without i9100gpio2shared: strict FAILED, no fallback */
 setup();boot2(0,0,1,1);
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)==I9100_GPIO_ARGUMENT&&!c);
 assert(i9100_peripheral_native_create(1,&c)==I9100_GPIO_ARGUMENT);
 printf("SCENARIO single-needs-shared-missing ok\n");
}
static void s_single_needs_shared_zero()
{ /* single=1 + shared=0: gate pinned LEGACY_OFF -> FAILED */
 setup();boot2(1,0,1,1);
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)==I9100_GPIO_ARGUMENT&&!c);
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 printf("SCENARIO single-needs-shared-zero ok\n");
}
static void s_single_after_legacy()
{ /* single missing + shared=1: LEGACY latched - multiple parents stay
   * legal; then the boot arg is REALLY mutated and re-parsed: ON-after-
   * OFF must be permanently rejected with the out slot untouched */
 setup();boot2(1,1,0,0);
 i9100_peripheral_native *c1=parent();capture_common(0);
 i9100_peripheral_native *c2=parent();
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 struct i9100_gpio_broker *b1=i9100_peripheral_native_gpio(c1);
 struct i9100_gpio_broker *b2=i9100_peripheral_native_gpio(c2);
 struct i9100_gpio_lease l1={},l2={};
 assert(!i9100_gpio_claim(b1,BANK_GPK3,1U,&l1));
 assert(!i9100_gpio_claim(b2,BANK_GPK3,1U,&l2)); /* ON but multi: boundary */
 assert(!i9100_gpio_release(&l2,I9100_GPIO_KEEP));
 assert(!i9100_gpio_release(&l1,I9100_GPIO_KEEP));
 ad_bootarg_single_present=true;ad_bootarg_single_value=1; /* flag arrives late */
 i9100_peripheral_native *c3=0;
 assert(i9100_peripheral_native_create(1,&c3)==I9100_GPIO_ARGUMENT&&!c3);
 assert(i9100_peripheral_native_create(1,&c3)==I9100_GPIO_ARGUMENT); /* sticky */
 assert(!i9100_peripheral_native_destroy(&c1)&&!c1);
 assert(!i9100_peripheral_native_destroy(&c2)&&!c2);
 printf("SCENARIO single-after-legacy ok\n");
}
static void s_create0_no_decide()
{ /* create(0): no decision, zero alloc, then the real decision still
   * available to the first create(1) */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=(i9100_peripheral_native *)0;
 assert(i9100_peripheral_native_create(0,&c)==I9100_GPIO_DISABLED&&!c);
 assert(ad_alloc_calls==0);
 assert(i9100_peripheral_native_create(1,&c)==0&&c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO create0-no-decide ok\n");
}
static void s_allocfail_rollback()
{ /* failure at each parent-construction stage: dispose unwinds, the
   * reservation returns FREE and a retry succeeds - per stage */
 setup();boot2(1,1,1,1);
 for(unsigned k=1;k<=34;k++){
  setup();boot2(1,1,1,1);
  /* ctx allocation position k; the gate lock (kernel-lifetime) is
   * allocated by the first iteration's decide, so only k==1 has its
   * call numbers shifted by that one earlier alloc */
  ad_fail_alloc=(k==1)?k+1:k;
  i9100_peripheral_native *c=0;
  int e=i9100_peripheral_native_create(1,&c);
  assert(e&&!c);
  assert(ad_active_allocations==(k==1?1U:0U)); /* leaked gate only */
  ad_fail_alloc=0;
  assert(i9100_peripheral_native_create(1,&c)==0&&c); /* retry wins */
  assert(!i9100_peripheral_native_destroy(&c)&&!c);
 }
 printf("SCENARIO allocfail-rollback ok\n");
}
static void s_gate_alloc_fail()
{ /* the gate lock alloc itself (alloc call 1, inside decide) fails:
   * single decision FAILED permanently, never a half-armed fallback */
 setup();boot2(1,1,1,1);
 ad_fail_alloc=1;
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)!=0&&!c);
 assert(ad_active_allocations==0);
 ad_fail_alloc=0;
 assert(i9100_peripheral_native_create(1,&c)!=0&&!c); /* FAILED sticks */
 printf("SCENARIO gate-alloc-fail ok\n");
}
static int reentry_rc;
static i9100_peripheral_native *reentry_out;
static void create_hook(void *)
{reentry_rc=i9100_peripheral_native_create(1,&reentry_out);}
static void s_create_reentry()
{ /* reentrant create inside the first context-lock callback sees
   * CREATING -> BUSY; outer constructor completes */
 setup();boot2(1,1,1,1);
 reentry_rc=99;reentry_out=0;
 ad_alloc_calls=0;ad_alloc_hook=create_hook;
 /* hook fires at EVERY IOLockAlloc: call1=gate inside decide, call2=
  * context gpio_lock inside CREATING - both must reject */
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)==0&&c);
 assert(reentry_rc!=0&&!reentry_out); /* DECIDING or CREATING -> rejected */
 ad_alloc_hook=0;
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO create-reentry ok\n");
}
static void s_destroy_reentry()
{ /* free callback inside dispose reenters create: RETIRING -> BUSY
   * until the outer teardown finished; then create succeeds */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 reentry_rc=99;reentry_out=0;
 ad_free_hook=create_hook;
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 assert(reentry_rc!=0&&!reentry_out); /* RETIRING rejected mid-dispose */
 ad_free_hook=0;
 assert(i9100_peripheral_native_create(1,&c)==0&&c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO destroy-reentry ok\n");
}
static void s_destroy_held_lease()
{ /* live broker lease blocks destroy; authority restored to LIVE and
   * owner preserved - no silent retire */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 struct i9100_gpio_broker *b=i9100_peripheral_native_gpio(c);
 struct i9100_gpio_lease l={};
 assert(!i9100_gpio_claim(b,BANK_GPK3,1U,&l));
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY&&c);
 i9100_peripheral_native *other=0;
 assert(i9100_peripheral_native_create(1,&other)==I9100_GPIO_BUSY&&!other);
 assert(!i9100_gpio_release(&l,I9100_GPIO_KEEP));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 assert(i9100_peripheral_native_create(1,&other)==0&&other);
 assert(!i9100_peripheral_native_destroy(&other)&&!other);
 printf("SCENARIO destroy-held-lease ok\n");
}
static void s_destroy_hold()
{ /* a live parent hold (children) blocks destroy the same way */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 struct i9100_native_parent_hold h={};
 assert(!i9100_peripheral_native_hold_get(c,&h)&&h.owned);
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY&&c);
 i9100_peripheral_native *other=0;
 assert(i9100_peripheral_native_create(1,&other)==I9100_GPIO_BUSY&&!other);
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO destroy-hold ok\n");
}
static void s_create_after_destroy()
{ /* FREE only after the real teardown completes */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 i9100_peripheral_native *d=0;
 assert(i9100_peripheral_native_create(1,&d)==0&&d&&d!=c);
 assert(!i9100_peripheral_native_destroy(&d)&&!d);
 printf("SCENARIO create-after-destroy ok\n");
}
static void s_irqoff_create()
{ /* IRQ-off: rejected before the decision AND before any alloc */
 setup();boot2(1,1,1,1);
 ad_irq_enabled=false;
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)==I9100_GPIO_ARGUMENT&&!c);
 assert(ad_alloc_calls==0);       /* never even decided */
 ad_irq_enabled=true;
 assert(i9100_peripheral_native_create(1,&c)==0&&c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO irqoff-create ok\n");
}
static void s_isr_create()
{ /* ISR: the strict path rejects - prepare's own ISR check keeps the
   * decision undecided (BUSY, state back to NEW), zero alloc */
 setup();boot2(1,1,1,1);
 ad_in_irq=true;
 i9100_peripheral_native *c=0;
 int e=i9100_peripheral_native_create(1,&c);
 assert(e&&!c&&ad_alloc_calls==0);
 ad_in_irq=false;
 assert(i9100_peripheral_native_create(1,&c)==0&&c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO isr-create ok\n");
}
static void s_gpk2_reserved()
{ /* GPK2 stays fully reserved under the authority */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 struct i9100_gpio_broker *b=i9100_peripheral_native_gpio(c);
 struct i9100_gpio_lease l={};
 assert(i9100_gpio_claim(b,BANK_GPK2,1U,&l)==I9100_GPIO_RESERVED);
 assert(i9100_gpio_claim(b,BANK_GPK2,0x7fU,&l)==I9100_GPIO_RESERVED);
 assert(i9100_gpio_claim(b,BANK_GPK3,1U,&l)==0);
 assert(!i9100_gpio_release(&l,I9100_GPIO_KEEP));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO gpk2-reserved ok\n");
}
static void s_destroy_not_owner()
{ /* destroying a pointer that is not the registered owner: BUSY, the
   * authority stays LIVE and the real owner is untouched */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 i9100_peripheral_native *fake=(i9100_peripheral_native *)(uintptr_t)0xdead000;
 assert(i9100_peripheral_native_destroy(&fake)==I9100_GPIO_BUSY);
 assert(fake==(i9100_peripheral_native *)(uintptr_t)0xdead000);
 i9100_peripheral_native *other=0;
 assert(i9100_peripheral_native_create(1,&other)==I9100_GPIO_BUSY&&!other);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO destroy-not-owner ok\n");
}
static void s_off_multi_lifecycle()
{ /* explicit single=0 + shared=0: two parents, full lifecycle */
 setup();boot2(1,0,1,0);
 i9100_peripheral_native *c1=parent(),*c2=parent();
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 assert(!broker_rmw(c1)&&!broker_rmw(c2));
 assert(!i9100_peripheral_native_destroy(&c1)&&!c1);
 assert(!i9100_peripheral_native_destroy(&c2)&&!c2);
 printf("SCENARIO off-multi-lifecycle ok\n");
}
static void s_out_span()
{ /* create(result) is qualified BEFORE its first dereference: real
   * alignment, exclusive end, no control-cell alias, no overlap with
   * the registered parent's full span; a non-empty valid slot is
   * refused on EVERY branch without being overwritten */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 char buf[16];memset(buf,0xAA,sizeof(buf));
 i9100_peripheral_native **mis=(i9100_peripheral_native **)(buf+1);
 assert(i9100_peripheral_native_create(1,mis)==I9100_GPIO_ARGUMENT);
 assert(buf[1]==(char)0xAA&&buf[8]==(char)0xAA); /* never touched */
 assert(i9100_peripheral_native_create(1,
        (i9100_peripheral_native **)(~(uintptr_t)3))==I9100_GPIO_ARGUMENT);
 /* inside the registered parent's full sizeof span - interior + tail */
 assert(i9100_peripheral_native_create(1,&c->buses[0].context)==
        I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_create(1,(i9100_peripheral_native **)
        ((char *)c+sizeof(*c)-4))==I9100_GPIO_ARGUMENT);
 /* control-cell alias: the real authority cells */
 assert(i9100_peripheral_native_create(1,(i9100_peripheral_native **)
        &single_owner)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_create(1,(i9100_peripheral_native **)
        &single_op)==I9100_GPIO_ARGUMENT);
 /* non-empty valid slot: refused on disabled / IRQ-off / ISR / LIVE
  * branches alike, the live owner entry never clobbered */
 i9100_peripheral_native *keep=c;
 assert(i9100_peripheral_native_create(0,&keep)==I9100_GPIO_ARGUMENT&&keep==c);
 ad_irq_enabled=false;
 assert(i9100_peripheral_native_create(1,&keep)==I9100_GPIO_ARGUMENT&&keep==c);
 ad_irq_enabled=true;
 ad_in_irq=true;
 assert(i9100_peripheral_native_create(1,&keep)==I9100_GPIO_ARGUMENT&&keep==c);
 ad_in_irq=false;
 assert(i9100_peripheral_native_create(1,&keep)==I9100_GPIO_ARGUMENT&&keep==c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO out-span ok\n");
}
static void s_destroy_span()
{ /* destroy(owner) shares the qualification: a slot inside the object
   * it names can never reach dispose - *owner=0 can never write into
   * freed memory; misaligned/wrapping/control-alias slots rejected
   * before deref; holds under OFF legacy too */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 char buf[16];memset(buf,0xAA,sizeof(buf));
 i9100_peripheral_native **mis=(i9100_peripheral_native **)(buf+1);
 assert(i9100_peripheral_native_destroy(mis)==I9100_GPIO_ARGUMENT);
 assert(buf[1]==(char)0xAA);
 assert(i9100_peripheral_native_destroy(
        (i9100_peripheral_native **)(~(uintptr_t)3))==I9100_GPIO_ARGUMENT);
 /* the heap-UAF counterexamples: owner slots inside the live parent */
 assert(i9100_peripheral_native_destroy(&c->buses[0].context)==
        I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_destroy(&c->uart.context)==
        I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_destroy((i9100_peripheral_native **)
        ((char *)c+sizeof(*c)-4))==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_destroy((i9100_peripheral_native **)
        &single_owner)==I9100_GPIO_ARGUMENT);
 /* the real owner still works end-to-end */
 struct i9100_gpio_broker *b=i9100_peripheral_native_gpio(c);
 struct i9100_gpio_lease l={};
 assert(!i9100_gpio_claim(b,BANK_GPK3,1U,&l));
 assert(!i9100_gpio_release(&l,I9100_GPIO_KEEP));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 /* same rule under LEGACY (shared=1 latched ON, single absent - the
   * kernel-lifetime shared gate keeps its earlier ON across setup) */
 setup();reset_single();boot2(1,1,0,0);
 i9100_peripheral_native *d=parent();
 assert(i9100_peripheral_native_destroy(&d->buses[0].context)==
        I9100_GPIO_ARGUMENT);
 assert(!i9100_peripheral_native_destroy(&d)&&!d);
 printf("SCENARIO destroy-span ok\n");
}
static void s_latch_drift()
{ /* the latched configuration is re-parsed on every valid create:
   * OFF-after-ON, ON-after-OFF, invalid value and a changed required
   * shared flag are all permanent FAILED - no fallback, no owner or
   * caller-out touch */
 setup();boot2(1,1,1,1);                 /* OFF-after-ON */
 i9100_peripheral_native *c=parent();capture_common(1);
 ad_bootarg_single_value=0;
 i9100_peripheral_native *o=0;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT&&!o);
 ad_bootarg_single_present=false;         /* vanished flag: still FAILED */
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT);
 struct i9100_gpio_broker *b=i9100_peripheral_native_gpio(c); /* live owner works */
 struct i9100_gpio_lease l={};
 assert(!i9100_gpio_claim(b,BANK_GPK3,1U,&l));
 assert(!i9100_gpio_release(&l,I9100_GPIO_KEEP));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 setup();reset_single();boot2(1,1,1,0);  /* ON-after-OFF */
 i9100_peripheral_native *d=parent();
 ad_bootarg_single_value=1;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT);
 assert(!i9100_peripheral_native_destroy(&d)&&!d);
 setup();reset_single();boot2(1,1,1,1);  /* invalid value + shared drift */
 i9100_peripheral_native *e=parent();capture_common(1);
 ad_bootarg_single_value=5;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT);
 ad_bootarg_single_value=1;ad_bootarg_shared_value=0; /* FAILED sticks */
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT);
 assert(!i9100_peripheral_native_destroy(&e)&&!e);
 setup();reset_single();boot2(1,1,1,1);  /* required-shared change only */
 i9100_peripheral_native *f=parent();capture_common(1);
 ad_bootarg_shared_value=0;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT);
 assert(!i9100_peripheral_native_destroy(&f)&&!f);
 printf("SCENARIO latch-drift ok\n");
}
static void s_failed_teardown()
{ /* F11: a drifted flag records FAILED, but the acquired authority
   * lifecycle must still complete - the registered owner's destroy
   * runs the REAL atomic RETIRING->dispose->revoke->FREE, never the
   * legacy branch; the caller slot is cleared and every authority
   * cell proves clean before any reset */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 ad_bootarg_single_value=0;                 /* OFF-after-ON drift */
 i9100_peripheral_native *o=0;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT&&!o);
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 /* the REAL teardown completed: owner revoked, nothing constructing,
   * reservation FREE, only the kernel-lifetime gate lock remains */
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(!__sync_fetch_and_add(&single_build,0));
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 assert(ad_active_allocations==1);          /* leaked gate lock only */
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT);
 printf("SCENARIO failed-teardown ok\n");
}
static i9100_peripheral_native *nested_owner;
static int nested_destroy_rc;
static unsigned nested_calls;
static void nested_destroy_hook(void *)
{ /* independent owner slot reentering destroy inside the real dispose
   * free callback: RETIRING must still reject - the error record did
   * not demote the lifecycle, and the nested call fires zero extra
   * teardown callbacks before returning BUSY */
 if(__sync_fetch_and_add(&nested_calls,1))return;
 nested_destroy_rc=i9100_peripheral_native_destroy(&nested_owner);
}
static void s_failed_nested_destroy()
{ /* F11 probe 2: same drift, then a SECOND destroy of the registered
   * owner from inside the free callback sees BUSY (was a double-free
   * under ASan); the outer teardown completes exactly once */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 ad_bootarg_single_value=0;
 i9100_peripheral_native *o=0;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT);
 nested_owner=c;nested_destroy_rc=99;nested_calls=0;
 i9100_peripheral_native *orig=c;
 ad_free_hook=nested_destroy_hook;
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 assert(nested_destroy_rc==I9100_GPIO_BUSY); /* RETIRING held */
 assert(nested_owner==orig);                 /* slot never touched */
 ad_free_hook=0;
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(!__sync_fetch_and_add(&single_build,0));
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 printf("SCENARIO failed-nested-destroy ok\n");
}
static void s_failed_lease_hold()
{ /* after the error record a raw lease / parent hold still blocks
   * destroy and keeps the authority LIVE; after the real debts are
   * released the legal destroy completes the full atomic teardown */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 ad_bootarg_single_value=0;
 i9100_peripheral_native *o=0;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT);
 struct i9100_gpio_broker *b=i9100_peripheral_native_gpio(c);
 struct i9100_gpio_lease l={};
 assert(!i9100_gpio_claim(b,BANK_GPK3,1U,&l));
 struct i9100_native_parent_hold h={};
 assert(!i9100_peripheral_native_hold_get(c,&h)&&h.owned);
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY&&c);
 assert(__sync_fetch_and_add(&single_owner,0)==c);       /* still LIVE */
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_LIVE);
 assert(!i9100_gpio_release(&l,I9100_GPIO_KEEP));
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY&&c);
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 printf("SCENARIO failed-lease-hold ok\n");
}
/* ---- TSan cases (real second threads, same process; deterministic
 * barrier handshakes through the real allocator/free callbacks - no
 * sleeps, no spinners) ---- */
static std::mutex tsan_mu;static std::condition_variable tsan_cv;
static unsigned tsan_phase;
static int tsan_loser_rc;static i9100_peripheral_native *tsan_loser_out;
static void winner_malloc_hook(void *)
{ /* inside the winner's context IOMalloc: CREATING is already held -
   * hold the winner here until the loser's whole attempt completed */
 std::unique_lock<std::mutex> g(tsan_mu);
 tsan_phase=1;tsan_cv.notify_all();
 tsan_cv.wait(g,[]{return tsan_phase==2;});
}
static void loser_create()
{std::unique_lock<std::mutex> g(tsan_mu);
 tsan_cv.wait(g,[]{return tsan_phase==1;});
 i9100_peripheral_native *o=0;
 tsan_loser_rc=i9100_peripheral_native_create(1,&o);
 tsan_loser_out=o;
 tsan_phase=2;tsan_cv.notify_all();
}
static void tsan_two_constructors()
{ /* the winner stays CREATING inside its real IOMalloc until the
   * loser's attempt returned - serial win->destroy->win cannot pass */
 setup();boot2(1,1,1,1);
 tsan_phase=0;tsan_loser_rc=99;tsan_loser_out=(i9100_peripheral_native *)1;
 ad_malloc_hook=winner_malloc_hook;
 i9100_peripheral_native *w=0;
 std::thread l(loser_create);
 int wrc=i9100_peripheral_native_create(1,&w);
 l.join();ad_malloc_hook=0;
 assert(wrc==0&&w);
 assert(tsan_loser_rc==I9100_GPIO_BUSY&&!tsan_loser_out);
 assert(!i9100_peripheral_native_destroy(&w)&&!w);
 printf("TSAN two-constructors ok\n");
}
static i9100_peripheral_native *tsan_shared;
static unsigned tsan_free_seen;
static void retiring_free_hook(void *)
{ /* inside the REAL dispose teardown: RETIRING held, owner still
   * registered - hold here until the cross-thread create attempt was
   * rejected, then let the teardown finish and publish FREE */
 if(__sync_fetch_and_add(&tsan_free_seen,1))return;
 std::unique_lock<std::mutex> g(tsan_mu);
 tsan_phase=1;tsan_cv.notify_all();
 tsan_cv.wait(g,[]{return tsan_phase==2;});
}
static void create_while_retiring()
{std::unique_lock<std::mutex> g(tsan_mu);
 tsan_cv.wait(g,[]{return tsan_phase==1;});
 i9100_peripheral_native *o=0;
 tsan_loser_rc=i9100_peripheral_native_create(1,&o);
 tsan_loser_out=o;
 tsan_phase=2;tsan_cv.notify_all();
}
static void tsan_retire_vs_create()
{ /* the retiring thread stays inside the actual dispose callback until
   * the other create's attempt is rejected; only after release may a
   * later create succeed */
 setup();boot2(1,1,1,1);
 tsan_phase=0;tsan_free_seen=0;
 tsan_loser_rc=99;tsan_loser_out=(i9100_peripheral_native *)1;
 tsan_shared=0;
 assert(i9100_peripheral_native_create(1,&tsan_shared)==0&&tsan_shared);
 ad_free_hook=retiring_free_hook;
 std::thread c(create_while_retiring);
 assert(!i9100_peripheral_native_destroy(&tsan_shared)&&!tsan_shared);
 c.join();ad_free_hook=0;
 assert(tsan_loser_rc==I9100_GPIO_BUSY&&!tsan_loser_out);
 i9100_peripheral_native *d=0;
 assert(i9100_peripheral_native_create(1,&d)==0&&d);
 assert(!i9100_peripheral_native_destroy(&d)&&!d);
 printf("TSAN retire-vs-create ok\n");
}
static const struct {const char *name;void (*fn)(void);} CASES[]={
 {"smoke-off",s_smoke_off},{"single-on",s_single_on},
 {"single-second-busy",s_single_second_busy},
 {"single-same-broker",s_single_same_broker},
 {"single-invalid",s_single_invalid},
 {"needs-shared-missing",s_single_needs_shared_missing},
 {"needs-shared-zero",s_single_needs_shared_zero},
 {"single-after-legacy",s_single_after_legacy},
 {"create0-no-decide",s_create0_no_decide},
 {"allocfail-rollback",s_allocfail_rollback},
 {"gate-alloc-fail",s_gate_alloc_fail},
 {"create-reentry",s_create_reentry},
 {"destroy-reentry",s_destroy_reentry},
 {"destroy-held-lease",s_destroy_held_lease},
 {"destroy-hold",s_destroy_hold},
 {"create-after-destroy",s_create_after_destroy},
 {"irqoff-create",s_irqoff_create},{"isr-create",s_isr_create},
 {"gpk2-reserved",s_gpk2_reserved},
 {"destroy-not-owner",s_destroy_not_owner},
 {"off-multi-lifecycle",s_off_multi_lifecycle},
 {"out-span",s_out_span},{"destroy-span",s_destroy_span},
 {"latch-drift",s_latch_drift},
 {"failed-teardown",s_failed_teardown},
 {"failed-nested-destroy",s_failed_nested_destroy},
 {"failed-lease-hold",s_failed_lease_hold},
 {"tsan-two-constructors",tsan_two_constructors},
 {"tsan-retire-vs-create",tsan_retire_vs_create}
};
int main(int argc,char **argv)
{
 if(argc<2){fprintf(stderr,"need case\n");return 2;}
 for(unsigned n=0;n<sizeof(CASES)/sizeof(CASES[0]);n++)
  if(!strcmp(argv[1],CASES[n].name)){CASES[n].fn();return 0;}
 fprintf(stderr,"unknown case %s\n",argv[1]);return 2;
}
