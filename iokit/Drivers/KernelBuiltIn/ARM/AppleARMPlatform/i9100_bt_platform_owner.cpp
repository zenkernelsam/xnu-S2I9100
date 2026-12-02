/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_bt_platform_owner.h"
#include "i9100_bcm_firmware.h"
#include "i9100_peripheral_native.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <machine/machine_routines.h>
#include <string.h>
#ifdef I9100_BT_OWNER_MODEL_HOOK
extern "C" void i9100_bt_owner_model_hook(int);
#define BT_HOOK(p) i9100_bt_owner_model_hook(p)
#else
#define BT_HOOK(p) ((void)0)
#endif

#define I9100_BT_OWNER_GENERATION_LIMIT 0xffffff00U

struct i9100_bt_platform_owner {
 uintptr_t self;
 IOService *platform;
 struct i9100_bt_owner_evidence evidence;
 struct i9100_bt_owner_claims claims;
 struct i9100_native_parent_hold parent_hold;
 struct i9100_radio_share *share;
 struct i9100_radio_native *radio;
 struct i9100_bt_worker *worker;
 uint32_t generation,phase;
 uint32_t platform_retained,evidence_pinned,parent_borrowed;
 uint32_t share_acquired,bt_powered,worker_created,worker_started;
 uint32_t close_stage;
 volatile uint32_t op_busy,worker_reads;
 int32_t error,cleanup_error;
 uint32_t bounded_refusals,missing_hcd_refusals,missing_baud_refusals,missing_lpo_refusals;
 uint32_t unexpected_frames;
};

#ifdef I9100_BT_OWNER_MODEL_HOOK
extern "C" void i9100_bt_owner_model_force_generation_exhausted(void);
#endif

enum {RES_FREE=0,RES_BUILDING=1,RES_LIVE=2,RES_CLOSING=3,RES_FAILED=4};
static volatile uint32_t reservation_state;
static volatile uint32_t reservation_generation;
static volatile uint32_t next_generation;
static volatile struct i9100_bt_platform_owner *reservation_owner;
static volatile uint32_t admission_holds;

#ifdef I9100_BT_OWNER_MODEL_HOOK
extern "C" void i9100_bt_owner_model_force_generation_exhausted(void)
{__sync_lock_test_and_set(&next_generation,I9100_BT_OWNER_GENERATION_LIMIT);}
#endif

static int admission_begin(void)
{
 __sync_add_and_fetch(&admission_holds,1U);
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if(state==RES_LIVE)return 0;
 __sync_sub_and_fetch(&admission_holds,1U);
 return state==RES_FREE?I9100_BT_OWNER_OWNER:I9100_BT_OWNER_BUSY;
}
static void admission_end(void)
{__sync_sub_and_fetch(&admission_holds,1U);}

static struct i9100_bt_platform_owner *qualify(struct i9100_bt_platform_owner_handle *h,int *error)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_bt_platform_owner_handle)-1U))){*error=I9100_BT_OWNER_ARGUMENT;return 0;}
 if(h->self!=(uintptr_t)h||h->owned!=1||!h->generation||
   h->generation!=__sync_fetch_and_add(&reservation_generation,0)||
   h->arbiter!=(struct i9100_bt_platform_owner *)__sync_fetch_and_add(&reservation_owner,0)){*error=I9100_BT_OWNER_OWNER;return 0;}
 struct i9100_bt_platform_owner *a=h->arbiter;
 if(!a||a->self!=(uintptr_t)a||a->generation!=h->generation){*error=I9100_BT_OWNER_OWNER;return 0;}
 return a;
}

static int validate_claims(const struct i9100_bt_owner_claims *c)
{
 if(!c||c->abi!=I9100_BT_OWNER_CLAIMS_ABI||c->size<sizeof(*c))return I9100_BT_OWNER_PROVIDER;
 return 0;
}
static int validate_evidence(const struct i9100_bt_owner_evidence *e)
{
 if(!e||e->abi!=I9100_BT_OWNER_ABI||e->size<sizeof(*e)||e->ready!=1||
   !e->claims||!e->wsa||!e->pin||!e->check||!e->release)
  return I9100_BT_OWNER_PROVIDER;
 return 0;
}
static void remember_error(struct i9100_bt_platform_owner *a,int e)
{if(a&&!a->error)a->error=e;}

