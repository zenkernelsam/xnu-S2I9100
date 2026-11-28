/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_audio_platform_owner.h"
#include "i9100_peripheral_parent.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <machine/machine_routines.h>
#include <string.h>

#ifdef I9100_AUDIO_OWNER_MODEL_HOOK
extern "C" void i9100_audio_owner_model_hook(int point);
#define OWNER_HOOK(point) i9100_audio_owner_model_hook(point)
#else
#define OWNER_HOOK(point) ((void)0)
#endif

struct i9100_audio_platform_owner {
 uintptr_t self;
 IOService *platform;
 struct i9100_audio_platform_evidence evidence;
 struct i9100_audio_board_profile board_profile;
 struct i9100_audio_user_config user_config;
 struct i9100_native_parent_hold parent_hold;
 struct i9100_audio_board_native *board;
 IOS6I9100AudioPCM *device;
 uint32_t generation,phase;
 uint32_t platform_retained,evidence_pinned,parent_borrowed,board_owned,user_device_owned;
 uint32_t service_registered,close_stage;
 int32_t error,cleanup_error;
};

enum {RES_FREE=0,RES_BUILDING=1,RES_LIVE=2,RES_CLOSING=3,RES_FAILED=4};
static volatile uint32_t reservation_state;
static volatile uint32_t reservation_generation;
static volatile uint32_t next_generation;
static volatile struct i9100_audio_platform_owner *reservation_owner;
static volatile uint32_t admission_holds;

/* Admission is acquired before any owner byte is inspected. The count is
 * incremented first; a close that has already entered CLOSING makes the
 * validation fail, while a close that validates after this increment sees a
 * nonzero count and refuses to enter cleanup/free. */
static int admission_begin(void)
{
 __sync_add_and_fetch(&admission_holds,1U);
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if(state==RES_LIVE||state==RES_FAILED)return 0;
 __sync_sub_and_fetch(&admission_holds,1U);
 return state==RES_FREE?I9100_AUDIO_OWNER_OWNER:I9100_AUDIO_OWNER_BUSY;
}
static void admission_end(void)
{__sync_sub_and_fetch(&admission_holds,1U);}

static struct i9100_audio_platform_owner *qualify(struct i9100_audio_platform_owner_handle *h,int *error)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_audio_platform_owner_handle)-1U))){
  *error=I9100_AUDIO_OWNER_ARGUMENT;return 0;}
 if(h->self!=(uintptr_t)h||h->owned!=1||!h->generation||
    h->generation!=__sync_fetch_and_add(&reservation_generation,0)||
    h->owner!=__sync_fetch_and_add(&reservation_owner,0)){
  *error=I9100_AUDIO_OWNER_OWNER;return 0;}
 struct i9100_audio_platform_owner *o=h->owner;
 if(!o||o->self!=(uintptr_t)o||o->generation!=h->generation){
  *error=I9100_AUDIO_OWNER_OWNER;return 0;}
 return o;
}

static int valid_profiles(const struct i9100_audio_board_profile *bp,
                          const struct i9100_audio_user_config *uc)
{
 if(!bp||!uc)return I9100_AUDIO_OWNER_ARGUMENT;
 if(bp->exclusive_u1_rails_clocks_verified!=1||
    bp->verified_rates.xtal!=24000000U||!bp->verified_i2c6_pclk_hz||
    bp->use_config>1U||(bp->sample_rate!=44100U&&bp->sample_rate!=48000U)||
    bp->period_frames<16U||bp->period_frames>4096U||bp->use_gated_dma>1U||
    (bp->use_gated_dma&&bp->period_frames>512U))return I9100_AUDIO_OWNER_PROVIDER;
 if(uc->sample_rate!=bp->sample_rate||uc->period_frames!=bp->period_frames||
    uc->measured_bclk!=uc->sample_rate*32U||uc->poll_us<50U||uc->poll_us>2000U||
    (uc->use_irq!=0&&uc->use_irq!=1)||
    (uc->use_irq&&uc->verified_dispatch_hook!=1)||
    uc->approved_low_output!=0)return I9100_AUDIO_OWNER_PROVIDER;
 return 0;
}

static int validate_evidence(const struct i9100_audio_platform_evidence *e)
{
 if(!e||e->abi!=I9100_AUDIO_PLATFORM_OWNER_ABI||e->size<sizeof(*e)||
    e->ready!=1||!e->board_profile||!e->user_config||!e->pin||!e->check||!e->release)
  return I9100_AUDIO_OWNER_PROVIDER;
 return valid_profiles(e->board_profile,e->user_config);
}

static void remember_error(struct i9100_audio_platform_owner *o,int e)
{if(o&&!o->error)o->error=e;}

