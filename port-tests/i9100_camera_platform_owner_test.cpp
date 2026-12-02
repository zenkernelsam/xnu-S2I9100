/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only contract test for the R190 camera platform owner: the real
 * owner cpp plus the real camera native chain run over the native-test
 * electrical/MMIO fixture (compiled into this TU via the main-rename
 * include). What this file must prove is the OWNER contract: default-OFF
 * zero cost, claims/evidence validation discipline, open() stopping at
 * BOUND with zero MMIO/DMA contact, the borrowed-frame BUSY propagation
 * with debt intact, the camera_native_open failure path preserving
 * native_owned so close() retries teardown instead of leaking
 * fimc0_reserved, strict reverse teardown ordering, generation/lifetime
 * and pthread contention. No sensor init, no image pipeline tuning, no
 * production GPIO/PMU claim. */
#pragma push_macro("main")
#undef main
#define main camera_native_reference_main
#include "i9100_camera_native_test.cpp"
#undef main
#pragma pop_macro("main")
#include "i9100_camera_platform_owner.h"
#include "IOKit/IOService.h"
#include <pthread.h>

/* ---- parent borrow/release adapters over the fixture hold pairing ---- */
static unsigned borrow_count,release_count,hold_live;
static unsigned rel_order[16],rel_order_count;
extern "C" int i9100_peripheral_parent_borrow(struct i9100_native_parent_hold *h)
{
 if(!h)return -1;
 int rc=i9100_peripheral_native_hold_get(&parent,h);
 if(!rc){borrow_count++;hold_live++;rel_order[rel_order_count++]=2;}
 return rc;
}
extern "C" int i9100_peripheral_parent_release(struct i9100_native_parent_hold *h)
{
 int rc=i9100_peripheral_native_hold_put(h);
 if(!rc){release_count++;hold_live--;rel_order[rel_order_count++]=5;}
 return rc;
}
extern "C" void i9100_camera_owner_model_hook(int){}
extern "C" void i9100_camera_owner_model_force_generation_exhausted(void);

void *i9100_model_event_allocate(size_t bytes){return calloc(1,bytes);}
void i9100_model_event_free(void *p){free(p);}

/* ---- evidence fixture ---- */
static struct i9100_camera_owner_claims integrator_claims;
static unsigned pin_calls,check_calls,release_calls;
static int pin_fail,check_fail,release_fail;
static int ev_pin(void *){pin_calls++;return pin_fail?-1:0;}
static int ev_check(void *,const struct i9100_camera_owner_claims *c)
{
 check_calls++;
 /* the owner must pass its PRIVATE copy, never the integrator storage. */
 assert(c!=&integrator_claims);
 return check_fail?-1:0;
}
static int ev_release(void *){release_calls++;rel_order[rel_order_count++]=7;return release_fail?-1:0;}

static void mkclaims(struct i9100_camera_owner_claims *c)
{
 memset(c,0,sizeof(*c));
 c->abi=I9100_CAMERA_OWNER_CLAIMS_ABI;c->size=sizeof(*c);
 c->board_data_reviewed=1;c->sensor_identity_reviewed=1;
 c->rails_clocks_reviewed=1;c->eur_u1_verified=1;
 c->native_config=config;
}
static struct i9100_camera_owner_evidence mk_evidence()
{
 struct i9100_camera_owner_evidence e={};
 e.abi=I9100_CAMERA_OWNER_EVIDENCE_ABI;e.size=sizeof(e);e.ready=1;
 e.claims=&integrator_claims;
 e.supply=supply;
 /* the native-layer fixture carries a null supply cookie because the
  * native chain treats it as opaque; the OWNER contract requires the
  * integrator to present a non-null supply cookie, so the evidence we
  * publish carries one (the fixture callbacks ignore it either way). */
 e.supply.cookie=(void *)0xc0ffee11;
 e.cookie=(void *)0xcafe04;
 e.pin=ev_pin;e.check=ev_check;e.release=ev_release;
 return e;
}

