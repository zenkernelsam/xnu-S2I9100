/* SPDX-License-Identifier: BSD-2-Clause
 * i9100_gpio2_shared_adapters model test: the REAL patched
 * i9100_peripheral_native.cpp (staged/hash-bound by the checker under
 * the round's own staged/ dir, path injected via the generated stage
 * config header) plus the exact sd2 setup helper carved out of the
 * REAL patched IOS7I9100SDMMC.cpp, linked against the REAL
 * i9100_gpio2_shared.cpp, real broker/board C sources and a
 * real-atomic IOKit facade. Both writers hit the same MMIO backing
 * array, so contention evidence is genuine. Every scenario runs as
 * its own real process because the boot decision is one-shot per
 * boot.
 * Coverage is an adapter CONTRACT proof only - production opt-in
 * coverage stays UNKNOWN. */
#include "i9100_gpio2_shared_adapters_model.h"
#include "i9100_gpio2_shared.h"
#include "i9100_gpio_broker.h"
#include I9100_ADAPTERS_STAGED_INC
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
static unsigned cntp(const std::vector<void *>&v,void *p)
{return (unsigned)std::count(v.begin(),v.end(),p);}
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
 ad_ns=0;ad_bootarg_present=false;ad_bootarg_value=0;
 ad_alloc_hook=ad_try_hook=ad_unlock_hook=ad_sync_hook=0;
 ad_alloc_arg=ad_try_arg=ad_unlock_arg=ad_sync_arg=0;
 ad_try_log.clear();ad_unlock_log.clear();ad_alloc_log.clear();ad_seq.clear();
 ad_irq_enabled=true;ad_in_irq=false;common_lock=0;
 ad_memory[0x11000000U].resize(1024);
}
static void boot_opt(int present,unsigned value)
{ad_bootarg_present=present!=0;ad_bootarg_value=value;}
static i9100_peripheral_native *parent()
{i9100_peripheral_native *c=0;assert(!i9100_peripheral_native_create(1,&c)&&c);return c;}
/* the common gate's IOLock is the LAST IOLock allocated by the prepare
 * that flipped ON - capture it once, then classify try/unlock events */
