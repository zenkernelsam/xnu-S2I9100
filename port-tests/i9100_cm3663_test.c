/* SPDX-License-Identifier: BSD-2-Clause */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "i9100_cm3663.h"
#include "i9100_i2c_gpio.h"
struct log_ent{uint8_t addr,read,len,data,depth;};
struct model{
 struct log_ent log[512];unsigned logn,locked,transactions;
 unsigned fail_at,partial_at,posret_at,wild_at,nack_until;int fail_err;unsigned fail_done;
 int owner,acq,rel,chk,owner_acq_fail,owner_rel_fail,owner_lost,chk_ret;
 int claim_fail,delays;uint64_t ns;
 uint8_t lsb,msb;
 struct i9100_cm3663 *dev;int reenter,reenter_tx,nested;
};
static struct model m;
static struct i9100_cm3663_sample nested_out;
static struct i9100_cm3663_status nested_st;
static void reset(void){memset(&m,0,sizeof(m));m.nested=999;}
static int nested_call(struct model *p,int which)
{
 switch(which){
 case 1:return i9100_cm3663_close(p->dev);
 case 2:return i9100_cm3663_enable(p->dev,0);
 case 3:return i9100_cm3663_sample(p->dev,&nested_out);
 default:return i9100_cm3663_status(p->dev,&nested_st);
 }
}
static int claim(void *c){struct model *p=c;if(p->claim_fail)return -1;p->locked++;
 if(p->reenter){int w=p->reenter;p->reenter=0;p->nested=nested_call(p,w);}return 0;}
static void release(void *c){struct model *p=c;assert(p->locked);p->locked--;}
static uint64_t now(void *c){return ((struct model *)c)->ns;}
static int delay(void *c,uint32_t us){struct model *p=c;p->ns+=us*1000ULL;p->delays++;return 0;}
static int oacq(void *c){struct model *p=c;p->acq++;if(p->reenter){int w=p->reenter;p->reenter=0;p->nested=nested_call(p,w);}
 if(p->owner_acq_fail)return -1;p->owner=1;return 0;}
static int orel(void *c){struct model *p=c;p->rel++;if(p->owner_rel_fail)return -1;p->owner=0;return 0;}
static int ochk(void *c){struct model *p=c;p->chk++;if(p->chk_ret)return p->chk_ret;return p->owner_lost?0:p->owner;}
static int transfer(void *c,const struct i9100_i2c_message *msgs,unsigned count,unsigned *done)
{
 struct model *p=c;assert(p->locked);assert(count==1);*done=0;p->transactions++;
 struct log_ent *e=&p->log[p->logn++];
 e->addr=msgs[0].address;e->read=msgs[0].read;e->len=msgs[0].length;e->depth=p->locked;
 if(!msgs[0].read)e->data=msgs[0].bytes[0];
 if(msgs[0].read&&msgs[0].bytes)msgs[0].bytes[0]=msgs[0].address==0x11?p->lsb:(msgs[0].address==0x10?p->msb:0x5a);
 if(p->reenter_tx){int w=p->reenter_tx;p->reenter_tx=0;p->nested=nested_call(p,w);}
 if(p->transactions<=p->nack_until)return I9100_I2C_ADDRESS_NACK;
 if(p->transactions==p->fail_at){*done=p->fail_done;return p->fail_err;}
 if(p->transactions==p->partial_at){return 0;}
 if(p->transactions==p->posret_at)return 1;
 if(p->transactions==p->wild_at){*done=2;return 0;}
 *done=1;return 0;
}
static struct i9100_cm3663_io io={&m,transfer,claim,release,now,delay,oacq,orel,ochk,
                                 (uintptr_t)&m,(uint32_t)sizeof(m)};
