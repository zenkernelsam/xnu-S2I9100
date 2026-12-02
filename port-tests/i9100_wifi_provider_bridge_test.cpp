/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only composition of the real Wi-Fi provider bridge over the real
 * Wi-Fi platform owner + radio share + bcm worker chain + native parent.
 * The owner-test fixture (SDHCI command engine, bcm wire model, GIC/EINT
 * wiring, WSA fixture) is compiled into this TU via the main-rename include;
 * the bridge orchestration (register/start/status/service_retain/close/
 * unregister/boot) is tested with a counted provider descriptor fixture.
 * No scan, no RF transmission, no production wpa integration. */
#pragma push_macro("main")
#undef main
#define main wifi_owner_reference_main
#include "i9100_wifi_platform_owner_test.cpp"
#undef main
#pragma pop_macro("main")
#include "i9100_wifi_provider_bridge.h"
#include <pthread.h>
#include <string.h>

/* ---- boot-arg shim: only i9100wifi is defined in this harness ---- */
static unsigned bootarg_wifi_value,bootarg_wifi_present;
extern "C" int PE_parse_boot_argn(const char *key,void *out,int length)
{
 assert(length==(int)sizeof(unsigned));
 if(!strcmp(key,"i9100wifi")){*(unsigned *)out=bootarg_wifi_value;return bootarg_wifi_present;}
 return 0;
}

/* ---- provider descriptor fixture (distinct from owner evidence counters) ---- */
static unsigned bp_pin_calls,bp_check_calls,bp_release_calls,bp_retain_calls,bp_prelease_calls;
static int bp_pin_fail,bp_check_fail,bp_release_fail,bp_retain_fail,bp_prelease_fail;
static int dp_pin(void *){bp_pin_calls++;return bp_pin_fail?-1:0;}
static int dp_check(void *,const struct i9100_wifi_owner_claims *){bp_check_calls++;return bp_check_fail?-1:0;}
static int dp_release(void *){bp_release_calls++;return bp_release_fail?-1:0;}
static int dp_retain(void *){bp_retain_calls++;return bp_retain_fail?-1:0;}
static int dp_prelease(void *){bp_prelease_calls++;return bp_prelease_fail?-1:0;}

static struct i9100_wifi_provider_descriptor descriptor;
static struct i9100_wifi_provider_registration registration;
static struct i9100_wifi_provider_bridge_status bridge_status;

static void br_setup()
{
 wf_setup();
 bp_pin_calls=bp_check_calls=bp_release_calls=bp_retain_calls=bp_prelease_calls=0;
 bp_pin_fail=bp_check_fail=bp_release_fail=bp_retain_fail=bp_prelease_fail=0;
 bootarg_wifi_value=0;bootarg_wifi_present=0;
 memset(&descriptor,0,sizeof(descriptor));
 descriptor.abi=I9100_WIFI_PROVIDER_BRIDGE_ABI;descriptor.size=sizeof(descriptor);
 descriptor.type=1;descriptor.ready=1;
 descriptor.claims=&integrator_claims;
 descriptor.firmware=integrator_fw;
 descriptor.nvram=integrator_nvram;
 descriptor.wsa=&wsa_handle;
 descriptor.supply=supplied;
 descriptor.cookie=(void *)0xcdcdbabe;
 descriptor.provider_retain=dp_retain;
 descriptor.evidence_pin=dp_pin;descriptor.evidence_check=dp_check;
 descriptor.evidence_release=dp_release;descriptor.provider_release=dp_prelease;
 memset(&registration,0,sizeof(registration));
 memset(&bridge_status,0,sizeof(bridge_status));
}
static void br_teardown()
{
 wf_teardown();
}
static void bpass(const char *n){printf("PASS wifi-bridge %s\n",n);fflush(stdout);}

/* ---------- scenarios ---------- */

