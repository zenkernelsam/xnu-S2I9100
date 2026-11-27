/* SPDX-License-Identifier: BSD-2-Clause
 * Real audio platform owner + real board/worker/user-device factories.
 * The shared parent borrow is an explicit host facade boundary because the
 * production parent-borrow delta remains unapplied. Owner/factories are real;
 * only IOKit/MMIO/parent primitives are the declared host fixture. */
#define I9100_USER_MODEL_ENTRY original_user_suite_main
#include "i9100_audio_user_native_test.cpp"
#undef I9100_USER_MODEL_ENTRY
#include "i9100_audio_platform_owner.h"
#include "i9100_peripheral_parent.h"
#include <pthread.h>
#include <unistd.h>
#include <sys/mman.h>

static i9100_irq_registry owner_fixture_registry;
i9100_irq_registry *i9100_peripheral_native_irqs(i9100_peripheral_native *p)
{assert(p==&parent);return &owner_fixture_registry;}

enum {EV_PIN=1,EV_CHECK=2,EV_BORROW=3,EV_USER_DESTROY=4,EV_BOARD_CLOSE=5,EV_PARENT_RELEASE=6,EV_EVIDENCE_RELEASE=7};
static unsigned events[96],event_count,pin_count,check_count,provider_release_count;
static unsigned provider_fail_pin,provider_fail_check,provider_fail_release,provider_revoked;
static unsigned mutate_pin_output,mutate_pin_descriptor,mutate_check_output;
static void *pin_cookie_seen,*check_cookie_seen,*release_cookie_seen;
static int reentry_rc=-1;
static void event(unsigned code){assert(event_count<96);events[event_count++]=code;}

extern "C" int __real_i9100_audio_user_device_destroy(IOS6I9100AudioPCM **);
extern "C" int __wrap_i9100_audio_user_device_destroy(IOS6I9100AudioPCM **d)
{event(EV_USER_DESTROY);return __real_i9100_audio_user_device_destroy(d);}
extern "C" int __real_i9100_audio_board_close(i9100_audio_board_native **);
extern "C" int __wrap_i9100_audio_board_close(i9100_audio_board_native **b)
{event(EV_BOARD_CLOSE);return __real_i9100_audio_board_close(b);}

int i9100_peripheral_parent_borrow(i9100_native_parent_hold *out)
{
 event(EV_BORROW);
 if(!out||out->owned||out->self||out->context)return I9100_GPIO_ARGUMENT;
 return i9100_peripheral_native_hold_get(&parent,out);
}
int i9100_peripheral_parent_release(i9100_native_parent_hold *hold)
{
 event(EV_PARENT_RELEASE);
 return i9100_peripheral_native_hold_put(hold);
}

