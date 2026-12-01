/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only composition of the real ALS provider bridge over the real
 * ALS platform owner + six-module native chain + SHA-bound electrical
 * harness. The owner-test fixture (alsn slave model, gpio-view wiring,
 * native parent hold pairing) is compiled into this TU via the
 * main-rename include; the bridge orchestration (register/start/status/
 * service_retain/close/unregister/boot) is tested with a counted provider
 * descriptor fixture. No production als installation, no auto-brightness
 * hook, no GPK2 pin 7 contact at any time. */
#pragma push_macro("main")
#undef main
#define main als_owner_reference_main
#include "i9100_als_platform_owner_test.cpp"
#undef main
#pragma pop_macro("main")
#include "i9100_als_provider_bridge.h"
#include <pthread.h>
#include <string.h>

/* ---- boot-arg shim: only i9100als is defined in this harness ---- */
static unsigned bootarg_als_value,bootarg_als_present;
extern "C" int PE_parse_boot_argn(const char *key,void *out,int length)
{
 assert(length==(int)sizeof(unsigned));
 if(!strcmp(key,"i9100als")){*(unsigned *)out=bootarg_als_value;return bootarg_als_present;}
 return 0;
}

/* ---- provider descriptor fixture (distinct from owner evidence counters) ---- */
static unsigned bp_pin_calls,bp_check_calls,bp_precheck_calls,bp_release_calls,bp_retain_calls,bp_prelease_calls;
static int bp_pin_fail,bp_check_fail,bp_precheck_verdict,bp_release_fail,bp_retain_fail,bp_prelease_fail;
static unsigned bp_order[16],bp_order_count;
static int dp_pin(void *){bp_pin_calls++;bp_order[bp_order_count++]=1;return bp_pin_fail?-1:0;}
static int dp_check(void *,const struct i9100_als_native_config *c)
{
 bp_check_calls++;
 /* the bridge must hand its PRIVATE config copy down, never the
  * integrator storage. */
 assert(c!=&integrator_cfg);
 return bp_check_fail?-1:0;
}
static int dp_precheck(void *,const struct i9100_i2c_split_pins *pins)
{
 bp_precheck_calls++;
 assert(pins&&pins->sda_pin==2&&pins->scl_pin==2);
 return bp_precheck_verdict;
}
static int dp_release(void *){bp_release_calls++;bp_order[bp_order_count++]=3;return bp_release_fail?-1:0;}
static int dp_retain(void *){bp_retain_calls++;return bp_retain_fail?-1:0;}
static int dp_prelease(void *){bp_prelease_calls++;bp_order[bp_order_count++]=4;return bp_prelease_fail?-1:0;}

static struct i9100_als_provider_descriptor descriptor;
static struct i9100_als_provider_registration registration;
static struct i9100_als_provider_bridge_status bridge_status;

/* mirror of the owner happy-path slave arming: the electrical slave must
 * answer on the split pins for the bitbang chain to reach LIVE. */
static void arm_slave()
{
 alsn.active=1;alsn.slave=1;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPK3;alsn.scl_pin=2;
 alsn.data_ara=0x5a;alsn.data_lsb=0x34;alsn.data_msb=0x12;alsn.nack_address_at=~0U;
}

