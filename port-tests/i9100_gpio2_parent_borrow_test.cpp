/* SPDX-License-Identifier: BSD-2-Clause
 * i9100_gpio2_parent_borrow model test: the REAL triple-patched
 * i9100_peripheral_native.cpp (production + R115 paired patch + R119
 * single-owner patch + R121 parent-borrow patch, staged/hash-bound by
 * the checker under the round's own staged/ dir, path injected via the
 * generated stage config header), linked against the REAL
 * i9100_gpio2_shared.cpp, real broker/board C sources and a
 * real-atomic IOKit facade. Every scenario runs as its own real
 * process because both boot decisions are one-shot per boot. The
 * safe-borrow contract proven here is an adapter CONTRACT proof only -
 * the borrow provider is not yet bootstrapped/self-registered,
 * production opt-in coverage stays UNKNOWN and OFF keeps the R115
 * multiple-parent semantics verbatim. */
#include "i9100_gpio2_parent_borrow_model.h"
#include "i9100_gpio2_shared.h"
#include "i9100_gpio_broker.h"
#include <thread>
#include <mutex>
#include <condition_variable>
#include <stdio.h>
#include <vector>
#include <algorithm>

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
 ad_alloc_hook=ad_try_hook=ad_unlock_hook=ad_sync_hook=ad_free_hook=0;
 ad_alloc_arg=ad_try_arg=ad_unlock_arg=ad_sync_arg=ad_free_arg=0;
 ad_malloc_hook=0;ad_malloc_arg=0;
 ad_cas_observe_target=0;ad_cas_observe_hook=0;
 ad_try_log.clear();ad_unlock_log.clear();ad_alloc_log.clear();ad_seq.clear();
 ad_irq_enabled=true;ad_in_irq=false;common_lock=0;
 ad_memory[0x11000000U].resize(1024);
}
static void boot2(int shp,unsigned shv,int sgp,unsigned sgv)
{ad_bootarg_shared_present=shp!=0;ad_bootarg_shared_value=shv;
 ad_bootarg_single_present=sgp!=0;ad_bootarg_single_value=sgv;}
static i9100_peripheral_native *parent()
{i9100_peripheral_native *c=0;assert(!i9100_peripheral_native_create(1,&c)&&c);return c;}
static void capture_common(int single_args)
{assert(!ad_alloc_log.empty());
 common_lock=(IOLock *)(single_args?ad_alloc_log.front():ad_alloc_log.back());}
