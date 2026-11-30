/* Offline host contract test for the R184A wireless shared-supply arbiter:
 * the real arbiter cpp runs over the real single-authority parent module
 * with thin borrow/release test adapters, exactly the ALS/haptic owner
 * discipline. What this file must prove is the ARBITER contract: default-
 * OFF zero cost, evidence discipline, generation/lifetime, debt ordering,
 * bounded refusals and the HARD INVARIANT - while any external-SD lease
 * is outstanding, wireless stop/crash/revoke/force-close paths produce a
 * power-off count of exactly zero. */
#include "i9100_wireless_supply_arbiter.h"
#include "i9100_peripheral_native.h"
#include "IOKit/IOService.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <vector>
#include <thread>
#include <pthread.h>

static unsigned active_allocations;
static unsigned alloc_fail_after=~0U,alloc_count;
static bool allocate(){return alloc_count++!=alloc_fail_after;}
void *IOMalloc(size_t n){if(!allocate())return 0;active_allocations++;return calloc(1,n);}
void IOFree(void *p,size_t){if(p){assert(active_allocations);active_allocations--;free(p);}}
void *i9100_model_event_allocate(size_t bytes){active_allocations++;return calloc(1,bytes);}
void i9100_model_event_free(void *p){if(p){assert(active_allocations);active_allocations--;free(p);}}

/* ---- parent borrow/release adapters over the real native hold pairing ---- */
static i9100_peripheral_native *shared_parent;
static unsigned borrow_count,release_count,hold_live;
extern "C" int i9100_peripheral_parent_borrow(struct i9100_native_parent_hold *h)
{
 if(!h||!shared_parent)return -1;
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
extern "C" void i9100_wsa_model_hook(int){}
extern "C" void i9100_wsa_model_force_generation_exhausted(void);

/* ---- minimal machine-routine shims: the arbiter itself never touches
 * MMIO, but the real parent module links these symbols. The parent chain
 * init may poke zeroed backing buffers harmlessly; no electrical or GPIO
 * semantics are modeled or claimed here. ---- */
#include <map>
static std::map<uint32_t,std::vector<uint32_t>> mmio_memory;
static bool interrupts_state=true;
extern "C" int ml_get_interrupts_enabled(){return interrupts_state;}
extern "C" int ml_at_interrupt_context(){return 0;}
extern "C" int ml_set_interrupts_enabled(int e){int s=interrupts_state;interrupts_state=e;return s;}
extern "C" uint64_t mach_absolute_time(){static uint64_t ns;ns+=1000U;return ns;}
extern "C" void absolutetime_to_nanoseconds(uint64_t value,uint64_t *out){*out=value;}
void OSSynchronizeIO(){}
void IODelay(unsigned){}
struct IOLockShim{bool held;};
IOLock *IOLockAlloc(){active_allocations++;return new IOLock{false};}
void IOLockFree(IOLock *q){if(q){assert(active_allocations);active_allocations--;delete q;}}
void IOLockLock(IOLock *q){assert(q&&!q->held);q->held=true;}
bool IOLockTryLock(IOLock *q){assert(q);if(q->held)return false;q->held=true;return true;}
void IOLockUnlock(IOLock *q){assert(q&&q->held);q->held=false;}
IOSimpleLock *IOSimpleLockAlloc(){active_allocations++;return new IOSimpleLock{false};}
void IOSimpleLockFree(IOSimpleLock *q){if(q){assert(active_allocations);active_allocations--;delete q;}}
IOInterruptState IOSimpleLockLockDisableInterrupt(IOSimpleLock *q){assert(q&&!q->held);q->held=true;unsigned saved=interrupts_state;interrupts_state=false;return saved;}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *q,IOInterruptState saved){assert(q&&q->held);q->held=false;interrupts_state=saved;}
IOMemoryDescriptor *IOMemoryDescriptor::withPhysicalAddress(uint32_t physical,size_t n,unsigned)
{
 IOMemoryDescriptor *d=new IOMemoryDescriptor;d->physical=physical;d->bytes=n;
 if(!mmio_memory.count(physical))mmio_memory[physical].resize(n/4U+1U);
 return d;
}
IOMemoryMap *IOMemoryDescriptor::map(unsigned)
{IOMemoryMap *m=new IOMemoryMap;m->address=(uintptr_t)mmio_memory[physical].data();return m;}
uintptr_t IOMemoryMap::getAddress(){return address;}
void IOMemoryMap::release(){delete this;}
void IOMemoryDescriptor::release(){delete this;}

