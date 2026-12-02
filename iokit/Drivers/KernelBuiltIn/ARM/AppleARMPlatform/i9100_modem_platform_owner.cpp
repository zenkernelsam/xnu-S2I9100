/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_modem_platform_owner.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <machine/machine_routines.h>
#include <string.h>

#ifndef I9100_MODEM_OWNER_GENERATION_LIMIT
#define I9100_MODEM_OWNER_GENERATION_LIMIT 0xffffff00U
#endif
#ifdef I9100_MODEM_OWNER_MODEL_HOOK
extern "C" void i9100_modem_owner_model_hook(int);
#define MODEM_HOOK(n) i9100_modem_owner_model_hook(n)
#else
#define MODEM_HOOK(n) ((void)0)
#endif

enum {RES_FREE=0,RES_BUILDING=1,RES_LIVE=2,RES_CLOSING=3,RES_FAILED=4};
static volatile uint32_t reservation_state;
static volatile uint32_t reservation_generation;
static volatile uint32_t next_generation;
static volatile struct i9100_modem_platform_owner *reservation_owner;
static volatile uint32_t admission_holds;

#ifdef I9100_MODEM_OWNER_MODEL_HOOK
extern "C" void i9100_modem_owner_model_force_generation_exhausted(void)
{__sync_lock_test_and_set(&next_generation,I9100_MODEM_OWNER_GENERATION_LIMIT);}
#endif

struct i9100_modem_platform_owner {
 uintptr_t self;
 IOService *platform;
 struct i9100_modem_owner_evidence evidence;
 struct i9100_modem_owner_claims claims;
 struct i9100_hsic_host_maps hsic_maps_copy;
 uint32_t has_hsic_maps;
 struct i9100_native_parent_hold parent_hold;
 i9100_usb_phy_shared_native *phy;
 struct i9100_hsic_host_res hsic_res;
 i9100_hsic_host_native *hsic;
 i9100_ehci_host_native *ehci;
 i9100_usb_enum_native *en;
 i9100_usb_device_broker_native *broker;
 i9100_sipc4_transport_native *sipc4;
 i9100_modem_cp_native *cp;
 struct i9100_usb_enum_result enum_result;
 uint32_t generation,phase;
 uint32_t platform_retained,evidence_pinned,parent_borrowed;
 uint32_t phy_open,hsic_res_held,hsic_open,ehci_open;
 uint32_t enum_open,broker_open,sipc4_open,cp_open;
 uint32_t close_stage;
 volatile uint32_t op_busy,en_reads;
 int32_t error,cleanup_error;
};

static int admission_begin(void)
{
 __sync_add_and_fetch(&admission_holds,1U);
 uint32_t state=__sync_fetch_and_add(&reservation_state,0);
 if(state==RES_LIVE)return 0;
 __sync_sub_and_fetch(&admission_holds,1U);
 return state==RES_FREE?I9100_MODEM_OWNER_OWNER:I9100_MODEM_OWNER_BUSY;
}
static void admission_end(void)
{__sync_sub_and_fetch(&admission_holds,1U);}

static void clear_handle(struct i9100_modem_platform_owner_handle *h)
{if(h)memset(h,0,sizeof(*h));}

static void remember_error(struct i9100_modem_platform_owner *a,int e)
{if(a&&!a->error)a->error=e;}

static struct i9100_modem_platform_owner *qualify(
 struct i9100_modem_platform_owner_handle *h,int *error)
{
 if(!h||((uintptr_t)h&(_Alignof(struct i9100_modem_platform_owner_handle)-1U))){
  *error=I9100_MODEM_OWNER_ARGUMENT;return 0;}
 struct i9100_modem_platform_owner *a=(struct i9100_modem_platform_owner *)
  __sync_fetch_and_add(&reservation_owner,0);
 if(h->self!=(uintptr_t)h||h->owner!=a||!a||a->self!=(uintptr_t)a||
    h->owned!=1U||!h->generation||h->generation!=a->generation||
    h->generation!=__sync_fetch_and_add(&reservation_generation,0)){
  *error=I9100_MODEM_OWNER_OWNER;return 0;}
 return a;
}

