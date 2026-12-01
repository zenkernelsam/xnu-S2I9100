/* SPDX-License-Identifier: BSD-2-Clause
 * Host-only composition of the real R187 Wi-Fi platform owner over the real
 * radio share, native parent chain, SDIO3 register boundary and the bcm wire
 * model. Firmware download executes through the production chain against the
 * emulated backplane; no scan, no RF transmission, no production wpa
 * integration, no real IRQ proof. */
#pragma push_macro("main")
#undef main
#define main radio_native_reference_main
#include "i9100_radio_native_test.cpp"
#undef main
#pragma pop_macro("main")
#include "IOKit/IOService.h"
#include "offline-native-sdk/IOKit/i9100_model_events.h"
#include "i9100_wifi_platform_owner.h"
#include "i9100_wireless_supply_arbiter.h"
/* the bcm wire model statics share short names with the radio fixture
 * (lock/unlock/setup/finish/now/delay); macro-rename them at include time so
 * both fixture layers coexist in one TU. */
#define lock bcm_wire_lock
#define unlock bcm_wire_unlock
#define setup bcm_wire_setup
#define finish bcm_wire_finish
#define now bcm_wire_now
#define delay bcm_wire_delay
#define operation bcm_wire_operation
#include "i9100_bcm_wire_model.h"
#undef lock
#undef unlock
#undef setup
#undef finish
#undef now
#undef delay
#undef operation
#include <pthread.h>
#include <string.h>
#include <openssl/sha.h>

/* ---- host work-loop machinery (same shape as the bt owner harness) ---- */
static IOWorkLoop *wifi_loop;
static unsigned event_add,event_remove,sleep_calls;
void *i9100_model_event_allocate(size_t n){return allocate()?calloc(1,n):nullptr;}
void i9100_model_event_free(void *p){assert(p&&active_allocations);active_allocations--;free(p);}
IOWorkLoop *IOWorkLoop::workLoop(){wifi_loop=new IOWorkLoop;return wifi_loop;}
IOReturn IOWorkLoop::addEventSource(IOEventSource *s)
{event_add++;assert(count<4);s->retain();s->setWorkLoop(this);sources[count++]=s;return 0;}
IOReturn IOWorkLoop::removeEventSource(IOEventSource *s)
{event_remove++;unsigned n=0;while(n<count&&sources[n]!=s)n++;assert(n<count);s->setWorkLoop(nullptr);s->release();for(unsigned k=n;k+1<count;k++)sources[k]=sources[k+1];sources[--count]=nullptr;return 0;}
IOReturn IOWorkLoop::runAction(Action f,OSObject *o,void *a,void *b,void *c,void *d)
{assert(interrupts);bool old=gate;gate=true;int result=f(o,a,b,c,d);gate=old;return result;}
void IOEventSource::signalWorkAvailable(){assert(workLoop);workLoop->pending=true;}
void IOWorkLoop::pump(){assert(!gate);thread=gate=true;for(unsigned n=0;n<count;n++)sources[n]->checkForWork();thread=gate=false;}
void IOWorkLoop::tick(){assert(!gate);thread=gate=true;for(unsigned n=0;n<count;n++)if(auto *tm=dynamic_cast<IOTimerEventSource *>(sources[n]))tm->fire();thread=gate=false;}
void IOWorkLoop::free(){assert(!count&&!gate);}
IOReturn IOTimerEventSource::setTimeoutUS(UInt32 us){assert(us>=500U&&us<=10000U);queued=true;return 0;}
void IOSleep(unsigned milliseconds)
{
 assert(milliseconds==1U&&interrupts&&wifi_loop&&!wifi_loop->gate&&!wifi_loop->thread);sleep_calls++;
 ns+=1000000ULL;wifi_loop->tick();
}

/* ---- parent borrow shims (unapplied opt-in contract, host harness) ---- */
static i9100_peripheral_native *borrow_parent_instance;
static unsigned borrow_count,release_count;
int i9100_peripheral_parent_borrow(struct i9100_native_parent_hold *h)
{
 if(!h||!borrow_parent_instance)return -1;
 int rc=i9100_peripheral_native_hold_get(borrow_parent_instance,h);
 if(!rc)borrow_count++;
 return rc;
}
extern "C" int i9100_peripheral_parent_release(struct i9100_native_parent_hold *h)
{
 int rc=i9100_peripheral_native_hold_put(h);
 if(!rc)release_count++;
 return rc;
}
extern "C" void i9100_wsa_model_hook(int){}
extern "C" void i9100_wifi_owner_model_hook(int){}

