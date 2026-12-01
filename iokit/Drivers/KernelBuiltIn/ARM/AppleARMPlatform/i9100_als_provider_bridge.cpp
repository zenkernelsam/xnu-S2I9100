/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_als_provider_bridge.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <machine/machine_routines.h>
#include <string.h>

#ifndef I9100_ALS_BRIDGE_GENERATION_LIMIT
#define I9100_ALS_BRIDGE_GENERATION_LIMIT (~0U)
#endif
extern "C" int PE_parse_boot_argn(const char *,void *,int);

struct i9100_als_provider_bridge_registration {
 uintptr_t self;
 struct i9100_als_provider_descriptor descriptor;
 struct i9100_als_native_config native_config;
 struct i9100_als_platform_owner_handle owner_handle;
 uint32_t generation,provider_retained;
 int32_t last_error,provider_release_error;
};

enum {
 ST_REGISTERING=7
};

static volatile uint32_t bridge_state;
static volatile uint32_t bridge_generation;
static volatile uint32_t next_generation;
static volatile struct i9100_als_provider_bridge_registration *bridge_registration;
static volatile uint32_t admission_holds;
static volatile uint32_t operation_active;

#ifdef I9100_ALS_OWNER_MODEL_HOOK
/* host-model-only test hook, mirroring the bt/als owner runtime injection
 * pattern: compiled solely in model-hook builds, never in production. */
extern "C" void i9100_als_bridge_model_force_generation_exhausted(void)
{__sync_lock_test_and_set(&next_generation,I9100_ALS_BRIDGE_GENERATION_LIMIT);}
#endif

static int admission_begin(void)
{
 __sync_add_and_fetch(&admission_holds,1U);
 if(__sync_fetch_and_add(&operation_active,0)){
  __sync_sub_and_fetch(&admission_holds,1U);
  return I9100_ALS_BRIDGE_BUSY;
 }
 uint32_t state=__sync_fetch_and_add(&bridge_state,0);
 if(state==I9100_ALS_BRIDGE_PHASE_REGISTERED||
    state==I9100_ALS_BRIDGE_PHASE_STARTING||
    state==I9100_ALS_BRIDGE_PHASE_LIVE||
    state==I9100_ALS_BRIDGE_PHASE_FAILED||
    state==I9100_ALS_BRIDGE_PHASE_CLOSING||
    state==I9100_ALS_BRIDGE_PHASE_UNREGISTERING)return 0;
 __sync_sub_and_fetch(&admission_holds,1U);
 return state==I9100_ALS_BRIDGE_PHASE_FREE?
  I9100_ALS_BRIDGE_OWNER:I9100_ALS_BRIDGE_BUSY;
}
static void admission_end(void)
{__sync_sub_and_fetch(&admission_holds,1U);}

static int operation_enter(void)
{
 if(!__sync_bool_compare_and_swap(&operation_active,0,1U))
  return I9100_ALS_BRIDGE_BUSY;
 if(__sync_fetch_and_add(&admission_holds,0)){
  __sync_bool_compare_and_swap(&operation_active,1U,0);
  return I9100_ALS_BRIDGE_BUSY;
 }
 return 0;
}
static void operation_exit(void)
{__sync_bool_compare_and_swap(&operation_active,1U,0);}

static struct i9100_als_provider_bridge_registration *qualify(
 struct i9100_als_provider_registration *h,int *error)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_als_provider_registration)-1U))){
  *error=I9100_ALS_BRIDGE_ARGUMENT;return 0;}
 if(h->self!=(uintptr_t)h||h->owned!=1U||!h->generation||
    h->generation!=__sync_fetch_and_add(&bridge_generation,0)||
    h->registration!=(struct i9100_als_provider_bridge_registration *)__sync_fetch_and_add(&bridge_registration,0)){
  *error=I9100_ALS_BRIDGE_OWNER;return 0;}
 struct i9100_als_provider_bridge_registration *r=h->registration;
 if(!r||r->self!=(uintptr_t)r||r->generation!=h->generation){
  *error=I9100_ALS_BRIDGE_OWNER;return 0;}
 return r;
}

static int validate_descriptor(const struct i9100_als_provider_descriptor *d)
{
 if(!d||d->abi!=I9100_ALS_PROVIDER_BRIDGE_ABI||
    d->size<sizeof(*d)||d->type!=1U||d->ready!=1U||
    !d->native_config||!d->cookie||
    !d->provider_retain||!d->evidence_pin||!d->evidence_check||
    !d->gpio2_precheck||!d->evidence_release||!d->provider_release)
  return I9100_ALS_BRIDGE_PROVIDER;
 const struct i9100_als_native_config *c=d->native_config;
 if(c->schema!=0x414c534eU||c->pins.sda_pin!=2U||c->pins.scl_pin!=2U||
    c->pins.sda_bank==c->pins.scl_bank||
    c->half_us<1U||c->half_us>50U||
    c->poll_bound<1U||c->poll_bound>256U)
  return I9100_ALS_BRIDGE_PROVIDER;
 return 0;
}