static void br_setup(int synth)
{
 ow_setup(synth);
 bp_pin_calls=bp_check_calls=bp_precheck_calls=bp_release_calls=bp_retain_calls=bp_prelease_calls=0;
 bp_pin_fail=bp_check_fail=bp_precheck_verdict=bp_release_fail=bp_retain_fail=bp_prelease_fail=0;
 bp_order_count=0;memset(bp_order,0,sizeof(bp_order));
 bootarg_als_value=0;bootarg_als_present=0;
 memset(&descriptor,0,sizeof(descriptor));
 descriptor.abi=I9100_ALS_PROVIDER_BRIDGE_ABI;descriptor.size=sizeof(descriptor);
 descriptor.type=1;descriptor.ready=1;
 descriptor.native_config=&integrator_cfg;
 descriptor.cookie=(void *)0xa15ced;
 descriptor.provider_retain=dp_retain;
 descriptor.evidence_pin=dp_pin;descriptor.evidence_check=dp_check;
 descriptor.gpio2_precheck=dp_precheck;
 descriptor.evidence_release=dp_release;descriptor.provider_release=dp_prelease;
 memset(&registration,0,sizeof(registration));
 memset(&bridge_status,0,sizeof(bridge_status));
}
static void br_teardown()
{
 disarm();
 ow_teardown();
}
static void bpass(const char *n){printf("PASS als-bridge %s\n",n);fflush(stdout);}

/* ---------- scenarios ---------- */

static void t_br_register_validation()
{
 br_setup(0);
 struct i9100_als_provider_registration r;
 memset(&r,0,sizeof(r));
 /* disabled registration is refused before any provider contact. */
 assert(i9100_als_provider_bridge_register(0,&descriptor,&r)==I9100_ALS_BRIDGE_DISABLED);
 assert(!bp_retain_calls);
 /* handle problems are ARGUMENT; descriptor problems are PROVIDER. */
 assert(i9100_als_provider_bridge_register(1,&descriptor,0)==I9100_ALS_BRIDGE_ARGUMENT);
 assert(i9100_als_provider_bridge_register(1,0,&r)==I9100_ALS_BRIDGE_PROVIDER);
 descriptor.abi=999;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 descriptor.abi=I9100_ALS_PROVIDER_BRIDGE_ABI;
 descriptor.size=4;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 descriptor.size=sizeof(descriptor);
 descriptor.type=0;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 descriptor.type=1;
 descriptor.ready=0;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 descriptor.ready=1;
 descriptor.native_config=0;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 descriptor.native_config=&integrator_cfg;
 descriptor.cookie=0;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 descriptor.cookie=(void *)0xa15ced;
 descriptor.evidence_pin=0;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 descriptor.evidence_pin=dp_pin;
 descriptor.gpio2_precheck=0;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 descriptor.gpio2_precheck=dp_precheck;
 descriptor.provider_release=0;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 descriptor.provider_release=dp_prelease;
 /* config validation: schema, exact split pins, distinct banks, bounded
  * half-bit time and poll bound. */
 integrator_cfg.schema=0x414c534eU+1;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 integrator_cfg.schema=I9100_ALS_NATIVE_SCHEMA;
 integrator_cfg.pins.sda_pin=7;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 integrator_cfg.pins.sda_pin=2;
 integrator_cfg.pins.scl_pin=3;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 integrator_cfg.pins.scl_pin=2;
 integrator_cfg.pins.scl_bank=integrator_cfg.pins.sda_bank;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 integrator_cfg.pins.scl_bank=I9100_GPK3;
 integrator_cfg.half_us=0;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 integrator_cfg.half_us=99;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 integrator_cfg.half_us=5;
 integrator_cfg.poll_bound=0;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 integrator_cfg.poll_bound=999;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 integrator_cfg.poll_bound=32;
 /* nothing was ever published through all the rejections. */
 assert(!r.self&&!r.owned&&!bp_retain_calls);
 /* a clean registration succeeds exactly once with one retain. */
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&r));
 assert(r.self==(uintptr_t)&r&&r.owned==1&&r.generation);
 assert(bp_retain_calls==1);
 assert(!i9100_als_provider_bridge_unregister(&r));
 assert(!r.self&&!r.owned);
 assert(bp_prelease_calls==1);
 br_teardown();
 bpass("register-validation");
}