/* ---- scenarios ---- */
static void s_smoke_off()
{ /* OFF/LEGACY: no authority exists at all - borrow is OWNER even
   * with a live legacy parent; output untouched */
 setup();boot2(0,0,0,0);
 i9100_peripheral_native *c=parent();
 struct i9100_native_parent_hold h={};
 assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_OWNER);
 assert(!h.context&&!h.self&&!h.owned);       /* output bytes preserved */
 assert(i9100_peripheral_parent_release(&h)==I9100_GPIO_ARGUMENT); /* nothing to return */
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SMOKE off-owner ok\n");
}
static void s_borrow_children()
{ /* the real path end to end: two borrows become real children debt;
   * both views share the single authority broker; same-pin dedup is
   * -202; RESTORE preserves the peer's real nonzero pin fields;
   * debts hold destroy; the root teardown revokes cleanly */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 struct i9100_native_parent_hold h1={},h2={};
 assert(!i9100_peripheral_parent_borrow(&h1)&&h1.owned&&h1.context==c);
 assert(__sync_fetch_and_add(&c->children,0)==1);
 assert(!i9100_peripheral_parent_borrow(&h2)&&h2.owned&&h2.context==c);
 assert(__sync_fetch_and_add(&c->children,0)==2);
 struct i9100_gpio_view v1={},v2={};
 assert(!i9100_gpio_view_native_export(&h1,&v1));
 assert(!i9100_gpio_view_native_export(&h2,&v2));
 assert(v1.broker==v2.broker);               /* one authority broker */
 struct i9100_gpio_lease l1={},l2={};
 assert(!i9100_gpio_claim((i9100_gpio_broker *)v1.broker,BANK_GPK3,1U,&l1));
 assert(i9100_gpio_claim((i9100_gpio_broker *)v2.broker,BANK_GPK3,1U,&l2)==I9100_GPIO_BUSY);
 assert(!i9100_gpio_claim((i9100_gpio_broker *)v2.broker,BANK_GPK3,2U,&l2));
 /* real nonzero fields on both pins (R120 seed: RESTORE must not
  * clobber the peer) */
 assert(!i9100_gpio_function(&l1,0,2U));
 assert(!i9100_gpio_pull(&l1,0,3U));
 assert(!i9100_gpio_drive(&l1,0,2U));
 assert(!i9100_gpio_function(&l2,1,1U));
 assert(!i9100_gpio_pull(&l2,1,3U));
 assert(!i9100_gpio_drive(&l2,1,3U));
 assert(!i9100_gpio_release(&l1,I9100_GPIO_RESTORE));
 uint32_t con=g2()[0xa0/4],pud=g2()[(0xa0+8)/4],drv=g2()[(0xa0+12)/4];
 assert((con&0xF0U)==0x10U);                  /* pin1 nibble kept */
 assert(!(con&0x0FU));                        /* pin0 restored */
 assert((pud&0x0CU)==0x0CU&&!(pud&0x03U));
 assert((drv&0x0CU)==0x0CU&&!(drv&0x03U));
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY&&c);
 assert(!i9100_peripheral_parent_release(&h1));
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 assert(!i9100_gpio_release(&l2,I9100_GPIO_KEEP));
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 assert(!i9100_peripheral_parent_release(&h2));
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 printf("SCENARIO borrow-children ok\n");
}
static void s_borrow_out_qualify()
{ /* every unqualified output slot is refused BEFORE any reservation,
   * allocation, MMIO or boot re-parse, with slot bytes preserved */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 unsigned a0=ad_alloc_calls,p0=ad_parse_calls,b0=ad_barriers;
 assert(i9100_peripheral_parent_borrow(0)==I9100_GPIO_ARGUMENT);
 union {struct i9100_native_parent_hold h;unsigned char b[sizeof(struct i9100_native_parent_hold)+8];} u;
 memset(u.b,0xAA,sizeof u);unsigned char usnap[sizeof u];memcpy(usnap,u.b,sizeof u);
 struct i9100_native_parent_hold *mis=(struct i9100_native_parent_hold *)(u.b+1);
 assert(i9100_peripheral_parent_borrow(mis)==I9100_GPIO_ARGUMENT);
 assert(!memcmp(usnap,u.b,sizeof u));          /* slot bytes preserved */
 struct i9100_native_parent_hold *wr=(struct i9100_native_parent_hold *)(uintptr_t)(~(uintptr_t)0-sizeof(*wr)+1);
 assert(i9100_peripheral_parent_borrow(wr)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_parent_borrow((struct i9100_native_parent_hold *)&single_op)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_parent_borrow((struct i9100_native_parent_hold *)&single_state)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_parent_borrow((struct i9100_native_parent_hold *)c)==I9100_GPIO_ARGUMENT); /* inside parent domain */
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_LIVE);       /* cells untouched */
 assert((uintptr_t)__sync_fetch_and_add(&single_owner,0)==(uintptr_t)c);
 struct i9100_native_parent_hold h={};
 h.context=c;
 assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_ARGUMENT&&h.context==c);
 h.context=0;h.self=7;
 assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_ARGUMENT&&h.self==7);
 h.self=0;h.owned=1;
 assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_ARGUMENT&&h.owned==1);
 h.owned=0;
 assert(ad_alloc_calls==a0&&ad_parse_calls==p0&&ad_barriers==b0);
 assert(!__sync_fetch_and_add(&c->children,0));
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_LIVE);
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 printf("SCENARIO borrow-out-qualify ok\n");
}
static void s_release_qualify()
{ /* release pre-qualifies: copies, misalignment, double returns and
   * IRQ-off are never a successful drop; the owned debt survives
   * every rejection */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 struct i9100_native_parent_hold h={};
 assert(!i9100_peripheral_parent_borrow(&h));
 assert(i9100_peripheral_parent_release(0)==I9100_GPIO_ARGUMENT);
 unsigned char buf[sizeof h+8];memcpy(buf+1,&h,sizeof h);
 struct i9100_native_parent_hold *mis=(struct i9100_native_parent_hold *)(buf+1);
 assert(i9100_peripheral_parent_release(mis)==I9100_GPIO_ARGUMENT);
 assert(h.owned==1&&__sync_fetch_and_add(&c->children,0)==1);
 struct i9100_native_parent_hold cp=h;       /* copy: self names h */
 assert(i9100_peripheral_parent_release(&cp)==I9100_GPIO_ARGUMENT);
 assert(h.owned==1&&__sync_fetch_and_add(&c->children,0)==1);
 ad_irq_enabled=false;
 assert(i9100_peripheral_parent_release(&h)==I9100_GPIO_ARGUMENT);
 ad_irq_enabled=true;
 assert(h.owned==1&&__sync_fetch_and_add(&c->children,0)==1);
 ad_in_irq=true;
 assert(i9100_peripheral_parent_release(&h)==I9100_GPIO_ARGUMENT);
 ad_in_irq=false;
 assert(!i9100_peripheral_parent_release(&h)&&!h.owned);
 assert(!__sync_fetch_and_add(&c->children,0));
 assert(i9100_peripheral_parent_release(&h)==I9100_GPIO_ARGUMENT); /* double */
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO release-qualify ok\n");
}
static void s_borrow_window_busy()
{ /* STATE-precondition test only (R122 F13): pinning the real
   * authority cell BORROWING proves the loser's zero-callback BUSY
   * decision paths, but it is NOT a winner-interleave proof - the
   * actual borrow() winner pausing inside its own CAS is proven by
   * borrow-window-real / tsan-borrow-window-real below. */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 assert(__sync_bool_compare_and_swap(&single_op,I9100_GSOP_LIVE,I9100_GSOP_BORROWING));
 unsigned a0=ad_alloc_calls;
 i9100_peripheral_native *o=0;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_BUSY&&!o);
 i9100_peripheral_native *d=c;
 assert(i9100_peripheral_native_destroy(&d)==I9100_GPIO_BUSY&&d==c);
 unsigned a1=ad_alloc_calls,p1=ad_parse_calls,b1=ad_barriers;
 struct i9100_native_parent_hold h={};
 assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_BUSY);
 assert(!h.context&&!h.self&&!h.owned);      /* zero output touch */
 /* the rejected borrow itself: zero alloc, zero MMIO, zero boot parse */
 assert(ad_alloc_calls==a1&&ad_parse_calls==p1&&ad_barriers==b1);
 (void)a1;assert(a0<=a1);                   /* create's own decide parse is legal */
 assert(__sync_bool_compare_and_swap(&single_op,I9100_GSOP_BORROWING,I9100_GSOP_LIVE));
 assert(!i9100_peripheral_parent_borrow(&h)&&h.owned);   /* real winner */
 assert(__sync_fetch_and_add(&c->children,0)==1);        /* real debt */
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 assert(!i9100_peripheral_parent_release(&h));
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 printf("SCENARIO borrow-window-busy ok\n");
}
/* F13 REAL winner interleave: the winner thread runs the actual
 * i9100_peripheral_parent_borrow; the facade's host-only atomic
 * observer pauses it inside the REAL function immediately after its
 * successful LIVE->BORROWING CAS (the real write is already visible
 * when the hook fires). While the winner truly holds the window a
 * live second thread's destroy/create/borrow are all the same
 * zero-callback BUSY with zero new debt; after the winner resumes,
 * hold_get publishes the real children debt before the op returns to
 * LIVE. Deterministic condvar handshake - no sleeps, no spinners. */
