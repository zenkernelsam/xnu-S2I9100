/* SPDX-License-Identifier: BSD-2-Clause */
#include "i9100_cm3663_bus.h"
#include <string.h>
static int span_ok(const void *p,size_t n,size_t a)
{uintptr_t u=(uintptr_t)p;return p&&n&&!(u&(a-1))&&u<=~(uintptr_t)0-n;}
static int covers(uintptr_t base,uint32_t bytes,const void *p,size_t n)
{uintptr_t u=(uintptr_t)p;return bytes&&n<=bytes&&u>=base&&u-base<=(uintptr_t)bytes-n;}
static int xover(const void *a,size_t an,const void *b,size_t bn)
{uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;return x<y+bn&&y<x+an;}
static int cookie_ok(const void *c,uintptr_t base,uint32_t bytes)
{if(!c)return !base&&!bytes;
 return base&&bytes&&!(base&(sizeof(void*)-1))&&base<=~(uintptr_t)0-bytes&&
        !((uintptr_t)c&(sizeof(void*)-1))&&covers(base,bytes,c,1);}
static int gen_verify(const struct i9100_cm3663_bus *b)
{
 const struct i9100_i2c_gpio_split *s=b->split;
 if(b->state!=I9100_CBUS_OWNED||!b->window_held||b->session!=b->gen_session||
    !s->valid||s->state!=I9100_I2C_SPLIT_OPEN||s->busy||
    s->held!=s->need||s->need!=b->gen_need)return 0;
 for(unsigned i=0;i<2;i++)if(b->gen_need&(1U<<i)){
  const struct i9100_gpio_lease *l=&s->lease[i];
  if(l!=b->gen[i].lease||!l->active||l->broker!=b->gen[i].broker||
     l->generation!=b->gen[i].generation||l->bank!=b->gen[i].bank||
     l->mask!=b->gen[i].mask)return 0;
 }
 return 1;
}
/* Snapshot every held lease in `mask` as the borrowed generation. */
static void gen_snap(struct i9100_cm3663_bus *b,unsigned mask)
{
 b->gen_need=mask;
 for(unsigned i=0;i<2;i++)if(mask&(1U<<i)){
  const struct i9100_gpio_lease *l=&b->split->lease[i];
  b->gen[i].broker=l->broker;b->gen[i].lease=l;b->gen[i].generation=l->generation;
  b->gen[i].bank=l->bank;b->gen[i].mask=l->mask;b->gen[i].active=l->active;
 }
}
/* The recorded borrow generation is still the live one on the split. */
static int gen_alive(const struct i9100_cm3663_bus *b,unsigned mask)
{
 const struct i9100_i2c_gpio_split *s=b->split;
 if(!s->valid||s->held!=mask)return 0;
 for(unsigned i=0;i<2;i++)if(mask&(1U<<i)){
  const struct i9100_gpio_lease *l=&s->lease[i];
  if(l!=b->gen[i].lease||!l->active||l->broker!=b->gen[i].broker||
     l->generation!=b->gen[i].generation||l->bank!=b->gen[i].bank||
     l->mask!=b->gen[i].mask)return 0;
 }
 return 1;
}
/* span of the exported io's declared parent extent (zeroed when UNBOUND) */
static int in_io(const struct i9100_cm3663_bus *b,const void *p,size_t n)
{return xover((const void*)b->io_base,b->io_bytes,p,n);}
/* span of any of the split's three recorded parent extents */
static int in_sext(const struct i9100_cm3663_bus *b,const void *p,size_t n)
{return xover((const void*)b->sextent.broker_base,b->sextent.broker_bytes,p,n)
    ||xover((const void*)b->sextent.broker_io_base,b->sextent.broker_io_bytes,p,n)
    ||xover((const void*)b->sextent.cookie_base,b->sextent.cookie_bytes,p,n);}
/* an argument region may not alias the bridge, the exported io's parent
 * extent, the serial parent, the split object, or the split's parents */
static int arg_clean(const struct i9100_cm3663_bus *b,const void *p,size_t n)
{return !xover(p,n,b,sizeof(*b))&&!in_io(b,p,n)
    &&!xover(p,n,(const void*)b->serial.parent_base,b->serial.parent_bytes)
    &&!xover(p,n,b->split,sizeof(*b->split))&&!in_sext(b,p,n);}
