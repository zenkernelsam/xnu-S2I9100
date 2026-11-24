/* SPDX-License-Identifier: BSD-2-Clause
 * CM3663<->split-bridge model test: REAL i9100_cm3663 + i9100_cm3663_bus +
 * i9100_i2c_gpio_split + i9100_gpio_broker over a fake multi-bank MMIO
 * and a multi-address bare-byte electrical slave (7-bit 0x0c ARA read,
 * 0x11 INIT write / LSB read, 0x10 ALS_CMD write / MSB read - no
 * register-prefix semantics). Two real independent locks: the model
 * io.lock is the broker B lock, alock is the caller's A window lock;
 * A is asserted to never be taken while B is held (no lock cycling).
 * Exercises the full debt matrix: partial-acquire host debt settled by
 * host-only close against the recorded generation, OWNED never
 * directly closed, release/settle failures kept as PENDING debt,
 * same-address generation churn never requalified, reentrancy/busy,
 * window ordering, timing/cookie/alias/extent rejection and the
 * bounded session overflow. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "i9100_gpio_broker.h"
#include "i9100_i2c_gpio_split.h"
#include "i9100_cm3663_bus.h"
enum {IDLE,RX,ACK,TX,MASTER_ACK,WAIT_STOP};
struct model {
 uint32_t regs[2][1024];unsigned locked,reads,writes,failed_lock,fail_write,sticky_write,write_limit;
 unsigned slave,out_low,ack_low,ack_seen,master_ack,starts,stops,received[64],received_count,read_acks[32],read_ack_count,awin,awin_at[64];
 unsigned force_clock,force_bus,arbitrate,nack_data_count,recovery_rises;
 uint64_t ns;int stopped_clock,backward_clock;
 unsigned bregion[4],bbase[4],nbanks,sda_bank,sda_pin,scl_bank,scl_pin;
 unsigned state,bits,byte,tx,address_phase,read_mode,cur_addr,address_count,nack_address_at,nack_address_until;
 unsigned reenter;struct i9100_cm3663_bus *reenter_bus;struct i9100_cm3663_io *reenter_io;
 uint8_t data_ara,data_lsb,data_msb;
};
static unsigned host(struct model *m,unsigned bank,unsigned pin)
{unsigned r=m->bregion[bank],b=m->bbase[bank];unsigned c=(m->regs[r][b/4]>>(pin*4))&15U;return c!=1||!!(m->regs[r][b/4+1]&(1U<<pin));}
static unsigned sclv(struct model *m){return host(m,m->scl_bank,m->scl_pin)&&!m->force_clock;}
static unsigned sdav(struct model *m){return host(m,m->sda_bank,m->sda_pin)&&!m->out_low&&!m->force_bus;}
static void tx_bit(struct model *m){m->out_low=!((m->tx>>(7U-m->bits))&1U);}
static uint8_t slave_data(struct model *m)
{return m->cur_addr==0x0c?m->data_ara:m->cur_addr==0x11?m->data_lsb:m->data_msb;}
static void rise(struct model *m)
{
 if(m->force_bus&&++m->recovery_rises>=9)m->force_bus=0;
 if(!m->slave)return;
 if(m->state==RX){
  if(m->arbitrate&&host(m,m->sda_bank,m->sda_pin)){m->out_low=1;m->state=WAIT_STOP;return;}
  m->byte=(m->byte<<1)|sdav(m);m->bits++;
 }else if(m->state==ACK)m->ack_seen=1;
 else if(m->state==TX)m->bits++;
 else if(m->state==MASTER_ACK){m->master_ack=!host(m,m->sda_bank,m->sda_pin);assert(m->read_ack_count<32);m->read_acks[m->read_ack_count++]=m->master_ack;}
}
static void fall(struct model *m)
{
 if(!m->slave)return;
 if(m->state==RX&&m->bits==8){
  assert(m->received_count<64);m->received[m->received_count]=m->byte;m->awin_at[m->received_count]=m->awin;m->received_count++;
  if(m->address_phase){m->read_mode=m->byte&1U;m->cur_addr=m->byte>>1;
   m->ack_low=(m->cur_addr==0x0c||m->cur_addr==0x11||m->cur_addr==0x10)&&
              m->nack_address_at!=m->address_count&&
              !(m->nack_address_until&&m->address_count<=m->nack_address_until);
   m->address_count++;}
  else{m->ack_low=!m->nack_data_count;if(m->nack_data_count)m->nack_data_count--;}
  m->out_low=m->ack_low;m->state=ACK;m->ack_seen=0;
 }else if(m->state==ACK&&m->ack_seen){
  m->out_low=0;m->bits=m->byte=0;
  if(!m->ack_low){m->state=WAIT_STOP;return;}
  if(m->address_phase&&m->read_mode){m->state=TX;m->tx=slave_data(m);tx_bit(m);}
  else m->state=RX;
  m->address_phase=0;
 }else if(m->state==TX){
  if(m->bits==8){m->state=MASTER_ACK;m->out_low=0;}else tx_bit(m);
 }else if(m->state==MASTER_ACK){m->state=WAIT_STOP;m->out_low=0;} /* single byte: master must NACK+STOP */
}
static uint32_t read32(void *cookie,unsigned region,unsigned off)
{
 struct model *m=cookie;assert(m->locked&&region<2&&off<4096&&!(off&3));m->reads++;
 uint32_t value=m->regs[region][off/4];
 for(unsigned b=0;b<m->nbanks;b++)if(region==m->bregion[b]&&off==m->bbase[b]+4){
  if(b==m->sda_bank)value=(value&~(1U<<m->sda_pin))|(sdav(m)<<m->sda_pin);
  if(b==m->scl_bank)value=(value&~(1U<<m->scl_pin))|(sclv(m)<<m->scl_pin);
 }
 return value;
}
static void write32(void *cookie,unsigned region,unsigned off,uint32_t value)
{
 struct model *m=cookie;assert(m->locked&&region<2&&off<4096&&!(off&3));m->writes++;
 if(m->fail_write==m->writes||m->sticky_write||(m->write_limit&&m->writes>m->write_limit))return;
 unsigned clock=sclv(m),data=sdav(m);m->regs[region][off/4]=value;
 if(!m->slave&&!m->force_bus)return;
 for(unsigned s=0;s<2;s++){unsigned b=s?m->scl_bank:m->sda_bank,p=s?m->scl_pin:m->sda_pin;
  assert(((m->regs[m->bregion[b]][m->bbase[b]/4]>>(p*4))&15U)!=1||!(m->regs[m->bregion[b]][m->bbase[b]/4+1]&(1U<<p)));}
 unsigned newclock=sclv(m),newdata=sdav(m);
 if(clock&&newclock&&data&&!newdata){m->starts++;m->state=RX;m->address_phase=1;m->bits=m->byte=0;m->out_low=0;}
 else if(clock&&newclock&&!data&&newdata){m->stops++;m->state=IDLE;m->out_low=0;}
 else if(!clock&&newclock)rise(m);else if(clock&&!newclock)fall(m);
}
static int lock(void *cookie){struct model *m=cookie;if(m->failed_lock)return 1;assert(!m->locked);m->locked=1;return 0;}
static void unlock(void *cookie){struct model *m=cookie;assert(m->locked);m->locked=0;}
static uint64_t now(void *cookie){struct model *m=cookie;if(m->stopped_clock)return 0;if(m->backward_clock){m->ns-=1000;return m->ns;}return m->ns;}
static int delay(void *cookie,uint32_t us)
{
 struct model *m=cookie;assert(!m->locked);m->ns+=(uint64_t)us*1000U;
 if(m->reenter&&m->reenter_bus){
  unsigned w=m->writes;uint8_t b=0;struct i9100_i2c_message q={0x10,0,1,&b};unsigned c;
  assert(m->reenter_io->transfer(m->reenter_io->cookie,&q,1,&c)==I9100_I2C_BUSY);
  assert(m->reenter_io->claim(m->reenter_io->cookie)!=0);
  assert(m->reenter_io->owner_acquire(m->reenter_io->cookie)!=0);
  assert(m->reenter_io->owner_release(m->reenter_io->cookie)!=0);
  assert(m->reenter_io->owner_check(m->reenter_io->cookie)==0);
  assert(i9100_cm3663_bus_close(m->reenter_bus)==I9100_I2C_BUSY);
  struct i9100_cm3663_bus_status st;
  assert(i9100_cm3663_bus_status(m->reenter_bus,&st)==I9100_I2C_BUSY);
  assert(m->writes==w);m->reenter=0;
 }
 return 0;
}
struct alock {unsigned held,failed;struct model *busmodel;};
static int alock_take(void *c)
{struct alock *a=c;if(a->failed)return 1;assert(!a->held&&!a->busmodel->locked);a->held=1;a->busmodel->awin++;return 0;}
static void alock_drop(void *c){struct alock *a=c;assert(a->held);a->held=0;}
struct env {
 struct model m;struct i9100_gpio_broker r;struct i9100_i2c_gpio_split s;
 struct alock a;struct i9100_cm3663_bus b;struct i9100_cm3663_io cio;
 struct i9100_cm3663 d;struct i9100_cm3663_profile p;
 struct i9100_i2c_timing t;struct i9100_cm3663_bus_serial ser;
 struct i9100_cm3663_bus_status bst;
};
static void mk(struct env *e,unsigned sb,unsigned sp,unsigned cb,unsigned cp)
{
 memset(e,0,sizeof(*e));
 struct i9100_gpio_bank_config cfg[4]={{0x40,0,8,0},{0x80,0,8,0},{0xa0,1,7,0x7f},{0xc0,1,8,0x18}};
 struct i9100_gpio_io io={&e->m,read32,write32,lock,unlock};assert(!i9100_gpio_broker_init(&e->r,&io,cfg,4));
 e->m.nbanks=4;for(unsigned b=0;b<4;b++){e->m.bregion[b]=cfg[b].region;e->m.bbase[b]=cfg[b].offset;}
 e->m.sda_bank=sb;e->m.sda_pin=sp;e->m.scl_bank=cb;e->m.scl_pin=cp;
 e->m.data_ara=0x5a;e->m.data_lsb=0x34;e->m.data_msb=0x12;e->m.nack_address_at=~0U;
 for(unsigned b=0;b<4;b++)for(unsigned n=0;n<4;n++)e->m.regs[cfg[b].region][cfg[b].offset/4+n]=0xdeadbeefU;
 for(unsigned s=0;s<2;s++){unsigned b=s?cb:sb,p=s?cp:sp,rg=e->m.bregion[b],ba=e->m.bbase[b];
  e->m.regs[rg][ba/4]&=~(15U<<(p*4));e->m.regs[rg][ba/4+1]&=~(1U<<p);}
 assert(!i9100_gpio_broker_enable(&e->r,1));
 e->t=(struct i9100_i2c_timing){&e->m,now,delay,5,32,1000000U,100000000U};
 struct i9100_i2c_split_pins pins={sb,sp,cb,cp};
 struct i9100_i2c_split_extent x={(uintptr_t)&e->r,sizeof(e->r),(uintptr_t)&e->m,sizeof(e->m),(uintptr_t)&e->m,sizeof(e->m)};
 assert(!i9100_i2c_split_init(&e->s,&e->r,&pins,&e->t,&x));
 e->a.busmodel=&e->m;
 e->ser=(struct i9100_cm3663_bus_serial){&e->a,alock_take,alock_drop,(uintptr_t)&e->a,sizeof(e->a)};
 e->cio.parent_base=(uintptr_t)&e->b;e->cio.parent_bytes=sizeof(e->b);
 assert(!i9100_cm3663_bus_init(&e->b,&e->s,&e->ser,&e->t,&e->cio));
 e->p=(struct i9100_cm3663_profile){I9100_CM3663_SCHEMA,I9100_CM3663_U1_PROFILE};
 e->m.reenter_bus=&e->b;e->m.reenter_io=&e->cio;
}
static void cm_init(struct env *e){assert(!i9100_cm3663_init(&e->d,&e->cio,&e->p));}
static void t_init_contract(void)
{
 struct env e;mk(&e,0,3,1,4);
 struct i9100_cm3663_bus b2={0};struct i9100_cm3663_io o2={0};
 struct i9100_i2c_timing t2=e.t;
 assert(i9100_cm3663_bus_init(0,&e.s,&e.ser,&e.t,&o2)==I9100_I2C_ARGUMENT);
 assert(i9100_cm3663_bus_init(&b2,0,&e.ser,&e.t,&o2)==I9100_I2C_ARGUMENT);
 assert(i9100_cm3663_bus_init(&b2,&e.s,0,&e.t,&o2)==I9100_I2C_ARGUMENT);
 assert(i9100_cm3663_bus_init(&b2,&e.s,&e.ser,0,&o2)==I9100_I2C_ARGUMENT);
 assert(i9100_cm3663_bus_init(&b2,&e.s,&e.ser,&e.t,0)==I9100_I2C_ARGUMENT);
 assert(i9100_cm3663_bus_init((struct i9100_cm3663_bus *)((char *)&b2+1),&e.s,&e.ser,&e.t,&o2)==I9100_I2C_ARGUMENT);
 assert(i9100_cm3663_bus_init(&e.b,&e.s,&e.ser,&e.t,&o2)==I9100_I2C_ARGUMENT); /* live bound */
 t2.half_us^=1;
 assert(i9100_cm3663_bus_init(&b2,&e.s,&e.ser,&t2,&o2)==I9100_I2C_ARGUMENT); /* timing must equal split copy */
 struct i9100_cm3663_bus_serial s2=e.ser;
 s2.cookie=(void *)((uintptr_t)&e.a+sizeof(e.a));
 assert(i9100_cm3663_bus_init(&b2,&e.s,&s2,&e.t,&o2)==I9100_I2C_ARGUMENT); /* cookie outside extent */
 s2=e.ser;s2.parent_bytes=0;
 assert(i9100_cm3663_bus_init(&b2,&e.s,&s2,&e.t,&o2)==I9100_I2C_ARGUMENT); /* non-NULL cookie needs extent */
 s2=e.ser;s2.cookie=0;s2.parent_base=0;s2.parent_bytes=1;
 assert(i9100_cm3663_bus_init(&b2,&e.s,&s2,&e.t,&o2)==I9100_I2C_ARGUMENT); /* NULL cookie needs 0/0 */
 o2.parent_base=(uintptr_t)&b2+8;o2.parent_bytes=16; /* extent does not cover the bridge */
 assert(i9100_cm3663_bus_init(&b2,&e.s,&e.ser,&e.t,&o2)==I9100_I2C_ARGUMENT);
 o2.parent_base=(uintptr_t)&b2;o2.parent_bytes=sizeof(b2); /* legal: io outside the extent */
 assert(i9100_cm3663_bus_init(&b2,&e.s,&e.ser,&e.t,&o2)==0);
 memset(&b2,0,sizeof(b2));memset(&o2,0,sizeof(o2));
 struct wrap {struct i9100_cm3663_bus b;struct i9100_cm3663_io io;} w;
 memset(&w,0,sizeof(w));
 w.io.parent_base=(uintptr_t)&w;w.io.parent_bytes=sizeof(w); /* io inside declared parent */
 assert(i9100_cm3663_bus_init(&w.b,&e.s,&e.ser,&e.t,&w.io)==I9100_I2C_ARGUMENT);
 char mis[sizeof(struct i9100_cm3663_io)+8];
 memcpy(mis+4,&w.io,sizeof(w.io)); /* misaligned out object, no typed write through it */
 assert(i9100_cm3663_bus_init(&b2,&e.s,&e.ser,&e.t,(struct i9100_cm3663_io *)(mis+4))==I9100_I2C_ARGUMENT);
 memset(&b2,0,sizeof(b2));
 o2.parent_base=(uintptr_t)&b2;o2.parent_bytes=sizeof(b2);
 b2.self=(uintptr_t)&b2;b2.busy=1; /* self-valid busy object: BUSY, zero writes */
 assert(i9100_cm3663_bus_init(&b2,&e.s,&e.ser,&e.t,&o2)==I9100_I2C_BUSY&&b2.busy==1);
 b2.busy=0;b2.host_debt=1; /* debt under UNBOUND is still live: ARG, not erased */
 assert(i9100_cm3663_bus_init(&b2,&e.s,&e.ser,&e.t,&o2)==I9100_I2C_ARGUMENT&&b2.host_debt==1);
 memset(&b2,0,sizeof(b2));
 s2=e.ser;s2.cookie=(void*)8;s2.parent_base=0;s2.parent_bytes=16;
 assert(i9100_cm3663_bus_init(&b2,&e.s,&s2,&e.t,&o2)==I9100_I2C_ARGUMENT); /* non-NULL cookie needs nonzero base */
 struct env e2;mk(&e2,0,3,1,4);
 cm_init(&e2);assert(e2.d.initialized);
}
static void t_happy(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0&&e.bst.state==I9100_CBUS_BOUND);
 assert(!i9100_cm3663_enable(&e.d,1));
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0);
 assert(e.bst.state==I9100_CBUS_OWNED&&e.bst.device_session&&e.bst.session==1&&e.bst.gen_session==1);
 assert(e.bst.gen_need==e.s.need&&!e.bst.host_debt);
 static const uint8_t seq[]={0x19,0x19,0x19,0x22,0x20,0x20,0x00}; /* ARA rd x3, INIT wr 0x20, ALS wr 0x00 */
 assert(e.m.received_count>=sizeof(seq));
 for(unsigned i=0;i<sizeof(seq);i++)assert(e.m.received[i]==seq[i]);
 e.m.ns+=300000000U;
 struct i9100_cm3663_sample smp;
 assert(!i9100_cm3663_sample(&e.d,&smp)&&smp.raw16==0x1234&&smp.vendor_estimate==0x1234*5);
 assert(e.m.received[e.m.received_count-2]==0x23&&e.m.received[e.m.received_count-1]==0x21); /* LSB rd -> MSB rd, one window */
 assert(e.m.awin_at[e.m.received_count-2]&&e.m.awin_at[e.m.received_count-2]==e.m.awin_at[e.m.received_count-1]); /* both inside the same A window */
 e.m.ns+=200000000U;
 assert(!i9100_cm3663_sample(&e.d,&smp)&&smp.sequence==2);
 assert(!i9100_cm3663_close(&e.d));
 assert(e.m.received[e.m.received_count-2]==0x20&&e.m.received[e.m.received_count-1]==0x01); /* ALS_OFF wr */
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0);
 assert(e.bst.state==I9100_CBUS_RETURNED&&!e.bst.device_session&&!e.bst.host_debt&&!e.s.held);
 assert(!i9100_cm3663_bus_close(&e.b));
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0&&e.bst.state==I9100_CBUS_UNBOUND);
 assert(!i9100_cm3663_bus_close(&e.b)); /* idempotent */
}
static void t_ara_retry(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;
 e.m.nack_address_at=0; /* first ARA attempt NACKed, retry inside budget */
 assert(!i9100_cm3663_enable(&e.d,1));
 assert(e.m.address_count>=4);
 assert(!i9100_cm3663_close(&e.d));
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0&&e.bst.state==I9100_CBUS_RETURNED);
 assert(!i9100_cm3663_bus_close(&e.b));
 struct env e2;mk(&e2,0,3,1,4);cm_init(&e2);e2.m.slave=1;
 e2.m.nack_address_until=15; /* ARA tolerated (6 slots), INIT 10 tries all NACKed -> hard fail */
 assert(i9100_cm3663_enable(&e2.d,1)==I9100_CM3663_IO);
 assert(i9100_cm3663_bus_status(&e2.b,&e2.bst)==0&&e2.bst.state==I9100_CBUS_RETURNED); /* owner cleaned itself */
 assert(!i9100_cm3663_bus_close(&e2.b));
}
static void t_nack_init(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;
 e.m.nack_data_count=1; /* one DATA_NACK is a hard fail (no retry), OFF spared */
 assert(i9100_cm3663_enable(&e.d,1)==I9100_CM3663_IO);
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0&&e.bst.state==I9100_CBUS_RETURNED&&!e.s.held);
 assert(!i9100_cm3663_bus_close(&e.b));
}
static void t_partial_acquire(void)
{
 struct env e;mk(&e,0,3,2,2);cm_init(&e);e.m.slave=1; /* scl on reserved bank -> 2nd claim RESERVED */
 unsigned rg=e.m.bregion[0],ba=e.m.bbase[0];
 e.m.regs[rg][ba/4]=(e.m.regs[rg][ba/4]&~(15U<<(3*4)))|(1U<<(3*4)); /* sda pinned output pre-claim */
 e.m.sticky_write=1; /* rollback release write dropped -> held bit0 debt */
 assert(i9100_cm3663_enable(&e.d,1)==I9100_CM3663_IO);
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0);
 assert(e.bst.state==I9100_CBUS_ACQUIRE_DEBT&&e.bst.host_debt&&e.bst.gen_need==1&&e.s.held==1);
 assert(!e.d.owner); /* cm3663 never got the owner; bridge must settle alone */
 e.m.sticky_write=0;
 uint32_t g=e.b.gen[0].generation;e.b.gen[0].generation^=1; /* stale generation must not release */
 assert(i9100_cm3663_bus_close(&e.b)==I9100_I2C_IO&&e.s.held==1);
 e.b.gen[0].generation=g;
 assert(!i9100_cm3663_bus_close(&e.b)&&!e.s.held&&!e.b.host_debt);
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0&&e.bst.state==I9100_CBUS_UNBOUND);
}
static void t_owned_close_refuse(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;
 assert(!i9100_cm3663_enable(&e.d,1));
 assert(i9100_cm3663_bus_close(&e.b)==I9100_I2C_IO); /* OWNED never closed directly */
 for(unsigned i=0;i<2;i++)if(e.s.held&(1U<<i))e.s.lease[i].active=0; /* tampered zero held is still OWNED */
 e.s.held=0;
 assert(i9100_cm3663_bus_close(&e.b)==I9100_I2C_IO);
 e.m.ns+=300000000U;
 struct i9100_cm3663_sample smp;
 assert(i9100_cm3663_sample(&e.d,&smp)==I9100_CM3663_IO); /* owner_check 0 -> lost owner -> PENDING */
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0);
 assert(e.bst.state==I9100_CBUS_PENDING&&e.bst.host_debt);
 assert(i9100_cm3663_bus_close(&e.b)==I9100_I2C_IO); /* debt kept */
}
static int fwd_xfer(void *c,const struct i9100_i2c_message *m,unsigned n,unsigned *d)
{struct i9100_cm3663_io *r=c;return r->transfer(r->cookie,m,n,d);}
static int fwd_claim(void *c);
static void fwd_release(void *c);
static uint64_t fwd_now(void *c);
static int fwd_delay(void *c,uint32_t u);
static int fwd_acq(void *c);
static int fwd_chk(void *c);
static int rel_fail_release(void *c)
{ /* OFF already left on the wire; only now does the B lock die */
 struct i9100_cm3663_io *r=c;struct i9100_cm3663_bus *b=r->cookie;
 struct model *m=b->split->timing.cookie;m->failed_lock=1;
 return r->owner_release(r->cookie);
}
static void t_release_deny(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;
 assert(!i9100_cm3663_enable(&e.d,1));
 e.m.failed_lock=1; /* B lock dead -> window I/O fails -> split FAULT -> PENDING debt */
 assert(i9100_cm3663_close(&e.d)==I9100_CM3663_IO);
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0);
 assert(e.bst.state==I9100_CBUS_PENDING&&e.bst.host_debt&&e.s.held==e.s.need&&e.d.owner==1);
 assert(i9100_cm3663_bus_close(&e.b)==I9100_I2C_IO); /* never fake-released */
 e.m.failed_lock=0;
 assert(i9100_cm3663_close(&e.d)==I9100_CM3663_IO); /* stale generation never requalified */
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0&&e.bst.state==I9100_CBUS_PENDING&&e.s.held);
 struct env e2;mk(&e2,0,3,1,4);
 struct i9100_cm3663_io w=e2.cio;w.cookie=&e2.cio;
 w.transfer=fwd_xfer;w.claim=fwd_claim;w.release=fwd_release;w.now_ns=fwd_now;
 w.delay_us=fwd_delay;w.owner_acquire=fwd_acq;w.owner_release=rel_fail_release;
 w.owner_check=fwd_chk;w.parent_base=(uintptr_t)&e2.cio;w.parent_bytes=sizeof(e2.cio);
 struct i9100_cm3663 d2={0};assert(!i9100_cm3663_init(&d2,&w,&e2.p));
 e2.m.slave=1;assert(!i9100_cm3663_enable(&d2,1));
 int x=i9100_cm3663_close(&d2); /* ALS_OFF lands, then the B lock dies inside release */
 assert(x==I9100_CM3663_IO&&d2.owner&&e2.b.state==I9100_CBUS_PENDING&&e2.s.held);
 assert(e2.m.received[e2.m.received_count-1]==0x01); /* OFF byte truly sent before release failed */
 e2.m.failed_lock=0;
 assert(i9100_cm3663_close(&d2)==I9100_CM3663_IO);
 assert(i9100_cm3663_bus_close(&e2.b)==I9100_I2C_IO);
}
static void t_fault_pending(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;
 assert(!i9100_cm3663_enable(&e.d,1));
 e.m.ns+=300000000U;e.m.force_clock=1; /* SCL stuck -> stretch TIMEOUT -> split FAULT + bridge PENDING */
 struct i9100_cm3663_sample smp;
 assert(i9100_cm3663_sample(&e.d,&smp)==I9100_CM3663_IO);
 e.m.force_clock=0;
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0);
 assert(e.bst.state==I9100_CBUS_PENDING&&e.bst.host_debt&&e.s.state==I9100_I2C_SPLIT_FAULT&&e.s.held);
 assert(i9100_cm3663_close(&e.d)==I9100_CM3663_IO); /* unqualified: no ALS_OFF, no release */
 assert(i9100_cm3663_bus_close(&e.b)==I9100_I2C_IO); /* terminal debt this stage */
}
static void t_gen_churn(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;
 assert(!i9100_cm3663_enable(&e.d,1));
 /* real teardown+rebuild under the live borrow: close, destroy, re-init,
  * re-open -> brand new lease generation, not a field bump */
 uint32_t g=e.s.lease[0].generation;
 assert(!i9100_i2c_split_close(&e.s));
 assert(!i9100_i2c_split_destroy(&e.s));
 struct i9100_i2c_split_pins pins={0,3,1,4};
 struct i9100_i2c_split_extent x={(uintptr_t)&e.r,sizeof(e.r),(uintptr_t)&e.m,sizeof(e.m),(uintptr_t)&e.m,sizeof(e.m)};
 assert(!i9100_i2c_split_init(&e.s,&e.r,&pins,&e.t,&x));
 assert(!i9100_i2c_split_open(&e.s));
 assert(e.s.lease[0].generation!=g&&e.s.held==e.s.need);
 e.m.ns+=300000000U;
 struct i9100_cm3663_sample smp;
 assert(i9100_cm3663_sample(&e.d,&smp)==I9100_CM3663_IO);
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0&&e.bst.state==I9100_CBUS_PENDING);
 assert(e.cio.claim(e.cio.cookie)==0);
 assert(e.cio.owner_check(e.cio.cookie)==0); /* never requalified on stale generation */
 e.cio.release(e.cio.cookie);
 assert(e.d.owner==1&&e.d.state==I9100_CM3663_FAULT); /* debt kept by cm3663 too */
}
static void t_window_busy(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);
 assert(!e.cio.claim(e.cio.cookie)&&e.b.window_held);
 assert(e.cio.claim(e.cio.cookie)!=0); /* second claim inside a window refused */
 assert(i9100_cm3663_bus_close(&e.b)==I9100_I2C_IO);
 struct i9100_cm3663_io o2={0};o2.parent_base=(uintptr_t)&e.b;o2.parent_bytes=sizeof(e.b);
 assert(i9100_cm3663_bus_init(&e.b,&e.s,&e.ser,&e.t,&o2)==I9100_I2C_ARGUMENT); /* live bound object not rewritten */
 e.cio.release(e.cio.cookie);assert(!e.b.window_held);
 e.cio.release(e.cio.cookie); /* mismatched release is a no-op */
 assert(!i9100_cm3663_bus_close(&e.b));
}
static void t_reentrant(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;e.m.reenter=1;
 assert(!i9100_cm3663_enable(&e.d,1)); /* delay inside transfer reentered every thunk: all deflected */
 assert(!i9100_cm3663_close(&e.d));
 assert(!i9100_cm3663_bus_close(&e.b));
}
static void t_arb_stretch(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;
 e.m.arbitrate=1;
 assert(i9100_cm3663_enable(&e.d,1)==I9100_CM3663_IO);
 assert(e.m.state==WAIT_STOP); /* arbitration: slave holds line, master must not STOP/drive-low */
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0&&e.bst.state==I9100_CBUS_PENDING&&e.s.held);
 assert(i9100_cm3663_bus_close(&e.b)==I9100_I2C_IO); /* lost-bus debt kept, not recovered */
 e.m.arbitrate=0;e.m.out_low=0;e.m.state=IDLE;
 struct env e2;mk(&e2,0,3,1,4);cm_init(&e2);e2.m.slave=1;
 e2.m.force_clock=1; /* SCL stuck -> stretch timeout: hard transfer fault -> PENDING */
 assert(i9100_cm3663_enable(&e2.d,1)==I9100_CM3663_IO);
 assert(i9100_cm3663_bus_status(&e2.b,&e2.bst)==0&&e2.bst.state==I9100_CBUS_PENDING&&e2.bst.host_debt);
 assert(i9100_cm3663_bus_close(&e2.b)==I9100_I2C_IO);
}
static void t_clock_faults(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;
 e.m.stopped_clock=1; /* frozen clock: strict-advance rule -> TIMEOUT, acquire stays held */
 assert(i9100_cm3663_enable(&e.d,1)==I9100_CM3663_IO);
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0&&e.bst.state==I9100_CBUS_PENDING&&e.s.held);
 assert(i9100_cm3663_bus_close(&e.b)==I9100_I2C_IO);
 e.m.stopped_clock=0;
 struct env e2;mk(&e2,0,3,1,4);cm_init(&e2);e2.m.slave=1;e2.m.backward_clock=1;
 assert(i9100_cm3663_enable(&e2.d,1)!=0);
}
static void t_session_overflow(void)
{
 struct env e;mk(&e,0,3,1,4);cm_init(&e);e.m.slave=1;
 e.b.session=UINT32_MAX;e.m.writes=0;
 assert(i9100_cm3663_enable(&e.d,1)==I9100_CM3663_IO);
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0);
 assert(e.bst.state==I9100_CBUS_BOUND&&!e.s.held&&!e.m.writes); /* zero new host/GPIO */
}
static int bad_transfer(void *c,const struct i9100_i2c_message *m,unsigned n,unsigned *done)
{
 struct i9100_cm3663_io *real=c;
 int e=real->transfer(real->cookie,m,n,done);
 if(!e)*done=n+1; /* callback-layer contradiction: rc0 but impossible done */
 return e;
}
static int fwd_claim(void *c){struct i9100_cm3663_io *r=c;return r->claim(r->cookie);}
static void fwd_release(void *c){struct i9100_cm3663_io *r=c;r->release(r->cookie);}
static uint64_t fwd_now(void *c){struct i9100_cm3663_io *r=c;return r->now_ns(r->cookie);}
static int fwd_delay(void *c,uint32_t u){struct i9100_cm3663_io *r=c;return r->delay_us(r->cookie,u);}
static int fwd_acq(void *c){struct i9100_cm3663_io *r=c;return r->owner_acquire(r->cookie);}
static int fwd_rel(void *c){struct i9100_cm3663_io *r=c;return r->owner_release(r->cookie);}
static int fwd_chk(void *c){struct i9100_cm3663_io *r=c;return r->owner_check(r->cookie);}
static void t_done_contra(void)
{
 struct env e;mk(&e,0,3,1,4);
 struct i9100_cm3663_io wio=e.cio; /* callback-fault layer: forwards all, corrupts done */
 wio.cookie=&e.cio;wio.transfer=bad_transfer;
 wio.claim=fwd_claim;wio.release=fwd_release;wio.now_ns=fwd_now;wio.delay_us=fwd_delay;
 wio.owner_acquire=fwd_acq;wio.owner_release=fwd_rel;wio.owner_check=fwd_chk;
 wio.parent_base=(uintptr_t)&e.cio;wio.parent_bytes=sizeof(e.cio);
 struct i9100_cm3663 d2={0};
 assert(!i9100_cm3663_init(&d2,&wio,&e.p));
 e.m.slave=1;
 assert(i9100_cm3663_enable(&d2,1)==I9100_CM3663_IO); /* contradiction is a hard fail, never a read */
 assert(e.m.received_count>=3); /* electrical layer did see real traffic - the fault is the callback report */
 assert(i9100_cm3663_bus_status(&e.b,&e.bst)==0&&e.bst.state==I9100_CBUS_OWNED&&e.s.held&&d2.owner==1);
}
int main(void)
{
 t_init_contract();puts("PASS INIT_CONTRACT");
 t_happy();puts("PASS HAPPY_SESSION");
 t_ara_retry();puts("PASS ARA_RETRY");
 t_nack_init();puts("PASS NACK_INIT");
 t_partial_acquire();puts("PASS PARTIAL_ACQUIRE");
 t_owned_close_refuse();puts("PASS OWNED_CLOSE_REFUSE");
 t_release_deny();puts("PASS RELEASE_DENY");
 t_fault_pending();puts("PASS FAULT_PENDING");
 t_gen_churn();puts("PASS GENERATION_CHURN");
 t_window_busy();puts("PASS WINDOW_BUSY");
 t_reentrant();puts("PASS REENTRANT");
 t_arb_stretch();puts("PASS ARB_STRETCH");
 t_clock_faults();puts("PASS CLOCK_FAULTS");
 t_session_overflow();puts("PASS SESSION_OVERFLOW");
 t_done_contra();puts("PASS DONE_CONTRA");
 puts("i9100_cm3663_bus_test OK");
 return 0;
}
