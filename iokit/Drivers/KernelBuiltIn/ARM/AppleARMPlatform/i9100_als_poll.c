/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_als_poll.h"
#include <string.h>
static int span_ok(const void *p,size_t n,size_t a)
{uintptr_t u=(uintptr_t)p;return p&&n&&!(u&(a-1))&&u<=~(uintptr_t)0-n;}
static int covers(uintptr_t base,uint32_t bytes,const void *p,size_t n)
{uintptr_t u=(uintptr_t)p;return bytes&&n<=bytes&&u>=base&&u-base<=(uintptr_t)bytes-n;}
static int xover(const void *a,size_t an,const void *b,size_t bn)
{uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;return x<y+bn&&y<x+an;}
/* non-NULL cookie requires a real declared parent; NULL keeps exact 0/0 */
static int cookie_ok(const void *c,uintptr_t base,uint32_t bytes)
{if(!c)return !base&&!bytes;
 return base&&bytes&&!(base&(sizeof(void*)-1))&&base<=~(uintptr_t)0-bytes&&
        !((uintptr_t)c&(sizeof(void*)-1))&&covers(base,bytes,c,1);}
static int io_parent_ok(const struct i9100_cm3663_io *io)
{return cookie_ok(io->cookie,io->parent_base,io->parent_bytes);}
/* an argument region may not alias the poll object or the caller io's
 * declared parent extent */
static int arg_clean(const struct i9100_als_poll *p,const void *u,size_t n)
{return !xover(u,n,p,sizeof(*p))&&
        !xover(u,n,(const void*)p->io.parent_base,p->io.parent_bytes);}
