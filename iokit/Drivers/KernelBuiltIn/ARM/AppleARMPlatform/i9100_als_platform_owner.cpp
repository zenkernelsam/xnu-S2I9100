/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_als_platform_owner.h"
#include "i9100_peripheral_board.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <machine/machine_routines.h>
#include <string.h>

#ifdef I9100_ALS_OWNER_MODEL_HOOK
extern "C" void i9100_als_owner_model_hook(int point);
#define OWNER_HOOK(point) i9100_als_owner_model_hook(point)
#else
#define OWNER_HOOK(point) ((void)0)
#endif

struct i9100_als_platform_owner {
 uintptr_t self;
 IOService *platform;
 struct i9100_als_platform_evidence evidence;
 struct i9100_als_native_config native_config;
 struct i9100_native_parent_hold parent_hold;
 struct i9100_als_native *native;
 uint32_t generation,phase;
 uint32_t platform_retained,evidence_pinned,parent_borrowed,native_owned;
 uint32_t close_stage;
 int32_t error,cleanup_error;
 uint32_t precheck_calls,precheck_refusals,steps,reads,samples;
};

enum {RES_FREE=0,RES_BUILDING=1,RES_LIVE=2,RES_CLOSING=3,RES_FAILED=4};
static volatile uint32_t reservation_state;
static volatile uint32_t reservation_generation;
static volatile uint32_t next_generation;
static volatile struct i9100_als_platform_owner *reservation_owner;
static volatile uint32_t admission_holds;

static int admission_begin(void)
{
 __sync_add_and_fetch(&admission_holds,1U);
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if(state==RES_LIVE||state==RES_FAILED)return 0;
 __sync_sub_and_fetch(&admission_holds,1U);
 return state==RES_FREE?I9100_ALS_OWNER_OWNER:I9100_ALS_OWNER_BUSY;
}
static void admission_end(void)
{__sync_sub_and_fetch(&admission_holds,1U);}

static struct i9100_als_platform_owner *qualify(struct i9100_als_platform_owner_handle *h,int *error)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_als_platform_owner_handle)-1U))){*error=I9100_ALS_OWNER_ARGUMENT;return 0;}
 if(h->self!=(uintptr_t)h||h->owned!=1||!h->generation||
    h->generation!=__sync_fetch_and_add(&reservation_generation,0)||
    h->owner!=__sync_fetch_and_add(&reservation_owner,0)){*error=I9100_ALS_OWNER_OWNER;return 0;}
 struct i9100_als_platform_owner *o=h->owner;
 if(!o||o->self!=(uintptr_t)o||o->generation!=h->generation){*error=I9100_ALS_OWNER_OWNER;return 0;}
 return o;
}

static int valid_config(const struct i9100_als_native_config *c)
{
 if(!c)return I9100_ALS_OWNER_ARGUMENT;
 if(c->schema!=I9100_ALS_NATIVE_SCHEMA)return I9100_ALS_OWNER_PROVIDER;
 if(c->profile.schema!=I9100_CM3663_SCHEMA||c->profile.variant!=I9100_CM3663_U1_PROFILE)
  return I9100_ALS_OWNER_PROVIDER;
 if(!c->half_us||c->half_us>50U||!c->poll_bound||c->poll_bound>256U)
  return I9100_ALS_OWNER_PROVIDER;
 /* the fixed GT-I9100 ALS i2c11 bitbang is the split-bank pin-2 pair:
  * each line lives on pin 2 of one of the two SDIO-shared banks and the
  * two lines must sit in DIFFERENT banks (GPK2/GPK3) - the split design.
  * Any other selection is a fabricated wiring claim. */
 if(c->pins.sda_pin!=2U||c->pins.scl_pin!=2U)return I9100_ALS_OWNER_PROVIDER;
 if((c->pins.sda_bank!=I9100_GPK2&&c->pins.sda_bank!=I9100_GPK3)||
    (c->pins.scl_bank!=I9100_GPK2&&c->pins.scl_bank!=I9100_GPK3)||
    c->pins.sda_bank==c->pins.scl_bank)
  return I9100_ALS_OWNER_PROVIDER;
 return 0;
}