static i9100_audio_board_profile owner_profile;
static i9100_audio_user_config owner_config;
static i9100_audio_platform_evidence owner_evidence;
static int provider_pin(void *cookie)
{
 event(EV_PIN);pin_count++;pin_cookie_seen=cookie;
 if(mutate_pin_output)owner_config.approved_low_output=1;
 if(mutate_pin_descriptor){
  owner_evidence.cookie=(void *)99;
  owner_evidence.check=(int (*)(void *,const i9100_audio_board_profile *,const i9100_audio_user_config *))(uintptr_t)1;
  owner_evidence.release=(int (*)(void *))(uintptr_t)1;
 }
 if(provider_fail_pin||provider_revoked)return I9100_AUDIO_OWNER_PROVIDER;
 return 0;
}
static int provider_check(void *cookie,const i9100_audio_board_profile *bp,const i9100_audio_user_config *uc)
{
 event(EV_CHECK);check_count++;check_cookie_seen=cookie;assert(bp&&uc);
 assert(bp!=&owner_profile&&uc!=&owner_config); /* owner-owned snapshot, not external originals */
 if(mutate_check_output)((i9100_audio_user_config *)(uintptr_t)uc)->approved_low_output=1;
 return provider_revoked||provider_fail_check?I9100_AUDIO_OWNER_PROVIDER:0;
}
static int provider_release(void *cookie)
{
 event(EV_EVIDENCE_RELEASE);provider_release_count++;release_cookie_seen=cookie;
 return provider_fail_release?I9100_AUDIO_OWNER_PROVIDER:0;
}
static void make_evidence()
{
 owner_profile=profile();
 memset(&owner_config,0,sizeof(owner_config));
 owner_config.sample_rate=48000;owner_config.period_frames=64;owner_config.measured_bclk=1536000;
 owner_config.poll_us=250;owner_config.approved_low_output=0;owner_config.use_irq=0;owner_config.verified_dispatch_hook=0;
 memset(&owner_evidence,0,sizeof(owner_evidence));
 owner_evidence.abi=I9100_AUDIO_PLATFORM_OWNER_ABI;owner_evidence.size=sizeof(owner_evidence);owner_evidence.ready=1;
 owner_evidence.board_profile=&owner_profile;owner_evidence.user_config=&owner_config;owner_evidence.cookie=(void *)1;
 owner_evidence.pin=provider_pin;owner_evidence.check=provider_check;owner_evidence.release=provider_release;
}
static void reset_world()
{
 board_setup();make_evidence();
 event_count=pin_count=check_count=provider_release_count=0;
 provider_fail_pin=provider_fail_check=provider_fail_release=provider_revoked=0;
 mutate_pin_output=mutate_pin_descriptor=mutate_check_output=0;
 pin_cookie_seen=check_cookie_seen=release_cookie_seen=0;reentry_rc=-1;
 memset(&owner_fixture_registry,0,sizeof(owner_fixture_registry));
 uint32_t allow[8]={};allow[67/32]|=1U<<(67%32);
 i9100_irq_io io={nullptr,irq_read,irq_write,irq_enter,irq_leave};
 assert(!i9100_irq_registry_init(&owner_fixture_registry,&io,allow));
 assert(!i9100_irq_registry_enable(&owner_fixture_registry,1));
}
static int open_valid(IOService *platform,struct i9100_audio_platform_owner_handle *out)
{return i9100_audio_platform_owner_open(1,platform,&owner_evidence,out);}
static void close_clean(struct i9100_audio_platform_owner_handle *o)
{
 assert(!i9100_audio_platform_owner_close(o)&&!o->owned);
 assert(!parent.parent_holds);
}
static void pass(const char *name)
{
 assert(!mprotect(board_audss,4096,PROT_READ|PROT_WRITE)&&!mprotect(board_i2s,4096,PROT_READ|PROT_WRITE));
 printf("PASS audio-owner %s\n",name);fflush(stdout);
}

