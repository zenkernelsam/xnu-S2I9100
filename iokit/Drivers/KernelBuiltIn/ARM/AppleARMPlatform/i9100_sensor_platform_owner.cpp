/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_sensor_platform_owner.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <machine/machine_routines.h>
#include <string.h>

#ifdef I9100_SENSOR_OWNER_MODEL_HOOK
extern "C" void i9100_sensor_owner_model_hook(int point);
#define OWNER_HOOK(point) i9100_sensor_owner_model_hook(point)
#else
#define OWNER_HOOK(point) ((void)0)
#endif

struct i9100_sensor_platform_owner {
 uintptr_t self;
 IOService *platform;
 struct i9100_sensor_platform_evidence evidence;
 struct i9100_sensor_worker_profile worker_profile;
 struct i9100_sensor_hid_profile hid_profile;
 struct i9100_native_parent_hold parent_hold;
 struct i9100_sensor_worker *worker;
 struct i9100_sensor_hid *hid;
 struct i9100_sensor_hid_service *service;
 uint32_t generation,phase;
 uint32_t platform_retained,evidence_pinned,parent_borrowed;
 uint32_t worker_owned,hid_owned,service_owned,collector_running;
 uint32_t published_mask,close_stage;
 int32_t error,cleanup_error;
};

enum {RES_FREE=0,RES_BUILDING=1,RES_LIVE=2,RES_CLOSING=3,RES_FAILED=4};
static volatile uint32_t reservation_state;
static volatile uint32_t reservation_generation;
static volatile uint32_t next_generation;
static volatile struct i9100_sensor_platform_owner *reservation_owner;
static volatile uint32_t admission_holds;

static int admission_begin(void)
{
 __sync_add_and_fetch(&admission_holds,1U);
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if(state==RES_LIVE||state==RES_FAILED)return 0;
 __sync_sub_and_fetch(&admission_holds,1U);
 return state==RES_FREE?I9100_SENSOR_OWNER_OWNER:I9100_SENSOR_OWNER_BUSY;
}
static void admission_end(void)
{__sync_sub_and_fetch(&admission_holds,1U);}

static struct i9100_sensor_platform_owner *qualify(struct i9100_sensor_platform_owner_handle *h,int *error)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_sensor_platform_owner_handle)-1U))){*error=I9100_SENSOR_OWNER_ARGUMENT;return 0;}
 if(h->self!=(uintptr_t)h||h->owned!=1||!h->generation||
    h->generation!=__sync_fetch_and_add(&reservation_generation,0)||
    h->owner!=__sync_fetch_and_add(&reservation_owner,0)){*error=I9100_SENSOR_OWNER_OWNER;return 0;}
 struct i9100_sensor_platform_owner *o=h->owner;
 if(!o||o->self!=(uintptr_t)o||o->generation!=h->generation){*error=I9100_SENSOR_OWNER_OWNER;return 0;}
 return o;
}

static int axis_valid(const int8_t a[3][3])
{
 for(unsigned row=0;row<3;row++){
  unsigned sum=0;for(unsigned col=0;col<3;col++){if(a[row][col]<-1||a[row][col]>1)return 0;sum+=(unsigned)(a[row][col]*a[row][col]);}
  if(sum!=1)return 0;
 }
 for(unsigned col=0;col<3;col++){
  unsigned sum=0;for(unsigned row=0;row<3;row++)sum+=(unsigned)(a[row][col]*a[row][col]);if(sum!=1)return 0;
 }
 return 1;
}

