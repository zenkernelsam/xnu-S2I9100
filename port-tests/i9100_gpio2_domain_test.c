/* SPDX-License-Identifier: BSD-2-Clause
 * GPIO2 shared write-window model test: real i9100_gpio2_domain over a
 * fake GPIO2 bank backing. Two DISTINCT mapping cookies alias the same
 * physical bank storage (legacy alias RMW reproduces the lost-update
 * hazard outside the module); the shared-window case serializes both
 * adapters through ONE mutex and proves SD2-setup and ALS pin2 fields
 * coexist while neighbors stay. Every pointer carries real span/align/
 * end and parent-extent gates; the busy window spans all callbacks
 * including unlock and thread_ok.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "i9100_gpio2_domain.h"
struct mutex{unsigned held;};
struct view{
 uint32_t *virt;struct mutex *lock;int fail_lock,drop_write,irq_off;
 unsigned locks,unlocks,reads,writes,thread_checks;
 struct i9100_gpio2_domain *reenter;
 int reenter_done;
 struct i9100_gpio2_domain *hook;
 int hook_enable,hook_shutdown,hook_reset,hook_field;
 int hook_enable_r,hook_shutdown_r,hook_reset_r,hook_field_r;
};
static int vthread(void *c){struct view *v=c;v->thread_checks++;
 return v->irq_off?-9:0;}
static int vlock(void *c){struct view *v=c;v->locks++;
 if(v->fail_lock)return -7;
 if(v->lock->held)return -3;v->lock->held=1;return 0;}
static void vunlock(void *c){struct view *v=c;
 if(v->hook){
  struct i9100_gpio2_domain *h=v->hook;
  v->hook_shutdown_r=i9100_gpio2_domain_shutdown(h);
  v->hook_enable_r=i9100_gpio2_domain_enable(h,0);
  v->hook_reset_r=i9100_gpio2_domain_reset(h);
  v->hook_field_r=i9100_gpio2_domain_field(h,I9100_GDOM_W_ALS_PIN2,
   0x80U,0xf00U,0,NULL);
  v->hook=NULL;}
 v->unlocks++;v->lock->held=0;}
static uint32_t vread(void *c,unsigned off){struct view *v=c;v->reads++;
 return v->virt[off/4U];}
static void vwrite(void *c,unsigned off,uint32_t val){struct view *v=c;
 v->writes++;
 if(v->reenter&&!v->reenter_done){v->reenter_done=1;
  struct i9100_gdom_receipt rr;
  assert(i9100_gpio2_domain_field(v->reenter,I9100_GDOM_W_ALS_PIN2,
   0x80U,0xf00U,0,&rr)==I9100_GDOM_BUSY);}
 if(v->hook_enable){int e=i9100_gpio2_domain_enable(v->hook,0);
  v->hook_enable_r=e;v->hook_enable=0;v->hook=NULL;}
 if(!v->drop_write)v->virt[off/4U]=val;}
static const struct i9100_gdom_io io_template={
 0,vthread,vlock,vunlock,vread,vwrite};
static struct i9100_gdom_io mkio(struct view *v)
{struct i9100_gdom_io io=io_template;io.cookie=v;return io;}
static uint32_t backing[0x400];static struct view va,vb;
static struct mutex shared,own_a,own_b;
static void setup()
{
 memset(backing,0,sizeof(backing));
 memset(&va,0,sizeof(va));memset(&vb,0,sizeof(vb));
 memset(&shared,0,sizeof(shared));
 memset(&own_a,0,sizeof(own_a));memset(&own_b,0,sizeof(own_b));
 va.virt=backing;va.lock=&shared;
 vb.virt=backing;vb.lock=&shared;
}
static unsigned mmio(void){return va.reads+va.writes+vb.reads+vb.writes;}
/* A legal domain over the shared lock; parent = the view (covers the
 * cookie target) but NOT the io descriptor or the domain object. */