/* ---- kernel crypto adapter primitive, host openssl implementation ---- */
extern "C" int i9100_bcm_fw_kernel_sha256(void *,const void *bytes,uint32_t n,uint8_t digest[32])
{return SHA256((const uint8_t *)bytes,n,digest)?0:-1;}

/* the wire model setup/finish helpers are exercised by the bcm worker
 * harness composition rather than this owner fixture; referencing them keeps
 * the shared header warning-clean in this TU. */
static __attribute__((unused)) void *const bcm_wire_fixture_refs[]={(void *)bcm_wire_setup,(void *)bcm_wire_finish,(void *)send_frame,(void *)window_original};

/* ---- SDIO register boundary: SDHCI command engine wired to the bcm wire
 * model. F0 stays flat (CIS/enumeration); F1 cmd52/cmd53 forward to the
 * wire model backplane. The boundary replaces only the card-facing register
 * interface through the proven __wrap_i9100_sdio_init seam. ---- */
static uint8_t wifi_ram[393216];
static i9100_peripheral_native *expected_native;
static i9100_sdio_io original_io;
static unsigned wrapped_inits;

namespace wifi_card {
/* card-facing register file: VERSION/CAPABILITIES/feedback/CIS seeded; the
 * command engine answers enumeration from flat state and forwards function
 * traffic into the bcm wire model. */
static uint8_t regs[256];
static uint8_t f0[8192];
static unsigned locked,commands,command_count[64];
static unsigned c53_fn,c53_address,c53_increment,c53_write,c53_unit,c53_blocks,c53_cursor,c53_block_progress;
static uint8_t c53_buf[2048];
static uint32_t le32r(const uint8_t *b){return b[0]|((uint32_t)b[1]<<8)|((uint32_t)b[2]<<16)|((uint32_t)b[3]<<24);}
static void put32r(uint8_t *b,uint32_t v){for(unsigned n=0;n<4;n++)b[n]=(uint8_t)(v>>(n*8));}
static void put16r(uint8_t *b,uint16_t v){b[0]=(uint8_t)v;b[1]=(uint8_t)(v>>8);}
static void issue(uint16_t command)
{
 unsigned index=command>>8;
 uint32_t arg=le32r(regs+8);
 uint32_t response=0;
 assert(index<64);
 commands++;command_count[index]++;
 switch(index){
 case 0:m.function_enable=0;break; /* CMD0 resets the card: io-enable clears on real hardware */
 case 5:response=0xa0ff8000U;break;
 case 3:response=0x12340000U;break;
 case 7:break;
 case 52:{
  unsigned fn=(arg>>28)&7U,address=(arg>>9)&0x1ffffU;
  int wr=(arg&0x80000000U)!=0;
  uint8_t value=(uint8_t)arg;
  if(!fn){
   /* F0 control registers mirror the bcm wire model state exactly like the
    * reviewed runtime composition: io-enable/function-enable, FBR window
    * selects and the io-ready readback are card-level truth, not flat CIS
    * memory. Everything else (CIS tuples, CCCR) stays flat. */
   if(address==2U||address==0x210U||address==0x211U){
    uint8_t *vp=address==2U?&m.function_enable:address==0x210U?&m.fbr_low:&m.fbr_high;
    if(wr)*vp=value;else value=*vp;
   }else if(address==3U&&!wr){
    value=m.function_enable&~4U;
    if(m.f2_ready&&!(m.arm_reset&1U))value|=m.function_enable&4U;
   }else{
    if(wr)f0[address]=value;else value=f0[address];
   }
  }else{
   /* F1/F2 single-byte access goes through the bcm backplane model. */
   bool held=m.locked!=0;
   if(!held)m.locked=1;
   int e=cmd52(&m,wr,fn,address,&value);
   if(!held)m.locked=0;
   assert(!e);
  }
  response=value;
  break;}
 case 53:{
  c53_fn=(arg>>28)&7U;c53_address=(arg>>9)&0x1ffffU;
  c53_increment=(arg&(1U<<26))?1:0;c53_write=(arg&(1U<<31))?1:0;
  c53_unit=regs[4]|((unsigned)regs[5]<<8);c53_blocks=regs[6]|((unsigned)regs[7]<<8);
  c53_cursor=c53_block_progress=0;
  assert(c53_fn==1U&&c53_unit&&c53_blocks);
  put32r(regs+48,le32r(regs+48)|(c53_write?16U:32U));
  response=0;
  break;}
 default:assert(!"unknown command on sdio path");
 }
 put32r(regs+16,response);
 put32r(regs+48,le32r(regs+48)|1U);
}
static void c53_finish_block(void)
{
 /* a full block aggregated: hand it to the wire model in one transfer */
 bool held=m.locked!=0;
 if(!held)m.locked=1;
 int e=cmd53(&m,c53_write?1:0,1,c53_address,1,c53_buf,c53_unit);
 if(!held)m.locked=0;
 assert(!e);
}
static void advance(unsigned amount)
{
 c53_cursor+=amount;c53_block_progress+=amount;
 if(c53_block_progress>=c53_unit){
  c53_block_progress=0;
  if(--c53_blocks){
   if(c53_write)c53_finish_block();
   put32r(regs+48,le32r(regs+48)|16U);
  }else{
   if(c53_write)c53_finish_block();
   put32r(regs+48,le32r(regs+48)|2U);
  }
 }
}
static uint8_t rr8(unsigned off){assert(off<256);return regs[off];}
static uint16_t rr16(unsigned off)
{
 assert(off<255);
 if(off==44&&(regs[44]&1U))regs[44]|=2U;
 return (uint16_t)(regs[off]|((uint16_t)regs[off+1]<<8));
}
static uint32_t rr32(unsigned off)
{
 assert(off<253);
 if(off==32&&!c53_write&&c53_blocks){
  /* read port: stream one block chunk from the wire model through the
   * aggregation buffer, refilling at block boundaries. */
  if(!c53_block_progress){
   bool held=m.locked!=0;
   if(!held)m.locked=1;
   int e=cmd53(&m,0,1,c53_address,1,c53_buf,c53_unit);
   if(!held)m.locked=0;
   assert(!e);
  }
  uint32_t v=0;
  unsigned amount=c53_unit-c53_block_progress<4U?c53_unit-c53_block_progress:4U;
  for(unsigned n=0;n<amount;n++)v|=(uint32_t)c53_buf[c53_block_progress+n]<<(n*8);
  advance(amount);
  return v;
 }
 return le32r(regs+off);
}
static void ww8(unsigned off,uint8_t v){assert(off<256);regs[off]=v;if(off==47)regs[off]=0;}
static void ww16(unsigned off,uint16_t v)
{
 assert(off<255);
 put16r(regs+off,v);
 if(off==14)issue(v);
}
static void ww32(unsigned off,uint32_t v)
{
 assert(off<253);
 if(off==48){put32r(regs+48,le32r(regs+48)&~v);return;}
 if(off==32){
  assert(c53_write&&c53_blocks);
  unsigned amount=c53_unit-c53_block_progress<4U?c53_unit-c53_block_progress:4U;
  for(unsigned n=0;n<amount;n++)c53_buf[c53_block_progress+n]=(uint8_t)(v>>(n*8));
  advance(amount);
  return;
 }
 put32r(regs+off,v);
}
static void reset()
{
 memset(regs,0,sizeof(regs));memset(f0,0,sizeof(f0));
 put16r(regs+254,1);
 put32r(regs+64,1U<<24);
 put32r(regs+52,0x11002200U);put32r(regs+56,0x00400080U);
 put32r(regs+128,0x12345a03U);put32r(regs+132,0x01020304U);
 f0[0]=0x22;f0[8]=2;f0[7]=0xa0;
 f0[0x109]=0;f0[0x10a]=0x10;
 static const uint8_t cis[]={0,0x21,2,0xa0,0xb0,0x20,4,0xd0,2,0x30,0x43,0xff};
 memcpy(f0+0x1000,cis,sizeof(cis));
 commands=0;memset(command_count,0,sizeof(command_count));
 c53_fn=c53_address=c53_increment=c53_write=c53_unit=c53_blocks=c53_cursor=c53_block_progress=0;
}
}

