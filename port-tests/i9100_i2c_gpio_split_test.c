/* SPDX-License-Identifier: BSD-2-Clause
 * Split-bank I2C bitbang model test: REAL i9100_gpio_broker plus a fake
 * multi-bank MMIO/electrical-slave model. Exercises the failure matrix:
 * partial-claim rollback and retained debt, owner loss per lease,
 * STOP/line-cleanup faults, arbitration (no STOP no drive-low), BUS at
 * START, frozen/backward clocks, explicit <=9-pulse recovery, HIGH_Z-only
 * release, reentrancy guards and full alias/range validation. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "i9100_gpio_broker.h"
#include "i9100_i2c_gpio_split.h"
enum {IDLE,RX,ACK,TX,MASTER_ACK,WAIT_STOP};
struct model {
 uint32_t regs[2][1024];unsigned locked,reads,writes,failed_lock,fail_write,sticky_write,write_limit;
 unsigned slave,out_low,ack_low,ack_seen,master_ack,starts,stops,received[32],received_count,read_acks[32],read_ack_count;
 unsigned force_clock,force_bus,arbitrate,nack_address,nack_data,recovery_rises;
 uint8_t memory[256],pointer,tx;uint64_t ns;int stopped_clock,backward_clock;
 unsigned bregion[4],bbase[4],nbanks,sda_bank,sda_pin,scl_bank,scl_pin;
 unsigned state,bits,byte,address_phase,read_mode,need_register,address_count,nack_address_at;
 unsigned reenter;struct i9100_i2c_gpio_split *reenter_module;
};
static unsigned host(struct model *m,unsigned bank,unsigned pin)
{unsigned r=m->bregion[bank],b=m->bbase[bank];unsigned c=(m->regs[r][b/4]>>(pin*4))&15U;return c!=1||!!(m->regs[r][b/4+1]&(1U<<pin));}
static unsigned sclv(struct model *m){return host(m,m->scl_bank,m->scl_pin)&&!m->force_clock;}
static unsigned sdav(struct model *m){return host(m,m->sda_bank,m->sda_pin)&&!m->out_low&&!m->force_bus;}
static void tx_bit(struct model *m){m->out_low=!((m->tx>>(7U-m->bits))&1U);}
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
  assert(m->received_count<32);m->received[m->received_count++]=m->byte;
  if(m->address_phase){m->read_mode=m->byte&1U;
   m->ack_low=(m->byte>>1)==0x19&&!m->nack_address&&m->nack_address_at!=m->address_count;
   m->address_count++;}
  else m->ack_low=!m->nack_data;
  if(m->ack_low&&!m->address_phase){if(m->need_register){m->pointer=(uint8_t)m->byte;m->need_register=0;}else m->memory[m->pointer++]=(uint8_t)m->byte;}
  m->out_low=m->ack_low;m->state=ACK;m->ack_seen=0;
 }else if(m->state==ACK&&m->ack_seen){
  m->out_low=0;m->bits=m->byte=0;
  if(!m->ack_low){m->state=WAIT_STOP;return;}
  if(m->address_phase&&m->read_mode){m->state=TX;m->tx=m->memory[m->pointer];tx_bit(m);}
  else{m->state=RX;if(m->address_phase)m->need_register=1;}
  m->address_phase=0;
 }else if(m->state==TX){
  if(m->bits==8){m->state=MASTER_ACK;m->out_low=0;}else tx_bit(m);
 }else if(m->state==MASTER_ACK){
  if(m->master_ack){m->pointer++;m->tx=m->memory[m->pointer];m->bits=0;m->state=TX;tx_bit(m);}
  else{m->state=WAIT_STOP;m->out_low=0;}
 }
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
 if(m->reenter&&m->reenter_module){
  unsigned w=m->writes;uint8_t b=0;struct i9100_i2c_message q={0x19,0,1,&b};unsigned c;
  assert(i9100_i2c_split_transfer(m->reenter_module,&q,1,&c)==I9100_I2C_BUSY);
  assert(i9100_i2c_split_close(m->reenter_module)==I9100_I2C_BUSY);
  assert(i9100_i2c_split_recover(m->reenter_module)==I9100_I2C_BUSY);
  struct i9100_i2c_split_status st;
  assert(i9100_i2c_split_status(m->reenter_module,&st)==I9100_I2C_BUSY);
  assert(m->writes==w);m->reenter=0;
 }
 return 0;
}
static struct i9100_i2c_gpio_split *mk(struct model *m,struct i9100_gpio_broker *r,
                                       unsigned sb,unsigned sp,unsigned cb,unsigned cp)
{
 static struct i9100_i2c_gpio_split d;
 memset(m,0,sizeof(*m));memset(r,0,sizeof(*r));memset(&d,0,sizeof(d));
 struct i9100_gpio_bank_config cfg[4]={{0x40,0,8,0},{0x80,0,8,0},{0xa0,1,7,0x7f},{0xc0,1,8,0x18}};
 struct i9100_gpio_io io={m,read32,write32,lock,unlock};assert(!i9100_gpio_broker_init(r,&io,cfg,4));
 m->nbanks=4;for(unsigned b=0;b<4;b++){m->bregion[b]=cfg[b].region;m->bbase[b]=cfg[b].offset;}
 m->sda_bank=sb;m->sda_pin=sp;m->scl_bank=cb;m->scl_pin=cp;
 for(unsigned b=0;b<4;b++)for(unsigned n=0;n<4;n++)m->regs[cfg[b].region][cfg[b].offset/4+n]=0xdeadbeefU;
 for(unsigned s=0;s<2;s++){unsigned b=s?cb:sb,p=s?cp:sp,rg=m->bregion[b],ba=m->bbase[b];
  m->regs[rg][ba/4]&=~(15U<<(p*4));m->regs[rg][ba/4+1]&=~(1U<<p);}
 assert(!i9100_gpio_broker_enable(r,1));
 struct i9100_i2c_timing t={m,now,delay,5,32,1000000U,100000000U};
 struct i9100_i2c_split_pins pins={sb,sp,cb,cp};
 struct i9100_i2c_split_extent x={(uintptr_t)r,sizeof(*r),(uintptr_t)m,sizeof(*m),(uintptr_t)m,sizeof(*m)};
 assert(!i9100_i2c_split_init(&d,r,&pins,&t,&x));
 m->reenter_module=&d;m->nack_address_at=~0U;
 return &d;
}
static void t_init_contract(void)
{
 struct model m;struct i9100_gpio_broker r;struct i9100_i2c_gpio_split d={0};
 memset(&m,0,sizeof(m));memset(&r,0,sizeof(r));
 struct i9100_gpio_bank_config cfg[4]={{0x40,0,8,0},{0x80,0,8,0},{0xa0,1,7,0x7f},{0xc0,1,8,0x18}};
 struct i9100_gpio_io io={&m,read32,write32,lock,unlock};assert(!i9100_gpio_broker_init(&r,&io,cfg,4));
 m.nbanks=4;for(unsigned b=0;b<4;b++){m.bregion[b]=cfg[b].region;m.bbase[b]=cfg[b].offset;}
 struct i9100_i2c_timing t={&m,now,delay,5,32,1000000U,100000000U};
 struct i9100_i2c_split_pins p={1,3,0,4};
 struct i9100_i2c_split_extent x={(uintptr_t)&r,sizeof(r),(uintptr_t)&m,sizeof(m),(uintptr_t)&m,sizeof(m)};
 assert(i9100_i2c_split_init(0,&r,&p,&t,&x)==I9100_I2C_ARGUMENT);
 assert(i9100_i2c_split_init(&d,0,&p,&t,&x)==I9100_I2C_ARGUMENT);
 assert(i9100_i2c_split_init(&d,&r,0,&t,&x)==I9100_I2C_ARGUMENT);
 assert(i9100_i2c_split_init(&d,&r,&p,0,&x)==I9100_I2C_ARGUMENT);
 assert(i9100_i2c_split_init(&d,&r,&p,&t,0)==I9100_I2C_ARGUMENT);
 assert(i9100_i2c_split_init((struct i9100_i2c_gpio_split *)((char *)&d+1),&r,&p,&t,&x)==I9100_I2C_ARGUMENT);
 struct i9100_i2c_split_pins *inside=(struct i9100_i2c_split_pins *)((char *)&d+4);
 assert(i9100_i2c_split_init(&d,&r,inside,&t,&x)==I9100_I2C_ARGUMENT);
 struct i9100_i2c_split_extent bad=x;bad.broker_base=(uintptr_t)&r+8;bad.broker_bytes=~(uintptr_t)0;
 assert(i9100_i2c_split_init(&d,&r,&p,&t,&bad)==I9100_I2C_ARGUMENT); /* wrapping range */
 bad=x;bad.broker_bytes=sizeof(r)-4;assert(i9100_i2c_split_init(&d,&r,&p,&t,&bad)==I9100_I2C_ARGUMENT);
 bad=x;bad.broker_base=(uintptr_t)&r+4;assert(i9100_i2c_split_init(&d,&r,&p,&t,&bad)==I9100_I2C_ARGUMENT);
 bad=x;bad.broker_base=(uintptr_t)&d;bad.broker_bytes=sizeof(d);
 assert(i9100_i2c_split_init(&d,&r,&p,&t,&bad)==I9100_I2C_ARGUMENT); /* d inside broker extent */
 bad=x;bad.cookie_base=0;bad.cookie_bytes=0;assert(i9100_i2c_split_init(&d,&r,&p,&t,&bad)==I9100_I2C_ARGUMENT);
 bad=x;bad.cookie_base=(uintptr_t)&m+16;bad.cookie_bytes=4;
 assert(i9100_i2c_split_init(&d,&r,&p,&t,&bad)==I9100_I2C_ARGUMENT); /* cookie outside extent */
 bad=x;bad.broker_io_base=0;bad.broker_io_bytes=0;assert(i9100_i2c_split_init(&d,&r,&p,&t,&bad)==I9100_I2C_ARGUMENT);
 bad=x;bad.broker_io_base=(uintptr_t)&m+16;bad.broker_io_bytes=4;
 assert(i9100_i2c_split_init(&d,&r,&p,&t,&bad)==I9100_I2C_ARGUMENT); /* io.cookie outside extent */
 memset(&d,0,sizeof(d));assert(!i9100_i2c_split_init(&d,&r,&p,&t,&x));
 assert(d.state==I9100_I2C_SPLIT_OFF&&d.need==3&&d.valid&&!d.held);
 assert(!m.reads&&!m.writes); /* init must perform zero MMIO */
 struct i9100_gpio_broker z;memset(&z,0,sizeof(z));z.count=2;
 struct i9100_i2c_split_extent zx={(uintptr_t)&z,sizeof(z),0,0,(uintptr_t)&m,sizeof(m)};
 assert(i9100_i2c_split_init(&d,&z,&p,&t,&zx)==I9100_I2C_ARGUMENT); /* io callbacks NULL */
 struct i9100_gpio_broker r0;memcpy(&r0,&r,sizeof(r0));r0.count=0;
 struct i9100_i2c_split_extent x0={(uintptr_t)&r0,sizeof(r0),0,0,(uintptr_t)&m,sizeof(m)};
 assert(i9100_i2c_split_init(&d,&r0,&p,&t,&x0)==I9100_I2C_ARGUMENT);
 struct i9100_i2c_split_pins bp=p;bp.sda_bank=9;assert(i9100_i2c_split_init(&d,&r,&bp,&t,&x)==I9100_I2C_ARGUMENT);
 bp=p;bp.sda_pin=9;assert(i9100_i2c_split_init(&d,&r,&bp,&t,&x)==I9100_I2C_ARGUMENT);
 bp=p;bp.scl_bank=2;bp.scl_pin=7;assert(i9100_i2c_split_init(&d,&r,&bp,&t,&x)==I9100_I2C_ARGUMENT); /* pin>=pins */
 struct i9100_i2c_split_pins same={1,3,1,3};assert(i9100_i2c_split_init(&d,&r,&same,&t,&x)==I9100_I2C_ARGUMENT);
 struct i9100_i2c_timing bt=t;bt.now_ns=0;assert(i9100_i2c_split_init(&d,&r,&p,&bt,&x)==I9100_I2C_ARGUMENT);
 bt=t;bt.delay_us=0;assert(i9100_i2c_split_init(&d,&r,&p,&bt,&x)==I9100_I2C_ARGUMENT);
 bt=t;bt.half_us=0;assert(i9100_i2c_split_init(&d,&r,&p,&bt,&x)==I9100_I2C_ARGUMENT);
 bt=t;bt.half_us=1001;assert(i9100_i2c_split_init(&d,&r,&p,&bt,&x)==I9100_I2C_ARGUMENT);
 bt=t;bt.poll_bound=0;assert(i9100_i2c_split_init(&d,&r,&p,&bt,&x)==I9100_I2C_ARGUMENT);
 bt=t;bt.poll_bound=100001;assert(i9100_i2c_split_init(&d,&r,&p,&bt,&x)==I9100_I2C_ARGUMENT);
 bt=t;bt.stretch_ns=0;assert(i9100_i2c_split_init(&d,&r,&p,&bt,&x)==I9100_I2C_ARGUMENT);
 bt=t;bt.stretch_ns=t.transfer_ns+1;assert(i9100_i2c_split_init(&d,&r,&p,&bt,&x)==I9100_I2C_ARGUMENT);
 unsigned done;uint8_t b=0;struct i9100_i2c_message q={0x19,0,1,&b};
 memset(&d,0,sizeof(d));assert(!i9100_i2c_split_init(&d,&r,&p,&t,&x));
 assert(i9100_i2c_split_transfer(&d,&q,1,&done)==I9100_I2C_ARGUMENT); /* OFF gate */
 assert(i9100_i2c_split_recover(&d)==I9100_I2C_ARGUMENT);
 assert(!i9100_i2c_split_close(&d));assert(!i9100_i2c_split_close(&d)); /* idempotent OFF */
 struct i9100_i2c_split_status st;assert(!i9100_i2c_split_status(&d,&st)&&st.state==I9100_I2C_SPLIT_OFF&&!st.held);
 puts("PASS init validation/extent/alias/zero-MMIO/OFF gates and idempotent close");
}
static void t_open_claims(void)
{
 struct model m;struct i9100_gpio_broker r;
 /* disabled broker -> open is a clean failure with zero MMIO */
 {struct i9100_gpio_broker r2;struct model m2;memset(&r2,0,sizeof(r2));memset(&m2,0,sizeof(m2));
  struct i9100_gpio_bank_config cfg[1]={{0x40,0,8,0}};struct i9100_gpio_io io={&m2,read32,write32,lock,unlock};
  assert(!i9100_gpio_broker_init(&r2,&io,cfg,1));m2.nbanks=1;m2.bregion[0]=0;m2.bbase[0]=0x40;
  struct i9100_i2c_timing t={&m2,now,delay,5,32,1000000U,100000000U};
  struct i9100_i2c_split_pins p={0,3,0,4};
  struct i9100_i2c_split_extent x={(uintptr_t)&r2,sizeof(r2),(uintptr_t)&m2,sizeof(m2),(uintptr_t)&m2,sizeof(m2)};
  struct i9100_i2c_gpio_split d;assert(!i9100_i2c_split_init(&d,&r2,&p,&t,&x));
  assert(i9100_i2c_split_open(&d)==I9100_GPIO_DISABLED&&d.state==I9100_I2C_SPLIT_OFF&&!d.held);
  assert(!m2.reads&&!m2.writes);}
 /* reserved bank pin: open fails RESERVED; the earlier lower-bank claim rolls back */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,2,2,0,4);
  assert(i9100_i2c_split_open(d)==I9100_GPIO_RESERVED&&d->state==I9100_I2C_SPLIT_OFF&&!d->held);
  assert(!r.banks[0].owners[4]);}
 /* same bank: single merged lease */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,1,3,1,4);assert(d->need==1);
  assert(!i9100_i2c_split_open(d)&&d->held==1&&d->state==I9100_I2C_SPLIT_OPEN);
  assert(r.banks[1].owners[3]==d->lease[0].generation&&r.banks[1].owners[4]==d->lease[0].generation);
  assert(!i9100_i2c_split_destroy(d)&&!d->valid);}
 /* cross bank: ascending order, two leases */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(d->need==3);
  assert(!i9100_i2c_split_open(d)&&d->held==3);
  assert(d->lease[0].bank==0&&d->lease[1].bank==1);
  assert(r.banks[0].owners[3]==d->lease[0].generation&&r.banks[1].owners[4]==d->lease[1].generation);
  assert(!i9100_i2c_split_destroy(d));}
 /* second-claim failure: clean rollback of the first lease */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);struct i9100_gpio_lease held={0};
  assert(!i9100_gpio_claim(&r,1,1U<<4,&held));
  assert(i9100_i2c_split_open(d)==I9100_GPIO_BUSY&&d->state==I9100_I2C_SPLIT_OFF&&!d->held);
  assert(!r.banks[0].owners[3]); /* rollback released bank0 */
  assert(!i9100_gpio_release(&held,I9100_GPIO_HIGH_Z));
  assert(!i9100_i2c_split_open(d)&&d->held==3); /* retry after conflict clears */
  assert(!i9100_i2c_split_destroy(d));}
 /* rollback itself fails: first claim stays as debt -> PENDING, then close clears */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);struct i9100_gpio_lease held={0};
  assert(!i9100_gpio_claim(&r,1,1U<<4,&held));m.sticky_write=1;
  assert(i9100_i2c_split_open(d)==I9100_GPIO_BUSY&&d->state==I9100_I2C_SPLIT_PENDING&&d->held==1);
  assert(d->cleanup_error==I9100_GPIO_IO&&r.banks[0].owners[3]);
  m.sticky_write=0;assert(!i9100_i2c_split_close(d)&&d->state==I9100_I2C_SPLIT_OFF&&!d->held);
  assert(!i9100_gpio_release(&held,I9100_GPIO_HIGH_Z));
  assert(!i9100_i2c_split_open(d)&&d->held==3&&!i9100_i2c_split_destroy(d));}
 puts("PASS disabled/reserved opens,merged vs ascending two-lease claims,rollback and retained debt");
}
static void t_waveform(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done;uint8_t reg=15,bytes[2]={0};
 /* cross-bank: real electrical slave exchange */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
  m.slave=1;m.memory[15]=0x33;m.memory[16]=0x84;
  struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
  assert(!i9100_i2c_split_transfer(d,msgs,2,&done)&&done==2&&bytes[0]==0x33&&bytes[1]==0x84);
  assert(m.starts==2&&m.stops==1&&m.received_count==3&&m.received[0]==0x32&&m.received[1]==15&&m.received[2]==0x33);
  assert(m.read_ack_count==2&&m.read_acks[0]==1&&m.read_acks[1]==0);
  assert(d->state==I9100_I2C_SPLIT_OPEN&&!i9100_i2c_split_destroy(d));}
 /* same-bank merged lease drives both lines through one claim */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,1,3,1,4);assert(!i9100_i2c_split_open(d));
  m.slave=1;m.memory[15]=0x33;m.memory[16]=0x84;bytes[0]=bytes[1]=0;
  struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
  assert(!i9100_i2c_split_transfer(d,msgs,2,&done)&&done==2&&bytes[0]==0x33);
  assert(!i9100_i2c_split_destroy(d));}
 puts("PASS cross-bank and merged-lease repeated-START waveforms vs the electrical slave");
}
static void t_completed_nack(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done=0xFFFF;uint8_t reg=15,bytes[2]={0};
 struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
 m.slave=1;m.memory[15]=0x33;m.memory[16]=0x84;
 uint8_t reg2=15;
 struct i9100_i2c_message msgs[3]={{0x19,0,1,&reg},{0x19,0,1,&reg2},{0x19,1,2,bytes}};
 m.nack_address_at=2; /* only the third message's address byte gets NACKed */
 unsigned stops=m.stops;
 int rc=i9100_i2c_split_transfer(d,msgs,3,&done);
 assert(rc==I9100_I2C_ADDRESS_NACK&&done==2);
 assert(m.stops==stops+1&&d->state==I9100_I2C_SPLIT_OPEN&&!d->busy);
 assert(d->error==I9100_I2C_ADDRESS_NACK&&!d->cleanup_error);
 /* NACK is soft: the bus stays OPEN and a clean retry succeeds */
 m.nack_address_at=~0U;done=0;
 struct i9100_i2c_message good[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
 assert(!i9100_i2c_split_transfer(d,good,2,&done)&&done==2&&bytes[0]==0x33);
 /* data NACK on the first message completes zero messages */
 m.nack_data=1;done=9;
 assert(i9100_i2c_split_transfer(d,good,2,&done)==I9100_I2C_DATA_NACK&&!done);
 assert(d->state==I9100_I2C_SPLIT_OPEN);
 assert(!i9100_i2c_split_destroy(d));
 puts("PASS whole-message completion,address/data NACK soft errors and sticky error receipt");
}
static void t_bus_at_start(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done;uint8_t reg=15,bytes[2]={0};
 struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
 m.force_bus=1;
 struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
 unsigned stops=m.stops;
 assert(i9100_i2c_split_transfer(d,msgs,2,&done)==I9100_I2C_BUS&&!done&&!d->busy);
 assert(m.stops==stops&&d->state==I9100_I2C_SPLIT_OPEN); /* never acquired: no STOP */
 assert(((m.regs[0][0x40/4]>>(3*4))&15U)==0); /* sda released to input, never driven */
 assert(((m.regs[0][0x80/4]>>(4*4))&15U)==0);
 assert(d->error==I9100_I2C_BUS);
 m.force_bus=0;m.slave=1;m.memory[15]=0x33;m.memory[16]=0x84;
 assert(!i9100_i2c_split_transfer(d,msgs,2,&done)&&done==2); /* healthy retry */
 assert(!i9100_i2c_split_destroy(d));
 puts("PASS BUS at START: no STOP,no drive-low,OPEN retained and clean retry");
}
static void t_arbitration(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done;uint8_t reg=15,bytes[2]={0};
 struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
 m.slave=1;m.memory[15]=0x33;m.arbitrate=1;
 struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
 unsigned stops=m.stops;
 assert(i9100_i2c_split_transfer(d,msgs,2,&done)==I9100_I2C_ARBITRATION);
 assert(m.stops==stops); /* lost bus: no STOP attempt */
 assert(((m.regs[0][0x40/4]>>(3*4))&15U)==0&&((m.regs[0][0x80/4]>>(4*4))&15U)==0); /* released, not driven */
 assert(d->state==I9100_I2C_SPLIT_FAULT&&d->held==3&&!d->busy);
 assert(i9100_i2c_split_transfer(d,msgs,2,&done)==I9100_I2C_ARGUMENT); /* FAULT gate */
 m.slave=m.out_low=0;
 assert(!i9100_i2c_split_close(d)&&d->state==I9100_I2C_SPLIT_OFF&&!d->held);
 assert(!i9100_i2c_split_destroy(d));
 puts("PASS arbitration mid-transfer: no STOP,no drive-low,FAULT with leases kept");
}
static void t_owner_lost(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done;uint8_t reg=15,bytes[2]={0};
 /* same-bank merged lease loses owner on sda pin */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,1,3,1,4);assert(!i9100_i2c_split_open(d));
  unsigned gen=r.banks[1].owners[3];r.banks[1].owners[3]=0; /* steal sda */
  struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
  unsigned stops=m.stops;
  assert(i9100_i2c_split_transfer(d,msgs,2,&done)==I9100_GPIO_OWNER&&!done);
  assert(m.stops==stops&&d->state==I9100_I2C_SPLIT_FAULT&&d->sda_dead);
  assert(i9100_i2c_split_close(d)==I9100_GPIO_OWNER&&d->state==I9100_I2C_SPLIT_PENDING&&d->held==1);
  assert(d->cleanup_error==I9100_GPIO_OWNER);
  r.banks[1].owners[3]=gen; /* the pin returns under our generation */
  assert(!i9100_i2c_split_close(d)&&d->state==I9100_I2C_SPLIT_OFF&&!d->held);
  assert(!i9100_i2c_split_destroy(d));}
 /* cross-bank: sda lease owner stolen; the independent scl lease still returns */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
  r.banks[0].owners[3]=0;
  struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
  assert(i9100_i2c_split_transfer(d,msgs,2,&done)==I9100_GPIO_OWNER);
  assert(d->state==I9100_I2C_SPLIT_FAULT&&d->sda_dead&&!d->scl_dead);
  assert(i9100_i2c_split_close(d)==I9100_GPIO_OWNER&&d->state==I9100_I2C_SPLIT_PENDING&&d->held==1);
  assert(!r.banks[1].owners[4]); /* live lease was returned */
  assert(i9100_i2c_split_destroy(d)==I9100_GPIO_OWNER&&d->valid); /* debt blocks destroy */
 }
 puts("PASS owner loss per lease: no new MMIO on dead line,FAULT,independent lease still returned,debt kept");
}
static void t_clock_strict(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done;uint8_t reg=15,bytes[2]={0};
 /* frozen clock: every delay must see strict progress */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
  m.stopped_clock=1;
  struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
  unsigned stops=m.stops;
  assert(i9100_i2c_split_transfer(d,msgs,2,&done)==I9100_I2C_TIMEOUT&&!done);
  assert(m.stops==stops&&d->state==I9100_I2C_SPLIT_FAULT);
  assert(((m.regs[0][0x40/4]>>(3*4))&15U)==0); /* released, never driven */
  assert(!i9100_i2c_split_close(d)&&d->state==I9100_I2C_SPLIT_OFF);
  assert(!i9100_i2c_split_destroy(d));}
 /* backward clock: monotone tick rejects */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
  m.backward_clock=1;
  struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
  assert(i9100_i2c_split_transfer(d,msgs,2,&done)==I9100_I2C_TIMEOUT&&d->state==I9100_I2C_SPLIT_FAULT);
  assert(!i9100_i2c_split_destroy(d));}
 /* SCL held low: stretch bound then TIMEOUT */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
  m.slave=1;m.force_clock=1;
  struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
  unsigned stops=m.stops;
  assert(i9100_i2c_split_transfer(d,msgs,2,&done)==I9100_I2C_TIMEOUT&&m.stops==stops);
  assert(d->state==I9100_I2C_SPLIT_FAULT);
  assert(!i9100_i2c_split_destroy(d));}
 puts("PASS frozen,backward and SCL-stuck clocks bounded to TIMEOUT without drive-low");
}
static void t_stop_and_cleanup_failures(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done;uint8_t reg=15,bytes[2]={0};
 /* run a clean transfer once to learn the write count for precise gating */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
  m.slave=1;m.memory[15]=0x33;m.memory[16]=0x84;
  struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
  assert(!i9100_i2c_split_transfer(d,msgs,2,&done));unsigned total=m.writes;
  assert(!i9100_i2c_split_destroy(d));
  /* tail-write failure lands inside STOP/line cleanup -> FAULT + debt kept */
  d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
  m.slave=1;m.memory[15]=0x33;m.memory[16]=0x84;m.write_limit=total-3;
  int rc=i9100_i2c_split_transfer(d,msgs,2,&done);
  assert(rc&&d->state==I9100_I2C_SPLIT_FAULT&&d->held==3&&d->cleanup_error&&!d->busy);
  m.write_limit=0;
  /* force both pin muxes to output so HIGH_Z release readback must change them */
  m.regs[0][0x40/4]|=1U<<12;m.regs[0][0x80/4]|=1U<<16;m.sticky_write=1;
  assert(i9100_i2c_split_close(d)==I9100_GPIO_IO&&d->state==I9100_I2C_SPLIT_PENDING&&d->held==3);
  m.sticky_write=0;assert(!i9100_i2c_split_close(d)&&d->state==I9100_I2C_SPLIT_OFF&&!d->held);
  assert(!i9100_i2c_split_destroy(d));}
 /* claim-time lock failure keeps zero held */
 {struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);m.failed_lock=1;
  assert(i9100_i2c_split_open(d)==I9100_GPIO_BUSY&&!d->held&&d->state==I9100_I2C_SPLIT_OFF);
  m.failed_lock=0;assert(!i9100_i2c_split_open(d)&&d->held==3);
  assert(!i9100_i2c_split_destroy(d));}
 puts("PASS STOP/line-cleanup failure FAULT,debt kept through close retries,claim IO failure");
}
static void t_reentrant(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done;uint8_t reg=15,bytes[2]={0};
 struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
 m.slave=1;m.memory[15]=0x33;m.memory[16]=0x84;m.reenter=1;
 struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
 assert(!i9100_i2c_split_transfer(d,msgs,2,&done)&&done==2&&!m.reenter);
 assert(!i9100_i2c_split_destroy(d));
 puts("PASS reentrant transfer/close/recover/status inside callbacks all rejected BUSY");
}
static void t_alias_range(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done;uint8_t reg=15,bytes[2]={0};
 struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);assert(!i9100_i2c_split_open(d));
 struct i9100_i2c_message good[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
 assert(i9100_i2c_split_transfer(d,0,2,&done)==I9100_I2C_ARGUMENT);
 assert(i9100_i2c_split_transfer(d,good,0,&done)==I9100_I2C_ARGUMENT);
 assert(i9100_i2c_split_transfer(d,good,9,&done)==I9100_I2C_ARGUMENT);
 assert(i9100_i2c_split_transfer(d,good,2,0)==I9100_I2C_ARGUMENT);
 struct i9100_i2c_message bad[2]={{7,0,1,&reg},{0x19,1,2,bytes}};
 assert(i9100_i2c_split_transfer(d,bad,2,&done)==I9100_I2C_ARGUMENT);
 bad[0].address=0x78;assert(i9100_i2c_split_transfer(d,bad,2,&done)==I9100_I2C_ARGUMENT);
 bad[0]=good[0];bad[0].read=2;assert(i9100_i2c_split_transfer(d,bad,2,&done)==I9100_I2C_ARGUMENT);
 bad[0]=good[0];bad[0].bytes=0;assert(i9100_i2c_split_transfer(d,bad,2,&done)==I9100_I2C_ARGUMENT);
 bad[0]=good[0];bad[0].length=0;assert(i9100_i2c_split_transfer(d,bad,2,&done)==I9100_I2C_ARGUMENT);
 bad[0]=good[0];bad[0].length=257;assert(i9100_i2c_split_transfer(d,bad,2,&done)==I9100_I2C_ARGUMENT);
 struct i9100_i2c_message fat[2]={{0x19,0,4,(uint8_t *)&r},{0x19,1,2,bytes}};
 assert(i9100_i2c_split_transfer(d,fat,2,&done)==I9100_I2C_ARGUMENT); /* payload inside broker extent */
 static uint8_t big[2048];
 struct i9100_i2c_message tot[8];
 for(unsigned n=0;n<8;n++)tot[n]=(struct i9100_i2c_message){0x19,0,256,big+256*n};
 assert(i9100_i2c_split_transfer(d,tot,8,&done)==I9100_I2C_ARGUMENT); /* total>1024 */
 struct i9100_i2c_message self[1]={{0x19,0,1,(uint8_t *)d}};
 assert(i9100_i2c_split_transfer(d,self,1,&done)==I9100_I2C_ARGUMENT); /* payload covers module state */
 self[0].bytes=(uint8_t *)self;assert(i9100_i2c_split_transfer(d,self,1,&done)==I9100_I2C_ARGUMENT); /* covers msgs array */
 self[0].bytes=(uint8_t *)&done;self[0].length=4;assert(i9100_i2c_split_transfer(d,self,1,&done)==I9100_I2C_ARGUMENT);
 self[0].length=1;self[0].bytes=bytes;
 assert(i9100_i2c_split_transfer(d,good,2,(unsigned *)good)==I9100_I2C_ARGUMENT); /* out covers msgs */
 uint8_t pair[8];struct i9100_i2c_message ov[2]={{0x19,0,4,pair},{0x19,0,4,pair+3}};
 assert(i9100_i2c_split_transfer(d,ov,2,&done)==I9100_I2C_ARGUMENT); /* payload-payload overlap */
 assert(i9100_i2c_split_transfer(d,good,2,(unsigned *)d)==I9100_I2C_ARGUMENT); /* out covers module */
 struct i9100_i2c_split_status st;
 assert(i9100_i2c_split_status(d,(struct i9100_i2c_split_status *)d)==I9100_I2C_ARGUMENT);
 assert(i9100_i2c_split_status(d,(struct i9100_i2c_split_status *)&r)==I9100_I2C_ARGUMENT); /* out covers broker extent */
 assert(!i9100_i2c_split_status(d,&st)&&st.state==I9100_I2C_SPLIT_OPEN&&st.held==3);
 m.slave=1;m.memory[15]=0x33;m.memory[16]=0x84;
 assert(!i9100_i2c_split_transfer(d,good,2,&done)&&done==2);
 assert(!i9100_i2c_split_destroy(d));
 puts("PASS alias/range validation: addresses,lengths,count,total,payload/out/module/extent overlaps");
}
static void t_high_z_neighbors(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done;uint8_t reg=15,bytes[2]={0};
 struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);
 assert(!i9100_i2c_split_open(d));
 /* pretend the saved snapshot says the pin was output-high pre-claim:
  * a HIGH_Z release must still write input, never re-drive that latch */
 d->lease[0].saved[0]|=1U<<12;d->lease[0].saved[1]|=1U<<3;
 m.slave=1;m.memory[15]=0x33;m.memory[16]=0x84;
 struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
 uint32_t con0[4],con1[4];memcpy(con0,m.regs[0]+0x40/4,16);memcpy(con1,m.regs[0]+0x80/4,16);
 assert(!i9100_i2c_split_transfer(d,msgs,2,&done));
 assert(!i9100_i2c_split_close(d));
 /* HIGH_Z: our pin muxes read 0 (input), never the saved output latch */
 assert(((m.regs[0][0x40/4]>>(3*4))&15U)==0&&((m.regs[0][0x80/4]>>(4*4))&15U)==0);
 /* every field that is not our pins survives open+transfer+close untouched */
 uint32_t msk0[4]={(15U<<12),1U<<3,3U<<6,3U<<6},msk1[4]={(15U<<16),1U<<4,3U<<8,3U<<8};
 for(unsigned n=0;n<4;n++){
  assert((m.regs[0][0x40/4+n]&~msk0[n])==(con0[n]&~msk0[n]));
  assert((m.regs[0][0x80/4+n]&~msk1[n])==(con1[n]&~msk1[n]));
 }
 assert(!i9100_i2c_split_destroy(d));
 puts("PASS HIGH_Z-only release never re-drives saved latch,neighbour fields preserved end to end");
}
static void t_recover(void)
{
 struct model m;struct i9100_gpio_broker r;unsigned done;uint8_t reg=15,bytes[2]={0};
 struct i9100_i2c_gpio_split *d=mk(&m,&r,0,3,1,4);
 assert(i9100_i2c_split_recover(d)==I9100_I2C_ARGUMENT); /* OFF gate */
 assert(!i9100_i2c_split_open(d));
 m.force_bus=1;assert(!i9100_i2c_split_recover(d)&&m.recovery_rises==9);
 assert(d->state==I9100_I2C_SPLIT_OPEN);
 m.slave=1;m.memory[15]=0x33;m.memory[16]=0x84;
 struct i9100_i2c_message msgs[2]={{0x19,0,1,&reg},{0x19,1,2,bytes}};
 assert(!i9100_i2c_split_transfer(d,msgs,2,&done)&&done==2);
 /* recover inside FAULT is refused */
 m.arbitrate=1;assert(i9100_i2c_split_transfer(d,msgs,2,&done)==I9100_I2C_ARBITRATION);
 assert(d->state==I9100_I2C_SPLIT_FAULT&&i9100_i2c_split_recover(d)==I9100_I2C_ARGUMENT);
 m.slave=m.out_low=0;
 assert(!i9100_i2c_split_close(d)&&!i9100_i2c_split_open(d)&&d->state==I9100_I2C_SPLIT_OPEN);
 m.recovery_rises=0;m.force_bus=1;assert(!i9100_i2c_split_recover(d)&&m.recovery_rises==9);
 assert(!i9100_i2c_split_destroy(d));
 puts("PASS explicit bounded recovery only in OPEN,9 pulses,never in OFF/FAULT");
}
int main(void)
{
 t_init_contract();t_open_claims();t_waveform();t_completed_nack();
 t_bus_at_start();t_arbitration();t_owner_lost();t_clock_strict();
 t_stop_and_cleanup_failures();t_reentrant();t_alias_range();
 t_high_z_neighbors();t_recover();
 puts("i9100_i2c_gpio_split_test OK");
 return 0;
}
