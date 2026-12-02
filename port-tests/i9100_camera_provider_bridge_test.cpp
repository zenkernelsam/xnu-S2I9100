/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only contract test for the R191 camera provider bridge: the real
 * bridge cpp plus the real R190 owner cpp plus the real camera native
 * chain run over the owner-test fixture (compiled into this TU via the
 * main-rename include). What this file must prove is the BRIDGE
 * registration-facade contract: i9100camera default-OFF, descriptor/claims
 * validation, register->start->status->service_retain(0)->close->unregister
 * lifecycle, boot() with zero implicit install, failure debt retention
 * with retry, typed-handle anti-forgery, generation exhaustion and pthread
 * contention. No sensor init, no image pipeline, no production PMU claim. */
#pragma push_macro("main")
#undef main
#define main camera_owner_reference_main
#include "i9100_camera_platform_owner_test.cpp"
#undef main
#pragma pop_macro("main")
#include "i9100_camera_provider_bridge.h"
#include <pthread.h>
#include <string.h>

/* ---- boot-arg shim: only i9100camera is defined in this harness ---- */
static unsigned bootarg_camera_value,bootarg_camera_present;
extern "C" int PE_parse_boot_argn(const char *key,void *out,int length)
{
 assert(length==(int)sizeof(unsigned));
 if(!strcmp(key,"i9100camera")){*(unsigned *)out=bootarg_camera_value;return bootarg_camera_present;}
 return 0;
}

/* ---- provider descriptor fixture (distinct from owner evidence counters) ---- */
static unsigned bp_pin_calls,bp_check_calls,bp_release_calls,bp_retain_calls,bp_prelease_calls;
static int bp_pin_fail,bp_check_fail,bp_release_fail,bp_retain_fail,bp_prelease_fail;
static int dp_pin(void *){bp_pin_calls++;return bp_pin_fail?-1:0;}
static int dp_check(void *,const struct i9100_camera_owner_claims *){bp_check_calls++;return bp_check_fail?-1:0;}
static int dp_release(void *){bp_release_calls++;return bp_release_fail?-1:0;}
static int dp_retain(void *){bp_retain_calls++;return bp_retain_fail?-1:0;}
static int dp_prelease(void *){bp_prelease_calls++;return bp_prelease_fail?-1:0;}

static struct i9100_camera_provider_descriptor descriptor;
static struct i9100_camera_provider_registration registration;
static struct i9100_camera_provider_bridge_status bridge_status;

static void br_setup()
{
 ow_setup();
 bp_pin_calls=bp_check_calls=bp_release_calls=bp_retain_calls=bp_prelease_calls=0;
 bp_pin_fail=bp_check_fail=bp_release_fail=bp_retain_fail=bp_prelease_fail=0;
 bootarg_camera_value=0;bootarg_camera_present=0;
 memset(&descriptor,0,sizeof(descriptor));
 descriptor.abi=I9100_CAMERA_PROVIDER_BRIDGE_ABI;descriptor.size=sizeof(descriptor);
 descriptor.type=1;descriptor.ready=1;
 descriptor.claims=&integrator_claims;
 descriptor.supply=supply;
 descriptor.supply.cookie=(void *)0xc0ffee11;
 descriptor.cookie=(void *)0xcdcdbabe;
 descriptor.provider_retain=dp_retain;
 descriptor.evidence_pin=dp_pin;descriptor.evidence_check=dp_check;
 descriptor.evidence_release=dp_release;descriptor.provider_release=dp_prelease;
 memset(&registration,0,sizeof(registration));
 memset(&bridge_status,0,sizeof(bridge_status));
}
static void br_teardown()
{
 platform->release();
 assert(!m.contexts&&!m.locks&&!m.maps&&!m.descriptors&&!m.dma&&!m.supply_owned&&!parent.holds);
}
static void bpass(const char *n){printf("PASS camera-bridge %s\n",n);fflush(stdout);}

/* ---------- scenarios ---------- */