static void t_br_register_validation()
{
 br_setup();
 struct i9100_wifi_provider_registration r;
 memset(&r,0,sizeof(r));
 /* handle problems are ARGUMENT; descriptor problems are PROVIDER. */
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,0)==I9100_WIFI_BRIDGE_ARGUMENT);
 assert(i9100_wifi_provider_bridge_register(1,0,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.abi=999;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.abi=I9100_WIFI_PROVIDER_BRIDGE_ABI;
 descriptor.size=4;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.size=sizeof(descriptor);
 descriptor.type=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.type=1;
 descriptor.ready=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.ready=1;
 descriptor.claims=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.claims=&integrator_claims;
 descriptor.firmware=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.firmware=integrator_fw;
 descriptor.nvram=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.nvram=integrator_nvram;
 descriptor.wsa=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.wsa=&wsa_handle;
 descriptor.evidence_pin=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.evidence_pin=dp_pin;
 descriptor.cookie=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 descriptor.cookie=(void *)0xcdcdbabe;
 /* unreviewed claims are not a provider. */
 integrator_claims.board_data_reviewed=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 integrator_claims.board_data_reviewed=1;
 /* non-U1_LOWEDGE hwake forms are hard rejections, never negotiated. */
 integrator_claims.hwake_form=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 integrator_claims.hwake_form=I9100_WIFI_HWAKE_U1_LOWEDGE+1;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 integrator_claims.hwake_form=I9100_WIFI_HWAKE_U1_LOWEDGE;
 /* unverified eur_u1 wiring is not a provider. */
 integrator_claims.eur_u1_verified=0;
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 integrator_claims.eur_u1_verified=1;
 /* disabled registration is a DISABLED error and touches nothing. */
 memset(&r,0xaa,sizeof(r));
 assert(i9100_wifi_provider_bridge_register(0,&descriptor,&r)==I9100_WIFI_BRIDGE_DISABLED);
 assert(!memcmp(&r,"\xaa\xaa\xaa\xaa",4));
 /* full registration success: exactly one provider retain, no pin yet. */
 memset(&r,0,sizeof(r));
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&r));
 assert(bp_retain_calls==1&&bp_pin_calls==0&&bp_check_calls==0);
 /* a REGISTERED-never-started registration unregisters directly. */
 assert(!i9100_wifi_provider_bridge_unregister(&r));
 assert(bp_prelease_calls==1);
 br_teardown();
 bpass("register-validation");
}

static void t_br_full_lifecycle()
{
 br_setup();
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&registration));
 assert(!i9100_wifi_provider_bridge_start(&registration,platform));
 /* evidence pinned+checked exactly once across the owner open chain. */
 assert(bp_pin_calls==1&&bp_check_calls==1);
 /* status reports the live bridge with the owner chain fully up. */
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_wifi_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_WIFI_BRIDGE_PHASE_LIVE);
 assert(bridge_status.provider_retained==1&&bridge_status.owner_owned==1);
 assert(bridge_status.share_acquired==1&&bridge_status.session_opened==1);
 assert(bridge_status.boot_staged==1&&bridge_status.worker_started==1);
 assert(bridge_status.irq_opened==1&&bridge_status.irq_enabled==0);
 /* honest contract: no IOService is fabricated at any phase. */
 assert(!i9100_wifi_provider_bridge_service_retain(&registration));
 /* close returns the bridge to REGISTERED; evidence released once. */
 assert(!i9100_wifi_provider_bridge_close(&registration));
 assert(bp_release_calls==1);
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_wifi_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_WIFI_BRIDGE_PHASE_REGISTERED);
 assert(!i9100_wifi_provider_bridge_service_retain(&registration));
 assert(!i9100_wifi_provider_bridge_unregister(&registration));
 assert(bp_prelease_calls==1);
 br_teardown();
 bpass("full-lifecycle");
}