/* reverse debt order: worker -> share -> evidence -> platform -> parent.
 * each stage is independently retryable; a failure stops the teardown at
 * the exact debt boundary and preserves everything after it. */
static int cleanup_resources(struct i9100_bt_platform_owner *a)
{
 int e;
 if(a->worker_created){
  a->close_stage=1;
  if(a->worker_started){i9100_bt_worker_stop(a->worker);a->worker_started=0;}
  e=i9100_bt_worker_destroy(&a->worker);
  if(e)return e;
  a->worker_created=0;
 }
 if(a->bt_powered){
  /* power strictly after host (worker) destruction, strictly before the
   * shared-domain release: a powered-down controller cannot keep the UART
   * epoch or the rail referenced, and the share outlives every user. */
  a->close_stage=2;
  e=i9100_radio_native_set_power(a->radio,I9100_RADIO_BT,0);
  if(e)return e;
  a->bt_powered=0;a->radio=0;
 }
 if(a->share_acquired){
  a->close_stage=3;
  e=i9100_radio_share_release(&a->share);
  if(e)return e;
  a->share_acquired=0;
 }
 if(a->evidence_pinned){
  a->close_stage=4;e=a->evidence.release(a->evidence.cookie);
  if(e)return e;a->evidence_pinned=0;
 }
 if(a->platform_retained){
  a->close_stage=5;a->platform->release();a->platform=0;a->platform_retained=0;
 }
 if(a->parent_borrowed){
  a->close_stage=6;e=i9100_peripheral_parent_release(&a->parent_hold);
  if(e)return e;a->parent_borrowed=0;
 }
 a->close_stage=7;return 0;
}

static void clear_handle(struct i9100_bt_platform_owner_handle *h)
{if(h&&h->self==(uintptr_t)h){h->arbiter=0;h->generation=0;h->owned=0;h->self=0;}}

static int finish_construction_failure(struct i9100_bt_platform_owner *a,int e,
                                       struct i9100_bt_platform_owner_handle *out)
{
 remember_error(a,e);
 int cleanup=cleanup_resources(a);
 if(cleanup)a->cleanup_error=cleanup;
 a->phase=I9100_BT_OWNER_PHASE_FAILED;
 if(out)clear_handle(out);
 __sync_lock_test_and_set(&reservation_owner,0);
 IOFree(a,sizeof(*a));
 __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);
 return e;
}

int i9100_bt_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_bt_owner_evidence *ev,
 struct i9100_bt_platform_owner_handle *out)
{
 BT_HOOK(1);
 if(!out||((uintptr_t)out&(_Alignof(struct i9100_bt_platform_owner_handle)-1U)))return I9100_BT_OWNER_ARGUMENT;
 if(enabled!=1)return I9100_BT_OWNER_DISABLED;
 if(!platform||!ml_get_interrupts_enabled())return I9100_BT_OWNER_ARGUMENT;
 if(!__sync_bool_compare_and_swap(&reservation_state,RES_FREE,RES_BUILDING))return I9100_BT_OWNER_BUSY;
 if(out->self||out->arbiter||out->generation||out->owned){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_BT_OWNER_BUSY;}
 if(!ev){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_BT_OWNER_PROVIDER;}
 struct i9100_bt_owner_evidence captured=*ev;
 int e=validate_evidence(&captured);
 if(e){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return e;}
 e=validate_claims(captured.claims);
 if(e){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return e;}
 if(__sync_fetch_and_add(&next_generation,0)>=I9100_BT_OWNER_GENERATION_LIMIT){
  __sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_BT_OWNER_EXHAUSTED;}
 struct i9100_bt_platform_owner *a=(struct i9100_bt_platform_owner *)IOMalloc(sizeof(*a));
 if(!a){__sync_bool_compare_and_swap(&reservation_state,RES_BUILDING,RES_FREE);return I9100_BT_OWNER_IO;}
 memset(a,0,sizeof(*a));
 a->self=(uintptr_t)a;
 a->phase=I9100_BT_OWNER_PHASE_BUILDING;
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
 BT_HOOK(2);
 e=a->evidence.pin(a->evidence.cookie);if(e)goto fail;a->evidence_pinned=1;
 BT_HOOK(3);
 e=a->evidence.check(a->evidence.cookie,&a->claims);if(e)goto fail;
 e=i9100_peripheral_parent_borrow(&a->parent_hold);if(e)goto fail;a->parent_borrowed=1;
 if(!a->parent_hold.context){e=I9100_BT_OWNER_OWNER;goto fail;}
 /* open stops at BOUND: zero GPIO, zero MMIO, zero radio contact. The
  * bounded refusals for missing HCD/baud/LPO declarations are enforced at
  * start(), where the claims would actually be consumed. */
 a->phase=I9100_BT_OWNER_PHASE_BOUND;
 __sync_lock_test_and_set(&reservation_state,RES_LIVE);
 BT_HOOK(4);
 return 0;
fail:
 return finish_construction_failure(a,e,out);
}