static struct i9100_cm3663_bus *thunk(void *c)
{
 struct i9100_cm3663_bus *b=c;
 if(!b||!span_ok(b,sizeof(*b),_Alignof(struct i9100_cm3663_bus))||
    b->self!=(uintptr_t)b||b->busy||b->state==I9100_CBUS_UNBOUND)return 0;
 b->busy=1;return b;
}
static int btransfer(void *c,const struct i9100_i2c_message *m,unsigned n,unsigned *done)
{
 struct i9100_cm3663_bus *b=thunk(c);
 if(!b)return I9100_I2C_BUSY;
 /* whole-range span/alias gates run before any typed read or GPIO */
 if(n!=1||!span_ok(m,sizeof(*m),_Alignof(struct i9100_i2c_message))||
    !span_ok(done,sizeof(*done),_Alignof(unsigned))||
    !arg_clean(b,m,sizeof(*m))||!arg_clean(b,done,sizeof(*done))||
    m->read>1||m->length!=1||
    !span_ok(m->bytes,1,1)||!arg_clean(b,m->bytes,1)){
  b->busy=0;return I9100_I2C_ARGUMENT;
 }
 /* approved bare-byte ALS domain only: 0x0c read, 0x11 write 0x20 or
  * read, 0x10 write 0x00/0x01 or read - nothing else reaches the bus */
 if(!(m->read?(m->address==0x0c||m->address==0x11||m->address==0x10)
             :((m->address==0x11&&m->bytes[0]==0x20)||
               (m->address==0x10&&(m->bytes[0]==0x00||m->bytes[0]==0x01))))){
  b->busy=0;return I9100_I2C_ARGUMENT;
 }
 int e;
 if(!b->window_held||!gen_verify(b)){
  e=I9100_I2C_IO;
  if(b->window_held&&b->state==I9100_CBUS_OWNED){b->host_debt=1;b->state=I9100_CBUS_PENDING;}
 }
 else{
  e=i9100_i2c_split_transfer(b->split,m,n,done);
  /* a dead host (split FAULT) keeps the debt visible; a tolerated
   * ADDRESS_NACK/data NACK leaves the borrow releasable */
  if(b->split->state==I9100_I2C_SPLIT_FAULT){b->host_debt=1;b->state=I9100_CBUS_PENDING;}
 }
 b->busy=0;return e;
}
static int bclaim(void *c)
{
 struct i9100_cm3663_bus *b=thunk(c);
 if(!b)return 1;
 int e=1;
 if(!b->window_held&&b->serial.lock&&!b->serial.lock(b->serial.cookie)){b->window_held=1;e=0;}
 b->busy=0;return e;
}
static void brelease(void *c)
{
 struct i9100_cm3663_bus *b=thunk(c);
 if(!b)return;
 if(b->window_held){b->serial.unlock(b->serial.cookie);b->window_held=0;}
 b->busy=0;
}
static uint64_t bnow(void *c)
{
 struct i9100_cm3663_bus *b=thunk(c);
 if(!b)return 0;
 uint64_t n=b->timing.now_ns(b->timing.cookie);
 b->busy=0;return n;
}
static int bdelay(void *c,uint32_t us)
{
 struct i9100_cm3663_bus *b=thunk(c);
 if(!b)return 1;
 int e=b->timing.delay_us(b->timing.cookie,us);
 b->busy=0;return e;
}
static int bowner_acquire(void *c)
{
 struct i9100_cm3663_bus *b=thunk(c);
 if(!b)return 1;
 int e=1;
 if(!b->window_held&&!b->host_debt&&
    (b->state==I9100_CBUS_BOUND||b->state==I9100_CBUS_RETURNED)){
  const struct i9100_i2c_gpio_split *s=b->split;
  if(b->session==UINT32_MAX){b->last_error=e=I9100_I2C_IO;}
  /* refuse to adopt a foreign borrow: only an open issued from a proven-
   * free OFF split may produce debt; otherwise nothing is touched */
  else if(!s->valid||s->state!=I9100_I2C_SPLIT_OFF||s->held||s->busy||
          s->lease[0].active||s->lease[1].active){b->last_error=e=I9100_I2C_IO;}
  else if(!(e=i9100_i2c_split_open(b->split))){
   b->session++;b->gen_session=b->session;gen_snap(b,b->split->need);
   b->device_session=1;b->state=I9100_CBUS_OWNED;
  }else{
   b->last_error=e;
   if(b->split->held){
    gen_snap(b,b->split->held);b->host_debt=1;b->state=I9100_CBUS_ACQUIRE_DEBT;
   }
  }
 }
 b->busy=0;return e;
}
static int bowner_release(void *c)
{
 struct i9100_cm3663_bus *b=thunk(c);
 if(!b)return 1;
 int e=I9100_I2C_IO;
 if(b->window_held&&b->state==I9100_CBUS_OWNED&&gen_verify(b)){
  e=i9100_i2c_split_close(b->split);
  if(!e&&!b->split->held){
   b->gen_need=0;b->gen_session=0;b->device_session=0;b->state=I9100_CBUS_RETURNED;
  }else{b->cleanup_error=e?e:I9100_I2C_IO;b->host_debt=1;b->state=I9100_CBUS_PENDING;}
 }else if(b->state==I9100_CBUS_OWNED){b->host_debt=1;b->state=I9100_CBUS_PENDING;}
 b->busy=0;return e;
}
static int bowner_check(void *c)
{
 struct i9100_cm3663_bus *b=thunk(c);
 if(!b)return 0;
 int q=gen_verify(b);
 if(!q&&b->window_held&&b->state==I9100_CBUS_OWNED){b->host_debt=1;b->state=I9100_CBUS_PENDING;}
 b->busy=0;return q;
}
int i9100_cm3663_bus_init(struct i9100_cm3663_bus *b,struct i9100_i2c_gpio_split *s,
                          const struct i9100_cm3663_bus_serial *sl,
                          const struct i9100_i2c_timing *t,
                          struct i9100_cm3663_io *out)
{
 if(!span_ok(b,sizeof(*b),_Alignof(struct i9100_cm3663_bus))||!span_ok(s,sizeof(*s),_Alignof(struct i9100_i2c_gpio_split))||
    !span_ok(sl,sizeof(*sl),_Alignof(struct i9100_cm3663_bus_serial))||!span_ok(t,sizeof(*t),_Alignof(struct i9100_i2c_timing))||
    !span_ok(out,sizeof(*out),_Alignof(struct i9100_cm3663_io)))return I9100_I2C_ARGUMENT;
 if(xover(b,sizeof(*b),s,sizeof(*s))||xover(b,sizeof(*b),sl,sizeof(*sl))||
    xover(b,sizeof(*b),t,sizeof(*t))||xover(b,sizeof(*b),out,sizeof(*out))||
    xover(s,sizeof(*s),sl,sizeof(*sl))||xover(s,sizeof(*s),t,sizeof(*t))||
    xover(s,sizeof(*s),out,sizeof(*out))||xover(sl,sizeof(*sl),t,sizeof(*t))||
    xover(sl,sizeof(*sl),out,sizeof(*out))||xover(t,sizeof(*t),out,sizeof(*out)))
  return I9100_I2C_ARGUMENT;
 /* a self-valid object is never rewritten while it still carries live
  * state: busy answers BUSY; a window, device session, host debt or any
  * bound state answers ARGUMENT - in every case zero writes first */
 if(b->self==(uintptr_t)b){
  if(b->busy)return I9100_I2C_BUSY;
  if(b->state!=I9100_CBUS_UNBOUND||b->window_held||b->device_session||
     b->host_debt)return I9100_I2C_ARGUMENT;
 }
 if(!s->valid||s->state!=I9100_I2C_SPLIT_OFF||s->held||s->busy)
  return I9100_I2C_ARGUMENT;
 if(!sl->lock||!sl->unlock||!cookie_ok(sl->cookie,sl->parent_base,sl->parent_bytes))
  return I9100_I2C_ARGUMENT;
 if(sl->parent_bytes&&xover(b,sizeof(*b),(const void*)sl->parent_base,sl->parent_bytes))
  return I9100_I2C_ARGUMENT;
 if(xover(b,sizeof(*b),(const void*)s->extent.broker_base,s->extent.broker_bytes)||
    xover(b,sizeof(*b),(const void*)s->extent.broker_io_base,s->extent.broker_io_bytes)||
    xover(b,sizeof(*b),(const void*)s->extent.cookie_base,s->extent.cookie_bytes))
  return I9100_I2C_ARGUMENT;
 if(xover(out,sizeof(*out),(const void*)sl->parent_base,sl->parent_bytes)||
    xover(out,sizeof(*out),(const void*)s->extent.broker_base,s->extent.broker_bytes)||
    xover(out,sizeof(*out),(const void*)s->extent.broker_io_base,s->extent.broker_io_bytes)||
    xover(out,sizeof(*out),(const void*)s->extent.cookie_base,s->extent.cookie_bytes))
  return I9100_I2C_ARGUMENT;
 if(t->cookie!=s->timing.cookie||t->now_ns!=s->timing.now_ns||
    t->delay_us!=s->timing.delay_us||t->half_us!=s->timing.half_us||
    t->poll_bound!=s->timing.poll_bound||t->stretch_ns!=s->timing.stretch_ns||
    t->transfer_ns!=s->timing.transfer_ns)return I9100_I2C_ARGUMENT;
 if((out->parent_base&(sizeof(void*)-1))||!out->parent_bytes||
    out->parent_base>~(uintptr_t)0-out->parent_bytes||
    !covers(out->parent_base,out->parent_bytes,b,sizeof(*b))||
    xover(out,sizeof(*out),(const void*)out->parent_base,out->parent_bytes))
  return I9100_I2C_ARGUMENT;
 memset(b,0,sizeof(*b));
 b->split=s;b->serial=*sl;b->timing=*t;b->sextent=s->extent;
 b->io_base=out->parent_base;b->io_bytes=out->parent_bytes;b->self=(uintptr_t)b;
 b->state=I9100_CBUS_BOUND;
 out->cookie=b;out->transfer=btransfer;out->claim=bclaim;out->release=brelease;
 out->now_ns=bnow;out->delay_us=bdelay;out->owner_acquire=bowner_acquire;
 out->owner_release=bowner_release;out->owner_check=bowner_check;
 return 0;
}
int i9100_cm3663_bus_close(struct i9100_cm3663_bus *b)
{
 if(!span_ok(b,sizeof(*b),_Alignof(struct i9100_cm3663_bus))||b->self!=(uintptr_t)b)
  return I9100_I2C_ARGUMENT;
 if(b->busy)return I9100_I2C_BUSY;
 if(b->window_held)return I9100_I2C_IO;
 switch(b->state){
 case I9100_CBUS_UNBOUND:return 0;
 case I9100_CBUS_BOUND:case I9100_CBUS_RETURNED:
  b->split=0;memset(&b->serial,0,sizeof(b->serial));memset(&b->timing,0,sizeof(b->timing));
  b->state=I9100_CBUS_UNBOUND;b->host_debt=0;b->device_session=0;
  memset(&b->sextent,0,sizeof(b->sextent));b->io_base=0;b->io_bytes=0;
  b->gen_need=0;b->gen_session=0;memset(b->gen,0,sizeof(b->gen));return 0;
 case I9100_CBUS_OWNED:return I9100_I2C_IO;   /* never closed directly, even held==0 */
 case I9100_CBUS_PENDING:return I9100_I2C_IO;  /* debt kept, terminal this stage */
 case I9100_CBUS_ACQUIRE_DEBT:default:{
  if(!b->host_debt||!gen_alive(b,b->gen_need))return I9100_I2C_IO;
  b->busy=1;int e=i9100_i2c_split_close(b->split);b->busy=0;
  if(e||b->split->held){b->cleanup_error=e?e:I9100_I2C_IO;return I9100_I2C_IO;}
  b->host_debt=0;b->gen_need=0;memset(b->gen,0,sizeof(b->gen));
  b->split=0;memset(&b->serial,0,sizeof(b->serial));memset(&b->timing,0,sizeof(b->timing));
  memset(&b->sextent,0,sizeof(b->sextent));b->io_base=0;b->io_bytes=0;
  b->state=I9100_CBUS_UNBOUND;return 0;
 }}
}
int i9100_cm3663_bus_status(const struct i9100_cm3663_bus *b,
                            struct i9100_cm3663_bus_status *o)
{
 if(!span_ok(b,sizeof(*b),_Alignof(struct i9100_cm3663_bus))||b->self!=(uintptr_t)b||
    !span_ok(o,sizeof(*o),_Alignof(struct i9100_cm3663_bus_status))||xover(b,sizeof(*b),o,sizeof(*o))||
    !arg_clean(b,o,sizeof(*o)))
  return I9100_I2C_ARGUMENT;
 if(b->busy)return I9100_I2C_BUSY;
 memset(o,0,sizeof(*o));
 o->state=b->state;o->busy=b->busy;o->window_held=b->window_held;
 o->device_session=b->device_session;o->host_debt=b->host_debt;
 o->gen_need=b->gen_need;o->session=b->session;o->gen_session=b->gen_session;
 memcpy(o->gen,b->gen,sizeof(o->gen));
 o->last_error=b->last_error;o->cleanup_error=b->cleanup_error;
 return 0;
}