static int validate_claims(const struct i9100_modem_owner_claims *c)
{
 if(!c||c->abi!=I9100_MODEM_OWNER_CLAIMS_ABI||c->size<sizeof(*c))
  return I9100_MODEM_OWNER_PROVIDER;
 if(c->board_data_reviewed!=1U||c->hsic_wiring_reviewed!=1U||
    c->usbotg_shared_reviewed!=1U||c->eur_u1_verified!=1U)
  return I9100_MODEM_OWNER_PROVIDER;
 if(c->hsic_port!=I9100_MODEM_OWNER_HSIC_PORT)
  return I9100_MODEM_OWNER_REFUSED;
 if(c->sipc4_version!=40U&&c->sipc4_version!=41U&&c->sipc4_version!=42U)
  return I9100_MODEM_OWNER_REFUSED;
 if(c->sipc4_aligned>1U)
  return I9100_MODEM_OWNER_PROVIDER;
 if(c->enum_deadline_us<10000U||c->enum_deadline_us>5000000U)
  return I9100_MODEM_OWNER_PROVIDER;
 return 0;
}

static int validate_evidence(const struct i9100_modem_owner_evidence *ev)
{
 if(!ev||ev->abi!=I9100_MODEM_OWNER_EVIDENCE_ABI||ev->size<sizeof(*ev)||
    ev->ready!=1U||!ev->claims||!ev->cookie||
    !ev->pin||!ev->check||!ev->release)
  return I9100_MODEM_OWNER_PROVIDER;
 return 0;
}

/* Strict reverse teardown of the 7-layer chain.
 * CRITICAL ORDERING:
 *   cp -> sipc4 -> broker -> en -> ehci -> hsic
 *   -> ONLY if hsic_close succeeded: phy_hsic_put
 *   -> ONLY if hsic_res_held == 0: phy_close
 * Never forces usbotg bit13 off (shared with CDC via usb_phy_shared_native). */
static int teardown_live(struct i9100_modem_platform_owner *a)
{
 int e=0;
 if(a->cp_open&&a->cp){
  a->close_stage=1;
  int rc=i9100_modem_cp_native_close(&a->cp);
  if(rc&&!e)e=rc;
  if(!rc&&!a->cp)a->cp_open=0;
 }
 if(a->sipc4_open&&a->sipc4){
  a->close_stage=2;
  int rc=i9100_sipc4_transport_native_close(&a->sipc4);
  if(rc&&!e)e=rc;
  if(!rc&&!a->sipc4)a->sipc4_open=0;
 }
 if(a->broker_open&&a->broker){
  a->close_stage=3;
  int rc=i9100_usb_device_broker_native_close(&a->broker);
  if(rc&&!e)e=rc;
  if(!rc&&!a->broker)a->broker_open=0;
 }
 if(a->enum_open&&a->en){
  a->close_stage=4;
  __sync_lock_test_and_set(&a->enum_open,0U);
  for(unsigned spin=0;spin<1000000U&&__sync_fetch_and_add(&a->en_reads,0);spin++);
  int rc=i9100_usb_enum_native_close(&a->en);
  if(rc){
   if(a->en)__sync_lock_test_and_set(&a->enum_open,1U);
   if(!e)e=rc;
  }
 }
 if(a->ehci_open&&a->ehci){
  a->close_stage=5;
  int rc=i9100_ehci_host_native_close(&a->ehci);
  if(rc&&!e)e=rc;
  if(!rc&&!a->ehci)a->ehci_open=0;
 }
 if(a->hsic_open&&a->hsic){
  a->close_stage=6;
  int rc=i9100_hsic_host_native_close(&a->hsic);
  if(rc&&!e)e=rc;
  if(!rc&&!a->hsic)a->hsic_open=0;
 }
 /* hsic_put is legal ONLY after hsic_host_native_close has succeeded */
 if(!a->hsic_open&&!a->hsic&&a->hsic_res_held&&a->phy){
  a->close_stage=7;
  int rc=i9100_usb_phy_shared_native_hsic_put(a->phy,&a->hsic_res);
  if(rc&&!e)e=rc;
  if(!rc)a->hsic_res_held=0;
 }
 if(!a->hsic_res_held&&a->phy_open&&a->phy){
  a->close_stage=8;
  int rc=i9100_usb_phy_shared_native_close(&a->phy);
  if(rc&&!e)e=rc;
  if(!rc&&!a->phy)a->phy_open=0;
 }
 if(e)a->cleanup_error=e;
 return e;
}