static std::mutex wmu;static std::condition_variable wcv;
static unsigned wphase;static int wrc;
static struct i9100_native_parent_hold whold;
static void observe_winner_cas(uintptr_t oldv,uintptr_t newv)
{if(oldv!=I9100_GSOP_LIVE||newv!=I9100_GSOP_BORROWING)return;
 std::unique_lock<std::mutex> g(wmu);
 wphase=1;wcv.notify_all();
 wcv.wait(g,[]{return wphase==2;});}
static void real_winner(){wrc=i9100_peripheral_parent_borrow(&whold);}
static void borrow_window_real_impl()
{
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 memset(&whold,0,sizeof whold);wphase=0;wrc=99;
 ad_cas_observe_target=&single_op;
 ad_cas_observe_hook=observe_winner_cas;
 std::thread winner(real_winner);
 {std::unique_lock<std::mutex> g(wmu);
  wcv.wait(g,[]{return wphase==1;});}
 /* the REAL borrow winner is provably paused inside the function
  * holding BORROWING - losers see BUSY, no debt yet */
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_BORROWING);
 assert(!__sync_fetch_and_add(&c->children,0));
 unsigned a0=ad_alloc_calls,b0=ad_barriers;
 i9100_peripheral_native *d=c,*o=0;
 struct i9100_native_parent_hold loser={};
 assert(i9100_peripheral_native_destroy(&d)==I9100_GPIO_BUSY&&d==c);
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_BUSY&&!o);
 assert(i9100_peripheral_parent_borrow(&loser)==I9100_GPIO_BUSY);
 assert(!loser.context&&!loser.self&&!loser.owned);
 assert(ad_alloc_calls==a0&&ad_barriers==b0);
 {std::unique_lock<std::mutex> g(wmu);wphase=2;wcv.notify_all();}
 winner.join();
 ad_cas_observe_hook=0;ad_cas_observe_target=0;
 assert(wrc==0&&whold.owned&&whold.context==c);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_LIVE);
 assert(__sync_fetch_and_add(&c->children,0)==1);
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 assert(!i9100_peripheral_parent_release(&whold));
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(!__sync_fetch_and_add(&single_build,0));
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
}
static void s_borrow_window_real()
{borrow_window_real_impl();printf("SCENARIO borrow-window-real ok\n");}
static struct i9100_native_parent_hold reentry_h;
static int reentry_rc;
static void borrow_in_malloc(void *)
{ /* fire only inside the real CREATING window: the gate lock is
   * allocated during decide BEFORE the reservation CAS, so early
   * mallocs still observe FREE */
 if(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_CREATING)
  reentry_rc=i9100_peripheral_parent_borrow(&reentry_h);}