static int dom(struct i9100_gpio2_domain *d,struct i9100_gdom_io *io,
               struct view *v,unsigned eb,unsigned el,unsigned part)
{
 *io=mkio(v);
 memset(d,0,sizeof(*d));
 return i9100_gpio2_domain_init(d,io,v,sizeof(*v),eb,el,part);
}
static void t_arg()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 memset(&d,0,sizeof(d));
 io=mkio(&va);
 assert(i9100_gpio2_domain_init(NULL,&io,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 struct i9100_gdom_io bad=io;bad.lock=NULL;
 assert(i9100_gpio2_domain_init(&d,&bad,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 bad=io;bad.thread_ok=NULL;
 assert(i9100_gpio2_domain_init(&d,&bad,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 bad=io;bad.unlock=NULL;
 assert(i9100_gpio2_domain_init(&d,&bad,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 bad=io;bad.read32=NULL;
 assert(i9100_gpio2_domain_init(&d,&bad,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 bad=io;bad.write32=NULL;
 assert(i9100_gpio2_domain_init(&d,&bad,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 /* NULL cookie requires 0/0 parent */
 bad=io;bad.cookie=NULL;
 assert(i9100_gpio2_domain_init(&d,&bad,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_init(&d,&bad,NULL,0,0x80,0x30,1)==0);
 memset(&d,0,sizeof(d));
 /* cookie must be pointer-aligned and inside the declared parent */
 assert(i9100_gpio2_domain_init(&d,&io,(void*)((uintptr_t)&va+1),
        sizeof(va),0x80,0x30,1)==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_init(&d,&io,(char*)&va+sizeof(va)+16,
        32,0x80,0x30,1)==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_init(&d,&io,&va,4,0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 /* parent extent must not intersect d or the io descriptor (cookie
  * placed inside the intersecting parent so the gate is reached) */
 struct i9100_gdom_io io_d=io;io_d.cookie=(void*)((char*)&d+8);
 assert(i9100_gpio2_domain_init(&d,&io_d,&d,sizeof(d),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 struct i9100_gdom_io io_i=io;io_i.cookie=(void*)&io_i;
 assert(i9100_gpio2_domain_init(&d,&io_i,&io_i,32,0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 /* io descriptor must not overlap d */
 memset(&d,0,sizeof(d));
 struct i9100_gdom_io *inside=(struct i9100_gdom_io *)
  ((char*)&d+sizeof(d)-sizeof(io));
 assert(i9100_gpio2_domain_init(&d,inside,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 /* extent: exactly whole-bank or pair; partial/hole rejected */
 assert(i9100_gpio2_domain_init(&d,&io,&va,sizeof(va),0x84,0x10,1)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_init(&d,&io,&va,sizeof(va),0x80,0x08,1)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_init(&d,&io,&va,sizeof(va),0x90,0x10,1)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_init(&d,&io,&va,sizeof(va),0x80,0x20,1)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_init(&d,&io,&va,sizeof(va),0x70,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_init(&d,&io,&va,sizeof(va),0xa0,0x20,1)
        ==I9100_GDOM_ARGUMENT);
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 /* already-initialized object cannot be re-inited */
 assert(i9100_gpio2_domain_init(&d,&io,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 struct i9100_gdom_receipt r;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_COUNT,0x80,0xf00,0,&r)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x82,0xf00,0,&r)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,0,0,&r)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,0xf00,0xf000,&r)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0xc0,0xf00,0,&r)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_enable(NULL,1)==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_enable(&d,2)==I9100_GDOM_ARGUMENT);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_GT_I9100,0,0,NULL)
        ==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_status(&d,NULL)==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_shutdown(NULL)==I9100_GDOM_ARGUMENT);
 assert(mmio()==0&&va.thread_checks==0);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS ARG\n");
}
static void t_eval()
{
 struct i9100_gdom_eval e;
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_GT_I9100,
          I9100_GDOM_BANK_GPK2,I9100_GDOM_W_ALS_PIN2,&e)==0);
 assert(e.verdict==I9100_GDOM_V_COMPATIBLE&&e.peer_external);
 assert(e.masks[0]==0x00000f00U&&e.masks[1]==4U&&e.masks[2]==0x30U&&
        e.masks[3]==0x30U);
 assert(e.peer_masks[0]==0x0ffff0ffU&&e.peer_masks[2]==0x3fcfU);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_GT_I9100,
          I9100_GDOM_BANK_GPK3,I9100_GDOM_W_ALS_PIN2,&e)==0);
 assert(e.verdict==I9100_GDOM_V_COMPATIBLE&&e.peer_external);
 assert(e.peer_masks[1]==0x7bU);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_GT_I9100,
          I9100_GDOM_BANK_GPK2,I9100_GDOM_W_SD2_SETUP,&e)==0);
 assert(e.verdict==I9100_GDOM_V_COMPATIBLE&&e.masks[1]==0&&e.peer_external);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_GT_I9100,
          I9100_GDOM_BANK_GPK3,I9100_GDOM_W_SDIO3_SETUP,&e)==0);
 assert(e.verdict==I9100_GDOM_V_COMPATIBLE&&e.masks[1]==0x7bU);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_GT_I9100,
          I9100_GDOM_BANK_GPK3,I9100_GDOM_W_SD2_SETUP,&e)==0);
 assert(e.verdict==I9100_GDOM_V_UNKNOWN&&!e.masks[0]);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_GT_I9100,
          I9100_GDOM_BANK_GPK2,I9100_GDOM_W_SDIO3_SETUP,&e)==0);
 assert(e.verdict==I9100_GDOM_V_UNKNOWN);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_INTERNAL_CD,
          I9100_GDOM_BANK_GPK2,I9100_GDOM_W_ALS_PIN2,&e)==0);
 assert(e.verdict==I9100_GDOM_V_NEEDS_SERIALIZATION);
 assert(e.peer_masks[0]&0x00000f00U);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_INTERNAL_CD,
          I9100_GDOM_BANK_GPK2,I9100_GDOM_W_SD2_SETUP,&e)==0);
 assert(e.verdict==I9100_GDOM_V_NEEDS_SERIALIZATION&&e.masks[0]&0xf00U);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_U1_NA,
          I9100_GDOM_BANK_GPK2,I9100_GDOM_W_ALS_PIN2,&e)==0);
 assert(e.verdict==I9100_GDOM_V_UNKNOWN);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_WIDTH8,
          I9100_GDOM_BANK_GPK3,I9100_GDOM_W_SDIO3_SETUP,&e)==0);
 assert(e.verdict==I9100_GDOM_V_UNKNOWN);
 assert(i9100_gdom_eval(9,I9100_GDOM_BANK_GPK2,I9100_GDOM_W_ALS_PIN2,&e)
        ==0);
 assert(e.verdict==I9100_GDOM_V_UNKNOWN);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_GT_I9100,7,
          I9100_GDOM_W_ALS_PIN2,&e)==0);
 assert(e.verdict==I9100_GDOM_V_UNKNOWN);
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_GT_I9100,
          I9100_GDOM_BANK_GPK2,I9100_GDOM_W_COUNT,&e)==0);
 assert(e.verdict==I9100_GDOM_V_UNKNOWN);
 printf("PASS EVAL\n");
}
static void t_disabled()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 struct i9100_gdom_receipt r;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,0xf00,0,&r)
        ==I9100_GDOM_DISABLED);
 assert(va.locks==0&&va.reads==0&&va.writes==0&&va.thread_checks==0);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS DISABLED\n");
}
static void t_busy_lock()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 va.fail_lock=1;
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 struct i9100_gdom_receipt r;memset(&r,0xa5,sizeof(r));
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,0xf00,0,&r)
        ==I9100_GDOM_BUSY);
 assert(va.locks==1&&va.thread_checks==1&&va.reads==0&&va.writes==0);
 assert(r.offset==0xa5a5a5a5U);
 assert(d.last.offset==0);
 va.fail_lock=0;
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS BUSY_LOCK\n");
}
static void t_cookie_span()
{
 /* The cookie is a pointer-sized word before it is a parent member:
  * its own exclusive end must not wrap, then it must lie fully inside
  * the validated parent by a difference test. A cookie whose end
  * wraps can never be inside a valid (non-wrapping) parent. */
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 memset(&d,0,sizeof(d));io=mkio(&va);
 /* codex case: valid parent high in the address space, cookie at
  * MAX-7 outside the parent with a wrapping cookie+8 */
 {
  uintptr_t parent=UINTPTR_MAX-(sizeof(void*)*4U-1U);
  uintptr_t cookie=UINTPTR_MAX-(sizeof(void*)-1U);
  struct i9100_gdom_io hi=io;hi.cookie=(void*)cookie;
  assert(i9100_gpio2_domain_init(&d,&hi,(void*)parent,
         (unsigned)(sizeof(void*)*2U),0x80,0x30,1)
         ==I9100_GDOM_ARGUMENT);
 }
 /* cookie just past the parent end (aligned, no wrap) */
 {
  struct i9100_gdom_io past=io;
  past.cookie=(void*)((char*)&va+sizeof(va));
  assert(i9100_gpio2_domain_init(&d,&past,&va,sizeof(va),
         0x80,0x30,1)==I9100_GDOM_ARGUMENT);
 }
 /* cookie inside the parent but its word crosses the parent tail */
 {
  struct i9100_gdom_io tail=io;
  tail.cookie=(void*)((char*)&va+sizeof(va)-4U);
  assert(i9100_gpio2_domain_init(&d,&tail,&va,sizeof(va),
         0x80,0x30,1)==I9100_GDOM_ARGUMENT);
 }
 /* parent shorter than one pointer word cannot cover any cookie */
 assert(i9100_gpio2_domain_init(&d,&io,&va,4,0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 /* legal boundaries: cookie at parent base AND at parent end minus
  * one word both include fully */
 {
  struct i9100_gdom_io tail=io;
  tail.cookie=(void*)((char*)&va+sizeof(va)-sizeof(void*));
  assert(i9100_gpio2_domain_init(&d,&tail,&va,sizeof(va),
         0x80,0x30,1)==0);
  assert(i9100_gpio2_domain_shutdown(&d)==0);
 }
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);          /* cookie at base */
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 /* NULL cookie still requires exact 0/0 */
 {
  struct i9100_gdom_io none=io;none.cookie=NULL;
  assert(i9100_gpio2_domain_init(&d,&none,NULL,0,0x80,0x30,1)==0);
  assert(i9100_gpio2_domain_shutdown(&d)==0);
  assert(i9100_gpio2_domain_init(&d,&none,&va,sizeof(va),
         0x80,0x30,1)==I9100_GDOM_ARGUMENT);
 }
 assert(va.thread_checks==0&&mmio()==0);
 printf("PASS COOKIE_SPAN\n");
}
static void t_irq_off()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 va.irq_off=1;
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 struct i9100_gdom_receipt r;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,&r)==I9100_GDOM_BUSY);
 /* IRQ-off refused before the lock: one thread check, zero lock/MMU */
 assert(va.thread_checks==1&&va.locks==0&&va.reads==0&&va.writes==0);
 va.irq_off=0;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,&r)==0);
 assert(va.thread_checks==2&&va.locks==1);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS IRQ_OFF\n");
}
static void t_lost_update()
{
 /* Legacy alias RMW with NO shared lock: two views of the same bank
  * storage interleave read-modify-write and the earlier writer's
  * fields are silently lost. Model-only hazard reproduction; the
  * module is not involved in these writes. */
 backing[0x80/4]=0;
 uint32_t *view_a=backing,*view_b=backing;
 uint32_t a=view_a[0x80/4],b=view_b[0x80/4];
 a=(a&~0x0ffff0ffU)|0x02222022U;                 /* SD2 setup fields */
 b=(b&~0x00000f00U)|0x0U;                        /* ALS pin2 input   */
 view_a[0x80/4]=a;view_b[0x80/4]=b;              /* B stale write-back */
 assert((backing[0x80/4]&0x0ffff0ffU)!=0x02222022U);
 assert(backing[0x80/4]==0);
 /* The reverse order shows the symmetric hazard on pin2. */
 backing[0x80/4]=0;
 b=(view_b[0x80/4]&~0x00000f00U)|0x00000f00U;    /* ALS drives field */
 a=(view_a[0x80/4]&~0x0ffff0ffU)|0x02222022U;
 view_b[0x80/4]=b;view_a[0x80/4]=a;
 assert((backing[0x80/4]&0x00000f00U)!=0x00000f00U);
 printf("PASS LOST_UPDATE\n");
}
static void t_shared_window()
{
 struct i9100_gpio2_domain da,db;
 struct i9100_gdom_io ioa,iob;
 assert(dom(&da,&ioa,&va,0x80,0x30,1)==0);
 assert(dom(&db,&iob,&vb,0x80,0x30,2)==0);
 assert(i9100_gpio2_domain_enable(&da,1)==0);
 assert(i9100_gpio2_domain_enable(&db,1)==0);
 struct i9100_gdom_receipt r;
 for(unsigned i=0x80/4;i<0x90/4;i++)backing[i]=0xffffffffU;
                                                  /* SBOOT inheritance */
 assert(i9100_gpio2_domain_field(&da,I9100_GDOM_W_SD2_SETUP,0x80,
        0x0ffff0ffU,0x02222022U,&r)==0);
 assert(r.prior==0xffffffffU&&r.write_issued&&!r.terminal);
 assert((backing[0x80/4]&0x0ffff0ffU)==0x02222022U);
 /* adapter B inside A's window: the same shared mutex BUSYs it */
 va.reenter=&db;va.reenter_done=0;
 assert(i9100_gpio2_domain_field(&da,I9100_GDOM_W_SD2_SETUP,0x88,
        0x3fcfU,0x3fcfU,&r)==0);
 assert(va.reenter_done&&shared.held==0);
 va.reenter=NULL;
 assert(i9100_gpio2_domain_field(&db,I9100_GDOM_W_ALS_PIN2,0x80,
        0x00000f00U,0x0U,&r)==0);
 assert((backing[0x80/4]&0x0ffff0ffU)==0x02222022U);
 assert((backing[0x80/4]&0x00000f00U)==0U);
 assert(i9100_gpio2_domain_field(&db,I9100_GDOM_W_ALS_PIN2,0x88,
        0x30U,0x10U,&r)==0);                      /* pull-up pin2 */
 assert((backing[0x88/4]&0x3fcfU)==0x3fcfU);     /* SD2 PUD intact */
 assert((backing[0x88/4]&0x30U)==0x10U);
 assert(backing[0x84/4]==0xffffffffU);           /* DAT untouched */
 assert(backing[0x8c/4]==0xffffffffU);           /* DRV untouched */
 /* second mapping (vb) is an independent adapter on the same bank */
 assert(i9100_gpio2_domain_field(&db,I9100_GDOM_W_SDIO3_SETUP,0xa0,
        0x0ffff0ffU,0x02222022U,&r)==0);
 assert((backing[0xa0/4]&0x0ffff0ffU)==0x02222022U);
 struct i9100_gdom_status s;
 assert(i9100_gpio2_domain_status(&da,&s)==0);
 assert(s.participant==1&&s.ops==2&&!s.faulted&&s.last.offset==0x88);
 assert(i9100_gpio2_domain_shutdown(&da)==0);
 assert(i9100_gpio2_domain_shutdown(&db)==0);
 printf("PASS SHARED_WINDOW\n");
}
static void t_readback_fail()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 va.drop_write=1;
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 struct i9100_gdom_receipt r;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,&r)==I9100_GDOM_IO);
 assert(r.write_issued&&r.terminal&&r.read_back==0);
 assert(r.mask==0xf00U&&r.value==0x100U);
 assert(d.faulted&&d.last.write_issued&&d.last.terminal);
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,&r)==I9100_GDOM_STATE);
 unsigned reads=va.reads,writes=va.writes;
 assert(va.reads==reads&&va.writes==writes);
 assert(i9100_gpio2_domain_enable(&d,1)==I9100_GDOM_STATE);
 assert(i9100_gpio2_domain_reset(&d)==I9100_GDOM_STATE);
 assert(i9100_gpio2_domain_enable(&d,0)==0);
 assert(i9100_gpio2_domain_reset(&d)==0);
 assert(!d.faulted&&d.last.offset==0);
 va.drop_write=0;
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,&r)==0);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS READBACK_FAIL\n");
}
static void t_reentry()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 va.reenter=&d;va.reenter_done=0;
 unsigned locks0=va.locks;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_SD2_SETUP,0x80,
        0x0ffff0ffU,0x02222022U,NULL)==0);
 assert(va.reenter_done&&va.locks==locks0+1);
 va.reenter=NULL;
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS REENTRY\n");
}
static void t_unlock_reentry()
{
 /* in_window must span the WHOLE callback sequence including unlock:
  * an unlock hook that tears down/mutates the object must get BUSY on
  * every entry and the outer field must still complete and return. */
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 va.hook=&d;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,NULL)==0);
 assert(va.hook_shutdown_r==I9100_GDOM_BUSY&&
        va.hook_enable_r==I9100_GDOM_BUSY&&
        va.hook_reset_r==I9100_GDOM_BUSY&&
        va.hook_field_r==I9100_GDOM_BUSY);
 assert(!va.hook);
 /* object survived: domain intact, receipt recorded, fields set */
 assert(d.self&&d.io.lock&&d.last.offset==0x80U&&d.last.write_issued);
 assert(backing[0x80/4]==0x100U);
 struct i9100_gdom_status s;
 assert(i9100_gpio2_domain_status(&d,&s)==0&&s.ops==1);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS UNLOCK_REENTRY\n");
}
static void t_close_busy()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 va.hook_enable=1;va.hook=&d;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,NULL)==0);
 assert(va.hook_enable_r==I9100_GDOM_BUSY);
 assert(!va.hook);
 assert(i9100_gpio2_domain_enable(&d,0)==0);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 struct i9100_gdom_receipt r;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0,&r)==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_enable(&d,1)==I9100_GDOM_ARGUMENT);
 printf("PASS CLOSE_BUSY\n");
}
static void t_extent()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 /* whole-bank extent only: GPK3 ops outside a GPK2 extent */
 assert(dom(&d,&io,&va,0x80,0x10,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 struct i9100_gdom_receipt r;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0xa0,
        0xf00U,0,&r)==I9100_GDOM_ARGUMENT);
 assert(mmio()==0);
 /* 0x90 sits in the hole between banks: never a valid word */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x90,
        0xf00U,0,&r)==I9100_GDOM_ARGUMENT);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 assert(dom(&d,&io,&va,0xa0,0x10,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0xa0,
        0xf00U,0x100U,&r)==0);
 assert(backing[0xa0/4]==0x100U);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS EXTENT\n");
}
static void t_unknown_mask()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 struct i9100_gdom_receipt r;
 /* SD2 has no registered GPK3 fields (width8 neighbor write denied) */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_SD2_SETUP,0xa0,
        0x0fff0000U,0,&r)==I9100_GDOM_UNKNOWN);
 /* bank reserved pin-7 CON field is outside every contract */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_SD2_SETUP,0x80,
        0xf0000000U,0,&r)==I9100_GDOM_UNKNOWN);
 /* unknown word inside the extent (gap between banks) */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x94,
        0xf00U,0,&r)==I9100_GDOM_UNKNOWN);
 /* mask partially outside the owned cell */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0x0000ff00U,0,&r)==I9100_GDOM_UNKNOWN);
 /* SDIO3 DAT owned mask accepts its own subset only */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_SDIO3_SETUP,0xa4,
        0x80U,0,&r)==I9100_GDOM_UNKNOWN);
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_SDIO3_SETUP,0xa4,
        0x7bU,0x22U,&r)==0);
 assert(mmio()==3);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS UNKNOWN_MASK\n");
}
static void t_span_alias()
{
 /* Every real pointer carries a type-align/exclusive-end span check
  * and a parent/domain/io-descriptor intersection gate, verified
  * BEFORE any dereference or callback - a +1 misaligned domain, io
  * descriptor, receipt, status or eval output, a wrap-around extent
  * and output objects inside the cookie parent all refuse without
  * touching state. */
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 /* +1 misaligned d: ARG before dereference (UBSAN-safe) */
 assert(i9100_gpio2_domain_init((struct i9100_gpio2_domain *)
        ((char*)&d+1),&io,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 /* +1 misaligned io descriptor */
 memset(&d,0,sizeof(d));
 io=mkio(&va);
 assert(i9100_gpio2_domain_init(&d,(struct i9100_gdom_io *)
        ((char*)&io+1),&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 /* io descriptor overlapping d (partial cover) */
 struct i9100_gdom_io *partial=(struct i9100_gdom_io *)
  ((char*)&d+sizeof(d)/2);
 assert(i9100_gpio2_domain_init(&d,partial,&va,sizeof(va),0x80,0x30,1)
        ==I9100_GDOM_ARGUMENT);
 /* parent extent wrap-around: base+len overflows */
 assert(i9100_gpio2_domain_init(&d,&io,(void*)(~(uintptr_t)0-0x20U),
        0x40,0x80,0x30,1)==I9100_GDOM_ARGUMENT);
 /* legal domain now */
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 unsigned char dsnap[sizeof(d)];memcpy(dsnap,&d,sizeof(d));
 struct i9100_gdom_receipt r;memset(&r,0xa5,sizeof(r));
 /* +1 misaligned receipt */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,(struct i9100_gdom_receipt*)((char*)&r+1))
        ==I9100_GDOM_ARGUMENT);
 /* receipt aliasing the domain object itself */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,(struct i9100_gdom_receipt*)&d)
        ==I9100_GDOM_ARGUMENT);
 /* receipt inside the declared cookie parent (the view) */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,(struct i9100_gdom_receipt*)&va)
        ==I9100_GDOM_ARGUMENT);
 /* receipt overlapping the caller's io descriptor */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,(struct i9100_gdom_receipt*)&io)
        ==I9100_GDOM_ARGUMENT);
 /* none of the rejects issued a callback or wrote the poisoned out */
 assert(va.thread_checks==0&&va.locks==0&&mmio()==0);
 assert(r.offset==0xa5a5a5a5U);
 struct i9100_gdom_status s;memset(&s,0xa5,sizeof(s));
 /* +1 misaligned status out */
 assert(i9100_gpio2_domain_status(&d,(struct i9100_gdom_status*)
        ((char*)&s+1))==I9100_GDOM_ARGUMENT);
 /* status out aliasing the domain */
 assert(i9100_gpio2_domain_status(&d,(struct i9100_gdom_status*)&d)
        ==I9100_GDOM_ARGUMENT);
 /* status out inside the cookie parent */
 assert(i9100_gpio2_domain_status(&d,(struct i9100_gdom_status*)&va)
        ==I9100_GDOM_ARGUMENT);
 assert(s.enabled==0xa5a5a5a5U);
 /* +1 misaligned eval out */
 struct i9100_gdom_eval e;memset(&e,0xa5,sizeof(e));
 assert(i9100_gdom_eval(I9100_GDOM_PROFILE_GT_I9100,0,0,
        (struct i9100_gdom_eval*)((char*)&e+1))
        ==I9100_GDOM_ARGUMENT);
 assert(e.masks[0]==0xa5a5a5a5U);
 /* every rejected call left the live object byte-identical */
 assert(memcmp(dsnap,&d,sizeof(d))==0);
 /* the domain itself is still fully functional afterwards */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,&r)==0&&r.value==0x100U);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS SPAN_ALIAS\n");
}
static void t_output_alias()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 struct i9100_gdom_receipt r;memset(&r,0xa5,sizeof(r));
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0xc0,
        0xf00U,0,&r)==I9100_GDOM_ARGUMENT);
 assert(r.offset==0xa5a5a5a5U);                 /* ARG never publishes */
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,&r)==0);
 assert(r.offset==0x80U&&r.write_issued&&!r.terminal);
 assert(memcmp(&r,&d.last,sizeof(r))==0);        /* independent copy */
 struct i9100_gdom_status s;
 assert(i9100_gpio2_domain_status(&d,&s)==0);
 assert(memcmp(&s.last,&r,sizeof(r))==0&&s.ops==1);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS OUTPUT_ALIAS\n");
}
static void t_stop_no_writes()
{
 struct i9100_gpio2_domain d;struct i9100_gdom_io io;
 assert(dom(&d,&io,&va,0x80,0x30,1)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x100U,NULL)==0);
 unsigned w0=va.writes+vb.writes;
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 assert(va.writes+vb.writes==w0);               /* zero writes after stop */
 /* re-init on the same object works after bounded shutdown */
 assert(dom(&d,&io,&va,0x80,0x30,7)==0);
 assert(i9100_gpio2_domain_enable(&d,1)==0);
 struct i9100_gdom_receipt r;
 assert(i9100_gpio2_domain_field(&d,I9100_GDOM_W_ALS_PIN2,0x80,
        0xf00U,0x300U,&r)==0);
 assert(d.participant==7);
 assert(i9100_gpio2_domain_shutdown(&d)==0);
 printf("PASS STOP_NO_WRITES\n");
}
int main()
{
 setup();t_arg();
 setup();t_eval();
 setup();t_disabled();
 setup();t_busy_lock();
 setup();t_cookie_span();
 setup();t_irq_off();
 setup();t_lost_update();
 setup();t_shared_window();
 setup();t_readback_fail();
 setup();t_reentry();
 setup();t_unlock_reentry();
 setup();t_close_busy();
 setup();t_extent();
 setup();t_unknown_mask();
 setup();t_span_alias();
 setup();t_output_alias();
 setup();t_stop_no_writes();
 printf("i9100_gpio2_domain_test OK\n");
 return 0;
}
