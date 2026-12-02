/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only composition of the real BT provider bridge over the real BT
 * platform owner + radio share + native parent chain. The parent
 * implementation is compiled into this TU via the radio native fixture
 * include; the bridge orchestration (register/start/status/service_retain/
 * close/unregister/boot) is tested with a counted provider descriptor
 * fixture. No production BTServer integration, no physical controller
 * qualification. */
#pragma push_macro("main")
#undef main
#define main radio_native_reference_main
#include "i9100_radio_native_test.cpp"
#undef main
#pragma pop_macro("main")
#include "IOKit/IOService.h"
#include "offline-native-sdk/IOKit/i9100_model_events.h"
#include "i9100_bt_platform_owner.h"
#include "i9100_bt_provider_bridge.h"
#include "i9100_wireless_supply_arbiter.h"
#include <pthread.h>
#include <string.h>
#include <openssl/sha.h>

/* pass-through wrap: bridge lifecycle never drives the UART peer. */
extern "C" int __real_i9100_uart_bt_init(i9100_uart_bluetooth *,const i9100_uart_io *);
extern "C" int __wrap_i9100_uart_bt_init(i9100_uart_bluetooth *u,const i9100_uart_io *io)
{return __real_i9100_uart_bt_init(u,io);}

/* host implementation of the kernel crypto adapter primitive. */
extern "C" int i9100_bcm_fw_kernel_sha256(void *,const void *bytes,uint32_t n,uint8_t digest[32])
{return SHA256((const uint8_t *)bytes,n,digest)?0:-1;}

/* ---- host work-loop machinery (same shape as the owner harness) ---- */
static IOWorkLoop *bt_loop;
static unsigned event_add,event_remove,sleep_calls;
void *i9100_model_event_allocate(size_t n){return allocate()?calloc(1,n):nullptr;}
void i9100_model_event_free(void *p){assert(p&&active_allocations);active_allocations--;free(p);}
IOWorkLoop *IOWorkLoop::workLoop(){bt_loop=new IOWorkLoop;return bt_loop;}
IOReturn IOWorkLoop::addEventSource(IOEventSource *s)
{event_add++;assert(count<4);s->retain();s->setWorkLoop(this);sources[count++]=s;return 0;}
IOReturn IOWorkLoop::removeEventSource(IOEventSource *s)
{event_remove++;unsigned n=0;while(n<count&&sources[n]!=s)n++;assert(n<count);s->setWorkLoop(nullptr);s->release();for(unsigned k=n;k+1<count;k++)sources[k]=sources[k+1];sources[--count]=nullptr;return 0;}
IOReturn IOWorkLoop::runAction(Action f,OSObject *o,void *a,void *b,void *c,void *d)
{assert(interrupts);bool old=gate;gate=true;int result=f(o,a,b,c,d);gate=old;return result;}
void IOEventSource::signalWorkAvailable(){assert(workLoop);workLoop->pending=true;}
void IOWorkLoop::pump(){assert(!gate);thread=gate=true;for(unsigned n=0;n<count;n++)sources[n]->checkForWork();thread=gate=false;}
void IOWorkLoop::tick(){assert(!gate);thread=gate=true;for(unsigned n=0;n<count;n++)if(auto *tm=dynamic_cast<IOTimerEventSource *>(sources[n]))tm->fire();thread=gate=false;}
void IOWorkLoop::free(){assert(!count&&!gate);}
IOReturn IOTimerEventSource::setTimeoutUS(UInt32 us){assert(us>=500U&&us<=10000U);queued=true;return 0;}
void IOSleep(unsigned milliseconds)
{
 assert(milliseconds==1U&&interrupts&&bt_loop&&!bt_loop->gate&&!bt_loop->thread);sleep_calls++;
 ns+=1000000ULL;bt_loop->tick();
}

