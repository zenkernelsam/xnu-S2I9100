/* Offline model: real five-module stack poll+CM+bridge+split+broker over the
 * same bare-byte electrical slave (0x0c ARA / 0x11 INIT+LSB / 0x10 ALS+MSB).
 * The i9100_cm3663_bus_test model code is cloned here so that poll behavior
 * rides on real GPIO transactions, real lease generations and two real
 * independent locks (A=serial claim window, B=broker io lock). */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "i9100_gpio_broker.h"
#include "i9100_i2c_gpio_split.h"
#include "i9100_cm3663_bus.h"
#include "i9100_als_poll.h"
enum {IDLE,RX,ACK,TX,MASTER_ACK,WAIT_STOP};
struct model {
 uint32_t regs[2][1024];unsigned locked,reads,writes,failed_lock,fail_write,sticky_write,write_limit;
 unsigned slave,out_low,ack_low,ack_seen,master_ack,starts,stops,received[1024],received_count,read_acks[256],read_ack_count,awin,awin_at[1024];
 unsigned force_clock,force_bus,arbitrate,nack_data_count,recovery_rises;
 uint64_t ns,freeze_at,script[8];unsigned script_pos,script_on;int stopped_clock,backward_clock;
 unsigned bregion[4],bbase[4],nbanks,sda_bank,sda_pin,scl_bank,scl_pin;
 unsigned state,bits,byte,tx,address_phase,read_mode,cur_addr,address_count,nack_address_at,nack_address_until;
 unsigned reenter;struct i9100_als_poll *reenter_poll;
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
 else if(m->state==MASTER_ACK){m->master_ack=!host(m,m->sda_bank,m->sda_pin);assert(m->read_ack_count<256);m->read_acks[m->read_ack_count++]=m->master_ack;}
}
static void fall(struct model *m)
{
 if(!m->slave)return;
 if(m->state==RX&&m->bits==8){
  assert(m->received_count<1024);m->received[m->received_count]=m->byte;m->awin_at[m->received_count]=m->awin;m->received_count++;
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
static uint64_t now(void *cookie){struct model *m=cookie;if(m->script_on){assert(m->script_pos<8);return m->script[m->script_pos++];}if(m->stopped_clock)return 0;if(m->backward_clock){m->ns-=1000;return m->ns;}if(m->freeze_at)return m->freeze_at;return m->ns;}
static int delay(void *cookie,uint32_t us)
{
 struct model *m=cookie;assert(!m->locked);m->ns+=(uint64_t)us*1000U;
 if(m->reenter&&m->reenter_poll){
  /* every poll entry nested inside a callback is deflected, zero side effects */
  struct i9100_cm3663_sample smp;uint32_t got=9;struct i9100_als_poll_status st;
  assert(i9100_als_poll_start(m->reenter_poll,1)==I9100_ALS_POLL_BUSY);
  assert(i9100_als_poll_step(m->reenter_poll)==I9100_ALS_POLL_BUSY);
  assert(i9100_als_poll_read(m->reenter_poll,&smp,1,&got)==I9100_ALS_POLL_BUSY&&got==9);
  assert(i9100_als_poll_status(m->reenter_poll,&st)==I9100_ALS_POLL_BUSY);
  assert(i9100_als_poll_stop(m->reenter_poll)==I9100_ALS_POLL_BUSY);
  assert(i9100_als_poll_destroy(m->reenter_poll)==I9100_ALS_POLL_BUSY);
  m->reenter=0;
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
 struct i9100_cm3663_profile p;struct i9100_als_poll poll;
 struct i9100_als_poll_config pc;struct i9100_als_poll_status pst;
 struct i9100_i2c_timing t;struct i9100_cm3663_bus_serial ser;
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
 e->pc=(struct i9100_als_poll_config){I9100_ALS_POLL_SCHEMA,0,0};
 assert(!i9100_als_poll_init(&e->poll,&e->cio,&e->p,&e->pc));
 e->m.reenter_poll=&e->poll;
}
static void t_init_contract(void)
{
 struct env e;mk(&e,0,3,1,4);
 struct i9100_als_poll p2={0};struct i9100_als_poll_config c2=e.pc;
 assert(i9100_als_poll_init(0,&e.cio,&e.p,&c2)==I9100_ALS_POLL_ARGUMENT);
 assert(i9100_als_poll_init(&p2,0,&e.p,&c2)==I9100_ALS_POLL_ARGUMENT);
 assert(i9100_als_poll_init(&p2,&e.cio,0,&c2)==I9100_ALS_POLL_ARGUMENT);
 assert(i9100_als_poll_init(&p2,&e.cio,&e.p,0)==I9100_ALS_POLL_ARGUMENT);
 assert(i9100_als_poll_init((struct i9100_als_poll *)((char *)&p2+1),&e.cio,&e.p,&c2)==I9100_ALS_POLL_ARGUMENT);
 assert(i9100_als_poll_init(&e.poll,&e.cio,&e.p,&c2)==I9100_ALS_POLL_ARGUMENT); /* live bound */
 struct i9100_cm3663_io io2=e.cio;
 io2.claim=0;assert(i9100_als_poll_init(&p2,&io2,&e.p,&c2)==I9100_ALS_POLL_ARGUMENT);
 io2=e.cio;io2.parent_base=0;io2.parent_bytes=16;
 assert(i9100_als_poll_init(&p2,&io2,&e.p,&c2)==I9100_ALS_POLL_ARGUMENT); /* cookie needs nonzero base */
 struct wrap {struct i9100_als_poll p;struct i9100_cm3663_io io;} w;
 memset(&w,0,sizeof(w));w.io=e.cio;w.io.parent_base=(uintptr_t)&w;w.io.parent_bytes=sizeof(w);
 assert(i9100_als_poll_init(&w.p,&w.io,&e.p,&c2)==I9100_ALS_POLL_ARGUMENT); /* io parent may not cover poll */
 struct i9100_cm3663_profile p3=e.p;p3.variant=2;
 assert(i9100_als_poll_init(&p2,&e.cio,&p3,&c2)==I9100_ALS_POLL_ARGUMENT);
 c2.stall_max=1025;
 assert(i9100_als_poll_init(&p2,&e.cio,&e.p,&c2)==I9100_ALS_POLL_ARGUMENT);
 c2.stall_max=0;c2.schema^=1;
 assert(i9100_als_poll_init(&p2,&e.cio,&e.p,&c2)==I9100_ALS_POLL_ARGUMENT);
 memset(&p2,0,sizeof(p2));p2.self=(uintptr_t)&p2;p2.busy=1;
 assert(i9100_als_poll_init(&p2,&e.cio,&e.p,&e.pc)==I9100_ALS_POLL_BUSY&&p2.busy==1);
}
static void t_happy(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 assert(!i9100_als_poll_start(&e.poll,1));
 assert(e.poll.state==I9100_ALS_POLL_S_RUNNING&&e.poll.sched_on);
 e.m.ns+=300000000U; /* first deadline */
 assert(!i9100_als_poll_step(&e.poll));
 assert(e.poll.qcount==1&&e.poll.queue[0].sequence==1&&e.poll.queue[0].raw16==0x1234);
 e.m.ns+=200000000U;
 assert(!i9100_als_poll_step(&e.poll)&&e.poll.qcount==2&&e.poll.queue[1].sequence==2);
 struct i9100_cm3663_sample out[4];uint32_t got=9;
 assert(!i9100_als_poll_read(&e.poll,out,2,&got)&&got==2);
 assert(out[0].sequence==1&&out[1].sequence==2&&!e.poll.qcount);
 assert(!i9100_als_poll_stop(&e.poll));
 assert(e.poll.state==I9100_ALS_POLL_S_CLOSED&&e.m.received[e.m.received_count-1]==0x01); /* ALS_OFF */
 assert(!i9100_als_poll_destroy(&e.poll)&&e.poll.state==I9100_ALS_POLL_S_UNBOUND);
}
static void t_start_gate(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 assert(i9100_als_poll_start(&e.poll,0)==I9100_ALS_POLL_DISABLED); /* opt-out, zero I/O */
 assert(!e.m.writes&&e.poll.state==I9100_ALS_POLL_S_BOUND);
 assert(i9100_als_poll_start(&e.poll,2)==I9100_ALS_POLL_ARGUMENT);
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_STATE);
 assert(!i9100_als_poll_start(&e.poll,1));
 assert(!i9100_als_poll_start(&e.poll,1)); /* idempotent RUNNING */
 assert(!i9100_als_poll_stop(&e.poll));
 assert(i9100_als_poll_start(&e.poll,1)==I9100_ALS_POLL_STATE); /* CLOSED no restart */
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_STATE);
}
static void t_pending_gate(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 assert(!i9100_als_poll_start(&e.poll,1));
 unsigned w=e.m.writes;
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_PENDING); /* too early: zero GPIO */
 assert(e.m.writes==w&&!e.poll.qcount);
 e.m.ns+=300000000U;
 assert(!i9100_als_poll_step(&e.poll)&&e.poll.qcount==1);
}
static void t_late_one(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 assert(!i9100_als_poll_start(&e.poll,1));
 e.m.ns+=900000000U; /* three periods late: exactly one sample, no catch-up */
 assert(!i9100_als_poll_step(&e.poll)&&e.poll.qcount==1);
 assert(!i9100_als_poll_stop(&e.poll));
}
static void t_queue_full(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 assert(!i9100_als_poll_start(&e.poll,1));
 e.m.ns+=300000000U;
 for(unsigned i=0;i<20;i++){assert(!i9100_als_poll_step(&e.poll));e.m.ns+=200000000U;}
 assert(e.poll.qcount==16&&e.poll.enqueued==20&&e.poll.dropped==4);
 struct i9100_cm3663_sample out[17];uint32_t got;
 assert(i9100_als_poll_read(&e.poll,out,17,&got)==I9100_ALS_POLL_ARGUMENT); /* capacity bound */
 assert(!i9100_als_poll_read(&e.poll,out,16,&got)&&got==16);
 assert(out[0].sequence==5&&out[15].sequence==20); /* oldest dropped, FIFO order */
}
static void t_read_contract(void)
{
 struct env e;mk(&e,0,3,1,4);
 struct i9100_cm3663_sample out[2];uint32_t got=9;
 assert(!i9100_als_poll_read(&e.poll,0,0,&got)&&got==0); /* cap0 + NULL out legal */
 assert(i9100_als_poll_read(&e.poll,out,0,0)==I9100_ALS_POLL_ARGUMENT);
 got=9;assert(i9100_als_poll_read(&e.poll,0,1,&got)==I9100_ALS_POLL_ARGUMENT&&got==9);
 struct i9100_cm3663_sample *al=(struct i9100_cm3663_sample *)&e.b; /* inside io parent extent */
 got=9;assert(i9100_als_poll_read(&e.poll,al,1,&got)==I9100_ALS_POLL_ARGUMENT&&got==9);
}
static void t_clock_faults(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 assert(!i9100_als_poll_start(&e.poll,1));
 e.m.stopped_clock=1;
 for(unsigned i=0;i<50;i++)i9100_als_poll_step(&e.poll);
 assert(e.poll.state==I9100_ALS_POLL_S_FAULTED&&!e.poll.sched_on);
 assert(i9100_als_poll_status(&e.poll,&e.pst)==0&&e.pst.device_owner==1);
 /* backward clock: the deadline gate must pass first, then the transfer's
  * strict t1>t0 checks fault mid-transaction */
 struct env e2;mk(&e2,0,3,1,4);e2.m.slave=1;
 assert(!i9100_als_poll_start(&e2.poll,1));
 e2.m.ns+=600000000U;e2.m.backward_clock=1;
 for(unsigned i=0;i<5&&e2.poll.state==I9100_ALS_POLL_S_RUNNING;i++)
  i9100_als_poll_step(&e2.poll);
 assert(e2.poll.state==I9100_ALS_POLL_S_FAULTED);
}
static void t_stall_count(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 assert(!i9100_als_poll_start(&e.poll,1));
 e.m.ns+=300000000U;
 e.a.failed=1; /* A window contention: cm3663 BUSY, stall counted */
 for(unsigned i=0;i<7;i++)
  assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_BUSY&&!e.poll.qcount);
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_STALL);
 assert(e.poll.state==I9100_ALS_POLL_S_FAULTED&&e.poll.stalled&&!e.poll.sched_on);
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_STATE); /* no revival */
 e.a.failed=0;
 int r=i9100_als_poll_stop(&e.poll); /* exactly one bounded close attempt */
 assert(r==I9100_ALS_POLL_IO||r==0);
}
static void t_stall_ns(void)
{
 /* high count bound + 1s time bound: clock decides first */
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 e.poll.cfg.stall_ns=1000000000U;e.poll.cfg.stall_max=100;
 assert(!i9100_als_poll_start(&e.poll,1));
 e.m.ns+=300000000U;e.a.failed=1;
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_BUSY); /* count bound far */
 e.m.ns+=1000000001U; /* stall_ns elapsed while A lock keeps contending */
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_STALL);
 assert(e.poll.state==I9100_ALS_POLL_S_FAULTED&&e.poll.stalled);
 /* frozen clock: now<since and now==since can never fake the time bound;
  * only the count bound (default 8) can still trip */
 struct env e2;mk(&e2,0,3,1,4);e2.m.slave=1;
 e2.poll.cfg.stall_ns=1;
 assert(!i9100_als_poll_start(&e2.poll,1));
 e2.m.ns+=400000000U;e2.m.freeze_at=e2.m.ns; /* clock frozen past deadline */
 e2.a.failed=1;
 for(unsigned i=0;i<7;i++)
  assert(i9100_als_poll_step(&e2.poll)==I9100_ALS_POLL_BUSY); /* elapsed 0: time bound frozen out */
 assert(i9100_als_poll_step(&e2.poll)==I9100_ALS_POLL_STALL); /* count bound still applies */
}
static void t_sample_fault_debt(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 assert(!i9100_als_poll_start(&e.poll,1));
 e.m.ns+=300000000U;e.m.failed_lock=1; /* B lock dies mid-sample -> split FAULT */
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_IO);
 assert(e.poll.state==I9100_ALS_POLL_S_FAULTED&&e.poll.dev.owner==1);
 assert(i9100_als_poll_status(&e.poll,&e.pst)==0);
 assert(e.pst.host_state==I9100_ALS_POLL_HOST_UNKNOWN&&!e.pst.host_owned_by_poll);
 assert(i9100_als_poll_destroy(&e.poll)==I9100_ALS_POLL_STATE); /* debt kept */
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_STATE);
}
static void t_partial_host(void)
{
 struct env e;mk(&e,0,3,2,2);e.m.slave=1; /* scl reserved -> partial acquire */
 e.m.sticky_write=1;
 assert(i9100_als_poll_start(&e.poll,1)==I9100_ALS_POLL_IO);
 assert(e.poll.state==I9100_ALS_POLL_S_FAULTED&&!e.poll.dev.owner); /* protocol owner 0 */
 assert(i9100_als_poll_status(&e.poll,&e.pst)==0);
 assert(e.pst.host_state==I9100_ALS_POLL_HOST_UNKNOWN); /* host debt is caller's question */
 e.m.sticky_write=0;
 assert(!i9100_cm3663_bus_close(&e.b)); /* caller settles the ACQUIRE_DEBT borrow alone */
}
static void t_stop_fail(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 assert(!i9100_als_poll_start(&e.poll,1));
 e.m.ns+=300000000U;assert(!i9100_als_poll_step(&e.poll));
 e.m.failed_lock=1;
 assert(i9100_als_poll_stop(&e.poll)==I9100_ALS_POLL_IO); /* OFF path dies -> FAULTED */
 assert(e.poll.state==I9100_ALS_POLL_S_FAULTED&&e.poll.dev.owner);
 e.m.failed_lock=0;
 int r=i9100_als_poll_stop(&e.poll); /* one bounded retry; generation stays stale */
 assert(r==I9100_ALS_POLL_IO||r==0);
 assert(e.poll.dev.owner==1||e.poll.dev.closed); /* debt is never silently dropped */
}
static void t_reentrant(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;e.m.reenter=1;
 assert(!i9100_als_poll_start(&e.poll,1));
 e.m.ns+=300000000U;e.m.reenter=1;
 assert(!i9100_als_poll_step(&e.poll));
 assert(!i9100_als_poll_stop(&e.poll));
}
static void t_lifecycle(void)
{
 struct i9100_als_poll p={0};
 assert(i9100_als_poll_step(&p)==I9100_ALS_POLL_ARGUMENT); /* never bound */
 assert(i9100_als_poll_stop(&p)==I9100_ALS_POLL_ARGUMENT);
 assert(i9100_als_poll_destroy(&p)==I9100_ALS_POLL_ARGUMENT);
 struct i9100_als_poll_status st;
 assert(!i9100_als_poll_status(&p,&st)&&st.state==I9100_ALS_POLL_S_UNBOUND&&
        st.host_state==I9100_ALS_POLL_HOST_UNKNOWN&&!st.device_owner);
 struct env e;mk(&e,0,3,1,4);
 assert(i9100_als_poll_destroy(&e.poll)==I9100_ALS_POLL_STATE); /* dev not closed yet */
 assert(!i9100_als_poll_stop(&e.poll)); /* BOUND stop: cm close is zero-I/O */
 assert(!i9100_als_poll_destroy(&e.poll));
}
static void t_status_alias(void)
{
 struct env e;mk(&e,0,3,1,4);
 struct i9100_als_poll_status *al=(struct i9100_als_poll_status *)&e.b; /* inside io parent */
 assert(i9100_als_poll_status(&e.poll,al)==I9100_ALS_POLL_ARGUMENT);
 struct i9100_als_poll_status st;assert(!i9100_als_poll_status(&e.poll,&st));
 assert(st.state==I9100_ALS_POLL_S_BOUND&&!st.sched_on);
}
struct poll_input_parent {
 uint64_t cookie;struct i9100_cm3663_io io;
 struct i9100_cm3663_profile profile;struct i9100_als_poll_config cfg;
};
static void t_input_parent(void)
{
 for(unsigned which=0;which<3;which++){
  struct env e;mk(&e,0,3,1,4);
  struct poll_input_parent u={0};u.profile=e.p;u.cfg=e.pc;
  struct i9100_cm3663_io io=e.cio;
  io.cookie=&u.cookie;io.parent_base=(uintptr_t)&u;io.parent_bytes=sizeof(u);
  u.io=io;
  struct i9100_als_poll p={0};p.last_error=1234;
  struct i9100_als_poll before=p;
  /* every init input inside the io's declared parent is rejected upfront */
  int r=i9100_als_poll_init(&p,which==0?&u.io:&io,which==1?&u.profile:&e.p,
                          which==2?&u.cfg:&e.pc);
  assert(r==I9100_ALS_POLL_ARGUMENT&&!memcmp(&p,&before,sizeof(p))&&!e.m.writes);
 }
 /* partial intersection is rejected exactly like full containment:
  * the declared parent covers only the leading bytes of an input */
 for(unsigned kind=0;kind<3;kind++){
  struct env e;mk(&e,0,3,1,4);
  struct i9100_als_poll p={0};p.last_error=1234;
  struct i9100_als_poll before=p;
  struct i9100_cm3663_io io=e.cio;
  struct i9100_cm3663_profile profile=e.p;
  struct i9100_als_poll_config cfg=e.pc;
  void *part=kind==0?(void*)&io:kind==1?(void*)&profile:(void*)&cfg;
  io.cookie=part;io.parent_base=(uintptr_t)part;
  io.parent_bytes=kind==1?4:8;
  int r=i9100_als_poll_init(&p,&io,&profile,&cfg);
  assert(r==I9100_ALS_POLL_ARGUMENT&&!memcmp(&p,&before,sizeof(p))&&!e.m.writes);
 }
}
static void t_retired(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 assert(!i9100_als_poll_start(&e.poll,1));
 e.m.ns+=300000000U;assert(!i9100_als_poll_step(&e.poll));
 assert(!i9100_als_poll_stop(&e.poll));
 assert(!i9100_als_poll_destroy(&e.poll));
 assert(e.poll.state==I9100_ALS_POLL_S_UNBOUND&&e.poll.self==(uintptr_t)&e.poll);
 unsigned w=e.m.writes;
 assert(!i9100_als_poll_destroy(&e.poll)); /* idempotent retire */
 assert(e.m.writes==w);
 struct i9100_als_poll_status st;
 assert(!i9100_als_poll_status(&e.poll,&st));
 assert(st.state==I9100_ALS_POLL_S_UNBOUND&&st.queue_depth==1&&st.enqueued==1&&
        st.device_sequence==1); /* queue + CM evidence survive */
 struct i9100_cm3663_sample out;uint32_t got=99;
 assert(!i9100_als_poll_read(&e.poll,&out,1,&got)&&got==1&&out.raw16==0x1234&&
        out.sequence==1); /* forensic read still drains the queue */
 struct i9100_cm3663_bus before=e.b;
 assert(i9100_als_poll_status(&e.poll,(struct i9100_als_poll_status *)&e.b)==
        I9100_ALS_POLL_ARGUMENT&&!memcmp(&e.b,&before,sizeof(e.b))&&e.m.writes==w);
 /* a retired self-valid object may be re-initialized only through the full
  * fresh-init gates */
 assert(!i9100_als_poll_init(&e.poll,&e.cio,&e.p,&e.pc));
 assert(e.poll.state==I9100_ALS_POLL_S_BOUND&&!e.poll.qcount);
}
static void t_busy_rollback(void)
{
 struct env e;mk(&e,0,3,1,4);e.m.slave=1;
 e.poll.cfg.stall_ns=15000000000ULL;
 assert(!i9100_als_poll_start(&e.poll,1));
 e.a.failed=1;
 /* CM reads stay monotonic 1s/2s/3s; the extra BUSY read rolls 20s->11s */
 uint64_t v[8]={1000000000ULL,10000000000ULL,2000000000ULL,20000000000ULL,
                3000000000ULL,11000000000ULL,0,0};
 memcpy(e.m.script,v,sizeof(v));e.m.script_pos=0;e.m.script_on=1;
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_BUSY);
 assert(i9100_als_poll_step(&e.poll)==I9100_ALS_POLL_BUSY);
 int r=i9100_als_poll_step(&e.poll);e.m.script_on=0;
 assert(r!=I9100_ALS_POLL_BUSY&&e.poll.state==I9100_ALS_POLL_S_FAULTED&&
        !e.poll.sched_on&&e.poll.last_error&&!e.poll.qcount);
}
static void t_busy_disabled(void)
{
 struct env e;mk(&e,0,3,1,4);
 e.poll.busy=1;unsigned w=e.m.writes;
 /* a valid busy object deflects even the disabled opt-out */
 assert(i9100_als_poll_start(&e.poll,0)==I9100_ALS_POLL_BUSY&&
        e.poll.busy==1&&e.m.writes==w);
 struct i9100_als_poll cold={0};
 assert(i9100_als_poll_start(&cold,0)==I9100_ALS_POLL_ARGUMENT); /* cold is ARG */
 assert(i9100_als_poll_start(&cold,1)==I9100_ALS_POLL_ARGUMENT);
 e.poll.busy=0;
 assert(i9100_als_poll_start(&e.poll,0)==I9100_ALS_POLL_DISABLED&&
        e.poll.state==I9100_ALS_POLL_S_BOUND&&e.m.writes==w);
}
int main(void)
{
 t_init_contract();puts("PASS INIT_CONTRACT");
 t_happy();puts("PASS HAPPY");
 t_start_gate();puts("PASS START_GATE");
 t_pending_gate();puts("PASS PENDING_GATE");
 t_late_one();puts("PASS LATE_ONE");
 t_queue_full();puts("PASS QUEUE_FULL");
 t_read_contract();puts("PASS READ_CONTRACT");
 t_clock_faults();puts("PASS CLOCK_FAULTS");
 t_stall_count();puts("PASS STALL_COUNT");
 t_stall_ns();puts("PASS STALL_NS");
 t_sample_fault_debt();puts("PASS SAMPLE_FAULT_DEBT");
 t_partial_host();puts("PASS PARTIAL_HOST");
 t_stop_fail();puts("PASS STOP_DENY");
 t_reentrant();puts("PASS REENTRANT");
 t_lifecycle();puts("PASS LIFECYCLE");
 t_status_alias();puts("PASS STATUS_ALIAS");
 t_input_parent();puts("PASS INPUT_PARENT");
 t_retired();puts("PASS RETIRED");
 t_busy_rollback();puts("PASS BUSY_ROLLBACK");
 t_busy_disabled();puts("PASS BUSY_DISABLED");
 puts("i9100_als_poll_test OK");
 return 0;
}