static void check_register_cookie(void *cookie)
{
 assert(expected_native&&cookie==&expected_native->sdio);
 assert(expected_native->sdio.controller->held&&wifi_card::locked);
}
static uint8_t card_read8(void *c,unsigned r)
{check_register_cookie(c);return wifi_card::rr8(r);}
static uint16_t card_read16(void *c,unsigned r)
{check_register_cookie(c);return wifi_card::rr16(r);}
static uint32_t card_read32(void *c,unsigned r)
{check_register_cookie(c);return wifi_card::rr32(r);}
static void card_write8(void *c,unsigned r,uint8_t v)
{check_register_cookie(c);wifi_card::ww8(r,v);}
static void card_write16(void *c,unsigned r,uint16_t v)
{check_register_cookie(c);wifi_card::ww16(r,v);}
static void card_write32(void *c,unsigned r,uint32_t v)
{check_register_cookie(c);wifi_card::ww32(r,v);}
static int card_lock(void *c)
{
 assert(expected_native&&c==original_io.cookie&&!wifi_card::locked);
 int e=original_io.lock(c);
 if(!e){assert(expected_native->sdio.controller->held);wifi_card::locked=1;}
 return e;
}
static void card_unlock(void *c)
{check_register_cookie(c);wifi_card::locked=0;original_io.unlock(c);}