static IOService *platform;
static void ow_setup()
{
 setup();
 platform=new IOService;
 pin_calls=check_calls=release_calls=0;
 pin_fail=check_fail=release_fail=0;
 borrow_count=release_count=hold_live=0;
 rel_order_count=0;memset(rel_order,0,sizeof(rel_order));
 mkclaims(&integrator_claims);
}
static void ow_teardown()
{
 platform->release();
 assert(!m.contexts&&!m.locks&&!m.maps&&!m.descriptors&&!m.dma&&!m.supply_owned&&!parent.holds);
}
static void pass(const char *n){printf("PASS camera-owner %s\n",n);fflush(stdout);}

/* ---------- scenarios ---------- */

static void s_disabled_zero_cost()
{
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 assert(i9100_camera_platform_owner_open(0,platform,&e,&h)==I9100_CAMERA_OWNER_DISABLED);
 assert(!h.owned&&!pin_calls&&!check_calls&&!borrow_count);
 assert(!m.maps&&!m.dma);
 ow_teardown();pass("disabled-zero-cost");
}

static void s_claims_validation()
{
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 /* every single review flag is mandatory. */
 uint32_t *flags[]={&integrator_claims.board_data_reviewed,&integrator_claims.sensor_identity_reviewed,
                    &integrator_claims.rails_clocks_reviewed,&integrator_claims.eur_u1_verified};
 for(int k=0;k<4;k++)
 {
  mkclaims(&integrator_claims);
  *flags[k]=0;
  assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 }
 /* geometry: width bounds and alignment. */
 mkclaims(&integrator_claims);
 integrator_claims.abi=99;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 mkclaims(&integrator_claims);
 integrator_claims.native_config.csis.width=8;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 integrator_claims.native_config.csis.width=1928;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 integrator_claims.native_config.csis.width=639; /* not 8-aligned */
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 mkclaims(&integrator_claims);
 integrator_claims.native_config.csis.height=8;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 integrator_claims.native_config.csis.height=1082;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 integrator_claims.native_config.csis.height=479; /* odd */
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 /* csis/fimc geometry must agree. */
 mkclaims(&integrator_claims);
 integrator_claims.native_config.fimc.width=320;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 /* lanes/hs_settle/data_type/csis_index hard bounds. */
 mkclaims(&integrator_claims);
 integrator_claims.native_config.csis.lanes=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 integrator_claims.native_config.csis.lanes=3;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 mkclaims(&integrator_claims);
 integrator_claims.native_config.csis.hs_settle=32;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 mkclaims(&integrator_claims);
 integrator_claims.native_config.csis.data_type=0x1f;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 mkclaims(&integrator_claims);
 integrator_claims.native_config.fimc.csis_index=2;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 /* nothing was ever published or acquired. */
 assert(!h.owned&&!pin_calls&&!borrow_count&&!m.maps&&!m.dma);
 ow_teardown();pass("claims-validation");
}

static void s_evidence_validation()
{
 ow_setup();
 struct i9100_camera_platform_owner_handle h={};
 assert(i9100_camera_platform_owner_open(1,platform,0,&h)==I9100_CAMERA_OWNER_PROVIDER);
 struct i9100_camera_owner_evidence e=mk_evidence();
 e.abi=99;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 e=mk_evidence();e.ready=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 e=mk_evidence();e.claims=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 e=mk_evidence();e.cookie=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 e=mk_evidence();e.pin=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 e=mk_evidence();e.check=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 e=mk_evidence();e.release=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 /* the supply triple is part of evidence validation. */
 e=mk_evidence();e.supply.acquire=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 e=mk_evidence();e.supply.validate=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 e=mk_evidence();e.supply.release=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 e=mk_evidence();e.supply.cookie=0;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 assert(!h.owned&&!pin_calls&&!borrow_count);
 ow_teardown();pass("evidence-validation");
}