/* ---- parent borrow shims (unapplied opt-in contract, host harness) ---- */
static i9100_peripheral_native *borrow_parent_instance;
static unsigned borrow_count,release_count;
int i9100_peripheral_parent_borrow(struct i9100_native_parent_hold *h)
{
 if(!h||!borrow_parent_instance)return -1;
 int rc=i9100_peripheral_native_hold_get(borrow_parent_instance,h);
 if(!rc)borrow_count++;
 return rc;
}
extern "C" int i9100_peripheral_parent_release(struct i9100_native_parent_hold *h)
{
 int rc=i9100_peripheral_native_hold_put(h);
 if(!rc)release_count++;
 return rc;
}
extern "C" void i9100_wsa_model_hook(int){}
extern "C" void i9100_bt_owner_model_hook(int){}
extern "C" void i9100_bt_owner_model_force_generation_exhausted(void);

/* ---- boot-arg shim: only i9100bt is defined in this harness ---- */
static unsigned bootarg_bt_value,bootarg_bt_present;
extern "C" int PE_parse_boot_argn(const char *key,void *out,int length)
{
 assert(length==(int)sizeof(unsigned));
 if(!strcmp(key,"i9100bt")){*(unsigned *)out=bootarg_bt_value;return bootarg_bt_present;}
 return 0;
}

/* ---- provider descriptor fixture ---- */
static unsigned pin_calls,check_calls,release_calls,provider_retain_calls,provider_release_calls;
static int pin_fail,check_fail,release_fail,provider_retain_fail,provider_release_fail;
static int ev_pin(void *){pin_calls++;return pin_fail?-1:0;}
static int ev_check(void *,const struct i9100_bt_owner_claims *){check_calls++;return check_fail?-1:0;}
static int ev_release(void *){release_calls++;return release_fail?-1:0;}
static int pv_retain(void *){provider_retain_calls++;return provider_retain_fail?-1:0;}
static int pv_release(void *){provider_release_calls++;return provider_release_fail?-1:0;}

/* ---- WSA fixture (integrator-owned handle, exact storage) ---- */
static struct i9100_wireless_supply_arbiter_handle wsa_handle;
static struct i9100_wsa_claims wsa_claims;
static struct i9100_wsa_evidence wsa_ev;
static unsigned wsa_pin_calls,wsa_check_calls,wsa_poweroff_calls,wsa_release_calls;
static int wsa_poweroff_fail;
static int wsa_opened;
static int wsa_ev_pin(void *){wsa_pin_calls++;return 0;}
static int wsa_ev_check(void *,const struct i9100_wsa_claims *){wsa_check_calls++;return 0;}
static int wsa_ev_poweroff(void *){wsa_poweroff_calls++;return wsa_poweroff_fail?-1:0;}
static int wsa_ev_release(void *){wsa_release_calls++;return 0;}

/* ---- owner claims + firmware + provider descriptor ---- */
static struct i9100_bt_owner_claims integrator_claims;
static uint8_t integrator_hcd[64];
static struct i9100_bt_provider_descriptor descriptor;
static struct i9100_bt_provider_registration registration;
static struct i9100_bt_provider_bridge_status bridge_status;
static IOService *platform;

static void mkclaims(struct i9100_bt_owner_claims *c)
{
 memset(c,0,sizeof(*c));
 c->abi=I9100_BT_OWNER_CLAIMS_ABI;c->size=sizeof(*c);
 c->board_data_reviewed=1;c->lpo_declared=1;
 c->verified_uart_clock_hz=100000000;c->baud=115200;c->fraction=I9100_UART_RAW_FRACTION;
 c->ram_base=0x200000;c->ram_bytes=0x10000;c->launch_address=0x200001;c->timeout_ms=30000;
 c->rom.hci_version=6;c->rom.lmp_version=6;c->rom.hci_revision=1;c->rom.manufacturer=15;c->rom.lmp_subversion=0x4103;
 c->patched.hci_version=6;c->patched.lmp_version=6;c->patched.hci_revision=2;c->patched.manufacturer=15;c->patched.lmp_subversion=0x4103;
 c->eur_u1_verified=1;
 memset(c->hcd_sha256,0x5a,32);
 c->factory_bdaddr_hci[0]=1;c->factory_bdaddr_hci[1]=2;c->factory_bdaddr_hci[2]=3;
 c->factory_bdaddr_hci[3]=4;c->factory_bdaddr_hci[4]=5;c->factory_bdaddr_hci[5]=6;
}

