/* SPDX-License-Identifier: BSD-2-Clause; R185 BT platform owner host contract suite. */
#pragma push_macro("main")
#undef main
#define main radio_native_reference_main
#include "i9100_radio_native_test.cpp"
#undef main
#pragma pop_macro("main")
#include "IOKit/IOService.h"
#include "offline-native-sdk/IOKit/i9100_model_events.h"
#include <openssl/sha.h>
#include "i9100_bt_platform_owner.h"
#include "i9100_wireless_supply_arbiter.h"
#include <pthread.h>
#include <string.h>

extern "C" void i9100_bt_owner_model_force_generation_exhausted(void);

/* host shims for the unapplied opt-in parent borrow contract: one shared
 * parent instance per scenario, mirroring the WSA owner harness. */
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

/* pass-through wrap: the owner lifecycle never drives the UART peer, so the
 * real init runs against the native-chain memory model unchanged. */
/* host implementation of the kernel crypto adapter primitive: the real
 * i9100_bcm_firmware_crypto.c is ARM-only (corecrypto headers); host uses
 * the same OpenSSL backend the bcm firmware host suite uses. */
extern "C" int i9100_bcm_fw_kernel_sha256(void *,const void *bytes,uint32_t n,uint8_t digest[32])
{return SHA256((const uint8_t *)bytes,n,digest)?0:-1;}

extern "C" int __real_i9100_uart_bt_init(i9100_uart_bluetooth *,const i9100_uart_io *);
extern "C" int __wrap_i9100_uart_bt_init(i9100_uart_bluetooth *u,const i9100_uart_io *io)
{return __real_i9100_uart_bt_init(u,io);}

/* ---- host work-loop machinery (same shape as the bt worker harness):
 * the owner only creates/starts/destroys the worker; bootstrap is async so
 * the loop implements real event registration, gating and bounded sleep
 * without fail injection. */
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


/* ---- evidence fixture ---- */
static unsigned pin_calls,check_calls,release_calls,wsa_pin_calls,wsa_check_calls,wsa_poweroff_calls,wsa_release_calls;
static int pin_fail,check_fail,release_fail,wsa_poweroff_fail;
static struct i9100_bt_owner_claims integrator_claims;
static uint8_t integrator_hcd[64];

static int ev_pin(void *){pin_calls++;return pin_fail?-1:0;}
static int ev_check(void *,const struct i9100_bt_owner_claims *){check_calls++;return check_fail?-1:0;}
static int ev_release(void *){release_calls++;return release_fail?-1:0;}
static int wsa_ev_pin(void *){wsa_pin_calls++;return 0;}
static int wsa_ev_check(void *,const struct i9100_wsa_claims *){wsa_check_calls++;return 0;}
static int wsa_ev_poweroff(void *){wsa_poweroff_calls++;return wsa_poweroff_fail?-1:0;}
static int wsa_ev_release(void *){wsa_release_calls++;return 0;}

static struct i9100_wsa_claims wsa_claims;
static struct i9100_wsa_evidence wsa_ev;
static struct i9100_wireless_supply_arbiter_handle wsa_handle;
static IOService *platform;
static int wsa_opened;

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
static struct i9100_bt_owner_evidence mk_evidence()
{
 struct i9100_bt_owner_evidence e;
 memset(&e,0,sizeof(e));
 e.abi=I9100_BT_OWNER_ABI;e.size=sizeof(e);e.ready=1;
 e.claims=&integrator_claims;
 e.hcd=integrator_hcd;e.hcd_bytes=15;
 e.wsa=&wsa_handle;
 e.supply=supplied;
 e.cookie=0;
 e.pin=ev_pin;e.check=ev_check;e.release=ev_release;
 return e;
}