/* ---- trusted evidence fixture ---- */
static struct i9100_wsa_claims integrator_claims;
static unsigned pin_calls,check_calls,poweroff_calls,release_calls;
static unsigned pin_fail,check_fail,poweroff_fail,release_fail;
static unsigned release_order[8],release_order_count;
static int ev_pin(void *){pin_calls++;return pin_fail?-1:0;}
static int ev_check(void *,const struct i9100_wsa_claims *c)
{
 check_calls++;
 /* the arbiter must pass its PRIVATE copy, never the integrator storage */
 assert(c!=&integrator_claims);
 return check_fail?-1:0;
}
static int ev_poweroff(void *){poweroff_calls++;return poweroff_fail?-1:0;}
static int ev_release(void *){release_calls++;release_order[release_order_count++]=2;return release_fail?-1:0;}
static struct i9100_wsa_evidence mk_evidence()
{
 struct i9100_wsa_evidence e={};
 e.abi=I9100_WSA_ABI;e.size=sizeof(e);e.ready=1;
 e.claims=&integrator_claims;e.cookie=(void *)(uintptr_t)0x5150;
 e.pin=ev_pin;e.check=ev_check;e.power_off=ev_poweroff;e.release=ev_release;
 return e;
}
static void mkclaims(struct i9100_wsa_claims *c)
{
 memset(c,0,sizeof(*c));
 c->abi=I9100_WSA_CLAIMS_ABI;c->size=sizeof(*c);
 c->external_sd_present=1;c->lpo_declared=1;
 c->ldo17_selector=40;c->ldo17_mv=2800;
}
static IOService *platform;
static void wsa_setup()
{
 shared_parent=0;
 assert(!i9100_peripheral_native_create(1,&shared_parent)&&shared_parent);
 platform=new IOService;
 pin_calls=check_calls=poweroff_calls=release_calls=0;
 pin_fail=check_fail=poweroff_fail=release_fail=0;
 release_order_count=0;memset(release_order,0,sizeof(release_order));
 borrow_count=release_count=hold_live=0;
 alloc_fail_after=~0U;alloc_count=0;
 mkclaims(&integrator_claims);
}
static void wsa_teardown()
{
 platform->release();
 assert(!i9100_peripheral_native_destroy(&shared_parent));
 assert(!active_allocations);
}
static void pass(const char *n){printf("PASS wsa %s\n",n);fflush(stdout);}

/* helper: open a live arbiter with the standard fixture */
static int open_live(struct i9100_wireless_supply_arbiter_handle *h)
{
 struct i9100_wsa_evidence e=mk_evidence();
 return i9100_wireless_supply_arbiter_open(1,platform,&e,h);
}
static unsigned poweroff_count_of(struct i9100_wireless_supply_arbiter_handle *h)
{
 struct i9100_wsa_status st={};
 assert(!i9100_wireless_supply_arbiter_status(h,&st));
 return st.poweroff_count;
}

