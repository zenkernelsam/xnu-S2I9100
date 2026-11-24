/* SPDX-License-Identifier: BSD-2-Clause */
/* Test-only host model for i9100_als_native: a copy of the native
 * parent facade (i9100_native_parent_model.h, SHA-protected original
 * untouched) extended with a REAL electrical I2C slave on the GPIO
 * memory map and a runtime-mutable copy of the production bank table.
 *
 * Electrical observation: OSSynchronizeIO() runs at every real MMIO
 * read/write edge inside the compiled native implementation - the pump
 * diffs the computed open-drain line levels on the configured SDA/SCL
 * pins at each call, so START/STOP/ACK/data edges are all observed at
 * their actual write points, never approximated by a delay sampler.
 * Open-drain readback is modelled by driving the resolved line level
 * into the DAT bit of pins configured as inputs; output latches are
 * left alone so the broker's readback verification stays honest.
 *
 * Synthetic-bank injection: the production i9100_u1_banks stays 0x7f
 * on GPK2 etc. The macro redirect below feeds the compiled
 * implementation a test-TU copy, i9100_als_test_u1_banks, which the
 * test memcpy()s from the real board object and may only RELAX for a
 * synthetic idle bank scenario - a test license, never a production
 * permission. The reserved-start group keeps the copied production
 * masks and asserts the real -204 path. */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <map>
#include <vector>
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_peripheral_native.h"
/* Mutable test copy of the production bank table; redirected only for
 * the implementation include below, then the macro is removed so the
 * real board symbol still resolves in this TU. */
static struct i9100_gpio_bank_config i9100_als_test_u1_banks[I9100_BANK_COUNT];
#define i9100_u1_banks i9100_als_test_u1_banks
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_peripheral_native.cpp"
#undef i9100_u1_banks
static std::map<uint32_t,std::vector<uint32_t> > memory;
static unsigned allocations,active_allocations,fail_alloc,barriers,drop_sdio_release;
static unsigned drop_i2c_release,i2c_gate_seen;
static uint64_t ns;
static bool interrupts=true,sdio_gate_seen,freeze_model_time,backward_clock;
static IOLock *alsn_lock_log[64];static unsigned alsn_lock_count;
static bool allocate(){allocations++;if(allocations==fail_alloc)return false;active_allocations++;return true;}
void *IOMalloc(size_t n){return allocate()?calloc(1,n):0;}
void IOFree(void *p,size_t){if(p){assert(active_allocations);active_allocations--;free(p);}}
IOLock *IOLockAlloc(){if(!allocate())return 0;IOLock *p=new IOLock{false};assert(alsn_lock_count<64);alsn_lock_log[alsn_lock_count++]=p;return p;}
void IOLockFree(IOLock *p){if(p){assert(!p->held&&active_allocations);active_allocations--;delete p;}}
static void alsn_pump(void);
bool IOLockTryLock(IOLock *p){assert(p);if(p->held)return false;p->held=true;return true;}
/* pump on unlock too: without an MMIO edge between release and the next
 * acquire the A-window watcher would never sample held=0 and could not
 * count the next window */
void IOLockUnlock(IOLock *p){assert(p&&p->held);p->held=false;alsn_pump();}
IOSimpleLock *IOSimpleLockAlloc(){return allocate()?new IOSimpleLock{false}:0;}
void IOSimpleLockFree(IOSimpleLock *p){if(p){assert(!p->held&&active_allocations);active_allocations--;delete p;}}
IOInterruptState IOSimpleLockLockDisableInterrupt(IOSimpleLock *p){assert(p&&!p->held);p->held=true;unsigned saved=interrupts;interrupts=false;return saved;}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *p,IOInterruptState saved){assert(p&&p->held);p->held=false;interrupts=saved;}
extern "C" int ml_get_interrupts_enabled(){return interrupts;}
extern "C" int ml_set_interrupts_enabled(int value){int saved=interrupts;interrupts=value!=0;return saved;}
extern "C" uint64_t mach_absolute_time(){if(backward_clock)ns-=1000U;return ns;}
extern "C" void absolutetime_to_nanoseconds(uint64_t value,uint64_t *out){*out=value;}
void (*i9100_iodelay_pump)(unsigned)=0;
void IODelay(unsigned us){if(!freeze_model_time)ns+=(uint64_t)us*1000U;if(i9100_iodelay_pump)i9100_iodelay_pump(us);}
/* Multi-address bare-byte open-drain slave: 0x0c ARA / 0x11 INIT+LSB /
 * 0x10 ALS+MSB, the same wire protocol the CM3663 core speaks. All
 * fault knobs act at the electrical level: a sticky write is a lost
 * register store, force_bus holds SDA low, force_clock holds SCL low;
 * nothing stubs a transfer result. */