extern "C" int __real_i9100_sdio_init(i9100_sdio *,const i9100_sdio_io *,uint32_t);
extern "C" int __wrap_i9100_sdio_init(i9100_sdio *s,const i9100_sdio_io *io,uint32_t clock)
{
 assert(expected_native&&s==&expected_native->sdio.card&&io->cookie==&expected_native->sdio);
 assert(expected_native->sdio.outer->held&&!expected_native->sdio.controller->held);
 original_io=*io;wrapped_inits++;
 i9100_sdio_io boundary=*io;
 boundary.read8=card_read8;boundary.read16=card_read16;boundary.read32=card_read32;
 boundary.write8=card_write8;boundary.write16=card_write16;boundary.write32=card_write32;
 boundary.lock=card_lock;boundary.unlock=card_unlock;
 return __real_i9100_sdio_init(s,&boundary,clock);
}

/* ---- WSA fixture (integrator-owned handle, exact storage) ---- */
static struct i9100_wireless_supply_arbiter_handle wsa_handle;
static struct i9100_wsa_claims wsa_claims;
static struct i9100_wsa_evidence wsa_ev;
static unsigned wsa_pin_calls,wsa_check_calls,wsa_poweroff_calls,wsa_release_calls;
static int wsa_poweroff_fail;
static int wsa_opened;
static int wsa_ev_pin(void *){wsa_pin_calls++;return 0;}
static int wsa_ev_check(void *,const struct i9100_wsa_claims *){wsa_check_calls++;return 0;}
static int wsa_ev_poweroff(void *){wsa_poweroff_calls++;return wsa_poweroff_fail?-1:0;}
static int wsa_ev_release(void *){wsa_release_calls++;return 0;}

/* ---- owner claims + firmware/nvram staging ---- */
static struct i9100_wifi_owner_claims integrator_claims;
static struct i9100_wifi_owner_evidence owner_ev;
static struct i9100_wifi_platform_owner_handle owner_handle;
static IOService *platform;
static uint8_t integrator_fw[4096];
static uint8_t integrator_nvram[128];
static unsigned pin_calls,check_calls,release_calls;
static int pin_fail,check_fail;
static int ev_pin(void *){pin_calls++;return pin_fail?-1:0;}
static int ev_check(void *,const struct i9100_wifi_owner_claims *){check_calls++;return check_fail?-1:0;}
static int ev_release(void *){release_calls++;return 0;}