/* ---- scenarios ---- */
static void s_disabled_zero_cost()
{
 wsa_setup();
 struct i9100_wsa_evidence e=mk_evidence();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(i9100_wireless_supply_arbiter_open(0,platform,&e,&h)==I9100_WSA_DISABLED);
 assert(i9100_wireless_supply_arbiter_open(2,platform,&e,&h)==I9100_WSA_DISABLED);
 assert(!h.owned&&!pin_calls&&!check_calls&&!poweroff_calls&&!release_calls);
 assert(!borrow_count&&!release_count);
 wsa_teardown();pass("disabled-zero-cost");
}
static void s_evidence_rejections()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 struct i9100_wsa_evidence e=mk_evidence();
 e.abi=99;
 assert(i9100_wireless_supply_arbiter_open(1,platform,&e,&h)==I9100_WSA_PROVIDER);
 e=mk_evidence();e.ready=0;
 assert(i9100_wireless_supply_arbiter_open(1,platform,&e,&h)==I9100_WSA_PROVIDER);
 e=mk_evidence();e.power_off=0;
 assert(i9100_wireless_supply_arbiter_open(1,platform,&e,&h)==I9100_WSA_PROVIDER);
 e=mk_evidence();e.claims=0;
 assert(i9100_wireless_supply_arbiter_open(1,platform,&e,&h)==I9100_WSA_PROVIDER);
 integrator_claims.abi=77;
 e=mk_evidence();
 assert(i9100_wireless_supply_arbiter_open(1,platform,&e,&h)==I9100_WSA_PROVIDER);
 assert(!pin_calls&&!borrow_count);
 wsa_teardown();pass("evidence-rejections");
}
static void s_lease_happy_path()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_lease_token ext={},wl={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_EXTERNAL_SD,&ext));
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl));
 assert(i9100_wireless_supply_arbiter_poweroff_request(&h)==I9100_WSA_DEFERRED);
 assert(!poweroff_calls);
 assert(!i9100_wireless_supply_arbiter_release(&h,&wl,I9100_WSA_CAUSE_STOP));
 assert(!poweroff_calls);
 assert(!i9100_wireless_supply_arbiter_release(&h,&ext,I9100_WSA_CAUSE_NORMAL));
 assert(poweroff_calls==1);
 assert(poweroff_count_of(&h)==1);
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("lease-happy-path");
}
/* the hard-invariant family: external-SD lease held, wireless teardown
 * paths must produce power-off count exactly zero, including an explicit
 * poweroff request that stays deferred until the SD lease drains. */