enum {ALSN_IDLE,ALSN_RX,ALSN_ACK,ALSN_TX,ALSN_MASTER_ACK,ALSN_WAIT_STOP};
struct alsn_elec {
 unsigned active,slave,out_low,ack_low,ack_seen,master_ack,starts,stops;
 unsigned received[1024],received_count,awin,awin_at[1024],awin_prev;
 unsigned read_acks[256],read_ack_count,tx_awin[256],tx_count;
 unsigned force_bus,force_clock,sticky_als,arbitrate,nack_data_count,recovery_rises;
 unsigned address_phase,read_mode,cur_addr,address_count,nack_address_at,nack_address_until;
 unsigned state,bits,byte,tx;
 unsigned sda_bank,sda_pin,scl_bank,scl_pin;
 unsigned last_scl,last_sda;
 uint32_t shadow[8]; /* CON/DAT/PUD/DRV shadow of the two watched banks */
 unsigned shadow_nb;
 uint32_t last_dat[2];       /* last seen DAT word per watched pin */
 unsigned pending[2],pending_v[2]; /* deferred output latch per watched pin */
 uint8_t data_ara,data_lsb,data_msb;
 IOLock **awatch;                 /* real A-window lock pointer slot */
 struct i9100_als_native *reenter;
 struct i9100_gpio_broker *broker;/* test-set: the live parent broker */
 unsigned kick_enabled_off;       /* one-shot: next pump edge disables it */
};
static struct alsn_elec alsn;
static uint32_t *alsn_bank(unsigned bank)
{
 if(bank>=I9100_BANK_COUNT)return 0;
 const struct i9100_gpio_bank_config *c=&i9100_als_test_u1_banks[bank];
 uint32_t phys=i9100_gpio_physical[c->region];
 if(!memory.count(phys))return 0;
 std::vector<uint32_t> &v=memory[phys];
 if(c->offset+16U>v.size()*4U)return 0;
 return &v[c->offset/4U];
}
static unsigned alsn_host(unsigned bank,unsigned pin)
{uint32_t *r=alsn_bank(bank);if(!r)return 1;unsigned c=(r[0]>>(pin*4))&15U;return c!=1||!!(r[1]&(1U<<pin));}
static unsigned alsn_scl(){return alsn_host(alsn.scl_bank,alsn.scl_pin)&&!alsn.force_clock;}
static unsigned alsn_sda(){return alsn_host(alsn.sda_bank,alsn.sda_pin)&&!alsn.out_low&&!alsn.force_bus;}
static void alsn_tx_bit(){alsn.out_low=!((alsn.tx>>(7U-alsn.bits))&1U);}
static uint8_t alsn_data(){return alsn.cur_addr==0x0c?alsn.data_ara:alsn.cur_addr==0x11?alsn.data_lsb:alsn.data_msb;}
static void alsn_rise()
{
 if(alsn.force_bus&&++alsn.recovery_rises>=9)alsn.force_bus=0;
 if(!alsn.slave)return;
 if(alsn.state==ALSN_RX){
  if(alsn.arbitrate&&alsn_host(alsn.sda_bank,alsn.sda_pin)){alsn.out_low=1;alsn.state=ALSN_WAIT_STOP;return;}
  alsn.byte=(alsn.byte<<1)|alsn_sda();alsn.bits++;
 }else if(alsn.state==ALSN_ACK)alsn.ack_seen=1;
 else if(alsn.state==ALSN_TX)alsn.bits++;
 else if(alsn.state==ALSN_MASTER_ACK){alsn.master_ack=!alsn_host(alsn.sda_bank,alsn.sda_pin);
  assert(alsn.read_ack_count<256);alsn.read_acks[alsn.read_ack_count++]=alsn.master_ack;}
}
static void alsn_fall()
{
 if(!alsn.slave)return;
 if(alsn.state==ALSN_RX&&alsn.bits==8){
  assert(alsn.received_count<1024);
  alsn.received[alsn.received_count]=alsn.byte;
  alsn.awin_at[alsn.received_count]=alsn.awin;alsn.received_count++;
  if(alsn.address_phase){alsn.read_mode=alsn.byte&1U;alsn.cur_addr=alsn.byte>>1;
   alsn.ack_low=(alsn.cur_addr==0x0c||alsn.cur_addr==0x11||alsn.cur_addr==0x10)&&
    alsn.nack_address_at!=alsn.address_count&&
    !(alsn.nack_address_until&&alsn.address_count<=alsn.nack_address_until);
   alsn.address_count++;}
  else{alsn.ack_low=!alsn.nack_data_count;if(alsn.nack_data_count)alsn.nack_data_count--;}
  alsn.out_low=alsn.ack_low;alsn.state=ALSN_ACK;alsn.ack_seen=0;
 }else if(alsn.state==ALSN_ACK&&alsn.ack_seen){
  alsn.out_low=0;alsn.bits=alsn.byte=0;
  if(!alsn.ack_low){alsn.state=ALSN_WAIT_STOP;return;}
  if(alsn.address_phase&&alsn.read_mode){alsn.state=ALSN_TX;alsn.tx=alsn_data();alsn_tx_bit();}
  else alsn.state=ALSN_RX;
  alsn.address_phase=0;
 }else if(alsn.state==ALSN_TX){
  if(alsn.bits==8){alsn.state=ALSN_MASTER_ACK;alsn.out_low=0;
   assert(alsn.tx_count<256);alsn.tx_awin[alsn.tx_count++]=alsn.awin;}
  else alsn_tx_bit();
 }else if(alsn.state==ALSN_MASTER_ACK){alsn.state=ALSN_WAIT_STOP;alsn.out_low=0;}
}
static void alsn_pump()
{
 if(alsn.kick_enabled_off&&alsn.broker){
  /* one-shot mid-acquire wedge: the broker's enabled flag flips during
   * a later claim's MMIO window, so a following claim/cleanup release
   * meets a genuinely disabled broker (partial-claim debt injection) */
  alsn.kick_enabled_off=0;alsn.broker->enabled=0;
 }
 if(!alsn.active)return;
 if(alsn.awatch&&*alsn.awatch){
  unsigned held=(*alsn.awatch)->held?1U:0U;
  if(held&&!alsn.awin_prev)alsn.awin++;
  alsn.awin_prev=held;
 }
 uint32_t *banks[2]={alsn_bank(alsn.sda_bank),alsn_bank(alsn.scl_bank)};
 if(alsn.sda_bank==alsn.scl_bank)banks[1]=0;
 unsigned nb=banks[1]?2:1;
 if(alsn.sticky_als&&alsn.shadow_nb){
  /* a register store that never landed: restore the shadow */
  for(unsigned b=0;b<nb;b++)if(banks[b])for(unsigned k=0;k<4;k++)banks[b][k]=alsn.shadow[b*4+k];
 }else{
  for(unsigned b=0;b<nb;b++)if(banks[b])for(unsigned k=0;k<4;k++)alsn.shadow[b*4+k]=banks[b][k];
  alsn.shadow_nb=nb;
 }
 unsigned scl=alsn_scl(),sda=alsn_sda();
 if(alsn.last_scl&&scl&&alsn.last_sda&&!sda){alsn.starts++;alsn.state=ALSN_RX;alsn.address_phase=1;alsn.bits=alsn.byte=0;alsn.out_low=0;}
 else if(alsn.last_scl&&scl&&!alsn.last_sda&&sda){alsn.stops++;alsn.state=ALSN_IDLE;alsn.out_low=0;}
 else if(!alsn.last_scl&&scl)alsn_rise();
 else if(alsn.last_scl&&!scl)alsn_fall();
 alsn.last_scl=scl;alsn.last_sda=sda;
 /* open-drain readback with a deferred output latch: a DAT write that
  * lands while the pin is still an input (the driver's DAT-then-CON
  * sequence) is remembered and applied once CON selects output, so the
  * broker's readback verification sees the real latch; while input, the
  * DAT bit mirrors the resolved line level. */
 scl=alsn_scl();sda=alsn_sda();
 for(unsigned u=0;u<nb;u++){
  uint32_t *r=banks[u];if(!r)continue;
  uint32_t cur=r[1];unsigned master_wrote=cur!=alsn.last_dat[u];
  for(unsigned s=0;s<2;s++){
   /* pin s lives on bank slot s, or slot 0 when both share one bank */
   if((banks[1]?s:0)!=u)continue;
   unsigned p=s?alsn.scl_pin:alsn.sda_pin,line=s?scl:sda;
   if(master_wrote){alsn.pending[s]=(cur>>p)&1U;alsn.pending_v[s]=1;}
   if(((r[0]>>(p*4))&15U)==1U){
    if(alsn.pending_v[s]){r[1]=(r[1]&~(1U<<p))|(alsn.pending[s]<<p);alsn.pending_v[s]=0;}
   }else r[1]=(r[1]&~(1U<<p))|(line<<p);
  }
  alsn.last_dat[u]=r[1];
 }
 if(alsn.reenter){
  /* reentry inside a real callback chain: every public entry deflects */
  struct i9100_als_native *r=alsn.reenter;
  struct i9100_cm3663_sample smp;uint32_t got=9;
  struct i9100_als_native_status st;i9100_als_native *own=r;
  assert(i9100_als_native_start(r,1)==I9100_ALSN_BUSY);
  assert(i9100_als_native_step(r)==I9100_ALSN_BUSY);
  assert(i9100_als_native_read(r,&smp,1,&got)==I9100_ALSN_BUSY&&got==9);
  assert(i9100_als_native_status(r,&st)==I9100_ALSN_BUSY);
  assert(i9100_als_native_stop(r)==I9100_ALSN_BUSY);
  assert(i9100_als_native_destroy(&own)==I9100_ALSN_BUSY&&own==r);
  alsn.reenter=0;
 }
}
void OSSynchronizeIO()
{
 barriers++;
 if(memory.count(0x12540000U)){uint8_t *sd=(uint8_t *)memory[0x12540000U].data();sd[47]=0;}
 if(memory.count(0x10030000U)){
  uint32_t *cmu=memory[0x10030000U].data();
  if(cmu[0xc940/4]&(1U<<8))sdio_gate_seen=true;
  if(drop_sdio_release&&sdio_gate_seen&&!(cmu[0xc940/4]&(1U<<8)))cmu[0xc940/4]|=1U<<8;
  i2c_gate_seen|=cmu[0xc950/4]&((1U<<7)|(1U<<12)|(1U<<13));
  cmu[0xc950/4]|=drop_i2c_release&i2c_gate_seen;
 }
 alsn_pump();
}
IOMemoryDescriptor *IOMemoryDescriptor::withPhysicalAddress(uint32_t physical,size_t n,unsigned)
{
 if(!allocate())return 0;
 IOMemoryDescriptor *p=new IOMemoryDescriptor;p->physical=physical;p->bytes=n;
 if(!memory.count(physical))memory[physical].resize(n/4U);
 assert(memory[physical].size()*4U>=n);return p;
}
IOMemoryMap *IOMemoryDescriptor::map(unsigned)
{if(!allocate())return 0;IOMemoryMap *p=new IOMemoryMap;p->address=(uintptr_t)memory[physical].data();return p;}
uintptr_t IOMemoryMap::getAddress(){return address;}
void IOMemoryMap::release(){assert(active_allocations);active_allocations--;delete this;}
void IOMemoryDescriptor::release(){assert(active_allocations);active_allocations--;delete this;}
static void setup()
{
 assert(!active_allocations);memory.clear();allocations=fail_alloc=barriers=drop_sdio_release=0;drop_i2c_release=i2c_gate_seen=0;sdio_gate_seen=freeze_model_time=backward_clock=false;ns=0;interrupts=true;i9100_iodelay_pump=0;
 memory[0x13800000U].resize(1024);memory[0x13800000U][16/4]=4U;memory[0x13800000U][56/4]=15U;
 memset(&alsn,0,sizeof(alsn));alsn_lock_count=0;memset(alsn_lock_log,0,sizeof(alsn_lock_log));
 memcpy(i9100_als_test_u1_banks,i9100_u1_banks,sizeof(i9100_als_test_u1_banks));
}
static i9100_peripheral_native *parent()
{i9100_peripheral_native *c=0;assert(!i9100_peripheral_native_create(1,&c)&&c);return c;}
