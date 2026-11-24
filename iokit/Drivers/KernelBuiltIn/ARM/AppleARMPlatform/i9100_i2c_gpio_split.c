/* SPDX-License-Identifier: BSD-2-Clause
 * Split-bank open-drain I2C bitbang. Default OFF: init performs no MMIO;
 * open() claims lease(s) in ascending bank order (same bank merges into
 * one lease, need=1; cross bank takes two, need=3). Only drive-low or
 * input-release; never output-high. All written bits arbitrate; the
 * receiver ACK slot and our own read-NACK do not. A transaction that was
 * never acquired (BUS at START / timeout before START), an arbitration
 * loss or an owner failure never issues STOP and never drives low again;
 * acquired-and-kept errors attempt a best-effort STOP, after which both
 * lines must verifiably read high within a bounded poll - a stuck-low
 * line is a cleanup fault, not a completed STOP. STOP or line cleanup
 * failure faults the module; every non-NACK/non-BUS hard error faults.
 * Only release()==0 clears held. close/destroy release with HIGH_Z only -
 * saved output-high latches are never re-driven. Every delay requires a
 * strictly advancing clock; backward or frozen observation is a bounded
 * TIMEOUT, and a failed first tick performs zero new GPIO business.
 * Entries prove every pointer span non-wrapping and naturally aligned
 * for its declared type before any typed read, refuse buffers inside the
 * broker/io/timing-cookie parent extents (a NULL cookie requires a 0/0
 * extent, non-NULL a void*-aligned live parent), report BUSY before
 * state gates so legal reentry from inside callbacks is uniform, and
 * init refuses to clobber a live/busy/debted instance. A successful
 * open() starts a clean error/clock session. */
#include "i9100_i2c_gpio_split.h"
#include <string.h>