static int cleanup_resources(struct i9100_audio_platform_owner *o)
{
 int e=0;
 if(o->user_device_owned){
  o->close_stage=1;e=i9100_audio_user_device_destroy(&o->device);
  if(e)return e;o->user_device_owned=0;o->service_registered=0;
 }
 if(o->board_owned){
  o->close_stage=2;e=i9100_audio_board_close(&o->board);
  if(e)return e;o->board_owned=0;
 }
 if(o->parent_borrowed){
  o->close_stage=3;e=i9100_peripheral_parent_release(&o->parent_hold);
  if(e)return e;o->parent_borrowed=0;
 }
 if(o->evidence_pinned){
  o->close_stage=4;e=o->evidence.release(o->evidence.cookie);
  if(e)return e;o->evidence_pinned=0;
 }
 if(o->platform_retained){
  o->close_stage=5;o->platform->release();o->platform=0;o->platform_retained=0;
 }
 o->close_stage=6;return 0;
}

static void clear_handle(struct i9100_audio_platform_owner_handle *h)
{
 if(h&&h->self==(uintptr_t)h){h->owner=0;h->generation=0;h->owned=0;h->self=0;}
}

static int finish_construction_failure(struct i9100_audio_platform_owner *o,int e,
                                       struct i9100_audio_platform_owner_handle *out)
{
 remember_error(o,e);
 int cleanup=cleanup_resources(o);
 if(cleanup){
  o->cleanup_error=cleanup;o->phase=I9100_AUDIO_OWNER_PHASE_FAILED;
  __sync_lock_test_and_set(&reservation_state,RES_FAILED);
  return e; /* typed handle stays valid for explicit cleanup */
 }
 __sync_lock_test_and_set(&reservation_owner,0);
 __sync_lock_test_and_set(&reservation_generation,0);
 clear_handle(out);
 IOFree(o,sizeof(*o));
 __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);
 return e;
}

int i9100_audio_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_audio_platform_evidence *evidence,
 struct i9100_audio_platform_owner_handle *out)
{
 if(!out||((uintptr_t)out&(_Alignof(struct i9100_audio_platform_owner_handle)-1U)))return I9100_AUDIO_OWNER_ARGUMENT;
 if(enabled!=1)return I9100_AUDIO_OWNER_DISABLED;
 if(!platform||!ml_get_interrupts_enabled())return I9100_AUDIO_OWNER_ARGUMENT;
 if(!__sync_bool_compare_and_swap(&reservation_state,RES_FREE,RES_BUILDING))
  return I9100_AUDIO_OWNER_BUSY;
 if(out->self||out->owner||out->generation||out->owned){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);
  return I9100_AUDIO_OWNER_BUSY;
 }
 if(!evidence){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);
  return I9100_AUDIO_OWNER_PROVIDER;
 }
 struct i9100_audio_platform_evidence captured=*evidence;
 int e=validate_evidence(&captured);
 if(e){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);
  return e;
 }
 if(__sync_fetch_and_add(&next_generation,0)==((uint32_t)~0U)){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);
  return I9100_AUDIO_OWNER_IO; /* never wrap/reuse a nonzero generation */
 }
 struct i9100_audio_platform_owner *o=(struct i9100_audio_platform_owner *)IOMalloc(sizeof(*o));
 if(!o){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);
  return I9100_AUDIO_OWNER_IO;
 }
 memset(o,0,sizeof(*o));o->self=(uintptr_t)o;o->phase=I9100_AUDIO_OWNER_PHASE_BUILDING;
 o->evidence=captured;o->platform=platform;platform->retain();o->platform_retained=1;
 uint32_t generation=__sync_add_and_fetch(&next_generation,1U);
 if(!generation){generation=__sync_add_and_fetch(&next_generation,1U);}
 o->generation=generation;
 out->self=(uintptr_t)out;out->owner=o;out->generation=generation;out->owned=1;
 __sync_lock_test_and_set(&reservation_generation,generation);
 __sync_lock_test_and_set(&reservation_owner,o);
 struct i9100_irq_registry *registry=0;struct i9100_audio_board_native *board=0;IOS6I9100AudioPCM *device=0;

 e=o->evidence.pin(o->evidence.cookie);
 if(e)goto fail;
 o->evidence_pinned=1;
 /* Pin establishes the stable profile moment. Copy into owner storage and
  * use only this snapshot for check, factories and status. */
 o->board_profile=*o->evidence.board_profile;
 o->user_config=*o->evidence.user_config;
 e=valid_profiles(&o->board_profile,&o->user_config);
 if(e)goto fail;
 e=o->evidence.check(o->evidence.cookie,&o->board_profile,&o->user_config);
 if(e)goto fail;
 e=valid_profiles(&o->board_profile,&o->user_config);
 if(e)goto fail;

 e=i9100_peripheral_parent_borrow(&o->parent_hold);
 if(e)goto fail;
 o->parent_borrowed=1;
 if(!o->parent_hold.context){e=I9100_AUDIO_OWNER_OWNER;goto fail;}
 registry=i9100_peripheral_native_irqs(o->parent_hold.context);
 if(o->user_config.use_irq&&!registry){e=I9100_AUDIO_OWNER_PROVIDER;goto fail;}

 e=i9100_audio_board_open(1,o->parent_hold.context,&o->board_profile,&board);
 o->board=board;o->board_owned=board!=0;
 if(e)goto fail;

 e=i9100_audio_user_device_create(1,platform,board,registry,&o->user_config,&device);
 o->device=device;o->user_device_owned=device!=0;
 if(e)goto fail;
 o->service_registered=1;

 o->phase=I9100_AUDIO_OWNER_PHASE_LIVE;
 __sync_lock_test_and_set(&reservation_state,RES_LIVE);
 return 0;