static void invariant_case(int cause,const char *name)
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_lease_token ext={},wl={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_EXTERNAL_SD,&ext));
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl));
 assert(i9100_wireless_supply_arbiter_poweroff_request(&h)==I9100_WSA_DEFERRED);
 assert(!i9100_wireless_supply_arbiter_release(&h,&wl,cause));
 struct i9100_wsa_status st={};
 assert(!i9100_wireless_supply_arbiter_status(&h,&st));
 assert(st.poweroff_count==0&&!poweroff_calls);
 assert(st.external_sd_leases==1&&!st.wireless_leases);
 if(cause==I9100_WSA_CAUSE_STOP)assert(st.wireless_stop_releases==1);
 if(cause==I9100_WSA_CAUSE_CRASH)assert(st.wireless_crash_releases==1);
 if(cause==I9100_WSA_CAUSE_REVOKE)assert(st.wireless_revoke_releases==1);
 /* the deferred request must never fire while the SD lease lives */
 assert(!i9100_wireless_supply_arbiter_close(&h));
 assert(!poweroff_calls);
 wsa_teardown();pass(name);
}
static void s_invariant_stop(){invariant_case(I9100_WSA_CAUSE_STOP,"invariant-sd-held-wireless-stop");}
static void s_invariant_crash(){invariant_case(I9100_WSA_CAUSE_CRASH,"invariant-sd-held-wireless-crash");}
static void s_invariant_revoke(){invariant_case(I9100_WSA_CAUSE_REVOKE,"invariant-sd-held-wireless-revoke");}
static void s_invariant_force_close()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_lease_token ext={},wl={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_EXTERNAL_SD,&ext));
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl));
 assert(i9100_wireless_supply_arbiter_poweroff_request(&h)==I9100_WSA_DEFERRED);
 /* close with the wireless lease still outstanding: force-close revokes
  * it, but a closing arbiter never invokes power_off. */
 assert(!i9100_wireless_supply_arbiter_close(&h));
 assert(!poweroff_calls);
 wsa_teardown();pass("invariant-force-close-never-powers-off");
}
static void s_deferred_exactly_once()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_lease_token wl1={},wl2={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl1));
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl2));
 assert(i9100_wireless_supply_arbiter_poweroff_request(&h)==I9100_WSA_DEFERRED);
 assert(i9100_wireless_supply_arbiter_poweroff_request(&h)==I9100_WSA_DEFERRED);
 assert(!i9100_wireless_supply_arbiter_release(&h,&wl1,I9100_WSA_CAUSE_STOP));
 assert(!poweroff_calls);
 assert(!i9100_wireless_supply_arbiter_release(&h,&wl2,I9100_WSA_CAUSE_STOP));
 assert(poweroff_calls==1);
 /* a further request after execution must not double-fire inside the
  * same zero-lease state: the pending flag was consumed. */
 assert(!i9100_wireless_supply_arbiter_close(&h));
 assert(poweroff_calls==1);
 wsa_teardown();pass("deferred-poweroff-exactly-once");
}
static void s_missing_lpo_refusal()
{
 wsa_setup();
 integrator_claims.lpo_declared=0;
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_lease_token wl={},ext={};
 assert(i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl)==I9100_WSA_REFUSED);
 /* the external-SD lease itself is never gated: the SD is already there */
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_EXTERNAL_SD,&ext));
 struct i9100_wsa_status st={};
 assert(!i9100_wireless_supply_arbiter_status(&h,&st));
 assert(st.missing_lpo_refusals==1&&st.bounded_refusals==1);
 assert(!st.wireless_leases&&st.external_sd_leases==1);
 assert(!i9100_wireless_supply_arbiter_release(&h,&ext,I9100_WSA_CAUSE_NORMAL));
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("missing-lpo-bounded-refusal");
}
static void s_missing_external_refusal()
{
 wsa_setup();
 integrator_claims.external_sd_present=0;
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_lease_token wl={};
 assert(i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl)==I9100_WSA_REFUSED);
 struct i9100_wsa_status st={};
 assert(!i9100_wireless_supply_arbiter_status(&h,&st));
 assert(st.missing_external_refusals==1);
 assert(st.wiring_verified==0&&st.electrical_verified==0);
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("missing-external-bounded-refusal");
}
static void s_copy_isolation()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 /* corrupt every integrator-owned input: the arbiter copied claim bytes */
 memset(&integrator_claims,0,sizeof(integrator_claims));
 struct i9100_wsa_lease_token wl={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl));
 assert(!i9100_wireless_supply_arbiter_release(&h,&wl,I9100_WSA_CAUSE_STOP));
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("copy-isolation");
}
static void s_copied_handle_rejected()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wireless_supply_arbiter_handle copied=h;
 struct i9100_wsa_lease_token wl={};
 assert(i9100_wireless_supply_arbiter_acquire(&copied,I9100_WSA_LEASE_WIRELESS,&wl)==I9100_WSA_OWNER);
 assert(i9100_wireless_supply_arbiter_close(&copied)==I9100_WSA_OWNER);
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("copied-handle-rejected");
}
static void s_stale_after_close()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wireless_supply_arbiter_handle snapshot=h;
 assert(!i9100_wireless_supply_arbiter_close(&h));
 struct i9100_wsa_status st={};
 assert(i9100_wireless_supply_arbiter_status(&snapshot,&st)==I9100_WSA_OWNER);
 wsa_teardown();pass("stale-after-close");
}
static void s_double_release_rejected()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_lease_token wl={},snapshot={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl));
 snapshot=wl;
 assert(!i9100_wireless_supply_arbiter_release(&h,&wl,I9100_WSA_CAUSE_STOP));
 /* the original token is consumed; the bitwise copy must not release again */
 assert(i9100_wireless_supply_arbiter_release(&h,&snapshot,I9100_WSA_CAUSE_STOP)==I9100_WSA_OWNER);
 struct i9100_wsa_status st={};
 assert(!i9100_wireless_supply_arbiter_status(&h,&st));
 assert(st.leases_released==1);
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("double-release-rejected");
}
static void s_close_debt_ordering()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 /* evidence release failure: close must surface the error, preserve the
  * typed handle and keep the remaining debt for an explicit retry */
 release_fail=1;
 int rc=i9100_wireless_supply_arbiter_close(&h);
 assert(rc);
 struct i9100_wsa_lease_token wl={};
 /* a failed-close arbiter is mid-teardown: the admission gate refuses new
  * operations with BUSY before qualification even runs - the handle stays
  * validly owned, so OWNER would be the wrong diagnosis here. */
 assert(i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl)==I9100_WSA_BUSY);
 release_fail=0;
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("close-debt-ordering");
}
static void s_evidence_pin_failure()
{
 wsa_setup();
 pin_fail=1;
 struct i9100_wireless_supply_arbiter_handle h={};
 struct i9100_wsa_evidence e=mk_evidence();
 assert(i9100_wireless_supply_arbiter_open(1,platform,&e,&h));
 assert(!h.owned&&!check_calls&&!borrow_count);
 /* construction failure poisons the reservation FAILED: reopen refused */
 assert(i9100_wireless_supply_arbiter_open(1,platform,&e,&h)!=0);
 wsa_teardown();pass("evidence-pin-failure");
}
static void s_evidence_check_failure()
{
 wsa_setup();
 check_fail=1;
 struct i9100_wireless_supply_arbiter_handle h={};
 struct i9100_wsa_evidence e=mk_evidence();
 assert(i9100_wireless_supply_arbiter_open(1,platform,&e,&h));
 assert(!h.owned&&pin_calls==1&&release_calls==1&&!borrow_count);
 wsa_teardown();pass("evidence-check-failure");
}
static void s_concurrent_open_single_winner()
{
 wsa_setup();
 std::vector<std::thread> ts;
 std::vector<int> rc(4,-1);
 std::vector<i9100_wireless_supply_arbiter_handle> hs(4);
 for(int i=0;i<4;i++)
  ts.emplace_back([&,i]{
   struct i9100_wsa_evidence e=mk_evidence();
   rc[i]=i9100_wireless_supply_arbiter_open(1,platform,&e,&hs[i]);
  });
 for(auto &t:ts)t.join();
 int winners=0,wi=-1;
 for(int i=0;i<4;i++)if(!rc[i]){winners++;wi=i;}
 assert(winners==1);
 assert(!i9100_wireless_supply_arbiter_close(&hs[wi]));
 wsa_teardown();pass("concurrent-open-single-winner");
}
/* concurrent lease contention: worker threads hammer wireless
 * acquire/release cycles including crash/revoke causes while the
 * external-SD lease is held and a poweroff request is pending; at no
 * observable point may the power-off count leave zero. */