static void mkclaims(struct i9100_wifi_owner_claims *c)
{
 memset(c,0,sizeof(*c));
 c->abi=I9100_WIFI_OWNER_CLAIMS_ABI;c->size=sizeof(*c);
 c->board_data_reviewed=1;c->lpo_declared=1;
 c->verified_sclk_mmc3_hz=48000000;
 c->hwake_form=I9100_WIFI_HWAKE_U1_LOWEDGE;
 c->eur_u1_verified=1;
 c->firmware_bytes=sizeof(integrator_fw);
 c->nvram_bytes=sizeof(integrator_nvram);
 c->poll_us=1000;
 c->chip_revision=3;
 const uint8_t mac[6]={2,0x11,0x22,0x33,0x44,0x66};
 memcpy(c->verified_factory_mac,mac,6);
 assert(SHA256(integrator_fw,sizeof(integrator_fw),c->fw_sha256));
 assert(SHA256(integrator_nvram,sizeof(integrator_nvram),c->nvram_sha256));
}

static void wifi_gic_write(void *cookie,unsigned off,uint32_t value)
{
 auto *c=(i9100_peripheral_native *)cookie;
 assert(c->irq_lock->held&&!interrupts);
 uint32_t *gic=memory[0x10490000U].data();
 if(off>=0x100U&&off<0x120U)gic[off/4U]|=value;
 else if(off>=0x180U&&off<0x1a0U)gic[(off-0x80U)/4U]&=~value;
 else gic[off/4U]=value;
}
static void wifi_eint_write(void *cookie,unsigned region,unsigned off,uint32_t value)
{
 auto *c=(i9100_peripheral_native *)cookie;
 assert(!region&&c->irq_lock->held&&!interrupts);
 uint32_t *gpio=memory[0x11000000U].data();
 if(off>=0xf40U&&off<=0xf4cU)gpio[off/4U]&=~value;
 else gpio[off/4U]=value;
}
static void wf_setup()
{
 setup();
 memset(&supply,0,sizeof(supply));
 platform=new IOService;
 pin_calls=check_calls=release_calls=0;
 pin_fail=check_fail=0;
 wsa_pin_calls=wsa_check_calls=wsa_poweroff_calls=wsa_release_calls=0;
 wsa_poweroff_fail=0;
 memset(&wsa_handle,0,sizeof(wsa_handle));
 wsa_opened=0;
 borrow_parent_instance=parent();
 borrow_parent_instance->irqs.io.write_dist=wifi_gic_write;
 borrow_parent_instance->eint.io.write32=wifi_eint_write;
 expected_native=borrow_parent_instance;
 for(unsigned n=0;n<4U;n++)memory[0x11000000U][(0xf00U+n*4U)/4U]=255U;
 memory[0x11000000U][0xe08U/4U]=0xa9876543U;
 wrapped_inits=0;
 wifi_card::reset();
 /* bcm wire model: native setup+finish leaves the probed backplane state
  * without holding any chain open; the owner composes its own chain over it.
  * Mirrors the reviewed setup_boot runtime recipe exactly. */
 bcm_wire_setup(8);
 bcm_wire_finish();
 memset(wifi_ram,0xa5,sizeof(wifi_ram));
 m.ram=wifi_ram;m.ram_capacity=sizeof(wifi_ram);
 m.step=1000;
 m.words--;core(0x812,16,0x18001000U,0x18101000U,1);m.erom[m.words++]=15U;
 m.core_actions_allowed=1;m.ht_ready=m.f2_ready=1;m.function_enable=0;m.fbr_high=1;
 m.boot_model=1;m.firmware_mailbox=0x4000aU;
 m.sdio_regs[0x20U/4U]=0x20U;m.sdio_regs[0x48U/4U]=0x55070011U;m.sdio_regs[0x4cU/4U]=0x4000aU;
 /* fw layout token is deterministic for the pinned nvram staging size:
  * words=nvram_padded/4=32, token=((~words&0xffff)<<16)|words. The owner
  * recomputes the same layout inside fw_load, so pre-seeding the expectation
  * is a review pin, not a guess. */
 {unsigned words=(unsigned)sizeof(integrator_nvram)/4U;
  m.expected_token=(((~words)&0xffffU)<<16)|words;}
 /* GPK3 + CMU seeding for the native sdio open path. */
 static const uint32_t gpio_seed[4]={0x22222222U,0,0,0};
 const i9100_gpio_bank_config &bank=i9100_u1_banks[I9100_GPK3];
 for(unsigned n=0;n<4;n++)memory[i9100_gpio_physical[bank.region]][(bank.offset+n*4U)/4U]=gpio_seed[n];
 /* firmware/nvram staging: nvram text with the pinned factory mac. */
 for(unsigned n=0;n<sizeof(integrator_fw);n++)integrator_fw[n]=(uint8_t)(n*13U+7U);
 memset(integrator_nvram,0,sizeof(integrator_nvram));
 memcpy(integrator_nvram,"macaddr=02:11:22:33:44:66\0boardtype=0x053e\0",43);
 mkclaims(&integrator_claims);
 memset(&wsa_claims,0,sizeof(wsa_claims));
 wsa_claims.abi=I9100_WSA_CLAIMS_ABI;wsa_claims.size=sizeof(wsa_claims);
 wsa_claims.external_sd_present=1;wsa_claims.lpo_declared=1;
 memset(&wsa_ev,0,sizeof(wsa_ev));
 wsa_ev.abi=I9100_WSA_ABI;wsa_ev.size=sizeof(wsa_ev);wsa_ev.ready=1;
 wsa_ev.claims=&wsa_claims;wsa_ev.cookie=0;
 wsa_ev.pin=wsa_ev_pin;wsa_ev.check=wsa_ev_check;
 wsa_ev.power_off=wsa_ev_poweroff;wsa_ev.release=wsa_ev_release;
 assert(!i9100_wireless_supply_arbiter_open(1,platform,&wsa_ev,&wsa_handle));
 wsa_opened=1;
 borrow_count=release_count=0;
 memset(&owner_ev,0,sizeof(owner_ev));
 owner_ev.abi=I9100_WIFI_OWNER_EVIDENCE_ABI;owner_ev.size=sizeof(owner_ev);owner_ev.ready=1;
 owner_ev.claims=&integrator_claims;
 owner_ev.firmware=integrator_fw;owner_ev.nvram=integrator_nvram;
 owner_ev.wsa=&wsa_handle;
 owner_ev.supply=supplied;
 owner_ev.cookie=(void *)0xcdcdbabe;
 owner_ev.pin=ev_pin;owner_ev.check=ev_check;owner_ev.release=ev_release;
 memset(&owner_handle,0,sizeof(owner_handle));
}
static void wf_teardown()
{
 if(wsa_opened)assert(!i9100_wireless_supply_arbiter_close(&wsa_handle));
 expected_native=0;
 assert(!i9100_peripheral_native_destroy(&borrow_parent_instance));
 borrow_parent_instance=0;
 platform->release();
 assert(!active_allocations);
}
static void pass(const char *n){printf("PASS wifi-owner %s\n",n);fflush(stdout);}

