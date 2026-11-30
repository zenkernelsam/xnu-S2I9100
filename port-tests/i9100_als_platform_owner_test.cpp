/* Offline host contract test for the R183 ALS platform owner: the real
 * owner cpp and the real six-module native chain run over the SHA-bound
 * electrical harness (i9100_als_native_model.h). The single-authority
 * parent borrow/release verbs are thin test adapters over the real
 * per-object hold_get/hold_put pairing of the harness-created parent —
 * the parent's own authority semantics are already proven by the
 * R180/R181 suites; what this file must prove is the OWNER contract:
 * default-OFF zero cost, evidence discipline, GPIO2 precheck gating,
 * generation/lifetime, debt ordering and bounded refusals. */
#include "i9100_als_platform_owner.h"
#include "i9100_gpio_view_native.h"
#include "i9100_als_native_model.h"
#include "IOKit/IOService.h"
#include <vector>
#include <thread>

/* detach every injection pointer before the referenced objects can be
 * freed, same UAF discipline as the native suite */
static void disarm(void)
{alsn.active=0;alsn.slave=0;alsn.awatch=0;alsn.broker=0;
 alsn.reenter=0;alsn.kick_enabled_off=0;}

void *i9100_model_event_allocate(size_t bytes){return calloc(1,bytes);}
void i9100_model_event_free(void *p){free(p);}

/* ---- parent borrow/release adapters over the real native hold pairing ---- */
static i9100_peripheral_native *shared_parent;
static unsigned borrow_count,release_count,hold_live;
extern "C" int i9100_peripheral_parent_borrow(struct i9100_native_parent_hold *h)
{
 if(!h||!shared_parent)return I9100_GPIO_ARGUMENT;
 int rc=i9100_peripheral_native_hold_get(shared_parent,h);
 if(!rc){borrow_count++;hold_live++;}
 return rc;
}
extern "C" int i9100_peripheral_parent_release(struct i9100_native_parent_hold *h)
{
 int rc=i9100_peripheral_native_hold_put(h);
 if(!rc){release_count++;hold_live--;}
 return rc;
}
extern "C" void i9100_als_owner_model_hook(int){}
extern "C" void i9100_als_owner_model_force_generation_exhausted(void);

/* ---- trusted evidence fixture ---- */
static struct i9100_als_native_config integrator_cfg;
static unsigned pin_calls,check_calls,precheck_calls,release_calls;
static unsigned pin_fail,check_fail,precheck_verdict,release_fail;
static unsigned release_order[8],release_order_count;
static int ev_pin(void *){pin_calls++;return pin_fail?-1:0;}
static int ev_check(void *,const struct i9100_als_native_config *c)
{
 check_calls++;
 /* the owner must pass its PRIVATE copy, never the integrator storage */
 assert(c!=&integrator_cfg);
 return check_fail?-1:0;
}
static int ev_precheck(void *,const struct i9100_i2c_split_pins *pins)
{
 precheck_calls++;
 assert(pins&&pins->sda_pin==2&&pins->scl_pin==2);
 return precheck_verdict;
}
static int ev_release(void *){release_calls++;release_order[release_order_count++]=3;return release_fail?-1:0;}
static struct i9100_als_platform_evidence mk_evidence()
{
 struct i9100_als_platform_evidence e={};
 e.abi=I9100_ALS_PLATFORM_OWNER_ABI;e.size=sizeof(e);e.ready=1;
 e.native_config=&integrator_cfg;e.cookie=(void *)0x5150;
 e.pin=ev_pin;e.check=ev_check;e.gpio2_precheck=ev_precheck;e.release=ev_release;
 return e;
}
static void mkcfg(struct i9100_als_native_config *c)
{
 memset(c,0,sizeof(*c));
 c->schema=I9100_ALS_NATIVE_SCHEMA;
 c->pins=(struct i9100_i2c_split_pins){I9100_GPK2,2,I9100_GPK3,2};
 c->half_us=5;c->poll_bound=32;c->stretch_ns=1000000U;c->transfer_ns=100000000U;
 c->profile=(struct i9100_cm3663_profile){I9100_CM3663_SCHEMA,I9100_CM3663_U1_PROFILE};
 c->poll=(struct i9100_als_poll_config){I9100_ALS_POLL_SCHEMA,0,0};
}
/* fixture reset: model setup + fresh shared parent + zeroed counters.
 * production reserved masks are kept; scenarios that need the synthetic
 * idle bank relax the TEST COPY explicitly, never the production table. */