static void br_setup()
{
 setup();
 memset(&supply,0,sizeof(supply));
 platform=new IOService;
 pin_calls=check_calls=release_calls=provider_retain_calls=provider_release_calls=0;
 pin_fail=check_fail=release_fail=provider_retain_fail=provider_release_fail=0;
 wsa_pin_calls=wsa_check_calls=wsa_poweroff_calls=wsa_release_calls=0;
 wsa_poweroff_fail=0;
 memset(&wsa_handle,0,sizeof(wsa_handle));
 wsa_opened=0;
 borrow_count=release_count=0;
 borrow_parent_instance=parent();
 bootarg_bt_value=0;bootarg_bt_present=0;
 mkclaims(&integrator_claims);
 static const uint8_t fw[]={0x4c,0xfc,5,0,0,0x20,0,0xab,0x4e,0xfc,4,1,0,0x20,0};
 memcpy(integrator_hcd,fw,sizeof(fw));
 assert(SHA256(integrator_hcd,sizeof(fw),integrator_claims.hcd_sha256));
 memset(&wsa_claims,0,sizeof(wsa_claims));
 wsa_claims.abi=I9100_WSA_CLAIMS_ABI;wsa_claims.size=sizeof(wsa_claims);
 wsa_claims.external_sd_present=1;wsa_claims.lpo_declared=1;
 memset(&wsa_ev,0,sizeof(wsa_ev));
 wsa_ev.abi=I9100_WSA_ABI;wsa_ev.size=sizeof(wsa_ev);wsa_ev.ready=1;
 wsa_ev.claims=&wsa_claims;wsa_ev.cookie=0;
 wsa_ev.pin=wsa_ev_pin;wsa_ev.check=wsa_ev_check;
 wsa_ev.power_off=wsa_ev_poweroff;wsa_ev.release=wsa_ev_release;
 assert(!i9100_wireless_supply_arbiter_open(1,platform,&wsa_ev,&wsa_handle));
 wsa_opened=1;
 memset(&descriptor,0,sizeof(descriptor));
 descriptor.abi=I9100_BT_PROVIDER_BRIDGE_ABI;descriptor.size=sizeof(descriptor);
 descriptor.type=1;descriptor.ready=1;
 descriptor.claims=&integrator_claims;
 descriptor.hcd=integrator_hcd;descriptor.hcd_bytes=15;
 descriptor.wsa=&wsa_handle;
 descriptor.supply=supplied;
 descriptor.cookie=(void *)0xcdcdbabe;
 descriptor.provider_retain=pv_retain;
 descriptor.evidence_pin=ev_pin;descriptor.evidence_check=ev_check;
 descriptor.evidence_release=ev_release;descriptor.provider_release=pv_release;
 memset(&registration,0,sizeof(registration));
 memset(&bridge_status,0,sizeof(bridge_status));
}
static void br_teardown()
{
 if(wsa_opened)assert(!i9100_wireless_supply_arbiter_close(&wsa_handle));
 assert(!i9100_peripheral_native_destroy(&borrow_parent_instance));
 borrow_parent_instance=0;
 platform->release();
 assert(!active_allocations);
}
static void pass(const char *n){printf("PASS bt-bridge %s\n",n);fflush(stdout);}

/* ---------- scenarios ---------- */

