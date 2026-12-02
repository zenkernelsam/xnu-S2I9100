/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_wireless_supply_arbiter.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <machine/machine_routines.h>
#include <string.h>

#ifdef I9100_WSA_MODEL_HOOK
extern "C" void i9100_wsa_model_hook(int point);
#define WSA_HOOK(point) i9100_wsa_model_hook(point)
#else
#define WSA_HOOK(point) ((void)0)
#endif

/* compile-time narrowable generation ceiling so host tests can drive the
 * exhaustion path without four billion open/close cycles. */
#ifndef I9100_WSA_GENERATION_LIMIT
#define I9100_WSA_GENERATION_LIMIT 0xffffff00U
#endif

struct i9100_wireless_supply_arbiter {
 uintptr_t self;
 IOService *platform;
 struct i9100_wsa_evidence evidence;
 struct i9100_wsa_claims claims;
 struct i9100_native_parent_hold parent_hold;
 uint32_t generation,phase;
 uint32_t platform_retained,evidence_pinned,parent_borrowed;
 uint32_t close_stage;
 int32_t error,cleanup_error;
 uint32_t external_sd_leases,wireless_leases;
 uint32_t lease_high_water,leases_acquired,leases_released;
 uint32_t wireless_stop_releases,wireless_crash_releases;
 uint32_t wireless_revoke_releases,wireless_force_close_releases;
 uint32_t poweroff_requests,poweroff_pending,poweroff_count,poweroff_executed;
 uint32_t bounded_refusals,missing_lpo_refusals,missing_external_refusals;
 uint32_t next_lease_id;
 uint32_t lock;
 /* counts lease-id generation exhaustion refusals: the lease id space is
  * itself a generation space, and hitting its ceiling is a terminal
  * diagnostic for this arbiter instance. */
 uint32_t generation_exhausted;
};

enum {RES_FREE=0,RES_BUILDING=1,RES_LIVE=2,RES_CLOSING=3,RES_FAILED=4};
static volatile uint32_t reservation_state;
static volatile uint32_t reservation_generation;
static volatile uint32_t next_generation;
static volatile struct i9100_wireless_supply_arbiter *reservation_owner;
static volatile uint32_t admission_holds;

#ifdef I9100_WSA_MODEL_HOOK
extern "C" void i9100_wsa_model_force_generation_exhausted(void)
{__sync_lock_test_and_set(&next_generation,I9100_WSA_GENERATION_LIMIT);}
#endif

static int admission_begin(void)
{
 __sync_add_and_fetch(&admission_holds,1U);
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if(state==RES_LIVE)return 0;
 __sync_sub_and_fetch(&admission_holds,1U);
 return state==RES_FREE?I9100_WSA_OWNER:I9100_WSA_BUSY;
}
static void admission_end(void)
{__sync_sub_and_fetch(&admission_holds,1U);}

static struct i9100_wireless_supply_arbiter *qualify(struct i9100_wireless_supply_arbiter_handle *h,int *error)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_wireless_supply_arbiter_handle)-1U))){*error=I9100_WSA_ARGUMENT;return 0;}
 if(h->self!=(uintptr_t)h||h->owned!=1||!h->generation||
    h->generation!=__sync_fetch_and_add(&reservation_generation,0)||
    h->arbiter!=__sync_fetch_and_add(&reservation_owner,0)){*error=I9100_WSA_OWNER;return 0;}
 struct i9100_wireless_supply_arbiter *a=h->arbiter;
 if(!a||a->self!=(uintptr_t)a||a->generation!=h->generation){*error=I9100_WSA_OWNER;return 0;}
 return a;
}

static int validate_claims(const struct i9100_wsa_claims *c)
{
 if(!c||c->abi!=I9100_WSA_CLAIMS_ABI||c->size<sizeof(*c))return I9100_WSA_PROVIDER;
 /* programmed selector/millivolt values are informational only; the
  * arbiter neither requires nor validates them electrically. */
 return 0;
}

static int validate_evidence(const struct i9100_wsa_evidence *e)
{
 if(!e||e->abi!=I9100_WSA_ABI||e->size<sizeof(*e)||e->ready!=1||
    !e->claims||!e->pin||!e->check||!e->power_off||!e->release)
  return I9100_WSA_PROVIDER;
 return 0;
}

static void remember_error(struct i9100_wireless_supply_arbiter *a,int e)
{if(a&&!a->error)a->error=e;}