static int valid_profiles(const struct i9100_sensor_worker_profile *wp,
                          const struct i9100_sensor_hid_profile *hp)
{
 if(!wp||!hp)return I9100_SENSOR_OWNER_ARGUMENT;
 if(!wp->mask||(wp->mask&~7U)||wp->board_and_clock_verified!=1||
    wp->poll_us<1000U||wp->poll_us>20000U)return I9100_SENSOR_OWNER_PROVIDER;
 for(unsigned b=0;b<2;b++)if((b?(wp->mask&4U):(wp->mask&3U))&&
    (wp->pclk_hz[b]<1000000U||wp->pclk_hz[b]>200000000U))return I9100_SENSOR_OWNER_PROVIDER;
 for(unsigned n=0;n<3;n++)if(wp->mask&(1U<<n)){
  if((unsigned)wp->sensor[n].kind!=n+1U||!axis_valid(wp->sensor[n].axis))return I9100_SENSOR_OWNER_PROVIDER;
  for(unsigned axis=0;axis<3;axis++)if(wp->sensor[n].offset[axis]<-1000000000||wp->sensor[n].offset[axis]>1000000000)return I9100_SENSOR_OWNER_PROVIDER;
 }
 if(hp->poll_us<1000U||hp->poll_us>20000U||!hp->clock.absolute_ticks)return I9100_SENSOR_OWNER_PROVIDER;
 for(unsigned n=0;n<3;n++)if((wp->mask&(1U<<n))&&!hp->sender[n])return I9100_SENSOR_OWNER_PROVIDER;
 return 0;
}

static int validate_evidence(const struct i9100_sensor_platform_evidence *e)
{
 if(!e||e->abi!=I9100_SENSOR_PLATFORM_OWNER_ABI||e->size<sizeof(*e)||e->ready!=1||
    !e->worker_profile||!e->hid_profile||!e->pin||!e->check||!e->release)return I9100_SENSOR_OWNER_PROVIDER;
 return 0;
}

static void remember_error(struct i9100_sensor_platform_owner *o,int e)
{if(o&&!o->error)o->error=e;}

static int cleanup_resources(struct i9100_sensor_platform_owner *o,int recover)
{
 int e=0;
 if(o->service_owned){
  o->close_stage=1;
  if(recover&&o->hid_owned){
   struct i9100_sensor_hid_status hs={};
   if(!i9100_sensor_hid_status(o->hid,&hs)&&(hs.fault||hs.closing)){
    e=i9100_sensor_hid_recover_and_stop(o->hid);
    if(e&&e!=I9100_SH_ARGUMENT)return e;
   }
  }
  e=i9100_sensor_hid_service_destroy(&o->service);
  if(e)return e;o->service_owned=0;o->published_mask=0;o->collector_running=0;
 }
 if(o->hid_owned){
  o->close_stage=2;
  if(recover){struct i9100_sensor_hid_status hs={};if(!i9100_sensor_hid_status(o->hid,&hs)&&(hs.fault||hs.closing)){e=i9100_sensor_hid_recover_and_stop(o->hid);if(e&&e!=I9100_SH_ARGUMENT)return e;}}
  e=i9100_sensor_hid_destroy(&o->hid);
  if(e)return e;o->hid_owned=0;
 }
 if(o->worker_owned){
  o->close_stage=3;
  if(recover){struct i9100_sensor_worker_status ws={};if(!i9100_sensor_worker_status(o->worker,&ws)&&ws.fault){e=i9100_sensor_worker_recover_and_stop(o->worker);if(e&&e!=I9100_SENSOR_ARGUMENT)return e;}}
  e=i9100_sensor_worker_destroy(&o->worker);
  if(e)return e;o->worker_owned=0;
 }
 if(o->parent_borrowed){
  o->close_stage=4;e=i9100_peripheral_parent_release(&o->parent_hold);
  if(e)return e;o->parent_borrowed=0;
 }
 if(o->evidence_pinned){
  o->close_stage=5;e=o->evidence.release(o->evidence.cookie);
  if(e)return e;o->evidence_pinned=0;
 }
 if(o->platform_retained){
  o->close_stage=6;o->platform->release();o->platform=0;o->platform_retained=0;
 }
 o->close_stage=7;return 0;
}

static void clear_handle(struct i9100_sensor_platform_owner_handle *h)
{if(h&&h->self==(uintptr_t)h){h->owner=0;h->generation=0;h->owned=0;h->self=0;}}