static int validate_evidence(const struct i9100_als_platform_evidence *e)
{
 if(!e||e->abi!=I9100_ALS_PLATFORM_OWNER_ABI||e->size<sizeof(*e)||e->ready!=1||
    !e->native_config||!e->pin||!e->check||!e->gpio2_precheck||!e->release)
  return I9100_ALS_OWNER_PROVIDER;
 return 0;
}

static void remember_error(struct i9100_als_platform_owner *o,int e)
{if(o&&!o->error)o->error=e;}

static int cleanup_resources(struct i9100_als_platform_owner *o)
{
 int e;
 if(o->native_owned){
  o->close_stage=1;
  e=i9100_als_native_destroy(&o->native);
  if(e)return e;
  o->native_owned=0;
 }
 if(o->parent_borrowed){
  o->close_stage=2;e=i9100_peripheral_parent_release(&o->parent_hold);
  if(e)return e;o->parent_borrowed=0;
 }
 if(o->evidence_pinned){
  o->close_stage=3;e=o->evidence.release(o->evidence.cookie);
  if(e)return e;o->evidence_pinned=0;
 }
 if(o->platform_retained){
  o->close_stage=4;o->platform->release();o->platform=0;o->platform_retained=0;
 }
 o->close_stage=5;return 0;
}

static void clear_handle(struct i9100_als_platform_owner_handle *h)
{if(h&&h->self==(uintptr_t)h){h->owner=0;h->generation=0;h->owned=0;h->self=0;}}

static int finish_construction_failure(struct i9100_als_platform_owner *o,int e,
                                       struct i9100_als_platform_owner_handle *out)
{
 remember_error(o,e);
 int cleanup=cleanup_resources(o);
 if(cleanup){
  o->cleanup_error=cleanup;o->phase=I9100_ALS_OWNER_PHASE_FAILED;
  __sync_lock_test_and_set(&reservation_state,RES_FAILED);
  return e;
 }
 __sync_lock_test_and_set(&reservation_owner,0);
 __sync_lock_test_and_set(&reservation_generation,0);
 clear_handle(out);
 IOFree(o,sizeof(*o));
 __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);
 return e;
}

#ifdef I9100_ALS_OWNER_MODEL_HOOK
extern "C" void i9100_als_owner_model_force_generation_exhausted(void)
{__sync_lock_test_and_set(&next_generation,(uint32_t)~0U);}
#endif

int i9100_als_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_als_platform_evidence *evidence,
 struct i9100_als_platform_owner_handle *out)
{
 if(!out||((uintptr_t)out&(_Alignof(struct i9100_als_platform_owner_handle)-1U)))return I9100_ALS_OWNER_ARGUMENT;
 if(enabled!=1)return I9100_ALS_OWNER_DISABLED;
 if(!platform||!ml_get_interrupts_enabled())return I9100_ALS_OWNER_ARGUMENT;
 if(!__sync_bool_compare_and_swap(&reservation_state,RES_FREE,RES_BUILDING))return I9100_ALS_OWNER_BUSY;
 if(out->self||out->owner||out->generation||out->owned){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_ALS_OWNER_BUSY;}
 if(!evidence){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_ALS_OWNER_PROVIDER;}
 struct i9100_als_platform_evidence captured=*evidence;
 int e=validate_evidence(&captured);
 if(e){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return e;}
 if(__sync_fetch_and_add(&next_generation,0)==((uint32_t)~0U)){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_ALS_OWNER_IO;}
 struct i9100_als_platform_owner *o=(struct i9100_als_platform_owner *)IOMalloc(sizeof(*o));
 if(!o){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_ALS_OWNER_IO;}
 memset(o,0,sizeof(*o));o->self=(uintptr_t)o;o->phase=I9100_ALS_OWNER_PHASE_BUILDING;
 o->evidence=captured;o->platform=platform;platform->retain();o->platform_retained=1;
 uint32_t generation=__sync_add_and_fetch(&next_generation,1U);
 if(!generation)generation=__sync_add_and_fetch(&next_generation,1U);
 o->generation=generation;
 out->self=(uintptr_t)out;out->owner=o;out->generation=generation;out->owned=1;
 __sync_lock_test_and_set(&reservation_generation,generation);
 __sync_lock_test_and_set(&reservation_owner,o);