static int cleanup_resources(struct i9100_wireless_supply_arbiter *a)
{
 int e;
 if(a->parent_borrowed){
  a->close_stage=1;e=i9100_peripheral_parent_release(&a->parent_hold);
  if(e)return e;a->parent_borrowed=0;
 }
 if(a->evidence_pinned){
  a->close_stage=2;e=a->evidence.release(a->evidence.cookie);
  if(e)return e;a->evidence_pinned=0;
 }
 if(a->platform_retained){
  a->close_stage=3;a->platform->release();a->platform=0;a->platform_retained=0;
 }
 a->close_stage=4;return 0;
}

static void clear_handle(struct i9100_wireless_supply_arbiter_handle *h)
{if(h&&h->self==(uintptr_t)h){h->arbiter=0;h->generation=0;h->owned=0;h->self=0;}}

static int finish_construction_failure(struct i9100_wireless_supply_arbiter *a,int e,
                                       struct i9100_wireless_supply_arbiter_handle *out)
{
 remember_error(a,e);
 int cleanup=cleanup_resources(a);
 if(cleanup)a->cleanup_error=cleanup;
 /* construction failure is transient, not terminal: every resource is
  * already cleaned in reverse debt order, no live handle can reference
  * the object, so free it and hand the reservation back to FREE - the
  * integrator may fix its evidence and open again. */
 a->phase=I9100_WSA_PHASE_FAILED;
 if(out)clear_handle(out);
 __sync_lock_test_and_set(&reservation_owner,0);
 IOFree(a,sizeof(*a));
 __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);
 return e;
}

int i9100_wireless_supply_arbiter_open(int enabled,IOService *platform,
 const struct i9100_wsa_evidence *ev,
 struct i9100_wireless_supply_arbiter_handle *out)
{
 WSA_HOOK(1);
 if(!out||((uintptr_t)out&(_Alignof(struct i9100_wireless_supply_arbiter_handle)-1U)))return I9100_WSA_ARGUMENT;
 if(enabled!=1)return I9100_WSA_DISABLED;
 if(!platform||!ml_get_interrupts_enabled())return I9100_WSA_ARGUMENT;
 if(!__sync_bool_compare_and_swap(&reservation_state,RES_FREE,RES_BUILDING))return I9100_WSA_BUSY;
 if(out->self||out->arbiter||out->generation||out->owned){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_WSA_BUSY;}
 if(!ev){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_WSA_PROVIDER;}
 struct i9100_wsa_evidence captured=*ev;
 int e=validate_evidence(&captured);
 if(e){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return e;}
 e=validate_claims(captured.claims);
 if(e){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return e;}
 /* generation pre-check: refuse the construction that would wrap the
  * generation space or cross the compile-time narrowing ceiling, so a
  * same-address replacement can never be driven by a wrapped handle. */
 if(__sync_fetch_and_add(&next_generation,0)>=I9100_WSA_GENERATION_LIMIT){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_WSA_EXHAUSTED;}
 struct i9100_wireless_supply_arbiter *a=(struct i9100_wireless_supply_arbiter *)IOMalloc(sizeof(*a));
 if(!a){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_WSA_IO;}
 memset(a,0,sizeof(*a));
 a->self=(uintptr_t)a;
 a->phase=I9100_WSA_PHASE_BUILDING;
 a->evidence=captured;
 memcpy(&a->claims,captured.claims,sizeof(a->claims));
 a->evidence.claims=&a->claims;
 a->platform=platform;
 platform->retain();
 a->platform_retained=1;
 uint32_t generation=__sync_add_and_fetch(&next_generation,1U);
 if(!generation)generation=__sync_add_and_fetch(&next_generation,1U);
 a->generation=generation;
 out->self=(uintptr_t)out;out->arbiter=a;out->generation=generation;out->owned=1;
 __sync_lock_test_and_set(&reservation_generation,generation);
 __sync_lock_test_and_set(&reservation_owner,a);
 WSA_HOOK(2);
 e=a->evidence.pin(a->evidence.cookie);if(e)goto fail;a->evidence_pinned=1;
 WSA_HOOK(3);
 e=a->evidence.check(a->evidence.cookie,&a->claims);if(e)goto fail;
 e=i9100_peripheral_parent_borrow(&a->parent_hold);if(e)goto fail;a->parent_borrowed=1;
 if(!a->parent_hold.context){e=I9100_WSA_OWNER;goto fail;}
 a->next_lease_id=1;
 a->phase=I9100_WSA_PHASE_LIVE;
 __sync_lock_test_and_set(&reservation_state,RES_LIVE);
 WSA_HOOK(4);
 return 0;
fail:
 return finish_construction_failure(a,e,out);
}