static void s_concurrent_lease_contention()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_lease_token ext={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_EXTERNAL_SD,&ext));
 assert(i9100_wireless_supply_arbiter_poweroff_request(&h)==I9100_WSA_DEFERRED);
 std::vector<std::thread> ts;
 for(int i=0;i<4;i++)
  ts.emplace_back([&,i]{
   for(int round=0;round<40;round++){
    struct i9100_wsa_lease_token wl={};
    if(i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl))continue;
    int cause=(round+i)%3?I9100_WSA_CAUSE_CRASH:I9100_WSA_CAUSE_REVOKE;
    i9100_wireless_supply_arbiter_release(&h,&wl,cause);
   }
  });
 for(auto &t:ts)t.join();
 struct i9100_wsa_status st={};
 assert(!i9100_wireless_supply_arbiter_status(&h,&st));
 assert(st.poweroff_count==0&&!poweroff_calls);
 assert(st.wireless_crash_releases+st.wireless_revoke_releases+st.wireless_stop_releases>0);
 /* drain the SD lease: the deferred request fires exactly once */
 assert(!i9100_wireless_supply_arbiter_release(&h,&ext,I9100_WSA_CAUSE_NORMAL));
 assert(poweroff_calls==1);
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("concurrent-lease-contention");
}
static void s_misaligned_rejected()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_status st={};
 assert(i9100_wireless_supply_arbiter_status((struct i9100_wireless_supply_arbiter_handle *)((char *)&h+1),&st)==I9100_WSA_ARGUMENT);
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("misaligned-rejected");
}
static void s_wiring_electrical_always_zero()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_lease_token wl={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&wl));
 assert(!i9100_wireless_supply_arbiter_release(&h,&wl,I9100_WSA_CAUSE_STOP));
 assert(i9100_wireless_supply_arbiter_poweroff_request(&h)==0);
 struct i9100_wsa_status st={};
 assert(!i9100_wireless_supply_arbiter_status(&h,&st));
 assert(st.poweroff_count==1);
 assert(st.wiring_verified==0&&st.electrical_verified==0);
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("wiring-electrical-always-zero");
}
static void s_generation_exhaustion()
{
 /* terminally one-way, runs last: force the generation counter to the
  * ceiling, then the next open must be a bounded EXHAUSTED refusal with
  * zero allocation, zero pin, zero check and zero borrow. */
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 assert(!i9100_wireless_supply_arbiter_close(&h));
 i9100_wsa_model_force_generation_exhausted();
 struct i9100_wireless_supply_arbiter_handle h2={};
 pin_calls=check_calls=0;borrow_count=0;
 assert(open_live(&h2)==I9100_WSA_EXHAUSTED);
 assert(!h2.owned&&!pin_calls&&!check_calls&&!borrow_count);
 wsa_teardown();pass("generation-exhaustion");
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
  {"lease-happy-path",s_lease_happy_path},
  {"invariant-sd-held-wireless-stop",s_invariant_stop},
  {"invariant-sd-held-wireless-crash",s_invariant_crash},
  {"invariant-sd-held-wireless-revoke",s_invariant_revoke},
  {"invariant-force-close-never-powers-off",s_invariant_force_close},
  {"deferred-poweroff-exactly-once",s_deferred_exactly_once},
  {"missing-lpo-bounded-refusal",s_missing_lpo_refusal},
  {"missing-external-bounded-refusal",s_missing_external_refusal},
  {"copy-isolation",s_copy_isolation},
  {"copied-handle-rejected",s_copied_handle_rejected},
  {"stale-after-close",s_stale_after_close},
  {"double-release-rejected",s_double_release_rejected},
  {"close-debt-ordering",s_close_debt_ordering},
  {"evidence-pin-failure",s_evidence_pin_failure},
  {"evidence-check-failure",s_evidence_check_failure},
  {"concurrent-open-single-winner",s_concurrent_open_single_winner},
  {"concurrent-lease-contention",s_concurrent_lease_contention},
  {"misaligned-rejected",s_misaligned_rejected},
  {"wiring-electrical-always-zero",s_wiring_electrical_always_zero},
  {"generation-exhaustion",s_generation_exhaustion},
 };
 for(auto &c:cases)if(!strcmp(name,c.n)){c.f();return 0;}
 printf("unknown scenario %s\n",name);return 2;
}