 e=o->evidence.pin(o->evidence.cookie);if(e)goto fail;o->evidence_pinned=1;
 o->native_config=*o->evidence.native_config;
 e=valid_config(&o->native_config);if(e)goto fail;
 e=o->evidence.check(o->evidence.cookie,&o->native_config);if(e)goto fail;
 e=valid_config(&o->native_config);if(e)goto fail;

 e=i9100_peripheral_parent_borrow(&o->parent_hold);if(e)goto fail;o->parent_borrowed=1;
 if(!o->parent_hold.context){e=I9100_ALS_OWNER_OWNER;goto fail;}
 /* the native composition is created here but never started: reaching the
  * real GPK2 claim is a start() decision gated by the GPIO2 precheck */
 e=i9100_als_native_create(1,o->parent_hold.context,&o->native_config,&o->native);
 o->native_owned=o->native!=0;if(e)goto fail;

 o->phase=I9100_ALS_OWNER_PHASE_BOUND;
 __sync_lock_test_and_set(&reservation_state,RES_LIVE);
 return 0;
fail:
 return finish_construction_failure(o,e,out);
}

static int overlap(const void *a,size_t an,const void *b,size_t bn)
{return (uintptr_t)a<(uintptr_t)b+bn&&(uintptr_t)b<(uintptr_t)a+an;}

int i9100_als_platform_owner_start(struct i9100_als_platform_owner_handle *h,int enabled)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_als_platform_owner_handle)-1U)))return I9100_ALS_OWNER_ARGUMENT;
 if(enabled!=1)return I9100_ALS_OWNER_DISABLED;
 int ae=admission_begin();if(ae)return ae;OWNER_HOOK(10);
 int e=0;struct i9100_als_platform_owner *o=qualify(h,&e);
 if(!o){admission_end();return e;}
 if(o->phase!=I9100_ALS_OWNER_PHASE_BOUND||!o->native_owned){
  admission_end();return I9100_ALS_OWNER_OWNER;}
 /* the shared GPIO2 domain gate runs exactly once per start attempt and
  * before the native chain may touch the real GPK2 claim. A refusal is
  * bounded: zero native start, zero GPIO writes, phase FAILED with the
  * receipt kept; it never writes a neighboring bit because the owner
  * never writes any GPIO field at all. */
 o->precheck_calls++;
 int pr=o->evidence.gpio2_precheck(o->evidence.cookie,&o->native_config.pins);
 if(pr){
  o->precheck_refusals++;remember_error(o,I9100_ALS_OWNER_GPIO2);
  o->phase=I9100_ALS_OWNER_PHASE_FAILED;
  admission_end();return I9100_ALS_OWNER_GPIO2;}
 int nr=i9100_als_native_start(o->native,1);
 if(nr){remember_error(o,I9100_ALS_OWNER_IO);o->phase=I9100_ALS_OWNER_PHASE_FAILED;
  admission_end();return I9100_ALS_OWNER_IO;}
 o->phase=I9100_ALS_OWNER_PHASE_LIVE;
 admission_end();return 0;
}

int i9100_als_platform_owner_step(struct i9100_als_platform_owner_handle *h)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_als_platform_owner_handle)-1U)))return I9100_ALS_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;OWNER_HOOK(11);
 int e=0;struct i9100_als_platform_owner *o=qualify(h,&e);
 if(!o){admission_end();return e;}
 if(o->phase!=I9100_ALS_OWNER_PHASE_LIVE||!o->native_owned){admission_end();return I9100_ALS_OWNER_OWNER;}
 e=i9100_als_native_step(o->native);
 if(!e)o->steps++;
 admission_end();return e;
}

int i9100_als_platform_owner_read(struct i9100_als_platform_owner_handle *h,
 struct i9100_cm3663_sample *samples,uint32_t capacity,uint32_t *received)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_als_platform_owner_handle)-1U)))return I9100_ALS_OWNER_ARGUMENT;
 if(!received||(!samples&&capacity))return I9100_ALS_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;OWNER_HOOK(12);
 int e=0;struct i9100_als_platform_owner *o=qualify(h,&e);
 if(!o){admission_end();return e;}
 if(o->phase!=I9100_ALS_OWNER_PHASE_LIVE||!o->native_owned){admission_end();return I9100_ALS_OWNER_OWNER;}
 uint32_t got=0;
 e=i9100_als_native_read(o->native,samples,capacity,&got);
 if(!e){o->reads++;o->samples+=got;}
 *received=got;
 admission_end();return e;
}