static void t_br_full_lifecycle()
{
 br_setup(1);
 arm_slave();
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&registration));
 assert(!i9100_als_provider_bridge_start(&registration,platform));
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_als_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_ALS_BRIDGE_PHASE_LIVE);
 assert(bridge_status.provider_retained==1&&bridge_status.owner_owned==1);
 assert(bridge_status.evidence_pinned==1&&bridge_status.parent_borrowed==1&&bridge_status.native_owned==1);
 assert(bridge_status.precheck_calls==1&&bridge_status.precheck_refusals==0);
 assert(bp_precheck_calls==1&&bp_pin_calls==1&&bp_check_calls==1);
 /* service_retain is the honest null at every phase: the owner exposes no
  * IOService and the bridge never fabricates one. */
 assert(!i9100_als_provider_bridge_service_retain(&registration));
 assert(!i9100_als_provider_bridge_close(&registration));
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_als_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_ALS_BRIDGE_PHASE_REGISTERED);
 assert(!i9100_als_provider_bridge_service_retain(&registration));
 assert(!i9100_als_provider_bridge_unregister(&registration));
 assert(!registration.self&&!registration.owned);
 assert(bp_release_calls==1&&bp_prelease_calls==1);
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(i9100_als_provider_bridge_status(&registration,&bridge_status)==I9100_ALS_BRIDGE_OWNER);
 br_teardown();
 bpass("full-lifecycle");
}

static void t_br_boot_orchestration()
{
 br_setup(1);
 arm_slave();
 /* absent boot-arg: disabled, zero provider contact. */
 bootarg_als_present=0;bootarg_als_value=0;
 assert(i9100_als_provider_bridge_boot(platform)==I9100_ALS_BRIDGE_DISABLED);
 /* present but zero: disabled. */
 bootarg_als_present=1;bootarg_als_value=0;
 assert(i9100_als_provider_bridge_boot(platform)==I9100_ALS_BRIDGE_DISABLED);
 /* any other value is malformed, never guessed. */
 bootarg_als_value=2;
 assert(i9100_als_provider_bridge_boot(platform)==I9100_ALS_BRIDGE_BOOT_MALFORMED);
 bootarg_als_value=0xffffffffU;
 assert(i9100_als_provider_bridge_boot(platform)==I9100_ALS_BRIDGE_BOOT_MALFORMED);
 /* valid flag with null platform is an argument error. */
 bootarg_als_value=1;
 assert(i9100_als_provider_bridge_boot(0)==I9100_ALS_BRIDGE_ARGUMENT);
 /* valid flag without registration: NO_PROVIDER, and boot never installs
  * a provider implicitly. */
 assert(i9100_als_provider_bridge_boot(platform)==I9100_ALS_BRIDGE_NO_PROVIDER);
 assert(!bp_retain_calls);
 /* with a registration the boot drives the real start chain. */
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&registration));
 assert(!i9100_als_provider_bridge_boot(platform));
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_als_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_ALS_BRIDGE_PHASE_LIVE);
 /* booting when already LIVE is a success no-op: precheck is not rerun. */
 assert(!i9100_als_provider_bridge_boot(platform));
 assert(bp_precheck_calls==1);
 assert(!i9100_als_provider_bridge_close(&registration));
 assert(!i9100_als_provider_bridge_unregister(&registration));
 br_teardown();
 bpass("boot-orchestration");
}

static void t_br_precheck_refusal_debt()
{
 br_setup(1);
 arm_slave();
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&registration));
 bp_precheck_verdict=-7;
 assert(i9100_als_provider_bridge_start(&registration,platform)==I9100_ALS_BRIDGE_OWNER);
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_als_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_ALS_BRIDGE_PHASE_FAILED);
 assert(bridge_status.owner_error==I9100_ALS_OWNER_GPIO2);
 assert(bridge_status.precheck_calls==1&&bridge_status.precheck_refusals==1);
 /* exactly one precheck, zero retry; the native chain never started so no
  * bitbang ever reached GPK2/GPK3 (and GPK2 pin 7 is never touched at
  * all - the harness reserved-mask faulting would have caught it). */
 assert(bp_precheck_calls==1);
 assert(!alsn.received_count);
 /* start from FAILED is busy, not a hidden retry. */
 assert(i9100_als_provider_bridge_start(&registration,platform)==I9100_ALS_BRIDGE_BUSY);
 assert(bp_precheck_calls==1);
 /* the debt is real and close settles it exactly once. */
 assert(!i9100_als_provider_bridge_close(&registration));
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_als_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_ALS_BRIDGE_PHASE_REGISTERED);
 /* after close the verdict can heal: a fresh start reruns precheck once. */
 bp_precheck_verdict=0;
 assert(!i9100_als_provider_bridge_start(&registration,platform));
 assert(bp_precheck_calls==2);
 assert(!i9100_als_provider_bridge_close(&registration));
 assert(!i9100_als_provider_bridge_unregister(&registration));
 br_teardown();
 bpass("precheck-refusal-debt");
}