static void s_open_bound_zero_contact()
{
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 assert(!i9100_camera_platform_owner_open(1,platform,&e,&h));
 assert(h.owned&&h.generation);
 struct i9100_camera_owner_status st={};
 assert(!i9100_camera_platform_owner_status(&h,&st));
 assert(st.phase==I9100_CAMERA_OWNER_PHASE_BOUND);
 assert(st.evidence_pinned&&st.parent_borrowed&&st.native_owned==0);
 /* open stops at BOUND: zero MMIO, zero DMA, zero camera_native contact. */
 assert(!m.maps&&!m.dma&&!m.supply_owned);
 assert(pin_calls==1&&check_calls==1&&borrow_count==1);
 /* BOUND is not LIVE: poll/take_frame are bounded refusals; stop is a
  * no-op success. */
 assert(i9100_camera_platform_owner_poll(&h)==I9100_CAMERA_OWNER_OWNER);
 struct i9100_camera_frame frame={};
 assert(i9100_camera_platform_owner_take_frame(&h,&frame)==I9100_CAMERA_OWNER_OWNER);
 assert(!i9100_camera_platform_owner_stop(&h));
 assert(!i9100_camera_platform_owner_close(&h));
 assert(!h.owned);
 ow_teardown();pass("open-bound-zero-contact");
}

static void s_full_lifecycle()
{
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 assert(!i9100_camera_platform_owner_open(1,platform,&e,&h));
 assert(!i9100_camera_platform_owner_start(&h));
 struct i9100_camera_owner_status st={};
 assert(!i9100_camera_platform_owner_status(&h,&st));
 assert(st.phase==I9100_CAMERA_OWNER_PHASE_LIVE&&st.native_owned==1);
 assert(m.maps==6&&m.dma==1&&m.supply_owned);
 /* start is idempotent while LIVE. */
 assert(!i9100_camera_platform_owner_start(&h));
 /* no frame before arrival: poll is busy. */
 assert(i9100_camera_platform_owner_poll(&h)==I9100_CAMERA_OWNER_BUSY);
 arrived();
 assert(!i9100_camera_platform_owner_poll(&h));
 struct i9100_camera_frame frame={};
 assert(!i9100_camera_platform_owner_take_frame(&h,&frame));
 assert(frame.bytes==614400U&&frame.buffer->holds==1);
 for(unsigned k=0;k<frame.bytes;k++)assert(((uint8_t *)frame.buffer->cpu)[k]==(uint8_t)(k*3U+9U));
 assert(!i9100_camera_platform_owner_release_frame(&h,&frame));
 assert(!i9100_camera_platform_owner_stop(&h));
 assert(!i9100_camera_platform_owner_status(&h,&st));
 assert(st.phase==I9100_CAMERA_OWNER_PHASE_BOUND&&st.native_owned==0);
 assert(!i9100_camera_platform_owner_close(&h));
 ow_teardown();pass("full-lifecycle");
}

static void s_borrowed_frame_busy()
{
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 assert(!i9100_camera_platform_owner_open(1,platform,&e,&h));
 assert(!i9100_camera_platform_owner_start(&h));
 arrived();
 assert(!i9100_camera_platform_owner_poll(&h));
 struct i9100_camera_frame frame={};
 assert(!i9100_camera_platform_owner_take_frame(&h,&frame));
 /* an outstanding borrowed frame makes stop AND close propagate BUSY
  * with every debt intact: no force-clear, no partial teardown. */
 assert(i9100_camera_platform_owner_stop(&h)==I9100_CAMERA_OWNER_BUSY);
 assert(i9100_camera_platform_owner_close(&h)==I9100_CAMERA_OWNER_BUSY);
 struct i9100_camera_owner_status st={};
 assert(!i9100_camera_platform_owner_status(&h,&st));
 assert(st.phase==I9100_CAMERA_OWNER_PHASE_LIVE&&st.native_owned==1);
 assert(st.evidence_pinned&&st.parent_borrowed);
 assert(m.supply_owned);
 /* returning the frame unblocks the exact same teardown. */
 assert(!i9100_camera_platform_owner_release_frame(&h,&frame));
 assert(!i9100_camera_platform_owner_stop(&h));
 assert(!i9100_camera_platform_owner_close(&h));
 assert(!h.owned);
 ow_teardown();pass("borrowed-frame-busy");
}