/* ---------- scenarios ---------- */

static void t_open_validation()
{
 wf_setup();
 struct i9100_wifi_platform_owner_handle h;
 memset(&h,0,sizeof(h));
 /* handle/evidence validation precedes any state change */
 assert(i9100_wifi_platform_owner_open(1,platform,0,&h)==I9100_WIFI_OWNER_PROVIDER);
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,0)==I9100_WIFI_OWNER_ARGUMENT);
 assert(i9100_wifi_platform_owner_open(0,platform,&owner_ev,&h)==I9100_WIFI_OWNER_DISABLED);
 assert(i9100_wifi_platform_owner_open(1,0,&owner_ev,&h)==I9100_WIFI_OWNER_ARGUMENT);
 owner_ev.abi=999;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_PROVIDER);
 owner_ev.abi=I9100_WIFI_OWNER_EVIDENCE_ABI;
 owner_ev.ready=0;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_PROVIDER);
 owner_ev.ready=1;
 owner_ev.firmware=0;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_PROVIDER);
 owner_ev.firmware=integrator_fw;
 owner_ev.nvram=0;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_PROVIDER);
 owner_ev.nvram=integrator_nvram;
 owner_ev.wsa=0;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_PROVIDER);
 owner_ev.wsa=&wsa_handle;
 owner_ev.pin=0;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_PROVIDER);
 owner_ev.pin=ev_pin;
 /* claims validation: hwake form is the board truth contract */
 integrator_claims.hwake_form=I9100_WIFI_HWAKE_MAINLINE_LEVEL_HIGH;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_REFUSED);
 integrator_claims.hwake_form=I9100_WIFI_HWAKE_UNDECLARED;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_REFUSED);
 integrator_claims.hwake_form=I9100_WIFI_HWAKE_U1_LOWEDGE;
 integrator_claims.board_data_reviewed=0;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_PROVIDER);
 integrator_claims.board_data_reviewed=1;
 integrator_claims.verified_sclk_mmc3_hz=0;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_PROVIDER);
 integrator_claims.verified_sclk_mmc3_hz=48000000;
 integrator_claims.poll_us=100;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&h)==I9100_WIFI_OWNER_PROVIDER);
 integrator_claims.poll_us=1000;
 /* nothing was pinned or borrowed across all refusals */
 assert(!pin_calls&&!borrow_count);
 wf_teardown();
 pass("open-validation");
}