static void t_br_pin_failure_zero_gpio()
{
 br_setup(1);
 arm_slave();
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&registration));
 /* evidence pin failure happens inside open: the owner stops at the
  * failing verb, which proves open never reaches toward GPK2 - precheck
  * is never even consulted and the slave sees zero traffic. */
 bp_pin_fail=1;
 assert(i9100_als_provider_bridge_start(&registration,platform)==I9100_ALS_BRIDGE_OWNER);
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_als_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_ALS_BRIDGE_PHASE_FAILED);
 assert(bp_precheck_calls==0);
 assert(!alsn.received_count);
 assert(!i9100_als_provider_bridge_close(&registration));
 assert(!i9100_als_provider_bridge_unregister(&registration));
 br_teardown();
 bpass("pin-failure-zero-gpio");
}

static void t_br_check_failure_release()
{
 br_setup(1);
 arm_slave();
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&registration));
 bp_check_fail=1;
 assert(i9100_als_provider_bridge_start(&registration,platform)==I9100_ALS_BRIDGE_OWNER);
 /* the pin debt must be rolled back: evidence release fired exactly once
  * inside the failed open teardown. */
 assert(bp_pin_calls==1&&bp_release_calls==1);
 assert(!alsn.received_count);
 assert(!i9100_als_provider_bridge_close(&registration));
 assert(!i9100_als_provider_bridge_unregister(&registration));
 br_teardown();
 bpass("check-failure-release");
}

static void t_br_close_unregister_ordering()
{
 br_setup(1);
 arm_slave();
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&registration));
 assert(!i9100_als_provider_bridge_start(&registration,platform));
 unsigned mark=bp_order_count;
 assert(!i9100_als_provider_bridge_close(&registration));
 /* close releases the evidence exactly once; the provider release must
  * NOT happen before unregister. */
 assert(bp_release_calls==1);
 assert(bp_prelease_calls==0);
 assert(!i9100_als_provider_bridge_unregister(&registration));
 assert(bp_prelease_calls==1);
 /* ordering tokens: evidence release (3) strictly before provider
  * release (4) after the close mark. */
 unsigned pos3=0,pos4=0;
 for(unsigned n=mark;n<bp_order_count;n++)
 {
  if(bp_order[n]==3&&!pos3)pos3=n;
  if(bp_order[n]==4&&!pos4)pos4=n;
 }
 assert(pos3&&pos4&&pos3<pos4);
 br_teardown();
 bpass("close-unregister-ordering");
}

static void t_br_register_retain_failure()
{
 br_setup(0);
 bp_retain_fail=1;
 struct i9100_als_provider_registration r;
 memset(&r,0,sizeof(r));
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_PROVIDER);
 /* a failed retain publishes nothing and leaves the bridge FREE. */
 assert(!r.self&&!r.owned);
 memset(&bridge_status,0,sizeof(bridge_status));
 struct i9100_als_provider_registration bogus;
 memset(&bogus,0,sizeof(bogus));
 bogus.self=(uintptr_t)&bogus;bogus.owned=1;bogus.generation=1;
 assert(i9100_als_provider_bridge_status(&bogus,&bridge_status)==I9100_ALS_BRIDGE_OWNER);
 /* and the bridge still accepts a real registration afterwards. */
 bp_retain_fail=0;
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&r));
 assert(!i9100_als_provider_bridge_unregister(&r));
 br_teardown();
 bpass("register-retain-failure");
}

