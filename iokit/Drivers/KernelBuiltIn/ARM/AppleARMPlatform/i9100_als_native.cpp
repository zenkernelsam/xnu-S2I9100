/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_als_native.h"
#include "i9100_gpio_view_native.h"
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <machine/machine_routines.h>
#include <string.h>
struct i9100_als_native_serial {   /* complete A-window cookie object */
 IOLock *lock;                    /* opaque IOKit object; never an extent parent */
 unsigned held;
};
struct i9100_als_native {
 struct i9100_als_native_serial serial;   /* serial.parent covers only this */
 struct i9100_i2c_split_pins pins;
 struct i9100_i2c_timing timing;          /* cookie = view.cookie = whole c */
 struct i9100_i2c_split_extent sextent;   /* the view's exact three extents */
 struct i9100_i2c_gpio_split split;
 struct i9100_cm3663_bus bus;             /* cio.parent covers only this */
 struct i9100_cm3663_io cio;
 struct i9100_cm3663_profile profile;
 struct i9100_als_poll poll;
 struct i9100_native_parent_hold hold;
 struct i9100_gpio_view view;
 IOLock *a_lock;
 uintptr_t self;
 uint32_t state,phase,busy;
 uint32_t hold_up,lock_up,split_up,bus_up,poll_up;
 int32_t last_error,cleanup_error;
};
static bool xover(uintptr_t a,size_t an,uintptr_t b,size_t bn)
{return a>~(uintptr_t)0-an||b>~(uintptr_t)0-bn||(a+an>b&&b+bn>a);}
static int map_error(int e)
{
 if(!e)return 0;
 switch(e){
 case I9100_GPIO_ARGUMENT:case I9100_I2C_ARGUMENT:
 case I9100_CM3663_ARGUMENT:case I9100_ALS_POLL_ARGUMENT:
  return I9100_ALSN_ARGUMENT;
 case I9100_GPIO_BUSY:case I9100_I2C_BUSY:
 case I9100_CM3663_BUSY:case I9100_ALS_POLL_BUSY:return I9100_ALSN_BUSY;
 case I9100_GPIO_DISABLED:case I9100_CM3663_DISABLED:
 case I9100_ALS_POLL_DISABLED:return I9100_ALSN_DISABLED;
 case I9100_ALS_POLL_CLOSED:return I9100_ALSN_CLOSED;
 case I9100_CM3663_STATE:case I9100_ALS_POLL_STATE:return I9100_ALSN_STATE;
 case I9100_GPIO_EXHAUSTED:return I9100_ALSN_EXHAUSTED;
 default:return I9100_ALSN_IO;}
}
static int serial_lock(void *cookie)
{
 i9100_als_native_serial *a=(i9100_als_native_serial *)cookie;
 if(!a||!a->lock||!ml_get_interrupts_enabled())return 1;
 if(!IOLockTryLock(a->lock))return 1;
 a->held++;return 0;
}
static void serial_unlock(void *cookie)
{
 i9100_als_native_serial *a=(i9100_als_native_serial *)cookie;
 if(!a||!a->lock||!a->held)return;
 a->held--;IOLockUnlock(a->lock);
}
static int stick(i9100_als_native *n,int e)
{ /* the first cleanup failure is preserved, never overwritten */
 if(e&&!n->cleanup_error)n->cleanup_error=e;
 return e;
}
/* Fixed-order bounded teardown shared by create unwind and destroy.
 * Prerequisite stages run strictly before their dependents and a
 * failed stage STOPS the chain: poll protocol close -> bridge close ->
 * split close/destroy -> poll retire -> no callbacks -> hold_put ->
 * lock free -> IOFree. Every incomplete stage is attempted at most
 * once per call; a retry skips completed stages via the *_up flags and
 * the real public terminal states (poll.dev.closed, poll.state,
 * bus/split states - the unassigned poll.closed field is never a
 * witness). A failure keeps the object, its parent hold and the A lock
 * so the surviving protocol debts stay reachable; nothing is ever
 * force-freed. Returns 0 only when every stage is complete. */