static void wsa_lock(struct i9100_wireless_supply_arbiter *a);
static void wsa_unlock(struct i9100_wireless_supply_arbiter *a);

static int valid_token(struct i9100_wireless_supply_arbiter *a,struct i9100_wsa_lease_token *t)
{
 if(!t||t->self!=(uintptr_t)t||t->live!=1)return 0;
 if(t->arbiter!=a||t->arbiter_generation!=a->generation)return 0;
 if(t->lease_class!=I9100_WSA_LEASE_EXTERNAL_SD&&t->lease_class!=I9100_WSA_LEASE_WIRELESS)return 0;
 return 1;
}

int i9100_wireless_supply_arbiter_acquire(struct i9100_wireless_supply_arbiter_handle *h,
 int lease_class,struct i9100_wsa_lease_token *out)
{
 int ae=admission_begin();if(ae)return ae;
 int e=0;
 struct i9100_wireless_supply_arbiter *a=qualify(h,&e);
 if(!a){admission_end();return e;}
 if(!out){admission_end();return I9100_WSA_ARGUMENT;}
 memset(out,0,sizeof(*out));
 if(lease_class!=I9100_WSA_LEASE_EXTERNAL_SD&&lease_class!=I9100_WSA_LEASE_WIRELESS){
  admission_end();return I9100_WSA_ARGUMENT;}
 if(a->phase!=I9100_WSA_PHASE_LIVE){admission_end();return I9100_WSA_OWNER;}
 if(lease_class==I9100_WSA_LEASE_WIRELESS){
  /* bounded refusal discipline: no external-SD presence declaration or
   * no LPO declaration means the wireless client cannot prove the shared
   * rail topology it is about to borrow. Never derive either implicitly. */
  if(a->claims.external_sd_present!=1){
   __sync_add_and_fetch(&a->bounded_refusals,1U);
   __sync_add_and_fetch(&a->missing_external_refusals,1U);
   admission_end();return I9100_WSA_REFUSED;
  }
  if(a->claims.lpo_declared!=1){
   __sync_add_and_fetch(&a->bounded_refusals,1U);
   __sync_add_and_fetch(&a->missing_lpo_refusals,1U);
   admission_end();return I9100_WSA_REFUSED;
  }
 }
 uint32_t id=__sync_fetch_and_add(&a->next_lease_id,1U);
 if(!id||id>=0xffffff00U){__sync_add_and_fetch(&a->generation_exhausted,1U);admission_end();return I9100_WSA_EXHAUSTED;}
 wsa_lock(a);
 if(lease_class==I9100_WSA_LEASE_EXTERNAL_SD)
  a->external_sd_leases++;
 else
  a->wireless_leases++;
 uint32_t total=a->external_sd_leases+a->wireless_leases;
 if(total>a->lease_high_water)a->lease_high_water=total;
 a->leases_acquired++;
 wsa_unlock(a);
 out->self=(uintptr_t)out;
 out->arbiter=a;
 out->lease_id=id;
 out->arbiter_generation=a->generation;
 out->lease_class=(uint32_t)lease_class;
 out->live=1;
 WSA_HOOK(5);
 admission_end();
 return 0;
}

static void note_wireless_cause(struct i9100_wireless_supply_arbiter *a,int cause)
{
 if(cause==I9100_WSA_CAUSE_STOP)__sync_add_and_fetch(&a->wireless_stop_releases,1U);
 else if(cause==I9100_WSA_CAUSE_CRASH)__sync_add_and_fetch(&a->wireless_crash_releases,1U);
 else if(cause==I9100_WSA_CAUSE_REVOKE)__sync_add_and_fetch(&a->wireless_revoke_releases,1U);
 else if(cause==I9100_WSA_CAUSE_FORCE_CLOSE)__sync_add_and_fetch(&a->wireless_force_close_releases,1U);
}

/* The one and only place the integrator power_off hook may run: a
 * transition to zero total leases with a pending request inside a live
 * arbiter. The external-SD lease count participates in the total, so the
 * hard invariant holds by construction - no wireless teardown path can
 * produce a power-off while the external SD still borrows the rail. */
