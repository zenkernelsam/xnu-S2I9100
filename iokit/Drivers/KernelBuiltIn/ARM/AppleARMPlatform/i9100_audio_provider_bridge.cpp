/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_audio_provider_bridge.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <machine/machine_routines.h>
#include <string.h>
extern "C" int PE_parse_boot_argn(const char *,void *,int);

struct i9100_audio_provider_bridge_registration {
 uintptr_t self;
 struct i9100_audio_provider_descriptor descriptor;
 struct i9100_audio_board_profile board_profile;
 struct i9100_audio_user_config user_config;
 struct i9100_audio_platform_owner_handle owner_handle;
 uint32_t generation,provider_retained;
 int32_t last_error,provider_release_error;
};

enum {
 ST_REGISTERING=7
};

static volatile uint32_t bridge_state;
static volatile uint32_t bridge_generation;
static volatile uint32_t next_generation;
static volatile struct i9100_audio_provider_bridge_registration *bridge_registration;
static volatile uint32_t admission_holds;
static volatile uint32_t operation_active;

static int admission_begin(void)
{
 __sync_add_and_fetch(&admission_holds,1U);
 if(__sync_fetch_and_add(&operation_active,0)){
  __sync_sub_and_fetch(&admission_holds,1U);
  return I9100_AUDIO_BRIDGE_BUSY;
 }
 uint32_t state=__sync_fetch_and_add(&bridge_state,0);
 if(state==I9100_AUDIO_BRIDGE_PHASE_REGISTERED||
    state==I9100_AUDIO_BRIDGE_PHASE_STARTING||
    state==I9100_AUDIO_BRIDGE_PHASE_LIVE||
    state==I9100_AUDIO_BRIDGE_PHASE_FAILED||
    state==I9100_AUDIO_BRIDGE_PHASE_CLOSING||
    state==I9100_AUDIO_BRIDGE_PHASE_UNREGISTERING)return 0;
 __sync_sub_and_fetch(&admission_holds,1U);
 return state==I9100_AUDIO_BRIDGE_PHASE_FREE?
  I9100_AUDIO_BRIDGE_OWNER:I9100_AUDIO_BRIDGE_BUSY;
}
static void admission_end(void)
{__sync_sub_and_fetch(&admission_holds,1U);}

static int operation_enter(void)
{
 if(!__sync_bool_compare_and_swap(&operation_active,0,1U))
  return I9100_AUDIO_BRIDGE_BUSY;
 if(__sync_fetch_and_add(&admission_holds,0)){
  __sync_bool_compare_and_swap(&operation_active,1U,0);
  return I9100_AUDIO_BRIDGE_BUSY;
 }
 return 0;
}
static void operation_exit(void)
{__sync_bool_compare_and_swap(&operation_active,1U,0);}

static struct i9100_audio_provider_bridge_registration *qualify(
 struct i9100_audio_provider_registration *h,int *error)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_audio_provider_registration)-1U))){
  *error=I9100_AUDIO_BRIDGE_ARGUMENT;return 0;}
 if(h->self!=(uintptr_t)h||h->owned!=1||!h->generation||
    h->generation!=__sync_fetch_and_add(&bridge_generation,0)||
    h->registration!=__sync_fetch_and_add(&bridge_registration,0)){
  *error=I9100_AUDIO_BRIDGE_OWNER;return 0;}
 struct i9100_audio_provider_bridge_registration *r=h->registration;
 if(!r||r->self!=(uintptr_t)r||r->generation!=h->generation){
  *error=I9100_AUDIO_BRIDGE_OWNER;return 0;}
 return r;
}

