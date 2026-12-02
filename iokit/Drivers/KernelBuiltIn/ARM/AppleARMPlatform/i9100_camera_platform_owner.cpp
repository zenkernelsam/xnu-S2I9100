/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_camera_platform_owner.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <machine/machine_routines.h>
#include <string.h>

#ifndef I9100_CAMERA_OWNER_GENERATION_LIMIT
#define I9100_CAMERA_OWNER_GENERATION_LIMIT 0xffffff00U
#endif
#ifdef I9100_CAMERA_OWNER_MODEL_HOOK
extern "C" void i9100_camera_owner_model_hook(int);
#define CAM_HOOK(n) i9100_camera_owner_model_hook(n)
#else
#define CAM_HOOK(n) ((void)0)
#endif

enum {RES_FREE=0,RES_BUILDING=1,RES_LIVE=2,RES_CLOSING=3,RES_FAILED=4};
static volatile uint32_t reservation_state;
static volatile uint32_t reservation_generation;
static volatile uint32_t next_generation;
static volatile struct i9100_camera_platform_owner *reservation_owner;
static volatile uint32_t admission_holds;

#ifdef I9100_CAMERA_OWNER_MODEL_HOOK
extern "C" void i9100_camera_owner_model_force_generation_exhausted(void)
{__sync_lock_test_and_set(&next_generation,I9100_CAMERA_OWNER_GENERATION_LIMIT);}
#endif

struct i9100_camera_platform_owner {
 uintptr_t self;
 IOService *platform;
 struct i9100_camera_owner_evidence evidence;
 struct i9100_camera_owner_claims claims;
 struct i9100_native_parent_hold parent_hold;
 struct i9100_camera_native *native;
 uint32_t generation,phase;
 uint32_t platform_retained,evidence_pinned,parent_borrowed,native_owned;
 uint32_t close_stage;
 volatile uint32_t op_busy,native_reads;
 int32_t error,cleanup_error;
};

static int admission_begin(void)
{
 __sync_add_and_fetch(&admission_holds,1U);
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if(state==RES_LIVE)return 0;
 __sync_sub_and_fetch(&admission_holds,1U);
 return state==RES_FREE?I9100_CAMERA_OWNER_OWNER:I9100_CAMERA_OWNER_BUSY;
}
static void admission_end(void)
{__sync_sub_and_fetch(&admission_holds,1U);}

static void clear_handle(struct i9100_camera_platform_owner_handle *h)
{if(h)memset(h,0,sizeof(*h));}

static void remember_error(struct i9100_camera_platform_owner *a,int e)
{if(a&&!a->error)a->error=e;}

static struct i9100_camera_platform_owner *qualify(
 struct i9100_camera_platform_owner_handle *h,int *error)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_camera_platform_owner_handle)-1U))){
  *error=I9100_CAMERA_OWNER_ARGUMENT;return 0;}
 struct i9100_camera_platform_owner *a=(struct i9100_camera_platform_owner *)
  __sync_fetch_and_add(&reservation_owner,0);
 if(h->self!=(uintptr_t)h||h->owner!=a||!a||a->self!=(uintptr_t)a||
    h->owned!=1U||!h->generation||h->generation!=a->generation||
    h->generation!=__sync_fetch_and_add(&reservation_generation,0)){
  *error=I9100_CAMERA_OWNER_OWNER;return 0;}
 return a;
}

static int validate_claims(const struct i9100_camera_owner_claims *c)
{
 if(!c||c->abi!=I9100_CAMERA_OWNER_CLAIMS_ABI||c->size<sizeof(*c))
  return I9100_CAMERA_OWNER_PROVIDER;
 if(c->board_data_reviewed!=1U||c->sensor_identity_reviewed!=1U||
    c->rails_clocks_reviewed!=1U||c->eur_u1_verified!=1U)
  return I9100_CAMERA_OWNER_PROVIDER;
 const struct i9100_csis_config *cs=&c->native_config.csis;
 const struct i9100_fimc_config *fm=&c->native_config.fimc;
 if(cs->width<16U||cs->width>1920U||(cs->width&7U)||
    cs->height<16U||cs->height>1080U||(cs->height&1U)||
    cs->width!=fm->width||cs->height!=fm->height)
  return I9100_CAMERA_OWNER_PROVIDER;
 if((cs->lanes!=1U&&cs->lanes!=2U)||cs->hs_settle>31U||
    cs->data_type!=0x1eU||fm->csis_index>1U)
  return I9100_CAMERA_OWNER_PROVIDER;
 return 0;
}