static struct i9100_als_poll *live(void *c,int *err)
{
 struct i9100_als_poll *p=c;*err=I9100_ALS_POLL_ARGUMENT;
 if(!p||!span_ok(p,sizeof(*p),_Alignof(struct i9100_als_poll))||
    p->self!=(uintptr_t)p)return 0;
 *err=I9100_ALS_POLL_BUSY; /* reentry inside any callback is deflected, not illegal */
 if(p->busy)return 0;
 p->busy=1;*err=0;return p;
}
static int first_error(struct i9100_als_poll *p,int e)
{if(!p->last_error)p->last_error=e;return e;}
int i9100_als_poll_init(struct i9100_als_poll *p,
                        const struct i9100_cm3663_io *io,
                        const struct i9100_cm3663_profile *profile,
                        const struct i9100_als_poll_config *cfg)
{
 if(!span_ok(p,sizeof(*p),_Alignof(struct i9100_als_poll))||
    !span_ok(io,sizeof(*io),_Alignof(struct i9100_cm3663_io))||
    !span_ok(profile,sizeof(*profile),_Alignof(struct i9100_cm3663_profile))||
    !span_ok(cfg,sizeof(*cfg),_Alignof(struct i9100_als_poll_config)))
  return I9100_ALS_POLL_ARGUMENT;
 if(xover(p,sizeof(*p),io,sizeof(*io))||xover(p,sizeof(*p),profile,sizeof(*profile))||
    xover(p,sizeof(*p),cfg,sizeof(*cfg))||xover(io,sizeof(*io),profile,sizeof(*profile))||
    xover(io,sizeof(*io),cfg,sizeof(*cfg))||xover(profile,sizeof(*profile),cfg,sizeof(*cfg)))
  return I9100_ALS_POLL_ARGUMENT;
 if(p->self==(uintptr_t)p){
  if(p->busy)return I9100_ALS_POLL_BUSY;
  if(p->state!=I9100_ALS_POLL_S_UNBOUND||p->sched_on||p->dev.owner||
     p->initialized)return I9100_ALS_POLL_ARGUMENT;
 }
 if(!io->transfer||!io->claim||!io->release||!io->now_ns||!io->delay_us||
    !io->owner_acquire||!io->owner_release||!io->owner_check||!io_parent_ok(io))
  return I9100_ALS_POLL_ARGUMENT;
 /* the io object, profile and config must all live OUTSIDE the io's own
  * declared parent extent - ANY byte overlap (full containment or a
  * partial intersection) is rejected before a single poll byte is
  * written */
 if(io->parent_bytes&&
    (xover((const void*)io->parent_base,io->parent_bytes,io,sizeof(*io))||
     xover((const void*)io->parent_base,io->parent_bytes,profile,sizeof(*profile))||
     xover((const void*)io->parent_base,io->parent_bytes,cfg,sizeof(*cfg))))
  return I9100_ALS_POLL_ARGUMENT;
 /* the bridge's declared parent may never cover the poll's device */
 if(io->parent_bytes&&xover((const void*)io->parent_base,io->parent_bytes,p,sizeof(*p)))
  return I9100_ALS_POLL_ARGUMENT;
 if(profile->schema!=I9100_CM3663_SCHEMA||profile->variant!=I9100_CM3663_U1_PROFILE||
    cfg->schema!=I9100_ALS_POLL_SCHEMA||cfg->stall_max>I9100_ALS_POLL_STALL_MAX)
  return I9100_ALS_POLL_ARGUMENT;
 memset(p,0,sizeof(*p));
 p->io=*io;p->cfg=*cfg;
 if(!p->cfg.stall_max)p->cfg.stall_max=I9100_ALS_POLL_STALL_DEFAULT;
 int e=i9100_cm3663_init(&p->dev,&p->io,profile);
 if(e)return I9100_ALS_POLL_ARGUMENT;
 p->self=(uintptr_t)p;p->initialized=1;p->state=I9100_ALS_POLL_S_BOUND;
 return 0;
}
int i9100_als_poll_start(struct i9100_als_poll *p,int enabled)
{
 int re;if(!(p=live(p,&re)))return re; /* busy first: reentry is BUSY even for 0 */
 int e;
 if(enabled==0){p->busy=0;return I9100_ALS_POLL_DISABLED;} /* opt-out, zero I/O */
 if(enabled!=1){p->busy=0;return I9100_ALS_POLL_ARGUMENT;}
 if(p->state==I9100_ALS_POLL_S_RUNNING)e=0;               /* idempotent */
 else if(p->state!=I9100_ALS_POLL_S_BOUND)e=I9100_ALS_POLL_STATE;
 else{
  e=i9100_cm3663_enable(&p->dev,1);
  if(!e){p->state=I9100_ALS_POLL_S_RUNNING;p->sched_on=1;}
  else{p->state=I9100_ALS_POLL_S_FAULTED;first_error(p,e);e=I9100_ALS_POLL_IO;}
 }
 p->busy=0;return e;
}
int i9100_als_poll_step(struct i9100_als_poll *p)
{
 int re;if(!(p=live(p,&re)))return re;
 int e;
 if(p->state!=I9100_ALS_POLL_S_RUNNING){e=I9100_ALS_POLL_STATE;goto out;}
 {
  struct i9100_cm3663_sample s;
  int r=i9100_cm3663_sample(&p->dev,&s);
  if(!r){
   if(p->qcount==I9100_ALS_POLL_CAPACITY){
    p->qhead=(p->qhead+1)%I9100_ALS_POLL_CAPACITY;
    if(p->dropped<UINT32_MAX)p->dropped++;
   }else p->qcount++;
   p->queue[(p->qhead+p->qcount-1)%I9100_ALS_POLL_CAPACITY]=s;
   if(p->enqueued<UINT32_MAX)p->enqueued++;
   p->stall_count=0;p->stalled_since=p->stall_last=0;e=0;
  }else if(r==I9100_CM3663_PENDING){p->stall_count=0;p->stalled_since=p->stall_last=0;e=I9100_ALS_POLL_PENDING;}
  else if(r==I9100_CM3663_BUSY){
   if(p->stall_count<UINT32_MAX)p->stall_count++;
   uint64_t now=p->io.now_ns(p->io.cookie);
   /* the extra BUSY read joins the same chain: a rollback vs the last
    * read is a deterministic clock fault, not a resettable stall */
   if(p->stall_count>1&&now<p->stall_last){
    p->state=I9100_ALS_POLL_S_FAULTED;p->sched_on=0;
    e=first_error(p,I9100_ALS_POLL_IO);goto out;
   }
   if(p->stall_count==1)p->stalled_since=now;
   p->stall_last=now;
   int bound=p->stall_count>=p->cfg.stall_max;
   /* bounded persistence only; a backward/frozen clock can never fake a
    * timeout and never makes the bound infinite */
   if(!bound&&p->cfg.stall_ns&&p->stall_count>1&&now>=p->stalled_since&&
      now-p->stalled_since>=p->cfg.stall_ns)bound=1;
   if(bound){
    p->state=I9100_ALS_POLL_S_FAULTED;p->sched_on=0;p->stalled=1;
    e=first_error(p,I9100_ALS_POLL_STALL);
   }else e=I9100_ALS_POLL_BUSY;
  }else{
   p->state=I9100_ALS_POLL_S_FAULTED;p->sched_on=0;
   e=first_error(p,r);e=I9100_ALS_POLL_IO;
  }
 }
out:p->busy=0;return e;
}
int i9100_als_poll_read(struct i9100_als_poll *p,struct i9100_cm3663_sample *out,
                        uint32_t capacity,uint32_t *received)
{
 if(!span_ok(p,sizeof(*p),_Alignof(struct i9100_als_poll))||p->self!=(uintptr_t)p||
    !span_ok(received,sizeof(*received),_Alignof(uint32_t))||
    capacity>I9100_ALS_POLL_CAPACITY||
    (capacity&&!span_ok(out,(size_t)capacity*sizeof(*out),_Alignof(struct i9100_cm3663_sample)))||
    (!out&&capacity))
  return I9100_ALS_POLL_ARGUMENT;
 if(!arg_clean(p,out,(size_t)capacity*sizeof(*out))||
    !arg_clean(p,received,sizeof(*received))||xover(out,(size_t)capacity*sizeof(*out),received,sizeof(*received)))
  return I9100_ALS_POLL_ARGUMENT;
 if(p->busy)return I9100_ALS_POLL_BUSY;
 uint32_t n=capacity<p->qcount?capacity:p->qcount;
 for(uint32_t i=0;i<n;i++)
  out[i]=p->queue[(p->qhead+i)%I9100_ALS_POLL_CAPACITY];
 p->qhead=(p->qhead+n)%I9100_ALS_POLL_CAPACITY;p->qcount-=n;
 *received=n;return 0;
}
int i9100_als_poll_status(const struct i9100_als_poll *p,
                          struct i9100_als_poll_status *o)
{
 if(!span_ok(p,sizeof(*p),_Alignof(struct i9100_als_poll))||
    !span_ok(o,sizeof(*o),_Alignof(struct i9100_als_poll_status))||
    xover(p,sizeof(*p),o,sizeof(*o)))
  return I9100_ALS_POLL_ARGUMENT;
 if(p->self!=(uintptr_t)p){
  memset(o,0,sizeof(*o));o->host_state=I9100_ALS_POLL_HOST_UNKNOWN;
  o->state=I9100_ALS_POLL_S_UNBOUND;return 0;
 }
 if(!arg_clean(p,o,sizeof(*o)))return I9100_ALS_POLL_ARGUMENT;
 if(p->busy)return I9100_ALS_POLL_BUSY;
 memset(o,0,sizeof(*o));
 o->state=p->state;o->busy=p->busy;o->sched_on=p->sched_on;
 o->stalled=p->stalled;o->stall_count=p->stall_count;
 o->queue_depth=p->qcount;o->enqueued=p->enqueued;o->dropped=p->dropped;
 o->host_state=I9100_ALS_POLL_HOST_UNKNOWN; /* poll never observes host debt */
 o->host_owned_by_poll=0;
 o->device_state=p->dev.state;o->device_enabled=p->dev.enabled;
 o->device_owner=p->dev.owner;o->device_sequence=p->dev.sequence;
 o->device_last_error=p->dev.last_error;o->device_cleanup_error=p->dev.cleanup_error;
 o->last_error=p->last_error;
 return 0;
}
int i9100_als_poll_stop(struct i9100_als_poll *p)
{
 int re;if(!(p=live(p,&re)))return re;
 int e;
 if(p->state==I9100_ALS_POLL_S_CLOSED)e=0;               /* idempotent */
 else if(p->state!=I9100_ALS_POLL_S_BOUND&&p->state!=I9100_ALS_POLL_S_RUNNING&&
         p->state!=I9100_ALS_POLL_S_FAULTED)e=I9100_ALS_POLL_STATE;
 else{
  p->sched_on=0; /* scheduling stops before the device close attempt */
  e=i9100_cm3663_close(&p->dev);
  if(!e){p->state=I9100_ALS_POLL_S_CLOSED;}
  else{p->state=I9100_ALS_POLL_S_FAULTED;first_error(p,e);e=I9100_ALS_POLL_IO;}
 }
 p->busy=0;return e;
}
int i9100_als_poll_destroy(struct i9100_als_poll *p)
{
 if(!span_ok(p,sizeof(*p),_Alignof(struct i9100_als_poll))||
    p->self!=(uintptr_t)p)return I9100_ALS_POLL_ARGUMENT;
 if(p->busy)return I9100_ALS_POLL_BUSY;
 if(p->state==I9100_ALS_POLL_S_UNBOUND)return 0;          /* idempotent */
 if(p->sched_on||!p->dev.closed||p->dev.owner)
  return I9100_ALS_POLL_STATE; /* live protocol/debt objects are never dropped */
 /* retire, don't erase: self stays valid so destroy is idempotent and
  * queue/last_error/device evidence stays readable; a fresh init still
  * has to pass every lifecycle gate before it may rewrite the object */
 p->initialized=0;p->state=I9100_ALS_POLL_S_UNBOUND;
 return 0;
}