static int bridge_evidence_pin(void *cookie)
{
 struct i9100_als_provider_bridge_registration *r=
  (struct i9100_als_provider_bridge_registration *)cookie;
 if(!r||r->self!=(uintptr_t)r||!r->provider_retained)
  return I9100_ALS_BRIDGE_PROVIDER;
 return r->descriptor.evidence_pin(r->descriptor.cookie);
}
static int bridge_evidence_check(void *cookie,
 const struct i9100_als_native_config *copy)
{
 struct i9100_als_provider_bridge_registration *r=
  (struct i9100_als_provider_bridge_registration *)cookie;
 if(!r||r->self!=(uintptr_t)r||!r->provider_retained)
  return I9100_ALS_BRIDGE_PROVIDER;
 return r->descriptor.evidence_check(r->descriptor.cookie,copy);
}
static int bridge_gpio2_precheck(void *cookie,
 const struct i9100_i2c_split_pins *pins)
{
 struct i9100_als_provider_bridge_registration *r=
  (struct i9100_als_provider_bridge_registration *)cookie;
 if(!r||r->self!=(uintptr_t)r||!r->provider_retained)
  return I9100_ALS_BRIDGE_PROVIDER;
 return r->descriptor.gpio2_precheck(r->descriptor.cookie,pins);
}
static int bridge_evidence_release(void *cookie)
{
 struct i9100_als_provider_bridge_registration *r=
  (struct i9100_als_provider_bridge_registration *)cookie;
 if(!r||r->self!=(uintptr_t)r||!r->provider_retained)
  return I9100_ALS_BRIDGE_PROVIDER;
 return r->descriptor.evidence_release(r->descriptor.cookie);
}

int i9100_als_provider_bridge_register(int enabled,
 const struct i9100_als_provider_descriptor *d,
 struct i9100_als_provider_registration *h)
{
 if(enabled!=1)return I9100_ALS_BRIDGE_DISABLED;
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_als_provider_registration)-1U)))
  return I9100_ALS_BRIDGE_ARGUMENT;
 int verr=validate_descriptor(d);
 if(verr)return verr;
 int rc=operation_enter();
 if(rc)return rc;
 if(h->self||h->owned){
  operation_exit();return I9100_ALS_BRIDGE_ARGUMENT;}
 if(__sync_fetch_and_add(&bridge_state,0)!=I9100_ALS_BRIDGE_PHASE_FREE){
  operation_exit();return I9100_ALS_BRIDGE_BUSY;}
 __sync_bool_compare_and_swap(&bridge_state,I9100_ALS_BRIDGE_PHASE_FREE,ST_REGISTERING);
 struct i9100_als_provider_bridge_registration *r=
  (struct i9100_als_provider_bridge_registration *)IOMalloc(sizeof(*r));
 if(!r){
  __sync_bool_compare_and_swap(&bridge_state,ST_REGISTERING,I9100_ALS_BRIDGE_PHASE_FREE);
  operation_exit();return I9100_ALS_BRIDGE_IO;}
 bzero(r,sizeof(*r));
 if(__sync_fetch_and_add(&next_generation,0)>=I9100_ALS_BRIDGE_GENERATION_LIMIT){
  IOFree(r,sizeof(*r));
  __sync_bool_compare_and_swap(&bridge_state,ST_REGISTERING,I9100_ALS_BRIDGE_PHASE_FREE);
  operation_exit();return I9100_ALS_BRIDGE_GENERATION;}
 uint32_t generation=__sync_add_and_fetch(&next_generation,1U);
 r->self=(uintptr_t)r;
 r->descriptor=*d;
 r->native_config=*d->native_config;
 r->descriptor.native_config=&r->native_config;
 r->generation=generation;
 int prc=d->provider_retain(d->cookie);
 if(prc){
  r->last_error=prc;
  IOFree(r,sizeof(*r));
  __sync_bool_compare_and_swap(&bridge_state,ST_REGISTERING,I9100_ALS_BRIDGE_PHASE_FREE);
  operation_exit();return I9100_ALS_BRIDGE_PROVIDER;}
 r->provider_retained=1;
 h->self=(uintptr_t)h;h->registration=r;h->generation=generation;h->owned=1;
 __sync_lock_test_and_set(&bridge_registration,r);
 __sync_lock_test_and_set(&bridge_generation,generation);
 __sync_bool_compare_and_swap(&bridge_state,ST_REGISTERING,I9100_ALS_BRIDGE_PHASE_REGISTERED);
 operation_exit();
 return 0;
}