static int validate_evidence(const struct i9100_camera_owner_evidence *ev)
{
 if(!ev||ev->abi!=I9100_CAMERA_OWNER_EVIDENCE_ABI||ev->size<sizeof(*ev)||
    ev->ready!=1U||!ev->claims||!ev->cookie||
    !ev->supply.cookie||!ev->supply.acquire||!ev->supply.validate||!ev->supply.release||
    !ev->pin||!ev->check||!ev->release)
  return I9100_CAMERA_OWNER_PROVIDER;
 return 0;
}

static int map_native_error(int rc)
{
 if(rc==I9100_CE_BUSY)return I9100_CAMERA_OWNER_BUSY;
 if(rc==I9100_CE_ARGUMENT)return I9100_CAMERA_OWNER_ARGUMENT;
 if(rc==I9100_CE_DISABLED)return I9100_CAMERA_OWNER_DISABLED;
 if(rc==I9100_CE_OWNER)return I9100_CAMERA_OWNER_OWNER;
 return I9100_CAMERA_OWNER_IO;
}

int i9100_camera_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_camera_owner_evidence *ev,
 struct i9100_camera_platform_owner_handle *out)
{
 CAM_HOOK(1);
 if(!out||((uintptr_t)out&(_Alignof(struct i9100_camera_platform_owner_handle)-1U)))
  return I9100_CAMERA_OWNER_ARGUMENT;
 if(enabled!=1)return I9100_CAMERA_OWNER_DISABLED;
 if(!platform||!ml_get_interrupts_enabled())return I9100_CAMERA_OWNER_ARGUMENT;
 if(!__sync_bool_compare_and_swap(&reservation_state,RES_FREE,RES_BUILDING))
  return I9100_CAMERA_OWNER_BUSY;
 if(out->self||out->owner||out->generation||out->owned){
  __sync_lock_test_and_set(&reservation_state,RES_FREE);return I9100_CAMERA_OWNER_BUSY;}
 if(!ev){__sync_lock_test_and_set(&reservation_state,RES_FREE);return I9100_CAMERA_OWNER_PROVIDER;}
 struct i9100_camera_owner_evidence captured=*ev;
 int e=validate_evidence(&captured);
 if(e){__sync_lock_test_and_set(&reservation_state,RES_FREE);return e;}
 e=validate_claims(captured.claims);
 if(e){__sync_lock_test_and_set(&reservation_state,RES_FREE);return e;}
 if(__sync_fetch_and_add(&next_generation,0)>=I9100_CAMERA_OWNER_GENERATION_LIMIT){
  __sync_lock_test_and_set(&reservation_state,RES_FREE);return I9100_CAMERA_OWNER_EXHAUSTED;}
 struct i9100_camera_platform_owner *a=(struct i9100_camera_platform_owner *)IOMalloc(sizeof(*a));
 if(!a){__sync_lock_test_and_set(&reservation_state,RES_FREE);return I9100_CAMERA_OWNER_IO;}
 memset(a,0,sizeof(*a));
 a->self=(uintptr_t)a;
 a->phase=I9100_CAMERA_OWNER_PHASE_BUILDING;
 a->evidence=captured;
 memcpy(&a->claims,captured.claims,sizeof(a->claims));
 a->evidence.claims=&a->claims;
 a->platform=platform;
 platform->retain();
 a->platform_retained=1;
 uint32_t generation=__sync_add_and_fetch(&next_generation,1U);
 if(!generation)generation=__sync_add_and_fetch(&next_generation,1U);
 a->generation=generation;
 e=a->evidence.pin(a->evidence.cookie);
 if(e){e=I9100_CAMERA_OWNER_PROVIDER;goto fail;}
 a->evidence_pinned=1;
 e=a->evidence.check(a->evidence.cookie,&a->claims);
 if(e){e=I9100_CAMERA_OWNER_PROVIDER;goto fail;}
 e=i9100_peripheral_parent_borrow(&a->parent_hold);
 if(e){e=I9100_CAMERA_OWNER_OWNER;goto fail;}
 a->parent_borrowed=1;
 if(!a->parent_hold.context){e=I9100_CAMERA_OWNER_OWNER;goto fail;}
 /* open stops at BOUND: zero MMIO, zero DMA, zero camera_native contact. */
 a->phase=I9100_CAMERA_OWNER_PHASE_BOUND;
 out->self=(uintptr_t)out;out->owner=a;out->generation=generation;out->owned=1;
 __sync_lock_test_and_set(&reservation_generation,generation);
 __sync_lock_test_and_set(&reservation_owner,a);
 __sync_lock_test_and_set(&reservation_state,RES_LIVE);
 CAM_HOOK(2);
 return 0;
fail:
 if(a->parent_borrowed){
  (void)i9100_peripheral_parent_release(&a->parent_hold);
  a->parent_borrowed=0;
 }
 if(a->evidence_pinned){
  (void)a->evidence.release(a->evidence.cookie);
  a->evidence_pinned=0;
 }
 if(a->platform_retained){
  a->platform->release();
  a->platform_retained=0;
 }
 IOFree(a,sizeof(*a));
 __sync_lock_test_and_set(&reservation_state,RES_FREE);
 return e?e:I9100_CAMERA_OWNER_IO;
}