int i9100_modem_platform_owner_open(int enabled,IOService *platform,
 const struct i9100_modem_owner_evidence *ev,
 struct i9100_modem_platform_owner_handle *out)
{
 MODEM_HOOK(1);
 if(!out||((uintptr_t)out&(_Alignof(struct i9100_modem_platform_owner_handle)-1U)))
  return I9100_MODEM_OWNER_ARGUMENT;
 if(enabled!=1)return I9100_MODEM_OWNER_DISABLED;
 if(!platform||!ml_get_interrupts_enabled())return I9100_MODEM_OWNER_ARGUMENT;
 if(!__sync_bool_compare_and_swap(&reservation_state,RES_FREE,RES_BUILDING))
  return I9100_MODEM_OWNER_BUSY;
 if(out->self||out->owner||out->generation||out->owned){
  __sync_lock_test_and_set(&reservation_state,RES_FREE);return I9100_MODEM_OWNER_BUSY;}
 if(!ev){__sync_lock_test_and_set(&reservation_state,RES_FREE);return I9100_MODEM_OWNER_PROVIDER;}
 struct i9100_modem_owner_evidence captured=*ev;
 int e=validate_evidence(&captured);
 if(e){__sync_lock_test_and_set(&reservation_state,RES_FREE);return e;}
 e=validate_claims(captured.claims);
 if(e){__sync_lock_test_and_set(&reservation_state,RES_FREE);return e;}
 if(__sync_fetch_and_add(&next_generation,0)>=I9100_MODEM_OWNER_GENERATION_LIMIT){
  __sync_lock_test_and_set(&reservation_state,RES_FREE);return I9100_MODEM_OWNER_EXHAUSTED;}
 struct i9100_modem_platform_owner *a=(struct i9100_modem_platform_owner *)IOMalloc(sizeof(*a));
 if(!a){__sync_lock_test_and_set(&reservation_state,RES_FREE);return I9100_MODEM_OWNER_IO;}
 memset(a,0,sizeof(*a));
 a->self=(uintptr_t)a;
 a->phase=I9100_MODEM_OWNER_PHASE_BUILDING;
 a->evidence=captured;
 memcpy(&a->claims,captured.claims,sizeof(a->claims));
 a->evidence.claims=&a->claims;
 if(captured.hsic_maps){
  a->hsic_maps_copy=*captured.hsic_maps;
  a->has_hsic_maps=1;
  a->evidence.hsic_maps=&a->hsic_maps_copy;
 }
 a->platform=platform;
 platform->retain();
 a->platform_retained=1;
 uint32_t generation=__sync_add_and_fetch(&next_generation,1U);
 if(!generation)generation=__sync_add_and_fetch(&next_generation,1U);
 a->generation=generation;
 e=a->evidence.pin(a->evidence.cookie);
 if(e){e=I9100_MODEM_OWNER_PROVIDER;goto fail;}
 a->evidence_pinned=1;
 e=a->evidence.check(a->evidence.cookie,&a->claims);
 if(e){e=I9100_MODEM_OWNER_PROVIDER;goto fail;}
 e=i9100_peripheral_parent_borrow(&a->parent_hold);
 if(e){e=I9100_MODEM_OWNER_OWNER;goto fail;}
 a->parent_borrowed=1;
 if(!a->parent_hold.context){e=I9100_MODEM_OWNER_OWNER;goto fail;}
 /* open stops at BOUND: zero PHY, zero HSIC, zero EHCI, zero CP contact. */
 a->phase=I9100_MODEM_OWNER_PHASE_BOUND;
 out->self=(uintptr_t)out;out->owner=a;out->generation=generation;out->owned=1;
 __sync_lock_test_and_set(&reservation_generation,generation);
 __sync_lock_test_and_set(&reservation_owner,a);
 __sync_lock_test_and_set(&reservation_state,RES_LIVE);
 MODEM_HOOK(2);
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
 return e?e:I9100_MODEM_OWNER_IO;
}

