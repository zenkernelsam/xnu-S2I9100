/* SPDX-License-Identifier: BSD-2-Clause
 * Default-OFF CM3663 ALS-only protocol core (U1 source profile).
 * Physical chip identity is UNKNOWN; the profile selects a wire protocol,
 * it does not confirm hardware. No vled/PS/IRQ/GPX/LED/HID actions.
 * Fixed schedule: first sample 300ms after open, then every 200ms.
 * Every entry rejects NULL/misaligned/wrapping/aliased storage (device,
 * caller outputs AND the declared parent extent) before any typed read;
 * validations and disabled calls perform zero bus I/O. A busy flag is
 * raised before the first external callback of every mutating entry so
 * synchronous callback reentry fails closed with BUSY. */
#include "i9100_cm3663.h"
#include <string.h>
#define ALS7 0x10U          /* ALS_CMD write / ALS_MSB read wire 7-bit */
#define INIT7 0x11U         /* INIT write / ALS_LSB read wire 7-bit */
#define ARA7 0x0cU          /* ARA read wire 7-bit (raw id 0x18>>1) */
#define INIT_VALUE 0x20U
#define ALS_ON 0x00U
#define ALS_OFF 0x01U
#define ARA_ROUNDS 3U
#define ARA_BUDGET 2U       /* total attempts per ARA round */
#define OP_BUDGET 10U       /* total attempts, ADDRESS_NACK only */
#define FIRST_NS 300000000ULL
#define PERIOD_NS 200000000ULL
#define FROZEN_BOUND 1024U  /* pending polls with an identical clock before fault */
static int bad_span(const void *p,size_t n){uintptr_t a=(uintptr_t)p;return a+n<a;}
static int misaligned(const void *p,size_t a){return (uintptr_t)p&(a-1);}
static int overlap(const void *a,size_t an,const void *b,size_t bn)
{
 uintptr_t s=(uintptr_t)a,e=(uintptr_t)b;return s<e+bn&&e<s+an;
}
static void sat(uint32_t *c){if(*c<UINT32_MAX)(*c)++;}
static void first_fail(struct i9100_cm3663 *d,int e){if(!d->last_error)d->last_error=e;}
static int dvalid(const struct i9100_cm3663 *d)
{
 return d&&!misaligned(d,__alignof__(*d))&&!bad_span(d,sizeof(*d))&&d->initialized;
}
/* Declared parent extent: nonzero base/bytes iff cookie is set, void*
 * aligned, non-wrapping, and cookie lands strictly inside it. */
static int extent_ok(const struct i9100_cm3663_io *io)
{
 if(!io->cookie)return !io->parent_base&&!io->parent_bytes;
 if(!io->parent_base||!io->parent_bytes)return 0;
 if(misaligned((const void *)io->parent_base,__alignof__(void *)))return 0;
 if(bad_span((const void *)io->parent_base,io->parent_bytes))return 0;
 uintptr_t c=(uintptr_t)io->cookie;
 return c>=io->parent_base&&c-io->parent_base<io->parent_bytes;
}
static int ovalid(const struct i9100_cm3663 *d,const void *out,size_t n,size_t a)
{
 if(!out||misaligned(out,a)||bad_span(out,n)||overlap(out,n,d,sizeof(*d)))return 0;
 if(d->io.parent_bytes&&
    overlap(out,n,(const void *)d->io.parent_base,d->io.parent_bytes))return 0;
 return 1;
}
/* One single-byte message. Success requires return 0 AND completed==1.
 * Only ADDRESS_NACK with completed==0 is retryable (bounded by budget);
 * a positive return, zero-completed success, completed>count, an
 * ADDRESS_NACK that still reports completed bytes, or any other error
 * is a hard failure - never retried and never fabricated into a real
 * ARA answer. */