static void disabled_zero()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 unsigned a=m.allocations,t=m.transactions;
 assert(i9100_audio_platform_owner_open(0,&platform,&owner_evidence,&h)==I9100_AUDIO_OWNER_DISABLED&&!h.owned);
 assert(m.allocations==a&&m.transactions==t&&!pin_count&&!check_count&&!m.maps&&!parent.parent_holds);
 board_released();pass("disabled-zero");
}
static void missing_zero()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 unsigned a=m.allocations,t=m.transactions;
 assert(i9100_audio_platform_owner_open(1,&platform,nullptr,&h)==I9100_AUDIO_OWNER_PROVIDER&&!h.owned);
 owner_evidence.ready=0;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)==I9100_AUDIO_OWNER_PROVIDER&&!h.owned);
 assert(m.allocations==a&&m.transactions==t&&!pin_count&&!check_count&&!m.maps&&!parent.parent_holds);
 board_released();pass("missing-provider-zero");
}
static void free_admission_owner_error()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 struct i9100_audio_platform_owner_status st;
 assert(i9100_audio_platform_owner_status(&h,&st)==I9100_AUDIO_OWNER_OWNER);
 assert(i9100_audio_platform_owner_close(&h)==I9100_AUDIO_OWNER_OWNER);
 assert(!i9100_audio_platform_owner_service_retain(&h));
 assert(!open_valid(&platform,&h)&&h.owned);
 close_clean(&h);board_released();pass("free-admission-owner-error");
}
static void open_dirty_out_reservation_release()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle dirty={},clean={};
 dirty.owned=1;
 unsigned a=m.allocations,t=m.transactions;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&dirty)==I9100_AUDIO_OWNER_BUSY);
 assert(dirty.owned==1&&!dirty.self&&!dirty.owner&&!dirty.generation);
 assert(m.allocations==a&&m.transactions==t&&!pin_count&&!check_count&&!m.maps&&!parent.parent_holds);
 assert(!open_valid(&platform,&clean)&&clean.owned);
 close_clean(&clean);board_released();pass("open-dirty-out-reservation-release");
}
static void valid_live_close()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h)&&h.owned&&h.self==(uintptr_t)&h&&h.generation);
 struct i9100_audio_platform_owner_status st;assert(!i9100_audio_platform_owner_status(&h,&st));
 assert(st.phase==I9100_AUDIO_OWNER_PHASE_LIVE&&st.platform_retained&&st.evidence_pinned&&st.parent_borrowed&&st.board_owned&&st.user_device_owned&&st.service_registered);
 assert(st.sample_rate==48000&&st.period_frames==64&&st.measured_bclk==1536000&&!st.approved_low_output);
 assert(pin_count==1&&check_count==1&&parent.parent_holds==2);
 assert(event_count>=3&&events[0]==EV_PIN&&events[1]==EV_CHECK&&events[2]==EV_BORROW);
 IOService *retained=i9100_audio_platform_owner_service_retain(&h);assert(retained);retained->release();
 close_clean(&h);board_released();pass("valid-live-close");
}
static void live_second_reject()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={},second={};
 assert(!open_valid(&platform,&h));
 unsigned a=m.allocations,t=m.transactions,maps=m.maps;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&second)==I9100_AUDIO_OWNER_BUSY&&!second.owned);
 assert(m.allocations==a&&m.transactions==t&&m.maps==maps&&pin_count==1);
 close_clean(&h);board_released();pass("live-second-reject");
}
static int reentrant_open(void *)
{
 IOService platform;struct i9100_audio_platform_owner_handle again={};
 reentry_rc=i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&again);
 assert(!again.owned);return 0;
}
static void building_reentry_reject()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 owner_evidence.pin=[](void *c)->int{reentrant_open(c);return provider_pin(c);};
 assert(!open_valid(&platform,&h));
 assert(reentry_rc==I9100_AUDIO_OWNER_BUSY);
 close_clean(&h);board_released();pass("building-reentry-reject");
}
static void inconsistent_reject()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 unsigned a=m.allocations,t=m.transactions;
 owner_config.sample_rate=44100;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)==I9100_AUDIO_OWNER_PROVIDER&&!h.owned);
 owner_config.sample_rate=48000;owner_config.measured_bclk=1;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)==I9100_AUDIO_OWNER_PROVIDER&&!h.owned);
 owner_profile.verified_rates.xtal=1;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)==I9100_AUDIO_OWNER_PROVIDER&&!h.owned);
 assert(m.allocations==a&&m.transactions==t&&!pin_count&&!m.maps&&!parent.parent_holds);
 board_released();pass("inconsistent-reject");
}
static void unsafe_output_reject()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 owner_config.approved_low_output=1;
 unsigned a=m.allocations,t=m.transactions;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)==I9100_AUDIO_OWNER_PROVIDER&&!h.owned);
 assert(m.allocations==a&&m.transactions==t&&!pin_count&&!m.maps);
 board_released();pass("unsafe-output-reject");
}
static void live_client_busy_close()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h));
 IOService *service=i9100_audio_platform_owner_service_retain(&h);assert(service);
 IOUserClient *client=nullptr;assert(!service->newUserClient((task_t)1,nullptr,0,nullptr,&client)&&client);
 i9100_audio_user_reply first=command(client,I9100_AU_INFO);(void)first;
 int rc=i9100_audio_platform_owner_close(&h);
 assert(rc!=0&&h.owned);
 struct i9100_audio_platform_owner_status st;assert(!i9100_audio_platform_owner_status(&h,&st));
 assert(st.user_device_owned&&st.board_owned&&st.parent_borrowed&&st.evidence_pinned);
 i9100_audio_user_reply reply=command(client,I9100_AU_STATUS);(void)reply;
 assert(!client->clientClose());close_client(client,service);
 close_clean(&h);service->release();
 board_released();pass("live-client-busy-close");
}
static void close_failure_debt_retry()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={},second={};
 assert(!open_valid(&platform,&h));
 m.board_close_fail=1;
 assert(i9100_audio_platform_owner_close(&h)!=0&&h.owned&&h.generation);
 struct i9100_audio_platform_owner_status st;assert(!i9100_audio_platform_owner_status(&h,&st));
 assert(st.phase==I9100_AUDIO_OWNER_PHASE_FAILED&&!st.user_device_owned&&st.board_owned&&st.parent_borrowed&&st.evidence_pinned);
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&second)==I9100_AUDIO_OWNER_BUSY&&!second.owned);
 m.board_close_fail=0;
 close_clean(&h);board_released();pass("close-failure-debt-retry");
}
static void constructor_partial_debt()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={},second={};
 m.board_bus_fail=1;m.board_close_fail=1;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)!=0&&h.owned&&h.generation);
 struct i9100_audio_platform_owner_status st;assert(!i9100_audio_platform_owner_status(&h,&st));
 assert(st.phase==I9100_AUDIO_OWNER_PHASE_FAILED&&st.board_owned&&st.parent_borrowed&&st.evidence_pinned);
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&second)==I9100_AUDIO_OWNER_BUSY&&!second.owned);
 m.board_bus_fail=m.board_close_fail=0;
 close_clean(&h);board_released();pass("constructor-partial-debt");
}
static void user_factory_partial_debt()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={},second={};
 event_fail=1;m.board_close_fail=1;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)!=0&&h.owned);
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&second)==I9100_AUDIO_OWNER_BUSY&&!second.owned);
 event_fail=0;m.board_close_fail=0;
 close_clean(&h);board_released();pass("user-factory-partial-debt");
}
static void revocation_new_old_cleanup()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h));
 provider_revoked=1;
 close_clean(&h);assert(provider_release_count==1);
 unsigned t=m.transactions;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)==I9100_AUDIO_OWNER_PROVIDER&&!h.owned);
 assert(m.transactions==t&&!parent.parent_holds);
 board_released();pass("revocation-new-old-cleanup");
}
static void stale_copy_reject()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h));
 struct i9100_audio_platform_owner_handle copy;memcpy(&copy,&h,sizeof(copy));
 assert(i9100_audio_platform_owner_close(&copy)==I9100_AUDIO_OWNER_OWNER);
 struct i9100_audio_platform_owner_status st;assert(!i9100_audio_platform_owner_status(&h,&st));
 close_clean(&h);
 assert(i9100_audio_platform_owner_status(&h,&st)==I9100_AUDIO_OWNER_OWNER);
 board_released();pass("stale-copy-reject");
}
static void close_order_events()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h));
 close_clean(&h);
 unsigned expect[]={EV_PIN,EV_CHECK,EV_BORROW,EV_USER_DESTROY,EV_BOARD_CLOSE,EV_PARENT_RELEASE,EV_EVIDENCE_RELEASE};
 assert(event_count==7&&!memcmp(events,expect,sizeof(expect)));
 board_released();pass("close-order-events");
}
static void provider_callback_failures()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 provider_fail_pin=1;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)!=0&&!h.owned&&!parent.parent_holds&&!provider_release_count);
 reset_world();provider_fail_check=1;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)!=0&&!h.owned);
 assert(pin_count==1&&check_count==1&&provider_release_count==1&&!parent.parent_holds);
 reset_world();assert(!open_valid(&platform,&h));provider_fail_release=1;
 assert(i9100_audio_platform_owner_close(&h)!=0&&h.owned);
 struct i9100_audio_platform_owner_status st;assert(!i9100_audio_platform_owner_status(&h,&st)&&st.evidence_pinned);
 provider_fail_release=0;close_clean(&h);assert(release_cookie_seen==(void *)1);
 board_released();pass("provider-callback-failures");
}
static void post_pin_output_reject()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 mutate_pin_output=1;
 unsigned t=m.transactions;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)==I9100_AUDIO_OWNER_PROVIDER&&!h.owned);
 assert(pin_count==1&&!check_count&&provider_release_count==1&&m.transactions==t&&!m.maps&&!parent.parent_holds);
 board_released();pass("post-pin-output-reject");
}
static void callback_identity_stable()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 mutate_pin_descriptor=1;
 assert(!open_valid(&platform,&h));
 assert(pin_cookie_seen==(void *)1&&check_cookie_seen==(void *)1);
 close_clean(&h);assert(release_cookie_seen==(void *)1);
 board_released();pass("callback-identity-stable");
}
static void check_mutation_output_reject()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 mutate_check_output=1;
 unsigned t=m.transactions;
 assert(i9100_audio_platform_owner_open(1,&platform,&owner_evidence,&h)==I9100_AUDIO_OWNER_PROVIDER&&!h.owned);
 assert(pin_count==1&&check_count==1&&provider_release_count==1&&m.transactions==t&&!m.maps&&!parent.parent_holds);
 board_released();pass("check-mutation-output-reject");
}
static void snapshot_immutable_status()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h));
 owner_config.sample_rate=44100;owner_config.approved_low_output=1;owner_profile.verified_rates.xtal=1;
 struct i9100_audio_platform_owner_status st;assert(!i9100_audio_platform_owner_status(&h,&st));
 assert(st.sample_rate==48000&&!st.approved_low_output);
 close_clean(&h);board_released();pass("snapshot-immutable-status");
}
static void aba_generation_reject()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={},stale={},next={};
 assert(!open_valid(&platform,&h));
 stale.self=(uintptr_t)&stale;stale.owner=h.owner;stale.generation=h.generation;stale.owned=1;
 close_clean(&h);
 assert(!open_valid(&platform,&next));
 printf("ABA stale=%p next=%p gen=%u/%u\n",(void *)stale.owner,(void *)next.owner,stale.generation,next.generation);fflush(stdout);
 assert(next.owner==stale.owner&&next.generation!=stale.generation); /* quarantine is disabled only for this scenario */
 struct i9100_audio_platform_owner_status st;
 assert(i9100_audio_platform_owner_status(&stale,&st)==I9100_AUDIO_OWNER_OWNER);
 assert(i9100_audio_platform_owner_close(&stale)==I9100_AUDIO_OWNER_OWNER);
 assert(!i9100_audio_platform_owner_status(&next,&st));
 close_clean(&next);board_released();pass("aba-generation-reject");
}
static void retained_service_lifetime()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h));
 IOService *service=i9100_audio_platform_owner_service_retain(&h);assert(service);
 close_clean(&h);
 IOUserClient *client=nullptr;
 assert(service->newUserClient((task_t)1,nullptr,0,nullptr,&client)!=0&&!client);
 service->release();
 board_released();pass("retained-service-lifetime");
}