static int cleanup(i9100_als_native *n)
{
 int e;
 if(n->poll_up&&(n->poll.state!=(uint32_t)I9100_ALS_POLL_S_CLOSED||
    !n->poll.dev.closed)){
  if((e=map_error(i9100_als_poll_stop(&n->poll))))return stick(n,e);
 }
 if(n->bus_up){
  if(n->bus.state==(unsigned)I9100_CBUS_UNBOUND)n->bus_up=0;
  else if(!(e=i9100_cm3663_bus_close(&n->bus)))n->bus_up=0;
  else return stick(n,map_error(e));
 }
 if(n->split_up){
  if(n->split.state!=(unsigned)I9100_I2C_SPLIT_OFF&&
     (e=map_error(i9100_i2c_split_close(&n->split))))return stick(n,e);
  if((e=i9100_i2c_split_destroy(&n->split)))return stick(n,map_error(e));
  n->split_up=0;
 }
 if(n->poll_up){
  if(!(e=i9100_als_poll_destroy(&n->poll)))n->poll_up=0;
  else return stick(n,map_error(e));
 }
 if(n->hold_up){
  if(!(e=i9100_peripheral_native_hold_put(&n->hold)))n->hold_up=0;
  else return stick(n,map_error(e));
 }
 if(n->lock_up){
  if(n->serial.held)return stick(n,I9100_ALSN_IO);
  IOLockFree(n->a_lock);n->a_lock=0;n->serial.lock=0;n->lock_up=0;
 }
 return 0;
}
static int gate(i9100_als_native *n)
{
 if(!n||!ml_get_interrupts_enabled()||
    ((uintptr_t)n&(alignof(i9100_als_native)-1U))||
    (uintptr_t)n>~(uintptr_t)0-sizeof(*n)||
    n->self!=(uintptr_t)n)return I9100_ALSN_ARGUMENT;
 return n->busy?I9100_ALSN_BUSY:0;
}
int i9100_als_native_create(int enabled,i9100_peripheral_native *parent,
 const i9100_als_native_config *cfg,i9100_als_native **out)
{
 if(enabled==0)return I9100_ALSN_DISABLED;
 if(enabled!=1||!ml_get_interrupts_enabled())return I9100_ALSN_ARGUMENT;
 /* Pure pre-publish validation: nothing below may create debt before
  * every output is proven publishable. */
 if(!out||!cfg||!parent||
    ((uintptr_t)out&(alignof(i9100_als_native *)-1U))||
    ((uintptr_t)cfg&(alignof(struct i9100_als_native_config)-1U))||
    (uintptr_t)out>~(uintptr_t)0-sizeof(*out)||
    (uintptr_t)cfg>~(uintptr_t)0-sizeof(*cfg)||
    *out||xover((uintptr_t)out,sizeof(*out),(uintptr_t)cfg,sizeof(*cfg)))
  return I9100_ALSN_ARGUMENT;
 /* Publication eligibility is proven BEFORE any allocation or hold can
  * create debt: only the native TU knows the real parent sizeof, so an
  * out/cfg anywhere inside the parent domain is refused right here with
  * zero hold, zero allocation and the parent's bytes untouched. */
 if(i9100_peripheral_native_span_check(parent,out,sizeof(*out))||
    i9100_peripheral_native_span_check(parent,cfg,sizeof(*cfg)))
  return I9100_ALSN_ARGUMENT;
 int publishable=1; /* out proven outside the parent domain pre-debt */
 if(cfg->schema!=I9100_ALS_NATIVE_SCHEMA||
    cfg->profile.schema!=I9100_CM3663_SCHEMA||
    cfg->profile.variant!=I9100_CM3663_U1_PROFILE||
    cfg->poll.schema!=I9100_ALS_POLL_SCHEMA||
    cfg->poll.stall_max>I9100_ALS_POLL_STALL_MAX||
    cfg->pins.sda_bank>=I9100_GPIO_BANKS_MAX||
    cfg->pins.scl_bank>=I9100_GPIO_BANKS_MAX||
    cfg->pins.sda_pin>7||cfg->pins.scl_pin>7||
    !cfg->half_us||cfg->half_us>100000U||
    !cfg->poll_bound||cfg->poll_bound>1024U||
    cfg->stretch_ns>10000000000ULL||
    !cfg->transfer_ns||cfg->transfer_ns>60000000000ULL)
  return I9100_ALSN_ARGUMENT;
 i9100_als_native *n=(i9100_als_native *)IOMalloc(sizeof(*n));
 if(!n)return I9100_ALSN_BUSY;
 memset(n,0,sizeof(*n));
 n->self=(uintptr_t)n;n->phase=I9100_ALSN_P_ALLOC;
 int e;
 if(i9100_peripheral_native_span_check(parent,n,sizeof(*n)))
  {e=I9100_GPIO_ARGUMENT;goto unwind;}
 e=i9100_peripheral_native_hold_get(parent,&n->hold);
 if(e)goto unwind;
 n->hold_up=1;n->phase=I9100_ALSN_P_HOLD;
 e=i9100_gpio_view_native_export(&n->hold,&n->view);
 if(e)goto unwind;
 n->phase=I9100_ALSN_P_VIEW;
 n->a_lock=IOLockAlloc();
 if(!n->a_lock){e=I9100_GPIO_BUSY;goto unwind;}
 n->serial.lock=n->a_lock;n->lock_up=1;n->phase=I9100_ALSN_P_LOCK;
 n->pins=cfg->pins;
 n->timing=(struct i9100_i2c_timing){n->view.cookie,n->view.now_ns,
  n->view.delay_us,cfg->half_us,cfg->poll_bound,
  cfg->stretch_ns,cfg->transfer_ns};
 n->sextent=(struct i9100_i2c_split_extent){n->view.broker_base,
  n->view.broker_bytes,n->view.broker_io_base,n->view.broker_io_bytes,
  n->view.cookie_base,n->view.cookie_bytes};
 n->profile=cfg->profile;
 n->cio.parent_base=(uintptr_t)&n->bus;n->cio.parent_bytes=sizeof(n->bus);
 e=i9100_i2c_split_init(&n->split,n->view.broker,&n->pins,&n->timing,&n->sextent);
 if(e)goto unwind;
 n->split_up=1;n->phase=I9100_ALSN_P_SPLIT;
 {
  struct i9100_cm3663_bus_serial serial={&n->serial,serial_lock,
   serial_unlock,(uintptr_t)&n->serial,sizeof(n->serial)};
  e=i9100_cm3663_bus_init(&n->bus,&n->split,&serial,&n->timing,&n->cio);
 }
 if(e)goto unwind;
 n->bus_up=1;n->phase=I9100_ALSN_P_BUS;
 e=i9100_als_poll_init(&n->poll,&n->cio,&n->profile,&cfg->poll);
 if(e)goto unwind;
 n->poll_up=1;n->phase=I9100_ALSN_P_BOUND;n->state=I9100_ALSN_S_BOUND;
 *out=n;return 0;
unwind:
 n->last_error=map_error(e);
 if(cleanup(n)){
  /* out was proven publishable before the first debt existed, so a
   * cleanup-pending object is always published FAULTED and reachable -
   * a retained hold/lock is never hidden behind an unwritten out. */
  if(publishable){n->state=I9100_ALSN_S_FAULTED;*out=n;return I9100_ALSN_IO;}
  return I9100_ALSN_IO;
 }
 {int me=n->last_error;IOFree(n,sizeof(*n));return me;}
}
int i9100_als_native_start(i9100_als_native *n,int enabled)
{
 int e=gate(n);if(e)return e;
 if(!enabled)return I9100_ALSN_DISABLED;
 if(enabled!=1)return I9100_ALSN_ARGUMENT;
 if(n->state!=(uint32_t)I9100_ALSN_S_BOUND&&n->state!=(uint32_t)I9100_ALSN_S_RUNNING)
  return I9100_ALSN_STATE;
 n->busy=1;e=i9100_als_poll_start(&n->poll,1);n->busy=0;
 if(!e){n->state=I9100_ALSN_S_RUNNING;n->phase=I9100_ALSN_P_RUNNING;return 0;}
 n->last_error=map_error(e);n->state=I9100_ALSN_S_FAULTED;
 return n->last_error;
}
int i9100_als_native_step(i9100_als_native *n)
{
 int e=gate(n);if(e)return e;
 if(n->state!=(uint32_t)I9100_ALSN_S_RUNNING)return I9100_ALSN_STATE;
 n->busy=1;e=i9100_als_poll_step(&n->poll);n->busy=0;
 if(e==I9100_ALS_POLL_PENDING)return 0;
 if(e==I9100_ALS_POLL_BUSY)return I9100_ALSN_BUSY;
 if(e){n->last_error=map_error(e);n->state=I9100_ALSN_S_FAULTED;return n->last_error;}
 return 0;
}
int i9100_als_native_read(i9100_als_native *n,struct i9100_cm3663_sample *out,
 uint32_t capacity,uint32_t *received)
{
 int e=gate(n);if(e)return e;
 if(!n->hold_up)return I9100_ALSN_STATE;
 /* capacity is bounded BEFORE it can multiply - a huge count can never
  * wrap the span math below (uint32 size on ARM32) */
 if(capacity>I9100_ALS_POLL_CAPACITY||(!out&&capacity)||!received)
  return I9100_ALSN_ARGUMENT;
 uint32_t bytes=capacity*sizeof(*out);
 if((capacity&&(((uintptr_t)out&(alignof(struct i9100_cm3663_sample)-1U))||
    (uintptr_t)out>~(uintptr_t)0-bytes))||
    ((uintptr_t)received&(alignof(uint32_t)-1U))||
    (uintptr_t)received>~(uintptr_t)0-sizeof(*received))
  return I9100_ALSN_ARGUMENT;
 if((capacity&&(xover((uintptr_t)out,bytes,(uintptr_t)n,sizeof(*n))||
    xover((uintptr_t)out,bytes,n->view.cookie_base,n->view.cookie_bytes)))||
    xover((uintptr_t)received,sizeof(*received),(uintptr_t)n,sizeof(*n))||
    xover((uintptr_t)received,sizeof(*received),
     n->view.cookie_base,n->view.cookie_bytes)||
    (capacity&&xover((uintptr_t)out,bytes,
     (uintptr_t)received,sizeof(*received))))
  return I9100_ALSN_ARGUMENT;
 /* a live hold knows the REAL parent domain even when the view was
  * never exported (view.* still zero): every output span must clear
  * that domain before any callback or byte can reach parent bytes */
 if(n->hold_up&&
    ((capacity&&i9100_peripheral_native_span_check(n->hold.context,
      out,bytes))||
     i9100_peripheral_native_span_check(n->hold.context,received,
      sizeof(*received))))
  return I9100_ALSN_ARGUMENT;
 n->busy=1;e=i9100_als_poll_read(&n->poll,out,capacity,received);n->busy=0;
 return map_error(e);
}
int i9100_als_native_status(i9100_als_native *n,struct i9100_als_native_status *out)
{
 int e=gate(n);if(e)return e;
 if(!out||((uintptr_t)out&(alignof(struct i9100_als_native_status)-1U))||
    (uintptr_t)out>~(uintptr_t)0-sizeof(*out)||
    xover((uintptr_t)out,sizeof(*out),(uintptr_t)n,sizeof(*n))||
    xover((uintptr_t)out,sizeof(*out),n->view.cookie_base,n->view.cookie_bytes))
  return I9100_ALSN_ARGUMENT;
 /* same live-hold rule as read: the real parent domain applies even to
  * a pre-VIEW object whose exported view extents are still zero */
 if(n->hold_up&&i9100_peripheral_native_span_check(n->hold.context,out,
    sizeof(*out)))return I9100_ALSN_ARGUMENT;
 struct i9100_als_native_status st;
 memset(&st,0,sizeof(st));
 n->busy=1;
 /* a retired stage has no live status object; its zeroed report keeps
  * valid=0/state=0 honest instead of failing the whole snapshot */
 int e1=n->split_up?i9100_i2c_split_status(&n->split,&st.split):0;
 int e2=n->bus_up?i9100_cm3663_bus_status(&n->bus,&st.bus):0;
 int e3=n->poll_up?i9100_als_poll_status(&n->poll,&st.poll):0;
 n->busy=0;
 if(e1||e2||e3)return map_error(e1?e1:(e2?e2:e3));
 st.state=n->state;st.phase=n->phase;st.busy=0;st.hold_owned=n->hold.owned;
 st.parent_children=I9100_ALSN_UNKNOWN;
 st.last_error=n->last_error;st.cleanup_error=n->cleanup_error;
 *out=st;return 0;
}
int i9100_als_native_stop(i9100_als_native *n)
{
 int e=gate(n);if(e)return e;
 if(n->state==(uint32_t)I9100_ALSN_S_CLOSED)return 0;
 if(n->state==(uint32_t)I9100_ALSN_S_UNBOUND)return I9100_ALSN_STATE;
 if(!n->poll_up)return I9100_ALSN_STATE;
 n->busy=1;e=map_error(i9100_als_poll_stop(&n->poll));n->busy=0;
 if(!e){n->state=I9100_ALSN_S_CLOSED;return 0;}
 if(!n->cleanup_error)n->cleanup_error=e;
 n->state=I9100_ALSN_S_FAULTED;return e;
}
int i9100_als_native_destroy(i9100_als_native **owner)
{
 /* IRQ first (external gate), then the owner slot itself is proven
  * aligned and non-wrapping before *owner is dereferenced at all. */
 if(!ml_get_interrupts_enabled()||!owner||
    ((uintptr_t)owner&(alignof(i9100_als_native *)-1U))||
    (uintptr_t)owner>~(uintptr_t)0-sizeof(*owner))
  return I9100_ALSN_ARGUMENT;
 i9100_als_native *n=*owner;
 if(!n)return I9100_ALSN_ARGUMENT;
 if(((uintptr_t)n&(alignof(i9100_als_native)-1U))||
    (uintptr_t)n>~(uintptr_t)0-sizeof(*n)||
    n->self!=(uintptr_t)n)return I9100_ALSN_ARGUMENT;
 /* owner may not live inside the object it frees nor inside the
  * exported parent domain - the post-free *owner=0 can then never
  * scribble on freed or foreign bytes. */
 if(xover((uintptr_t)owner,sizeof(*owner),(uintptr_t)n,sizeof(*n)))return I9100_ALSN_ARGUMENT;
 if(xover((uintptr_t)owner,sizeof(*owner),
    n->view.cookie_base,n->view.cookie_bytes))return I9100_ALSN_ARGUMENT;
 /* the exported view may be zero on a pre-VIEW object, but the live
  * hold still pins the real parent: an owner slot anywhere inside the
  * true parent domain is refused before *owner can scribble on it */
 if(n->hold_up&&i9100_peripheral_native_span_check(n->hold.context,
    owner,sizeof(*owner)))return I9100_ALSN_ARGUMENT;
 if(n->busy||n->serial.held||n->bus.window_held)return I9100_ALSN_BUSY;
 n->busy=1;
 int e=cleanup(n);
 if(e){n->state=I9100_ALSN_S_FAULTED;n->busy=0;return e;}
 n->self=0;n->state=I9100_ALSN_S_UNBOUND;n->busy=0;
 IOFree(n,sizeof(*n));*owner=0;return 0;
}