static int validate_descriptor(const struct i9100_audio_provider_descriptor *d)
{
 if(!d||d->abi!=I9100_AUDIO_PROVIDER_BRIDGE_ABI||
    d->size<sizeof(*d)||d->type!=I9100_AUDIO_PROVIDER_CONTRACT_RETAINED_PIN||
    d->ready!=1||!d->board_profile||!d->user_config||!d->cookie||
    !d->provider_retain||!d->evidence_pin||!d->evidence_check||
    !d->evidence_release||!d->provider_release)
  return I9100_AUDIO_BRIDGE_PROVIDER;
 if(d->user_config->approved_low_output!=0)
  return I9100_AUDIO_BRIDGE_PROVIDER;
 return 0;
}

static int bridge_evidence_pin(void *cookie)
{
 struct i9100_audio_provider_bridge_registration *r=
  (struct i9100_audio_provider_bridge_registration *)cookie;
 if(!r||r->self!=(uintptr_t)r||!r->provider_retained)
  return I9100_AUDIO_BRIDGE_PROVIDER;
 return r->descriptor.evidence_pin(r->descriptor.cookie);
}
static int bridge_evidence_check(void *cookie,
 const struct i9100_audio_board_profile *bp,
 const struct i9100_audio_user_config *uc)
{
 struct i9100_audio_provider_bridge_registration *r=
  (struct i9100_audio_provider_bridge_registration *)cookie;
 if(!r||r->self!=(uintptr_t)r||!r->provider_retained)
  return I9100_AUDIO_BRIDGE_PROVIDER;
 return r->descriptor.evidence_check(r->descriptor.cookie,bp,uc);
}
static int bridge_evidence_release(void *cookie)
{
 struct i9100_audio_provider_bridge_registration *r=
  (struct i9100_audio_provider_bridge_registration *)cookie;
 if(!r||r->self!=(uintptr_t)r||!r->provider_retained)
  return I9100_AUDIO_BRIDGE_PROVIDER;
 return r->descriptor.evidence_release(r->descriptor.cookie);
}

static void clear_handle(struct i9100_audio_provider_registration *h)
{
 if(h&&h->self==(uintptr_t)h){h->registration=0;h->generation=0;h->owned=0;h->self=0;}
}

int i9100_audio_provider_bridge_register(int enabled,
 const struct i9100_audio_provider_descriptor *descriptor,
 struct i9100_audio_provider_registration *out)
{
 if(!out||((uintptr_t)out&(_Alignof(struct i9100_audio_provider_registration)-1U)))
  return I9100_AUDIO_BRIDGE_ARGUMENT;
 if(enabled!=1)return I9100_AUDIO_BRIDGE_DISABLED;
 if(!descriptor)return I9100_AUDIO_BRIDGE_PROVIDER;
 struct i9100_audio_provider_descriptor captured=*descriptor;
 int e=validate_descriptor(&captured);
 if(e)return e;
 int oe=operation_enter();
 if(oe)return oe;
 if(out->self||out->registration||out->generation||out->owned){
  operation_exit();return I9100_AUDIO_BRIDGE_BUSY;
 }
 if(__sync_fetch_and_add(&next_generation,0)>=((uint32_t)~0U)){
  operation_exit();return I9100_AUDIO_BRIDGE_GENERATION;
 }
 if(!__sync_bool_compare_and_swap(&bridge_state,
   I9100_AUDIO_BRIDGE_PHASE_FREE,ST_REGISTERING)){
  operation_exit();return I9100_AUDIO_BRIDGE_BUSY;
 }
 struct i9100_audio_provider_bridge_registration *r=
  (struct i9100_audio_provider_bridge_registration *)IOMalloc(sizeof(*r));
 if(!r){
  __sync_bool_compare_and_swap(&bridge_state,ST_REGISTERING,
   I9100_AUDIO_BRIDGE_PHASE_FREE);
  operation_exit();return I9100_AUDIO_BRIDGE_IO;
 }
 memset(r,0,sizeof(*r));r->self=(uintptr_t)r;r->descriptor=captured;
 r->board_profile=*captured.board_profile;
 r->user_config=*captured.user_config;
 e=captured.provider_retain(captured.cookie);
 if(e){
  IOFree(r,sizeof(*r));
  __sync_bool_compare_and_swap(&bridge_state,ST_REGISTERING,
   I9100_AUDIO_BRIDGE_PHASE_FREE);
  operation_exit();return e;
 }
 r->provider_retained=1;
 /* next_generation is only advanced inside this same exclusive creation
  * domain. The in-domain maximum check above therefore makes wrap to zero
  * impossible; no provider_release rollback is needed or attempted here. */
 uint32_t generation=__sync_add_and_fetch(&next_generation,1U);
 r->generation=generation;
 out->self=(uintptr_t)out;out->registration=r;out->generation=generation;out->owned=1;
 __sync_lock_test_and_set(&bridge_registration,r);
 __sync_lock_test_and_set(&bridge_generation,generation);
 __sync_bool_compare_and_swap(&bridge_state,ST_REGISTERING,
  I9100_AUDIO_BRIDGE_PHASE_REGISTERED);
 operation_exit();
 return 0;
}