/* lease-count mutation, the pending flag, the once-per-live latch and the
 * power_off trigger form one serialized critical section: a concurrent
 * acquire() either lands before the zero decision (and blocks power-off)
 * or after the power-off completed - never in between. */
static void wsa_lock(struct i9100_wireless_supply_arbiter *a)
{while(__sync_lock_test_and_set(&a->lock,1U)){}}
static void wsa_unlock(struct i9100_wireless_supply_arbiter *a)
{__sync_lock_release(&a->lock);}

/* caller must hold wsa_lock */
static void maybe_poweroff(struct i9100_wireless_supply_arbiter *a)
{
 if(a->phase!=I9100_WSA_PHASE_LIVE)return;
 if(!a->poweroff_pending||a->poweroff_executed)return;
 if(a->external_sd_leases||a->wireless_leases)return;
 a->poweroff_pending=0;
 /* exactly one power_off per live phase, latched before firing: neither
  * repeated single-threaded requests nor concurrent release+request
  * races can trigger the integrator hook a second time. */
 a->poweroff_executed=1U;
 WSA_HOOK(6);
 if(!a->evidence.power_off(a->evidence.cookie))
  __sync_add_and_fetch(&a->poweroff_count,1U);
}

int i9100_wireless_supply_arbiter_release(struct i9100_wireless_supply_arbiter_handle *h,
 struct i9100_wsa_lease_token *tk,int cause)
{
 int ae=admission_begin();if(ae)return ae;
 int e=0;
 struct i9100_wireless_supply_arbiter *a=qualify(h,&e);
 if(!a){admission_end();return e;}
 if(!valid_token(a,tk)){admission_end();return I9100_WSA_OWNER;}
 /* exactly one release may win the token: the CAS loser never reaches the
  * lease counters, so a concurrent double-release of the same token can
  * never drive them negative. */
 if(!__sync_bool_compare_and_swap(&tk->live,1U,0U)){admission_end();return I9100_WSA_OWNER;}
 wsa_lock(a);
 if(tk->lease_class==I9100_WSA_LEASE_EXTERNAL_SD)
  a->external_sd_leases--;
 else{
  a->wireless_leases--;
  note_wireless_cause(a,cause);
 }
 a->leases_released++;
 WSA_HOOK(7);
 maybe_poweroff(a);
 wsa_unlock(a);
 tk->arbiter=0;
 tk->self=0;
 admission_end();
 return 0;
}

int i9100_wireless_supply_arbiter_poweroff_request(struct i9100_wireless_supply_arbiter_handle *h)
{
 int ae=admission_begin();if(ae)return ae;
 int e=0;
 struct i9100_wireless_supply_arbiter *a=qualify(h,&e);
 if(!a){admission_end();return e;}
 if(a->phase!=I9100_WSA_PHASE_LIVE){admission_end();return I9100_WSA_OWNER;}
 __sync_add_and_fetch(&a->poweroff_requests,1U);
 wsa_lock(a);
 if(a->poweroff_executed){
  /* the single power-off of this live phase already fired: any further
   * request is bounded and never re-triggers the integrator hook. */
  int rrc=a->poweroff_count?0:I9100_WSA_IO;
  wsa_unlock(a);admission_end();return rrc;
 }
 a->poweroff_pending=1;
 int deferred=(a->external_sd_leases||a->wireless_leases)?1:0;
 if(!deferred)maybe_poweroff(a);
 int rc=deferred?I9100_WSA_DEFERRED:(a->poweroff_count?0:I9100_WSA_IO);
 wsa_unlock(a);
 admission_end();
 return rc;
}