static void s_borrow_create_reentry()
{ /* a borrow attempted inside the real CREATING window (from inside
   * the winner's own IOMalloc) is BUSY with zero holder */
 setup();boot2(1,1,1,1);
 reentry_rc=99;memset(&reentry_h,0,sizeof reentry_h);
 ad_malloc_hook=borrow_in_malloc;
 i9100_peripheral_native *c=parent();
 ad_malloc_hook=0;
 assert(reentry_rc==I9100_GPIO_BUSY);
 unsigned char zero[sizeof reentry_h]={0};
 assert(!memcmp(zero,&reentry_h,sizeof reentry_h)); /* untouched */
 assert(!__sync_fetch_and_add(&c->children,0));
 assert(!i9100_peripheral_parent_borrow(&reentry_h));
 assert(!i9100_peripheral_parent_release(&reentry_h));
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 printf("SCENARIO borrow-create-reentry ok\n");
}
static unsigned borrow_in_free_seen;
static void borrow_in_free(void *)
{if(__sync_fetch_and_add(&borrow_in_free_seen,1))return;
 reentry_rc=i9100_peripheral_parent_borrow(&reentry_h);}
static void s_borrow_retire_reentry()
{ /* a borrow attempted while destroy's real RETIRING free-callback is
   * in flight is BUSY and never touches the owner object; after the
   * full teardown completes there is no authority to borrow */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 reentry_rc=99;borrow_in_free_seen=0;memset(&reentry_h,0,sizeof reentry_h);
 ad_free_hook=borrow_in_free;
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 ad_free_hook=0;
 assert(reentry_rc==I9100_GPIO_BUSY);
 unsigned char zero[sizeof reentry_h]={0};
 assert(!memcmp(zero,&reentry_h,sizeof reentry_h));
 assert(i9100_peripheral_parent_borrow(&reentry_h)==I9100_GPIO_OWNER);
 printf("SCENARIO borrow-retire-reentry ok\n");
}
static void s_borrow_failed_live()
{ /* F11 inheritance: a FAILED config record never demotes an
   * actually-LIVE owner - borrow still wins the real hold, destroy
   * still completes its full authority teardown */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 ad_bootarg_single_value=0;                  /* drift -> FAILED */
 i9100_peripheral_native *o=0;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT);
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 struct i9100_native_parent_hold h={};
 assert(!i9100_peripheral_parent_borrow(&h)&&h.owned);
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY);
 assert(!i9100_peripheral_parent_release(&h));
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 assert(!__sync_fetch_and_add(&single_owner,0));
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_FREE);
 printf("SCENARIO borrow-failed-live ok\n");
}
static void s_borrow_failed_initial()
{ /* a FAILED record with no authority behind it is OWNER, not a
   * fabricated parent */
 setup();boot2(1,1,1,7);                    /* illegal value = FAILED */
 i9100_peripheral_native *o=0;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_ARGUMENT);
 struct i9100_native_parent_hold h={};
 assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_OWNER);
 printf("SCENARIO borrow-failed-initial ok\n");
}
static void s_borrow_exhaust()
{ /* hold_get failure inside the window restores LIVE immediately -
   * no stuck BORROWING, no debt, no alloc, no MMIO, no re-parse */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 unsigned a0=ad_alloc_calls,p0=ad_parse_calls,b0=ad_barriers;
 __sync_lock_test_and_set(&c->children,0xffffffffU);
 struct i9100_native_parent_hold h={};
 assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_EXHAUSTED);
 assert(!h.context&&!h.self&&!h.owned);
 assert(__sync_fetch_and_add(&single_op,0)==I9100_GSOP_LIVE); /* restored */
 assert(ad_alloc_calls==a0&&ad_parse_calls==p0&&ad_barriers==b0);
 __sync_lock_test_and_set(&c->children,0);
 assert(!i9100_peripheral_parent_borrow(&h)&&h.owned);
 assert(!i9100_peripheral_parent_release(&h));
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 printf("SCENARIO borrow-exhaust ok\n");
}
static void s_borrow_irq()
{ /* IRQ-off and ISR contexts are plain ARGUMENT for both APIs */
 setup();boot2(1,1,1,1);
 i9100_peripheral_native *c=parent();capture_common(1);
 struct i9100_native_parent_hold h={};
 ad_irq_enabled=false;
 assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_ARGUMENT);
 ad_irq_enabled=true;
 assert(!i9100_peripheral_parent_borrow(&h));
 ad_irq_enabled=false;
 assert(i9100_peripheral_parent_release(&h)==I9100_GPIO_ARGUMENT);
 ad_irq_enabled=true;
 assert(!i9100_peripheral_parent_release(&h));
 ad_in_irq=true;
 assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_ARGUMENT);
 ad_in_irq=false;
 assert(i9100_peripheral_native_destroy(&c)==0&&!c);
 printf("SCENARIO borrow-irq ok\n");
}
/* ---- TSan cases (real second threads, same process; deterministic
 * barrier handshakes - no sleeps, no spinners) ---- */