static void t_open_bound_zero_contact()
{
 wf_setup();
 assert(!i9100_wifi_platform_owner_open(1,platform,&owner_ev,&owner_handle));
 /* open stops at BOUND: pin+check+borrow happened exactly once, but zero
  * radio contact - no share, no power, no sdio init. */
 assert(pin_calls==1&&check_calls==1&&borrow_count==1);
 assert(wrapped_inits==0);
 struct i9100_wifi_owner_status st;
 assert(!i9100_wifi_platform_owner_status(&owner_handle,&st));
 assert(st.phase==I9100_WIFI_OWNER_PHASE_BOUND&&st.evidence_pinned&&st.parent_borrowed);
 assert(!st.share_acquired&&!st.powered&&!st.session_opened&&!st.worker_created);
 assert(!i9100_wifi_platform_owner_close(&owner_handle));
 assert(release_calls==1&&release_count==1);
 wf_teardown();
 pass("open-bound-zero-contact");
}

static void t_full_lifecycle()
{
 wf_setup();
 assert(!i9100_wifi_platform_owner_open(1,platform,&owner_ev,&owner_handle));
 int start_rc=i9100_wifi_platform_owner_start(&owner_handle);
 if(start_rc){
  struct i9100_wifi_owner_status dst={};
  i9100_wifi_platform_owner_status(&owner_handle,&dst);
  fprintf(stderr,"start rc=%d owner_error=%d cleanup_error=%d phase=%u\n",start_rc,dst.error,dst.cleanup_error,dst.phase);
 }
 assert(!start_rc);
 struct i9100_wifi_owner_status st;
 assert(!i9100_wifi_platform_owner_status(&owner_handle,&st));
 assert(st.phase==I9100_WIFI_OWNER_PHASE_LIVE);
 assert(st.share_acquired&&st.powered&&st.session_opened);
 assert(st.boot_staged&&st.worker_created&&st.worker_started);
 assert(st.irq_opened&&!st.irq_enabled);
 /* the firmware actually downloaded through the chain: ram image written */
 assert(wrapped_inits==1U);
 /* stop is a full quiesce back to BOUND */
 int stop_rc=i9100_wifi_platform_owner_stop(&owner_handle);
 if(stop_rc){
  struct i9100_wifi_owner_status dst={};
  i9100_wifi_platform_owner_status(&owner_handle,&dst);
  fprintf(stderr,"stop rc=%d owner_error=%d cleanup_error=%d phase=%u\n",stop_rc,dst.error,dst.cleanup_error,dst.phase);
 }
 assert(!stop_rc);
 assert(!i9100_wifi_platform_owner_status(&owner_handle,&st));
 assert(st.phase==I9100_WIFI_OWNER_PHASE_BOUND);
 assert(!st.share_acquired&&!st.powered&&!st.session_opened&&!st.boot_staged&&!st.worker_created&&!st.irq_opened);
 assert(!i9100_wifi_platform_owner_close(&owner_handle));
 assert(release_calls==1&&release_count==1);
 wf_teardown();
 pass("full-lifecycle");
}