static int start_locked(struct i9100_audio_provider_bridge_registration *r,
 IOService *platform)
{
 if(__sync_fetch_and_add(&bridge_state,0)!=I9100_AUDIO_BRIDGE_PHASE_REGISTERED)
  return I9100_AUDIO_BRIDGE_BUSY;
 if(!platform||!ml_get_interrupts_enabled()||ml_at_interrupt_context())
  return I9100_AUDIO_BRIDGE_ARGUMENT;
 if(r->user_config.approved_low_output!=0){
  r->last_error=I9100_AUDIO_BRIDGE_PROVIDER;
  return I9100_AUDIO_BRIDGE_PROVIDER;
 }
 struct i9100_audio_platform_evidence evidence;
 memset(&evidence,0,sizeof(evidence));
 evidence.abi=I9100_AUDIO_PLATFORM_OWNER_ABI;evidence.size=sizeof(evidence);
 evidence.ready=1;evidence.board_profile=&r->board_profile;
 evidence.user_config=&r->user_config;evidence.cookie=r;
 evidence.pin=bridge_evidence_pin;evidence.check=bridge_evidence_check;
 evidence.release=bridge_evidence_release;
 __sync_bool_compare_and_swap(&bridge_state,
  I9100_AUDIO_BRIDGE_PHASE_REGISTERED,I9100_AUDIO_BRIDGE_PHASE_STARTING);
 int e=i9100_audio_platform_owner_open(1,platform,&evidence,&r->owner_handle);
 if(e){
  r->last_error=e;
  __sync_bool_compare_and_swap(&bridge_state,I9100_AUDIO_BRIDGE_PHASE_STARTING,
   r->owner_handle.owned?I9100_AUDIO_BRIDGE_PHASE_FAILED:I9100_AUDIO_BRIDGE_PHASE_REGISTERED);
  return e;
 }
 r->last_error=0;
 __sync_bool_compare_and_swap(&bridge_state,I9100_AUDIO_BRIDGE_PHASE_STARTING,
  I9100_AUDIO_BRIDGE_PHASE_LIVE);
 return 0;
}

int i9100_audio_provider_bridge_start(struct i9100_audio_provider_registration *h,
 IOService *platform)
{
 int oe=operation_enter();if(oe)return oe;
 int e=0;struct i9100_audio_provider_bridge_registration *r=qualify(h,&e);
 if(!r){operation_exit();return e;}
 e=start_locked(r,platform);
 operation_exit();
 return e;
}

static int close_owner_locked(struct i9100_audio_provider_bridge_registration *r)
{
 if(!r->owner_handle.owned)return 0;
 int e=i9100_audio_platform_owner_close(&r->owner_handle);
 if(e)r->last_error=e;
 return e;
}