static int bt_owner_unexpected_frame(void *cookie,const struct i9100_bt_frame *frame)
{
 struct i9100_bt_platform_owner *a=(struct i9100_bt_platform_owner *)cookie;
 if(!a||a->self!=(uintptr_t)a||!frame||!frame->bytes||!frame->length)return I9100_BT_OWNER_FAULT;
 __sync_add_and_fetch(&a->unexpected_frames,1U);
 return 0;
}

int i9100_bt_platform_owner_start(struct i9100_bt_platform_owner_handle *h)
{
 BT_HOOK(5);
 int ae=admission_begin();if(ae)return ae;
 int e=0;
 struct i9100_bt_platform_owner *a=qualify(h,&e);
 if(!a){admission_end();return e;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_BT_OWNER_BUSY;}
 if(a->phase==I9100_BT_OWNER_PHASE_LIVE){__sync_lock_test_and_set(&a->op_busy,0U);admission_end();return 0;}
 if(a->phase!=I9100_BT_OWNER_PHASE_BOUND){__sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_BT_OWNER_OWNER;}
 /* bounded refusals: no reviewed controller firmware, no verified baud or
  * clock, no LPO declaration - the owner refuses rather than derives. */
 if(!a->claims.board_data_reviewed||!a->evidence.hcd||!a->evidence.hcd_bytes||
   a->evidence.hcd_bytes>I9100_BT_HCD_MAX){
  __sync_add_and_fetch(&a->bounded_refusals,1U);
  __sync_add_and_fetch(&a->missing_hcd_refusals,1U);
  __sync_lock_test_and_set(&a->op_busy,0U);
  admission_end();return I9100_BT_OWNER_REFUSED;
 }
 if(!a->claims.verified_uart_clock_hz||!a->claims.baud){
  __sync_add_and_fetch(&a->bounded_refusals,1U);
  __sync_add_and_fetch(&a->missing_baud_refusals,1U);
  __sync_lock_test_and_set(&a->op_busy,0U);
  admission_end();return I9100_BT_OWNER_REFUSED;
 }
 if(a->claims.lpo_declared!=1){
  __sync_add_and_fetch(&a->bounded_refusals,1U);
  __sync_add_and_fetch(&a->missing_lpo_refusals,1U);
  __sync_lock_test_and_set(&a->op_busy,0U);
  admission_end();return I9100_BT_OWNER_REFUSED;
 }
 /* acquire the shared radio domain: the first acquirer takes the single
  * WSA WIRELESS lease and opens the native radio; a Wi-Fi owner sharing
  * the domain simply refcounts. No lock is held across these blocking
  * calls - the admission hold is the lifecycle guard. */
 e=i9100_radio_share_acquire(1,(struct i9100_peripheral_native *)a->parent_hold.context,
   &a->evidence.supply,(int)a->claims.eur_u1_verified,a->evidence.wsa,&a->share);
 if(e){remember_error(a,e);__sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_BT_OWNER_PROVIDER;}
 a->share_acquired=1;
 BT_HOOK(6);
 struct i9100_bt_worker_profile profile;
 memset(&profile,0,sizeof(profile));
 profile.controller.board_data_reviewed=a->claims.board_data_reviewed;
 profile.controller.ram_base=a->claims.ram_base;
 profile.controller.ram_bytes=a->claims.ram_bytes;
 profile.controller.launch_address=a->claims.launch_address;
 profile.controller.timeout_ms=a->claims.timeout_ms;
 memcpy(profile.controller.hcd_sha256,a->claims.hcd_sha256,32);
 memcpy(profile.controller.factory_bdaddr_hci,a->claims.factory_bdaddr_hci,6);
 profile.controller.rom=a->claims.rom;
 profile.controller.patched=a->claims.patched;
 profile.verified_uart_clock_hz=a->claims.verified_uart_clock_hz;
 profile.poll_us=1000;
 profile.fraction=(enum i9100_uart_fraction)a->claims.fraction;
 profile.allow_host_reset=0;
 profile.allow_baud_change=0;
 struct i9100_radio_native *radio=0;
 e=i9100_radio_share_radio(a->share,&radio);
 if(e){remember_error(a,e);goto start_fail;}
 /* hold the BT role power before the host open (worker create opens the
  * UART exactly once per physical power generation); power is released only
  * after the worker is destroyed. Power-on is a blocking sequence, so it
  * runs outside any lock - the admission hold is the lifecycle guard. */
 e=i9100_radio_native_set_power(radio,I9100_RADIO_BT,1);
 if(e){remember_error(a,e);e=I9100_BT_OWNER_PROVIDER;goto start_fail;}
 a->radio=radio;
 a->bt_powered=1;
 /* integrity uses the kernel BCM firmware sha256 primitive; the output
  * sink honestly counts frames instead of dropping them silently - the
  * platform owner has no HCI consumer, so any delivered frame is unexpected
  * and visible in the status counters. */
 struct i9100_bcm_fw_integrity integrity;
 integrity.cookie=0;integrity.sha256=i9100_bcm_fw_kernel_sha256;
 struct i9100_bt_output output;
 output.cookie=a;output.receive=bt_owner_unexpected_frame;
 a->unexpected_frames=0;
 e=i9100_bt_worker_create(1,radio,&profile,a->evidence.hcd,a->evidence.hcd_bytes,&integrity,&output,&a->worker);
 if(e){remember_error(a,e);e=I9100_BT_OWNER_PROVIDER;goto start_fail;}
 a->worker_created=1;
 BT_HOOK(7);
 e=i9100_bt_worker_start(a->worker);
 if(e){remember_error(a,e);e=I9100_BT_OWNER_IO;goto start_fail;}
 a->worker_started=1;
 a->phase=I9100_BT_OWNER_PHASE_LIVE;
 BT_HOOK(8);
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return 0;
start_fail:
 if(a->worker_created){
  (void)i9100_bt_worker_destroy(&a->worker);
  if(!a->worker)a->worker_created=0;
 }
 if(a->bt_powered&&a->radio){
  if(!i9100_radio_native_set_power(a->radio,I9100_RADIO_BT,0)){a->bt_powered=0;a->radio=0;}
 }
 if(a->share_acquired&&a->share){
  if(!i9100_radio_share_release(&a->share))a->share_acquired=0;
 }
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return e;
}

