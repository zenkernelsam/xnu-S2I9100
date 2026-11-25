/* SPDX-License-Identifier: BSD-2-Clause */
/* R125 eMMC parent-borrow model test. The read-only historical
 * i9100_emmc_storage_test.cpp chain is reused verbatim as the facade:
 * it provides the real IOKit allocator/lock/MMIO physaddr->backing map,
 * card/GPT/PIT/HFS fixture, workloop/catalogue environment and the real
 * eMMC native/host/writer sources. On top of it this file wires the
 * R124-canonical staged single-authority parent (compiled in the
 * parent wrapper TU via i9100_emmc_parent_model.h) and the R125 staged
 * i9100_emmc_boot.cpp (unapplied borrow patch applied). The borrow/
 * release/hold/native open/close/bootstrap control path is the real
 * staged production code - never a handwritten mock. */
#define I9100_EMMC_REAL_PARENT_MODEL 1
#define I9100_EMMC_BOOT_TEST_HOOK 1
#define I9100_EMMC_STORAGE_MAIN r125_storage_main
class IOService;static void i9100_boot_model_registered(IOService *);
#include "i9100_emmc_storage_test.cpp"
#include "i9100_emmc_boot.h"
#include "i9100_peripheral_parent.h"
#include "i9100_peripheral_parent_boot.h"
#include <IOKit/IOCatalogue.h>
#include <libkern/c++/OSUnserialize.h>
#include <kern/thread.h>
extern "C" void fixture_volume_ids(uint32_t,uint32_t,const uint8_t[8],const uint8_t[8]);
extern "C" volatile uint32_t i9100_emmc_boot_diag[8];
extern "C" int ad_parent_op(void);extern "C" uintptr_t ad_parent_owner(void);
extern "C" int ad_parent_state(void);extern "C" int ad_parent_boot_state(void);
extern "C" int ad_parent_boot_failure(void);extern "C" int ad_parent_root(void);
extern "C" int ad_parent_root_hold(void);extern "C" unsigned ad_parent_children(void);
extern "C" uintptr_t ad_parent_reg(unsigned);
enum {D_NEW=1,D_FAILED=5};
static IOCatalogue catalogue;IOCatalogue *gIOCatalogue=&catalogue;
static unsigned parser_calls,catalogue_calls,parser_fail,catalogue_fail,raw_registered;
extern "C" thread_t current_thread(void){static void *tag;return &tag;}
IOSimpleLock *IOSimpleLockAlloc(){auto *l=(IOSimpleLock *)IOMalloc(sizeof(IOSimpleLock));return l;}
void IOSimpleLockFree(IOSimpleLock *l){assert(!l->held);IOFree(l,sizeof(*l));}
IOInterruptState IOSimpleLockLockDisableInterrupt(IOSimpleLock *l){assert(!l->held);unsigned old=m.interrupts;m.interrupts=false;l->held=true;return old;}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *l,IOInterruptState old){assert(l->held);l->held=false;m.interrupts=old;}
static IOService chosen;
static char root_arg[128]="disk0s1";
static unsigned boot_enabled=0,bootarg_present=0,bootarg_parent=0,bootarg_shared=0,bootarg_single=0;
extern "C" int PE_parse_boot_argn(const char *key,void *out,int length)
{
 if(!strcmp(key,"rd")||!strcmp(key,"rootdev")){
  if(strcmp(key,"rootdev")&&strlen(root_arg)>=(size_t)length)return 0;
  strcpy((char *)out,root_arg);return 1;}
 if(!strcmp(key,"i9100emmcdata")){assert(length==4);memcpy(out,&boot_enabled,4);return 1;}
 if(!strcmp(key,"i9100parent")){assert(length==4);memcpy(out,&bootarg_parent,4);return bootarg_present;}
 if(!strcmp(key,"i9100gpio2shared")){assert(length==4);memcpy(out,&bootarg_shared,4);return bootarg_present;}
 if(!strcmp(key,"i9100gpio2single")){assert(length==4);memcpy(out,&bootarg_single,4);return bootarg_present;}
 return 0;
}
IOService *IOService::fromPath(const char *path,const void *){assert(!strcmp(path,"/chosen"));chosen.retain();return &chosen;}
OSObject *OSUnserializeXML(const char *xml)
{if(++parser_calls==parser_fail)return nullptr;assert(xml&&strstr(xml,"<array>"));auto *a=new OSArray;if(a)a->xml=xml;return a;}
bool IOCatalogue::addDrivers(OSArray *a,bool matching)
{assert(a&&a->xml.find("IOFDiskPartitionScheme")==std::string::npos);
 assert(!matching);
 catalogue_calls++;return catalogue_calls!=catalogue_fail;}