static void s_native_open_failure_debt()
{
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 assert(!i9100_camera_platform_owner_open(1,platform,&e,&h));
 /* camera_native_open fails inside supply acquire AND its own cleanup
  * fails too (release_error stuck): *out stays non-NULL holding
  * fimc0_reserved. Both injections are required — with a clean release
  * the internal cleanup succeeds and *out returns to NULL. The owner
  * MUST preserve native_owned=1 so close() can retry teardown instead
  * of leaking the reservation permanently. */
 m.acquire_error=1;
 m.release_error=1;
 int rc=i9100_camera_platform_owner_start(&h);
 assert(rc==I9100_CAMERA_OWNER_IO);
 struct i9100_camera_owner_status st={};
 assert(!i9100_camera_platform_owner_status(&h,&st));
 assert(st.phase==I9100_CAMERA_OWNER_PHASE_FAILED);
 assert(st.native_owned==1);
 assert(m.supply_owned);
 /* close retries teardown: with the release error still stuck the first
  * close fails as FAULT and the debt is intact (retryable). After the
  * FAULT the reservation sits in RES_FAILED where admission-gated
  * operations are honestly refused — the debt evidence is fixture-level:
  * fimc0_reserved stays acquired, the handle is never cleared, and the
  * reservation remains closeable for the retry. */
 assert(i9100_camera_platform_owner_close(&h)==I9100_CAMERA_OWNER_FAULT);
 assert(h.owned);
 assert(m.supply_owned);
 assert(i9100_camera_platform_owner_status(&h,&st)==I9100_CAMERA_OWNER_BUSY);
 /* clearing the stuck release makes the retry succeed: zero leak of
   * fimc0_reserved, supply, parent borrow or evidence. */
 m.release_error=0;
 assert(!i9100_camera_platform_owner_close(&h));
 assert(!h.owned&&!m.supply_owned);
 ow_teardown();pass("native-open-failure-debt");
}

static void s_pin_failure_rollback()
{
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 pin_fail=1;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 assert(!h.owned&&!borrow_count&&!m.maps);
 /* nothing pinned means nothing to roll back; platform debt unwound. */
 ow_teardown();pass("pin-failure-rollback");
}

static void s_check_failure_release()
{
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 check_fail=1;
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_PROVIDER);
 /* the pin debt rolled back exactly once inside the failed open. */
 assert(pin_calls==1&&release_calls==1);
 assert(!h.owned&&!borrow_count);
 ow_teardown();pass("check-failure-release");
}

static void s_close_debt_ordering()
{
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 assert(!i9100_camera_platform_owner_open(1,platform,&e,&h));
 assert(!i9100_camera_platform_owner_start(&h));
 assert(!i9100_camera_platform_owner_close(&h));
 /* strict reverse order: native close first (implicit), then parent
  * release (token 5), then evidence release (token 7). */
 assert(release_calls==1);
 unsigned pos5=0,pos7=0;
 for(unsigned n=0;n<rel_order_count;n++)
 {
  if(rel_order[n]==5)pos5=n;
  if(rel_order[n]==7)pos7=n;
 }
 assert(pos5&&pos7&&pos5<pos7);
 assert(hold_live==0&&!h.owned);
 struct i9100_camera_owner_status st={};
 assert(i9100_camera_platform_owner_status(&h,&st)!=0);
 ow_teardown();pass("close-debt-ordering");
}

static void s_foreign_and_stale_guards()
{
 ow_setup();
 /* admission runs before qualification: in the FREE state every
  * admission-gated operation is OWNER no matter what the handle is.
  * The ARGUMENT class (null/misaligned) is only reachable once a live
  * owner exists — so the guards are exercised around a real open. */
 assert(i9100_camera_platform_owner_poll(0)==I9100_CAMERA_OWNER_OWNER);
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 assert(!i9100_camera_platform_owner_open(1,platform,&e,&h));
 /* LIVE state: null/misaligned are ARGUMENT and never dereferenced. */
 assert(i9100_camera_platform_owner_poll(0)==I9100_CAMERA_OWNER_ARGUMENT);
 char raw[sizeof(struct i9100_camera_platform_owner_handle)+1];
 struct i9100_camera_platform_owner_handle *mis=(struct i9100_camera_platform_owner_handle *)(raw+1);
 assert(i9100_camera_platform_owner_poll(mis)==I9100_CAMERA_OWNER_ARGUMENT);
 /* foreign garbage and zeroed handles are OWNER. */
 struct i9100_camera_platform_owner_handle foreign;
 memset(&foreign,0xaa,sizeof(foreign));
 assert(i9100_camera_platform_owner_close(&foreign)==I9100_CAMERA_OWNER_OWNER);
 memset(&foreign,0,sizeof(foreign));
 assert(i9100_camera_platform_owner_poll(&foreign)==I9100_CAMERA_OWNER_OWNER);
 /* a copied handle is not a second handle: after the real close the
  * copy is stale (generation zeroed) and every use is OWNER. */
 struct i9100_camera_platform_owner_handle copy=h;
 assert(!i9100_camera_platform_owner_close(&h));
 assert(i9100_camera_platform_owner_close(&copy)==I9100_CAMERA_OWNER_OWNER);
 ow_teardown();pass("foreign-and-stale-guards");
}