int i9100_modem_platform_owner_start(struct i9100_modem_platform_owner_handle *h)
{
 MODEM_HOOK(3);
 int ae=admission_begin();if(ae)return ae;
 int error=0;
 struct i9100_modem_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_MODEM_OWNER_BUSY;}
 if(a->phase==I9100_MODEM_OWNER_PHASE_LIVE){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return 0;}
 if(!__sync_bool_compare_and_swap(&a->phase,I9100_MODEM_OWNER_PHASE_BOUND,I9100_MODEM_OWNER_PHASE_BUILDING)){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_MODEM_OWNER_BUSY;}
 a->cleanup_error=0;
 memset(&a->enum_result,0,sizeof(a->enum_result));
 struct i9100_peripheral_native *parent=(struct i9100_peripheral_native *)a->parent_hold.context;
 int e=i9100_usb_phy_shared_native_open(1,parent,1,a->evidence.cmu_window,&a->phy);
 if(e){if(a->phy)a->phy_open=1;goto fail;}
 a->phy_open=1;
 if(a->evidence.irq_status){
  e=i9100_usb_phy_shared_native_irq_status(a->phy,a->evidence.irq_status,a->evidence.irq_cookie);
  if(e)goto fail;
 }
 memset(&a->hsic_res,0,sizeof(a->hsic_res));
 e=i9100_usb_phy_shared_native_hsic_res(a->phy,&a->hsic_res);
 if(e)goto fail;
 a->hsic_res_held=1;
 e=i9100_hsic_host_native_open(1,parent,1,a->has_hsic_maps?&a->hsic_maps_copy:0,&a->hsic_res,&a->hsic);
 if(e){if(a->hsic)a->hsic_open=1;goto fail;}
 a->hsic_open=1;
 e=i9100_hsic_host_native_enable(a->hsic);
 if(e)goto fail;
 e=i9100_ehci_host_native_open(1,parent,a->hsic,1,&a->ehci);
 if(e){if(a->ehci)a->ehci_open=1;goto fail;}
 a->ehci_open=1;
 e=i9100_ehci_host_native_enable(a->ehci);
 if(e)goto fail;
 e=i9100_usb_enum_native_open(1,a->ehci,&a->en);
 if(e){if(a->en)a->enum_open=1;goto fail;}
 a->enum_open=1;
 e=i9100_usb_enum_native_enumerate(a->en,a->claims.hsic_port,a->claims.enum_deadline_us);
 if(e)goto fail;
 e=i9100_usb_enum_native_result(a->en,&a->enum_result);
 if(e)goto fail;
 /* Explicitly refuse modem boot ROM (058b:0041) and maintenance CDC (0525:a4a7):
  * never download firmware, never fabricate AT/SIM/ONLINE replies. */
 if((a->enum_result.vid==0x058bU&&a->enum_result.pid==0x0041U)||
    (a->enum_result.vid==0x0525U&&a->enum_result.pid==0xa4a7U)){
  e=I9100_MODEM_OWNER_REFUSED;
  goto fail;
 }
 e=i9100_usb_device_broker_native_open(1,a->en,&a->broker);
 if(e){if(a->broker)a->broker_open=1;goto fail;}
 a->broker_open=1;
 e=i9100_sipc4_transport_native_open(1,a->broker,a->claims.sipc4_version,
  (int)a->claims.sipc4_aligned,(uintptr_t)a,&a->sipc4);
 if(e){if(a->sipc4)a->sipc4_open=1;goto fail;}
 a->sipc4_open=1;
 e=i9100_modem_cp_native_open(1,parent,1,&a->cp);
 if(e){if(a->cp)a->cp_open=1;goto fail;}
 a->cp_open=1;
 a->phase=I9100_MODEM_OWNER_PHASE_LIVE;
 MODEM_HOOK(4);
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return 0;
fail:
 remember_error(a,e);
 (void)teardown_live(a);
 a->phase=I9100_MODEM_OWNER_PHASE_FAILED;
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return (e==I9100_MODEM_OWNER_REFUSED)?I9100_MODEM_OWNER_REFUSED:I9100_MODEM_OWNER_IO;
}