static void bt_setup()
{
 setup();
 memset(&supply,0,sizeof(supply));
 platform=new IOService;
 pin_calls=check_calls=release_calls=0;
 pin_fail=check_fail=release_fail=0;
 wsa_pin_calls=wsa_check_calls=wsa_poweroff_calls=wsa_release_calls=0;
 wsa_poweroff_fail=0;
 memset(&wsa_handle,0,sizeof(wsa_handle));
 wsa_opened=0;
 borrow_count=release_count=0;
 borrow_parent_instance=parent();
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
}
static void bt_teardown()
{
 if(wsa_opened)assert(!i9100_wireless_supply_arbiter_close(&wsa_handle));
 assert(!i9100_peripheral_native_destroy(&borrow_parent_instance));
 borrow_parent_instance=0;
 platform->release();
 assert(!active_allocations);
}
static void pass(const char *n){printf("PASS bt-owner %s\n",n);fflush(stdout);}
static int open_live(struct i9100_bt_platform_owner_handle *h)
{
 struct i9100_bt_owner_evidence e=mk_evidence();
 return i9100_bt_platform_owner_open(1,platform,&e,h);
}

/* ---- scenarios ---- */
static void s_disabled_zero_cost()
{
 bt_setup();
 struct i9100_bt_owner_evidence e=mk_evidence();
 struct i9100_bt_platform_owner_handle h={};
 assert(i9100_bt_platform_owner_open(0,platform,&e,&h)==I9100_BT_OWNER_DISABLED);
 assert(i9100_bt_platform_owner_open(2,platform,&e,&h)==I9100_BT_OWNER_DISABLED);
 assert(!h.owned&&!pin_calls&&!check_calls&&!release_calls);
 bt_teardown();pass("disabled-zero-cost");
}
static void s_evidence_rejections()
{
 bt_setup();
 struct i9100_bt_owner_evidence e=mk_evidence();
 struct i9100_bt_platform_owner_handle h={};
 e.abi=0;assert(i9100_bt_platform_owner_open(1,platform,&e,&h)==I9100_BT_OWNER_PROVIDER);
 e=mk_evidence();e.ready=0;assert(i9100_bt_platform_owner_open(1,platform,&e,&h)==I9100_BT_OWNER_PROVIDER);
 e=mk_evidence();e.claims=0;assert(i9100_bt_platform_owner_open(1,platform,&e,&h)==I9100_BT_OWNER_PROVIDER);
 e=mk_evidence();e.wsa=0;assert(i9100_bt_platform_owner_open(1,platform,&e,&h)==I9100_BT_OWNER_PROVIDER);
 e=mk_evidence();e.pin=0;assert(i9100_bt_platform_owner_open(1,platform,&e,&h)==I9100_BT_OWNER_PROVIDER);
 e=mk_evidence();integrator_claims.abi=0;assert(i9100_bt_platform_owner_open(1,platform,&e,&h)==I9100_BT_OWNER_PROVIDER);
 mkclaims(&integrator_claims);
 bt_teardown();pass("evidence-rejections");
}
static void s_open_bound_zero_contact()
{
 bt_setup();
 struct i9100_bt_platform_owner_handle h={};
 assert(!open_live(&h));
 struct i9100_bt_owner_status st={};
 assert(!i9100_bt_platform_owner_status(&h,&st));
 assert(st.phase==I9100_BT_OWNER_PHASE_BOUND);
 assert(!st.radio_shared&&!st.worker_created&&!st.worker_started);
 assert(pin_calls==1&&check_calls==1);
 assert(!i9100_bt_platform_owner_close(&h));
 bt_teardown();pass("open-bound-zero-contact");
}
static void s_start_stop_lifecycle()
{
 bt_setup();
 struct i9100_bt_platform_owner_handle h={};
 assert(!open_live(&h));
 int start_rc=i9100_bt_platform_owner_start(&h);
 if(start_rc){
  struct i9100_bt_owner_status dst={};
  i9100_bt_platform_owner_status(&h,&dst);
  fprintf(stderr,"start rc=%d owner_error=%d cleanup_error=%d\n",start_rc,dst.error,dst.cleanup_error);
 }
 assert(!start_rc);
 struct i9100_bt_owner_status st={};
 assert(!i9100_bt_platform_owner_status(&h,&st));
 assert(st.phase==I9100_BT_OWNER_PHASE_LIVE);
 assert(st.radio_shared&&st.worker_created&&st.worker_started);
 /* double start is idempotent */
 assert(!i9100_bt_platform_owner_start(&h));
 assert(!i9100_bt_platform_owner_stop(&h));
 assert(!i9100_bt_platform_owner_status(&h,&st));
 assert(st.phase==I9100_BT_OWNER_PHASE_BOUND);
 assert(!st.radio_shared&&!st.worker_created&&!st.worker_started);
 /* stop->start cycle regression: a full quiesce releases the share, power and
  * worker, and the restart recomposes all of them across a fresh power
  * generation - twice, so a leaked share handle or power generation would
  * surface as a bounded error rather than silent debt. */
 for(unsigned cycle=0;cycle<2U;cycle++){
  assert(!i9100_bt_platform_owner_start(&h));
  assert(!i9100_bt_platform_owner_status(&h,&st));
  assert(st.phase==I9100_BT_OWNER_PHASE_LIVE);
  assert(st.radio_shared&&st.worker_created&&st.worker_started);
  assert(!i9100_bt_platform_owner_stop(&h));
  assert(!i9100_bt_platform_owner_status(&h,&st));
  assert(st.phase==I9100_BT_OWNER_PHASE_BOUND);
  assert(!st.radio_shared&&!st.worker_created&&!st.worker_started);
 }
 int close_rc=i9100_bt_platform_owner_close(&h);
 if(close_rc){
  struct i9100_bt_owner_status ds={};
  i9100_bt_platform_owner_status(&h,&ds);
  fprintf(stderr,"close rc=%d owner_error=%d cleanup_error=%d \n",close_rc,ds.error,ds.cleanup_error);
 }
 assert(!close_rc);
 bt_teardown();pass("start-stop-lifecycle");
}
static void s_missing_hcd_refusal()
{
 bt_setup();
 struct i9100_bt_platform_owner_handle h={};
 struct i9100_bt_owner_evidence e=mk_evidence();
 e.hcd=0;
 assert(!i9100_bt_platform_owner_open(1,platform,&e,&h));
 assert(i9100_bt_platform_owner_start(&h)==I9100_BT_OWNER_REFUSED);
 struct i9100_bt_owner_status st={};
 assert(!i9100_bt_platform_owner_status(&h,&st));
 assert(st.missing_hcd_refusals==1&&st.bounded_refusals==1);
 assert(!st.radio_shared);
 assert(!i9100_bt_platform_owner_close(&h));
 bt_teardown();pass("missing-hcd-refusal");
}
static void s_missing_baud_refusal()
{
 bt_setup();
 struct i9100_bt_platform_owner_handle h={};
 integrator_claims.verified_uart_clock_hz=0;
 struct i9100_bt_owner_evidence e=mk_evidence();
 assert(!i9100_bt_platform_owner_open(1,platform,&e,&h));
 assert(i9100_bt_platform_owner_start(&h)==I9100_BT_OWNER_REFUSED);
 struct i9100_bt_owner_status st={};
 assert(!i9100_bt_platform_owner_status(&h,&st));
 assert(st.missing_baud_refusals==1);
 assert(!i9100_bt_platform_owner_close(&h));
 bt_teardown();pass("missing-baud-refusal");
}
static void s_missing_lpo_refusal()
{
 bt_setup();
 struct i9100_bt_platform_owner_handle h={};
 integrator_claims.lpo_declared=0;
 struct i9100_bt_owner_evidence e=mk_evidence();
 assert(!i9100_bt_platform_owner_open(1,platform,&e,&h));
 assert(i9100_bt_platform_owner_start(&h)==I9100_BT_OWNER_REFUSED);
 struct i9100_bt_owner_status st={};
 assert(!i9100_bt_platform_owner_status(&h,&st));
 assert(st.missing_lpo_refusals==1);
 assert(!i9100_bt_platform_owner_close(&h));
 bt_teardown();pass("missing-lpo-refusal");
}
static void s_close_debt_ordering()
{
 bt_setup();
 struct i9100_bt_platform_owner_handle h={};
 assert(!open_live(&h));
 release_fail=1;
 assert(i9100_bt_platform_owner_close(&h)!=0);
 /* mid-teardown the admission gate answers BUSY to new operations */
 struct i9100_bt_owner_status tmp={};
 assert(i9100_bt_platform_owner_status(&h,&tmp)==I9100_BT_OWNER_BUSY);
 release_fail=0;
 assert(!i9100_bt_platform_owner_close(&h));
 bt_teardown();pass("close-debt-ordering");
}
static void s_copied_handle_rejected()
{
 bt_setup();
 struct i9100_bt_platform_owner_handle h={};
 assert(!open_live(&h));
 struct i9100_bt_platform_owner_handle copied=h;
 struct i9100_bt_owner_status st={};
 /* a bitwise copy keeps the original self pointer and must be rejected */
 assert(i9100_bt_platform_owner_status(&copied,&st)==I9100_BT_OWNER_OWNER);
 assert(!i9100_bt_platform_owner_close(&h));
 bt_teardown();pass("copied-handle-rejected");
}
static void s_stale_after_close()
{
 bt_setup();
 struct i9100_bt_platform_owner_handle h={};
 assert(!open_live(&h));
 struct i9100_bt_platform_owner_handle snapshot=h;
 assert(!i9100_bt_platform_owner_close(&h));
 struct i9100_bt_owner_status st={};
 assert(i9100_bt_platform_owner_status(&snapshot,&st)!=0);
 bt_teardown();pass("stale-after-close");
}
static void s_generation_exhaustion()
{
 bt_setup();
 i9100_bt_owner_model_force_generation_exhausted();
 struct i9100_bt_owner_evidence e=mk_evidence();
 struct i9100_bt_platform_owner_handle h={};
 assert(i9100_bt_platform_owner_open(1,platform,&e,&h)==I9100_BT_OWNER_EXHAUSTED);
 bt_teardown();pass("generation-exhaustion");
}
static void s_misaligned_rejected()
{
 bt_setup();
 struct i9100_bt_owner_evidence e=mk_evidence();
 union{struct i9100_bt_platform_owner_handle h;unsigned char raw[sizeof(struct i9100_bt_platform_owner_handle)+1];}u;
 memset(&u,0,sizeof(u));
 assert(i9100_bt_platform_owner_open(1,platform,&e,(struct i9100_bt_platform_owner_handle *)(u.raw+1))==I9100_BT_OWNER_ARGUMENT);
 bt_teardown();pass("misaligned-rejected");
}