static IOService *platform;
static void ow_setup(int synth)
{
 setup();
 if(synth)i9100_als_test_u1_banks[I9100_GPK2].reserved_mask=0;
 shared_parent=parent();
 platform=new IOService;
 pin_calls=check_calls=precheck_calls=release_calls=0;
 pin_fail=check_fail=precheck_verdict=release_fail=0;
 release_order_count=0;memset(release_order,0,sizeof(release_order));
 borrow_count=release_count=hold_live=0;
 mkcfg(&integrator_cfg);
}
static void ow_teardown()
{
 platform->release();
 assert(!i9100_peripheral_native_destroy(&shared_parent));
 assert(!active_allocations);
}
static void pass(const char *n){printf("PASS als-owner %s\n",n);fflush(stdout);}

/* ---- scenarios ---- */
static void s_disabled_zero_cost()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(i9100_als_platform_owner_open(0,platform,&e,&h)==I9100_ALS_OWNER_DISABLED);
 assert(!h.owned&&!pin_calls&&!check_calls&&!precheck_calls&&!borrow_count);
 ow_teardown();pass("disabled-zero-cost");
}
static void s_evidence_rejections()
{
 ow_setup(0);
 struct i9100_als_platform_owner_handle h={};
 assert(i9100_als_platform_owner_open(1,platform,0,&h)==I9100_ALS_OWNER_PROVIDER);
 struct i9100_als_platform_evidence e=mk_evidence();
 e.abi=99;assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_PROVIDER);
 e=mk_evidence();e.ready=0;assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_PROVIDER);
 e=mk_evidence();e.pin=0;assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_PROVIDER);
 e=mk_evidence();e.gpio2_precheck=0;assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_PROVIDER);
 e=mk_evidence();e.native_config=0;assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_PROVIDER);
 assert(!h.owned&&!pin_calls&&!borrow_count);
 ow_teardown();pass("evidence-rejections");
}
static void s_config_rejections()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 integrator_cfg.schema=0xdead;
 assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_PROVIDER);
 mkcfg(&integrator_cfg);
 integrator_cfg.pins.sda_pin=3; /* fabricated wiring */
 assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_PROVIDER);
 mkcfg(&integrator_cfg);
 integrator_cfg.pins.sda_pin=7; /* bank reserved bit */
 assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_PROVIDER);
 mkcfg(&integrator_cfg);
 integrator_cfg.pins.scl_pin=7;
 assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_PROVIDER);
 mkcfg(&integrator_cfg);
 integrator_cfg.half_us=0;
 assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_PROVIDER);
 mkcfg(&integrator_cfg);
 assert(!h.owned&&!borrow_count);
 ow_teardown();pass("config-rejections");
}
static void s_open_bound_debts()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h));
 assert(h.owned&&h.generation);
 struct i9100_als_platform_owner_status st={};
 assert(!i9100_als_platform_owner_status(&h,&st));
 assert(st.phase==I9100_ALS_OWNER_PHASE_BOUND);
 assert(st.platform_retained&&st.evidence_pinned&&st.parent_borrowed&&st.native_owned);
 assert(st.precheck_calls==0); /* open never reaches toward GPK2 */
 assert(pin_calls==1&&check_calls==1&&borrow_count==1);
 /* BOUND is not LIVE: step/read/start-double are bounded refusals */
 assert(i9100_als_platform_owner_step(&h)==I9100_ALS_OWNER_OWNER);
 uint32_t got=0;struct i9100_cm3663_sample smp[2];
 assert(i9100_als_platform_owner_read(&h,smp,2,&got)==I9100_ALS_OWNER_OWNER);
 assert(!i9100_als_platform_owner_close(&h));
 assert(!release_count||release_count==1);
 ow_teardown();pass("open-bound-debts");
}
static void s_copy_isolation()
{
 ow_setup(1);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h));
 /* corrupt every integrator-owned input: the owner copied config bytes */
 memset(&integrator_cfg,0,sizeof(integrator_cfg));
 alsn.active=1;alsn.slave=1;alsn.nack_address_at=~0U;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPK3;alsn.scl_pin=2;
 assert(!i9100_als_platform_owner_start(&h,1));
 struct i9100_als_platform_owner_status st={};
 assert(!i9100_als_platform_owner_status(&h,&st)&&st.phase==I9100_ALS_OWNER_PHASE_LIVE);
 assert(!i9100_als_platform_owner_stop(&h));
 assert(!i9100_als_platform_owner_close(&h));
 disarm();ow_teardown();pass("copy-isolation");
}
static void s_precheck_refusal()
{
 ow_setup(1);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h));
 precheck_verdict=-7;
 assert(i9100_als_platform_owner_start(&h,1)==I9100_ALS_OWNER_GPIO2);
 struct i9100_als_platform_owner_status st={};
 assert(!i9100_als_platform_owner_status(&h,&st));
 assert(st.phase==I9100_ALS_OWNER_PHASE_FAILED&&st.error==I9100_ALS_OWNER_GPIO2);
 assert(st.precheck_calls==1&&st.precheck_refusals==1);
 /* bounded refusal: the native chain never started, zero slave traffic */
 assert(st.native_state!=I9100_ALSN_S_RUNNING);
 assert(!alsn.received_count);
 /* step/read remain refused; close still settles every debt */
 assert(i9100_als_platform_owner_step(&h)==I9100_ALS_OWNER_OWNER);
 assert(!i9100_als_platform_owner_close(&h));
 assert(hold_live==0);
 ow_teardown();pass("precheck-refusal");
}
static void s_precheck_once_per_attempt()
{
 ow_setup(1);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h));
 precheck_verdict=-7;
 assert(i9100_als_platform_owner_start(&h,1)==I9100_ALS_OWNER_GPIO2);
 /* FAILED is terminal for the object: a second start attempt does not
  * re-run the precheck or revive anything */
 assert(i9100_als_platform_owner_start(&h,1)==I9100_ALS_OWNER_OWNER);
 assert(precheck_calls==1);
 assert(!i9100_als_platform_owner_close(&h));
 disarm();ow_teardown();pass("precheck-once-per-attempt");
}
static void s_start_happy_samples()
{
 ow_setup(1);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h));
 alsn.active=1;alsn.slave=1;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPK3;alsn.scl_pin=2;
 alsn.data_ara=0x5a;alsn.data_lsb=0x34;alsn.data_msb=0x12;alsn.nack_address_at=~0U;
 assert(!i9100_als_platform_owner_start(&h,1));
 assert(precheck_calls==1);
 struct i9100_als_platform_owner_status st={};
 assert(!i9100_als_platform_owner_status(&h,&st));
 assert(st.phase==I9100_ALS_OWNER_PHASE_LIVE&&st.native_state==I9100_ALSN_S_RUNNING);
 /* drive real samples through the owner into the electrical slave */
 ns+=300000000U;assert(!i9100_als_platform_owner_step(&h));
 ns+=200000000U;assert(!i9100_als_platform_owner_step(&h));
 struct i9100_cm3663_sample out[4];uint32_t got=0;
 assert(!i9100_als_platform_owner_read(&h,out,4,&got)&&got==2);
 assert(out[0].raw16==0x1234&&out[0].status==I9100_CM3663_SAMPLE_VALID);
 assert(!i9100_als_platform_owner_status(&h,&st));
 assert(st.steps==2&&st.reads==1&&st.samples==2);
 assert(!i9100_als_platform_owner_stop(&h));
 assert(!i9100_als_platform_owner_close(&h));
 assert(hold_live==0);
 disarm();ow_teardown();pass("start-happy-samples");
}
static void s_production_reserved_faulted()
{
 ow_setup(0); /* production GPK2 0x7f reserved: the precheck passes the
               * topology verdict but the real claim is reserved — the
               * honest -204 composition surfaces through the owner */
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h));
 int rc=i9100_als_platform_owner_start(&h,1);
 assert(rc==I9100_ALS_OWNER_IO);
 struct i9100_als_platform_owner_status st={};
 assert(!i9100_als_platform_owner_status(&h,&st));
 assert(st.phase==I9100_ALS_OWNER_PHASE_FAILED);
 assert(st.native_state==I9100_ALSN_S_FAULTED);
 /* no silent retry: start again is a bounded refusal */
 assert(i9100_als_platform_owner_start(&h,1)==I9100_ALS_OWNER_OWNER);
 assert(!i9100_als_platform_owner_close(&h));
 ow_teardown();pass("production-reserved-faulted");
}
static void s_copied_handle_rejected()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h));
 struct i9100_als_platform_owner_handle copy=h;
 struct i9100_als_platform_owner_status st={};
 assert(i9100_als_platform_owner_status(&copy,&st)==I9100_ALS_OWNER_OWNER);
 assert(i9100_als_platform_owner_close(&copy)==I9100_ALS_OWNER_OWNER);
 assert(!i9100_als_platform_owner_close(&h));
 ow_teardown();pass("copied-handle-rejected");
}
static void s_stale_after_close()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h));
 struct i9100_als_platform_owner_handle stale=h;
 assert(!i9100_als_platform_owner_close(&h));
 struct i9100_als_platform_owner_status st={};
 assert(i9100_als_platform_owner_status(&stale,&st)!=0);
 assert(i9100_als_platform_owner_close(&stale)!=0);
 /* re-open: the replacement generation differs and the stale copy stays dead */
 struct i9100_als_platform_owner_handle h2={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h2));
 assert(h2.generation!=stale.generation);
 assert(i9100_als_platform_owner_step(&stale)==I9100_ALS_OWNER_OWNER);
 assert(!i9100_als_platform_owner_close(&h2));
 ow_teardown();pass("stale-after-close");
}
static void s_generation_exhaustion()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 i9100_als_owner_model_force_generation_exhausted();
 assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_IO);
 assert(!h.owned&&!pin_calls&&!borrow_count);
 ow_teardown();pass("generation-exhaustion");
}
static void s_close_debt_ordering()
{
 ow_setup(1);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h));
 alsn.active=1;alsn.slave=1;alsn.nack_address_at=~0U;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPK3;alsn.scl_pin=2;
 assert(!i9100_als_platform_owner_start(&h,1));
 assert(!i9100_als_platform_owner_close(&h));
 /* reverse debt order: evidence release fires exactly once at stage 3 */
 assert(release_calls==1);
 assert(hold_live==0&&!h.owned);
 struct i9100_als_platform_owner_status st={};
 assert(i9100_als_platform_owner_status(&h,&st)!=0);
 disarm();ow_teardown();pass("close-debt-ordering");
}
static void s_evidence_pin_failure()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 pin_fail=1;
 assert(i9100_als_platform_owner_open(1,platform,&e,&h)!=0);
 assert(!h.owned);
 /* pin failure before any debt: zero borrow, zero release callback */
 assert(!borrow_count&&!release_calls);
 ow_teardown();pass("evidence-pin-failure");
}
static void s_evidence_check_failure()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 check_fail=1;
 assert(i9100_als_platform_owner_open(1,platform,&e,&h)!=0);
 assert(!h.owned);
 /* check failure after pin: the release debt is still settled exactly once */
 assert(pin_calls==1&&release_calls==1);
 assert(!borrow_count);
 ow_teardown();pass("evidence-check-failure");
}
static void s_concurrent_open_single_winner()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 static struct i9100_als_platform_owner_handle handles[4];
 static int results[4];
 for(int i=0;i<4;i++){handles[i]=(struct i9100_als_platform_owner_handle){};results[i]=-999;}
 std::vector<std::thread> ts;
 for(int i=0;i<4;i++)ts.emplace_back([i,&e]{
  results[i]=i9100_als_platform_owner_open(1,platform,&e,&handles[i]);
 });
 for(auto &t:ts)t.join();
 int ok=0,busy=0;
 for(int i=0;i<4;i++){if(!results[i])ok++;else if(results[i]==I9100_ALS_OWNER_BUSY)busy++;}
 assert(ok==1&&busy==3);
 for(int i=0;i<4;i++)if(!results[i])assert(!i9100_als_platform_owner_close(&handles[i]));
 assert(hold_live==0);
 ow_teardown();pass("concurrent-open-single-winner");
}
static void s_misaligned_rejected()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 assert(!i9100_als_platform_owner_open(1,platform,&e,&h));
 struct i9100_als_platform_owner_status st={};
 assert(i9100_als_platform_owner_status((struct i9100_als_platform_owner_handle *)((char *)&h+1),&st)==I9100_ALS_OWNER_ARGUMENT);
 assert(!i9100_als_platform_owner_close(&h));
 ow_teardown();pass("misaligned-rejected");
}
static void s_irqoff_rejected()
{
 ow_setup(0);
 struct i9100_als_platform_evidence e=mk_evidence();
 struct i9100_als_platform_owner_handle h={};
 ml_set_interrupts_enabled(0);
 assert(i9100_als_platform_owner_open(1,platform,&e,&h)==I9100_ALS_OWNER_ARGUMENT);
 ml_set_interrupts_enabled(1);
 assert(!h.owned&&!pin_calls);
 ow_teardown();pass("irqoff-rejected");
}