int i9100_modem_platform_owner_en_snapshot(
 struct i9100_modem_platform_owner_handle *h,struct i9100_en_snapshot *snap)
{
 if(!snap)return I9100_MODEM_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;
 int error=0;
 struct i9100_modem_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 __sync_add_and_fetch(&a->en_reads,1U);
 if(!__sync_fetch_and_add(&a->enum_open,0)||!a->en){
  __sync_sub_and_fetch(&a->en_reads,1U);
  admission_end();
  return I9100_MODEM_OWNER_OWNER;
 }
 int rc=i9100_usb_enum_native_borrow(a->en);
 if(rc){
  __sync_sub_and_fetch(&a->en_reads,1U);
  admission_end();
  return I9100_MODEM_OWNER_BUSY;
 }
 struct i9100_usb_enum *core=i9100_usb_enum_native_core(a->en);
 int s=core?i9100_cp_session_en_snapshot(1,core,snap):I9100_MODEM_OWNER_OWNER;
 i9100_usb_enum_native_unborrow(a->en);
 __sync_sub_and_fetch(&a->en_reads,1U);
 admission_end();
 return s?I9100_MODEM_OWNER_IO:0;
}

int i9100_modem_platform_owner_stop(struct i9100_modem_platform_owner_handle *h)
{
 MODEM_HOOK(5);
 int ae=admission_begin();if(ae)return ae;
 int error=0;
 struct i9100_modem_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 if(!__sync_bool_compare_and_swap(&a->op_busy,0U,1U)){admission_end();return I9100_MODEM_OWNER_BUSY;}
 if(a->phase==I9100_MODEM_OWNER_PHASE_BOUND){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return 0;}
 if(a->phase!=I9100_MODEM_OWNER_PHASE_LIVE&&a->phase!=I9100_MODEM_OWNER_PHASE_FAILED){
  __sync_lock_test_and_set(&a->op_busy,0U);admission_end();return I9100_MODEM_OWNER_BUSY;}
 a->phase=I9100_MODEM_OWNER_PHASE_CLOSING;
 a->cleanup_error=0;
 int te=teardown_live(a);
 a->phase=te?I9100_MODEM_OWNER_PHASE_FAILED:I9100_MODEM_OWNER_PHASE_BOUND;
 MODEM_HOOK(6);
 __sync_lock_test_and_set(&a->op_busy,0U);
 admission_end();
 return te?I9100_MODEM_OWNER_FAULT:0;
}

