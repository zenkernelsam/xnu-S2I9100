/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_radio_share.h"
#include <IOKit/IOLib.h>
#include <machine/machine_routines.h>
#include <string.h>
#ifdef I9100_RADIO_SHARE_MODEL_HOOK
extern "C" void i9100_radio_share_model_hook(int);
#define RS_HOOK(p) i9100_radio_share_model_hook(p)
#else
#define RS_HOOK(p) ((void)0)
#endif

struct share_domain {
 uintptr_t self;
 struct i9100_radio_native *radio;
 struct i9100_wireless_supply_arbiter_handle *wsa; /* integrator-owned storage, never copied: the handle is self-referential */
 struct i9100_wsa_lease_token lease;
 uint32_t lease_live,radio_open,closing;
 int32_t error,cleanup_error;
};
struct i9100_radio_share {
 uintptr_t self;
 struct share_domain *domain;
 uint32_t generation;
};

enum {DOM_FREE=0,DOM_OPEN=1,DOM_CLOSING=2};
static volatile uint32_t dom_state;
static volatile uint32_t dom_refcount;
static volatile uint32_t dom_generation;
static volatile struct share_domain *dom_ptr;

int i9100_radio_share_acquire(int enabled,struct i9100_peripheral_native *parent,
 const struct i9100_radio_supply *supply,int eur_u1_verified,
 struct i9100_wireless_supply_arbiter_handle *wsa,struct i9100_radio_share **out)
{
 RS_HOOK(1);
 if(!out||!wsa)return I9100_RADIO_SHARE_ARGUMENT;
 *out=0;
 if(enabled!=1)return I9100_RADIO_SHARE_DISABLED;
 for(;;){
  uint32_t st=__sync_fetch_and_add(&dom_state,0);
  if(st==DOM_OPEN){
   __sync_add_and_fetch(&dom_refcount,1U);
   if(__sync_fetch_and_add(&dom_state,0)!=DOM_OPEN){
    __sync_sub_and_fetch(&dom_refcount,1U);
    continue;
   }
   uint32_t gen=__sync_fetch_and_add(&dom_generation,0);
   struct share_domain *dom=(struct share_domain *)__sync_fetch_and_add(&dom_ptr,0);
   if(!dom||dom->self!=(uintptr_t)dom){__sync_sub_and_fetch(&dom_refcount,1U);continue;}
   struct i9100_radio_share *h=(struct i9100_radio_share *)IOMalloc(sizeof(*h));
   if(!h){__sync_sub_and_fetch(&dom_refcount,1U);return I9100_RADIO_SHARE_IO;}
   h->self=(uintptr_t)h;h->domain=dom;h->generation=gen;
   *out=h;
   return 0;
  }
  if(st==DOM_CLOSING)return I9100_RADIO_SHARE_BUSY;
  if(!__sync_bool_compare_and_swap(&dom_state,DOM_FREE,DOM_CLOSING))continue;
  /* first acquirer builds the domain: WSA wireless lease first, then the
   * native radio open - the rail is borrowed before any GPIO is touched. */
  struct share_domain *dom=(struct share_domain *)IOMalloc(sizeof(*dom));
  if(!dom){__sync_lock_test_and_set(&dom_state,DOM_FREE);return I9100_RADIO_SHARE_IO;}
  memset(dom,0,sizeof(*dom));
  dom->self=(uintptr_t)dom;
  int e=i9100_wireless_supply_arbiter_acquire(wsa,I9100_WSA_LEASE_WIRELESS,&dom->lease);
  if(e){
   IOFree(dom,sizeof(*dom));
   __sync_lock_test_and_set(&dom_state,DOM_FREE);
   return e==I9100_WSA_REFUSED?I9100_RADIO_SHARE_REFUSED:I9100_RADIO_SHARE_PROVIDER;
  }
  dom->lease_live=1;
  dom->wsa=wsa;
  e=i9100_radio_native_open(enabled,parent,supply,eur_u1_verified,&dom->radio);
  if(e){
   dom->error=e;
   dom->lease_live=0;
   (void)i9100_wireless_supply_arbiter_release(wsa,&dom->lease,I9100_WSA_CAUSE_STOP);
   IOFree(dom,sizeof(*dom));
   __sync_lock_test_and_set(&dom_state,DOM_FREE);
   return I9100_RADIO_SHARE_PROVIDER;
  }
  dom->radio_open=1;
  uint32_t gen=__sync_add_and_fetch(&dom_generation,1U);
  if(!gen)gen=__sync_add_and_fetch(&dom_generation,1U);
  __sync_lock_test_and_set(&dom_ptr,dom);
  __sync_lock_test_and_set(&dom_refcount,1U);
  struct i9100_radio_share *h=(struct i9100_radio_share *)IOMalloc(sizeof(*h));
  if(!h){
   /* handle allocation failure after the domain is live: tear the domain
    * back down in reverse order rather than leaking an ownerless radio. */
   i9100_radio_native_close(&dom->radio);
   dom->lease_live=0;
   (void)i9100_wireless_supply_arbiter_release(dom->wsa?dom->wsa:wsa,&dom->lease,I9100_WSA_CAUSE_STOP);
   IOFree(dom,sizeof(*dom));
   __sync_lock_test_and_set(&dom_ptr,0);
   __sync_lock_test_and_set(&dom_refcount,0U);
   __sync_lock_test_and_set(&dom_state,DOM_FREE);
   return I9100_RADIO_SHARE_IO;
  }
  h->self=(uintptr_t)h;h->domain=dom;h->generation=gen;
  *out=h;
  __sync_lock_test_and_set(&dom_state,DOM_OPEN);
  RS_HOOK(2);
  return 0;
 }
}