int i9100_bt_platform_owner_stop(struct i9100_bt_platform_owner_handle *h)
{
 int ae=admission_begin();if(ae)return ae;
 int e=0;
 struct i9100_bt_platform_owner *a=qualify(h,&e);
 if(!a){admission_end();return e;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_BT_OWNER_BUSY;}
 if(a->phase!=I9100_BT_OWNER_PHASE_LIVE||!a->worker_started){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_BT_OWNER_OWNER;
 }
 /* stop is a full quiesce back to BOUND, not a pause: the radio-native
  * contract permits exactly one UART open epoch per physical BT power
  * generation, so a restart requires a fresh power generation. The stop
  * therefore destroys the host (worker) strictly before releasing the
  * role power and shared radio domain, mirroring the close order; start
  * rebuilds them cleanly without leaking a share handle. */
 e=i9100_bt_worker_stop(a->worker);
 a->worker_started=0;
 if(e){remember_error(a,e);__sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_BT_OWNER_IO;}
 __sync_lock_test_and_set(&a->worker_created,0U);
 for(unsigned spin=0;spin<1000000U&&__sync_fetch_and_add(&a->worker_reads,0);spin++);
 e=i9100_bt_worker_destroy(&a->worker);
 if(e){if(a->worker)__sync_lock_test_and_set(&a->worker_created,1U);remember_error(a,e);__sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_BT_OWNER_IO;}
 if(a->bt_powered){
  e=i9100_radio_native_set_power(a->radio,I9100_RADIO_BT,0);
  if(e){remember_error(a,e);__sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_BT_OWNER_IO;}
  a->bt_powered=0;a->radio=0;
 }
 if(a->share_acquired){
  e=i9100_radio_share_release(&a->share);
  if(e){remember_error(a,e);__sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_BT_OWNER_IO;}
  a->share_acquired=0;
 }
 a->phase=I9100_BT_OWNER_PHASE_BOUND;
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return 0;
}