static int finish_construction_failure(struct i9100_sensor_platform_owner *o,int e,
                                       struct i9100_sensor_platform_owner_handle *out)
{
 remember_error(o,e);
 int cleanup=cleanup_resources(o,0);
 if(cleanup){
  o->cleanup_error=cleanup;o->phase=I9100_SENSOR_OWNER_PHASE_FAILED;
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

#ifdef I9100_SENSOR_OWNER_MODEL_HOOK
extern "C" void i9100_sensor_owner_model_force_generation_exhausted(void)
{__sync_lock_test_and_set(&next_generation,(uint32_t)~0U);}
#endif

int i9100_sensor_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_sensor_platform_evidence *evidence,
 struct i9100_sensor_platform_owner_handle *out)
{
 if(!out||((uintptr_t)out&(_Alignof(struct i9100_sensor_platform_owner_handle)-1U)))return I9100_SENSOR_OWNER_ARGUMENT;
 if(enabled!=1)return I9100_SENSOR_OWNER_DISABLED;
 if(!platform||!ml_get_interrupts_enabled())return I9100_SENSOR_OWNER_ARGUMENT;
 if(!__sync_bool_compare_and_swap(&reservation_state,RES_FREE,RES_BUILDING))return I9100_SENSOR_OWNER_BUSY;
 if(out->self||out->owner||out->generation||out->owned){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_SENSOR_OWNER_BUSY;}
 if(!evidence){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_SENSOR_OWNER_PROVIDER;}
 struct i9100_sensor_platform_evidence captured=*evidence;
 int e=validate_evidence(&captured);
 if(e){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return e;}
 if(__sync_fetch_and_add(&next_generation,0)==((uint32_t)~0U)){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_SENSOR_OWNER_IO;}
 struct i9100_sensor_platform_owner *o=(struct i9100_sensor_platform_owner *)IOMalloc(sizeof(*o));
 if(!o){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_SENSOR_OWNER_IO;}
 memset(o,0,sizeof(*o));o->self=(uintptr_t)o;o->phase=I9100_SENSOR_OWNER_PHASE_BUILDING;
 o->evidence=captured;o->platform=platform;platform->retain();o->platform_retained=1;
 uint32_t generation=__sync_add_and_fetch(&next_generation,1U);
 if(!generation)generation=__sync_add_and_fetch(&next_generation,1U);
 o->generation=generation;
 out->self=(uintptr_t)out;out->owner=o;out->generation=generation;out->owned=1;
 __sync_lock_test_and_set(&reservation_generation,generation);
 __sync_lock_test_and_set(&reservation_owner,o);

 e=o->evidence.pin(o->evidence.cookie);if(e)goto fail;o->evidence_pinned=1;
 o->worker_profile=*o->evidence.worker_profile;o->hid_profile=*o->evidence.hid_profile;
 e=valid_profiles(&o->worker_profile,&o->hid_profile);if(e)goto fail;
 e=o->evidence.check(o->evidence.cookie,&o->worker_profile,&o->hid_profile);if(e)goto fail;
 e=valid_profiles(&o->worker_profile,&o->hid_profile);if(e)goto fail;

 e=i9100_peripheral_parent_borrow(&o->parent_hold);if(e)goto fail;o->parent_borrowed=1;
 if(!o->parent_hold.context){e=I9100_SENSOR_OWNER_OWNER;goto fail;}
 e=i9100_sensor_worker_create(1,o->parent_hold.context,&o->worker_profile,&o->worker);
 o->worker_owned=o->worker!=0;if(e)goto fail;
 e=i9100_sensor_hid_create(1,o->worker,&o->hid_profile,&o->hid);
 o->hid_owned=o->hid!=0;if(e)goto fail;
 e=i9100_sensor_hid_service_create(1,platform,o->hid,o->worker_profile.mask,&o->service);
 o->service_owned=o->service!=0;if(e)goto fail;
 {uint32_t published=0;e=i9100_sensor_hid_service_status(o->service,&published);if(e)goto fail;o->published_mask=published;}
 e=i9100_sensor_hid_start(o->hid);if(e)goto fail;o->collector_running=1;