static void i9100_boot_model_registered(IOService *service)
{if(dynamic_cast<IOS6I9100EMMCRaw *>(service)){raw_registered++;assert(catalogue_calls==1);}}
/* The kernel-lifetime parent keeps real model allocations forever, so the
 * historical setup() zero-baseline assertion cannot run after bootstrap.
 * m_base snapshots the parent's standing debt; attempt() restores it and
 * re-runs the same register/fixture reinitialisation as setup(). */
static unsigned b_ctx,b_lck,b_maps,b_desc;
static void save_base()
{b_ctx=m.contexts;b_lck=m.locks;b_maps=m.maps;b_desc=m.descriptors;}
static void attempt(const char *source,i9100_emmc_boot_contract *c)
{
 memset(&m,0,sizeof(m));m.interrupts=true;
 m.contexts=b_ctx;m.locks=b_lck;m.maps=b_maps;m.descriptors=b_desc;
 memset(regs,0,sizeof(regs));regs[CMU][0xc940/4]=1U<<9;regs[CMU][0xc340/4]=1U<<16;
 regs[CMU][0xc240/4]=profile.source_mux;regs[CMU][0xc54c/4]=profile.source_divider;regs[HOST][0x9c/4]=profile.clksel;
 regs[CMU][0x14200/4]=1U<<8;regs[CMU][0x14108/4]=0xa0960301U;
 regs[GPIO][0x40/4]=profile.gpk0_mux;regs[GPIO][0x48/4]=profile.gpk0_pull;regs[GPIO][0x4c/4]=profile.gpk0_drive;regs[GPIO][0x44/4]=4U;
 regs[CHIP][0]=0x43210011U;assert(!fixture_setup(source));
 parser_calls=catalogue_calls=parser_fail=catalogue_fail=raw_registered=0;memset(c,0,sizeof(*c));
 c->flags=I9100_EMMC_BOOT_REVIEWED;c->host=profile;fixture_identity(&c->card);
 c->system.create_date=3445669832U;c->data.create_date=3877958648U;
 const uint8_t sys[8]={0x7d,0xab,0x69,0xd7,0x69,0x06,0xfd,0xf6},dat[8]={0x21,0x76,0x16,0x88,0x95,0x45,0xcc,0xfd};
 memcpy(c->system.finder_volume_id,sys,8);memcpy(c->data.finder_volume_id,dat,8);
 for(unsigned i=0;i<32;i++)c->pair_manifest_sha256[i]=(uint8_t)(i+1U);
 fixture_volume_ids(c->system.create_date,c->data.create_date,sys,dat);
}
static void quiet()
{
 assert(m.contexts==b_ctx&&m.locks==b_lck&&m.maps==b_maps&&m.descriptors==b_desc&&!objects);
 static std::mutex *keep[64];unsigned kn=0;
 for(auto &live:host_locks){assert(kn<64);keep[kn++]=live.second;} /* kernel-lifetime */
 fixture_finish();
}
/* Host-only boundary wraps: each records a precise event (index, tag,
 * function argument, actual rc, live children/maps/owner and the hold's
 * owned flag) and then runs the actual production function - nothing is
 * stubbed and no error is fabricated. */
struct oev {unsigned tag;const void *arg;int rc;unsigned children,maps;
            int owned;const void *powner;};
static oev oevs[64];static unsigned oev_n;static bool order_arm;
static bool close_entry_irq_off,hput_irq_off,prel_irq_off;
enum {O_NCLOSE_IN=1,O_NCLOSE_OUT,O_PREL_IN,O_PREL_OUT,O_HPUT_IN,O_HPUT_OUT};
static void order_mark(unsigned tag,const void *arg,int rc,int owned)
{if(order_arm){assert(oev_n<64);oevs[oev_n].tag=tag;oevs[oev_n].arg=arg;
 oevs[oev_n].rc=rc;oevs[oev_n].children=ad_parent_children();
 oevs[oev_n].maps=m.maps;oevs[oev_n].owned=owned;
 oevs[oev_n].powner=(const void *)ad_parent_owner();oev_n++;}}