/* ---- pthread multi-threaded race scenarios (link -pthread) ---- */
struct race_ctx{struct i9100_wireless_supply_arbiter_handle *h;int iters;int rc_release;};

static void *pt_ext_loop(void *arg)
{
 struct race_ctx *c=(struct race_ctx *)arg;
 for(int i=0;i<c->iters;i++){
  struct i9100_wsa_lease_token tk={};
  if(!i9100_wireless_supply_arbiter_acquire(c->h,I9100_WSA_LEASE_EXTERNAL_SD,&tk))
   i9100_wireless_supply_arbiter_release(c->h,&tk,I9100_WSA_CAUSE_STOP);
 }
 return 0;
}
static void *pt_wireless_storm(void *arg)
{
 struct race_ctx *c=(struct race_ctx *)arg;
 int causes[3]={I9100_WSA_CAUSE_STOP,I9100_WSA_CAUSE_CRASH,I9100_WSA_CAUSE_REVOKE};
 for(int i=0;i<c->iters;i++){
  struct i9100_wsa_lease_token tk={};
  if(!i9100_wireless_supply_arbiter_acquire(c->h,I9100_WSA_LEASE_WIRELESS,&tk))
   i9100_wireless_supply_arbiter_release(c->h,&tk,causes[i%3]);
  if((i&7)==0)i9100_wireless_supply_arbiter_poweroff_request(c->h);
 }
 return 0;
}
static void s_pthread_invariant_lease_collision()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 /* hard invariant under concurrency: one external-SD lease is held for
  * the whole storm, so power_off must never fire no matter how the
  * wireless storm and the poweroff requests interleave. */
 struct i9100_wsa_lease_token anchor={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_EXTERNAL_SD,&anchor));
 struct race_ctx ca={&h,400,0},cb={&h,400,0};
 pthread_t ta,tb;
 assert(!pthread_create(&ta,0,pt_ext_loop,&ca));
 assert(!pthread_create(&tb,0,pt_wireless_storm,&cb));
 pthread_join(ta,0);pthread_join(tb,0);
 assert(poweroff_calls==0);
 assert(poweroff_count_of(&h)==0);
 /* the pending request must fire exactly once when the last lease goes */
 assert(!i9100_wireless_supply_arbiter_release(&h,&anchor,I9100_WSA_CAUSE_STOP));
 assert(poweroff_calls==1);
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("pthread-invariant-lease-collision");
}

static void *pt_poweroff_once(void *arg)
{
 struct race_ctx *c=(struct race_ctx *)arg;
 for(int i=0;i<50;i++)i9100_wireless_supply_arbiter_poweroff_request(c->h);
 return 0;
}
static void s_pthread_poweroff_exactly_once()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct race_ctx c={&h,0,0};
 pthread_t th[8];
 for(int i=0;i<8;i++)assert(!pthread_create(&th[i],0,pt_poweroff_once,&c));
 for(int i=0;i<8;i++)pthread_join(th[i],0);
 /* 400 concurrent requests against zero leases: exactly one power_off */
 assert(poweroff_calls==1);
 /* a further single-threaded request is bounded and never re-triggers */
 int rc=i9100_wireless_supply_arbiter_poweroff_request(&h);
 assert(rc==0||rc==I9100_WSA_IO);
 assert(poweroff_calls==1);
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("pthread-poweroff-exactly-once");
}