static void capture_common()
{assert(!ad_alloc_log.empty());common_lock=(IOLock *)ad_alloc_log.back();}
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
{ /* private try -> common try -> common unlock -> private unlock */
 assert(seqpos(AD_EV_TRY,c->gpio_lock,0)<seqpos(AD_EV_TRY,common_lock,0));
 assert(seqpos(AD_EV_UNLOCK,common_lock,0)<seqpos(AD_EV_UNLOCK,c->gpio_lock,0));
}
static void order_sd()
{ /* one guarded window: try(common) ... sync ... unlock(common) */
 assert(seqpos(AD_EV_TRY,common_lock,0)>=0);
 assert(seqpos(AD_EV_TRY,common_lock,0)<seqpos(AD_EV_SYNC,0,0));
 assert(seqpos(AD_EV_SYNC,0,0)<seqpos(AD_EV_UNLOCK,common_lock,0));
}
static void fill_pads()
{for(unsigned i=0;i<1024;i++)ad_memory[0x11000000U][i]=0xffffffffU;}
/* ---- scenarios ---- */
static void s_smoke()
{ /* default OFF: no boot arg -> legacy everywhere, zero common alloc */
 setup();boot_opt(0,0);
 i9100_peripheral_native *c=parent();
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 assert(!broker_rmw(c));
 unsigned tr0=ad_try_calls,un0=ad_unlock_calls;size_t al0=ad_alloc_log.size();
 uint32_t before[4];memcpy(before,g2()+0x80/4,16);
 assert(!i9100_sd2_gpio2_setup(g2()));
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 assert(ad_try_calls==tr0&&ad_unlock_calls==un0);
 assert(ad_alloc_log.size()==al0);   /* OFF: zero common try/alloc */
 assert(g2()[0x80/4]==((before[0]&~0x0ffff0ffU)|0x02222022U));
 assert(g2()[0x88/4]==((before[2]&~0x3fcfU)|0x3fc0U));
 assert(g2()[0x8c/4]==((before[3]&~0x3fcfU)|0x3fcfU));
 assert(g2()[0x84/4]==before[1]);
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!ad_active_allocations);
 printf("SMOKE off-legacy ok\n");
}
static void s_reserved()
{ /* GPK2 stays fully reserved (-204) patched or not; GPK3 works */
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();
 struct i9100_gpio_broker *b=i9100_peripheral_native_gpio(c);
 struct i9100_gpio_lease l={};
 assert(i9100_gpio_claim(b,BANK_GPK2,1U,&l)==I9100_GPIO_RESERVED);
 assert(i9100_gpio_claim(b,BANK_GPK2,0x7fU,&l)==I9100_GPIO_RESERVED);
 assert(i9100_gpio_claim(b,BANK_GPK3,1U,&l)==0);
 assert(!i9100_gpio_release(&l,I9100_GPIO_KEEP));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO reserved ok\n");
}
static void s_sd_first()
{
 setup();boot_opt(1,1);
 unsigned base=ad_alloc_log.size();
 assert(!i9100_sd2_gpio2_setup(g2()));
 common_lock=(IOLock *)ad_alloc_log[base];
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 order_sd();
 i9100_peripheral_native *c=parent();
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 assert(cntp(ad_alloc_log,common_lock)==1); /* idempotent: no 2nd alloc */
 ad_seq.clear();
 assert(!broker_rmw(c));
 order_native(c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&ad_active_allocations==1);
 printf("SCENARIO sd-first ok\n");
}
static void s_native_first()
{
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 ad_seq.clear();
 assert(!broker_rmw(c));
 order_native(c);
 ad_seq.clear();
 assert(!i9100_sd2_gpio2_setup(g2()));
 order_sd();
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&ad_active_allocations==1);
 printf("SCENARIO native-first ok\n");
}
static void s_invalid_boot()
{ /* i9100gpio2shared=7 is ARGUMENT: zero MMIO, zero prepare, gate NEW */
 setup();boot_opt(1,7);
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)==I9100_GPIO_ARGUMENT&&!c);
 assert(i9100_gpio2_shared_state()==I9100_GSH_NEW); /* never decided */
 assert(!ad_active_allocations);                    /* disposed fully */
 fill_pads();
 uint32_t snap[4];memcpy(snap,g2()+0x80/4,16);
 assert(i9100_sd2_gpio2_setup(g2())==I9100_GSH_ARGUMENT);
 assert(!memcmp(snap,g2()+0x80/4,16));              /* zero pad writes */
 assert(i9100_gpio2_shared_state()==I9100_GSH_NEW); /* still undecided */
 /* a later well-formed caller still decides normally */
 boot_opt(1,1);
 assert(!i9100_sd2_gpio2_setup(g2()));
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 c=parent();capture_common();
 assert(!broker_rmw(c));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO invalid-boot ok\n");
}
static void s_enable_after_off()
{ /* gate pinned LEGACY_OFF first: an explicit enable must FAIL, never
   * sneak pads through the unguarded path (R112 codex countercase) */
 setup();boot_opt(0,0);
 assert(!i9100_gpio2_shared_prepare(0));
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 boot_opt(1,1);
 fill_pads();
 uint32_t snap[4];memcpy(snap,g2()+0x80/4,16);
 assert(i9100_sd2_gpio2_setup(g2())==I9100_GSH_STATE);
 assert(!memcmp(snap,g2()+0x80/4,16));              /* zero writes */
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)==I9100_GSH_STATE&&!c);
 assert(!ad_active_allocations);
 /* fixed-off: asked for 0 (explicit or missing) the legacy path still
  * performs the original unguarded writes */
 boot_opt(1,0);                                   /* explicit 0 = OFF */
 assert(!i9100_sd2_gpio2_setup(g2()));
 assert(g2()[0x80/4]==((0xffffffffU&~0x0ffff0ffU)|0x02222022U));
 boot_opt(0,0);
 c=parent();
 assert(!gpio_lock(c));
 assert(c->gpio2_op==I9100_GOP_HELD&&c->gpio2_op_mode==1);/* legacy */
 gpio_unlock(c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO enable-after-off ok\n");
}
static void s_allocfail()
{ /* the gate's own IOLockAlloc fails -> FAILED, never unguarded */
 setup();boot_opt(1,1);
 ad_fail_alloc=1;                      /* first IOLockAlloc = the gate's */
 for(unsigned i=0;i<1024;i++)ad_memory[0x11000000U][i]=0xa5a5a5a5U;
 uint32_t snap[4];memcpy(snap,g2()+0x80/4,16);
 assert(i9100_sd2_gpio2_setup(g2())==I9100_GSH_STATE);
 assert(i9100_gpio2_shared_state()==I9100_GSH_FAILED);
 assert(!memcmp(snap,g2()+0x80/4,16));  /* zero pad writes */
 /* gate FAILED -> decide propagates STATE (no unguarded fallback
  * ever): the whole create fails and dispose frees every alloc */
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)==I9100_GSH_STATE&&!c);
 assert(i9100_gpio2_shared_state()==I9100_GSH_FAILED);
 assert(!ad_active_allocations);
 printf("SCENARIO allocfail ok\n");
}
static void s_nested()
{ /* same-thread reentry while the op window is HELD -> all rejected
   * with zero callbacks (the adapter CAS refuses before any try) */
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();
 assert(!gpio_lock(c));
 assert(c->gpio2_op==I9100_GOP_HELD);
 assert(c->gpio2_ticket.magic&&c->gpio2_ticket.held);
 assert(c->gpio2_ticket.mode==I9100_GSH_MODE_PARENT);
 assert(c->gpio2_ticket.participant==I9100_GSH_PART_NATIVE_BROKER);
 struct i9100_gpio2_shared_ticket t2={};
 assert(i9100_gpio2_shared_enter(&t2,I9100_GSH_MODE_SD_ONLY,2)==I9100_GSH_BUSY);
 assert(i9100_gpio2_shared_prepare(1)==I9100_GSH_BUSY);
 unsigned tr0=ad_try_calls;
 assert(gpio_lock(c)==I9100_GPIO_BUSY);   /* window held: zero tries */
 assert(ad_try_calls==tr0);
 gpio_unlock(c);
 assert(c->gpio2_op==I9100_GOP_IDLE);
 assert(!c->gpio2_ticket.magic);
 struct i9100_gpio2_shared_ticket t3={};
 assert(!i9100_gpio2_shared_enter(&t3,I9100_GSH_MODE_SD_ONLY,2));
 assert(!i9100_gpio2_shared_leave(&t3));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO nested ok\n");
}
static void s_contend_same()
{ /* two live threads, one parent: worker hits the held op window and
   * never reaches either lock (zero private try, zero common try) */
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();
 assert(!gpio_lock(c));
 unsigned common_tries0=cntp(ad_try_log,common_lock);
 unsigned priv_tries0=cntp(ad_try_log,c->gpio_lock);
 std::mutex m;std::condition_variable cv;bool go=false,done=false;int wrc=99;
 std::thread w([&]{
  {std::unique_lock<std::mutex> g(m);cv.wait(g,[&]{return go;});}
  wrc=gpio_lock(c);
  {std::lock_guard<std::mutex> g(m);done=true;}cv.notify_one();});
 {std::lock_guard<std::mutex> g(m);go=true;}cv.notify_one();
 {std::unique_lock<std::mutex> g(m);
  assert(cv.wait_for(g,std::chrono::seconds(5),[&]{return done;}));}
 w.join();
 assert(wrc==I9100_GPIO_BUSY);            /* window CAS refused */
 assert(cntp(ad_try_log,c->gpio_lock)==priv_tries0);  /* zero private try */
 assert(cntp(ad_try_log,common_lock)==common_tries0); /* zero common try */
 gpio_unlock(c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO contend-same ok\n");
}
static void s_contend_two()
{ /* two live parents: worker wins its own private lock, loses the
   * common gate once, releases private, writes nothing */
 setup();boot_opt(1,1);
 i9100_peripheral_native *c1=parent();capture_common();
 i9100_peripheral_native *c2=0;
 assert(!i9100_peripheral_native_create(1,&c2)&&c2);
 assert(!gpio_lock(c1));
 uint32_t before=g2()[0xa0/4];
 unsigned c2_tries0=cntp(ad_try_log,c2->gpio_lock); /* create's broker_enable try */
 std::mutex m;std::condition_variable cv;bool go=false,done=false;int wrc=99;
 std::thread w([&]{
  {std::unique_lock<std::mutex> g(m);cv.wait(g,[&]{return go;});}
  wrc=gpio_lock(c2);
  {std::lock_guard<std::mutex> g(m);done=true;}cv.notify_one();});
 {std::lock_guard<std::mutex> g(m);go=true;}cv.notify_one();
 {std::unique_lock<std::mutex> g(m);
  assert(cv.wait_for(g,std::chrono::seconds(5),[&]{return done;}));}
 w.join();
 assert(wrc==I9100_GSH_BUSY);         /* common BUSY propagated */
 assert(!c2->gpio_lock->held);        /* private released by the adapter */
 assert(c2->gpio2_op==I9100_GOP_IDLE);/* window fully retired */
 assert(cntp(ad_try_log,c2->gpio_lock)==c2_tries0+1);/* worker's private try once */
 assert(g2()[0xa0/4]==before);        /* zero MMIO under a rejected gate */
 gpio_unlock(c1);
 assert(!gpio_lock(c2));gpio_unlock(c2); /* wins cleanly after release */
 assert(!i9100_peripheral_native_destroy(&c1)&&!c1);
 assert(!i9100_peripheral_native_destroy(&c2)&&!c2);
 printf("SCENARIO contend-two ok\n");
}
static i9100_peripheral_native *sd_vs_ctx;
static int sd_vs_wrc;
static void sd_vs_hook(void *)
{ /* fires inside the SD helper's guarded window (before its leave):
   * a live native broker lock attempt must fail and free its private */
 sd_vs_wrc=gpio_lock(sd_vs_ctx);
 assert(sd_vs_wrc==I9100_GSH_BUSY);
 assert(!sd_vs_ctx->gpio_lock->held);
 assert(sd_vs_ctx->gpio2_op==I9100_GOP_IDLE); /* window fully released */
}
static void s_sd_vs_native()
{
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();
 sd_vs_ctx=c;
 /* direction A: SD helper holds the gate; native private wins, common BUSY */
 ad_sync_hook=sd_vs_hook;
 assert(!i9100_sd2_gpio2_setup(g2()));
 ad_sync_hook=0;
 assert(sd_vs_wrc==I9100_GSH_BUSY);
 /* direction B: broker holds; SD helper's prepare gets BUSY, writes zero pads */
 assert(!gpio_lock(c));
 uint32_t snap[4];memcpy(snap,g2()+0x80/4,16);
 assert(i9100_sd2_gpio2_setup(g2())==I9100_GSH_BUSY);
 assert(!memcmp(snap,g2()+0x80/4,16));
 gpio_unlock(c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO sd-vs-native ok\n");
}
static void s_irqoff_isr()
{ /* IRQ-off/ISR: zero lock attempts at either level, zero callbacks,
   * zero pad writes; the held window survives an ISR unlock attempt */
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();
 uint32_t snap[4];memcpy(snap,g2()+0x80/4,16);
 ml_set_interrupts_enabled(0);
 unsigned tr0=ad_try_calls,un0=ad_unlock_calls;
 assert(gpio_lock(c)==-1);
 assert(ad_try_calls==tr0);           /* IRQ gate precedes private try */
 assert(i9100_sd2_gpio2_setup(g2())==I9100_GSH_BUSY);
 ml_set_interrupts_enabled(1);
 assert(!gpio_lock(c));               /* real HELD window */
 assert(c->gpio2_op==I9100_GOP_HELD);
 tr0=ad_try_calls;un0=ad_unlock_calls;
 ml_set_interrupts_enabled(0);
 gpio_unlock(c);                      /* IRQ-off unlock: zero callbacks */
 assert(ad_unlock_calls==un0&&ad_try_calls==tr0);
 assert(c->gpio2_op==I9100_GOP_HELD); /* still held */
 ml_set_interrupts_enabled(1);
 ad_in_irq=true;
 gpio_unlock(c);                      /* ISR unlock: zero callbacks */
 assert(ad_unlock_calls==un0&&ad_try_calls==tr0);
 assert(c->gpio2_op==I9100_GOP_HELD);
 assert(gpio_lock(c)==I9100_GPIO_BUSY);/* ISR lock: refused before try */
 assert(ad_try_calls==tr0);
 assert(i9100_sd2_gpio2_setup(g2())==I9100_GSH_BUSY);
 ad_in_irq=false;
 gpio_unlock(c);                      /* the legal owner can finish */
 assert(ad_unlock_calls==un0+2);      /* common unlock + private unlock */
 assert(c->gpio2_op==I9100_GOP_IDLE);
 assert(!memcmp(snap,g2()+0x80/4,16));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO irqoff-isr ok\n");
}
static i9100_peripheral_native *uw_ctx;
static int uw_enter,uw_prep,uw_lock;
static void uw_hook(void *)
{ /* inside the common lock's IOLockUnlock callback: admission is
   * still held, the op window is RETIRING - all reentry rejected.
   * one-shot: the nested unlock in gpio_lock's failure path must not
   * reenter this hook (a second enter would leak a live ticket) */
 ad_unlock_hook=0;
 struct i9100_gpio2_shared_ticket t={};
 uw_enter=i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,2);
 uw_prep=i9100_gpio2_shared_prepare(1);
 uw_lock=gpio_lock(uw_ctx);
}
static void s_unlock_window()
{
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();uw_ctx=c;
 unsigned cu0=cntp(ad_unlock_log,common_lock); /* create's broker_enable leave */
 assert(!gpio_lock(c));
 ad_unlock_hook=uw_hook;
 gpio_unlock(c);
 ad_unlock_hook=0;
 assert(uw_enter==I9100_GSH_BUSY);
 assert(uw_prep==I9100_GSH_BUSY);
 assert(uw_lock==I9100_GPIO_BUSY);    /* window RETIRING: CAS refused */
 assert(cntp(ad_unlock_log,common_lock)==cu0+1); /* exactly one common unlock */
 order_native(c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO unlock-window ok\n");
}
static i9100_peripheral_native *aw_ctx;
static int aw_lk,aw_rc;static unsigned aw_unl;
static void aw_hook(void *)
{ /* fires inside the private-try callback: the window is already
   * ACQUIRING, so every nested adapter entry is refused BEFORE any
   * callback and destroy sees the pinned context */
 ad_try_hook=0;                         /* one-shot */
 unsigned un0=ad_unlock_calls;
 gpio_unlock(aw_ctx);                   /* ACQ != HELD: zero callbacks */
 aw_unl=ad_unlock_calls-un0;
 aw_lk=gpio_lock(aw_ctx);               /* CAS IDLE->ACQ loses: BUSY */
 i9100_peripheral_native *alias=aw_ctx;
 aw_rc=i9100_peripheral_native_destroy(&alias);
 assert(alias==aw_ctx);                 /* context pinned, not freed */
}
static void s_acq_window()
{ /* ACQUIRING coverage: unlock/lock/destroy inside the private-try
   * callback - R112 codex destroy-acquiring as a model scenario */
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();aw_ctx=c;
 assert(c->gpio2_op==I9100_GOP_IDLE);
 ad_try_hook=aw_hook;
 assert(!gpio_lock(c));
 ad_try_hook=0;
 assert(aw_unl==0);                     /* nested unlock: zero callbacks */
 assert(aw_lk==I9100_GPIO_BUSY);
 assert(aw_rc==I9100_GPIO_BUSY);        /* destroy refused while ACQ */
 assert(c->gpio2_op==I9100_GOP_HELD);
 gpio_unlock(c);
 assert(c->gpio2_op==I9100_GOP_IDLE);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO acq-window ok\n");
}
static i9100_peripheral_native *rw_ctx;
static int rw_bad;static unsigned rw_seen,rw_fires,rw_unl;
static void rw_hook(void *)
{ /* fires inside BOTH unlock callbacks (common + private): the window
   * is RETIRING the whole time, so nested unlock is a zero-callback
   * no-op and destroy still sees a live context */
 unsigned un0=ad_unlock_calls;
 gpio_unlock(rw_ctx);                   /* RETIRING != HELD: zero cb */
 rw_unl+=ad_unlock_calls-un0;
 rw_seen=rw_ctx->gpio2_op;
 i9100_peripheral_native *alias=rw_ctx;
 if(i9100_peripheral_native_destroy(&alias)!=I9100_GPIO_BUSY||alias!=rw_ctx)
  rw_bad=1;
 rw_fires++;
}
static void s_retiring_window()
{ /* RETIRING coverage: nested unlock zero callbacks + destroy BUSY in
   * both unlock callbacks (R112 codex nested-unlock as a scenario) */
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();rw_ctx=c;
 assert(!gpio_lock(c));
 assert(c->gpio2_op==I9100_GOP_HELD);
 ad_unlock_hook=rw_hook;
 gpio_unlock(c);
 ad_unlock_hook=0;
 assert(rw_fires==2);                   /* common unlock + private unlock */
 assert(rw_seen==(unsigned)I9100_GOP_RETIRING);
 assert(!rw_unl);                       /* nested unlocks: zero callbacks */
 assert(!rw_bad);                       /* destroy refused both times */
 assert(c->gpio2_op==I9100_GOP_IDLE);
 assert(!c->gpio2_ticket.magic);        /* ticket retired cleanly */
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO retiring-window ok\n");
}
static void s_unlock_wrongthread()
{ /* a real live second thread calls the void unlock: zero callbacks,
   * zero ticket bytes, the owner's window untouched */
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();
 assert(!gpio_lock(c));
 unsigned tr0=ad_try_calls,un0=ad_unlock_calls;
 std::mutex m;std::condition_variable cv;bool go=false,done=false;
 std::thread w([&]{
  {std::unique_lock<std::mutex> g(m);cv.wait(g,[&]{return go;});}
  gpio_unlock(c);
  {std::lock_guard<std::mutex> g(m);done=true;}cv.notify_one();});
 {std::lock_guard<std::mutex> g(m);go=true;}cv.notify_one();
 {std::unique_lock<std::mutex> g(m);
  assert(cv.wait_for(g,std::chrono::seconds(5),[&]{return done;}));}
 w.join();
 assert(ad_try_calls==tr0&&ad_unlock_calls==un0); /* zero callbacks */
 assert(c->gpio2_op==I9100_GOP_HELD);
 assert(c->gpio2_ticket.magic&&c->gpio2_ticket.held); /* bytes intact */
 assert(c->gpio_lock->held);                          /* still owned */
 gpio_unlock(c);                        /* the legal owner finishes */
 assert(c->gpio2_op==I9100_GOP_IDLE);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO unlock-wrongthread ok\n");
}
static void s_off_legacy_unlock()
{ /* legacy mode (+1): the unlock releases the private lock explicitly
   * without any shared-leave call - one unlock event, zero ticket */
 setup();boot_opt(0,0);
 i9100_peripheral_native *c=parent();
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 assert(!gpio_lock(c));
 assert(c->gpio2_op==I9100_GOP_HELD&&c->gpio2_op_mode==1);
 assert(!c->gpio2_ticket.magic);        /* legacy bypass: untouched */
 unsigned un0=ad_unlock_calls;
 gpio_unlock(c);
 assert(ad_unlock_calls==un0+1);        /* private unlock only */
 assert(c->gpio2_op==I9100_GOP_IDLE);
 gpio_unlock(c);                        /* IDLE: zero-callback no-op */
 assert(ad_unlock_calls==un0+1);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO off-legacy-unlock ok\n");
}
static void s_isr_create()
{ /* create in ISR context: decide refuses before any broker call -
   * zero context, zero pad writes, zero lock attempts */
 setup();boot_opt(1,1);
 fill_pads();
 uint32_t snap[4];memcpy(snap,g2()+0x80/4,16);
 ad_in_irq=true;
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)!=0&&!c);
 ad_in_irq=false;
 assert(!ad_try_calls);                 /* no broker lock ever tried */
 assert(!ad_active_allocations);        /* dispose freed everything */
 assert(!memcmp(snap,g2()+0x80/4,16));  /* zero pad writes */
 assert(i9100_gpio2_shared_state()==I9100_GSH_NEW); /* BUSY != decided */
 c=parent();capture_common();
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO isr-create ok\n");
}
static void s_mapfail()
{ /* map failure inside create frees everything; the gate was never
   * decided and stays reusable */
 setup();boot_opt(1,1);
 ad_fail_alloc=5;                     /* first withPhysicalAddress */
 i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(1,&c)==I9100_GPIO_BUSY&&!c);
 assert(!ad_active_allocations);
 assert(i9100_gpio2_shared_state()==I9100_GSH_NEW);
 c=parent();capture_common();
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&ad_active_allocations==1);
 printf("SCENARIO mapfail ok\n");
}
static void s_destroy_held()
{ /* a context holding a live op window refuses to die */
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();
 assert(!gpio_lock(c));
 assert(c->gpio2_op==I9100_GOP_HELD);
 i9100_peripheral_native *cc=c;
 assert(i9100_peripheral_native_destroy(&cc)==I9100_GPIO_BUSY&&cc==c);
 gpio_unlock(c);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 struct i9100_gpio2_shared_ticket t={};
 assert(!i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,2));
 assert(!i9100_gpio2_shared_leave(&t)); /* gate survives the context */
 assert(ad_active_allocations==1);
 printf("SCENARIO destroy-held ok\n");
}
static void s_prepare_held()
{ /* prepare while a ticket is held -> BUSY; idempotent afterwards */
 setup();boot_opt(1,1);
 assert(!i9100_gpio2_shared_prepare(1));capture_common();
 i9100_peripheral_native *c=parent();
 assert(!gpio_lock(c));
 assert(i9100_gpio2_shared_prepare(1)==I9100_GSH_BUSY);
 assert(i9100_gpio2_shared_prepare(0)==I9100_GSH_BUSY);
 gpio_unlock(c);
 assert(!i9100_gpio2_shared_prepare(1));
 assert(i9100_gpio2_shared_prepare(0)==I9100_GSH_STATE);
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 printf("SCENARIO prepare-held ok\n");
}
static void fields_check()
{
 for(unsigned i=0;i<1024;i++)ad_memory[0x11000000U][i]=0xffffffffU;
 uint32_t dat=g2()[0x84/4],gpk3[4];
 memcpy(gpk3,g2()+0xa0/4,16);
 assert(!i9100_sd2_gpio2_setup(g2()));
 assert(g2()[0x80/4]==((0xffffffffU&~0x0ffff0ffU)|0x02222022U));
 assert(g2()[0x88/4]==((0xffffffffU&~0x3fcfU)|0x3fc0U));
 assert(g2()[0x8c/4]==((0xffffffffU&~0x3fcfU)|0x3fcfU));
 assert(g2()[0x84/4]==dat);           /* DAT untouched */
 assert(!memcmp(gpk3,g2()+0xa0/4,16));/* GPK3 neighbor untouched */
}
static void s_sd_fields_off()
{
 setup();boot_opt(0,0);
 fields_check();
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 assert(ad_alloc_log.empty());        /* OFF: zero lock allocs period */
 printf("SCENARIO sd-fields-off ok\n");
}
static void s_sd_fields_on()
{
 setup();boot_opt(1,1);
 fields_check();
 common_lock=(IOLock *)ad_alloc_log[0]; /* gate lock alloced lazily in helper */
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 order_sd();
 printf("SCENARIO sd-fields-on ok\n");
}
static void s_leak()
{ /* full lifecycle: gate outlives the context, nothing leaks */
 setup();boot_opt(1,1);
 i9100_peripheral_native *c=parent();capture_common();
 assert(!broker_rmw(c));
 assert(!i9100_peripheral_native_destroy(&c)&&!c);
 assert(ad_active_allocations==1); /* gate lock stays */
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON); /* kernel-lifetime */
 i9100_peripheral_native *c2=0;
 assert(!i9100_peripheral_native_create(1,&c2)&&c2);
 assert(!broker_rmw(c2));
 assert(!i9100_peripheral_native_destroy(&c2)&&!c2&&ad_active_allocations==1);
 printf("SCENARIO leak ok\n");
}
typedef void (*fn)(void);
static struct {const char *name;fn f;} CASES[]={
 {"smoke",s_smoke},{"reserved",s_reserved},{"sd-first",s_sd_first},
 {"native-first",s_native_first},{"invalid-boot",s_invalid_boot},
 {"enable-after-off",s_enable_after_off},{"allocfail",s_allocfail},
 {"nested",s_nested},{"contend-same",s_contend_same},
 {"contend-two",s_contend_two},{"sd-vs-native",s_sd_vs_native},
 {"irqoff-isr",s_irqoff_isr},{"unlock-window",s_unlock_window},
 {"acq-window",s_acq_window},{"retiring-window",s_retiring_window},
 {"unlock-wrongthread",s_unlock_wrongthread},
 {"off-legacy-unlock",s_off_legacy_unlock},{"isr-create",s_isr_create},
 {"mapfail",s_mapfail},{"destroy-held",s_destroy_held},
 {"prepare-held",s_prepare_held},{"sd-fields-off",s_sd_fields_off},
 {"sd-fields-on",s_sd_fields_on},{"leak",s_leak}
};
int main(int argc,char **argv)
{
 const char *want=argc>1?argv[1]:"smoke";
 for(auto &cs:CASES)if(!strcmp(cs.name,want)){cs.f();return 0;}
 fprintf(stderr,"unknown scenario %s\n",want);return 2;
}