int i9100_camera_platform_owner_start(struct i9100_camera_platform_owner_handle *h)
{
 CAM_HOOK(3);
 int ae=admission_begin();
 if(ae)return ae;
 int error=0;
 struct i9100_camera_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_CAMERA_OWNER_BUSY;}
 if(a->phase==I9100_CAMERA_OWNER_PHASE_LIVE){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return 0;}
 if(!__sync_bool_compare_and_swap(&a->phase,I9100_CAMERA_OWNER_PHASE_BOUND,I9100_CAMERA_OWNER_PHASE_BUILDING)){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_CAMERA_OWNER_BUSY;}
 a->cleanup_error=0;
 a->native=0;
 struct i9100_peripheral_native *parent=(struct i9100_peripheral_native *)a->parent_hold.context;
 int e=i9100_camera_native_open(1,parent,&a->evidence.supply,&a->claims.native_config,&a->native);
 if(e){
  /* CRITICAL: camera_native_open leaves *out non-NULL when its own cleanup
   * fails after reserving fimc0_reserved. Retain native_owned=1 so close()
   * can retry teardown instead of leaking fimc0_reserved permanently. */
  if(a->native)__sync_lock_test_and_set(&a->native_owned,1U);
  remember_error(a,e);
  a->phase=I9100_CAMERA_OWNER_PHASE_FAILED;
  __sync_lock_test_and_set(&a->op_busy,0U);
  admission_end();
  return map_native_error(e);
 }
 __sync_lock_test_and_set(&a->native_owned,1U);
 e=i9100_camera_native_start(a->native);
 if(e){
  remember_error(a,e);
  __sync_lock_test_and_set(&a->native_owned,0U);
  for(unsigned spin=0;spin<1000000U&&__sync_fetch_and_add(&a->native_reads,0);spin++);
  int ce=i9100_camera_native_close(&a->native);
  if(ce){
   a->cleanup_error=ce;
   if(a->native)__sync_lock_test_and_set(&a->native_owned,1U);
  }
  a->phase=I9100_CAMERA_OWNER_PHASE_FAILED;
  __sync_lock_test_and_set(&a->op_busy,0U);
  admission_end();
  return map_native_error(e);
 }
 a->phase=I9100_CAMERA_OWNER_PHASE_LIVE;
 CAM_HOOK(4);
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return 0;
}