extern "C" int __real_i9100_emmc_native_close(i9100_emmc_native **);
extern "C" int __real_i9100_peripheral_parent_release(i9100_native_parent_hold *);
extern "C" int __real_i9100_peripheral_native_hold_put(i9100_native_parent_hold *);
extern "C" int __wrap_i9100_emmc_native_close(i9100_emmc_native **n)
{order_mark(O_NCLOSE_IN,n,-1,-1);
 /* Optional REAL entry IRQ-off: the real take() at the native close entry
  * is then rejected before any inner call - zero hold_put events. */
 if(close_entry_irq_off)m.interrupts=false;
 int e=__real_i9100_emmc_native_close(n);
 if(close_entry_irq_off)m.interrupts=true;
 order_mark(O_NCLOSE_OUT,n,e,-1);return e;}
extern "C" int __wrap_i9100_peripheral_parent_release(i9100_native_parent_hold *h)
{order_mark(O_PREL_IN,h,-1,h?h->owned:-1);
 /* Optional REAL release-boundary IRQ-off: the real parent_release
  * qualification then rejects while the native side already finished. */
 if(prel_irq_off)m.interrupts=false;
 int e=__real_i9100_peripheral_parent_release(h);
 if(prel_irq_off)m.interrupts=true;
 order_mark(O_PREL_OUT,h,e,h?h->owned:-1);return e;}
extern "C" int __wrap_i9100_peripheral_native_hold_put(i9100_native_parent_hold *h)
{order_mark(O_HPUT_IN,h,-1,h?h->owned:-1);
 /* Optional REAL inner IRQ-off: only the real hold_put boundary inside
  * the real native close sees interrupts disabled; the close entry and
  * the real host retire run with IRQs on, exactly like a fault arriving
  * at the inner hold release. */
 if(hput_irq_off)m.interrupts=false;
 int e=__real_i9100_peripheral_native_hold_put(h);
 if(hput_irq_off)m.interrupts=true;
 order_mark(O_HPUT_OUT,h,e,h?h->owned:-1);return e;}
static int find_ev(unsigned tag,int from)
{for(int i=from;i<(int)oev_n;i++)if(oevs[i].tag==tag)return i;return-1;}
/* Order invariants over the real recorded events. nc/inner/prel declare
 * which real calls the path must have made; -1 is a real "absent" result
 * and never aliases event index 0. */
