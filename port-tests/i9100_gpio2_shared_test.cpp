/* SPDX-License-Identifier: BSD-2-Clause
 * i9100_gpio2_shared model test: the real production TU over a host
 * facade whose IOLock try/unlock, admission CAS and phase CAS are real
 * __sync atomics, so a second std::thread genuinely contends. Each
 * scenario runs as its own process invocation because the gate is a
 * boot-once decision: a fresh NEW global is exactly what a new boot
 * looks like. Assertions are on real facade call counts, ticket bytes,
 * owner registration, thread identity and shared backing words -
 * never on case names. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include "i9100_gpio2_shared_model.h"
#include "i9100_gpio2_shared.h"
static uint32_t backing[4];
static void reset()
{
 gsh_irq_enabled=true;gsh_in_irq=false;
 gsh_alloc_calls=0;gsh_fail_alloc=0;gsh_try_calls=0;gsh_unlock_calls=0;
 gsh_alloc_hook=0;gsh_try_hook=0;gsh_unlock_hook=0;
 memset(backing,0,sizeof(backing));
}
typedef struct i9100_gpio2_shared_ticket ticket_t;
static unsigned cb_calls()
{return gsh_alloc_calls+gsh_try_calls+gsh_unlock_calls;}
static void t_smoke()
{
 reset();
 assert(i9100_gpio2_shared_state()==I9100_GSH_NEW);
 assert(i9100_gpio2_shared_prepare(1)==0);
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 ticket_t t={};
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)==0);
 assert(t.self==&t&&t.magic&&t.held==1&&t.thread==current_thread()&&
        t.mode==I9100_GSH_MODE_SD_ONLY&&t.participant==1);
 assert(i9100_gpio2_shared_leave(&t)==0);
 assert(t.magic==0&&t.self==0);
 printf("PASS SMOKE\n");
}
static void t_arg()
{
 reset();
 assert(i9100_gpio2_shared_prepare(2)==I9100_GSH_ARGUMENT);
 ticket_t t={};
 assert(i9100_gpio2_shared_enter(&t,0,1)==I9100_GSH_ARGUMENT);
 assert(i9100_gpio2_shared_enter(&t,3,1)==I9100_GSH_ARGUMENT);
 assert(i9100_gpio2_shared_enter(0,I9100_GSH_MODE_SD_ONLY,1)
        ==I9100_GSH_ARGUMENT);
 union{ticket_t a;unsigned char b[sizeof(ticket_t)+8];}u;
 memset(&u,0,sizeof(u));
 assert(i9100_gpio2_shared_enter((ticket_t*)(u.b+1),
        I9100_GSH_MODE_SD_ONLY,1)==I9100_GSH_ARGUMENT);
 assert(i9100_gpio2_shared_enter(
        (ticket_t*)(~(uintptr_t)0-0x20U),I9100_GSH_MODE_SD_ONLY,1)
        ==I9100_GSH_ARGUMENT);
 /* none of the rejects decided the boot or fired a callback */
 assert(i9100_gpio2_shared_state()==I9100_GSH_NEW);
 assert(cb_calls()==0);
 /* a live ticket re-entered without leave is BUSY, not re-armed -
  * its own admission reservation is still held for the whole hold */
 assert(i9100_gpio2_shared_prepare(1)==0);
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)==0);
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)
        ==I9100_GSH_BUSY);
 assert(i9100_gpio2_shared_leave(&t)==0);
 printf("PASS ARG\n");
}
static void t_dirty_new()
{
 reset();
 /* a caller-dirty ticket must never mutate the boot phase nor earn a
  * legacy bypass: every nonzero field is validated BEFORE the phase
  * is even read */
 ticket_t t={};t.magic=0x1234;t.held=1;t.mode=3;
 unsigned char before[sizeof(t)];memcpy(before,&t,sizeof(t));
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)
        ==I9100_GSH_ARGUMENT);
 assert(i9100_gpio2_shared_state()==I9100_GSH_NEW);
 assert(!memcmp(before,&t,sizeof(t)));
 assert(cb_calls()==0);
 ticket_t u={};u.self=&u;
 assert(i9100_gpio2_shared_enter(&u,I9100_GSH_MODE_SD_ONLY,1)
        ==I9100_GSH_ARGUMENT);
 assert(i9100_gpio2_shared_state()==I9100_GSH_NEW);
 ticket_t v={};v.busy=1;
 assert(i9100_gpio2_shared_enter(&v,I9100_GSH_MODE_PARENT,1)
        ==I9100_GSH_ARGUMENT);
 assert(i9100_gpio2_shared_state()==I9100_GSH_NEW);
 /* a clean ticket then decides honestly */
 ticket_t w={};
 assert(i9100_gpio2_shared_enter(&w,I9100_GSH_MODE_SD_ONLY,1)==1);
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 printf("PASS DIRTY_NEW\n");
}
static void t_dirty_legacy()
{
 reset();
 assert(i9100_gpio2_shared_prepare(0)==0);
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 ticket_t t={};t.magic=0xdead;t.self=&t;
 unsigned char before[sizeof(t)];memcpy(before,&t,sizeof(t));
 /* LEGACY_OFF cannot launder a dirty ticket into a +1 bypass */
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)
        ==I9100_GSH_ARGUMENT);
 assert(!memcmp(before,&t,sizeof(t)));
 assert(cb_calls()==0);
 ticket_t w={};
 assert(i9100_gpio2_shared_enter(&w,I9100_GSH_MODE_SD_ONLY,1)==1);
 printf("PASS DIRTY_LEGACY\n");
}
static void t_legacy_prepare0()
{
 reset();
 assert(i9100_gpio2_shared_prepare(0)==0);
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 ticket_t t={};
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)==1);
 /* legacy bypass: ticket untouched, zero alloc/lock/MMIO */
 assert(t.magic==0&&t.self==0);
 assert(cb_calls()==0);
 /* the boot can never hot-enable afterwards */
 assert(i9100_gpio2_shared_prepare(1)==I9100_GSH_STATE);
 assert(i9100_gpio2_shared_prepare(0)==0);
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_PARENT,2)==1);
 printf("PASS LEGACY_OFF\n");
}
static void t_legacy_first_enter()
{
 reset();
 ticket_t t={};
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,9)==1);
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 assert(i9100_gpio2_shared_prepare(1)==I9100_GSH_STATE);
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,9)==1);
 printf("PASS LEGACY_FIRST_ENTER\n");
}
static void t_on_irreversible()
{
 reset();
 assert(i9100_gpio2_shared_prepare(1)==0);
 assert(i9100_gpio2_shared_prepare(1)==0);         /* idempotent */
 assert(gsh_alloc_calls.load()==1);                /* one lock, once */
 /* ON is permanent: no disable, no teardown, no release */
 assert(i9100_gpio2_shared_prepare(0)==I9100_GSH_STATE);
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 ticket_t t={};
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_PARENT,1)==0);
 assert(i9100_gpio2_shared_leave(&t)==0);
 printf("PASS ON_PREPARE\n");
}
static void t_alloc_fail()
{
 reset();
 gsh_fail_alloc=1;
 assert(i9100_gpio2_shared_prepare(1)==I9100_GSH_STATE);
 assert(i9100_gpio2_shared_state()==I9100_GSH_FAILED);
 /* FAILED is terminal and never degrades to an unlocked path */
 assert(i9100_gpio2_shared_prepare(1)==I9100_GSH_STATE);
 assert(i9100_gpio2_shared_prepare(0)==I9100_GSH_STATE);
 ticket_t t={};
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)
        ==I9100_GSH_STATE);
 assert(t.magic==0);
 assert(gsh_try_calls.load()==0);
 printf("PASS ALLOC_FAIL\n");
}
static struct{int prepare_r,enter_r,prepare0_r,state_r;}prep_hook;
static void during_alloc(void*)
{
 prep_hook.prepare_r=i9100_gpio2_shared_prepare(1);
 ticket_t t={};
 prep_hook.enter_r=i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1);
 prep_hook.prepare0_r=i9100_gpio2_shared_prepare(0);
 prep_hook.state_r=i9100_gpio2_shared_state();
}
static void t_preparing_busy()
{
 reset();
 memset(&prep_hook,0x77,sizeof(prep_hook));
 gsh_alloc_hook=during_alloc;
 assert(i9100_gpio2_shared_prepare(1)==0);
 /* during the PREPARING window the admission word already belongs to
  * the outer call: every reentered entry is BUSY with no second
  * callback and no phase read; the phase really was mid-decision */
 assert(prep_hook.prepare_r==I9100_GSH_BUSY);
 assert(prep_hook.enter_r==I9100_GSH_BUSY);
 assert(prep_hook.prepare0_r==I9100_GSH_BUSY);
 assert(prep_hook.state_r==I9100_GSH_PREPARING);
 assert(i9100_gpio2_shared_state()==I9100_GSH_ON);
 ticket_t t={};
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)==0);
 assert(i9100_gpio2_shared_leave(&t)==0);
 printf("PASS PREPARING_BUSY\n");
}
static void t_ticket_gates()
{
 reset();
 assert(i9100_gpio2_shared_prepare(1)==0);
 ticket_t t={},copy;
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,4)==0);
 memcpy(&copy,&t,sizeof(copy));
 /* a copied ticket can never validate - the owner registration, not
  * caller-writable bytes, names the live owner */
 assert(i9100_gpio2_shared_leave(&copy)==I9100_GSH_ARGUMENT);
 assert(t.held==1&&t.magic!=0);
 /* wrong thread may not release it */
 volatile int r=99;
 std::thread w([&]{r=i9100_gpio2_shared_leave(&t);});
 w.join();
 assert(r==I9100_GSH_ARGUMENT&&t.held==1);
 assert(i9100_gpio2_shared_leave(&t)==0);
 /* double leave on the now-dead ticket */
 assert(i9100_gpio2_shared_leave(&t)==I9100_GSH_ARGUMENT);
 /* caller-zeroed reuse is legal after leave */
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,4)==0);
 assert(i9100_gpio2_shared_leave(&t)==0);
 printf("PASS TICKET_GATES\n");
}
static void t_forge_owner()
{
 reset();
 assert(i9100_gpio2_shared_prepare(1)==0);
 ticket_t t={},forge;
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,7)==0);
 /* a byte-forged ticket - self pointing at itself, magic copied -
  * still fails the owner registration and releases nothing */
 memcpy(&forge,&t,sizeof(forge));
 forge.self=&forge;
 unsigned char fb[sizeof(forge)];memcpy(fb,&forge,sizeof(forge));
 assert(i9100_gpio2_shared_leave(&forge)==I9100_GSH_ARGUMENT);
 assert(!memcmp(fb,&forge,sizeof(forge)));
 assert(gsh_unlock_calls.load()==0);          /* no unlock happened */
 /* the real owner still holds: a fresh contender stays BUSY */
 ticket_t c={};
 assert(i9100_gpio2_shared_enter(&c,I9100_GSH_MODE_SD_ONLY,1)
        ==I9100_GSH_BUSY);
 assert(i9100_gpio2_shared_leave(&t)==0);
 assert(i9100_gpio2_shared_enter(&c,I9100_GSH_MODE_SD_ONLY,1)==0);
 assert(i9100_gpio2_shared_leave(&c)==0);
 printf("PASS FORGE_OWNER\n");
}
static void t_overlap_owner()
{
 reset();
 assert(i9100_gpio2_shared_prepare(1)==0);
 union{ticket_t aligned;unsigned char bytes[3*sizeof(ticket_t)];}arena;
 memset(&arena,0,sizeof(arena));
 ticket_t *outer=(ticket_t*)arena.bytes;
 ticket_t *alias=(ticket_t*)(arena.bytes+__alignof__(ticket_t));
 assert(i9100_gpio2_shared_enter(outer,I9100_GSH_MODE_SD_ONLY,1)==0);
 unsigned char live[sizeof(ticket_t)];memcpy(live,outer,sizeof(*outer));
 /* while the owner holds, ANY other enter - even one aliasing owner
  * bytes - stops at the retained admission: BUSY, never a rewritten
  * ticket, never the lock */
 assert(i9100_gpio2_shared_enter(alias,I9100_GSH_MODE_SD_ONLY,2)
        ==I9100_GSH_BUSY);
 assert(!memcmp(live,outer,sizeof(*outer)));
 ticket_t *past=(ticket_t*)(arena.bytes+sizeof(ticket_t));
 assert(i9100_gpio2_shared_enter(past,I9100_GSH_MODE_SD_ONLY,3)
        ==I9100_GSH_BUSY);
 assert(gsh_unlock_calls.load()==0);
 assert(i9100_gpio2_shared_leave(outer)==0);
 assert(i9100_gpio2_shared_enter(alias,I9100_GSH_MODE_SD_ONLY,2)==0);
 assert(i9100_gpio2_shared_leave(alias)==0);
 printf("PASS OVERLAP_OWNER\n");
}
static struct{ticket_t *t,*other;int enter_r,leave_r,prepare_r,
            other_enter,other_leave;}re;