int i9100_camera_platform_owner_poll(struct i9100_camera_platform_owner_handle *h)
{
 int ae=admission_begin();if(ae)return ae;
 int error=0;
 struct i9100_camera_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_CAMERA_OWNER_BUSY;}
 if(a->phase!=I9100_CAMERA_OWNER_PHASE_LIVE||!a->native){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_CAMERA_OWNER_OWNER;}
 int e=i9100_camera_native_poll(a->native);
 if(e)remember_error(a,e);
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return e?map_native_error(e):0;
}

int i9100_camera_platform_owner_take_frame(
 struct i9100_camera_platform_owner_handle *h,struct i9100_camera_frame *frame)
{
 if(!frame)return I9100_CAMERA_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;
 int error=0;
 struct i9100_camera_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_CAMERA_OWNER_BUSY;}
 if(a->phase!=I9100_CAMERA_OWNER_PHASE_LIVE||!a->native){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_CAMERA_OWNER_OWNER;}
 int e=i9100_camera_native_take_frame(a->native,frame);
 if(e)remember_error(a,e);
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return e?map_native_error(e):0;
}

int i9100_camera_platform_owner_release_frame(
 struct i9100_camera_platform_owner_handle *h,struct i9100_camera_frame *frame)
{
 if(!frame)return I9100_CAMERA_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;
 int error=0;
 struct i9100_camera_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_CAMERA_OWNER_BUSY;}
 if((a->phase!=I9100_CAMERA_OWNER_PHASE_LIVE&&a->phase!=I9100_CAMERA_OWNER_PHASE_FAILED)||!a->native){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_CAMERA_OWNER_OWNER;}
 int e=i9100_camera_native_release_frame(a->native,frame);
 if(e)remember_error(a,e);
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return e?map_native_error(e):0;
}

int i9100_camera_platform_owner_stop(struct i9100_camera_platform_owner_handle *h)
{
 CAM_HOOK(5);
 int ae=admission_begin();if(ae)return ae;
 int error=0;
 struct i9100_camera_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_CAMERA_OWNER_BUSY;}
 if(a->phase==I9100_CAMERA_OWNER_PHASE_BOUND){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return 0;}
 if(a->phase!=I9100_CAMERA_OWNER_PHASE_LIVE&&a->phase!=I9100_CAMERA_OWNER_PHASE_FAILED){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_CAMERA_OWNER_BUSY;}
 uint32_t prev_phase=a->phase;
 a->phase=I9100_CAMERA_OWNER_PHASE_CLOSING;
 if(a->native_owned&&a->native){
  __sync_lock_test_and_set(&a->native_owned,0U);
  for(unsigned spin=0;spin<1000000U&&__sync_fetch_and_add(&a->native_reads,0);spin++);
  int ce=i9100_camera_native_close(&a->native);
  if(ce){
   if(a->native)__sync_lock_test_and_set(&a->native_owned,1U);
   a->cleanup_error=ce;
   a->phase=(ce==I9100_CE_BUSY)?prev_phase:I9100_CAMERA_OWNER_PHASE_FAILED;
   __sync_lock_test_and_set(&a->op_busy,0U);
   admission_end();
   return (ce==I9100_CE_BUSY)?I9100_CAMERA_OWNER_BUSY:I9100_CAMERA_OWNER_FAULT;
  }
 }
 a->phase=I9100_CAMERA_OWNER_PHASE_BOUND;
 CAM_HOOK(6);
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return 0;
}

int i9100_camera_platform_owner_status(
 struct i9100_camera_platform_owner_handle *h,struct i9100_camera_owner_status *st)
{
 if(!st)return I9100_CAMERA_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;
 int error=0;
 struct i9100_camera_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 memset(st,0,sizeof(*st));
 st->phase=a->phase;
 st->generation=a->generation;
 st->evidence_pinned=a->evidence_pinned;
 st->parent_borrowed=a->parent_borrowed;
 st->native_owned=__sync_fetch_and_add(&a->native_owned,0);
 st->close_stage=a->close_stage;
 st->error=a->error;
 st->cleanup_error=a->cleanup_error;
 __sync_add_and_fetch(&a->native_reads,1U);
 if(__sync_fetch_and_add(&a->native_owned,0)&&a->native){
  struct i9100_camera_native_status ns;
  memset(&ns,0,sizeof(ns));
  if(!i9100_camera_native_status(a->native,&ns)){
   st->csis_running=ns.csis_running;
   st->fimc_running=ns.fimc_running;
   st->frame_ready=ns.frame_ready;
   st->buffer_holds=ns.buffer_holds;
   st->native_error=ns.error;
   st->native_cleanup_error=ns.cleanup_error;
  }
 }
 __sync_sub_and_fetch(&a->native_reads,1U);
 admission_end();
 return 0;
}