static const struct i9100_cm3663_profile prof={I9100_CM3663_SCHEMA,I9100_CM3663_U1_PROFILE};
static void fresh(struct i9100_cm3663 *d){reset();memset(d,0,sizeof(*d));m.dev=d;assert(!i9100_cm3663_init(d,&io,&prof));}
static unsigned count_addr(unsigned addr){unsigned n=0;for(unsigned i=0;i<m.logn;i++)if(m.log[i].addr==addr)n++;return n;}
static void no_ps_led(void){for(unsigned i=0;i<m.logn;i++)assert(m.log[i].addr!=0x58&&m.log[i].addr!=0x59);}
static void open_ok(struct i9100_cm3663 *d){assert(!i9100_cm3663_enable(d,1));assert(d->state==I9100_CM3663_RUNNING&&d->owner);}
static void t_init_disabled(void)
{
 struct i9100_cm3663 d;fresh(&d);
 struct i9100_cm3663_sample s;memset(&s,0xa5,sizeof(s));
 assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_DISABLED&&!m.transactions&&!m.acq);
 assert(!i9100_cm3663_enable(&d,0)&&!m.transactions&&!m.acq); /* idempotent, zero I/O */
 assert(!i9100_cm3663_close(&d)&&d.closed&&d.state==I9100_CM3663_CLOSED);
 assert(!i9100_cm3663_close(&d)&&!m.transactions); /* repeat close: zero I/O */
 no_ps_led();
}
static void t_init_args(void)
{
 struct i9100_cm3663 d;fresh(&d);
 assert(i9100_cm3663_init(&d,&io,&prof)==I9100_CM3663_ARGUMENT); /* live owner not overwritten */
 memset(&d,0,sizeof(d));
 assert(i9100_cm3663_init(0,&io,&prof)==I9100_CM3663_ARGUMENT);
 assert(i9100_cm3663_init(&d,0,&prof)==I9100_CM3663_ARGUMENT);
 assert(i9100_cm3663_init(&d,&io,0)==I9100_CM3663_ARGUMENT);
 struct i9100_cm3663_profile bad=prof;
 bad.schema=0;assert(i9100_cm3663_init(&d,&io,&bad)==I9100_CM3663_ARGUMENT);
 bad=prof;bad.variant=7;assert(i9100_cm3663_init(&d,&io,&bad)==I9100_CM3663_ARGUMENT);
 struct i9100_cm3663_io bio=io;bio.transfer=0;
 assert(i9100_cm3663_init(&d,&bio,&prof)==I9100_CM3663_ARGUMENT);
 bio=io;bio.owner_acquire=0;assert(i9100_cm3663_init(&d,&bio,&prof)==I9100_CM3663_ARGUMENT);
 assert(i9100_cm3663_init(&d,&io,(const struct i9100_cm3663_profile *)&d)==I9100_CM3663_ARGUMENT); /* profile aliases self */
 uint8_t raw[sizeof(d)+1];memset(raw,0,sizeof(raw));
 assert(i9100_cm3663_init((struct i9100_cm3663 *)(raw+1),&io,&prof)==I9100_CM3663_ARGUMENT);
 /* parent extent contract: cookie set requires a real covering extent */
 bio=io;bio.parent_base=0;bio.parent_bytes=0;
 assert(i9100_cm3663_init(&d,&bio,&prof)==I9100_CM3663_ARGUMENT);
 bio=io;bio.parent_bytes=(uint32_t)sizeof(m)-4; /* cookie not fully inside? base ok, extent short but still covers cookie */
 assert(i9100_cm3663_init(&d,&bio,&prof)==0);memset(&d,0,sizeof(d)); /* cookie inside, short tail legal */
 bio=io;bio.parent_base=(uintptr_t)&m+8; /* cookie before extent start */
 assert(i9100_cm3663_init(&d,&bio,&prof)==I9100_CM3663_ARGUMENT);
 bio=io;bio.parent_base=(uintptr_t)&m+1; /* misaligned extent base */
 assert(i9100_cm3663_init(&d,&bio,&prof)==I9100_CM3663_ARGUMENT);
 bio=io;bio.parent_base=UINT64_MAX-8;bio.parent_bytes=64; /* wrapping extent */
 assert(i9100_cm3663_init(&d,&bio,&prof)==I9100_CM3663_ARGUMENT);
 bio=io;bio.parent_base=(uintptr_t)&d;bio.parent_bytes=sizeof(d); /* extent covers device itself */
 assert(i9100_cm3663_init(&d,&bio,&prof)==I9100_CM3663_ARGUMENT);
 bio=io;bio.cookie=0;bio.parent_base=(uintptr_t)&m;bio.parent_bytes=sizeof(m); /* no cookie -> no extent */
 assert(i9100_cm3663_init(&d,&bio,&prof)==I9100_CM3663_ARGUMENT);
 bio=io;bio.parent_base=(uintptr_t)&bio;bio.parent_bytes=sizeof(bio); /* cookie outside extent -> reject */
 assert(i9100_cm3663_init(&d,&bio,&prof)==I9100_CM3663_ARGUMENT);
 /* declared extent legitimately contains cookie AND device storage -> reject */
 static struct{struct model pm;struct i9100_cm3663 dev;}shared;
 struct i9100_cm3663_io eio=io;eio.cookie=&shared.pm;
 eio.parent_base=(uintptr_t)&shared.pm;eio.parent_bytes=(uint32_t)sizeof(shared);
 memset(&shared.dev,0,sizeof(shared.dev));
 assert(i9100_cm3663_init(&shared.dev,&eio,&prof)==I9100_CM3663_ARGUMENT);
 /* declared extent contains cookie AND the io argument itself -> reject */
 static struct{struct model pm;struct i9100_cm3663_io eio;}shared2;
 shared2.eio=io;shared2.eio.cookie=&shared2.pm;
 shared2.eio.parent_base=(uintptr_t)&shared2.pm;shared2.eio.parent_bytes=(uint32_t)sizeof(shared2);
 assert(i9100_cm3663_init(&d,&shared2.eio,&prof)==I9100_CM3663_ARGUMENT);
}
static void t_open_sequence(void)
{
 struct i9100_cm3663 d;fresh(&d);open_ok(&d);
 assert(m.acq==1&&d.enabled);
 /* ARA x3 reads at 7-bit 0x0c, each inside own claim window */
 unsigned ara=0;for(unsigned i=0;i<m.logn;i++)if(m.log[i].addr==0x0c){assert(m.log[i].read&&m.log[i].len==1);ara++;}
 assert(ara==3);
 /* INIT write {0x11,W,0x20} then ALS_CMD write {0x10,W,0x00} */
 assert(m.log[3].addr==0x11&&!m.log[3].read&&m.log[3].len==1&&m.log[3].data==0x20);
 assert(m.log[4].addr==0x10&&!m.log[4].read&&m.log[4].len==1&&m.log[4].data==0x00);
 assert(m.logn==5&&!m.locked);
 assert(d.state==I9100_CM3663_RUNNING);
 no_ps_led();
}
static void t_ara_tolerance(void)
{
 struct i9100_cm3663 d;
 /* one NACK then success within the 2-attempt ARA budget -> proceeds */
 {fresh(&d);m.fail_at=1;m.fail_err=I9100_I2C_ADDRESS_NACK;
  assert(!i9100_cm3663_enable(&d,1)&&d.state==I9100_CM3663_RUNNING);
  assert(count_addr(0x0c)==4); /* 2 attempts round1 + 1+1 */
  no_ps_led();}
 /* all six ARA attempts NACK -> tolerated, startup still proceeds */
 {struct i9100_cm3663 d2;fresh(&d2);m.nack_until=6;
  assert(!i9100_cm3663_enable(&d2,1));
  assert(count_addr(0x0c)==6&&d2.state==I9100_CM3663_RUNNING);no_ps_led();}
 /* non-NACK ARA error (TIMEOUT) -> abort, owner released, state OFF */
 {struct i9100_cm3663 d3;fresh(&d3);m.fail_at=1;m.fail_err=I9100_I2C_TIMEOUT;
  assert(i9100_cm3663_enable(&d3,1)==I9100_CM3663_IO);
  assert(d3.state==I9100_CM3663_OFF&&!d3.owner);
  unsigned shutdown=0;for(unsigned i=0;i<m.logn;i++)if(m.log[i].addr==0x10&&!m.log[i].read&&m.log[i].data==0x01)shutdown++;
  assert(shutdown==1); /* bounded shutdown attempt inside cleanup */
  assert(m.rel==1);no_ps_led();}
}
static void t_first_sample(void)
{
 struct i9100_cm3663 d;fresh(&d);open_ok(&d);
 m.lsb=0x34;m.msb=0x12;
 struct i9100_cm3663_sample s;memset(&s,0xa5,sizeof(s));struct i9100_cm3663_sample old=s;
 assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_PENDING&&!memcmp(&s,&old,sizeof(old)));
 unsigned base=m.transactions;
 m.ns=300000000ULL; /* deadline reached */
 assert(!i9100_cm3663_sample(&d,&s));
 assert(m.transactions==base+2);
 /* LSB first (0x11 read) then MSB (0x10 read) inside ONE claim window */
 unsigned i=m.logn;assert(m.log[i-2].addr==0x11&&m.log[i-2].read&&m.log[i-2].len==1);
 assert(m.log[i-1].addr==0x10&&m.log[i-1].read&&m.log[i-1].len==1);
 assert(m.log[i-2].depth==1&&m.log[i-1].depth==1&&!m.locked);
 assert(s.raw16==0x1234&&s.vendor_estimate==0x1234*5&&s.sequence==1&&s.timestamp_ns==300000000ULL&&s.status==I9100_CM3663_SAMPLE_VALID);
 no_ps_led();
}
static void t_period_and_estimate(void)
{
 struct i9100_cm3663 d;fresh(&d);open_ok(&d);
 m.ns=300000000ULL;struct i9100_cm3663_sample s;
 assert(!i9100_cm3663_sample(&d,&s));
 m.ns=499999999ULL;assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_PENDING);
 m.ns=500000000ULL;m.lsb=0xff;m.msb=0xff;
 assert(!i9100_cm3663_sample(&d,&s)&&s.sequence==2);
 assert(s.raw16==0xffff&&s.vendor_estimate==327675U);
 assert(!i9100_cm3663_close(&d));
 assert(m.log[m.logn-1].addr==0x10&&!m.log[m.logn-1].read&&m.log[m.logn-1].data==0x01); /* ALS_CMD=1 shutdown */
 assert(m.rel==1&&!d.owner);
 no_ps_led();
}
static void t_read_failures(void)
{
 struct i9100_cm3663 d;
 /* partial: return0 + completed=0 is failure, no publish, FAULT */
 {fresh(&d);open_ok(&d);m.ns=300000000ULL;m.partial_at=m.transactions+1;
  struct i9100_cm3663_sample s;memset(&s,0xa5,sizeof(s));struct i9100_cm3663_sample old=s;
  assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_IO&&d.state==I9100_CM3663_FAULT);
  assert(!memcmp(&s,&old,sizeof(s)));}
 /* positive return + completed0 -> failure */
 {fresh(&d);open_ok(&d);m.ns=300000000ULL;m.posret_at=m.transactions+1;
  struct i9100_cm3663_sample s;assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_IO);}
 /* return 0 but completed>count -> hard failure, never success */
 {fresh(&d);open_ok(&d);m.ns=300000000ULL;m.wild_at=m.transactions+1;
  struct i9100_cm3663_sample s;assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_IO);}
 /* ADDRESS_NACK with completed!=0 -> contradictory, hard failure, NO retry */
 {fresh(&d);m.fail_at=1;m.fail_err=I9100_I2C_ADDRESS_NACK;m.fail_done=1;
  assert(i9100_cm3663_enable(&d,1)==I9100_CM3663_IO);
  assert(d.state==I9100_CM3663_OFF&&count_addr(0x0c)==1&&!d.owner);}
 {fresh(&d);m.fail_at=1;m.fail_err=I9100_I2C_ADDRESS_NACK;m.fail_done=2;
  assert(i9100_cm3663_enable(&d,1)==I9100_CM3663_IO);
  assert(d.state==I9100_CM3663_OFF&&count_addr(0x0c)==1);}
 /* same contradiction at sample time: single attempt, no blind retry */
 {fresh(&d);open_ok(&d);m.ns=300000000ULL;unsigned base=m.transactions;
  m.fail_at=base+1;m.fail_err=I9100_I2C_ADDRESS_NACK;m.fail_done=1;
  struct i9100_cm3663_sample s;
  assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_IO);
  assert(m.transactions==base+1&&d.state==I9100_CM3663_FAULT);}
 /* MSB fails after LSB ok -> nothing published */
 {fresh(&d);open_ok(&d);m.ns=300000000ULL;m.fail_at=m.transactions+2;m.fail_err=I9100_I2C_IO;
  struct i9100_cm3663_sample s;memset(&s,0xa5,sizeof(s));
  assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_IO&&!d.sequence);}
 /* TIMEOUT/DATA_NACK/ARBITRATION: single attempt, no blind retry */
 int errs[3]={I9100_I2C_TIMEOUT,I9100_I2C_DATA_NACK,I9100_I2C_ARBITRATION};
 for(int k=0;k<3;k++){fresh(&d);open_ok(&d);m.ns=300000000ULL;
  unsigned base=m.transactions;m.fail_at=base+1;m.fail_err=errs[k];
  struct i9100_cm3663_sample s;
  assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_IO&&m.transactions==base+1&&d.state==I9100_CM3663_FAULT);}
 /* ADDRESS_NACK retried to budget 10 then FAULT */
 {fresh(&d);open_ok(&d);m.ns=300000000ULL;unsigned base=m.transactions;
  m.nack_until=base+10;
  struct i9100_cm3663_sample s;
  assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_IO);
  assert(m.transactions==base+10&&d.state==I9100_CM3663_FAULT);}
 no_ps_led();
}
static void t_sample_gates(void)
{
 struct i9100_cm3663 d;fresh(&d);open_ok(&d);m.ns=300000000ULL;
 assert(i9100_cm3663_sample(&d,0)==I9100_CM3663_ARGUMENT);
 struct i9100_cm3663_sample s;
 assert(i9100_cm3663_sample(&d,&s)==0);
 uint8_t raw[sizeof(s)+1];
 assert(i9100_cm3663_sample(&d,(struct i9100_cm3663_sample *)(raw+1))==I9100_CM3663_ARGUMENT);
 /* out aliasing device storage */
 assert(i9100_cm3663_sample(&d,(struct i9100_cm3663_sample *)&d)==I9100_CM3663_ARGUMENT);
 /* out aliasing the declared parent extent (whole range, not just cookie) */
 {struct model saved=m;unsigned base=m.transactions;
  assert(i9100_cm3663_sample(&d,(struct i9100_cm3663_sample *)&m)==I9100_CM3663_ARGUMENT);
  assert(!memcmp(&saved,&m,sizeof(m))&&m.transactions==base);}
 {struct model saved=m;
  struct i9100_cm3663_status *st=(struct i9100_cm3663_status *)&m;
  assert(i9100_cm3663_status(&d,st)==I9100_CM3663_ARGUMENT);
  assert(!memcmp(&saved,&m,sizeof(m)));}
 /* tail/padding of the parent extent counts too */
 {struct model saved=m;
  uint8_t *tail=(uint8_t *)&m+sizeof(m)-4;
  assert(i9100_cm3663_sample(&d,(struct i9100_cm3663_sample *)tail)==I9100_CM3663_ARGUMENT);
  assert(!memcmp(&saved,&m,sizeof(m)));}
 assert(!i9100_cm3663_close(&d));
 assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_STATE);
 {struct i9100_cm3663 d2;fresh(&d2);
  assert(i9100_cm3663_sample(&d2,&s)==I9100_CM3663_DISABLED);}
 no_ps_led();
}
static void t_claim_busy_owner_lost(void)
{
 struct i9100_cm3663 d;fresh(&d);open_ok(&d);m.ns=300000000ULL;
 m.claim_fail=1;struct i9100_cm3663_sample s;memset(&s,0xa5,sizeof(s));struct i9100_cm3663_sample old=s;
 assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_BUSY);
 assert(d.state==I9100_CM3663_RUNNING&&d.owner&&!memcmp(&s,&old,sizeof(s)));
 m.claim_fail=0;assert(!i9100_cm3663_sample(&d,&s));
 /* owner lost before read -> FAULT, zero transfers, debt kept */
 {struct i9100_cm3663 d2;fresh(&d2);open_ok(&d2);m.ns=300000000ULL;m.owner_lost=1;
  unsigned base=m.transactions;
  assert(i9100_cm3663_sample(&d2,&s)==I9100_CM3663_IO&&d2.state==I9100_CM3663_FAULT);
  assert(m.transactions==base&&d2.owner&&!m.rel);}
 /* noncanonical owner_check returns (2 / -1) are NOT qualification */
 {struct i9100_cm3663 d3;fresh(&d3);open_ok(&d3);m.ns=300000000ULL;m.chk_ret=2;
  unsigned base=m.transactions;
  assert(i9100_cm3663_sample(&d3,&s)==I9100_CM3663_IO&&d3.state==I9100_CM3663_FAULT);
  assert(m.transactions==base);}
 {struct i9100_cm3663 d4;fresh(&d4);open_ok(&d4);m.ns=300000000ULL;m.chk_ret=-1;
  assert(i9100_cm3663_sample(&d4,&s)==I9100_CM3663_IO&&d4.state==I9100_CM3663_FAULT);}
 no_ps_led();
}
static void t_clock_faults(void)
{
 struct i9100_cm3663 d;
 /* backward clock -> CLOCK fault */
 {fresh(&d);open_ok(&d);m.ns=400000000ULL;d.last_now=400000000ULL;m.ns=399000000ULL;
  struct i9100_cm3663_sample s;
  assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_CLOCK&&d.state==I9100_CM3663_FAULT);}
 /* frozen clock: identical now -> bounded PENDING then CLOCK fault */
 {fresh(&d);open_ok(&d);m.ns=1000ULL;d.last_now=1000ULL;
  struct i9100_cm3663_sample s;int r=0;
  for(unsigned i=0;i<1030;i++){r=i9100_cm3663_sample(&d,&s);if(r!=I9100_CM3663_PENDING)break;}
  assert(r==I9100_CM3663_CLOCK&&d.state==I9100_CM3663_FAULT&&d.frozen>1024);}
 /* deadline overflow at open: clock rejected BEFORE owner acquire or I/O */
 {fresh(&d);m.ns=UINT64_MAX-100000000ULL;
  assert(i9100_cm3663_enable(&d,1)==I9100_CM3663_CLOCK);
  assert(d.state==I9100_CM3663_OFF&&!d.owner&&!m.acq&&!m.transactions);
  assert(d.last_error==I9100_CM3663_CLOCK);}
 /* sequence saturation: no silent wrap */
 {fresh(&d);open_ok(&d);m.ns=300000000ULL;d.sequence=UINT32_MAX;
  struct i9100_cm3663_sample s;memset(&s,0xa5,sizeof(s));struct i9100_cm3663_sample old=s;
  assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_OVERFLOW&&d.state==I9100_CM3663_FAULT);
  assert(!memcmp(&s,&old,sizeof(s))&&d.sequence==UINT32_MAX);}
 no_ps_led();
}
static void t_open_failures(void)
{
 struct i9100_cm3663 d;
 /* owner_acquire fails -> OFF, zero transactions */
 {fresh(&d);m.owner_acq_fail=1;
  assert(i9100_cm3663_enable(&d,1)==I9100_CM3663_IO);
  assert(d.state==I9100_CM3663_OFF&&!m.transactions&&!d.owner);}
 /* INIT write fails (non-NACK) -> shutdown attempt + owner released + OFF */
 {fresh(&d);m.fail_at=4;m.fail_err=I9100_I2C_IO; /* tx4 = INIT */
  assert(i9100_cm3663_enable(&d,1)==I9100_CM3663_IO);
  assert(d.state==I9100_CM3663_OFF&&!d.owner&&m.rel==1);}
 /* ALS_CMD write fails -> same unwind */
 {fresh(&d);m.fail_at=5;m.fail_err=I9100_I2C_IO;
  assert(i9100_cm3663_enable(&d,1)==I9100_CM3663_IO);
  assert(d.state==I9100_CM3663_OFF&&!d.owner);}
 /* owner_release fails during open cleanup -> CLEANUP_PENDING, owner kept */
 {fresh(&d);m.fail_at=4;m.fail_err=I9100_I2C_IO;m.owner_rel_fail=1;
  assert(i9100_cm3663_enable(&d,1)==I9100_CM3663_IO);
  assert(d.state==I9100_CM3663_CLEANUP_PENDING&&d.owner);
  m.owner_rel_fail=0;assert(!i9100_cm3663_close(&d));
  assert(d.closed&&d.state==I9100_CM3663_CLOSED&&!d.owner);}
 no_ps_led();
}
static void t_close_semantics(void)
{
 struct i9100_cm3663 d;
 /* shutdown write fails: CLEANUP_PENDING keeps owner; repeat close retries */
 {fresh(&d);open_ok(&d);m.fail_at=m.transactions+1;m.fail_err=I9100_I2C_IO;
  assert(i9100_cm3663_close(&d)==I9100_CM3663_IO);
  assert(d.state==I9100_CM3663_CLEANUP_PENDING&&d.owner&&!d.closed);
  assert(!i9100_cm3663_close(&d)); /* retry succeeds */
  assert(d.closed&&d.state==I9100_CM3663_CLOSED&&!d.owner);
  unsigned base=m.transactions;assert(!i9100_cm3663_close(&d)&&m.transactions==base);}
 /* owner_release fail -> retained owner, not fake-released */
 {fresh(&d);open_ok(&d);m.owner_rel_fail=1;
  assert(i9100_cm3663_close(&d)==I9100_CM3663_IO);
  assert(d.owner&&d.state==I9100_CM3663_CLEANUP_PENDING&&!d.closed);
  m.owner_rel_fail=0;assert(!i9100_cm3663_close(&d)&&!d.owner&&d.closed);}
 /* owner lost: close does ZERO I/O, never releases a foreign owner,
  * keeps the debt in CLEANUP_PENDING; recovery allows a real close */
 {fresh(&d);open_ok(&d);m.owner_lost=1;unsigned base=m.transactions;
  assert(i9100_cm3663_close(&d)==I9100_CM3663_IO);
  assert(m.transactions==base&&!d.closed&&d.owner&&!m.rel);
  assert(d.state==I9100_CM3663_CLEANUP_PENDING&&d.cleanup_error==I9100_CM3663_IO);
  m.owner_lost=0;assert(!i9100_cm3663_close(&d));
  assert(d.closed&&d.state==I9100_CM3663_CLOSED&&!d.owner);}
 /* noncanonical check on close is equally unqualified */
 {fresh(&d);open_ok(&d);m.chk_ret=7;
  assert(i9100_cm3663_close(&d)==I9100_CM3663_IO&&d.owner&&!d.closed);}
 no_ps_led();
}
static void t_enable_args(void)
{
 struct i9100_cm3663 d;fresh(&d);
 assert(i9100_cm3663_enable(&d,2)==I9100_CM3663_ARGUMENT);
 assert(i9100_cm3663_enable(&d,-1)==I9100_CM3663_ARGUMENT);
 open_ok(&d);unsigned base=m.transactions;
 assert(!i9100_cm3663_enable(&d,1)&&m.transactions==base); /* idempotent open */
 assert(!i9100_cm3663_close(&d));
 assert(i9100_cm3663_enable(&d,1)==I9100_CM3663_STATE); /* closed terminal */
 no_ps_led();
}
static void t_status_copy(void)
{
 struct i9100_cm3663 d;fresh(&d);open_ok(&d);
 m.ns=300000000ULL;struct i9100_cm3663_sample s;
 assert(!i9100_cm3663_sample(&d,&s));
 struct i9100_cm3663_status st;
 assert(!i9100_cm3663_status(&d,&st));
 assert(st.state==I9100_CM3663_RUNNING&&st.samples==1&&st.sequence==1&&st.owner&&st.transactions==7&&!st.closed);
 assert(!st.last_error&&!st.cleanup_error);
 assert(i9100_cm3663_status(&d,0)==I9100_CM3663_ARGUMENT);
 no_ps_led();
}
static void t_reentrant(void)
{
 struct i9100_cm3663 d;
 /* synchronous close inside owner_acquire -> BUSY, open still completes */
 {fresh(&d);m.reenter=1;
  assert(!i9100_cm3663_enable(&d,1));
  assert(m.nested==I9100_CM3663_BUSY&&!d.closed&&d.state==I9100_CM3663_RUNNING&&d.owner);}
 /* synchronous enable(0) inside owner_acquire -> BUSY */
 {fresh(&d);m.reenter=2;
  assert(!i9100_cm3663_enable(&d,1));
  assert(m.nested==I9100_CM3663_BUSY&&d.state==I9100_CM3663_RUNNING);}
 /* synchronous sample inside owner_acquire -> BUSY */
 {fresh(&d);m.reenter=3;
  assert(!i9100_cm3663_enable(&d,1));
  assert(m.nested==I9100_CM3663_BUSY&&d.state==I9100_CM3663_RUNNING);}
 /* synchronous status inside owner_acquire -> BUSY snapshot policy */
 {fresh(&d);m.reenter=4;
  assert(!i9100_cm3663_enable(&d,1));
  assert(m.nested==I9100_CM3663_BUSY&&d.state==I9100_CM3663_RUNNING);}
 /* reentrant close inside a transfer callback -> BUSY, sample unaffected */
 {fresh(&d);open_ok(&d);m.ns=300000000ULL;m.reenter_tx=1;
  struct i9100_cm3663_sample s;
  assert(!i9100_cm3663_sample(&d,&s));
  assert(m.nested==I9100_CM3663_BUSY&&!d.closed&&d.state==I9100_CM3663_RUNNING&&s.sequence==1);}
 /* reentrant close during claim window -> BUSY */
 {fresh(&d);open_ok(&d);m.ns=600000000ULL;m.reenter=1;
  struct i9100_cm3663_sample s;
  assert(!i9100_cm3663_sample(&d,&s));
  assert(m.nested==I9100_CM3663_BUSY&&d.state==I9100_CM3663_RUNNING);}
 /* reentrant sample inside a transfer callback -> BUSY */
 {fresh(&d);open_ok(&d);m.ns=300000000ULL;m.reenter_tx=3;
  struct i9100_cm3663_sample s;
  assert(!i9100_cm3663_sample(&d,&s));
  assert(m.nested==I9100_CM3663_BUSY&&s.sequence==1);}
 no_ps_led();
}
static void t_error_receipt(void)
{
 struct i9100_cm3663 d;
 /* open failure preserves the first error even after a clean unwind */
 {fresh(&d);m.fail_at=4;m.fail_err=I9100_I2C_TIMEOUT;
  assert(i9100_cm3663_enable(&d,1)==I9100_CM3663_IO);
  struct i9100_cm3663_status st;assert(!i9100_cm3663_status(&d,&st));
  assert(st.last_error==I9100_CM3663_IO&&!st.cleanup_error);}
 /* later fault does not overwrite the first error */
 {fresh(&d);open_ok(&d);m.ns=300000000ULL;m.fail_at=m.transactions+1;m.fail_err=I9100_I2C_TIMEOUT;
  struct i9100_cm3663_sample s;assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_IO);
  m.fail_at=0;m.owner_lost=1;assert(i9100_cm3663_close(&d)==I9100_CM3663_IO);
  struct i9100_cm3663_status st;assert(!i9100_cm3663_status(&d,&st));
  assert(st.last_error==I9100_CM3663_IO&&st.cleanup_error==I9100_CM3663_IO);}
 /* pure cleanup failure: last_error untouched, cleanup_error records it */
 {fresh(&d);open_ok(&d);m.owner_rel_fail=1;
  assert(i9100_cm3663_close(&d)==I9100_CM3663_IO);
  struct i9100_cm3663_status st;assert(!i9100_cm3663_status(&d,&st));
  assert(!st.last_error&&st.cleanup_error==I9100_CM3663_IO);}
 no_ps_led();
}
static void t_saturation(void)
{
 struct i9100_cm3663 d;
 /* transaction counter saturates instead of wrapping */
 {fresh(&d);open_ok(&d);d.transactions=UINT32_MAX;
  assert(!i9100_cm3663_close(&d)&&d.transactions==UINT32_MAX);}
 /* sample/fault counters saturate */
 {fresh(&d);open_ok(&d);d.samples=UINT32_MAX-1;m.ns=300000000ULL;
  struct i9100_cm3663_sample s;assert(!i9100_cm3663_sample(&d,&s));
  assert(d.samples==UINT32_MAX);
  m.ns=500000000ULL;assert(!i9100_cm3663_sample(&d,&s));
  assert(d.samples==UINT32_MAX);}
 {fresh(&d);open_ok(&d);d.faults=UINT32_MAX;m.ns=300000000ULL;
  m.fail_at=m.transactions+1;m.fail_err=I9100_I2C_TIMEOUT;
  struct i9100_cm3663_sample s;assert(i9100_cm3663_sample(&d,&s)==I9100_CM3663_IO);
  assert(d.faults==UINT32_MAX);}
 no_ps_led();
}
int main(void)
{
 t_init_disabled();t_init_args();t_open_sequence();t_ara_tolerance();
 t_first_sample();t_period_and_estimate();t_read_failures();t_sample_gates();
 t_claim_busy_owner_lost();t_clock_faults();t_open_failures();
 t_close_semantics();t_enable_args();t_status_copy();
 t_reentrant();t_error_receipt();t_saturation();
 puts("i9100_cm3663_test OK");return 0;
}