static int tx(struct i9100_cm3663 *d,uint8_t addr,int read,uint8_t *byte,unsigned budget)
{
 struct i9100_i2c_message m={addr,(uint8_t)read,1,byte};
 for(unsigned n=0;n<budget;n++){
  unsigned done=0;int e=d->io.transfer(d->io.cookie,&m,1,&done);sat(&d->transactions);
  if(!e&&done==1)return 0;
  if(e!=I9100_I2C_ADDRESS_NACK||done!=0)return I9100_CM3663_IO;
 }
 return I9100_I2C_ADDRESS_NACK;
}
/* Bounded shutdown+owner-release under owner qualification.
 * Inside one claim-held window owner_check must return the canonical 1
 * before any transfer or release runs. An unqualified owner is a lost
 * resource: zero new I/O, owner_release is never called on a foreign
 * owner, the debt stays and CLEANUP_PENDING is recorded for audit. A
 * confirmed owner gets a bounded shutdown write, then owner_release in
 * the same verified window; a release failure keeps the debt - never
 * fake-released. */
static int cleanup(struct i9100_cm3663 *d)
{
 if(!d->owner)return 0;
 int qualified=0,err=0;
 if(d->io.claim(d->io.cookie))err=1;
 else{
  qualified=(d->io.owner_check(d->io.cookie)==1);
  if(qualified){
   uint8_t one=ALS_OFF;
   if(tx(d,ALS7,0,&one,OP_BUDGET))err=1;
   if(!err&&d->io.owner_release(d->io.cookie))err=1;
  }
  d->io.release(d->io.cookie);
 }
 if(!qualified||err){
  d->cleanup_error=I9100_CM3663_IO;d->state=I9100_CM3663_CLEANUP_PENDING;
  return I9100_CM3663_IO;
 }
 d->owner=0;return 0;
}
/* One claim window of the open sequence: the owner is re-qualified
 * inside the same claim before the transfer runs. */