static int overlap(uintptr_t a,size_t an,uintptr_t b,size_t bn)
{
 if(!an||!bn)return 0;
 uintptr_t ae=a+an,be=b+bn;
 if(ae<a||be<b)return 1; /* a wrapped range is never acceptable */
 return a<be&&b<ae;
}
static int span_ok(const void *p,size_t n,unsigned align)
{ /* nonnull, naturally aligned for its declared type, non-wrapping span -
   * proven by pure address arithmetic before any typed read */
 uintptr_t a=(uintptr_t)p;
 return p&&align&&!(a%align)&&a+n>a;
}
static int bytes_ok(const void *p,size_t n)
{ /* byte buffers have no alignment requirement beyond nonnull/nonwrap */
 uintptr_t a=(uintptr_t)p;
 return p&&a+n>a;
}
static int cookie_span(const void *c,uintptr_t base,size_t bytes)
{ /* NULL context requires an empty 0/0 extent; non-NULL must be a real
   * void*-aligned parent object inside its caller-declared extent */
 uintptr_t a=(uintptr_t)c;
 if(!a)return !base&&!bytes;
 if(!bytes||a%sizeof(void*))return 0;
 return a>=base&&a<base+bytes;
}
static int covers_extent(struct i9100_i2c_gpio_split *d,uintptr_t p,size_t n)
{ /* a caller buffer may not live inside the broker, broker io or timing
   * cookie parent extents - only real module-level state may be there */
 return overlap(p,n,d->extent.broker_base,d->extent.broker_bytes)||
        overlap(p,n,d->extent.broker_io_base,d->extent.broker_io_bytes)||
        overlap(p,n,d->extent.cookie_base,d->extent.cookie_bytes);
}
static int soft_error(int e)
{
 return e==I9100_I2C_ADDRESS_NACK||e==I9100_I2C_DATA_NACK||e==I9100_I2C_BUS;
}
static int dead(struct i9100_i2c_gpio_split *d,unsigned sel)
{ return sel?d->scl_dead:d->sda_dead; }
static struct i9100_gpio_lease *for_sel(struct i9100_i2c_gpio_split *d,unsigned sel)
{ return &d->lease[sel?d->scl_lease:d->sda_lease]; }
static unsigned pin_sel(struct i9100_i2c_gpio_split *d,unsigned sel)
{ return sel?d->scl_pin:d->sda_pin; }
static int noted(struct i9100_i2c_gpio_split *d,unsigned sel,int e)
{
 if(e==I9100_GPIO_OWNER){if(sel)d->scl_dead=1;else d->sda_dead=1;}
 return e;
}
static int low(struct i9100_i2c_gpio_split *d,unsigned sel)
{
 if(dead(d,sel))return I9100_GPIO_OWNER;
 return noted(d,sel,i9100_gpio_output(for_sel(d,sel),pin_sel(d,sel),0));
}
static int up(struct i9100_i2c_gpio_split *d,unsigned sel)
{
 if(dead(d,sel))return I9100_GPIO_OWNER;
 return noted(d,sel,i9100_gpio_input(for_sel(d,sel),pin_sel(d,sel)));
}
static int pullnone(struct i9100_i2c_gpio_split *d,unsigned sel)
{
 if(dead(d,sel))return I9100_GPIO_OWNER;
 return noted(d,sel,i9100_gpio_pull(for_sel(d,sel),pin_sel(d,sel),0));
}
static int sample(struct i9100_i2c_gpio_split *d,unsigned sel,unsigned *v)
{
 if(dead(d,sel))return I9100_GPIO_OWNER;
 return noted(d,sel,i9100_gpio_level(for_sel(d,sel),pin_sel(d,sel),v));
}
static int tick(struct i9100_i2c_gpio_split *d,uint64_t *out)
{
 uint64_t t=d->timing.now_ns(d->timing.cookie);
 if(t<d->last_now)return I9100_I2C_TIMEOUT;
 d->last_now=t;*out=t;return 0;
}
static int pause(struct i9100_i2c_gpio_split *d)
{
 uint64_t t0;int e=tick(d,&t0);if(e)return e;
 if(d->timing.delay_us(d->timing.cookie,d->timing.half_us))return I9100_I2C_IO;
 uint64_t t1;e=tick(d,&t1);if(e)return e;
 if(t1==t0)return I9100_I2C_TIMEOUT; /* a real delay must advance the clock */
 if(t1-d->started>=d->timing.transfer_ns)return I9100_I2C_TIMEOUT;
 return 0;
}
static int high_clock(struct i9100_i2c_gpio_split *d)
{
 int e=up(d,1);if(e)return e;
 uint64_t edge;e=tick(d,&edge);if(e)return e;
 for(unsigned n=0;n<d->timing.poll_bound;n++){
  unsigned v;e=sample(d,1,&v);if(e)return e;
  if(v)return pause(d);
  uint64_t t;e=tick(d,&t);if(e)return e;
  if(t-edge>=d->timing.stretch_ns||t-d->started>=d->timing.transfer_ns)
   return I9100_I2C_TIMEOUT;
  if(d->timing.delay_us(d->timing.cookie,1))return I9100_I2C_IO;
 }
 return I9100_I2C_TIMEOUT;
}
static int lines_released(struct i9100_i2c_gpio_split *d)
{ /* after STOP/cleanup, releasing the mux is not enough: both lines must
   * actually read high, bounded by poll_bound and the transfer deadline */
 for(unsigned n=0;n<d->timing.poll_bound;n++){
  unsigned v;int e=sample(d,0,&v);if(e)return e;
  if(v){e=sample(d,1,&v);if(e)return e;if(v)return 0;}
  uint64_t t;e=tick(d,&t);if(e)return e;
  if(t-d->started>=d->timing.transfer_ns)return I9100_I2C_BUS;
  if(d->timing.delay_us(d->timing.cookie,1))return I9100_I2C_IO;
 }
 return I9100_I2C_BUS;
}
static int start(struct i9100_i2c_gpio_split *d)
{
 int e=up(d,0);if(e)return e;e=pause(d);if(e)return e;
 e=high_clock(d);if(e)return e;unsigned data;e=sample(d,0,&data);if(e)return e;
 if(!data)return I9100_I2C_BUS;
 e=low(d,0);if(e)return e;e=pause(d);if(e)return e;
 e=low(d,1);return e?e:pause(d);
}
static int stop(struct i9100_i2c_gpio_split *d)
{
 int e=low(d,1);if(e)return e;e=low(d,0);if(e)return e;e=pause(d);if(e)return e;
 e=high_clock(d);if(e)return e;e=up(d,0);return e?e:pause(d);
}
static int write_bit(struct i9100_i2c_gpio_split *d,unsigned value,int arbitrate)
{
 int e=value?up(d,0):low(d,0);if(e)return e;e=pause(d);if(e)return e;
 e=high_clock(d);if(e)return e;
 if(value&&arbitrate){unsigned data;e=sample(d,0,&data);if(e)return e;if(!data)return I9100_I2C_ARBITRATION;}
 e=low(d,1);return e?e:pause(d);
}
static int read_bit(struct i9100_i2c_gpio_split *d,unsigned *value)
{
 int e=up(d,0);if(e)return e;e=pause(d);if(e)return e;
 e=high_clock(d);if(e)return e;e=sample(d,0,value);if(e)return e;
 e=low(d,1);return e?e:pause(d);
}
static int send(struct i9100_i2c_gpio_split *d,uint8_t byte,int address)
{
 for(unsigned n=0;n<8;n++){int e=write_bit(d,(byte>>(7U-n))&1U,1);if(e)return e;}
 unsigned ack;int e=read_bit(d,&ack);if(e)return e;
 return ack?(address?I9100_I2C_ADDRESS_NACK:I9100_I2C_DATA_NACK):0;
}
static int receive(struct i9100_i2c_gpio_split *d,uint8_t *byte,int last)
{
 unsigned value=0;
 for(unsigned n=0;n<8;n++){unsigned bit;int e=read_bit(d,&bit);if(e)return e;value=(value<<1)|bit;}
 int e=write_bit(d,last?1U:0U,0);if(e)return e;*byte=(uint8_t)value;return up(d,0);
}
static int cleanup(struct i9100_i2c_gpio_split *d)
{
 int first=0;
 for(unsigned i=0;i<2;i++)if(d->held&(1U<<i)){
  int r=i9100_gpio_release(&d->lease[i],I9100_GPIO_HIGH_Z);
  if(!r){d->held&=~(1U<<i);if(d->sda_lease==i)d->sda_dead=0;if(d->scl_lease==i)d->scl_dead=0;}
  else{if(!first)first=r;d->cleanup_error=r;}
 }
 if(!d->held)d->sda_dead=d->scl_dead=0;
 return first;
}
static void finish_transfer(struct i9100_i2c_gpio_split *d,unsigned acquired,int *e)
{
 int s=0,c=0;d->cleanup_error=0;
 int stopped=acquired&&*e!=I9100_I2C_ARBITRATION&&*e!=I9100_GPIO_OWNER;
 if(stopped)s=stop(d);
 {int r=up(d,0);if(r)c=r;r=up(d,1);if(r&&!c)c=r;}
 if(stopped&&!s){int v=lines_released(d);if(v&&!c)c=v;}
 if(!c)c=s;if(c)d->cleanup_error=c;
 if((*e&&!soft_error(*e))||s||c)d->state=I9100_I2C_SPLIT_FAULT;
 int result=*e?*e:(s?s:c);
 if(result&&!d->error)d->error=result;
 *e=result;
}
int i9100_i2c_split_init(struct i9100_i2c_gpio_split *d,struct i9100_gpio_broker *b,
                         const struct i9100_i2c_split_pins *p,const struct i9100_i2c_timing *t,
                         const struct i9100_i2c_split_extent *x)
{
 /* every input span is proven non-null, naturally aligned for its own
  * type and non-wrapping before a single typed read; init performs no
  * MMIO and no callback at all */
 if(!span_ok(d,sizeof(*d),_Alignof(struct i9100_i2c_gpio_split))||
    !span_ok(b,sizeof(*b),_Alignof(struct i9100_gpio_broker))||
    !span_ok(p,sizeof(*p),_Alignof(struct i9100_i2c_split_pins))||
    !span_ok(t,sizeof(*t),_Alignof(struct i9100_i2c_timing))||
    !span_ok(x,sizeof(*x),_Alignof(struct i9100_i2c_split_extent)))
  return I9100_I2C_ARGUMENT;
 if(overlap((uintptr_t)d,sizeof(*d),(uintptr_t)p,sizeof(*p))||
    overlap((uintptr_t)d,sizeof(*d),(uintptr_t)t,sizeof(*t))||
    overlap((uintptr_t)d,sizeof(*d),(uintptr_t)x,sizeof(*x)))return I9100_I2C_ARGUMENT;
 if(!x->broker_bytes||x->broker_base+x->broker_bytes<x->broker_base)return I9100_I2C_ARGUMENT;
 if((x->broker_io_bytes&&x->broker_io_base+x->broker_io_bytes<x->broker_io_base)||
    (x->cookie_bytes&&x->cookie_base+x->cookie_bytes<x->cookie_base))return I9100_I2C_ARGUMENT;
 uintptr_t bp=(uintptr_t)b;
 if(bp<x->broker_base||bp+sizeof(*b)>x->broker_base+x->broker_bytes)return I9100_I2C_ARGUMENT;
 /* module state may not live inside any declared parent extent */
 if(overlap((uintptr_t)d,sizeof(*d),x->broker_base,x->broker_bytes)||
    (x->broker_io_bytes&&overlap((uintptr_t)d,sizeof(*d),x->broker_io_base,x->broker_io_bytes))||
    (x->cookie_bytes&&overlap((uintptr_t)d,sizeof(*d),x->cookie_base,x->cookie_bytes)))
  return I9100_I2C_ARGUMENT;
 if(!cookie_span(b->io.cookie,x->broker_io_base,x->broker_io_bytes)||
    !cookie_span(t->cookie,x->cookie_base,x->cookie_bytes))
  return I9100_I2C_ARGUMENT;
 if(!b->io.read32||!b->io.write32||!b->io.lock||!b->io.unlock)return I9100_I2C_ARGUMENT;
 if(!b->count||b->count>I9100_GPIO_BANKS_MAX)return I9100_I2C_ARGUMENT;
 if(p->sda_bank>=b->count||p->scl_bank>=b->count)return I9100_I2C_ARGUMENT;
 unsigned pa=b->banks[p->sda_bank].config.pins,pb=b->banks[p->scl_bank].config.pins;
 if(!pa||pa>8||!pb||pb>8||p->sda_pin>=pa||p->scl_pin>=pb)return I9100_I2C_ARGUMENT;
 if(p->sda_bank==p->scl_bank&&p->sda_pin==p->scl_pin)return I9100_I2C_ARGUMENT;
 if(!t->now_ns||!t->delay_us||!t->half_us||t->half_us>1000U||!t->poll_bound||
    t->poll_bound>100000U||!t->stretch_ns||!t->transfer_ns||t->stretch_ns>t->transfer_ns)
  return I9100_I2C_ARGUMENT;
 /* lifecycle gate after all validation: a busy instance reports BUSY and is
  * left untouched; a live valid module, held lease or cleanup debt may not
  * be re-initialized (destroy() to a clean slate first, or zeroed memory) */
 if(d->busy)return I9100_I2C_BUSY;
 if(d->valid||d->held||d->lease[0].active||d->lease[1].active)return I9100_I2C_ARGUMENT;
 memset(d,0,sizeof(*d));
 d->broker=b;d->timing=*t;d->extent=*x;
 d->sda_bank=p->sda_bank;d->sda_pin=p->sda_pin;d->scl_bank=p->scl_bank;d->scl_pin=p->scl_pin;
 if(p->sda_bank==p->scl_bank){
  d->need=1;d->sda_lease=d->scl_lease=0;
  d->lbank[0]=p->sda_bank;d->lmask[0]=(1U<<p->sda_pin)|(1U<<p->scl_pin);
 }else{
  d->need=3;d->sda_lease=p->sda_bank<p->scl_bank?0U:1U;d->scl_lease=1U-d->sda_lease;
  unsigned lo=p->sda_bank<p->scl_bank?p->sda_bank:p->scl_bank;
  d->lbank[0]=lo;d->lbank[1]=lo==p->sda_bank?p->scl_bank:p->sda_bank;
  d->lmask[d->sda_lease]|=1U<<p->sda_pin;d->lmask[d->scl_lease]|=1U<<p->scl_pin;
 }
 d->state=I9100_I2C_SPLIT_OFF;d->valid=1;return 0;
}
int i9100_i2c_split_open(struct i9100_i2c_gpio_split *d)
{
 if(!span_ok(d,sizeof(*d),_Alignof(struct i9100_i2c_gpio_split))||!d->valid)
  return I9100_I2C_ARGUMENT;
 if(d->busy)return I9100_I2C_BUSY;
 if(d->state!=I9100_I2C_SPLIT_OFF||d->held)return I9100_I2C_ARGUMENT;
 d->busy=1;d->cleanup_error=0;int e=0;
 for(unsigned i=0;i<2&&d->need&(1U<<i);i++){
  e=i9100_gpio_claim(d->broker,d->lbank[i],d->lmask[i],&d->lease[i]);
  if(e)break;
  d->held|=1U<<i;
 }
 if(e){
  cleanup(d);
  d->state=d->held?I9100_I2C_SPLIT_PENDING:I9100_I2C_SPLIT_OFF;
  if(!d->error)d->error=e;
  d->busy=0;return e;
 }
 /* a successfully opened session clears prior error, dead-line and clock
  * baseline fields; a still-held lease debt is never dropped */
 d->error=0;d->cleanup_error=0;d->sda_dead=0;d->scl_dead=0;
 d->started=0;d->last_now=0;
 d->state=I9100_I2C_SPLIT_OPEN;d->busy=0;return 0;
}
int i9100_i2c_split_transfer(struct i9100_i2c_gpio_split *d,const struct i9100_i2c_message *m,
                             unsigned count,unsigned *completed)
{
 /* validate every pointer span and every alias relation before any typed
  * read or output write; no callback runs before busy is raised */
 if(!span_ok(d,sizeof(*d),_Alignof(struct i9100_i2c_gpio_split)))
  return I9100_I2C_ARGUMENT;
 if(!m||!completed||!count||count>8U)return I9100_I2C_ARGUMENT;
 if(!span_ok(m,count*sizeof(*m),_Alignof(struct i9100_i2c_message))||
    !span_ok(completed,sizeof(*completed),_Alignof(unsigned)))
  return I9100_I2C_ARGUMENT;
 if(!d->valid)return I9100_I2C_ARGUMENT;
 if(overlap((uintptr_t)m,count*sizeof(*m),(uintptr_t)d,sizeof(*d))||
    overlap((uintptr_t)completed,sizeof(*completed),(uintptr_t)d,sizeof(*d))||
    overlap((uintptr_t)completed,sizeof(*completed),(uintptr_t)m,count*sizeof(*m))||
    covers_extent(d,(uintptr_t)m,count*sizeof(*m))||
    covers_extent(d,(uintptr_t)completed,sizeof(*completed)))
  return I9100_I2C_ARGUMENT;
 unsigned total=0;
 for(unsigned n=0;n<count;n++){
  if(m[n].address<8U||m[n].address>0x77U||m[n].read>1||!m[n].bytes||
     !m[n].length||m[n].length>256U)return I9100_I2C_ARGUMENT;
  total+=m[n].length;
  uintptr_t pb=(uintptr_t)m[n].bytes;
  if(!bytes_ok(m[n].bytes,m[n].length))return I9100_I2C_ARGUMENT;
  if(overlap(pb,m[n].length,(uintptr_t)d,sizeof(*d))||
     covers_extent(d,pb,m[n].length)||
     overlap(pb,m[n].length,(uintptr_t)m,count*sizeof(*m))||
     overlap(pb,m[n].length,(uintptr_t)completed,sizeof(*completed)))
   return I9100_I2C_ARGUMENT;
  for(unsigned j=0;j<n;j++)
   if(overlap(pb,m[n].length,(uintptr_t)m[j].bytes,m[j].length))
    return I9100_I2C_ARGUMENT;
 }
 if(total>1024U)return I9100_I2C_ARGUMENT;
 if(d->busy)return I9100_I2C_BUSY;
 if(d->state!=I9100_I2C_SPLIT_OPEN||d->held!=d->need)return I9100_I2C_ARGUMENT;
 d->busy=1;*completed=0;
 uint64_t t;int e=tick(d,&t);
 if(e){ /* a failed first tick means no new GPIO business at all */
  d->state=I9100_I2C_SPLIT_FAULT;if(!d->error)d->error=e;
  d->busy=0;return e;
 }
 d->started=t;
 e=pullnone(d,0);if(!e)e=pullnone(d,1);
 unsigned acquired=0;
 for(unsigned n=0;!e&&n<count;n++){
  e=start(d);if(!e)acquired=1;
  if(!e)e=send(d,(uint8_t)((m[n].address<<1)|m[n].read),1);
  for(unsigned j=0;!e&&j<m[n].length;j++)
   e=m[n].read?receive(d,m[n].bytes+j,j+1U==m[n].length):send(d,m[n].bytes[j],0);
  if(!e)(*completed)++;
 }
 finish_transfer(d,acquired,&e);
 d->busy=0;return e;
}
int i9100_i2c_split_recover(struct i9100_i2c_gpio_split *d)
{
 if(!span_ok(d,sizeof(*d),_Alignof(struct i9100_i2c_gpio_split))||!d->valid)
  return I9100_I2C_ARGUMENT;
 if(d->busy)return I9100_I2C_BUSY;
 if(d->state!=I9100_I2C_SPLIT_OPEN||d->held!=d->need)return I9100_I2C_ARGUMENT;
 d->busy=1;
 uint64_t t;int e=tick(d,&t);
 if(e){ /* no new GPIO business on a failed first tick */
  d->state=I9100_I2C_SPLIT_FAULT;if(!d->error)d->error=e;
  d->busy=0;return e;
 }
 d->started=t;
 e=up(d,0);
 for(unsigned n=0;!e&&n<9;n++){e=low(d,1);if(!e)e=pause(d);if(!e)e=high_clock(d);}
 int s=0;if(!e)s=stop(d);
 int c=0;{int u=up(d,0);if(u)c=u;u=up(d,1);if(u&&!c)c=u;}
 /* a STOP or post-STOP line-verification failure is cleanup debt and
  * FAULT, never the soft never-acquired BUS */
 if(!e&&!s){int v=lines_released(d);if(v&&!c)c=v;}
 if(!c)c=s;if(c)d->cleanup_error=c;
 if((e&&!soft_error(e))||s||c)d->state=I9100_I2C_SPLIT_FAULT;
 int result=e?e:(s?s:c);
 if(result&&!d->error)d->error=result;
 d->busy=0;return result;
}
int i9100_i2c_split_close(struct i9100_i2c_gpio_split *d)
{
 if(!span_ok(d,sizeof(*d),_Alignof(struct i9100_i2c_gpio_split))||!d->valid)
  return I9100_I2C_ARGUMENT;
 if(d->busy)return I9100_I2C_BUSY;
 if(!d->held)return 0;
 d->busy=1;d->cleanup_error=0;
 int e=cleanup(d);
 d->state=d->held?I9100_I2C_SPLIT_PENDING:I9100_I2C_SPLIT_OFF;
 d->busy=0;return e;
}
int i9100_i2c_split_destroy(struct i9100_i2c_gpio_split *d)
{
 if(!span_ok(d,sizeof(*d),_Alignof(struct i9100_i2c_gpio_split))||!d->valid)
  return I9100_I2C_ARGUMENT;
 if(d->busy)return I9100_I2C_BUSY;
 d->busy=1;
 if(d->held){
  int e=cleanup(d);
  if(d->held){d->state=I9100_I2C_SPLIT_PENDING;d->busy=0;return e;}
 }
 d->state=I9100_I2C_SPLIT_OFF;d->valid=0;d->busy=0;return 0;
}
int i9100_i2c_split_status(struct i9100_i2c_gpio_split *d,struct i9100_i2c_split_status *o)
{
 if(!span_ok(d,sizeof(*d),_Alignof(struct i9100_i2c_gpio_split))||
    !span_ok(o,sizeof(*o),_Alignof(struct i9100_i2c_split_status))||!d->valid||
    overlap((uintptr_t)o,sizeof(*o),(uintptr_t)d,sizeof(*d))||
    covers_extent(d,(uintptr_t)o,sizeof(*o)))
  return I9100_I2C_ARGUMENT;
 if(d->busy)return I9100_I2C_BUSY;
 o->state=d->state;o->need=d->need;o->held=d->held;o->busy=0;o->valid=d->valid;
 o->error=d->error;o->cleanup_error=d->cleanup_error;return 0;
}