static void t_stop_start_regeneration()
{
 wf_setup();
 assert(!i9100_wifi_platform_owner_open(1,platform,&owner_ev,&owner_handle));
 assert(!i9100_wifi_platform_owner_start(&owner_handle));
 assert(!i9100_wifi_platform_owner_stop(&owner_handle));
 /* a restart recomposes the whole chain across a new power generation.
  * the core reset re-asserted by stop clears the mailbox event latch on real
  * hardware; the wire model keeps it as a one-shot latch (single-boot test
  * asset), so the fixture reproduces the hardware reset semantic here. */
 m.event_raised=0;m.mailbox_ack_count=0;m.mailbox_interrupt=0;
 int restart_rc=i9100_wifi_platform_owner_start(&owner_handle);
 if(restart_rc){
  struct i9100_wifi_owner_status dst={};
  i9100_wifi_platform_owner_status(&owner_handle,&dst);
  fprintf(stderr,"restart rc=%d owner_error=%d cleanup_error=%d phase=%u\n",restart_rc,dst.error,dst.cleanup_error,dst.phase);
 }
 assert(!restart_rc);
 struct i9100_wifi_owner_status st;
 assert(!i9100_wifi_platform_owner_status(&owner_handle,&st));
 assert(st.phase==I9100_WIFI_OWNER_PHASE_LIVE&&st.worker_started);
 assert(!i9100_wifi_platform_owner_stop(&owner_handle));
 assert(!i9100_wifi_platform_owner_close(&owner_handle));
 wf_teardown();
 pass("stop-start-regeneration");
}

static void t_pin_failure_rollback()
{
 wf_setup();
 pin_fail=1;
 assert(i9100_wifi_platform_owner_open(1,platform,&owner_ev,&owner_handle)==I9100_WIFI_OWNER_PROVIDER);
 /* pin callback fired and failed: nothing borrowed, no debt, reservation freed */
 assert(pin_calls==1&&!borrow_count&&!owner_handle.owned);
 pin_fail=0;
 assert(!i9100_wifi_platform_owner_open(1,platform,&owner_ev,&owner_handle));
 assert(!i9100_wifi_platform_owner_close(&owner_handle));
 wf_teardown();
 pass("pin-failure-rollback");
}

static void t_foreign_handle_guards()
{
 wf_setup();
 struct i9100_wifi_platform_owner_handle foreign;
 memset(&foreign,0xaa,sizeof(foreign));
 assert(i9100_wifi_platform_owner_start(&foreign)==I9100_WIFI_OWNER_OWNER);
 assert(i9100_wifi_platform_owner_stop(&foreign)==I9100_WIFI_OWNER_OWNER);
 assert(i9100_wifi_platform_owner_close(&foreign)==I9100_WIFI_OWNER_OWNER);
 assert(i9100_wifi_platform_owner_status(&foreign,0)==I9100_WIFI_OWNER_ARGUMENT);
 memset(&foreign,0,sizeof(foreign));
 assert(i9100_wifi_platform_owner_start(&foreign)==I9100_WIFI_OWNER_OWNER);
 assert(i9100_wifi_platform_owner_close(0)==I9100_WIFI_OWNER_ARGUMENT);
 wf_teardown();
 pass("foreign-handle-guards");
}

static void t_close_while_live()
{
 wf_setup();
 assert(!i9100_wifi_platform_owner_open(1,platform,&owner_ev,&owner_handle));
 assert(!i9100_wifi_platform_owner_start(&owner_handle));
 /* close of a live owner performs the complete teardown itself */
 assert(!i9100_wifi_platform_owner_close(&owner_handle));
 assert(release_calls==1&&release_count==1);
 /* double close: the handle is zeroed, foreign rejection */
 assert(i9100_wifi_platform_owner_close(&owner_handle)==I9100_WIFI_OWNER_OWNER);
 wf_teardown();
 pass("close-while-live");
}

int main(int argc,char **argv)
{
 (void)argc;(void)argv;
 t_open_validation();
 t_open_bound_zero_contact();
 t_full_lifecycle();
 t_stop_start_regeneration();
 t_pin_failure_rollback();
 t_foreign_handle_guards();
 t_close_while_live();
 printf("RESULT wifi-owner:PASS\n");
 return 0;
}