static int open_tx(struct i9100_cm3663 *d,uint8_t addr,int read,uint8_t *byte,
                   unsigned budget,int *lost)
{
 if(d->io.claim(d->io.cookie))return I9100_CM3663_IO;
 int r=0;
 if(d->io.owner_check(d->io.cookie)!=1)*lost=1;
 else r=tx(d,addr,read,byte,budget);
 d->io.release(d->io.cookie);
 return r;
}
static int open_path(struct i9100_cm3663 *d)
{
 uint8_t tmp;
 /* Clock legality is proven BEFORE owner acquisition or any bus I/O. */
 uint64_t now=d->io.now_ns(d->io.cookie);
 if(now>UINT64_MAX-FIRST_NS){
  first_fail(d,I9100_CM3663_CLOCK);return I9100_CM3663_CLOCK;
 }
 if(d->io.owner_acquire(d->io.cookie)){
  first_fail(d,I9100_CM3663_IO);return I9100_CM3663_IO;
 }
 d->owner=1;
 int err=0,lost=0;
 for(unsigned round=0;round<ARA_ROUNDS&&!err&&!lost;round++){
  int r=open_tx(d,ARA7,1,&tmp,ARA_BUDGET,&lost);
  if(!lost&&r&&r!=I9100_I2C_ADDRESS_NACK)err=I9100_CM3663_IO; /* NACK tolerated, byte unused */
 }
 if(!err&&!lost){
  tmp=INIT_VALUE;
  int r=open_tx(d,INIT7,0,&tmp,OP_BUDGET,&lost);if(r)err=I9100_CM3663_IO;
 }
 if(!err&&!lost){
  tmp=ALS_ON;
  int r=open_tx(d,ALS7,0,&tmp,OP_BUDGET,&lost);if(r)err=I9100_CM3663_IO;
 }
 if(!err&&!lost){
  /* Callbacks may have advanced time: re-validate the deadline basis. */
  uint64_t after=d->io.now_ns(d->io.cookie);
  if(after<now||after>UINT64_MAX-FIRST_NS)err=I9100_CM3663_CLOCK;
  else{d->last_now=after;d->next_deadline=after+FIRST_NS;d->frozen=0;}
 }
 if(err||lost){
  first_fail(d,err?err:I9100_CM3663_IO);
  cleanup(d); /* keeps the debt itself when the owner is unverifiable */
  return err?err:I9100_CM3663_IO;
 }
 d->enabled=1;d->state=I9100_CM3663_RUNNING;return 0;
}
int i9100_cm3663_init(struct i9100_cm3663 *d,const struct i9100_cm3663_io *io,
                      const struct i9100_cm3663_profile *p)
{
 if(!d||!io||!p)return I9100_CM3663_ARGUMENT;
 if(misaligned(d,__alignof__(*d))||bad_span(d,sizeof(*d))||
    misaligned(io,__alignof__(*io))||bad_span(io,sizeof(*io))||
    misaligned(p,__alignof__(*p))||bad_span(p,sizeof(*p)))return I9100_CM3663_ARGUMENT;
 if(overlap(d,sizeof(*d),io,sizeof(*io))||overlap(d,sizeof(*d),p,sizeof(*p))||
    overlap(io,sizeof(*io),p,sizeof(*p)))return I9100_CM3663_ARGUMENT;
 if(!io->transfer||!io->claim||!io->release||!io->now_ns||!io->delay_us||
    !io->owner_acquire||!io->owner_release||!io->owner_check)return I9100_CM3663_ARGUMENT;
 if(!extent_ok(io))return I9100_CM3663_ARGUMENT;
 if(io->parent_bytes){
  const void *base=(const void *)io->parent_base;size_t n=io->parent_bytes;
  if(overlap(d,sizeof(*d),base,n)||overlap(io,sizeof(*io),base,n)||
     overlap(p,sizeof(*p),base,n))return I9100_CM3663_ARGUMENT;
 }
 if(d->initialized)return I9100_CM3663_ARGUMENT; /* busy/live owner not overwritten */
 if(p->schema!=I9100_CM3663_SCHEMA||p->variant!=I9100_CM3663_U1_PROFILE)
  return I9100_CM3663_ARGUMENT;
 memset(d,0,sizeof(*d));d->io=*io;d->profile=*p;d->initialized=1;return 0;
}
int i9100_cm3663_enable(struct i9100_cm3663 *d,int enabled)
{
 if(!dvalid(d)||(enabled!=0&&enabled!=1))return I9100_CM3663_ARGUMENT;
 if(d->busy)return I9100_CM3663_BUSY;
 if(d->closed)return I9100_CM3663_STATE;
 if(!enabled){
  if(d->state==I9100_CM3663_OFF)return 0; /* idempotent, zero I/O */
  if(d->state!=I9100_CM3663_RUNNING&&d->state!=I9100_CM3663_FAULT)return I9100_CM3663_STATE;
  d->busy=1;
  int e=cleanup(d);d->busy=0;
  if(e)return e;
  d->enabled=0;d->state=I9100_CM3663_OFF;return 0;
 }
 if(d->state==I9100_CM3663_RUNNING)return 0; /* idempotent, zero I/O */
 if(d->state!=I9100_CM3663_OFF)return I9100_CM3663_STATE;
 d->busy=1;
 int e=open_path(d);d->busy=0;return e;
}
int i9100_cm3663_sample(struct i9100_cm3663 *d,struct i9100_cm3663_sample *out)
{
 if(!dvalid(d)||!ovalid(d,out,sizeof(*out),__alignof__(*out)))return I9100_CM3663_ARGUMENT;
 if(d->busy)return I9100_CM3663_BUSY;
 if(d->closed)return I9100_CM3663_STATE;
 if(d->state==I9100_CM3663_OFF)return I9100_CM3663_DISABLED;
 if(d->state!=I9100_CM3663_RUNNING)return I9100_CM3663_STATE;
 d->busy=1;
 uint64_t now=d->io.now_ns(d->io.cookie);
 if(now<d->last_now){
  first_fail(d,I9100_CM3663_CLOCK);d->state=I9100_CM3663_FAULT;
  d->busy=0;return I9100_CM3663_CLOCK;
 }
 if(now<d->next_deadline){
  if(now==d->last_now){
   if(d->frozen<UINT32_MAX)d->frozen++;
   if(d->frozen>FROZEN_BOUND){
    first_fail(d,I9100_CM3663_CLOCK);d->state=I9100_CM3663_FAULT;
    d->busy=0;return I9100_CM3663_CLOCK;
   }
  }else{d->frozen=0;d->last_now=now;}
  d->busy=0;return I9100_CM3663_PENDING;
 }
 d->frozen=0;d->last_now=now;
 int e=d->io.claim(d->io.cookie);
 if(e){d->busy=0;return I9100_CM3663_BUSY;} /* owner kept, transient contention */
 int qualified=(d->io.owner_check(d->io.cookie)==1);
 uint8_t lo=0,hi=0;int r=0;
 if(qualified){
  r=tx(d,INIT7,1,&lo,OP_BUDGET);   /* ALS_LSB wire 7-bit 0x11 */
  if(!r)r=tx(d,ALS7,1,&hi,OP_BUDGET); /* ALS_MSB wire 7-bit 0x10 */
 }
 d->io.release(d->io.cookie);
 if(!qualified){ /* unqualified owner: zero transfers, debt kept */
  sat(&d->faults);first_fail(d,I9100_CM3663_IO);d->state=I9100_CM3663_FAULT;
  d->busy=0;return I9100_CM3663_IO;
 }
 if(r){
  sat(&d->faults);first_fail(d,I9100_CM3663_IO);d->state=I9100_CM3663_FAULT;
  d->busy=0;return I9100_CM3663_IO;
 }
 uint64_t done=d->io.now_ns(d->io.cookie);
 if(done<now){
  first_fail(d,I9100_CM3663_CLOCK);d->state=I9100_CM3663_FAULT;
  d->busy=0;return I9100_CM3663_CLOCK;
 }
 if(d->sequence==UINT32_MAX){
  first_fail(d,I9100_CM3663_OVERFLOW);d->state=I9100_CM3663_FAULT;
  d->busy=0;return I9100_CM3663_OVERFLOW;
 }
 if(done>UINT64_MAX-PERIOD_NS){
  first_fail(d,I9100_CM3663_CLOCK);d->state=I9100_CM3663_FAULT;
  d->busy=0;return I9100_CM3663_CLOCK;
 }
 d->next_deadline=done+PERIOD_NS;
 out->timestamp_ns=done;out->sequence=++d->sequence;out->status=I9100_CM3663_SAMPLE_VALID;
 out->raw16=(uint16_t)((unsigned)hi<<8|lo);out->vendor_estimate=(uint32_t)out->raw16*5U;
 sat(&d->samples);
 d->busy=0;return 0;
}
int i9100_cm3663_status(const struct i9100_cm3663 *d,struct i9100_cm3663_status *out)
{
 if(!dvalid(d)||!ovalid(d,out,sizeof(*out),__alignof__(*out)))return I9100_CM3663_ARGUMENT;
 if(d->busy)return I9100_CM3663_BUSY; /* consistent snapshot, never torn */
 memset(out,0,sizeof(*out));
 out->state=d->state;out->enabled=d->enabled;out->owner=d->owner;
 out->sequence=d->sequence;out->samples=d->samples;out->faults=d->faults;
 out->transactions=d->transactions;out->frozen=d->frozen;out->closed=d->closed;
 out->last_error=d->last_error;out->cleanup_error=d->cleanup_error;
 return 0;
}
int i9100_cm3663_close(struct i9100_cm3663 *d)
{
 if(!dvalid(d))return I9100_CM3663_ARGUMENT;
 if(d->busy)return I9100_CM3663_BUSY;
 if(d->closed)return 0; /* idempotent: zero repeat I/O, never fake-releases */
 d->busy=1;
 if(d->state==I9100_CM3663_OFF){
  d->closed=1;d->state=I9100_CM3663_CLOSED;d->busy=0;return 0;
 }
 if(d->state!=I9100_CM3663_RUNNING&&d->state!=I9100_CM3663_FAULT&&
    d->state!=I9100_CM3663_CLEANUP_PENDING){d->busy=0;return I9100_CM3663_STATE;}
 int e=cleanup(d);d->busy=0;
 if(e)return e;
 d->enabled=0;d->closed=1;d->state=I9100_CM3663_CLOSED;return 0;
}