int i9100_bt_platform_owner_status(struct i9100_bt_platform_owner_handle *h,struct i9100_bt_owner_status *s)
{
 if(!s)return I9100_BT_OWNER_ARGUMENT;
 memset(s,0,sizeof(*s));
 int ae=admission_begin();if(ae)return ae;
 int e=0;
 struct i9100_bt_platform_owner *a=qualify(h,&e);
 if(!a){admission_end();return e;}
 s->phase=a->phase;
 s->generation=a->generation;
 s->radio_shared=a->share_acquired;
 s->worker_created=a->worker_created;
 s->worker_started=a->worker_started;
 s->bounded_refusals=a->bounded_refusals;
 s->missing_hcd_refusals=a->missing_hcd_refusals;
 s->missing_baud_refusals=a->missing_baud_refusals;
 s->missing_lpo_refusals=a->missing_lpo_refusals;
 s->error=a->error;
 s->cleanup_error=a->cleanup_error;
 __sync_add_and_fetch(&a->worker_reads,1U);
 if(__sync_fetch_and_add(&a->worker_created,0)&&a->worker)
  i9100_bt_worker_status(a->worker,&s->worker);
 __sync_sub_and_fetch(&a->worker_reads,1U);
 s->boot_ready=s->worker.ready;
 s->boot_fault=s->worker.fault;
 admission_end();
 return 0;
}

int i9100_bt_platform_owner_close(struct i9100_bt_platform_owner_handle *h)
{
 BT_HOOK(9);
 int e=0;
 struct i9100_bt_platform_owner *a=qualify(h,&e);
 if(!a)return e;
 uint32_t prev=__sync_fetch_and_add(&reservation_state,0);
 uint32_t restore;
 if(prev==RES_LIVE){
  if(__sync_val_compare_and_swap(&reservation_state,RES_LIVE,RES_CLOSING)!=RES_LIVE)
   return I9100_BT_OWNER_BUSY;
  restore=RES_LIVE;
 }else if(prev==RES_FAILED){
  if(__sync_val_compare_and_swap(&reservation_state,RES_FAILED,RES_CLOSING)!=RES_FAILED)
   return I9100_BT_OWNER_BUSY;
  restore=RES_FAILED;
 }else return I9100_BT_OWNER_BUSY;
 uint32_t prev_phase=a->phase;
 a->phase=I9100_BT_OWNER_PHASE_CLOSING;
 for(unsigned spin=0;spin<1000000U&&__sync_fetch_and_add(&admission_holds,0);spin++);
 if(__sync_fetch_and_add(&admission_holds,0)){
  a->phase=prev_phase;
  __sync_lock_test_and_set(&reservation_state,restore);
  return I9100_BT_OWNER_BUSY;
 }
 int cleanup=cleanup_resources(a);
 if(cleanup){
  remember_error(a,cleanup);
  a->cleanup_error=cleanup;
  a->phase=I9100_BT_OWNER_PHASE_FAILED;
  __sync_lock_test_and_set(&reservation_state,RES_FAILED);
  return cleanup;
 }
 __sync_lock_test_and_set(&reservation_owner,0);
 __sync_lock_test_and_set(&reservation_state,RES_FREE);
 clear_handle(h);
 IOFree(a,sizeof(*a));
 BT_HOOK(10);
 return 0;
}