int i9100_audio_provider_bridge_close(struct i9100_audio_provider_registration *h)
{
 int oe=operation_enter();if(oe)return oe;
 int e=0;struct i9100_audio_provider_bridge_registration *r=qualify(h,&e);
 if(!r){operation_exit();return e;}
 uint32_t state=__sync_fetch_and_add(&bridge_state,0);
 if(state==I9100_AUDIO_BRIDGE_PHASE_REGISTERED&&!r->owner_handle.owned){
  operation_exit();return 0;
 }
 if(state!=I9100_AUDIO_BRIDGE_PHASE_LIVE&&state!=I9100_AUDIO_BRIDGE_PHASE_FAILED){
  operation_exit();return I9100_AUDIO_BRIDGE_BUSY;
 }
 __sync_bool_compare_and_swap(&bridge_state,state,I9100_AUDIO_BRIDGE_PHASE_CLOSING);
 e=close_owner_locked(r);
 if(e){
  __sync_bool_compare_and_swap(&bridge_state,I9100_AUDIO_BRIDGE_PHASE_CLOSING,
   I9100_AUDIO_BRIDGE_PHASE_FAILED);
  operation_exit();return e;
 }
 __sync_bool_compare_and_swap(&bridge_state,I9100_AUDIO_BRIDGE_PHASE_CLOSING,
  I9100_AUDIO_BRIDGE_PHASE_REGISTERED);
 operation_exit();
 return 0;
}

int i9100_audio_provider_bridge_unregister(struct i9100_audio_provider_registration *h)
{
 int oe=operation_enter();if(oe)return oe;
 int e=0;struct i9100_audio_provider_bridge_registration *r=qualify(h,&e);
 if(!r){operation_exit();return e;}
 uint32_t state=__sync_fetch_and_add(&bridge_state,0);
 if(state!=I9100_AUDIO_BRIDGE_PHASE_REGISTERED&&
    state!=I9100_AUDIO_BRIDGE_PHASE_LIVE&&
    state!=I9100_AUDIO_BRIDGE_PHASE_FAILED){
  operation_exit();return I9100_AUDIO_BRIDGE_BUSY;
 }
 __sync_bool_compare_and_swap(&bridge_state,state,
  I9100_AUDIO_BRIDGE_PHASE_UNREGISTERING);
 e=close_owner_locked(r);
 if(e){
  __sync_bool_compare_and_swap(&bridge_state,I9100_AUDIO_BRIDGE_PHASE_UNREGISTERING,
   I9100_AUDIO_BRIDGE_PHASE_FAILED);
  operation_exit();return e;
 }
 if(r->provider_retained){
  e=r->descriptor.provider_release(r->descriptor.cookie);
  if(e){
   r->provider_release_error=e;r->last_error=e;
   __sync_bool_compare_and_swap(&bridge_state,I9100_AUDIO_BRIDGE_PHASE_UNREGISTERING,
    I9100_AUDIO_BRIDGE_PHASE_FAILED);
   operation_exit();return e;
  }
  r->provider_retained=0;
 }
 clear_handle(h);
 __sync_lock_test_and_set(&bridge_registration,0);
 __sync_lock_test_and_set(&bridge_generation,0);
 IOFree(r,sizeof(*r));
 __sync_bool_compare_and_swap(&bridge_state,I9100_AUDIO_BRIDGE_PHASE_UNREGISTERING,
  I9100_AUDIO_BRIDGE_PHASE_FREE);
 operation_exit();
 return 0;
}