/* concurrency: open single winner */
struct open_race{IOService *p;struct i9100_bt_owner_evidence *e;struct i9100_bt_platform_owner_handle *h;int rc;};
static void *pt_open(void *arg)
{
 struct open_race *c=(struct open_race *)arg;
 c->rc=i9100_bt_platform_owner_open(1,c->p,c->e,c->h);
 return 0;
}
static struct i9100_bt_platform_owner_handle ha,hb;
static struct open_race cra,crb;
static void s_concurrent_open_single_winner()
{
 bt_setup();
 struct i9100_bt_owner_evidence e=mk_evidence();
 memset(&ha,0,sizeof(ha));memset(&hb,0,sizeof(hb));
 cra.p=platform;cra.e=&e;cra.h=&ha;cra.rc=-99;
 crb.p=platform;crb.e=&e;crb.h=&hb;crb.rc=-99;
 pthread_t ta,tb;
 assert(!pthread_create(&ta,0,pt_open,&cra));
 assert(!pthread_create(&tb,0,pt_open,&crb));
 pthread_join(ta,0);pthread_join(tb,0);
 int wins=(cra.rc==0)+(crb.rc==0);
 if(wins!=1)fprintf(stderr,"race rc a=%d b=%d\n",cra.rc,crb.rc);
 assert(wins==1);
 int losses=(cra.rc==I9100_BT_OWNER_BUSY)+(crb.rc==I9100_BT_OWNER_BUSY);
 assert(losses==1);
 if(cra.rc==0)assert(!i9100_bt_platform_owner_close(&ha));
 else assert(!i9100_bt_platform_owner_close(&hb));
 bt_teardown();pass("pthread-open-single-winner");
}
/* concurrency: close retry after failure is CAS-serialized */
struct close_race{struct i9100_bt_platform_owner_handle *h;int rc;};
static void *pt_close(void *arg)
{
 struct close_race *c=(struct close_race *)arg;
 c->rc=i9100_bt_platform_owner_close(c->h);
 return 0;
}
static void s_pthread_close_retry_no_uaf()
{
 bt_setup();
 struct i9100_bt_platform_owner_handle h={};
 assert(!open_live(&h));
 release_fail=1;
 assert(i9100_bt_platform_owner_close(&h)!=0);
 struct close_race c[4];
 pthread_t th[4];
 for(int i=0;i<4;i++){c[i].h=&h;c[i].rc=-99;assert(!pthread_create(&th[i],0,pt_close,&c[i]));}
 for(int i=0;i<4;i++)pthread_join(th[i],0);
 for(int i=0;i<4;i++)assert(c[i].rc!=0);
 release_fail=0;
 assert(!i9100_bt_platform_owner_close(&h));
 bt_teardown();pass("pthread-close-retry-no-uaf");
}
static void s_copy_isolation()
{
 bt_setup();
 struct i9100_bt_platform_owner_handle h={};
 assert(!open_live(&h));
 /* corrupt the integrator-owned inputs after open: private copies rule */
 memset(&integrator_claims,0,sizeof(integrator_claims));
 struct i9100_bt_owner_status st={};
 assert(!i9100_bt_platform_owner_status(&h,&st));
 assert(st.phase==I9100_BT_OWNER_PHASE_BOUND);
 mkclaims(&integrator_claims);
 assert(!i9100_bt_platform_owner_close(&h));
 bt_teardown();pass("copy-isolation");
}
static void s_pin_failure_retryable()
{
 bt_setup();
 pin_fail=1;
 struct i9100_bt_owner_evidence e=mk_evidence();
 struct i9100_bt_platform_owner_handle h={};
 assert(i9100_bt_platform_owner_open(1,platform,&e,&h)!=0);
 assert(!h.owned&&!check_calls);
 pin_fail=0;
 assert(!open_live(&h));
 assert(!i9100_bt_platform_owner_close(&h));
 bt_teardown();pass("pin-failure-retryable");
}

