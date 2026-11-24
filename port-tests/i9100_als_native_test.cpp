/* Offline model: the real six-module chain als_native + poll + CM +
 * bridge + split + broker + native GPIO MMIO over the OSSynchronizeIO
 * edge-accurate open-drain slave. The wrapper is compiled as its own
 * TU and really linked - this test sees only the public header plus
 * the native shadow for fault injection (lock log, gpio_lock). */
#include "i9100_als_native.h"
#include "i9100_gpio_view_native.h"
#include "i9100_als_native_model.h"
static void mkcfg(struct i9100_als_native_config *c,unsigned sb,unsigned sp,unsigned cb,unsigned cp)
{
 memset(c,0,sizeof(*c));
 c->schema=I9100_ALS_NATIVE_SCHEMA;
 c->pins=(struct i9100_i2c_split_pins){sb,sp,cb,cp};
 c->half_us=5;c->poll_bound=32;c->stretch_ns=1000000U;c->transfer_ns=100000000U;
 c->profile=(struct i9100_cm3663_profile){I9100_CM3663_SCHEMA,I9100_CM3663_U1_PROFILE};
 c->poll=(struct i9100_als_poll_config){I9100_ALS_POLL_SCHEMA,0,0};
}
static struct i9100_als_native *mk(i9100_peripheral_native *par,struct i9100_als_native_config *c)
{struct i9100_als_native *n=0;assert(!i9100_als_native_create(1,par,c,&n)&&n);return n;}
static IOLock *wrapper_alock(unsigned before){assert(alsn_lock_count>before);return alsn_lock_log[before];}
/* Fault-injection TU section: the implementation is compiled a second
 * time inside this file with its public entry points renamed (inj_*)
 * and the two debt verbs symbol-wrapped to the audit gates below; the
 * normal chain and production-reserved paths still run the real
 * separately-linked TU. The struct definition this yields is also the
 * shadow the harness uses to verify stage flags and release retained
 * debts explicitly at test-cleanup. */
static int deny_export,deny_put;
static struct i9100_native_parent_hold *audit_debt;
static int audit_export(const struct i9100_native_parent_hold *h,struct i9100_gpio_view *v)
{if(deny_export)return I9100_GPIO_ARGUMENT;return i9100_gpio_view_native_export(h,v);}
static int audit_put(struct i9100_native_parent_hold *h)
{if(deny_put){audit_debt=h;return I9100_GPIO_OWNER;}return i9100_peripheral_native_hold_put(h);}
/* function-like renames: the i9100_als_native_status struct tag keeps
 * its name while every call/definition is rebound to inj_* */
#define i9100_als_native_create(a,b,c,d) inj_create(a,b,c,d)
#define i9100_als_native_start(a,b) inj_start(a,b)
#define i9100_als_native_step(a) inj_step(a)
#define i9100_als_native_read(a,b,c,d) inj_read(a,b,c,d)
#define i9100_als_native_status(a,b) inj_status(a,b)
#define i9100_als_native_stop(a) inj_stop(a)
#define i9100_als_native_destroy(a) inj_destroy(a)
#define i9100_gpio_view_native_export audit_export
#define i9100_peripheral_native_hold_put audit_put
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_als_native.cpp"
#undef i9100_als_native_create
#undef i9100_als_native_start
#undef i9100_als_native_step
#undef i9100_als_native_read
#undef i9100_als_native_status
#undef i9100_als_native_stop
#undef i9100_als_native_destroy
#undef i9100_gpio_view_native_export
#undef i9100_peripheral_native_hold_put
/* TEST-CLEANUP only, invoked strictly after the debt-retention asserts:
 * the API contract never force-frees a debtor object, so the harness
 * settles the retained resources itself - the split's still-held GPIO
 * leases, the parent hold and the A lock - explicit, visible, and
 * counted by the allocation tracker so no hidden leak can pass. */
static void harness_release(struct i9100_als_native *n)
{
 if(!n)return;
 for(unsigned i=0;i<2&&n->split.held;i++)
  if((n->split.held&(1U<<i))&&n->split.lease[i].active){
   assert(!i9100_gpio_release(&n->split.lease[i],I9100_GPIO_HIGH_Z));
   n->split.held&=~(1U<<i);
  }
 if(n->hold_up&&n->hold.owned)
  {assert(!i9100_peripheral_native_hold_put(&n->hold));n->hold_up=0;}
 if(n->lock_up&&n->a_lock){
  assert(!n->serial.held);
  IOLockFree(n->a_lock);n->a_lock=0;n->serial.lock=0;n->lock_up=0;
 }
 n->self=0;IOFree(n,0);
}
/* Detach every injection pointer before the referenced objects (the
 * watched A lock, the broker inside par, the reentered n) can be freed:
 * the unlock-driven pump samples awatch on EVERY lock release, so a
 * stale awatch/broker/reenter outliving its object is a real UAF. */
static void disarm(void)
{alsn.active=0;alsn.slave=0;alsn.awatch=0;alsn.broker=0;
 alsn.reenter=0;alsn.kick_enabled_off=0;}