static void t_register_validation()
{
 br_setup();
 struct i9100_bt_provider_registration r;
 memset(&r,0,sizeof(r));
 /* handle problems are ARGUMENT; descriptor problems are PROVIDER. */
 assert(i9100_bt_provider_bridge_register(1,&descriptor,0)==I9100_BT_BRIDGE_ARGUMENT);
 assert(i9100_bt_provider_bridge_register(1,0,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.abi=999;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.abi=I9100_BT_PROVIDER_BRIDGE_ABI;
 descriptor.size=4;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.size=sizeof(descriptor);
 descriptor.type=0;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.type=1;
 descriptor.ready=0;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.ready=1;
 descriptor.claims=0;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.claims=&integrator_claims;
 descriptor.hcd=0;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.hcd=integrator_hcd;
 descriptor.hcd_bytes=0;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.hcd_bytes=15;
 descriptor.wsa=0;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.wsa=&wsa_handle;
 descriptor.evidence_pin=0;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.evidence_pin=ev_pin;
 descriptor.cookie=0;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 descriptor.cookie=(void *)0xcdcdbabe;
 /* unreviewed claims are not a provider. */
 integrator_claims.board_data_reviewed=0;
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 integrator_claims.board_data_reviewed=1;
 /* disabled registration is a DISABLED error and touches nothing. */
 memset(&r,0xaa,sizeof(r));
 assert(i9100_bt_provider_bridge_register(0,&descriptor,&r)==I9100_BT_BRIDGE_DISABLED);
 assert(!memcmp(&r,"\xaa\xaa\xaa\xaa",4));
 /* full registration success: exactly one provider retain, no pin yet. */
 memset(&r,0,sizeof(r));
 assert(!i9100_bt_provider_bridge_register(1,&descriptor,&r));
 assert(provider_retain_calls==1&&pin_calls==0&&check_calls==0);
 /* a REGISTERED-never-started registration unregisters directly. */
 assert(!i9100_bt_provider_bridge_unregister(&r));
 assert(provider_release_calls==1);
 br_teardown();
 pass("register-validation");
}

static void t_start_owner_chain()
{
 br_setup();
 assert(!i9100_bt_provider_bridge_register(1,&descriptor,&registration));
 assert(!i9100_bt_provider_bridge_start(&registration,platform));
 /* evidence pinned+checked exactly once across the owner open chain. */
 assert(pin_calls==1&&check_calls==1);
 /* status reports the live bridge with the owner chain up. */
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_bt_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_BT_BRIDGE_PHASE_LIVE);
 assert(bridge_status.provider_retained==1&&bridge_status.owner_owned==1);
 assert(bridge_status.share_acquired==1&&bridge_status.worker_created==1);
 /* close returns the bridge to REGISTERED; evidence released once. */
 assert(!i9100_bt_provider_bridge_close(&registration));
 assert(release_calls==1);
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_bt_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_BT_BRIDGE_PHASE_REGISTERED);
 assert(!i9100_bt_provider_bridge_unregister(&registration));
 br_teardown();
 pass("start-owner-chain");
}

static void t_start_pin_failure_rollback()
{
 br_setup();
 assert(!i9100_bt_provider_bridge_register(1,&descriptor,&registration));
 pin_fail=1;
 assert(i9100_bt_provider_bridge_start(&registration,platform)==I9100_BT_BRIDGE_OWNER);
 /* the pin callback fired once and failed: the pin was never taken, so no
  * release debt exists; bridge is FAILED. */
 assert(pin_calls==1&&!release_calls);
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_bt_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_BT_BRIDGE_PHASE_FAILED);
 pin_fail=0;
 /* a FAILED bridge cannot restart directly: close first, then start. */
 assert(i9100_bt_provider_bridge_start(&registration,platform)==I9100_BT_BRIDGE_BUSY);
 assert(!i9100_bt_provider_bridge_close(&registration));
 assert(!i9100_bt_provider_bridge_start(&registration,platform));
 assert(pin_calls==2&&check_calls==1);
 assert(!i9100_bt_provider_bridge_close(&registration));
 assert(!i9100_bt_provider_bridge_unregister(&registration));
 br_teardown();
 pass("start-pin-failure-rollback");
}

static void t_close_unregister_ordering()
{
 br_setup();
 assert(!i9100_bt_provider_bridge_register(1,&descriptor,&registration));
 assert(!i9100_bt_provider_bridge_start(&registration,platform));
 /* unregister of a LIVE registration is contention. */
 assert(i9100_bt_provider_bridge_unregister(&registration)==I9100_BT_BRIDGE_BUSY);
 assert(!i9100_bt_provider_bridge_close(&registration));
 /* close in REGISTERED (not LIVE/FAILED) is contention. */
 assert(i9100_bt_provider_bridge_close(&registration)==I9100_BT_BRIDGE_BUSY);
 assert(!i9100_bt_provider_bridge_unregister(&registration));
 /* double unregister: the handle is zeroed, qualify rejects as foreign. */
 assert(i9100_bt_provider_bridge_unregister(&registration)==I9100_BT_BRIDGE_OWNER);
 assert(provider_release_calls==1);
 assert(release_calls==1);
 br_teardown();
 pass("close-unregister-ordering");
}