int i9100_als_platform_owner_status(struct i9100_als_platform_owner_handle *h,
 struct i9100_als_platform_owner_status *out)
{
 if(!out)return I9100_ALS_OWNER_ARGUMENT;
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_als_platform_owner_handle)-1U)))return I9100_ALS_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;OWNER_HOOK(1);
 int e=0;struct i9100_als_platform_owner *o=qualify(h,&e);
 if(!o){admission_end();return e;}
 if(overlap(out,sizeof(*out),h,sizeof(*h))||overlap(out,sizeof(*out),o,sizeof(*o))){
  admission_end();return I9100_ALS_OWNER_ARGUMENT;}
 memset(out,0,sizeof(*out));
 out->phase=o->phase;out->generation=o->generation;
 out->platform_retained=o->platform_retained;out->evidence_pinned=o->evidence_pinned;
 out->parent_borrowed=o->parent_borrowed;out->native_owned=o->native_owned;
 out->close_stage=o->close_stage;
 out->error=o->error;out->cleanup_error=o->cleanup_error;
 out->precheck_calls=o->precheck_calls;out->precheck_refusals=o->precheck_refusals;
 out->steps=o->steps;out->reads=o->reads;out->samples=o->samples;
 if(o->native_owned){struct i9100_als_native_status ns;memset(&ns,0,sizeof(ns));
  if(!i9100_als_native_status(o->native,&ns)){
   out->native_state=ns.state;out->native_phase=ns.phase;out->native_busy=ns.busy;
   out->native_hold=ns.hold_owned;
   out->native_error=ns.last_error;out->native_cleanup_error=ns.cleanup_error;}}
 admission_end();return 0;
}

int i9100_als_platform_owner_stop(struct i9100_als_platform_owner_handle *h)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_als_platform_owner_handle)-1U)))return I9100_ALS_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;OWNER_HOOK(13);
 int e=0;struct i9100_als_platform_owner *o=qualify(h,&e);
 if(!o){admission_end();return e;}
 if(!o->native_owned){admission_end();return I9100_ALS_OWNER_OWNER;}
 e=i9100_als_native_stop(o->native);
 if(!e&&o->phase==I9100_ALS_OWNER_PHASE_LIVE)o->phase=I9100_ALS_OWNER_PHASE_BOUND;
 admission_end();return e;
}

static int close_impl(struct i9100_als_platform_owner_handle *h)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_als_platform_owner_handle)-1U)))return I9100_ALS_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;OWNER_HOOK(3);
 int e=0;struct i9100_als_platform_owner *o=qualify(h,&e);
 if(!o){admission_end();return e;}
 OWNER_HOOK(4);
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if((state!=RES_LIVE&&state!=RES_FAILED)||!__sync_bool_compare_and_swap(&reservation_state,state,RES_CLOSING)){
  admission_end();return I9100_ALS_OWNER_BUSY;}
 admission_end();
 if(__sync_fetch_and_add(&admission_holds,0)){
  __sync_bool_compare_and_swap(&reservation_state,RES_CLOSING,state);return I9100_ALS_OWNER_BUSY;}
 OWNER_HOOK(5);
 o->phase=I9100_ALS_OWNER_PHASE_CLOSING;
 e=cleanup_resources(o);
 if(e){
  o->cleanup_error=e;o->phase=I9100_ALS_OWNER_PHASE_FAILED;
  __sync_bool_compare_and_swap(&reservation_state,RES_CLOSING,RES_FAILED);return e;}
 clear_handle(h);
 __sync_lock_test_and_set(&reservation_owner,0);
 __sync_lock_test_and_set(&reservation_generation,0);
 IOFree(o,sizeof(*o));
 __sync_bool_compare_and_swap(&reservation_state,RES_CLOSING,RES_FREE);
 return 0;
}

int i9100_als_platform_owner_close(struct i9100_als_platform_owner_handle *h)
{return close_impl(h);}