 o->phase=I9100_SENSOR_OWNER_PHASE_LIVE;
 __sync_lock_test_and_set(&reservation_state,RES_LIVE);
 return 0;
fail:
 return finish_construction_failure(o,e,out);
}

int i9100_sensor_platform_owner_status(struct i9100_sensor_platform_owner_handle *h,
 struct i9100_sensor_platform_owner_status *out)
{
 if(!out)return I9100_SENSOR_OWNER_ARGUMENT;memset(out,0,sizeof(*out));
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_sensor_platform_owner_handle)-1U)))return I9100_SENSOR_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;OWNER_HOOK(1);
 int e=0;struct i9100_sensor_platform_owner *o=qualify(h,&e);
 if(!o){admission_end();return e;}
 out->phase=o->phase;out->generation=o->generation;
 out->platform_retained=o->platform_retained;out->evidence_pinned=o->evidence_pinned;
 out->parent_borrowed=o->parent_borrowed;out->worker_owned=o->worker_owned;
 out->hid_owned=o->hid_owned;out->service_owned=o->service_owned;
 out->collector_running=o->collector_running;out->published_mask=o->published_mask;
 out->mask=o->worker_profile.mask;out->poll_us=o->worker_profile.poll_us;out->close_stage=o->close_stage;
 out->error=o->error;out->cleanup_error=o->cleanup_error;
 if(o->worker_owned){struct i9100_sensor_worker_status ws={};if(!i9100_sensor_worker_status(o->worker,&ws)){
  out->worker_ready=ws.ready;out->worker_running=ws.running;out->worker_closed=ws.closed;out->worker_fault=ws.fault;
  out->bus_owned=ws.bus_owned;out->worker_holds=ws.worker_holds;out->device_holds=ws.device_holds;
  out->consumer_owned=ws.consumer_owned;out->worker_error=ws.error;out->worker_produced=ws.produced;for(unsigned n=0;n<3;n++){out->sensor_active[n]=ws.active[n];out->sensor_fault[n]=ws.sensor_fault[n];out->sensor_sequence[n]=ws.sequence[n];out->sensor_id[n]=ws.id[n];}}}
 if(o->hid_owned){struct i9100_sensor_hid_status hs={};if(!i9100_sensor_hid_status(o->hid,&hs)){
  out->hid_ready=hs.ready;out->hid_running=hs.running;out->hid_closed=hs.closed;out->hid_fault=hs.fault;
  out->service_hid_owned=hs.service_owned;out->hid_error=hs.error;out->hid_produced=hs.produced;}}
 admission_end();return 0;
}

static int close_impl(struct i9100_sensor_platform_owner_handle *h,int recover)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_sensor_platform_owner_handle)-1U)))return I9100_SENSOR_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;OWNER_HOOK(recover?6:3);
 int e=0;struct i9100_sensor_platform_owner *o=qualify(h,&e);
 if(!o){admission_end();return e;}
 OWNER_HOOK(4);
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if((state!=RES_LIVE&&state!=RES_FAILED)||!__sync_bool_compare_and_swap(&reservation_state,state,RES_CLOSING)){
  admission_end();return I9100_SENSOR_OWNER_BUSY;}
 admission_end();
 if(__sync_fetch_and_add(&admission_holds,0)){
  __sync_bool_compare_and_swap(&reservation_state,RES_CLOSING,state);return I9100_SENSOR_OWNER_BUSY;}
 OWNER_HOOK(5);
 o->phase=I9100_SENSOR_OWNER_PHASE_CLOSING;
 e=cleanup_resources(o,recover);
 if(e){
  o->cleanup_error=e;o->phase=I9100_SENSOR_OWNER_PHASE_FAILED;
  __sync_bool_compare_and_swap(&reservation_state,RES_CLOSING,RES_FAILED);return e;}
 clear_handle(h);
 __sync_lock_test_and_set(&reservation_owner,0);
 __sync_lock_test_and_set(&reservation_generation,0);
 IOFree(o,sizeof(*o));
 __sync_bool_compare_and_swap(&reservation_state,RES_CLOSING,RES_FREE);
 return 0;
}

int i9100_sensor_platform_owner_close(struct i9100_sensor_platform_owner_handle *h)
{return close_impl(h,0);}
int i9100_sensor_platform_owner_recover_and_close(struct i9100_sensor_platform_owner_handle *h)
{return close_impl(h,1);}