static int start_locked(struct i9100_als_provider_bridge_registration *r,
 IOService *platform)
{
 if(__sync_fetch_and_add(&bridge_state,0)!=I9100_ALS_BRIDGE_PHASE_REGISTERED)
  return I9100_ALS_BRIDGE_BUSY;
 __sync_bool_compare_and_swap(&bridge_state,I9100_ALS_BRIDGE_PHASE_REGISTERED,
  I9100_ALS_BRIDGE_PHASE_STARTING);
 struct i9100_als_platform_evidence evidence;
 bzero(&evidence,sizeof(evidence));
 evidence.abi=I9100_ALS_PLATFORM_OWNER_ABI;
 evidence.size=sizeof(evidence);
 evidence.ready=1;
 evidence.native_config=&r->native_config;
 evidence.cookie=r;
 evidence.pin=bridge_evidence_pin;
 evidence.check=bridge_evidence_check;
 evidence.gpio2_precheck=bridge_gpio2_precheck;
 evidence.release=bridge_evidence_release;
 bzero(&r->owner_handle,sizeof(r->owner_handle));
 /* open stops at BOUND with zero GPIO/MMIO contact. */
 int orc=i9100_als_platform_owner_open(1,platform,&evidence,&r->owner_handle);
 if(orc){
  r->last_error=orc;
  __sync_bool_compare_and_swap(&bridge_state,I9100_ALS_BRIDGE_PHASE_STARTING,
   I9100_ALS_BRIDGE_PHASE_FAILED);
  return I9100_ALS_BRIDGE_OWNER;}
 /* start runs gpio2_precheck before touching GPK2/GPK3; any refusal
  * (-1706) transitions the bridge to FAILED with debt retained and zero
  * retry or GPIO writes. */
 orc=i9100_als_platform_owner_start(&r->owner_handle,1);
 if(orc){
  r->last_error=orc;
  __sync_bool_compare_and_swap(&bridge_state,I9100_ALS_BRIDGE_PHASE_STARTING,
   I9100_ALS_BRIDGE_PHASE_FAILED);
  return I9100_ALS_BRIDGE_OWNER;}
 __sync_bool_compare_and_swap(&bridge_state,I9100_ALS_BRIDGE_PHASE_STARTING,
  I9100_ALS_BRIDGE_PHASE_LIVE);
 return 0;
}

int i9100_als_provider_bridge_start(struct i9100_als_provider_registration *h,
 IOService *platform)
{
 if(!platform)return I9100_ALS_BRIDGE_ARGUMENT;
 int rc=operation_enter();
 if(rc)return rc;
 int error=0;
 struct i9100_als_provider_bridge_registration *r=qualify(h,&error);
 if(!r){operation_exit();return error;}
 rc=start_locked(r,platform);
 operation_exit();
 return rc;
}

int i9100_als_provider_bridge_status(struct i9100_als_provider_registration *h,
 struct i9100_als_provider_bridge_status *st)
{
 if(!st)return I9100_ALS_BRIDGE_ARGUMENT;
 int rc=admission_begin();
 if(rc)return rc;
 int error=0;
 struct i9100_als_provider_bridge_registration *r=qualify(h,&error);
 if(!r){admission_end();return error;}
 bzero(st,sizeof(*st));
 st->phase=__sync_fetch_and_add(&bridge_state,0);
 st->generation=r->generation;
 st->provider_retained=r->provider_retained;
 st->owner_owned=r->owner_handle.owned?1U:0U;
 st->last_error=r->last_error;
 st->provider_release_error=r->provider_release_error;
 if(r->owner_handle.owned){
  struct i9100_als_platform_owner_status os;
  if(!i9100_als_platform_owner_status(&r->owner_handle,&os)){
   st->owner_phase=os.phase;
   st->evidence_pinned=os.evidence_pinned;
   st->parent_borrowed=os.parent_borrowed;
   st->native_owned=os.native_owned;
   st->owner_close_stage=os.close_stage;
   st->precheck_calls=os.precheck_calls;
   st->precheck_refusals=os.precheck_refusals;
   st->owner_error=os.error;
   st->owner_cleanup_error=os.cleanup_error;
  }
 }
 admission_end();
 return 0;
}

IOService *i9100_als_provider_bridge_service_retain(
 struct i9100_als_provider_registration *h)
{
 int rc=admission_begin();
 if(rc)return 0;
 int error=0;
 struct i9100_als_provider_bridge_registration *r=qualify(h,&error);
 if(!r){admission_end();return 0;}
 IOService *service=0;
 if(__sync_fetch_and_add(&bridge_state,0)==I9100_ALS_BRIDGE_PHASE_LIVE&&
    r->owner_handle.owned){
  /* the owner exposes no IOService today; never fabricate one. */
  service=0;
 }
 admission_end();
 return service;
}