int i9100_camera_platform_owner_close(struct i9100_camera_platform_owner_handle *h)
{
 CAM_HOOK(7);
 int error=0;
 struct i9100_camera_platform_owner *a=qualify(h,&error);
 if(!a)return error;
 uint32_t prev=__sync_fetch_and_add(&reservation_state,0);
 uint32_t restore;
 if(prev==RES_LIVE){
  if(__sync_val_compare_and_swap(&reservation_state,RES_LIVE,RES_CLOSING)!=RES_LIVE)
   return I9100_CAMERA_OWNER_BUSY;
  restore=RES_LIVE;
 }else if(prev==RES_FAILED){
  if(__sync_val_compare_and_swap(&reservation_state,RES_FAILED,RES_CLOSING)!=RES_FAILED)
   return I9100_CAMERA_OWNER_BUSY;
  restore=RES_FAILED;
 }else return I9100_CAMERA_OWNER_BUSY;
 uint32_t prev_phase=a->phase;
 a->phase=I9100_CAMERA_OWNER_PHASE_CLOSING;
 for(unsigned spin=0;spin<1000000U&&__sync_fetch_and_add(&admission_holds,0);spin++);
 if(__sync_fetch_and_add(&admission_holds,0)){
  a->phase=prev_phase;
  __sync_lock_test_and_set(&reservation_state,restore);
  return I9100_CAMERA_OWNER_BUSY;
 }
 /* Strict reverse teardown: camera_native_close MUST succeed BEFORE
  * i9100_peripheral_parent_release because camera_native holds its own
  * parent_hold. Borrowed frames return I9100_CE_BUSY -> propagate BUSY
  * without force-clearing or freeing debt. */
 if(a->native_owned&&a->native){
  a->close_stage=1;
  int ce=i9100_camera_native_close(&a->native);
  if(ce){
   a->cleanup_error=ce;
   if(ce==I9100_CE_BUSY){
    a->phase=prev_phase;
    __sync_lock_test_and_set(&reservation_state,restore);
    return I9100_CAMERA_OWNER_BUSY;
   }
   a->phase=I9100_CAMERA_OWNER_PHASE_FAILED;
   __sync_lock_test_and_set(&reservation_state,RES_FAILED);
   return I9100_CAMERA_OWNER_FAULT;
  }
  a->native_owned=0;
 }
 if(a->parent_borrowed){
  a->close_stage=2;
  int pe=i9100_peripheral_parent_release(&a->parent_hold);
  if(pe){
   a->cleanup_error=pe;
   a->phase=I9100_CAMERA_OWNER_PHASE_FAILED;
   __sync_lock_test_and_set(&reservation_state,RES_FAILED);
   return I9100_CAMERA_OWNER_FAULT;
  }
  a->parent_borrowed=0;
 }
 if(a->evidence_pinned){
  a->close_stage=3;
  int ee=a->evidence.release(a->evidence.cookie);
  if(ee){
   a->cleanup_error=ee;
   a->phase=I9100_CAMERA_OWNER_PHASE_FAILED;
   __sync_lock_test_and_set(&reservation_state,RES_FAILED);
   return I9100_CAMERA_OWNER_FAULT;
  }
  a->evidence_pinned=0;
 }
 if(a->platform_retained){
  a->close_stage=4;
  a->platform->release();
  a->platform_retained=0;
 }
 __sync_lock_test_and_set(&reservation_owner,0);
 __sync_lock_test_and_set(&reservation_generation,0);
 __sync_lock_test_and_set(&reservation_state,RES_FREE);
 clear_handle(h);
 IOFree(a,sizeof(*a));
 CAM_HOOK(8);
 return 0;
}