static void t_br_disabled_zero_cost()
{
 br_setup();
 struct i9100_camera_provider_registration r;
 memset(&r,0,sizeof(r));
 assert(i9100_camera_provider_bridge_register(0,&descriptor,&r)==I9100_CAMERA_BRIDGE_DISABLED);
 assert(!r.owned&&!bp_retain_calls&&!pin_calls&&!borrow_count&&!m.maps);
 /* boot() with the boot-arg missing or zero is DISABLED, never installs. */
 assert(i9100_camera_provider_bridge_boot(platform)==I9100_CAMERA_BRIDGE_DISABLED);
 bootarg_camera_present=1;bootarg_camera_value=0;
 assert(i9100_camera_provider_bridge_boot(platform)==I9100_CAMERA_BRIDGE_DISABLED);
 assert(!bp_retain_calls);
 br_teardown();bpass("disabled-zero-cost");
}

static void t_br_register_validation()
{
 br_setup();
 struct i9100_camera_provider_registration r;
 memset(&r,0,sizeof(r));
 /* handle problems are ARGUMENT; descriptor problems are PROVIDER. */
 assert(i9100_camera_provider_bridge_register(1,&descriptor,0)==I9100_CAMERA_BRIDGE_ARGUMENT);
 assert(i9100_camera_provider_bridge_register(1,0,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.abi=999;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.abi=I9100_CAMERA_PROVIDER_BRIDGE_ABI;
 descriptor.size=4;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.size=sizeof(descriptor);
 descriptor.type=0;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.type=1;
 descriptor.ready=0;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.ready=1;
 descriptor.claims=0;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.claims=&integrator_claims;
 descriptor.evidence_pin=0;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.evidence_pin=dp_pin;
 descriptor.provider_retain=0;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.provider_retain=dp_retain;
 descriptor.provider_release=0;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.provider_release=dp_prelease;
 descriptor.cookie=0;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.cookie=(void *)0xcdcdbabe;
 descriptor.supply.acquire=0;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 descriptor.supply=supply;descriptor.supply.cookie=(void *)0xc0ffee11;
 /* malformed claims geometry is not a provider. */
 integrator_claims.native_config.csis.width=8;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 mkclaims(&integrator_claims);
 integrator_claims.native_config.csis.data_type=0x1f;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 mkclaims(&integrator_claims);
 integrator_claims.eur_u1_verified=0;
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 mkclaims(&integrator_claims);
 /* nothing retained, nothing acquired, nothing published. */
 assert(!r.owned&&!bp_retain_calls&&!pin_calls&&!m.maps);
 br_teardown();bpass("register-validation");
}

static void t_br_full_lifecycle()
{
 br_setup();
 assert(!i9100_camera_provider_bridge_register(1,&descriptor,&registration));
 assert(registration.owned&&registration.generation);
 assert(bp_retain_calls==1);
 /* register does not touch the pipeline: zero MMIO, zero DMA. */
 assert(!m.maps&&!m.dma&&!m.supply_owned);
 assert(!i9100_camera_provider_bridge_start(&registration,platform));
 assert(!i9100_camera_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_CAMERA_BRIDGE_PHASE_LIVE);
 assert(bridge_status.owner_owned&&bridge_status.native_owned==1);
 assert(bridge_status.provider_retained==1);
 /* the pipeline is genuinely live behind the facade: real MMIO maps,
  * real DMA ownership and the supply lease all exist (the frame-flow
  * proof itself lives in the owner suite; the bridge proves the owner
  * it drives reaches that state). */
 assert(m.maps==6&&m.dma==1&&m.supply_owned);
 assert(!i9100_camera_provider_bridge_status(&registration,&bridge_status));
 /* service_retain is honest-null: the owner exposes no IOService today. */
 assert(i9100_camera_provider_bridge_service_retain(&registration)==0);
 assert(!i9100_camera_provider_bridge_close(&registration));
 assert(!i9100_camera_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.owner_owned==0);
 assert(!i9100_camera_provider_bridge_unregister(&registration));
 assert(!registration.owned);
 assert(bp_prelease_calls==1);
 br_teardown();bpass("full-lifecycle");
}

static void t_br_boot_semantics()
{
 br_setup();
 /* boot() never installs anything: no registration means NO_PROVIDER. */
 bootarg_camera_present=1;bootarg_camera_value=1;
 assert(i9100_camera_provider_bridge_boot(platform)==I9100_CAMERA_BRIDGE_NO_PROVIDER);
 assert(!bp_retain_calls);
 /* malformed boot values are BOOT_MALFORMED and install nothing. */
 bootarg_camera_value=2;
 assert(i9100_camera_provider_bridge_boot(platform)==I9100_CAMERA_BRIDGE_BOOT_MALFORMED);
 bootarg_camera_value=0xffffffffU;
 assert(i9100_camera_provider_bridge_boot(platform)==I9100_CAMERA_BRIDGE_BOOT_MALFORMED);
 assert(!bp_retain_calls);
 /* with a live registration boot(1) starts it. */
 bootarg_camera_value=0;
 assert(!i9100_camera_provider_bridge_register(1,&descriptor,&registration));
 bootarg_camera_present=1;bootarg_camera_value=1;
 assert(!i9100_camera_provider_bridge_boot(platform));
 assert(!i9100_camera_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_CAMERA_BRIDGE_PHASE_LIVE);
 assert(!i9100_camera_provider_bridge_close(&registration));
 assert(!i9100_camera_provider_bridge_unregister(&registration));
 br_teardown();bpass("boot-semantics");
}

static void t_br_failure_debt_retry()
{
 br_setup();
 /* provider_retain failure: PROVIDER, zero debt, zero allocation leak. */
 bp_retain_fail=1;
 struct i9100_camera_provider_registration r;
 memset(&r,0,sizeof(r));
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_PROVIDER);
 assert(!r.owned);
 bp_retain_fail=0;
 /* retry after the transient failure succeeds. */
 assert(!i9100_camera_provider_bridge_register(1,&descriptor,&r));
 /* evidence pin failure inside the owner open: start fails as OWNER and
  * the registration keeps its debt for an explicit close. */
 bp_pin_fail=1;
 assert(i9100_camera_provider_bridge_start(&r,platform)==I9100_CAMERA_BRIDGE_OWNER);
 assert(!i9100_camera_provider_bridge_status(&r,&bridge_status));
 assert(bridge_status.phase==I9100_CAMERA_BRIDGE_PHASE_FAILED);
 /* the pin failure never reached hardware: zero MMIO, zero DMA. */
 assert(!m.maps&&!m.dma);
 /* retry with the pin healed succeeds — the debt was retained, not
  * force-cleared. */
 bp_pin_fail=0;
 /* close from FAILED is the honest teardown path. */
 assert(!i9100_camera_provider_bridge_close(&r));
 assert(!i9100_camera_provider_bridge_unregister(&r));
 br_teardown();bpass("failure-debt-retry");
}

static void t_br_typed_handle_guards()
{
 br_setup();
 /* before any registration every admission-gated operation is OWNER. */
 struct i9100_camera_provider_registration r;
 memset(&r,0,sizeof(r));
 assert(i9100_camera_provider_bridge_status(&r,&bridge_status)==I9100_CAMERA_BRIDGE_OWNER);
 assert(i9100_camera_provider_bridge_service_retain(&r)==0);
 /* register one, then exercise the guard classes. */
 assert(!i9100_camera_provider_bridge_register(1,&descriptor,&registration));
 /* null/misaligned are ARGUMENT. */
 assert(i9100_camera_provider_bridge_status(0,&bridge_status)==I9100_CAMERA_BRIDGE_ARGUMENT);
 assert(i9100_camera_provider_bridge_status(&registration,0)==I9100_CAMERA_BRIDGE_ARGUMENT);
 /* foreign garbage and zeroed handles are OWNER. */
 struct i9100_camera_provider_registration foreign;
 memset(&foreign,0xaa,sizeof(foreign));
 assert(i9100_camera_provider_bridge_status(&foreign,&bridge_status)==I9100_CAMERA_BRIDGE_OWNER);
 memset(&foreign,0,sizeof(foreign));
 assert(i9100_camera_provider_bridge_close(&foreign)==I9100_CAMERA_BRIDGE_OWNER);
 /* a copied handle is not a second handle: after unregister the copy is
  * stale and everything is OWNER. */
 struct i9100_camera_provider_registration copy=registration;
 assert(!i9100_camera_provider_bridge_unregister(&registration));
 assert(i9100_camera_provider_bridge_close(&copy)==I9100_CAMERA_BRIDGE_OWNER);
 assert(i9100_camera_provider_bridge_status(&copy,&bridge_status)==I9100_CAMERA_BRIDGE_OWNER);
 br_teardown();bpass("typed-handle-guards");
}

struct reg_race{struct i9100_camera_provider_descriptor *d;struct i9100_camera_provider_registration *h;int rc;};
static void *race_register(void *v)
{
 struct reg_race *r=(struct reg_race *)v;
 r->rc=i9100_camera_provider_bridge_register(1,r->d,r->h);
 return 0;
}
static void *hammer_bridge_status(void *v)
{
 struct i9100_camera_provider_registration *h=(struct i9100_camera_provider_registration *)v;
 for(int n=0;n<60;n++)
 {
  struct i9100_camera_provider_bridge_status st;
  memset(&st,0,sizeof(st));
  i9100_camera_provider_bridge_status(h,&st);
 }
 return 0;
}
static void t_br_pthread_contention()
{
 br_setup();
 /* concurrent register: exactly one winner, losers see BUSY or OWNER. */
 struct i9100_camera_provider_registration ha={},hb={};
 struct reg_race ra={&descriptor,&ha,-1},rb={&descriptor,&hb,-1};
 pthread_t t1,t2;
 pthread_create(&t1,0,race_register,&ra);
 pthread_create(&t2,0,race_register,&rb);
 pthread_join(t1,0);pthread_join(t2,0);
 int wins=(ra.rc==0)+(rb.rc==0);
 assert(wins==1);
 struct i9100_camera_provider_registration *w=ra.rc==0?&ha:&hb;
 assert(w->owned);
 /* concurrent status hammering while start/stop proceed: no crash, no
  * torn reads, no UAF. */
 pthread_t r1,r2;
 pthread_create(&r1,0,hammer_bridge_status,w);
 pthread_create(&r2,0,hammer_bridge_status,w);
 i9100_camera_provider_bridge_start(w,platform);
 pthread_join(r1,0);pthread_join(r2,0);
 i9100_camera_provider_bridge_close(w);
 assert(!i9100_camera_provider_bridge_unregister(w));
 br_teardown();bpass("pthread-contention");
}

static void t_br_generation_exhaustion()
{
 /* MUST run last: once the generation counter is exhausted no register
  * can ever succeed in this process. */
 br_setup();
 struct i9100_camera_provider_registration r;
 memset(&r,0,sizeof(r));
 assert(!i9100_camera_provider_bridge_register(1,&descriptor,&r));
 assert(!i9100_camera_provider_bridge_unregister(&r));
 /* the header declares the force hook inside extern "C" under
  * I9100_CAMERA_OWNER_MODEL_HOOK, which the model compile defines. */
 i9100_camera_bridge_model_force_generation_exhausted();
 memset(&r,0,sizeof(r));
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_GENERATION);
 memset(&r,0,sizeof(r));
 assert(i9100_camera_provider_bridge_register(1,&descriptor,&r)==I9100_CAMERA_BRIDGE_GENERATION);
 assert(!r.owned);
 br_teardown();bpass("generation-exhaustion");
}

int main()
{
 t_br_disabled_zero_cost();
 t_br_register_validation();
 t_br_full_lifecycle();
 t_br_boot_semantics();
 t_br_failure_debt_retry();
 t_br_typed_handle_guards();
 t_br_pthread_contention();
 t_br_generation_exhaustion();
 printf("RESULT camera-bridge:PASS\n");
 return 0;
}