int i9100_modem_platform_owner_status(
 struct i9100_modem_platform_owner_handle *h,struct i9100_modem_owner_status *st)
{
 if(!st)return I9100_MODEM_OWNER_ARGUMENT;
 int ae=admission_begin();if(ae)return ae;
 int error=0;
 struct i9100_modem_platform_owner *a=qualify(h,&error);
 if(!a){admission_end();return error;}
 memset(st,0,sizeof(*st));
 st->phase=a->phase;
 st->generation=a->generation;
 st->evidence_pinned=a->evidence_pinned;
 st->parent_borrowed=a->parent_borrowed;
 st->phy_open=a->phy_open;
 st->hsic_res_held=a->hsic_res_held;
 st->hsic_open=a->hsic_open;
 st->ehci_open=a->ehci_open;
 st->enum_open=__sync_fetch_and_add(&a->enum_open,0);
 st->broker_open=a->broker_open;
 st->sipc4_open=a->sipc4_open;
 st->cp_open=a->cp_open;
 st->close_stage=a->close_stage;
 st->enum_vid=a->enum_result.vid;
 st->enum_pid=a->enum_result.pid;
 st->error=a->error;
 st->cleanup_error=a->cleanup_error;
 admission_end();
 return 0;
}

int i9100_modem_platform_owner_close(struct i9100_modem_platform_owner_handle *h)
{
 MODEM_HOOK(7);
 int error=0;
 struct i9100_modem_platform_owner *a=qualify(h,&error);
 if(!a)return error;
 uint32_t prev=__sync_fetch_and_add(&reservation_state,0);
 uint32_t restore;
 if(prev==RES_LIVE){
  if(__sync_val_compare_and_swap(&reservation_state,RES_LIVE,RES_CLOSING)!=RES_LIVE)
   return I9100_MODEM_OWNER_BUSY;
  restore=RES_LIVE;
 }else if(prev==RES_FAILED){
  if(__sync_val_compare_and_swap(&reservation_state,RES_FAILED,RES_CLOSING)!=RES_FAILED)
   return I9100_MODEM_OWNER_BUSY;
  restore=RES_FAILED;
 }else return I9100_MODEM_OWNER_BUSY;
 uint32_t prev_phase=a->phase;
 a->phase=I9100_MODEM_OWNER_PHASE_CLOSING;
 for(unsigned spin=0;spin<1000000U&&__sync_fetch_and_add(&admission_holds,0);spin++);
 if(__sync_fetch_and_add(&admission_holds,0)){
  a->phase=prev_phase;
  __sync_lock_test_and_set(&reservation_state,restore);
  return I9100_MODEM_OWNER_BUSY;
 }
 a->cleanup_error=0;
 int e=teardown_live(a);
 if(e){
  a->phase=I9100_MODEM_OWNER_PHASE_FAILED;
  __sync_lock_test_and_set(&reservation_state,RES_FAILED);
  return I9100_MODEM_OWNER_FAULT;
 }
 if(a->parent_borrowed){
  a->close_stage=9;
  int pe=i9100_peripheral_parent_release(&a->parent_hold);
  if(pe){
   a->cleanup_error=pe;
   a->phase=I9100_MODEM_OWNER_PHASE_FAILED;
   __sync_lock_test_and_set(&reservation_state,RES_FAILED);
   return I9100_MODEM_OWNER_FAULT;
  }
  a->parent_borrowed=0;
 }
 if(a->evidence_pinned){
  a->close_stage=10;
  int ee=a->evidence.release(a->evidence.cookie);
  if(ee){
   a->cleanup_error=ee;
   a->phase=I9100_MODEM_OWNER_PHASE_FAILED;
   __sync_lock_test_and_set(&reservation_state,RES_FAILED);
   return I9100_MODEM_OWNER_FAULT;
  }
  a->evidence_pinned=0;
 }
 if(a->platform_retained){
  a->close_stage=11;
  a->platform->release();
  a->platform_retained=0;
 }
 __sync_lock_test_and_set(&reservation_owner,0);
 __sync_lock_test_and_set(&reservation_generation,0);
 __sync_lock_test_and_set(&reservation_state,RES_FREE);
 clear_handle(h);
 IOFree(a,sizeof(*a));
 MODEM_HOOK(8);
 return 0;
}