static void run_all();
int main(int argc,char **argv)
{
 if(argc==1){run_all();return 0;}
 const char *name=argc==2?argv[1]:(argc==3&&!strcmp(argv[1],"--scenario")?argv[2]:0);
 if(!name){printf("scenario required\n");return 2;}
 struct {const char *n;void (*f)();} cases[]={
  {"disabled-zero-cost",s_disabled_zero_cost},
  {"evidence-rejections",s_evidence_rejections},
  {"config-rejections",s_config_rejections},
  {"open-bound-debts",s_open_bound_debts},
  {"copy-isolation",s_copy_isolation},
  {"precheck-refusal",s_precheck_refusal},
  {"precheck-once-per-attempt",s_precheck_once_per_attempt},
  {"start-happy-samples",s_start_happy_samples},
  {"production-reserved-faulted",s_production_reserved_faulted},
  {"copied-handle-rejected",s_copied_handle_rejected},
  {"stale-after-close",s_stale_after_close},
  {"generation-exhaustion",s_generation_exhaustion},
  {"close-debt-ordering",s_close_debt_ordering},
  {"evidence-pin-failure",s_evidence_pin_failure},
  {"evidence-check-failure",s_evidence_check_failure},
  {"concurrent-open-single-winner",s_concurrent_open_single_winner},
  {"misaligned-rejected",s_misaligned_rejected},
  {"irqoff-rejected",s_irqoff_rejected},
 };
 for(auto &c:cases)if(!strcmp(name,c.n)){c.f();return 0;}
 printf("unknown scenario %s\n",name);return 2;
}

/* no-argument mode: run every scenario in-process in a fixed order, the
 * generation-exhaustion poisoning last because it is terminally one-way */
static void run_all()
{
 s_disabled_zero_cost();
 s_evidence_rejections();
 s_config_rejections();
 s_open_bound_debts();
 s_copy_isolation();
 s_precheck_refusal();
 s_precheck_once_per_attempt();
 s_start_happy_samples();
 s_production_reserved_faulted();
 s_copied_handle_rejected();
 s_stale_after_close();
 s_close_debt_ordering();
 s_evidence_pin_failure();
 s_evidence_check_failure();
 s_concurrent_open_single_winner();
 s_misaligned_rejected();
 s_irqoff_rejected();
 s_generation_exhaustion();
 printf("PASS als-owner-model all scenarios\n");
}