fail:
 return finish_construction_failure(o,e,out);
}

int i9100_audio_platform_owner_status(struct i9100_audio_platform_owner_handle *h,
 struct i9100_audio_platform_owner_status *out)
{
 if(!out)return I9100_AUDIO_OWNER_ARGUMENT;
 memset(out,0,sizeof(*out));
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_audio_platform_owner_handle)-1U)))return I9100_AUDIO_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;
 OWNER_HOOK(1);
 int e=0;struct i9100_audio_platform_owner *o=qualify(h,&e);
 if(!o){admission_end();return e;}
 out->phase=o->phase;out->generation=o->generation;
 out->platform_retained=o->platform_retained;out->evidence_pinned=o->evidence_pinned;
 out->parent_borrowed=o->parent_borrowed;out->board_owned=o->board_owned;
 out->user_device_owned=o->user_device_owned;out->service_registered=o->service_registered;
 out->close_stage=o->close_stage;
 out->sample_rate=o->user_config.sample_rate;out->period_frames=o->user_config.period_frames;
 out->measured_bclk=o->user_config.measured_bclk;out->poll_us=o->user_config.poll_us;
 out->use_irq=o->user_config.use_irq;out->approved_low_output=o->user_config.approved_low_output;
 out->error=o->error;out->cleanup_error=o->cleanup_error;
 admission_end();
 return 0;
}

IOService *i9100_audio_platform_owner_service_retain(struct i9100_audio_platform_owner_handle *h)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_audio_platform_owner_handle)-1U)))return 0;
 int ae=admission_begin();if(ae)return 0;
 OWNER_HOOK(2);
 int e=0;struct i9100_audio_platform_owner *o=qualify(h,&e);IOService *service=0;
 if(o&&o->phase==I9100_AUDIO_OWNER_PHASE_LIVE&&o->user_device_owned){
  service=(IOService *)o->device;service->retain();
 }
 admission_end();
 return service;
}

int i9100_audio_platform_owner_close(struct i9100_audio_platform_owner_handle *h)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_audio_platform_owner_handle)-1U)))return I9100_AUDIO_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;
 OWNER_HOOK(3);
 int e=0;struct i9100_audio_platform_owner *o=qualify(h,&e);
 if(!o){admission_end();return e;}
 OWNER_HOOK(4); /* model-only: both closers are admitted and qualified here */
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if((state!=RES_LIVE&&state!=RES_FAILED)||
    !__sync_bool_compare_and_swap(&reservation_state,state,RES_CLOSING)){
  admission_end();return I9100_AUDIO_OWNER_BUSY;
 }
 admission_end();
 if(__sync_fetch_and_add(&admission_holds,0)){
  __sync_bool_compare_and_swap(&reservation_state,RES_CLOSING,state);
  return I9100_AUDIO_OWNER_BUSY;
 }
 OWNER_HOOK(5);
 o->phase=I9100_AUDIO_OWNER_PHASE_CLOSING;
 e=cleanup_resources(o);
 if(e){
  o->cleanup_error=e;o->phase=I9100_AUDIO_OWNER_PHASE_FAILED;
  __sync_bool_compare_and_swap(&reservation_state,RES_CLOSING,RES_FAILED);
  return e;
 }
 clear_handle(h);
 __sync_lock_test_and_set(&reservation_owner,0);
 __sync_lock_test_and_set(&reservation_generation,0);
 IOFree(o,sizeof(*o));
 __sync_bool_compare_and_swap(&reservation_state,RES_CLOSING,RES_FREE);
 return 0;
}