static void require_order(int nc,int inner,int prel)
{
 int ni=find_ev(O_NCLOSE_IN,0),no=find_ev(O_NCLOSE_OUT,0),
     hi=find_ev(O_HPUT_IN,0),ho=find_ev(O_HPUT_OUT,0),
     pi=find_ev(O_PREL_IN,0),po=find_ev(O_PREL_OUT,0);
 if(nc){assert(ni>=0&&no>ni);}else{assert(ni<0&&no<0);}
 if(inner){assert(ni>=0&&hi>ni&&ho>hi&&ho<no);}else{assert(hi<0&&ho<0);}
 if(prel){assert(pi>=0&&po>pi&&(!nc||pi>no));}else{assert(pi<0&&po<0);}
}
static void args_on(){bootarg_present=1;bootarg_parent=bootarg_shared=bootarg_single=1;}
int main(int argc,char **argv)
{
 alarm(30);assert(argc>1);const char *sc=argv[1];
 (void)&setup; /* historical helper kept referenced; attempt() replaces it */
 m.interrupts=true;assert(i9100_emmc_alias_prepare());
 static std::mutex *retained_gate=host_locks.begin()->second;assert(retained_gate);
 m.locks=0;m.count=0; /* alias gate lock is kernel-lifetime, not model debt */
 const char *source=getenv("I9100_EMMC_HISTORICAL_SOURCE");assert(source);
 i9100_emmc_boot_contract c;i9100_emmc_boot_owner *owner=nullptr;
 IOService platform;uint8_t wire[256];
 if(!strcmp(sc,"gate-off")){/* i9100parent absent: pure DISABLED no-op. */
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  int e=i9100_peripheral_parent_bootstrap(0);
  assert(e==I9100_GPIO_DISABLED&&!ad_parent_owner()&&!ad_parent_children());
  e=i9100_emmc_boot_open(1,&platform,wire,256,&owner);
  assert(e==I9100_GPIO_OWNER&&!owner&&!raw_registered&&!fixture_sector_writes());
  assert(m.maps==0&&!m.contexts);quiet();
 }
 else if(!strcmp(sc,"gate-failed")){/* shared=7: permanent FAILED record. */
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  bootarg_present=1;bootarg_parent=1;bootarg_shared=7;bootarg_single=1;
  int e=i9100_peripheral_parent_bootstrap(0);
  assert(e&&ad_parent_boot_state()==4&&ad_parent_boot_failure()); /* GB_FAILED */
  assert(!ad_parent_owner()&&!ad_parent_children()&&m.maps==0);
  e=i9100_peripheral_parent_bootstrap(0); /* FAILED record: no auto retry. */
  assert(e&&ad_parent_boot_state()==4&&!ad_parent_owner());
  e=i9100_emmc_boot_open(1,&platform,wire,256,&owner);
  assert(e==I9100_GPIO_OWNER&&!owner&&!fixture_sector_writes()&&m.maps==0);quiet();
 }
 else if(!strcmp(sc,"open-borrow")){args_on();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  if(const char *at=getenv("I9100_EMMC_BOOT_MODEL_RECORD")){
   FILE *f=fopen(at,"wb");assert(f&&fwrite(wire,1,256,f)==256&&!fclose(f));}
  assert(!i9100_peripheral_parent_bootstrap(0)&&ad_parent_owner());
  assert(ad_parent_children()==1&&ad_parent_root()==1&&ad_parent_root_hold()==1);
  save_base();assert(b_maps==10&&m.maps==10);
  /* shared backing: parent's 0x11000000/0x10030000/0x10490000 slots are
   * literally the eMMC model regs[GPIO]/regs[CMU]/regs[GIC] arrays. */
  assert(ad_parent_reg(1)==(uintptr_t)regs[GPIO]&&ad_parent_reg(3)==(uintptr_t)regs[CMU]
      &&ad_parent_reg(4)==(uintptr_t)regs[GIC]);
  order_arm=true;
  assert(!i9100_emmc_boot_open(1,&platform,wire,256,&owner)&&owner);
  order_arm=false;
  assert(ad_parent_children()==3&&raw_registered==1&&catalogue_calls==1);
  struct i9100_emmc_native_snapshot st;
  assert(!i9100_emmc_boot_snapshot(owner,&st)&&!i9100_emmc_boot_match(&c,&st));
  /* Published raw keeps the owner: close stays BUSY, borrow hold kept. */
  assert(i9100_emmc_boot_close(&owner)==I9100_EMMC_BUSY&&owner);
  assert(ad_parent_children()==3&&owner);
  static i9100_emmc_boot_owner *volatile retained;retained=owner;assert(retained!=0);
  static std::mutex *retained_mutexes[24];unsigned index=0;
  for(auto &entry:host_locks){assert(index<24);retained_mutexes[index++]=entry.second;}
  assert(index>=3&&retained_mutexes[0]);fixture_finish();
 }
 else if(!strcmp(sc,"peer-claims")){args_on();
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  i9100_native_parent_hold peer={0,0,0};
  assert(!i9100_peripheral_parent_borrow(&peer)&&peer.owned&&peer.context);
  assert(ad_parent_children()==2);
  i9100_gpio_broker *b=i9100_peripheral_native_gpio(peer.context);assert(b);
  i9100_gpio_lease la={0,0,{0,0,0,0},0,0,0},lb={0,0,{0,0,0,0},0,0,0};
  /* nonzero GPIO claim through the peer's real borrow view. */
  assert(!i9100_gpio_claim(b,0,1U,&la));
  /* same-pin second claim denied while the peer owns it */
  assert(i9100_gpio_claim(b,0,1U,&lb)==I9100_GPIO_BUSY);
  /* real broker owner fault through a second real borrow view: the same
   * pin stays BUSY across an independent real borrower - a real
   * contention condition, no fabricated error. */
  {i9100_native_parent_hold peer2={0,0,0};
   assert(!i9100_peripheral_parent_borrow(&peer2)&&peer2.owned);
   i9100_gpio_broker *b2=i9100_peripheral_native_gpio(peer2.context);
   assert(b2);
   i9100_gpio_lease lc={0,0,{0,0,0,0},0,0,0};
   assert(i9100_gpio_claim(b2,0,1U,&lc)==I9100_GPIO_BUSY);
   assert(!i9100_peripheral_parent_release(&peer2)&&!peer2.owned);
   assert(ad_parent_children()==2);}
  /* RESTORE returns the pad fields; the pin is claimable again. */
  assert(!i9100_gpio_release(&la,I9100_GPIO_RESTORE));
  assert(!i9100_gpio_claim(b,0,1U,&lb));
  assert(!i9100_gpio_release(&lb,I9100_GPIO_RESTORE));
  assert(!i9100_peripheral_parent_release(&peer)&&!peer.owned);
  assert(ad_parent_children()==1);
  attempt(source,&c);quiet();
 }
 else if(!strcmp(sc,"children-counts")){args_on();
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  i9100_native_parent_hold peer={0,0,0};
  assert(!i9100_peripheral_parent_borrow(&peer));
  assert(ad_parent_children()==2); /* root pin + peer */
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  assert(!i9100_emmc_boot_open(1,&platform,wire,256,&owner));
  /* exactly root1+peer1+boot-borrow1+native-hold1 */
  assert(ad_parent_children()==4&&raw_registered==1);
  i9100_peripheral_native *root=(i9100_peripheral_native *)ad_parent_owner();
  assert(i9100_peripheral_native_destroy(&root)==I9100_GPIO_BUSY);
  assert(i9100_emmc_boot_close(&owner)==I9100_EMMC_BUSY&&ad_parent_children()==4);
  assert(!i9100_peripheral_parent_release(&peer)&&ad_parent_children()==3);
  assert(ad_parent_owner()&&ad_parent_children()==3);
  static i9100_emmc_boot_owner *volatile retained;retained=owner;assert(retained!=0);
  static std::mutex *retained_mutexes[24];unsigned index=0;
  for(auto &entry:host_locks){assert(index<24);retained_mutexes[index++]=entry.second;}
  fixture_finish();
 }
 else if(!strcmp(sc,"rejects")){args_on();
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  for(unsigned fault=0;fault<7;fault++){
   attempt(source,&c);
   if(fault==0){c.flags=I9100_EMMC_BOOT_MODEL;c.host.board_data_reviewed=0;}
   else if(fault==1){c.host.xxti_hz=26000000U;
    /* encode itself rejects the out-of-contract clock: nothing runs */
    assert(i9100_emmc_boot_encode(&c,wire)==I9100_EMMC_ARGUMENT);
    assert(!m.count&&ad_parent_children()==1);quiet();continue;}
   else if(fault==2)c.card.cid[0]^=1;
   else if(fault==3)c.system.create_date++;
   else if(fault==4)c.data.finder_volume_id[0]^=1;
   else if(fault==5)c.host.source_divider^=1;
   assert(!i9100_emmc_boot_encode(&c,wire));
   if(fault==6)wire[27]^=1; /* record CRC drift rejected by decode */
   int e=i9100_emmc_boot_open(1,&platform,wire,256,&owner);
   assert(e&&!owner&&!raw_registered&&!fixture_sector_writes());
   assert(ad_parent_children()==1);quiet();
  }
 }
 else if(!strcmp(sc,"unwind-order")){args_on();
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  catalogue_fail=1; /* publication driver-match failure after native open */
  oev_n=0;order_arm=true;
  int e=i9100_emmc_boot_open(1,&platform,wire,256,&owner);
  order_arm=false;
  assert(e&&!owner&&!raw_registered);
  /* real native_close with the inner real hold_put between its IN..OUT,
   * then the real boot parent_release strictly after the close: never
   * drop-then-close. */
  require_order(1,1,1);
  assert(ad_parent_children()==1);quiet();
 }
 else if(!strcmp(sc,"parser-fail-unwind")){args_on();
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  parser_fail=1;oev_n=0;order_arm=true;
  int e=i9100_emmc_boot_open(1,&platform,wire,256,&owner);
  order_arm=false;
  assert(e==I9100_EMMC_IO&&!owner&&!raw_registered);
  require_order(1,1,1);assert(ad_parent_children()==1);quiet();
 }
 else if(!strcmp(sc,"alloc-depth")){args_on();
  /* every allocation depth on the borrow->native->publish path unwinds */
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  unsigned ok=0;
  for(unsigned depth=1;depth<64;depth++){
   attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
   m.fail_at=depth;oev_n=0;order_arm=true;
   int e=i9100_emmc_boot_open(1,&platform,wire,256,&owner);
   order_arm=false;
   if(!e){ok=depth;assert(owner&&raw_registered==1);
    assert(i9100_emmc_boot_close(&owner)==I9100_EMMC_BUSY&&ad_parent_children()==3);
    static i9100_emmc_boot_owner *volatile retained;retained=owner;assert(retained!=0);
    static std::mutex *retained_mutexes[24];unsigned index=0;
    for(auto &entry:host_locks){assert(index<24);retained_mutexes[index++]=entry.second;}
    break;}
   assert(e&&!owner&&!raw_registered&&!fixture_sector_writes());
   assert(ad_parent_children()==1);quiet();
  }
  assert(ok); /* the sweep must reach a real full success */
  fixture_finish();
 }
 else if(!strcmp(sc,"close-fail-entry")){args_on();
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  /* entry IRQ-off: the real take() at the native close entry rejects
   * before any inner call - zero hold_put events, native maps stay. */
  close_entry_irq_off=true;
  catalogue_fail=1;oev_n=0;order_arm=true;
  int e=i9100_emmc_boot_open(1,&platform,wire,256,&owner);
  order_arm=false;close_entry_irq_off=false;
  assert(e&&owner); /* cleanup_error nonzero: owner preserved */
  require_order(1,0,0); /* NCLOSE tried+failed at entry: no HPUT/PREL */
  {int no=find_ev(O_NCLOSE_OUT,0);assert(no>=0&&oevs[no].rc);}
  assert(m.maps==b_maps+5); /* the five native regions are still mapped */
  assert(ad_parent_children()==3); /* borrow+native debt still held */
  /* explicit close with IRQs on collects through the real functions */
  oev_n=0;order_arm=true;
  assert(!i9100_emmc_boot_close(&owner)&&!owner);
  order_arm=false;require_order(1,1,1);
  assert(ad_parent_children()==1);quiet();
 }
 else if(!strcmp(sc,"close-fail-inner")){args_on();
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  /* REAL inner fault: IRQs off only around the real hold_put inside the
   * real native close - the entry take() and the real host retire run
   * normally, the real maps drop, then the one real hold_put call is
   * rejected by the real ml_get_interrupts_enabled qualification. */
  hput_irq_off=true;catalogue_fail=1;oev_n=0;order_arm=true;
  int e=i9100_emmc_boot_open(1,&platform,wire,256,&owner);
  order_arm=false;hput_irq_off=false;
  assert(e&&owner);
  require_order(1,1,0); /* inner HPUT ran once between NCLOSE_IN..OUT */
  {int hi=find_ev(O_HPUT_IN,0),ho=find_ev(O_HPUT_OUT,0);
   assert(hi>=0&&ho>hi&&oevs[ho].rc); /* recorded real rc */
   assert(find_ev(O_HPUT_IN,hi+1)<0);} /* exactly one inner call */
  assert(m.maps==b_maps); /* real host retire+unmap completed */
  assert(ad_parent_children()==3); /* borrow+native hold debt kept */
  /* explicit close with IRQs on finishes the real debt return */
  oev_n=0;order_arm=true;
  assert(!i9100_emmc_boot_close(&owner)&&!owner);
  order_arm=false;require_order(1,1,1);
  assert(ad_parent_children()==1);quiet();
 }
 else if(!strcmp(sc,"close-fail-release")){args_on();
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  /* REAL parent_release fault: the native close completes fully (the
   * inner hold_put succeeds, the native object and its own parent debt
   * are gone, maps back to baseline), then the one real boot
   * parent_release is rejected at its real IRQ boundary. */
  prel_irq_off=true;catalogue_fail=1;oev_n=0;order_arm=true;
  int e=i9100_emmc_boot_open(1,&platform,wire,256,&owner);
  order_arm=false;prel_irq_off=false;
  assert(e&&owner);
  require_order(1,1,1); /* PREL attempted after a successful close */
  {int po=find_ev(O_PREL_OUT,0);assert(po>=0&&oevs[po].rc);}
  assert(m.maps==b_maps&&ad_parent_children()==2); /* root+borrow only */
  /* explicit close: native is already 0 -> the real PREL alone returns
   * the remaining borrow hold and frees the platform+owner. */
  oev_n=0;order_arm=true;
  assert(!i9100_emmc_boot_close(&owner)&&!owner);
  order_arm=false;require_order(0,0,1);
  assert(ad_parent_children()==1);quiet();
 }
 else if(!strcmp(sc,"irq-isr")){args_on();
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  attempt(source,&c);assert(!i9100_emmc_boot_encode(&c,wire));
  m.interrupts=false;
  assert(i9100_emmc_boot_open(1,&platform,wire,256,&owner)==I9100_EMMC_ARGUMENT&&!owner);
  m.interrupts=true;
  m.interrupt_context=true;
  assert(i9100_emmc_boot_open(1,&platform,wire,256,&owner)==I9100_EMMC_ARGUMENT&&!owner);
  m.interrupt_context=false;
  i9100_native_parent_hold h={0,0,0};
  m.interrupts=false;
  assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_ARGUMENT&&!h.owned);
  m.interrupts=true;m.interrupt_context=true;
  assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_ARGUMENT&&!h.owned);
  m.interrupt_context=false;
  assert(i9100_emmc_boot_open(0,&platform,wire,256,&owner)==I9100_EMMC_UNSUPPORTED);
  assert(i9100_emmc_boot_open(2,&platform,wire,256,&owner)==I9100_EMMC_ARGUMENT);
  assert(i9100_emmc_boot_open(1,0,wire,256,&owner)==I9100_EMMC_ARGUMENT);
  assert(ad_parent_children()==1);quiet();
 }
 else if(!strcmp(sc,"borrow-slot-qualification")){args_on();
  assert(!i9100_peripheral_parent_bootstrap(0));save_base();
  i9100_native_parent_hold h={0,0,0},bad={0,0,0};
  assert(i9100_peripheral_parent_borrow(0)==I9100_GPIO_ARGUMENT);
  assert(!i9100_peripheral_parent_borrow(&h)&&h.owned&&ad_parent_children()==2);
  assert(i9100_peripheral_parent_borrow(&h)==I9100_GPIO_ARGUMENT&&h.owned);
  bad.owned=1; /* forged pre-owned slot never passes qualification */
  assert(i9100_peripheral_parent_borrow(&bad)==I9100_GPIO_ARGUMENT);
  bad.owned=0;bad.self=(uintptr_t)&h; /* forged self mark */
  assert(i9100_peripheral_parent_borrow(&bad)==I9100_GPIO_ARGUMENT);
  assert(!i9100_peripheral_parent_release(&h)&&ad_parent_children()==1);
  assert(i9100_peripheral_parent_release(&h)==I9100_GPIO_ARGUMENT&&!h.owned);
  attempt(source,&c);quiet();
 }
 else if(!strcmp(sc,"register-root-off")){ /* rd not i9100-system: no parse. */
  attempt(source,&c);args_on();
  strcpy(root_arg,"disk0s1");assert(!i9100_emmc_root_selected());
  ios6i9100_register_emmc_boot(&platform);
  assert(!i9100_emmc_boot_diag[1]&&!ad_parent_owner()&&m.maps==0);
  quiet();
 }
 else if(!strcmp(sc,"register-gate")){ /* explicit 0 enabled. */
  attempt(source,&c);args_on();
  strcpy(root_arg,"*i9100-system");assert(i9100_emmc_root_selected());
  boot_enabled=0;ios6i9100_register_emmc_boot(&platform);
  assert(i9100_emmc_boot_diag[1]==D_FAILED&&i9100_emmc_boot_diag[3]==(uint32_t)I9100_EMMC_ARGUMENT);
  assert(!i9100_emmc_boot_diag[4]&&!ad_parent_owner()&&m.maps==0);quiet();
 }
 else if(!strcmp(sc,"register-gate-illegal")){
  attempt(source,&c);args_on();
  strcpy(root_arg,"*i9100-system");boot_enabled=7;
  ios6i9100_register_emmc_boot(&platform);
  assert(i9100_emmc_boot_diag[1]==D_FAILED&&!i9100_emmc_boot_diag[4]&&m.maps==0);quiet();
 }
 else if(!strcmp(sc,"register-no-contract")){ /* enabled but no DT property. */
  attempt(source,&c);args_on();
  strcpy(root_arg,"*i9100-system");boot_enabled=1;
  ios6i9100_register_emmc_boot(&platform);
  assert(i9100_emmc_boot_diag[1]==D_FAILED&&i9100_emmc_boot_diag[3]==(uint32_t)I9100_EMMC_ARGUMENT);
  assert(!i9100_emmc_boot_diag[4]&&m.maps==0);quiet();
 }
 else assert(!"unknown scenario");
 printf("PASS emmc-parent %s\n",sc);return 0;
}