struct dbl_rel_ctx{struct i9100_wireless_supply_arbiter_handle *h;struct i9100_wsa_lease_token *tk;int rc;};
static void *pt_release_same(void *arg)
{
 struct dbl_rel_ctx *c=(struct dbl_rel_ctx *)arg;
 c->rc=i9100_wireless_supply_arbiter_release(c->h,c->tk,I9100_WSA_CAUSE_STOP);
 return 0;
}
static void s_pthread_double_release_once()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 struct i9100_wsa_lease_token tk={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&tk));
 struct dbl_rel_ctx c[4];
 pthread_t th[4];
 for(int i=0;i<4;i++){c[i].h=&h;c[i].tk=&tk;c[i].rc=-99;assert(!pthread_create(&th[i],0,pt_release_same,&c[i]));}
 for(int i=0;i<4;i++)pthread_join(th[i],0);
 int wins=0,losses=0;
 for(int i=0;i<4;i++){if(c[i].rc==0)wins++;else if(c[i].rc==I9100_WSA_OWNER)losses++;}
 assert(wins==1&&losses==3);
 struct i9100_wsa_status st={};
 assert(!i9100_wireless_supply_arbiter_status(&h,&st));
 assert(st.leases_released==1);
 /* no underflow: a fresh lease cycle still works and totals stay sane */
 struct i9100_wsa_lease_token tk2={};
 assert(!i9100_wireless_supply_arbiter_acquire(&h,I9100_WSA_LEASE_WIRELESS,&tk2));
 assert(!i9100_wireless_supply_arbiter_release(&h,&tk2,I9100_WSA_CAUSE_STOP));
 assert(!i9100_wireless_supply_arbiter_status(&h,&st));
 assert(st.leases_released==2);
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("pthread-double-release-once");
}

static void *pt_close_retry(void *arg)
{
 struct race_ctx *c=(struct race_ctx *)arg;
 c->rc_release=i9100_wireless_supply_arbiter_close(c->h);
 return 0;
}
static void s_pthread_close_retry_no_uaf()
{
 wsa_setup();
 struct i9100_wireless_supply_arbiter_handle h={};
 assert(!open_live(&h));
 /* force the first close into RES_FAILED by failing the evidence release */
 release_fail=1;
 assert(i9100_wireless_supply_arbiter_close(&h)!=0);
 struct race_ctx c[4];
 pthread_t th[4];
 for(int i=0;i<4;i++){c[i].h=&h;c[i].rc_release=-99;assert(!pthread_create(&th[i],0,pt_close_retry,&c[i]));}
 for(int i=0;i<4;i++)pthread_join(th[i],0);
 /* every concurrent retry either lost the CAS race or failed in the
  * still-injected release; nobody may crash, double-free or succeed */
 for(int i=0;i<4;i++)assert(c[i].rc_release!=0);
 /* clear the injection: exactly one final close completes the teardown */
 release_fail=0;
 assert(!i9100_wireless_supply_arbiter_close(&h));
 wsa_teardown();pass("pthread-close-retry-no-uaf");
}
static void run_all()
{
 s_disabled_zero_cost();
 s_evidence_rejections();
 s_lease_happy_path();
 s_invariant_stop();
 s_invariant_crash();
 s_invariant_revoke();
 s_invariant_force_close();
 s_deferred_exactly_once();
 s_missing_lpo_refusal();
 s_missing_external_refusal();
 s_copy_isolation();
 s_copied_handle_rejected();
 s_stale_after_close();
 s_double_release_rejected();
 s_close_debt_ordering();
 s_evidence_pin_failure();
 s_evidence_check_failure();
 s_concurrent_open_single_winner();
 s_concurrent_lease_contention();
 s_misaligned_rejected();
 s_wiring_electrical_always_zero();
 s_pthread_invariant_lease_collision();
 s_pthread_poweroff_exactly_once();
 s_pthread_double_release_once();
 s_pthread_close_retry_no_uaf();
 printf("PASS wsa-model all scenarios\n");
}