static void t_br_boot_orchestration()
{
 br_setup();
 /* no boot-arg at all: DISABLED. */
 assert(i9100_wifi_provider_bridge_boot(platform)==I9100_WIFI_BRIDGE_DISABLED);
 /* i9100wifi=0 explicitly disabled: DISABLED. */
 bootarg_wifi_present=1;bootarg_wifi_value=0;
 assert(i9100_wifi_provider_bridge_boot(platform)==I9100_WIFI_BRIDGE_DISABLED);
 /* malformed value: BOOT_MALFORMED. */
 bootarg_wifi_value=2;
 assert(i9100_wifi_provider_bridge_boot(platform)==I9100_WIFI_BRIDGE_BOOT_MALFORMED);
 /* i9100wifi=1 with no registered provider: NO_PROVIDER, nothing fabricated,
  * and above all no implicit registration happened anywhere. */
 bootarg_wifi_value=1;
 assert(i9100_wifi_provider_bridge_boot(platform)==I9100_WIFI_BRIDGE_NO_PROVIDER);
 assert(!bp_pin_calls&&!bp_retain_calls);
 /* with a registered provider boot drives the real start chain. */
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&registration));
 assert(!i9100_wifi_provider_bridge_boot(platform));
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_wifi_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_WIFI_BRIDGE_PHASE_LIVE);
 assert(bp_pin_calls==1&&bp_check_calls==1);
 /* boot on an already live bridge is the success end state, not contention. */
 assert(!i9100_wifi_provider_bridge_boot(platform));
 assert(!i9100_wifi_provider_bridge_close(&registration));
 assert(!i9100_wifi_provider_bridge_unregister(&registration));
 br_teardown();
 bpass("boot-orchestration");
}

static void t_br_pin_failure_debt_retry()
{
 br_setup();
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&registration));
 bp_pin_fail=1;
 assert(i9100_wifi_provider_bridge_start(&registration,platform)==I9100_WIFI_BRIDGE_OWNER);
 /* the pin callback fired once and failed: the pin was never taken, so no
  * release debt exists; bridge is FAILED and keeps its registration debt. */
 assert(bp_pin_calls==1&&!bp_release_calls);
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_wifi_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_WIFI_BRIDGE_PHASE_FAILED);
 bp_pin_fail=0;
 /* a FAILED bridge cannot restart directly: close first, then start. */
 assert(i9100_wifi_provider_bridge_start(&registration,platform)==I9100_WIFI_BRIDGE_BUSY);
 assert(!i9100_wifi_provider_bridge_close(&registration));
 assert(!i9100_wifi_provider_bridge_start(&registration,platform));
 assert(bp_pin_calls==2&&bp_check_calls==1);
 assert(!i9100_wifi_provider_bridge_close(&registration));
 assert(!i9100_wifi_provider_bridge_unregister(&registration));
 br_teardown();
 bpass("pin-failure-debt-retry");
}

static void t_br_check_failure_release()
{
 br_setup();
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&registration));
 bp_check_fail=1;
 assert(i9100_wifi_provider_bridge_start(&registration,platform)==I9100_WIFI_BRIDGE_OWNER);
 /* pin happened and the owner rollback released it exactly once. */
 assert(bp_pin_calls==1);
 assert(bp_release_calls==1);
 bp_check_fail=0;
 assert(!i9100_wifi_provider_bridge_close(&registration));
 assert(!i9100_wifi_provider_bridge_start(&registration,platform));
 assert(bp_pin_calls==2&&bp_check_calls==2);
 assert(!i9100_wifi_provider_bridge_close(&registration));
 assert(!i9100_wifi_provider_bridge_unregister(&registration));
 br_teardown();
 bpass("check-failure-release");
}

static void t_br_close_unregister_ordering()
{
 br_setup();
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&registration));
 assert(!i9100_wifi_provider_bridge_start(&registration,platform));
 /* unregister of a LIVE registration is contention. */
 assert(i9100_wifi_provider_bridge_unregister(&registration)==I9100_WIFI_BRIDGE_BUSY);
 assert(!i9100_wifi_provider_bridge_close(&registration));
 /* close in REGISTERED (not LIVE/FAILED) is contention. */
 assert(i9100_wifi_provider_bridge_close(&registration)==I9100_WIFI_BRIDGE_BUSY);
 assert(!i9100_wifi_provider_bridge_unregister(&registration));
 /* double unregister: the handle is zeroed, qualify rejects as foreign. */
 assert(i9100_wifi_provider_bridge_unregister(&registration)==I9100_WIFI_BRIDGE_OWNER);
 assert(bp_prelease_calls==1);
 assert(bp_release_calls==1);
 br_teardown();
 bpass("close-unregister-ordering");
}