static volatile unsigned hook_mode,hook_entered,hook_release,hook_target=1;
extern "C" void i9100_audio_owner_model_hook(int point)
{
 if((unsigned)point!=hook_mode)return;
 unsigned old=__sync_fetch_and_add(&hook_entered,1U);
 if(old>=hook_target)return;
 while(!__sync_fetch_and_add(&hook_release,0))usleep(1000);
}
struct race_ctx{struct i9100_audio_platform_owner_handle *h;int rc;IOService *service;struct i9100_audio_platform_owner_status st;};
static void *status_thread(void *arg){race_ctx *c=(race_ctx *)arg;c->rc=i9100_audio_platform_owner_status(c->h,&c->st);return 0;}
static void *close_thread(void *arg){race_ctx *c=(race_ctx *)arg;c->rc=i9100_audio_platform_owner_close(c->h);return 0;}
static void *service_thread(void *arg){race_ctx *c=(race_ctx *)arg;c->service=i9100_audio_platform_owner_service_retain(c->h);c->rc=c->service?0:-1;return 0;}
static void race_reset(unsigned mode)
{hook_mode=mode;hook_entered=0;hook_release=0;hook_target=1;}
static void race_allow(){__sync_lock_test_and_set(&hook_release,1U);hook_mode=0;}
static void thread_close_status_race()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h));race_ctx c={&h,0,nullptr,{}};pthread_t t;race_reset(1);
 assert(!pthread_create(&t,nullptr,status_thread,&c));
 while(!__sync_fetch_and_add(&hook_entered,0))usleep(1000);
 assert(i9100_audio_platform_owner_close(&h)==I9100_AUDIO_OWNER_BUSY&&h.owned);
 race_allow();assert(!pthread_join(t,nullptr)&&!c.rc);
 assert(c.st.phase==I9100_AUDIO_OWNER_PHASE_LIVE);
 close_clean(&h);board_released();pass("thread-close-status-race");
}
static void thread_double_close_race()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h));race_ctx c={&h,0,nullptr,{}};pthread_t t;race_reset(3);
 assert(!pthread_create(&t,nullptr,close_thread,&c));
 while(!__sync_fetch_and_add(&hook_entered,0))usleep(1000);
 assert(i9100_audio_platform_owner_close(&h)==I9100_AUDIO_OWNER_BUSY&&h.owned);
 race_allow();assert(!pthread_join(t,nullptr)&&!c.rc&&!h.owned);
 board_released();pass("thread-double-close-race");
}
static void thread_service_close_race()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h));race_ctx c={&h,0,nullptr,{}};pthread_t t;race_reset(2);
 assert(!pthread_create(&t,nullptr,service_thread,&c));
 while(!__sync_fetch_and_add(&hook_entered,0))usleep(1000);
 assert(i9100_audio_platform_owner_close(&h)==I9100_AUDIO_OWNER_BUSY&&h.owned);
 race_allow();assert(!pthread_join(t,nullptr)&&!c.rc&&c.service);
 close_clean(&h);
 IOUserClient *client=nullptr;assert(c.service->newUserClient((task_t)1,nullptr,0,nullptr,&client)!=0&&!client);
 c.service->release();
 board_released();pass("thread-service-close-race");
}