static struct share_domain *qualify(struct i9100_radio_share *h)
{
 if(!h||h->self!=(uintptr_t)h)return 0;
 if(h->generation!=__sync_fetch_and_add(&dom_generation,0))return 0;
 struct share_domain *dom=h->domain;
 if(!dom||dom!=(struct share_domain *)__sync_fetch_and_add(&dom_ptr,0))return 0;
 if(dom->self!=(uintptr_t)dom)return 0;
 return dom;
}

int i9100_radio_share_radio(struct i9100_radio_share *h,struct i9100_radio_native **out)
{
 if(!out)return I9100_RADIO_SHARE_ARGUMENT;
 *out=0;
 struct share_domain *dom=qualify(h);
 if(!dom)return I9100_RADIO_SHARE_OWNER;
 if(!dom->radio_open||!dom->radio)return I9100_RADIO_SHARE_OWNER;
 *out=dom->radio;
 return 0;
}

int i9100_radio_share_status(struct i9100_radio_share *h,struct i9100_radio_share_status *s)
{
 if(!s)return I9100_RADIO_SHARE_ARGUMENT;
 memset(s,0,sizeof(*s));
 struct share_domain *dom=qualify(h);
 if(!dom)return I9100_RADIO_SHARE_OWNER;
 s->open=__sync_fetch_and_add(&dom_state,0)==DOM_OPEN;
 s->refcount=__sync_fetch_and_add(&dom_refcount,0);
 s->generation=__sync_fetch_and_add(&dom_generation,0);
 s->radio_open=dom->radio_open;
 s->lease_live=dom->lease_live;
 s->closing=dom->closing;
 s->error=dom->error;
 s->cleanup_error=dom->cleanup_error;
 return 0;
}

int i9100_radio_share_release(struct i9100_radio_share **hp)
{
 RS_HOOK(3);
 if(!hp||!*hp)return I9100_RADIO_SHARE_ARGUMENT;
 struct i9100_radio_share *h=*hp;
 struct share_domain *dom=qualify(h);
 if(!dom)return I9100_RADIO_SHARE_OWNER;
 uint32_t left=__sync_sub_and_fetch(&dom_refcount,1U);
 if(left){
  /* not the last reference: the handle dies, the domain lives on. */
  h->self=0;h->domain=0;h->generation=0;
  IOFree(h,sizeof(*h));
  *hp=0;
  return 0;
 }
 /* last reference tears down the domain. Reverse debt order: native radio
  * close first, WSA lease release only after the radio is confirmed down.
  * Any failure restores the refcount and keeps the caller handle alive so
  * the teardown can be retried - the domain is never orphaned. */
 for(;;){
  uint32_t st=__sync_fetch_and_add(&dom_state,0);
  if(st!=DOM_OPEN){
   __sync_add_and_fetch(&dom_refcount,1U);
   return I9100_RADIO_SHARE_BUSY;
  }
  if(__sync_bool_compare_and_swap(&dom_state,DOM_OPEN,DOM_CLOSING))break;
 }
 dom->closing=1;
 int e=0;
 if(dom->radio_open){
  e=i9100_radio_native_close(&dom->radio);
  if(e){
   dom->error=e;
   dom->cleanup_error=e;
   dom->closing=0;
   __sync_lock_test_and_set(&dom_refcount,1U);
   __sync_lock_test_and_set(&dom_state,DOM_OPEN);
   return e;
  }
  dom->radio_open=0;
 }
 if(dom->lease_live){
  /* the token is self-referential: releasing a copy would fail the
   * arbiter's self-validation, and a successful release zeroes the original
   * storage - which is exactly the lease_liveness bookkeeping we need. */
  int re=i9100_wireless_supply_arbiter_release(dom->wsa,&dom->lease,I9100_WSA_CAUSE_STOP);
  if(re){
   dom->cleanup_error=re;
   dom->closing=0;
   __sync_lock_test_and_set(&dom_refcount,1U);
   __sync_lock_test_and_set(&dom_state,DOM_OPEN);
   return re;
  }
  dom->lease_live=0;
 }
 __sync_lock_test_and_set(&dom_ptr,0);
 dom->self=0;
 IOFree(dom,sizeof(*dom));
 __sync_lock_test_and_set(&dom_state,DOM_FREE);
 h->self=0;h->domain=0;h->generation=0;
 IOFree(h,sizeof(*h));
 *hp=0;
 RS_HOOK(4);
 return 0;
}