int i9100_als_provider_bridge_close(struct i9100_als_provider_registration *h)
{
 int rc=operation_enter();
 if(rc)return rc;
 int error=0;
 struct i9100_als_provider_bridge_registration *r=qualify(h,&error);
 if(!r){operation_exit();return error;}
 uint32_t state=__sync_fetch_and_add(&bridge_state,0);
 if(state!=I9100_ALS_BRIDGE_PHASE_LIVE&&state!=I9100_ALS_BRIDGE_PHASE_FAILED){
  operation_exit();return I9100_ALS_BRIDGE_BUSY;}
 __sync_bool_compare_and_swap(&bridge_state,state,I9100_ALS_BRIDGE_PHASE_CLOSING);
 int crc=0;
 if(r->owner_handle.owned)crc=i9100_als_platform_owner_close(&r->owner_handle);
 if(crc){
  r->last_error=crc;
  __sync_bool_compare_and_swap(&bridge_state,I9100_ALS_BRIDGE_PHASE_CLOSING,state);
  operation_exit();return I9100_ALS_BRIDGE_OWNER;}
 __sync_bool_compare_and_swap(&bridge_state,I9100_ALS_BRIDGE_PHASE_CLOSING,
  I9100_ALS_BRIDGE_PHASE_REGISTERED);
 operation_exit();
 return 0;
}

int i9100_als_provider_bridge_unregister(struct i9100_als_provider_registration *h)
{
 int rc=operation_enter();
 if(rc)return rc;
 int error=0;
 struct i9100_als_provider_bridge_registration *r=qualify(h,&error);
 if(!r){operation_exit();return error;}
 uint32_t state=__sync_fetch_and_add(&bridge_state,0);
 if(state==I9100_ALS_BRIDGE_PHASE_LIVE||state==I9100_ALS_BRIDGE_PHASE_STARTING||
    state==I9100_ALS_BRIDGE_PHASE_CLOSING){
  operation_exit();return I9100_ALS_BRIDGE_BUSY;}
 __sync_bool_compare_and_swap(&bridge_state,state,I9100_ALS_BRIDGE_PHASE_UNREGISTERING);
 if(r->owner_handle.owned){
  int crc=i9100_als_platform_owner_close(&r->owner_handle);
  if(crc){
   r->last_error=crc;
   __sync_bool_compare_and_swap(&bridge_state,I9100_ALS_BRIDGE_PHASE_UNREGISTERING,state);
   operation_exit();return I9100_ALS_BRIDGE_OWNER;}
 }
 int prc=r->descriptor.provider_release(r->descriptor.cookie);
 r->provider_release_error=prc;
 if(prc){
  r->last_error=prc;
  __sync_bool_compare_and_swap(&bridge_state,I9100_ALS_BRIDGE_PHASE_UNREGISTERING,state);
  operation_exit();return I9100_ALS_BRIDGE_PROVIDER;}
 r->provider_retained=0;
 h->self=0;h->registration=0;h->generation=0;h->owned=0;
 __sync_lock_test_and_set(&bridge_registration,0);
 __sync_lock_test_and_set(&bridge_generation,0);
 IOFree(r,sizeof(*r));
 __sync_bool_compare_and_swap(&bridge_state,I9100_ALS_BRIDGE_PHASE_UNREGISTERING,
  I9100_ALS_BRIDGE_PHASE_FREE);
 operation_exit();
 return 0;
}

int i9100_als_provider_bridge_boot(IOService *platform)
{
 uint32_t enabled=0;
 if(!PE_parse_boot_argn("i9100als",&enabled,sizeof(enabled))||enabled==0)
  return I9100_ALS_BRIDGE_DISABLED;
 if(enabled!=1)return I9100_ALS_BRIDGE_BOOT_MALFORMED;
 if(!platform)return I9100_ALS_BRIDGE_ARGUMENT;
 int rc=operation_enter();
 if(rc)return rc;
 struct i9100_als_provider_bridge_registration *r=
  (struct i9100_als_provider_bridge_registration *)__sync_fetch_and_add(&bridge_registration,0);
 if(!r){operation_exit();return I9100_ALS_BRIDGE_NO_PROVIDER;}
 if(__sync_fetch_and_add(&bridge_state,0)==I9100_ALS_BRIDGE_PHASE_LIVE){
  operation_exit();return 0;}
 rc=start_locked(r,platform);
 operation_exit();
 return rc;
}