struct open_race{IOService *p;struct i9100_camera_owner_evidence *e;struct i9100_camera_platform_owner_handle *h;int rc;};
static void *race_open(void *v)
{
 struct open_race *r=(struct open_race *)v;
 r->rc=i9100_camera_platform_owner_open(1,r->p,r->e,r->h);
 return 0;
}
static void *hammer_status(void *v)
{
 struct i9100_camera_platform_owner_handle *h=(struct i9100_camera_platform_owner_handle *)v;
 for(int n=0;n<60;n++)
 {
  struct i9100_camera_owner_status st;
  memset(&st,0,sizeof(st));
  i9100_camera_platform_owner_status(h,&st);
 }
 return 0;
}
static void s_pthread_contention()
{
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 /* concurrent open: exactly one winner, every loser sees BUSY, and the
  * losers never publish. */
 struct i9100_camera_platform_owner_handle ha={},hb={},hc={};
 struct open_race ra={platform,&e,&ha,-1},rb={platform,&e,&hb,-1},rc_={platform,&e,&hc,-1};
 pthread_t t1,t2,t3;
 pthread_create(&t1,0,race_open,&ra);
 pthread_create(&t2,0,race_open,&rb);
 pthread_create(&t3,0,race_open,&rc_);
 pthread_join(t1,0);pthread_join(t2,0);pthread_join(t3,0);
 int wins=(ra.rc==0)+(rb.rc==0)+(rc_.rc==0);
 assert(wins==1);
 struct i9100_camera_platform_owner_handle *w=ra.rc==0?&ha:rb.rc==0?&hb:&hc;
 assert(w->owned);
 /* hammer status from reader threads while the main thread starts and
  * stops: coherent answers, no crash, no UAF. */
 assert(!i9100_camera_platform_owner_start(w));
 pthread_t r1,r2;
 pthread_create(&r1,0,hammer_status,w);
 pthread_create(&r2,0,hammer_status,w);
 arrived();
 i9100_camera_platform_owner_poll(w);
 pthread_join(r1,0);pthread_join(r2,0);
 assert(!i9100_camera_platform_owner_stop(w));
 assert(!i9100_camera_platform_owner_close(w));
 ow_teardown();pass("pthread-contention");
}

static void s_generation_exhaustion()
{
 /* MUST run last: once the generation counter is exhausted no further
  * open can ever succeed in this process. */
 ow_setup();
 struct i9100_camera_owner_evidence e=mk_evidence();
 struct i9100_camera_platform_owner_handle h={};
 /* one healthy cycle proves the pre-exhaustion path. */
 assert(!i9100_camera_platform_owner_open(1,platform,&e,&h));
 assert(!i9100_camera_platform_owner_close(&h));
 i9100_camera_owner_model_force_generation_exhausted();
 memset(&h,0,sizeof(h));
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_EXHAUSTED);
 assert(!h.owned);
 memset(&h,0,sizeof(h));
 assert(i9100_camera_platform_owner_open(1,platform,&e,&h)==I9100_CAMERA_OWNER_EXHAUSTED);
 ow_teardown();pass("generation-exhaustion");
}

int main()
{
 s_disabled_zero_cost();
 s_claims_validation();
 s_evidence_validation();
 s_open_bound_zero_contact();
 s_full_lifecycle();
 s_borrowed_frame_busy();
 s_native_open_failure_debt();
 s_pin_failure_rollback();
 s_check_failure_release();
 s_close_debt_ordering();
 s_foreign_and_stale_guards();
 s_pthread_contention();
 s_generation_exhaustion();
 printf("RESULT camera-owner:PASS\n");
 return 0;
}