static void t_br_foreign_guards()
{
 br_setup(0);
 /* operation-entry verbs qualify the handle first: null is ARGUMENT.
  * status/service_retain enter through admission, which in FREE state
  * answers OWNER before qualification is ever consulted. */
 assert(i9100_als_provider_bridge_start(0,platform)==I9100_ALS_BRIDGE_ARGUMENT);
 assert(i9100_als_provider_bridge_status(0,&bridge_status)==I9100_ALS_BRIDGE_OWNER);
 assert(i9100_als_provider_bridge_close(0)==I9100_ALS_BRIDGE_ARGUMENT);
 assert(i9100_als_provider_bridge_unregister(0)==I9100_ALS_BRIDGE_ARGUMENT);
 assert(!i9100_als_provider_bridge_service_retain(0));
 /* foreign storage is rejected by qualification as non-owned. */
 struct i9100_als_provider_registration foreign;
 memset(&foreign,0xaa,sizeof(foreign));
 assert(i9100_als_provider_bridge_close(&foreign)==I9100_ALS_BRIDGE_OWNER);
 assert(i9100_als_provider_bridge_unregister(&foreign)==I9100_ALS_BRIDGE_OWNER);
 /* a zeroed never-registered handle is likewise non-owned. */
 memset(&foreign,0,sizeof(foreign));
 assert(i9100_als_provider_bridge_close(&foreign)==I9100_ALS_BRIDGE_OWNER);
 /* a start with null platform is an argument error. */
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&registration));
 assert(i9100_als_provider_bridge_start(&registration,0)==I9100_ALS_BRIDGE_ARGUMENT);
 /* a real handle goes stale after unregister. */
 struct i9100_als_provider_registration stale=registration;
 assert(!i9100_als_provider_bridge_unregister(&registration));
 assert(i9100_als_provider_bridge_start(&stale,platform)==I9100_ALS_BRIDGE_OWNER);
 assert(i9100_als_provider_bridge_close(&stale)==I9100_ALS_BRIDGE_OWNER);
 assert(i9100_als_provider_bridge_unregister(&stale)==I9100_ALS_BRIDGE_OWNER);
 br_teardown();
 bpass("foreign-guards");
}

static void t_br_double_registration()
{
 br_setup(0);
 struct i9100_als_provider_registration r2;
 memset(&r2,0,sizeof(r2));
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&registration));
 /* the bridge is a singleton: a second registration is BUSY and retains
  * nothing. */
 unsigned before=bp_retain_calls;
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r2)==I9100_ALS_BRIDGE_BUSY);
 assert(bp_retain_calls==before);
 assert(!r2.self&&!r2.owned);
 assert(!i9100_als_provider_bridge_unregister(&registration));
 /* after unregister a fresh registration succeeds with a new generation. */
 memset(&r2,0,sizeof(r2));
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&r2));
 assert(r2.generation!=registration.generation||!registration.generation);
 assert(!i9100_als_provider_bridge_unregister(&r2));
 br_teardown();
 bpass("double-registration");
}