static void thread_qualified_double_close()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 assert(!open_valid(&platform,&h));
 race_ctx a={&h,0,nullptr,{}},b={&h,0,nullptr,{}};pthread_t ta,tb;race_reset(4);hook_target=2;
 assert(!pthread_create(&ta,nullptr,close_thread,&a));
 while(!__sync_fetch_and_add(&hook_entered,0))usleep(1000);
 assert(!pthread_create(&tb,nullptr,close_thread,&b));
 while(__sync_fetch_and_add(&hook_entered,0)<2)usleep(1000);
 race_allow();assert(!pthread_join(ta,nullptr)&&!pthread_join(tb,nullptr));
 assert((a.rc==0)+(b.rc==0)<=1);
 assert((a.rc==I9100_AUDIO_OWNER_BUSY||!a.rc)&&(b.rc==I9100_AUDIO_OWNER_BUSY||!b.rc));
 if(h.owned)close_clean(&h); else assert(!parent.parent_holds);board_released();pass("thread-qualified-double-close");
}
static volatile unsigned pin_block_enter,pin_block_release,pin_block_fail;
static int blocking_pin(void *cookie)
{
 pin_cookie_seen=cookie;pin_count++;event(EV_PIN);
 __sync_lock_test_and_set(&pin_block_enter,1U);
 while(!__sync_fetch_and_add(&pin_block_release,0))usleep(1000);
 return pin_block_fail?I9100_AUDIO_OWNER_PROVIDER:0;
}
struct open_ctx{IOService *platform;struct i9100_audio_platform_owner_handle *h;int rc;};
static void *open_thread(void *arg){open_ctx *c=(open_ctx *)arg;c->rc=open_valid(c->platform,c->h);return 0;}
static void thread_building_rollback_status()
{
 reset_world();IOService platform;struct i9100_audio_platform_owner_handle h={};
 owner_evidence.pin=blocking_pin;pin_block_enter=pin_block_release=0;pin_block_fail=1;
 open_ctx oc={&platform,&h,-1};pthread_t ot;assert(!pthread_create(&ot,nullptr,open_thread,&oc));
 while(!__sync_fetch_and_add(&pin_block_enter,0))usleep(1000);
 race_ctx sc={&h,0,nullptr,{}};pthread_t sthr;assert(!pthread_create(&sthr,nullptr,status_thread,&sc));
 assert(!pthread_join(sthr,nullptr));assert(sc.rc==I9100_AUDIO_OWNER_BUSY);
 __sync_lock_test_and_set(&pin_block_release,1U);assert(!pthread_join(ot,nullptr));
 assert(oc.rc!=0&&!h.owned);
 struct i9100_audio_platform_owner_status st;assert(i9100_audio_platform_owner_status(&h,&st)==I9100_AUDIO_OWNER_OWNER);
 board_released();pass("thread-building-rollback-status");
}
static void thread_zero_handle_read_windows()
{
 reset_world();IOService platform;
 void *mem=mmap(nullptr,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
 assert(mem!=MAP_FAILED&&!((uintptr_t)mem&4095U));
 struct i9100_audio_platform_owner_handle *h=(struct i9100_audio_platform_owner_handle *)mem;
 memset(mem,0,4096);
 struct i9100_audio_platform_owner_status st;
 assert(!mprotect(mem,4096,PROT_NONE));
 assert(i9100_audio_platform_owner_status(h,&st)==I9100_AUDIO_OWNER_OWNER);
 assert(i9100_audio_platform_owner_close(h)==I9100_AUDIO_OWNER_OWNER);
 assert(!i9100_audio_platform_owner_service_retain(h));
 assert(!mprotect(mem,4096,PROT_READ|PROT_WRITE));

 owner_evidence.pin=blocking_pin;pin_block_enter=pin_block_release=0;pin_block_fail=0;
 open_ctx oc={&platform,h,-1};pthread_t ot;assert(!pthread_create(&ot,nullptr,open_thread,&oc));
 while(!__sync_fetch_and_add(&pin_block_enter,0))usleep(1000);
 assert(!mprotect(mem,4096,PROT_NONE));
 assert(i9100_audio_platform_owner_status(h,&st)==I9100_AUDIO_OWNER_BUSY);
 assert(i9100_audio_platform_owner_close(h)==I9100_AUDIO_OWNER_BUSY);
 assert(!i9100_audio_platform_owner_service_retain(h));
 assert(!mprotect(mem,4096,PROT_READ|PROT_WRITE));
 __sync_lock_test_and_set(&pin_block_release,1U);assert(!pthread_join(ot,nullptr));
 assert(!oc.rc&&h->owned);

 race_ctx c={h,0,nullptr,{}};pthread_t ct;race_reset(5);
 assert(!pthread_create(&ct,nullptr,close_thread,&c));
 while(!__sync_fetch_and_add(&hook_entered,0))usleep(1000);
 assert(!mprotect(mem,4096,PROT_NONE));
 assert(i9100_audio_platform_owner_status(h,&st)==I9100_AUDIO_OWNER_BUSY);
 assert(i9100_audio_platform_owner_close(h)==I9100_AUDIO_OWNER_BUSY);
 assert(!i9100_audio_platform_owner_service_retain(h));
 assert(!mprotect(mem,4096,PROT_READ|PROT_WRITE));
 race_allow();assert(!pthread_join(ct,nullptr)&&!c.rc&&!h->owned);
 assert(!parent.parent_holds);
 board_released();pass("thread-zero-handle-read-windows");
}

int main(int argc,char **argv)
{
 assert(argc==2);
 const char *n=argv[1];
 if(!strcmp(n,"disabled-zero"))disabled_zero();
 else if(!strcmp(n,"missing-provider-zero"))missing_zero();
 else if(!strcmp(n,"free-admission-owner-error"))free_admission_owner_error();
 else if(!strcmp(n,"open-dirty-out-reservation-release"))open_dirty_out_reservation_release();
 else if(!strcmp(n,"valid-live-close"))valid_live_close();
 else if(!strcmp(n,"live-second-reject"))live_second_reject();
 else if(!strcmp(n,"building-reentry-reject"))building_reentry_reject();
 else if(!strcmp(n,"inconsistent-reject"))inconsistent_reject();
 else if(!strcmp(n,"unsafe-output-reject"))unsafe_output_reject();
 else if(!strcmp(n,"live-client-busy-close"))live_client_busy_close();
 else if(!strcmp(n,"close-failure-debt-retry"))close_failure_debt_retry();
 else if(!strcmp(n,"constructor-partial-debt"))constructor_partial_debt();
 else if(!strcmp(n,"user-factory-partial-debt"))user_factory_partial_debt();
 else if(!strcmp(n,"revocation-new-old-cleanup"))revocation_new_old_cleanup();
 else if(!strcmp(n,"stale-copy-reject"))stale_copy_reject();
 else if(!strcmp(n,"close-order-events"))close_order_events();
 else if(!strcmp(n,"provider-callback-failures"))provider_callback_failures();
 else if(!strcmp(n,"post-pin-output-reject"))post_pin_output_reject();
 else if(!strcmp(n,"callback-identity-stable"))callback_identity_stable();
 else if(!strcmp(n,"check-mutation-output-reject"))check_mutation_output_reject();
 else if(!strcmp(n,"snapshot-immutable-status"))snapshot_immutable_status();
 else if(!strcmp(n,"aba-generation-reject"))aba_generation_reject();
 else if(!strcmp(n,"retained-service-lifetime"))retained_service_lifetime();
 else if(!strcmp(n,"thread-close-status-race"))thread_close_status_race();
 else if(!strcmp(n,"thread-double-close-race"))thread_double_close_race();
 else if(!strcmp(n,"thread-service-close-race"))thread_service_close_race();
 else if(!strcmp(n,"thread-qualified-double-close"))thread_qualified_double_close();
 else if(!strcmp(n,"thread-building-rollback-status"))thread_building_rollback_status();
 else if(!strcmp(n,"thread-zero-handle-read-windows"))thread_zero_handle_read_windows();
 else assert(!"unknown scenario");
 mprotect(board_audss,4096,PROT_READ|PROT_WRITE);mprotect(board_i2s,4096,PROT_READ|PROT_WRITE);fflush(stdout);
 return 0;
}