int i9100_audio_provider_bridge_status(struct i9100_audio_provider_registration *h,
 struct i9100_audio_provider_bridge_status *out)
{
 if(!out)return I9100_AUDIO_BRIDGE_ARGUMENT;
 memset(out,0,sizeof(*out));
 int ae=admission_begin();if(ae)return ae;
 int e=0;struct i9100_audio_provider_bridge_registration *r=qualify(h,&e);
 if(!r){admission_end();return e;}
 out->phase=__sync_fetch_and_add(&bridge_state,0);
 out->generation=r->generation;out->provider_retained=r->provider_retained;
 out->owner_owned=r->owner_handle.owned;out->last_error=r->last_error;
 out->provider_release_error=r->provider_release_error;
 out->approved_low_output=r->user_config.approved_low_output;
 if(r->owner_handle.owned){
  struct i9100_audio_platform_owner_status os;
  memset(&os,0,sizeof(os));
  int oe=i9100_audio_platform_owner_status(&r->owner_handle,&os);
  if(!oe){
   out->owner_phase=os.phase;out->evidence_pinned=os.evidence_pinned;
   out->parent_borrowed=os.parent_borrowed;out->board_owned=os.board_owned;
   out->user_device_owned=os.user_device_owned;out->service_registered=os.service_registered;
   out->owner_close_stage=os.close_stage;out->owner_error=os.error;
   out->owner_cleanup_error=os.cleanup_error;
  }
 }
 admission_end();
 return 0;
}

IOService *i9100_audio_provider_bridge_service_retain(
 struct i9100_audio_provider_registration *h)
{
 int ae=admission_begin();if(ae)return 0;
 int e=0;struct i9100_audio_provider_bridge_registration *r=qualify(h,&e);
 IOService *service=0;
 if(r&&__sync_fetch_and_add(&bridge_state,0)==I9100_AUDIO_BRIDGE_PHASE_LIVE&&
    r->owner_handle.owned)
  service=i9100_audio_platform_owner_service_retain(&r->owner_handle);
 admission_end();
 return service;
}

#ifdef I9100_AUDIO_PROVIDER_BRIDGE_HOST_TEST
extern "C" int i9100_audio_provider_bridge_test_operation_enter(void)
{return operation_enter();}
extern "C" void i9100_audio_provider_bridge_test_operation_exit(void)
{operation_exit();}
extern "C" unsigned i9100_audio_provider_bridge_test_operation_active(void)
{return __sync_fetch_and_add(&operation_active,0);}
extern "C" int i9100_audio_provider_bridge_test_set_next_generation(uint32_t value)
{
 if(__sync_fetch_and_add(&bridge_state,0)!=I9100_AUDIO_BRIDGE_PHASE_FREE||
    __sync_fetch_and_add(&bridge_registration,0)||
    __sync_fetch_and_add(&operation_active,0)||
    __sync_fetch_and_add(&admission_holds,0))
  return I9100_AUDIO_BRIDGE_BUSY;
 __sync_lock_test_and_set(&next_generation,value);
 return 0;
}
#endif

int i9100_audio_provider_bridge_boot(IOService *platform)
{
 if(!platform)return I9100_AUDIO_BRIDGE_ARGUMENT;
 unsigned value=0;
 int present=PE_parse_boot_argn("i9100audio",&value,sizeof(value));
 if(!present||value==0)return I9100_AUDIO_BRIDGE_DISABLED;
 if(value!=1)return I9100_AUDIO_BRIDGE_BOOT_MALFORMED;
 int oe=operation_enter();if(oe)return oe;
 uint32_t state=__sync_fetch_and_add(&bridge_state,0);
 if(state==I9100_AUDIO_BRIDGE_PHASE_FREE){
  operation_exit();return I9100_AUDIO_BRIDGE_NO_PROVIDER;
 }
 if(state==I9100_AUDIO_BRIDGE_PHASE_LIVE){
  operation_exit();return 0;
 }
 if(state!=I9100_AUDIO_BRIDGE_PHASE_REGISTERED){
  operation_exit();return I9100_AUDIO_BRIDGE_BUSY;
 }
 struct i9100_audio_provider_bridge_registration *r=
  (struct i9100_audio_provider_bridge_registration *)
  __sync_fetch_and_add(&bridge_registration,0);
 if(!r||r->self!=(uintptr_t)r||
    r->generation!=__sync_fetch_and_add(&bridge_generation,0)){
  operation_exit();return I9100_AUDIO_BRIDGE_OWNER;
 }
 int e=start_locked(r,platform);
 operation_exit();
 return e;
}