static void run_all();
int main(int argc,char **argv)
{
 if(argc==1){run_all();return 0;}
 struct{const char *n;void(*f)();}cases[]={
  {"disabled-zero-cost",s_disabled_zero_cost},
  {"start-stop-lifecycle",s_start_stop_lifecycle},
  {"close-debt-ordering",s_close_debt_ordering},
  {"concurrent-open",s_concurrent_open_single_winner},
  {0,0}};
 for(auto &c:cases)if(c.n&&!strcmp(argv[1],c.n)){c.f();return 0;}
 printf("unknown scenario %s\n",argv[1]);return 2;
}
static void run_all()
{
 s_disabled_zero_cost();
 s_evidence_rejections();
 s_open_bound_zero_contact();
 s_start_stop_lifecycle();
 s_missing_hcd_refusal();
 s_missing_baud_refusal();
 s_missing_lpo_refusal();
 s_close_debt_ordering();
 s_copied_handle_rejected();
 s_stale_after_close();
 s_misaligned_rejected();
 s_concurrent_open_single_winner();
 s_pthread_close_retry_no_uaf();
 s_copy_isolation();
 s_pin_failure_retryable();
 /* generation exhaustion runs LAST: the forced counter is a one-way static
  * and would poison every later scenario in the same process. */
 s_generation_exhaustion();
 printf("PASS bt-owner-model all scenarios\n");
}