static void t_br_register_retain_failure()
{
 br_setup();
 bp_retain_fail=1;
 struct i9100_wifi_provider_registration r;
 memset(&r,0,sizeof(r));
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_PROVIDER);
 /* failed registration publishes nothing: the handle stays zeroed and the
  * bridge state returns to FREE so a later registration succeeds. */
 assert(!r.self&&!r.owned);
 bp_retain_fail=0;
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&r));
 assert(bp_retain_calls==2);
 assert(!i9100_wifi_provider_bridge_unregister(&r));
 br_teardown();
 bpass("register-retain-failure");
}

static void t_br_foreign_guards()
{
 br_setup();
 assert(i9100_wifi_provider_bridge_start(0,platform)==I9100_WIFI_BRIDGE_ARGUMENT);
 assert(i9100_wifi_provider_bridge_status(0,&bridge_status)==I9100_WIFI_BRIDGE_OWNER);
 assert(i9100_wifi_provider_bridge_status(&registration,0)==I9100_WIFI_BRIDGE_ARGUMENT);
 assert(!i9100_wifi_provider_bridge_service_retain(0));
 assert(i9100_wifi_provider_bridge_close(0)==I9100_WIFI_BRIDGE_ARGUMENT);
 assert(i9100_wifi_provider_bridge_unregister(0)==I9100_WIFI_BRIDGE_ARGUMENT);
 /* foreign storage is rejected by qualification as non-owned. */
 struct i9100_wifi_provider_registration foreign;
 memset(&foreign,0xaa,sizeof(foreign));
 assert(i9100_wifi_provider_bridge_close(&foreign)==I9100_WIFI_BRIDGE_OWNER);
 assert(i9100_wifi_provider_bridge_unregister(&foreign)==I9100_WIFI_BRIDGE_OWNER);
 assert(i9100_wifi_provider_bridge_status(&foreign,&bridge_status)==I9100_WIFI_BRIDGE_OWNER);
 assert(!i9100_wifi_provider_bridge_service_retain(&foreign));
 /* a zeroed never-registered handle is likewise non-owned. */
 memset(&foreign,0,sizeof(foreign));
 assert(i9100_wifi_provider_bridge_close(&foreign)==I9100_WIFI_BRIDGE_OWNER);
 /* a start with null platform is an argument error. */
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&registration));
 assert(i9100_wifi_provider_bridge_start(&registration,0)==I9100_WIFI_BRIDGE_ARGUMENT);
 assert(!i9100_wifi_provider_bridge_unregister(&registration));
 br_teardown();
 bpass("foreign-guards");
}

static void t_br_double_registration()
{
 br_setup();
 struct i9100_wifi_provider_registration second;
 memset(&second,0,sizeof(second));
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&registration));
 /* a second registration while one is live-registered is contention. */
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&second)==I9100_WIFI_BRIDGE_BUSY);
 /* re-registering the same handle is an argument error. */
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&registration)==I9100_WIFI_BRIDGE_ARGUMENT);
 /* the second handle was never published. */
 assert(!second.self&&!second.owned);
 assert(bp_retain_calls==1);
 assert(!i9100_wifi_provider_bridge_unregister(&registration));
 /* after unregister the bridge is FREE and a fresh registration succeeds. */
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&second));
 assert(!i9100_wifi_provider_bridge_unregister(&second));
 br_teardown();
 bpass("double-registration");
}

/* pthread contention: concurrent start/close/status hammering must never
 * corrupt the state machine - exactly one operation runs at a time. */