static std::mutex tsan_mu;static std::condition_variable tsan_cv;
static unsigned tsan_phase;
static int tsan_loser_rc;
static struct i9100_native_parent_hold tsan_loser_hold;
static i9100_peripheral_native *tsan_shared;
static unsigned tsan_free_seen;
static void loser_ops_in_window()
{ /* while the pinned BORROWING window is held, a live second thread's
   * create, destroy and borrow are all the same zero-callback BUSY */
 std::unique_lock<std::mutex> g(tsan_mu);
 tsan_cv.wait(g,[]{return tsan_phase==1;});
 i9100_peripheral_native *o=0;
 assert(i9100_peripheral_native_create(1,&o)==I9100_GPIO_BUSY&&!o);
 i9100_peripheral_native *d=tsan_shared;
 assert(i9100_peripheral_native_destroy(&d)==I9100_GPIO_BUSY&&d==tsan_shared);
 tsan_loser_rc=i9100_peripheral_parent_borrow(&tsan_loser_hold);
 tsan_phase=2;tsan_cv.notify_all();
}
static void tsan_borrow_window()
{ /* concurrency A with a live loser thread: the test thread pins the
   * REAL BORROWING window (the same CAS the winner executes on the
   * same cell), the loser's three attempts are provably BUSY inside
   * it, then a real borrow completes the full path */
 setup();boot2(1,1,1,1);
 tsan_phase=0;tsan_loser_rc=99;tsan_shared=0;
 memset(&tsan_loser_hold,0,sizeof tsan_loser_hold);
 assert(i9100_peripheral_native_create(1,&tsan_shared)==0&&tsan_shared);
 assert(__sync_bool_compare_and_swap(&single_op,I9100_GSOP_LIVE,I9100_GSOP_BORROWING));
 std::thread l(loser_ops_in_window);
 {std::unique_lock<std::mutex> g(tsan_mu);tsan_phase=1;tsan_cv.notify_all();
  tsan_cv.wait(g,[]{return tsan_phase==2;});}
 l.join();
 assert(tsan_loser_rc==I9100_GPIO_BUSY);
 assert(!tsan_loser_hold.context&&!tsan_loser_hold.owned);
 assert(__sync_bool_compare_and_swap(&single_op,I9100_GSOP_BORROWING,I9100_GSOP_LIVE));
 assert(!i9100_peripheral_parent_borrow(&tsan_loser_hold));
 assert(!i9100_peripheral_parent_release(&tsan_loser_hold));
 assert(i9100_peripheral_native_destroy(&tsan_shared)==0&&!tsan_shared);
 printf("TSAN borrow-window ok\n");
}
static void retiring_free_hook(void *)
{ /* inside the REAL dispose teardown: RETIRING held, owner still
   * registered - hold until the cross-thread borrow was rejected */
 if(__sync_fetch_and_add(&tsan_free_seen,1))return;
 std::unique_lock<std::mutex> g(tsan_mu);
 tsan_phase=1;tsan_cv.notify_all();
 tsan_cv.wait(g,[]{return tsan_phase==2;});
}
static void borrow_while_retiring()
{std::unique_lock<std::mutex> g(tsan_mu);
 tsan_cv.wait(g,[]{return tsan_phase==1;});
 tsan_loser_rc=i9100_peripheral_parent_borrow(&tsan_loser_hold);
 tsan_phase=2;tsan_cv.notify_all();
}
static void tsan_borrow_window_real()
{borrow_window_real_impl();printf("TSAN borrow-window-real ok\n");}
static void tsan_retire_vs_borrow()
{ /* concurrency B: destroy is provably inside its real RETIRING
   * free-callback when the borrow attempt runs - BUSY, and the loser
   * never touched the owner object (hold stays zeroed); after the
   * teardown completes there is no authority */
 setup();boot2(1,1,1,1);
 tsan_phase=0;tsan_free_seen=0;tsan_loser_rc=99;tsan_shared=0;
 memset(&tsan_loser_hold,0,sizeof tsan_loser_hold);
 assert(i9100_peripheral_native_create(1,&tsan_shared)==0&&tsan_shared);
 ad_free_hook=retiring_free_hook;
 std::thread c(borrow_while_retiring);
 assert(i9100_peripheral_native_destroy(&tsan_shared)==0&&!tsan_shared);
 c.join();ad_free_hook=0;
 assert(tsan_loser_rc==I9100_GPIO_BUSY);
 unsigned char zero[sizeof tsan_loser_hold]={0};
 assert(!memcmp(zero,&tsan_loser_hold,sizeof tsan_loser_hold));
 assert(i9100_peripheral_parent_borrow(&tsan_loser_hold)==I9100_GPIO_OWNER);
 printf("TSAN retire-vs-borrow ok\n");
}
static const struct {const char *name;void (*fn)(void);} CASES[]={
 {"smoke-off-owner",s_smoke_off},
 {"borrow-children",s_borrow_children},
 {"borrow-out-qualify",s_borrow_out_qualify},
 {"release-qualify",s_release_qualify},
 {"borrow-window-busy",s_borrow_window_busy},
 {"borrow-window-real",s_borrow_window_real},
 {"borrow-create-reentry",s_borrow_create_reentry},
 {"borrow-retire-reentry",s_borrow_retire_reentry},
 {"borrow-failed-live",s_borrow_failed_live},
 {"borrow-failed-initial",s_borrow_failed_initial},
 {"borrow-exhaust",s_borrow_exhaust},
 {"borrow-irq",s_borrow_irq},
 {"tsan-borrow-window",tsan_borrow_window},
 {"tsan-borrow-window-real",tsan_borrow_window_real},
 {"tsan-retire-vs-borrow",tsan_retire_vs_borrow}
};
int main(int argc,char **argv)
{
 if(argc<2){fprintf(stderr,"need case\n");return 2;}
 for(unsigned n=0;n<sizeof(CASES)/sizeof(CASES[0]);n++)
  if(!strcmp(argv[1],CASES[n].name)){CASES[n].fn();return 0;}
 fprintf(stderr,"unknown case %s\n",argv[1]);return 2;
}