static void t_service_retain_honest_null()
{
 br_setup();
 assert(!i9100_bt_provider_bridge_register(1,&descriptor,&registration));
 /* honest contract: the owner exposes no IOService, the bridge never
  * fabricates one - service_retain is null at every phase. */
 assert(!i9100_bt_provider_bridge_service_retain(&registration));
 assert(!i9100_bt_provider_bridge_start(&registration,platform));
 assert(!i9100_bt_provider_bridge_service_retain(&registration));
 assert(!i9100_bt_provider_bridge_close(&registration));
 assert(!i9100_bt_provider_bridge_service_retain(&registration));
 assert(!i9100_bt_provider_bridge_unregister(&registration));
 br_teardown();
 pass("service-retain-honest-null");
}

static void t_boot_orchestration()
{
 br_setup();
 /* no boot-arg at all: DISABLED. */
 assert(i9100_bt_provider_bridge_boot(platform)==I9100_BT_BRIDGE_DISABLED);
 /* i9100bt=0 explicitly disabled: DISABLED. */
 bootarg_bt_present=1;bootarg_bt_value=0;
 assert(i9100_bt_provider_bridge_boot(platform)==I9100_BT_BRIDGE_DISABLED);
 /* malformed value: BOOT_MALFORMED. */
 bootarg_bt_value=2;
 assert(i9100_bt_provider_bridge_boot(platform)==I9100_BT_BRIDGE_BOOT_MALFORMED);
 /* i9100bt=1 with no registered provider: NO_PROVIDER, nothing fabricated. */
 bootarg_bt_value=1;
 assert(i9100_bt_provider_bridge_boot(platform)==I9100_BT_BRIDGE_NO_PROVIDER);
 assert(!pin_calls&&!provider_retain_calls);
 /* with a registered provider boot drives the real start chain. */
 assert(!i9100_bt_provider_bridge_register(1,&descriptor,&registration));
 assert(!i9100_bt_provider_bridge_boot(platform));
 memset(&bridge_status,0,sizeof(bridge_status));
 assert(!i9100_bt_provider_bridge_status(&registration,&bridge_status));
 assert(bridge_status.phase==I9100_BT_BRIDGE_PHASE_LIVE);
 assert(pin_calls==1&&check_calls==1);
 /* boot on an already live bridge is the success end state, not contention. */
 assert(!i9100_bt_provider_bridge_boot(platform));
 assert(!i9100_bt_provider_bridge_close(&registration));
 assert(!i9100_bt_provider_bridge_unregister(&registration));
 br_teardown();
 pass("boot-orchestration");
}

static void t_register_retain_failure()
{
 br_setup();
 provider_retain_fail=1;
 struct i9100_bt_provider_registration r;
 memset(&r,0,sizeof(r));
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&r)==I9100_BT_BRIDGE_PROVIDER);
 /* failed registration publishes nothing: the handle stays zeroed and the
  * bridge state returns to FREE so a later registration succeeds. */
 assert(!r.self&&!r.owned);
 provider_retain_fail=0;
 assert(!i9100_bt_provider_bridge_register(1,&descriptor,&r));
 assert(provider_retain_calls==2);
 assert(!i9100_bt_provider_bridge_unregister(&r));
 br_teardown();
 pass("register-retain-failure");
}

static void t_check_failure_at_start()
{
 br_setup();
 assert(!i9100_bt_provider_bridge_register(1,&descriptor,&registration));
 check_fail=1;
 assert(i9100_bt_provider_bridge_start(&registration,platform)==I9100_BT_BRIDGE_OWNER);
 /* pin happened and the owner rollback released it exactly once. */
 assert(pin_calls==1);
 assert(release_calls==1);
 check_fail=0;
 assert(!i9100_bt_provider_bridge_close(&registration));
 assert(!i9100_bt_provider_bridge_start(&registration,platform));
 assert(pin_calls==2&&check_calls==2);
 assert(!i9100_bt_provider_bridge_close(&registration));
 assert(!i9100_bt_provider_bridge_unregister(&registration));
 br_teardown();
 pass("check-failure-at-start");
}