static void *hammer_status(void *)
{
 for(int n=0;n<200;n++)
 {
  struct i9100_wifi_provider_bridge_status st;
  i9100_wifi_provider_bridge_status(&registration,&st);
  i9100_wifi_provider_bridge_service_retain(&registration);
 }
 return 0;
}
static void *hammer_start(void *)
{
 for(int n=0;n<3;n++)
  i9100_wifi_provider_bridge_start(&registration,platform);
 return 0;
}
static void t_br_pthread_contention()
{
 br_setup();
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&registration));
 pthread_t t1,t2,t3;
 pthread_create(&t1,0,hammer_status,0);
 pthread_create(&t2,0,hammer_start,0);
 pthread_create(&t3,0,hammer_status,0);
 pthread_join(t1,0);pthread_join(t2,0);pthread_join(t3,0);
 /* after the hammering the bridge is either LIVE (a start won) or REGISTERED
  * or FAILED - in every case the state machine is coherent and close is
  * legal from LIVE/FAILED only. */
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_wifi_provider_bridge_status(&registration,&bridge_status));
 uint32_t ph=bridge_status.phase;
 assert(ph==I9100_WIFI_BRIDGE_PHASE_LIVE||ph==I9100_WIFI_BRIDGE_PHASE_REGISTERED||
        ph==I9100_WIFI_BRIDGE_PHASE_FAILED);
 if(ph==I9100_WIFI_BRIDGE_PHASE_LIVE||ph==I9100_WIFI_BRIDGE_PHASE_FAILED)
  assert(!i9100_wifi_provider_bridge_close(&registration));
 assert(!i9100_wifi_provider_bridge_unregister(&registration));
 br_teardown();
 bpass("pthread-contention");
}

static void t_br_full_restart_cycle()
{
 br_setup();
 /* register->start->close->unregister, twice: each cycle is a fresh
  * generation and the provider pins/releases balance exactly. */
 for(int n=0;n<2;n++)
 {
  memset(&registration,0,sizeof(registration));
  assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&registration));
  assert(!i9100_wifi_provider_bridge_start(&registration,platform));
  assert(!i9100_wifi_provider_bridge_close(&registration));
  /* the core reset re-asserted by the close teardown clears the mailbox
   * event latch on real hardware; the wire model keeps it as a one-shot
   * latch (single-boot test asset), so the fixture reproduces the hardware
   * reset semantic before the next composition. */
  m.event_raised=0;m.mailbox_ack_count=0;m.mailbox_interrupt=0;
  assert(!i9100_wifi_provider_bridge_unregister(&registration));
 }
 assert(bp_retain_calls==2&&bp_prelease_calls==2);
 assert(bp_pin_calls==2&&bp_check_calls==2&&bp_release_calls==2);
 br_teardown();
 bpass("full-restart-cycle");
}

extern "C" void i9100_wifi_bridge_model_force_generation_exhausted(void);
static void t_br_generation_exhaustion()
{
 /* MUST run last: once the generation counter is exhausted no further
  * registration can ever succeed in this process. */
 br_setup();
 struct i9100_wifi_provider_registration r;
 /* one full healthy cycle proves the pre-exhaustion path in this scenario. */
 memset(&r,0,sizeof(r));
 assert(!i9100_wifi_provider_bridge_register(1,&descriptor,&r));
 assert(!i9100_wifi_provider_bridge_unregister(&r));
 /* force the counter to the compiled limit: the next registration must be
  * refused as GENERATION with nothing published. */
 i9100_wifi_bridge_model_force_generation_exhausted();
 memset(&r,0,sizeof(r));
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_GENERATION);
 assert(!r.self&&!r.owned);
 /* the refusal is stable: every later attempt fails the same way. */
 memset(&r,0,sizeof(r));
 assert(i9100_wifi_provider_bridge_register(1,&descriptor,&r)==I9100_WIFI_BRIDGE_GENERATION);
 br_teardown();
 bpass("generation-exhaustion");
}

int main(int argc,char **argv)
{
 bool boot=argc>1&&!strcmp(argv[1],"--boot-chain");
 (void)boot;
 t_br_register_validation();
 t_br_full_lifecycle();
 t_br_boot_orchestration();
 t_br_pin_failure_debt_retry();
 t_br_check_failure_release();
 t_br_close_unregister_ordering();
 t_br_register_retain_failure();
 t_br_foreign_guards();
 t_br_double_registration();
 t_br_pthread_contention();
 t_br_full_restart_cycle();
 t_br_generation_exhaustion();
 printf("RESULT wifi-bridge:PASS\n");
 return 0;
}