static void during_trylock(void*)
{
 re.enter_r=i9100_gpio2_shared_enter(re.t,I9100_GSH_MODE_SD_ONLY,5);
 re.leave_r=i9100_gpio2_shared_leave(re.t);
 re.prepare_r=i9100_gpio2_shared_prepare(0);
}
static void t_reentry_trylock()
{
 reset();
 assert(i9100_gpio2_shared_prepare(1)==0);
 ticket_t t={};memset(&re,0x77,sizeof(re));re.t=&t;
 gsh_try_hook=during_trylock;
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,5)==0);
 /* inside the trylock callback the outer call still holds admission:
  * enter/prepare re-enter BUSY with no second callback. A nested
  * leave no longer sees admission - the ticket is not registered
  * yet, so the registration gate refuses it as ARGUMENT */
 assert(re.enter_r==I9100_GSH_BUSY);
 assert(re.leave_r==I9100_GSH_ARGUMENT);
 assert(re.prepare_r==I9100_GSH_BUSY);
 gsh_try_hook=0;
 assert(t.magic!=0&&t.held==1);
 assert(i9100_gpio2_shared_leave(&t)==0);
 printf("PASS REENTRY_TRYLOCK\n");
}
static void during_unlock(void*)
{
 gsh_unlock_hook=0;   /* disarm first: nested calls re-enter unlock */
 re.leave_r=i9100_gpio2_shared_leave(re.t);
 re.enter_r=i9100_gpio2_shared_enter(re.t,I9100_GSH_MODE_SD_ONLY,5);
 re.prepare_r=i9100_gpio2_shared_prepare(0);
 /* a NEXT owner may NOT acquire inside the unlock callback: the
  * outer call still owns admission and the old ticket is mid-retire */
 re.other_enter=i9100_gpio2_shared_enter(re.other,
                    I9100_GSH_MODE_SD_ONLY,6);
}
static void t_unlock_reentry()
{
 reset();
 assert(i9100_gpio2_shared_prepare(1)==0);
 ticket_t t={},other={};
 unsigned char ob[sizeof(other)];memcpy(ob,&other,sizeof(other));
 memset(&re,0x77,sizeof(re));re.t=&t;re.other=&other;
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,5)==0);
 gsh_unlock_hook=during_unlock;
 assert(i9100_gpio2_shared_leave(&t)==0);
 /* during the unlock callback the outer call keeps admission: the
  * same-ticket leave is BUSY (no double unlock, no teardown), enter
  * on it is BUSY, a would-be next owner is BUSY with zero bytes
  * written, and prepare(0) cannot flip ON */
 assert(re.leave_r==I9100_GSH_BUSY);
 assert(re.enter_r==I9100_GSH_BUSY);
 assert(re.prepare_r==I9100_GSH_BUSY);
 assert(re.other_enter==I9100_GSH_BUSY);
 assert(!memcmp(ob,&other,sizeof(other)));
 assert(gsh_unlock_calls.load()==1);          /* exactly one unlock */
 assert(t.magic==0&&t.self==0);
 /* after the outer call fully returns a fresh ticket takes and
  * releases the common lock normally */
 ticket_t next={};
 assert(i9100_gpio2_shared_enter(&next,I9100_GSH_MODE_SD_ONLY,6)==0);
 assert(i9100_gpio2_shared_leave(&next)==0);
 printf("PASS UNLOCK_REENTRY\n");
}
static void t_irq_isr()
{
 reset();
 gsh_irq_enabled=false;
 /* IRQ-off rejects every entry before any callback or decision */
 assert(i9100_gpio2_shared_prepare(1)==I9100_GSH_BUSY);
 assert(i9100_gpio2_shared_state()==I9100_GSH_NEW);
 assert(gsh_alloc_calls.load()==0);
 gsh_irq_enabled=true;
 assert(i9100_gpio2_shared_prepare(1)==0);
 ticket_t t={};
 gsh_irq_enabled=false;
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)
        ==I9100_GSH_BUSY);
 assert(gsh_try_calls.load()==0);
 gsh_irq_enabled=true;
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)==0);
 /* IRQ-off leave keeps the hold instead of touching the lock */
 gsh_irq_enabled=false;
 assert(i9100_gpio2_shared_leave(&t)==I9100_GSH_BUSY);
 assert(t.held==1&&t.magic!=0);
 gsh_irq_enabled=true;
 assert(i9100_gpio2_shared_leave(&t)==0);
 /* ISR context likewise refuses before any callback */
 gsh_in_irq=true;
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)
        ==I9100_GSH_BUSY);
 assert(i9100_gpio2_shared_prepare(1)==I9100_GSH_BUSY);
 gsh_in_irq=false;
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)==0);
 gsh_in_irq=true;
 assert(i9100_gpio2_shared_leave(&t)==I9100_GSH_BUSY&&t.held==1);
 gsh_in_irq=false;
 assert(i9100_gpio2_shared_leave(&t)==0);
 printf("PASS IRQ_ISR\n");
}
static void t_contend()
{
 reset();
 assert(i9100_gpio2_shared_prepare(1)==0);
 ticket_t t1={},t2={};
 assert(i9100_gpio2_shared_enter(&t1,I9100_GSH_MODE_PARENT,7)==0);
 volatile int r2=99;volatile void *thr=0;
 std::thread w([&]{r2=i9100_gpio2_shared_enter(&t2,
   I9100_GSH_MODE_SD_ONLY,8);thr=current_thread();});
 w.join();
 /* real contention: the second thread could not steal t1's hold and
  * its losing ticket was never polluted - under the held admission
  * it does not even reach the TryLock */
 assert(r2==I9100_GSH_BUSY);
 assert(t2.magic==0&&t2.held==0);
 assert(gsh_try_calls.load()==1);     /* only the owner ever tried */
 /* the owner still holds: an explicit next step succeeds */
 assert(i9100_gpio2_shared_leave(&t1)==0);
 /* live ownership: worker2 takes t2 and STAYS alive parked on a
  * bounded rendezvous; a third live thread must not be able to
  * release a ticket it does not own. The identities compared are
  * captured while both workers are genuinely alive. */
 std::mutex m;std::condition_variable cv;
 bool acquired=false,dismiss=false,worker_timeout=false;
 volatile int r3=99;volatile void *thr2=0,*thr3=0;
 std::thread w2([&]{
   r2=i9100_gpio2_shared_enter(&t2,I9100_GSH_MODE_SD_ONLY,8);
   thr2=current_thread();
   {std::lock_guard<std::mutex>lk(m);acquired=true;}
   cv.notify_all();
   {std::unique_lock<std::mutex>lk(m);
    if(!cv.wait_for(lk,std::chrono::seconds(5),
                    [&]{return dismiss;}))
     worker_timeout=true;}
   /* never exit while holding: release before leaving, even on the
    * timeout path so the case fails instead of stranding a live
    * ticket on a dead thread */
   r2=i9100_gpio2_shared_leave(&t2);});
 {std::unique_lock<std::mutex>lk(m);
  assert(cv.wait_for(lk,std::chrono::seconds(5),
                     [&]{return acquired;}));}
 assert(r2==0&&t2.held==1);
 unsigned uc=gsh_unlock_calls.load();
 unsigned char t2_live[sizeof(t2)];memcpy(t2_live,&t2,sizeof(t2));
 std::thread w3([&]{thr3=current_thread();
   r3=i9100_gpio2_shared_leave(&t2);});
 w3.join();
 /* a live but DIFFERENT thread cannot release: wrong-owner leave is
  * ARG, no unlock callback fired and the ticket bytes are unchanged */
 assert(r3==I9100_GSH_ARGUMENT);
 assert(gsh_unlock_calls.load()==uc);
 assert(!memcmp(t2_live,&t2,sizeof(t2)));
 assert(thr2!=thr3&&thr2!=0&&thr3!=0);
 /* both captured while alive: owner identity != releaser != main -
  * a dead thread's old address is never compared, reuse is legal */
 assert(thr3!=(void*)current_thread()&&thr2!=(void*)current_thread());
 /* release the real owner: it leaves itself, then dies unlocked */
 {std::lock_guard<std::mutex>lk(m);dismiss=true;}
 cv.notify_all();
 w2.join();
 assert(!worker_timeout);
 assert(r2==0);
 {const unsigned char *p=(const unsigned char*)&t2;
  for(size_t i=0;i<sizeof(t2);i++)assert(p[i]==0);}
 /* a fresh ticket proceeds normally afterwards */
 ticket_t t3={};
 assert(i9100_gpio2_shared_enter(&t3,I9100_GSH_MODE_SD_ONLY,4)==0);
 assert(t3.held==1&&t3.thread==current_thread());
 assert(i9100_gpio2_shared_leave(&t3)==0);
 assert(gsh_try_calls.load()==3);     /* t1, w2 and t3 - contenders 0 */
 printf("PASS CONTEND\n");
}
static void t_lost_update()
{
 reset();
 ticket_t t={};
 assert(i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1)==1);
 /* legacy bypass gives no mutual exclusion: two aliased mappings of
  * one physical word still lose each other's fields, exactly the
  * hazard the common window exists for */
 uint32_t *a=backing,*b=backing;backing[0]=0;
 uint32_t va=(*a&~0x0ffff0ffU)|0x02222022U;
 uint32_t vb=(*b&~0x00000f00U)|0x0U;
 *a=va;*b=vb;
 assert((backing[0]&0x0ffff0ffU)!=0x02222022U);
 assert(backing[0]==0);
 assert(i9100_gpio2_shared_state()==I9100_GSH_LEGACY_OFF);
 printf("PASS LOST_UPDATE\n");
}
static void t_common_window()
{
 reset();
 assert(i9100_gpio2_shared_prepare(1)==0);
 backing[0]=0xffffffffU;                      /* SBOOT inheritance */
 ticket_t a={},b={};
 assert(i9100_gpio2_shared_enter(&a,I9100_GSH_MODE_PARENT,1)==0);
 /* interleaved contender sees BUSY inside our window and never even
  * reaches the TryLock while admission is held for the hold */
 volatile int r=99;
 std::thread w([&]{ticket_t c={};
   r=i9100_gpio2_shared_enter(&c,I9100_GSH_MODE_SD_ONLY,2);});
 w.join();
 assert(r==I9100_GSH_BUSY);
 assert(gsh_try_calls.load()==1);
 backing[0]=(backing[0]&~0x0ffff0ffU)|0x02222022U;   /* SD2 fields */
 assert(i9100_gpio2_shared_leave(&a)==0);
 assert(i9100_gpio2_shared_enter(&b,I9100_GSH_MODE_SD_ONLY,2)==0);
 backing[0]=(backing[0]&~0x00000f00U)|0x0U;          /* ALS pin2  */
 assert(i9100_gpio2_shared_leave(&b)==0);
 /* both writers' fields survive: serialized windows keep neighbors */
 assert((backing[0]&0x0ffff0ffU)==0x02222022U);
 assert((backing[0]&0x00000f00U)==0U);
 assert(gsh_try_calls.load()==2);
 printf("PASS COMMON_WINDOW\n");
}
static void t_void_unlock_compat()
{
 reset();
 /* void-unlock compatibility: the legal owner of a held ticket must
  * always be able to finish its single IOLockUnlock - no peer's
  * enter/prepare may hold it hostage behind an admission it could
  * never retry from a void broker unlock */
 assert(i9100_gpio2_shared_prepare(1)==0);
 ticket_t owner={},pa={};
 assert(i9100_gpio2_shared_enter(&owner,I9100_GSH_MODE_PARENT,1)==0);
 unsigned tries=gsh_try_calls.load();
 assert(tries==1);
 /* while a legal ticket is held every other entry is BUSY with no
  * second try, no callback and no bytes written */
 volatile int er=99,pr=99;
 std::thread p1([&]{er=i9100_gpio2_shared_enter(&pa,
   I9100_GSH_MODE_SD_ONLY,2);});
 std::thread p2([&]{pr=i9100_gpio2_shared_prepare(1);});
 p1.join();p2.join();
 assert(er==I9100_GSH_BUSY&&pr==I9100_GSH_BUSY);
 assert(pa.magic==0);
 /* a real two-thread release race: a peer enter racing the owner's
  * leave can only stop at the retained admission (BUSY) or win it
  * after the window closed - it can never stall the owner's single
  * unlock, which is exactly what a void unlock requires */
 ticket_t pb={};
 volatile int er2=99;
 std::mutex m2;std::condition_variable cv2;bool owner_done=false;
 std::thread p3([&]{
   er2=i9100_gpio2_shared_enter(&pb,I9100_GSH_MODE_SD_ONLY,3);
   {std::unique_lock<std::mutex>lk(m2);
    cv2.wait_for(lk,std::chrono::seconds(5),
                 [&]{return owner_done;});}
   /* only the winning thread may release what it owns */
   if(er2==0)assert(i9100_gpio2_shared_leave(&pb)==0);});
 unsigned uc=gsh_unlock_calls.load();
 assert(i9100_gpio2_shared_leave(&owner)==0);
 {std::lock_guard<std::mutex>lk(m2);owner_done=true;}
 cv2.notify_all();
 p3.join();
 /* the owner's own unlock ran exactly once for this race window */
 if(er2!=0)assert(gsh_unlock_calls.load()==uc+1);
 {const unsigned char *p=(const unsigned char*)&owner;
  for(size_t i=0;i<sizeof(owner);i++)assert(p[i]==0);}
 if(er2==0){
  assert(pb.magic==0);
  assert(gsh_unlock_calls.load()==uc+2);
 }else{
  assert(er2==I9100_GSH_BUSY);
  assert(pb.magic==0);
 }
 assert(gsh_try_calls.load()==tries+(er2==0));
 /* after the window closes a fresh ticket proceeds normally */
 ticket_t next={};
 assert(i9100_gpio2_shared_enter(&next,I9100_GSH_MODE_SD_ONLY,4)==0);
 assert(i9100_gpio2_shared_leave(&next)==0);
 printf("PASS VOID_UNLOCK_COMPAT\n");
}
static void t_prepare_race()
{
 reset();
 /* first-decision race: the admission CAS itself orders the calls -
  * exactly one caller is in flight at any moment, so prepare(1) and
  * a legacy-pinning enter each follow whichever phase actually won */
 volatile int pr=99,er=99;
 ticket_t t={};
 std::thread w([&]{pr=i9100_gpio2_shared_prepare(1);});
 er=i9100_gpio2_shared_enter(&t,I9100_GSH_MODE_SD_ONLY,1);
 w.join();
 int st=i9100_gpio2_shared_state();
 if(st==I9100_GSH_ON){
  assert(pr==0&&er!=1);                       /* enter never legacy */
  if(er==0)assert(i9100_gpio2_shared_leave(&t)==0);
  else assert(er==I9100_GSH_BUSY);
 }else{
  assert(st==I9100_GSH_LEGACY_OFF&&er==1&&pr==I9100_GSH_STATE);
 }
 printf("PASS PREPARE_RACE\n");
}
int main(int argc,char **argv)
{
 if(argc<2){t_smoke();return 0;}
 struct{const char *n;void(*f)(void);}cases[]={
  {"arg",t_arg},{"dirty-new",t_dirty_new},
  {"dirty-legacy",t_dirty_legacy},{"legacy-off",t_legacy_prepare0},
  {"legacy-first-enter",t_legacy_first_enter},
  {"on-prepare",t_on_irreversible},{"alloc-fail",t_alloc_fail},
  {"preparing-busy",t_preparing_busy},{"ticket-gates",t_ticket_gates},
  {"forge-owner",t_forge_owner},{"overlap-owner",t_overlap_owner},
  {"reentry-trylock",t_reentry_trylock},
  {"unlock-reentry",t_unlock_reentry},{"irq-isr",t_irq_isr},
  {"contend",t_contend},{"lost-update",t_lost_update},
  {"common-window",t_common_window},{"prepare-race",t_prepare_race},
  {"void-unlock-compat",t_void_unlock_compat}};
 for(auto &c:cases)if(!strcmp(argv[1],c.n)){c.f();return 0;}
 return 2;
}