static void t_null_and_foreign_guards()
{
 br_setup();
 assert(i9100_bt_provider_bridge_start(0,platform)==I9100_BT_BRIDGE_ARGUMENT);
 assert(i9100_bt_provider_bridge_status(0,&bridge_status)==I9100_BT_BRIDGE_OWNER);
 assert(i9100_bt_provider_bridge_status(&registration,0)==I9100_BT_BRIDGE_ARGUMENT);
 assert(!i9100_bt_provider_bridge_service_retain(0));
 assert(i9100_bt_provider_bridge_close(0)==I9100_BT_BRIDGE_ARGUMENT);
 assert(i9100_bt_provider_bridge_unregister(0)==I9100_BT_BRIDGE_ARGUMENT);
 /* foreign storage is rejected by qualification as non-owned. */
 struct i9100_bt_provider_registration foreign;
 memset(&foreign,0xaa,sizeof(foreign));
 assert(i9100_bt_provider_bridge_close(&foreign)==I9100_BT_BRIDGE_OWNER);
 assert(i9100_bt_provider_bridge_unregister(&foreign)==I9100_BT_BRIDGE_OWNER);
 assert(i9100_bt_provider_bridge_status(&foreign,&bridge_status)==I9100_BT_BRIDGE_OWNER);
 assert(!i9100_bt_provider_bridge_service_retain(&foreign));
 /* a zeroed never-registered handle is likewise non-owned. */
 memset(&foreign,0,sizeof(foreign));
 assert(i9100_bt_provider_bridge_close(&foreign)==I9100_BT_BRIDGE_OWNER);
 br_teardown();
 pass("null-and-foreign-guards");
}

static void t_double_registration_contention()
{
 br_setup();
 struct i9100_bt_provider_registration second;
 memset(&second,0,sizeof(second));
 assert(!i9100_bt_provider_bridge_register(1,&descriptor,&registration));
 /* a second registration while one is live-registered is contention. */
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&second)==I9100_BT_BRIDGE_BUSY);
 /* re-registering the same handle is an argument error. */
 assert(i9100_bt_provider_bridge_register(1,&descriptor,&registration)==I9100_BT_BRIDGE_ARGUMENT);
 /* the second handle was never published. */
 assert(!second.self&&!second.owned);
 assert(provider_retain_calls==1);
 assert(!i9100_bt_provider_bridge_unregister(&registration));
 /* after unregister the bridge is FREE and a fresh registration succeeds. */
 assert(!i9100_bt_provider_bridge_register(1,&descriptor,&second));
 assert(!i9100_bt_provider_bridge_unregister(&second));
 br_teardown();
 pass("double-registration-contention");
}

static void t_full_restart_cycle()
{
 br_setup();
 /* register->start->close->unregister, twice: each cycle is a fresh
  * generation and the provider pins/releases balance exactly. */
 for(int n=0;n<2;n++)
 {
  memset(&registration,0,sizeof(registration));
  assert(!i9100_bt_provider_bridge_register(1,&descriptor,&registration));
  assert(!i9100_bt_provider_bridge_start(&registration,platform));
  assert(!i9100_bt_provider_bridge_close(&registration));
  assert(!i9100_bt_provider_bridge_unregister(&registration));
 }
 assert(provider_retain_calls==2&&provider_release_calls==2);
 assert(pin_calls==2&&check_calls==2&&release_calls==2);
 br_teardown();
 pass("full-restart-cycle");
}

int main(int argc,char **argv)
{
 bool boot=argc>1&&!strcmp(argv[1],"--boot-chain");
 (void)boot;
 t_register_validation();
 t_start_owner_chain();
 t_start_pin_failure_rollback();
 t_close_unregister_ordering();
 t_service_retain_honest_null();
 t_boot_orchestration();
 t_register_retain_failure();
 t_check_failure_at_start();
 t_null_and_foreign_guards();
 t_double_registration_contention();
 t_full_restart_cycle();
 printf("RESULT bt-bridge:PASS\n");
 return 0;
}