static void *hammer_status(void *)
{
 for(int n=0;n<40;n++)
 {
  struct i9100_als_provider_bridge_status st;
  memset(&st,0,sizeof(st));
  i9100_als_provider_bridge_status(&registration,&st);
  i9100_als_provider_bridge_service_retain(&registration);
 }
 return 0;
}
static void *hammer_start(void *)
{
 for(int n=0;n<3;n++)
  i9100_als_provider_bridge_start(&registration,platform);
 return 0;
}
static void t_br_pthread_contention()
{
 br_setup(1);
 arm_slave();
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&registration));
 pthread_t t1,t2,t3;
 pthread_create(&t1,0,hammer_status,0);
 pthread_create(&t2,0,hammer_start,0);
 pthread_create(&t3,0,hammer_status,0);
 pthread_join(t1,0);pthread_join(t2,0);pthread_join(t3,0);
 /* after the hammering the bridge is LIVE (a start won), REGISTERED or
  * FAILED - in every case the state machine answers coherently and close
  * is legal from LIVE/FAILED only. */
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_als_provider_bridge_status(&registration,&bridge_status));
 uint32_t ph=bridge_status.phase;
 assert(ph==I9100_ALS_BRIDGE_PHASE_LIVE||ph==I9100_ALS_BRIDGE_PHASE_REGISTERED||
        ph==I9100_ALS_BRIDGE_PHASE_FAILED);
 if(ph==I9100_ALS_BRIDGE_PHASE_LIVE||ph==I9100_ALS_BRIDGE_PHASE_FAILED)
  assert(!i9100_als_provider_bridge_close(&registration));
 assert(!i9100_als_provider_bridge_unregister(&registration));
 br_teardown();
 bpass("pthread-contention");
}

static void t_br_full_restart_cycle()
{
 br_setup(1);
 arm_slave();
 /* register->start->close->unregister, twice: each cycle is a fresh
  * generation and the provider pins/releases balance exactly. */
 for(int n=0;n<2;n++)
 {
  memset(&registration,0,sizeof(registration));
  assert(!i9100_als_provider_bridge_register(1,&descriptor,&registration));
  assert(!i9100_als_provider_bridge_start(&registration,platform));
  memset(&bridge_status,0,sizeof(bridge_status));
  assert(!i9100_als_provider_bridge_status(&registration,&bridge_status));
  assert(bridge_status.phase==I9100_ALS_BRIDGE_PHASE_LIVE);
  assert(!i9100_als_provider_bridge_close(&registration));
  assert(!i9100_als_provider_bridge_unregister(&registration));
 }
 assert(bp_retain_calls==2&&bp_prelease_calls==2);
 assert(bp_pin_calls==2&&bp_release_calls==2);
 br_teardown();
 bpass("full-restart-cycle");
}

extern "C" void i9100_als_bridge_model_force_generation_exhausted(void);
static void t_br_generation_exhaustion()
{
 /* MUST run last: once the generation counter is exhausted no further
  * registration can ever succeed in this process. */
 br_setup(0);
 struct i9100_als_provider_registration r;
 /* one full healthy cycle proves the pre-exhaustion path. */
 memset(&r,0,sizeof(r));
 assert(!i9100_als_provider_bridge_register(1,&descriptor,&r));
 assert(!i9100_als_provider_bridge_unregister(&r));
 /* force the counter to the compiled limit: the next registration must be
  * refused as GENERATION with nothing published. */
 i9100_als_bridge_model_force_generation_exhausted();
 memset(&r,0,sizeof(r));
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_GENERATION);
 assert(!r.self&&!r.owned);
 /* the refusal is stable: every later attempt fails the same way. */
 memset(&r,0,sizeof(r));
 assert(i9100_als_provider_bridge_register(1,&descriptor,&r)==I9100_ALS_BRIDGE_GENERATION);
 br_teardown();
 bpass("generation-exhaustion");
}

int main(int argc,char **argv)
{
 (void)argc;(void)argv;
 t_br_register_validation();
 t_br_full_lifecycle();
 t_br_boot_orchestration();
 t_br_precheck_refusal_debt();
 t_br_pin_failure_zero_gpio();
 t_br_check_failure_release();
 t_br_close_unregister_ordering();
 t_br_register_retain_failure();
 t_br_foreign_guards();
 t_br_double_registration();
 t_br_pthread_contention();
 t_br_full_restart_cycle();
 t_br_generation_exhaustion();
 printf("RESULT als-bridge:PASS\n");
 return 0;
}
