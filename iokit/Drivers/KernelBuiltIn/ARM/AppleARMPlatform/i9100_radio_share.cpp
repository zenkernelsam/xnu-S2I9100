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
 struct i9100_peripheral_native *parent;
 struct i9100_wireless_supply_arbiter_handle *wsa; /* integrator-owned storage, never copied: the handle is self-referential */
 struct i9100_wsa_lease_token lease;
 uint32_t lease_live,radio_open,closing;
 int32_t error,cleanup_error;
};
struct i9100_radio_share {
 uintptr_t self;
 struct share_domain *domain;
 uint32_t generation;
 volatile uint32_t live;
};

enum {DOM_FREE=0,DOM_OPEN=1,DOM_CLOSING=2,DOM_OPENING=3};
static volatile uint32_t dom_meta_lock;
static volatile uint32_t dom_state;
static volatile uint32_t dom_refcount;
static volatile uint32_t dom_generation;
static volatile struct share_domain *dom_ptr;
static volatile uint32_t dom_holds;

static void meta_lock(void)
{while(!__sync_bool_compare_and_swap(&dom_meta_lock,0U,1U));}
static void meta_unlock(void)
{__sync_lock_test_and_set(&dom_meta_lock,0U);}

int i9100_radio_share_acquire(int enabled,struct i9100_peripheral_native *parent,
 const struct i9100_radio_supply *supply,int eur_u1_verified,
 struct i9100_wireless_supply_arbiter_handle *wsa,struct i9100_radio_share **out)
{
 RS_HOOK(1);
 if(!out||!wsa)return I9100_RADIO_SHARE_ARGUMENT;
 *out=0;
 if(enabled!=1)return I9100_RADIO_SHARE_DISABLED;
 struct i9100_radio_share *h=(struct i9100_radio_share *)IOMalloc(sizeof(*h));
 if(!h)return I9100_RADIO_SHARE_IO;
 memset(h,0,sizeof(*h));
 for(unsigned wait_spins=0;wait_spins<100000U;wait_spins++){
  meta_lock();
  uint32_t st=dom_state;
  if(st==DOM_OPEN&&dom_refcount>0U){
   struct share_domain *dom=(struct share_domain *)dom_ptr;
   if(!dom||dom->self!=(uintptr_t)dom||eur_u1_verified!=1||dom->parent!=parent||dom->wsa!=wsa){
    meta_unlock();
    IOFree(h,sizeof(*h));
    return I9100_RADIO_SHARE_ARGUMENT;
   }
   dom_refcount++;
   uint32_t gen=dom_generation;
   meta_unlock();
   h->self=(uintptr_t)h;h->domain=dom;h->generation=gen;h->live=1U;
   *out=h;
   return 0;
  }
  if(st==DOM_OPENING){
   meta_unlock();
   continue;
  }
  if(st!=DOM_FREE){
   meta_unlock();
   IOFree(h,sizeof(*h));
   return I9100_RADIO_SHARE_BUSY;
  }
  dom_state=DOM_OPENING;
  meta_unlock();
  /* first acquirer builds the domain: WSA wireless lease first, then the
   * native radio open - the rail is borrowed before any GPIO is touched. */
  struct share_domain *dom=(struct share_domain *)IOMalloc(sizeof(*dom));
  if(!dom){
   meta_lock();dom_state=DOM_FREE;meta_unlock();
   IOFree(h,sizeof(*h));
   return I9100_RADIO_SHARE_IO;
  }
  memset(dom,0,sizeof(*dom));
  dom->self=(uintptr_t)dom;
  dom->parent=parent;
  int e=i9100_wireless_supply_arbiter_acquire(wsa,I9100_WSA_LEASE_WIRELESS,&dom->lease);
  if(e){
   IOFree(dom,sizeof(*dom));
   meta_lock();dom_state=DOM_FREE;meta_unlock();
   IOFree(h,sizeof(*h));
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
   meta_lock();dom_state=DOM_FREE;meta_unlock();
   IOFree(h,sizeof(*h));
   return I9100_RADIO_SHARE_PROVIDER;
  }
  dom->radio_open=1;
  meta_lock();
  uint32_t gen=dom_generation+1U;
  if(!gen)gen=1U;
  dom_generation=gen;
  dom_ptr=dom;
  dom_refcount=1U;
  dom_state=DOM_OPEN;
  meta_unlock();
  h->self=(uintptr_t)h;h->domain=dom;h->generation=gen;h->live=1U;
  *out=h;
  RS_HOOK(2);
  return 0;
 }
 IOFree(h,sizeof(*h));
 return I9100_RADIO_SHARE_BUSY;
}