static void t_create0(void)
{
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=0;
 unsigned a0=allocations;
 assert(i9100_als_native_create(0,par,&c,&n)==I9100_ALSN_DISABLED&&!n);
 assert(i9100_als_native_create(2,par,&c,&n)==I9100_ALSN_ARGUMENT&&!n);
 assert(allocations==a0); /* zero allocation, zero hold */
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_create_contract(void)
{
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=0,*junk=(struct i9100_als_native *)0x10;
 unsigned a0=allocations;
 assert(i9100_als_native_create(1,par,&c,0)==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_create(1,par,0,&n)==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_create(1,0,&c,&n)==I9100_ALSN_ARGUMENT);
 n=junk;assert(i9100_als_native_create(1,par,&c,&n)==I9100_ALSN_ARGUMENT&&n==junk); /* *out must be NULL */
 n=0;assert(i9100_als_native_create(1,par,&c,(struct i9100_als_native **)((char *)&n+1))==I9100_ALSN_ARGUMENT);
 struct i9100_als_native_config bad=c;
 bad.schema^=1;assert(i9100_als_native_create(1,par,&bad,&n)==I9100_ALSN_ARGUMENT);
 bad=c;bad.profile.variant=2;assert(i9100_als_native_create(1,par,&bad,&n)==I9100_ALSN_ARGUMENT);
 bad=c;bad.poll.schema^=1;assert(i9100_als_native_create(1,par,&bad,&n)==I9100_ALSN_ARGUMENT);
 bad=c;bad.pins.sda_bank=I9100_GPIO_BANKS_MAX;assert(i9100_als_native_create(1,par,&bad,&n)==I9100_ALSN_ARGUMENT);
 bad=c;bad.pins.scl_pin=8;assert(i9100_als_native_create(1,par,&bad,&n)==I9100_ALSN_ARGUMENT);
 bad=c;bad.half_us=0;assert(i9100_als_native_create(1,par,&bad,&n)==I9100_ALSN_ARGUMENT);
 bad=c;bad.poll.stall_max=I9100_ALS_POLL_STALL_MAX+1;assert(i9100_als_native_create(1,par,&bad,&n)==I9100_ALSN_ARGUMENT);
 bad=c;bad.transfer_ns=0;assert(i9100_als_native_create(1,par,&bad,&n)==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_create(1,par,(struct i9100_als_native_config *)((char *)&c+1),&n)==I9100_ALSN_ARGUMENT);
 struct i9100_als_native_config *wrapc=(struct i9100_als_native_config *)(~(uintptr_t)0-sizeof(c)+1);
 assert(i9100_als_native_create(1,par,wrapc,&n)==I9100_ALSN_ARGUMENT);
 /* out inside cfg's own span: rejected before any allocation */
 assert(i9100_als_native_create(1,par,&c,(struct i9100_als_native **)&c)==I9100_ALSN_ARGUMENT);
 /* parent-domain preflight BEFORE any debt: an out or cfg anywhere
  * inside (or partially crossing) the real parent object is refused
  * with zero hold, zero allocation and the parent's bytes untouched */
 assert(i9100_als_native_create(1,par,&c,(struct i9100_als_native **)&par->uart.owner)==I9100_ALSN_ARGUMENT);
 assert(par->uart.owner==0&&par->children==0);
 assert(i9100_als_native_create(1,par,&c,(struct i9100_als_native **)((char *)par+sizeof(*par)-4U))==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_create(1,par,(struct i9100_als_native_config *)&par->clocks,&n)==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_create(1,(i9100_peripheral_native *)((char *)par+1),&c,&n)==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_create(1,(i9100_peripheral_native *)(~(uintptr_t)0-8U),&c,&n)==I9100_ALSN_ARGUMENT);
 assert(!n&&allocations==a0&&par->children==0);
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_bound_zero_io(void)
{
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 unsigned b0=barriers;
 struct i9100_als_native *n=mk(par,&c);
 struct i9100_als_native_status st;
 assert(!i9100_als_native_status(n,&st));
 assert(st.state==I9100_ALSN_S_BOUND&&st.phase==I9100_ALSN_P_BOUND&&st.hold_owned);
 assert(st.parent_children==I9100_ALSN_UNKNOWN);
 assert(st.split.state==I9100_I2C_SPLIT_OFF&&st.split.valid);
 assert(st.bus.state==I9100_CBUS_BOUND);
 assert(st.poll.state==I9100_ALS_POLL_S_BOUND&&!st.poll.sched_on);
 assert(st.poll.host_state==I9100_ALS_POLL_HOST_UNKNOWN&&!st.poll.host_owned_by_poll);
 assert(barriers==b0); /* create is zero MMIO: no claim, no device byte */
 struct i9100_als_native *gone=n;
 assert(!i9100_als_native_destroy(&gone)&&!gone);
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_alloc_fail(void)
{
 struct i9100_peripheral_native *par;
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 for(unsigned f=1;f<=3;f++){
  setup();par=parent();
  unsigned live0=active_allocations;
  fail_alloc=allocations+f;struct i9100_als_native *n=0;
  int r=i9100_als_native_create(1,par,&c,&n);
  assert(r!=0||n);
  if(n){ /* success BOUND or cleanup-pending FAULTED publication */
   struct i9100_als_native_status st;assert(!i9100_als_native_status(n,&st));
   assert(r==0?st.state==I9100_ALSN_S_BOUND:st.state==I9100_ALSN_S_FAULTED);
   struct i9100_als_native *g=n;assert(!i9100_als_native_destroy(&g)&&!g);}
  assert(active_allocations==live0);
  assert(!i9100_peripheral_native_destroy(&par)); /* no dangling hold */
 }
}
static void t_hold_destroy(void)
{
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=mk(par,&c);
 assert(i9100_peripheral_native_destroy(&par)==I9100_GPIO_BUSY); /* live hold pins parent */
 struct i9100_als_native *g=n;assert(!i9100_als_native_destroy(&g)&&!g);
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_reserved_start(void)
{
 setup();i9100_peripheral_native *par=parent(); /* production masks: GPK2 0x7f */
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=mk(par,&c);
 int r=i9100_als_native_start(n,1);
 assert(r==I9100_ALSN_IO);
 struct i9100_als_native_status st;
 assert(!i9100_als_native_status(n,&st));
 assert(st.state==I9100_ALSN_S_FAULTED&&st.split.error==I9100_GPIO_RESERVED);
 assert(!st.poll.device_owner);           /* protocol owner never granted */
 assert(st.poll.host_state==I9100_ALS_POLL_HOST_UNKNOWN);
 assert(i9100_als_native_start(n,1)==I9100_ALSN_STATE); /* FAULTED no revive */
 assert(i9100_als_native_step(n)==I9100_ALSN_STATE);
 assert(!i9100_als_native_stop(n));       /* bounded close still completes */
 assert(!i9100_als_native_status(n,&st)&&st.state==I9100_ALSN_S_CLOSED);
 assert(i9100_als_native_start(n,1)==I9100_ALSN_STATE); /* CLOSED no revive */
 struct i9100_als_native *g=n;assert(!i9100_als_native_destroy(&g)&&!g);
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_synth_happy(void)
{
 setup();
 i9100_als_test_u1_banks[I9100_GPK2].reserved_mask=0; /* synthetic idle bank */
 i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 unsigned lb=alsn_lock_count;
 struct i9100_als_native *n=mk(par,&c);
 IOLock *a=wrapper_alock(lb);alsn.awatch=&a;
 alsn.active=1;alsn.slave=1;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPK3;alsn.scl_pin=2;
 alsn.data_ara=0x5a;alsn.data_lsb=0x34;alsn.data_msb=0x12;alsn.nack_address_at=~0U;
 assert(!i9100_als_native_start(n,1));
 assert(alsn.starts>=4&&alsn.stops>=3); /* ARA rounds + INIT + ALS_ON real bus */
 struct i9100_als_native_status st;assert(!i9100_als_native_status(n,&st));
 assert(st.state==I9100_ALSN_S_RUNNING&&st.poll.device_owner);
 /* every (wire-addr, payload) pair the device actually consumed:
  * INIT7<<1=0x22 then INIT_VALUE 0x20, ALS7<<1=0x20 then ALS_ON 0x00;
  * the window id is real per-byte evidence */
 unsigned init=0,on=0;
 for(unsigned i=0;i+1<alsn.received_count;i++){
  if(alsn.received[i]==0x22&&alsn.received[i+1]==0x20)init++;
  if(alsn.received[i]==0x20&&alsn.received[i+1]==0x00)on++;}
 assert(init==1&&on==1&&alsn.awin>=3);
 unsigned tx0=alsn.tx_count;
 assert(!i9100_als_native_step(n));     /* too early: PENDING mapped to no-op */
 struct i9100_cm3663_sample pre[4];uint32_t pgot=9;
 assert(!i9100_als_native_read(n,pre,4,&pgot)&&pgot==0);
 ns+=300000000U;assert(!i9100_als_native_step(n));
 assert(!i9100_als_native_status(n,&st)&&st.poll.queue_depth==1);
 assert(st.poll.device_sequence==1);
 /* LSB+MSB were delivered inside ONE A window (same awin on both tx) */
 assert(alsn.tx_count>=tx0+2&&alsn.tx_awin[alsn.tx_count-2]==alsn.tx_awin[alsn.tx_count-1]);
 ns+=200000000U;assert(!i9100_als_native_step(n));
 ns+=900000000U;assert(!i9100_als_native_step(n)); /* late: single catch-up */
 struct i9100_cm3663_sample out[4];uint32_t got=9;
 assert(!i9100_als_native_read(n,out,4,&got)&&got==3);
 assert(out[0].sequence==1&&out[0].raw16==0x1234&&out[0].status==I9100_CM3663_SAMPLE_VALID);
 assert(out[1].sequence==2&&out[2].sequence==3);
 for(unsigned i=0;i<20;i++){ns+=200000000U;assert(!i9100_als_native_step(n));}
 assert(!i9100_als_native_status(n,&st));
 assert(st.poll.queue_depth==16&&st.poll.enqueued>=20&&st.poll.dropped);
 assert(!i9100_als_native_stop(n));
 assert(!i9100_als_native_status(n,&st)&&st.state==I9100_ALSN_S_CLOSED);
 unsigned off=0,onb=0;for(unsigned i=0;i+1<alsn.received_count;i++){
  if(alsn.received[i]==0x20&&alsn.received[i+1]==0x01)off++;
  if(alsn.received[i]==0x20&&alsn.received[i+1]==0x00)onb++;}
 assert(off==1&&onb==1); /* exactly one real ALS_ON and one ALS_OFF write */
 struct i9100_als_native *g=n;assert(!i9100_als_native_destroy(&g)&&!g);
 disarm(); /* awatch points at the freed A lock - detach before any unlock */
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_partial_host(void)
{
 setup();
 i9100_als_test_u1_banks[I9100_GPK2].reserved_mask=0; /* SDA free */
 i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPL0,3); /* SCL=GPL0.3 reserved 0x08, higher bank */
 alsn.active=1;alsn.slave=1;alsn.nack_address_at=~0U;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPL0;alsn.scl_pin=3;
 struct i9100_als_native *n=mk(par,&c);
 int r=i9100_als_native_start(n,1);
 struct i9100_als_native_status st;assert(!i9100_als_native_status(n,&st));
 assert(r==I9100_ALSN_IO);
 assert(st.state==I9100_ALSN_S_FAULTED&&!st.poll.device_owner);
 /* the split self-cleans a partial claim, so the host sees no debt:
  * bridge back to BOUND, error still visible on both layers */
 assert(st.bus.state==I9100_CBUS_BOUND&&!st.bus.host_debt);
 assert(st.bus.last_error==I9100_GPIO_RESERVED&&st.split.error==I9100_GPIO_RESERVED);
 assert(st.split.state==I9100_I2C_SPLIT_OFF);
 struct i9100_als_native *g=n;assert(!i9100_als_native_destroy(&g)&&!g); /* settle path runs */
 disarm();
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_partial_debt(void)
{
 setup();
 i9100_als_test_u1_banks[I9100_GPK2].reserved_mask=0; /* SDA free */
 i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPL0,3); /* SCL reserved 0x08 */
 alsn.active=1;alsn.slave=1;alsn.nack_address_at=~0U;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPL0;alsn.scl_pin=3;
 alsn.broker=&par->gpio;alsn.kick_enabled_off=1; /* mid-acquire wedge */
 struct i9100_als_native *n=mk(par,&c);
 int r=i9100_als_native_start(n,1);
 assert(r==I9100_ALSN_IO);
 struct i9100_als_native_status st;assert(!i9100_als_native_status(n,&st));
 /* a partial claim whose self-clean release ALSO fails keeps real host
  * debt: the split stays PENDING with the SDA lease held and the
  * bridge pins ACQUIRE_DEBT instead of absorbing it silently */
 assert(st.state==I9100_ALSN_S_FAULTED&&!st.poll.device_owner);
 assert(st.bus.state==I9100_CBUS_ACQUIRE_DEBT&&st.bus.host_debt);
 assert(st.split.state==I9100_I2C_SPLIT_PENDING&&st.split.held==1);
 assert(st.bus.last_error==I9100_GPIO_DISABLED&&st.split.error==I9100_GPIO_DISABLED);
 assert(st.split.cleanup_error==I9100_GPIO_OWNER);
 /* first destroy while the broker is still wedged: the poll close
  * completes (S1), the bridge close cannot settle the held lease, and
  * every downstream stage is left in place for the retry */
 struct i9100_als_native *g=n;
 assert(i9100_als_native_destroy(&g)==I9100_ALSN_IO&&g==n);
 assert(!i9100_als_native_status(n,&st));
 assert(st.poll.state==I9100_ALS_POLL_S_CLOSED);  /* S1 really completed */
 assert(st.bus.state==I9100_CBUS_ACQUIRE_DEBT&&st.bus.host_debt);
 assert(st.cleanup_error==I9100_ALSN_IO);
 assert(n->hold_up&&n->lock_up&&n->bus_up&&n->split_up&&n->poll_up);
 assert(n->hold.owned&&par->children==1U);
 assert(i9100_peripheral_native_destroy(&par)==I9100_GPIO_BUSY);
 /* the retry once the broker works again: S1 is skipped (poll already
  * CLOSED), the held lease really releases, and the whole chain
  * unwinds to a clean free - a real staged retry success */
 par->gpio.enabled=1;
 g=n;assert(!i9100_als_native_destroy(&g)&&!g);
 assert(!par->children);
 disarm();
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_reentry(void)
{
 setup();i9100_als_test_u1_banks[I9100_GPK2].reserved_mask=0;
 i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=mk(par,&c);
 alsn.active=1;alsn.slave=1;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPK3;alsn.scl_pin=2;
 alsn.nack_address_at=~0U;alsn.reenter=n;
 assert(!i9100_als_native_start(n,1)); /* pump reenters inside start's own callbacks */
 ns+=300000000U;alsn.reenter=n;
 assert(!i9100_als_native_step(n));
 assert(!i9100_als_native_stop(n));
 struct i9100_als_native *g=n;assert(!i9100_als_native_destroy(&g)&&!g);
 disarm(); /* reenter points at the freed n */
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_irq_off(void)
{
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=mk(par,&c);
 struct i9100_als_native_status st;struct i9100_cm3663_sample smp;uint32_t got;
 interrupts=false;
 assert(i9100_als_native_start(n,1)==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_step(n)==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_read(n,&smp,1,&got)==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_status(n,&st)==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_stop(n)==I9100_ALSN_ARGUMENT);
 struct i9100_als_native *g=n;
 assert(i9100_als_native_destroy(&g)==I9100_ALSN_ARGUMENT&&g==n);
 struct i9100_als_native *n2=0;
 assert(i9100_als_native_create(1,par,&c,&n2)==I9100_ALSN_ARGUMENT&&!n2);
 interrupts=true;
 g=n;assert(!i9100_als_native_destroy(&g)&&!g);
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_alias(void)
{
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 i9100_peripheral_native *shadow=par; /* private c extent via same-TU shadow */
 unsigned a0=allocations;
 /* out published inside the parent context: refused at preflight,
  * before any hold or allocation can create debt */
 struct i9100_als_native **badout=(struct i9100_als_native **)&shadow->uart.owner;
 assert(*badout==0); /* owner pointer is NULL before any lease */
 assert(i9100_als_native_create(1,par,&c,badout)==I9100_ALSN_ARGUMENT&&!*badout);
 assert(shadow->children==0&&allocations==a0); /* zero hold, zero alloc */
 /* cfg inside the context: refused at preflight, schema never read */
 assert(i9100_als_native_create(1,par,(struct i9100_als_native_config *)&shadow->clocks,
  badout)==I9100_ALSN_ARGUMENT&&!*badout);
 assert(shadow->children==0);
 struct i9100_als_native *n=mk(par,&c);
 struct i9100_als_native_status *sa=(struct i9100_als_native_status *)&shadow->irqs;
 assert(i9100_als_native_status(n,sa)==I9100_ALSN_ARGUMENT);
 struct i9100_als_native_status st;assert(!i9100_als_native_status(n,&st));
 struct i9100_cm3663_sample *ra=(struct i9100_cm3663_sample *)&shadow->buses[0];
 uint32_t got=9;assert(i9100_als_native_read(n,ra,1,&got)==I9100_ALSN_ARGUMENT&&got==9);
 uint32_t *ga=(uint32_t *)&shadow->buses[1];
 assert(i9100_als_native_read(n,(struct i9100_cm3663_sample *)&st,1,ga)==I9100_ALSN_ARGUMENT&&got==9);
 struct i9100_als_native *g=n;assert(!i9100_als_native_destroy(&g)&&!g);
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_owner_gates(void)
{
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=mk(par,&c);
 struct i9100_als_native *g;
 /* every malformed owner is refused before *owner is dereferenced, any
  * callback runs, or the object/queue changes */
 assert(i9100_als_native_destroy(0)==I9100_ALSN_ARGUMENT);
 g=0;assert(i9100_als_native_destroy(&g)==I9100_ALSN_ARGUMENT);
 char slot[sizeof(void*)+8];memcpy(slot+1,&n,sizeof(n));
 assert(i9100_als_native_destroy((struct i9100_als_native **)(slot+1))==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_destroy((struct i9100_als_native **)(~(uintptr_t)0-sizeof(void*)+1U))==I9100_ALSN_ARGUMENT);
 /* owner inside the object itself: refused before the post-free write */
 assert(i9100_als_native_destroy((struct i9100_als_native **)&n->self)==I9100_ALSN_ARGUMENT);
 /* owner inside the exported parent domain: refused; both the parent
  * slot and n stay byte-identical */
 par->uart.owner=(struct i9100_native_transport_lease *)n;
 assert(i9100_als_native_destroy((struct i9100_als_native **)&par->uart.owner)==I9100_ALSN_ARGUMENT);
 assert((struct i9100_als_native *)par->uart.owner==n);
 par->uart.owner=0;
 /* owner straddling the object tail: a partial intersection rejects */
 assert(i9100_als_native_destroy((struct i9100_als_native **)((char *)n+sizeof(*n)-4U))==I9100_ALSN_ARGUMENT);
 /* n is untouched and still fully usable */
 struct i9100_als_native_status st;
 assert(!i9100_als_native_status(n,&st)&&st.state==I9100_ALSN_S_BOUND);
 g=n;assert(!i9100_als_native_destroy(&g)&&!g);
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_unwind(void)
{
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 /* rollback with cleanup succeeding: export denied only - the hold is
  * put back, n freed, *out untouched, zero children/debt */
 deny_export=1;deny_put=0;audit_debt=0;
 struct i9100_als_native *n=0;
 int e=inj_create(1,par,&c,&n);
 assert(e==I9100_ALSN_ARGUMENT&&!n&&!par->children&&!audit_debt);
 /* export denied AND hold_put denied: out eligibility was proven
  * pre-debt, so the cleanup-pending object is published FAULTED and
  * reachable instead of leaking the hold behind an unwritten out */
 deny_export=deny_put=1;
 e=inj_create(1,par,&c,&n);
 assert(e==I9100_ALSN_IO&&n&&n->state==I9100_ALSN_S_FAULTED);
 assert(par->children==1U&&n->hold_up&&!n->lock_up&&audit_debt==&n->hold);
 struct i9100_als_native_status st;
 assert(!inj_status(n,&st)&&st.state==I9100_ALSN_S_FAULTED);
 assert(st.cleanup_error==I9100_ALSN_IO&&st.hold_owned);
 /* staged retry: allow the put - the retry skips completed stages,
  * settles the real hold and frees cleanly through the API */
 deny_put=0;struct i9100_als_native *g=n;
 assert(!inj_destroy(&g)&&!g&&!par->children);
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_preview_alias(void)
{
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 /* a genuine export-failed + put-failed object: hold pinned, view all
  * zero, published FAULTED. The parent domain must STILL be enforced
  * from the live hold - a zeroed view is not "no parent". */
 deny_export=deny_put=1;audit_debt=0;struct i9100_als_native *n=0;
 int e=inj_create(1,par,&c,&n);
 assert(e==I9100_ALSN_IO&&n&&n->state==I9100_ALSN_S_FAULTED);
 assert(n->phase==I9100_ALSN_P_HOLD&&n->hold_up&&n->hold.owned);
 assert(!n->view.cookie_base&&!n->view.cookie_bytes&&par->children==1U);
 unsigned char snap[sizeof(*par)];memcpy(snap,par,sizeof(*par));
 /* status out inside the parent domain: refused, parent byte-exact */
 struct i9100_als_native_status *sa=(struct i9100_als_native_status *)&par->buses[0];
 assert(inj_status(n,sa)==I9100_ALSN_ARGUMENT);
 /* read out/received spans inside the parent domain: refused */
 struct i9100_cm3663_sample *ra=(struct i9100_cm3663_sample *)&par->buses[0];
 uint32_t got=9;
 assert(inj_read(n,ra,1,&got)==I9100_ALSN_ARGUMENT&&got==9);
 assert(inj_read(n,ra,0,(uint32_t *)&par->uart)==I9100_ALSN_ARGUMENT&&got==9);
 assert(!memcmp(snap,par,sizeof(*par))); /* status/read never reached parent */
 /* destroy owner inside the parent domain: refused, slot untouched.
  * (the slot write below is ours - re-snapshot after it so the
  * byte-exact claim covers every rejected call) */
 struct i9100_als_native **slot=(struct i9100_als_native **)&par->uart.owner;
 *slot=n;memcpy(snap,par,sizeof(*par));
 assert(inj_destroy(slot)==I9100_ALSN_ARGUMENT&&*slot==n);
 /* owner partially straddling the parent tail also rejects */
 assert(inj_destroy((struct i9100_als_native **)((char *)par+sizeof(*par)-2U))==I9100_ALSN_ARGUMENT);
 /* a wrapping owner slot never reaches *owner */
 assert(inj_destroy((struct i9100_als_native **)(~(uintptr_t)0-2U))==I9100_ALSN_ARGUMENT);
 assert(!memcmp(snap,par,sizeof(*par))&&par->children==1U); /* all parent bytes intact */
 *slot=0;
 /* pre-VIEW fault objects do not revive through start/step */
 assert(inj_start(n,1)==I9100_ALSN_STATE);
 assert(inj_step(n)==I9100_ALSN_STATE);
 /* independent status on a legal out stays fully readable */
 struct i9100_als_native_status st;
 assert(!inj_status(n,&st)&&st.state==I9100_ALSN_S_FAULTED&&st.hold_owned);
 assert(st.phase==I9100_ALSN_P_HOLD&&st.cleanup_error==I9100_ALSN_IO);
 /* the retained put debt is real: a second deny-kept destroy retry is
  * still refused softly, then the debt settles through the same API */
 struct i9100_als_native *g=n;
 assert(inj_destroy(&g)==I9100_ALSN_IO&&g==n&&n->hold_up);
 deny_put=0;
 g=n;assert(!inj_destroy(&g)&&!g&&!par->children);
 *slot=0;
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_clock_fault(void)
{
 setup();i9100_als_test_u1_banks[I9100_GPK2].reserved_mask=0;
 i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=mk(par,&c);
 alsn.active=1;alsn.slave=1;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPK3;alsn.scl_pin=2;
 alsn.nack_address_at=~0U;
 assert(!i9100_als_native_start(n,1));
 /* a monotonicity break inside the window: the deadline gate still
  * passes on the first read, then every now() goes backward ->
  * mid-transfer strict t1>t0 clock fault (bounded loop, real path) */
 ns+=600000000U;backward_clock=1;
 struct i9100_als_native_status st;
 for(unsigned i=0;i<5;i++){i9100_als_native_step(n);i9100_als_native_status(n,&st);if(st.state==I9100_ALSN_S_FAULTED)break;}
 assert(st.state==I9100_ALSN_S_FAULTED);backward_clock=0;
 /* the clock fault stranded the device owner: destroy must keep the
  * debt AND every downstream prerequisite - the poll-close failure
  * stops the chain so the parent hold and A lock stay in place for a
  * retry instead of being freed beneath a live protocol debt */
 struct i9100_als_native *g=n;
 assert(i9100_als_native_destroy(&g)==I9100_ALSN_IO&&g==n);
 assert(!i9100_als_native_status(n,&st));
 assert(st.bus.state==I9100_CBUS_PENDING&&st.poll.device_last_error);
 assert(st.cleanup_error==I9100_ALSN_IO);
 assert(n->poll_up&&n->bus_up&&n->split_up&&n->hold_up&&n->lock_up);
 assert(n->hold.owned&&n->a_lock&&par->children==1U);
 assert(i9100_peripheral_native_destroy(&par)==I9100_GPIO_BUSY); /* live hold pins parent */
 /* a mid-transfer clock fault is terminal this stage: the retry still
  * cannot settle the debt and still keeps everything */
 g=n;assert(i9100_als_native_destroy(&g)!=0&&g==n);
 assert(par->children==1U&&n->hold_up&&n->lock_up);
 /* TEST-CLEANUP: the harness settles the retained hold/lock/object
  * explicitly (the API itself never force-frees a debtor) */
 harness_release(g);disarm();
 assert(!i9100_peripheral_native_destroy(&par));
 /* stall: A window contended by the real serial lock -> bounded STALL */
 setup();i9100_als_test_u1_banks[I9100_GPK2].reserved_mask=0;
 par=parent();mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 unsigned lb=alsn_lock_count;n=mk(par,&c);
 IOLock *a=wrapper_alock(lb);alsn.awatch=&a;
 alsn.slave=1;alsn.active=1;alsn.nack_address_at=~0U;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPK3;alsn.scl_pin=2;
 assert(!i9100_als_native_start(n,1));
 ns+=300000000U;
 assert(IOLockTryLock(a)); /* foreign holder occupies the real A window */
 for(unsigned i=0;i<7;i++)assert(i9100_als_native_step(n)==I9100_ALSN_BUSY);
 assert(i9100_als_native_step(n)==I9100_ALSN_IO); /* STALL -> IO domain, terminal */
 assert(!i9100_als_native_status(n,&st)&&st.state==I9100_ALSN_S_FAULTED&&st.poll.stalled);
 IOLockUnlock(a);
 int r=i9100_als_native_stop(n);assert(r==0||r==I9100_ALSN_IO); /* one real close attempt */
 g=n;r=i9100_als_native_destroy(&g);
 if(r){ /* a retained terminal debt: harness settles it explicitly */
  assert(g==n&&n->hold_up&&n->lock_up&&par->children==1U);
  harness_release(g);
 }
 disarm(); /* awatch points at the freed A lock either way */
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_teardown(void)
{
 setup();i9100_als_test_u1_banks[I9100_GPK2].reserved_mask=0;
 i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=mk(par,&c);
 alsn.active=1;alsn.slave=1;
 alsn.sda_bank=I9100_GPK2;alsn.sda_pin=2;alsn.scl_bank=I9100_GPK3;alsn.scl_pin=2;
 alsn.nack_address_at=~0U;
 assert(!i9100_als_native_start(n,1));
 ns+=300000000U;assert(!i9100_als_native_step(n));
 /* B window contention during destroy: the failed stage STOPS the
  * chain - hold, A lock and every downstream object stay for retry */
 assert(IOLockTryLock(par->gpio_lock));
 struct i9100_als_native *g=n;
 int r=i9100_als_native_destroy(&g);
 assert(r!=0&&g==n); /* owner and debt preserved, never force-freed */
 struct i9100_als_native_status st;
 assert(!i9100_als_native_status(n,&st)&&st.cleanup_error!=0);
 assert(n->poll_up&&n->bus_up&&n->split_up&&n->hold_up&&n->lock_up);
 assert(par->children==1U);
 IOLockUnlock(par->gpio_lock);
 /* a mid-transfer B-lock failure is terminal this stage: the OFF write
  * faulted the split and left the bridge PENDING, so a retry still
  * cannot close - the debt and the object are kept, never force-freed */
 r=i9100_als_native_destroy(&g);
 assert(r!=0&&g==n);
 assert(!i9100_als_native_status(n,&st));
 assert(st.bus.state==I9100_CBUS_PENDING&&st.poll.device_owner);
 assert(par->children==1U&&n->hold_up&&n->lock_up);
 /* the read queue is kept through every stopped teardown stage:
  * drain still returns the queued evidence, not a dead-stage ARG */
 {struct i9100_cm3663_sample q[4];uint32_t got=9;
  assert(!i9100_als_native_read(n,q,4,&got)&&got==1&&q[0].sequence==1);}
 unsigned off=0;for(unsigned i=0;i+1<alsn.received_count;i++)if(alsn.received[i]==0x20&&alsn.received[i+1]==0x01)off++;
 assert(off==0); /* no OFF write ever reached the wire under contention */
 struct i9100_als_native *z=0;
 assert(i9100_als_native_destroy(&z)==I9100_ALSN_ARGUMENT); /* NULL *owner rule */
 assert(i9100_peripheral_native_destroy(&par)==I9100_GPIO_BUSY);
 /* TEST-CLEANUP: harness settles the retained hold/lock/object */
 harness_release(g);disarm();
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_error_domain(void)
{
 /* the state enum and the error enum are disjoint; errors stay
  * negative and CLOSED maps to the error -584, never the state 4 */
 static_assert(I9100_ALSN_ARGUMENT<0&&I9100_ALSN_BUSY<0&&I9100_ALSN_STATE<0&&
  I9100_ALSN_IO<0&&I9100_ALSN_CLOSED<0&&I9100_ALSN_DISABLED<0&&
  I9100_ALSN_EXHAUSTED<0,"error domain must stay negative");
 assert(I9100_ALSN_CLOSED==-584&&I9100_ALSN_S_CLOSED==4);
 assert(map_error(I9100_ALS_POLL_CLOSED)==I9100_ALSN_CLOSED);
 assert(map_error(I9100_ALS_POLL_ARGUMENT)==I9100_ALSN_ARGUMENT);
 assert(map_error(I9100_ALS_POLL_BUSY)==I9100_ALSN_BUSY);
 assert(map_error(I9100_ALS_POLL_STATE)==I9100_ALSN_STATE);
 assert(map_error(I9100_ALS_POLL_DISABLED)==I9100_ALSN_DISABLED);
 assert(map_error(I9100_ALS_POLL_IO)==I9100_ALSN_IO);
 assert(map_error(I9100_GPIO_EXHAUSTED)==I9100_ALSN_EXHAUSTED);
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=mk(par,&c);
 struct i9100_cm3663_sample smp;uint32_t got=9;
 /* read capacity is bounded BEFORE it can multiply */
 assert(i9100_als_native_read(n,&smp,I9100_ALS_POLL_CAPACITY+1,&got)==I9100_ALSN_ARGUMENT&&got==9);
 assert(i9100_als_native_read(n,&smp,0xffffffffU,&got)==I9100_ALSN_ARGUMENT);
 assert(i9100_als_native_read(n,0,4,&got)==I9100_ALSN_ARGUMENT);      /* !out&&capacity */
 assert(i9100_als_native_read(n,&smp,1,0)==I9100_ALSN_ARGUMENT);      /* !received */
 /* capacity 0 + NULL out is the poll contract's legal drain-nothing */
 got=9;assert(!i9100_als_native_read(n,0,0,&got)&&got==0);
 /* out/received intersection is refused before any callback */
 uint32_t buf[8];got=9;
 assert(i9100_als_native_read(n,(struct i9100_cm3663_sample *)buf,1,(uint32_t *)buf)==I9100_ALSN_ARGUMENT);
 /* a queue still drains after stop - retired read stays honest */
 assert(!i9100_als_native_stop(n));
 got=9;assert(!i9100_als_native_read(n,&smp,1,&got)&&got==0);
 /* real parent-children saturation: hold_get refuses EXHAUSTED, the
  * domain stays -586 and the failed create keeps zero debt behind */
 uint32_t kept=par->children;par->children=0xffffffffU;
 unsigned live0=active_allocations;struct i9100_als_native *n2=0;
 assert(i9100_als_native_create(1,par,&c,&n2)==I9100_ALSN_EXHAUSTED&&!n2);
 assert(active_allocations==live0&&par->children==0xffffffffU);
 par->children=kept;
 struct i9100_als_native *g=n;assert(!i9100_als_native_destroy(&g)&&!g);
 assert(!i9100_peripheral_native_destroy(&par));
}
static void t_stop_bound(void)
{
 setup();i9100_peripheral_native *par=parent();
 struct i9100_als_native_config c;mkcfg(&c,I9100_GPK2,2,I9100_GPK3,2);
 struct i9100_als_native *n=mk(par,&c);
 assert(!i9100_als_native_stop(n)); /* BOUND stop: real close, zero GPIO */
 struct i9100_als_native_status st;assert(!i9100_als_native_status(n,&st));
 assert(st.state==I9100_ALSN_S_CLOSED&&!st.poll.sched_on);
 assert(!i9100_als_native_stop(n)); /* idempotent CLOSED */
 struct i9100_als_native *g=n;assert(!i9100_als_native_destroy(&g)&&!g);
 assert(!i9100_peripheral_native_destroy(&par));
}
int main()
{
 t_create0();puts("PASS CREATE0");
 t_create_contract();puts("PASS CREATE_CONTRACT");
 t_bound_zero_io();puts("PASS BOUND_ZERO_IO");
 t_alloc_fail();puts("PASS ALLOC_DENY");
 t_hold_destroy();puts("PASS HOLD_DESTROY");
 t_reserved_start();puts("PASS RESERVED_START");
 t_synth_happy();puts("PASS SYNTH_HAPPY");
 t_partial_host();puts("PASS PARTIAL_HOST");
 t_partial_debt();puts("PASS PARTIAL_DEBT");
 t_reentry();puts("PASS REENTRY");
 t_irq_off();puts("PASS IRQ_OFF");
 t_alias();puts("PASS ALIAS");
 t_owner_gates();puts("PASS OWNER_GATES");
 t_unwind();puts("PASS UNWIND");
 t_preview_alias();puts("PASS PREVIEW_ALIAS");
 t_clock_fault();puts("PASS CLOCK_FAULT");
 t_teardown();puts("PASS TEARDOWN");
 t_error_domain();puts("PASS ERROR_DOMAIN");
 t_stop_bound();puts("PASS STOP_BOUND");
 puts("i9100_als_native_test OK");return 0;
}