int i9100_wireless_supply_arbiter_status(struct i9100_wireless_supply_arbiter_handle *h,
 struct i9100_wsa_status *s)
{
 int ae=admission_begin();if(ae)return ae;
 int e=0;
 struct i9100_wireless_supply_arbiter *a=qualify(h,&e);
 if(!a){admission_end();return e;}
 if(!s){admission_end();return I9100_WSA_ARGUMENT;}
 memset(s,0,sizeof(*s));
 s->phase=a->phase;
 s->generation=a->generation;
 s->platform_retained=a->platform_retained;
 s->evidence_pinned=a->evidence_pinned;
 s->parent_borrowed=a->parent_borrowed;
 s->close_stage=a->close_stage;
 s->error=a->error;
 s->cleanup_error=a->cleanup_error;
 s->external_sd_leases=__sync_fetch_and_add(&a->external_sd_leases,0);
 s->wireless_leases=__sync_fetch_and_add(&a->wireless_leases,0);
 s->total_leases=s->external_sd_leases+s->wireless_leases;
 s->lease_high_water=a->lease_high_water;
 s->leases_acquired=a->leases_acquired;
 s->leases_released=a->leases_released;
 s->wireless_stop_releases=a->wireless_stop_releases;
 s->wireless_crash_releases=a->wireless_crash_releases;
 s->wireless_revoke_releases=a->wireless_revoke_releases;
 s->wireless_force_close_releases=a->wireless_force_close_releases;
 s->poweroff_requests=a->poweroff_requests;
 s->poweroff_pending=a->poweroff_pending;
 s->poweroff_count=__sync_fetch_and_add(&a->poweroff_count,0);
 s->bounded_refusals=a->bounded_refusals;
 s->missing_lpo_refusals=a->missing_lpo_refusals;
 s->missing_external_refusals=a->missing_external_refusals;
 /* hardwired zero by construction: programmed register values are not
  * electrical proof and the arbiter never upgrades them. */
 s->wiring_verified=0;
 s->electrical_verified=0;
 s->generation_exhausted=a->generation_exhausted;
 admission_end();
 return 0;
}

int i9100_wireless_supply_arbiter_close(struct i9100_wireless_supply_arbiter_handle *h)
{
 int e=0;
 struct i9100_wireless_supply_arbiter *a=qualify(h,&e);
 if(!a)return e;
 /* a retry after a failed close re-enters in RES_FAILED with the
  * remaining debt preserved; any other state is a busy refusal. */
 uint32_t prev=__sync_fetch_and_add(&reservation_state,0);
 uint32_t restore;
 if(prev==RES_LIVE){
  if(__sync_val_compare_and_swap(&reservation_state,RES_LIVE,RES_CLOSING)!=RES_LIVE)
   return I9100_WSA_BUSY;
  restore=RES_LIVE;
 }else if(prev==RES_FAILED){
  /* a retry after a failed close must win the same CAS race: only one
   * thread may re-enter the teardown, everyone else stays busy. */
  if(__sync_val_compare_and_swap(&reservation_state,RES_FAILED,RES_CLOSING)!=RES_FAILED)
   return I9100_WSA_BUSY;
  restore=RES_FAILED;
 }else return I9100_WSA_BUSY;
 a->phase=I9100_WSA_PHASE_CLOSING;
 /* no new admissions can begin once the state left LIVE; wait for the
  * in-flight operations to drain before touching the teardown. */
 for(unsigned spin=0;spin<1000000U&&__sync_fetch_and_add(&admission_holds,0);spin++);
 if(__sync_fetch_and_add(&admission_holds,0)){
  /* operations are still in flight: freeing now would be a UAF. Restore
   * the pre-close state with all debt preserved and report busy. The
   * phase must mirror the restored reservation state so the arbiter is
   * never stranded in a half-closing limbo. */
  a->phase=restore==RES_LIVE?I9100_WSA_PHASE_LIVE:I9100_WSA_PHASE_FAILED;
  __sync_lock_test_and_set(&reservation_state,restore);
  return I9100_WSA_BUSY;
 }
 /* force-close accounting: outstanding wireless leases are revoked, but
  * a closing arbiter NEVER invokes power_off - abandoning the pending
  * request is the safe side, and the hard invariant still applies. */
 wsa_lock(a);
 uint32_t wl=a->wireless_leases;
 if(wl){
  a->wireless_force_close_releases+=wl;
  a->wireless_leases=0;
 }
 a->poweroff_pending=0;
 wsa_unlock(a);
 WSA_HOOK(8);
 int cleanup=cleanup_resources(a);
 if(cleanup){
  remember_error(a,cleanup);
  a->cleanup_error=cleanup;
  a->phase=I9100_WSA_PHASE_FAILED;
  __sync_lock_test_and_set(&reservation_state,RES_FAILED);
  return cleanup;
 }
 __sync_lock_test_and_set(&reservation_owner,0);
 __sync_lock_test_and_set(&reservation_state,RES_FREE);
 clear_handle(h);
 IOFree(a,sizeof(*a));
 WSA_HOOK(9);
 return 0;
}