static struct share_domain *qualify_hold(struct i9100_radio_share *h)
{
 if(!h||h->self!=(uintptr_t)h)return 0;
 meta_lock();
 if(__sync_fetch_and_add(&h->live,0)!=1U||dom_state!=DOM_OPEN||
    h->generation!=dom_generation||!dom_ptr||h->domain!=(struct share_domain *)dom_ptr||
    dom_ptr->self!=(uintptr_t)dom_ptr){
  meta_unlock();
  return 0;
 }
 struct share_domain *dom=(struct share_domain *)dom_ptr;
 __sync_add_and_fetch(&dom_holds,1U);
 meta_unlock();
 return dom;
}

int i9100_radio_share_radio(struct i9100_radio_share *h,struct i9100_radio_native **out)
{
 if(!out)return I9100_RADIO_SHARE_ARGUMENT;
 *out=0;
 struct share_domain *dom=qualify_hold(h);
 if(!dom)return I9100_RADIO_SHARE_OWNER;
 int rc=(!dom->radio_open||!dom->radio)?I9100_RADIO_SHARE_OWNER:0;
 if(!rc)*out=dom->radio;
 __sync_sub_and_fetch(&dom_holds,1U);
 return rc;
}

int i9100_radio_share_status(struct i9100_radio_share *h,struct i9100_radio_share_status *s)
{
 if(!s)return I9100_RADIO_SHARE_ARGUMENT;
 memset(s,0,sizeof(*s));
 struct share_domain *dom=qualify_hold(h);
 if(!dom)return I9100_RADIO_SHARE_OWNER;
 s->open=__sync_fetch_and_add(&dom_state,0)==DOM_OPEN;
 s->refcount=__sync_fetch_and_add(&dom_refcount,0);
 s->generation=__sync_fetch_and_add(&dom_generation,0);
 s->radio_open=dom->radio_open;
 s->lease_live=dom->lease_live;
 s->closing=dom->closing;
 s->error=dom->error;
 s->cleanup_error=dom->cleanup_error;
 __sync_sub_and_fetch(&dom_holds,1U);
 return 0;
}

int i9100_radio_share_release(struct i9100_radio_share **hp)
{
 RS_HOOK(3);
 if(!hp||!*hp)return I9100_RADIO_SHARE_ARGUMENT;
 struct i9100_radio_share *h=*hp;
 if(h->self!=(uintptr_t)h)return I9100_RADIO_SHARE_OWNER;
 if(!__sync_bool_compare_and_swap(&h->live,1U,0U))return I9100_RADIO_SHARE_OWNER;
 meta_lock();
 struct share_domain *dom=(struct share_domain *)dom_ptr;
 if(!dom||dom->self!=(uintptr_t)dom||h->domain!=dom||h->generation!=dom_generation||!dom_refcount){
  meta_unlock();
  return I9100_RADIO_SHARE_OWNER;
 }
 if(dom_refcount>1U){
  dom_refcount--;
  meta_unlock();
  h->self=0;h->domain=0;h->generation=0;
  IOFree(h,sizeof(*h));
  *hp=0;
  return 0;
 }
 if(dom_state!=DOM_OPEN){
  __sync_lock_test_and_set(&h->live,1U);
  meta_unlock();
  return I9100_RADIO_SHARE_BUSY;
 }
 dom_state=DOM_CLOSING;
 dom_refcount=0U;
 dom->closing=1;
 meta_unlock();
 /* last reference tears down the domain. Reverse debt order: native radio
  * close first, WSA lease release only after the radio is confirmed down.
  * Any failure restores the refcount and keeps the caller handle alive so
  * the teardown can be retried - the domain is never orphaned. */
 for(unsigned spin=0;spin<1000000U&&__sync_fetch_and_add(&dom_holds,0);spin++);
 if(__sync_fetch_and_add(&dom_holds,0)){
  meta_lock();
  dom->closing=0;
  dom_refcount=1U;
  dom_state=DOM_OPEN;
  __sync_lock_test_and_set(&h->live,1U);
  meta_unlock();
  return I9100_RADIO_SHARE_BUSY;
 }
 int e=0;
 if(dom->radio_open){
  e=i9100_radio_native_close(&dom->radio);
  if(e){
   dom->error=e;
   dom->cleanup_error=e;
   meta_lock();
   dom->closing=0;
   dom_refcount=1U;
   dom_state=DOM_OPEN;
   __sync_lock_test_and_set(&h->live,1U);
   meta_unlock();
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
   meta_lock();
   dom->closing=0;
   dom_refcount=1U;
   dom_state=DOM_OPEN;
   __sync_lock_test_and_set(&h->live,1U);
   meta_unlock();
   return re;
  }
  dom->lease_live=0;
 }
 meta_lock();
 dom_ptr=0;
 dom_state=DOM_FREE;
 meta_unlock();
 dom->self=0;
 IOFree(dom,sizeof(*dom));
 h->self=0;h->domain=0;h->generation=0;
 IOFree(h,sizeof(*h));
 *hp=0;
 RS_HOOK(4);
 return 0;
}
