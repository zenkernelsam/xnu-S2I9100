/* SPDX-License-Identifier: BSD-2-Clause */
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_gpio_view_native.h"
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_gpio_view_native.h" /* C++ double include */
#include "i9100_native_parent_model.h"
#include <string.h>
/* The facade is an MMIO/store model, not an I2C electrical model: these
 * groups verify the export contract, extents, liveness and real reserved
 * bank claims only - no electrical/transaction labels are claimed. */
static void happy()
{
 setup();i9100_peripheral_native *c=parent();i9100_native_parent_hold h={};i9100_gpio_view v;
 unsigned before=barriers;
 assert(!i9100_peripheral_native_hold_get(c,&h));
 assert(!i9100_gpio_view_native_export(&h,&v));
 assert(v.broker==&c->gpio&&v.broker==(struct i9100_gpio_broker *)i9100_peripheral_native_gpio(c));
 assert(v.broker_base==(uintptr_t)&c->gpio&&v.broker_bytes==sizeof(c->gpio));
 assert(v.broker_io_base==(uintptr_t)c&&v.broker_io_bytes==sizeof(*c));
 assert(v.cookie==(void *)c&&v.cookie_base==(uintptr_t)c&&v.cookie_bytes==sizeof(*c));
 assert(v.now_ns==time_ns&&v.delay_us==pause_us&&v.broker->io.cookie==c);
 assert(c->children==1U);
 i9100_gpio_view second;assert(!i9100_gpio_view_native_export(&h,&second)&&c->children==1U);
 assert(second.broker==v.broker&&second.broker_io_base==v.broker_io_base&&second.broker_io_bytes==v.broker_io_bytes);
 assert(barriers==before);
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!active_allocations);
}
static void disabled0()
{
 setup();i9100_peripheral_native *c=0;
 assert(i9100_peripheral_native_create(0,&c)==I9100_GPIO_DISABLED&&!c&&!active_allocations);
}
static void cold_inputs()
{
 setup();i9100_peripheral_native *c=parent();i9100_native_parent_hold h={};i9100_gpio_view v;
 uint8_t snapshot[sizeof(v)];
 assert(!i9100_peripheral_native_hold_get(c,&h));
 memset(&v,0xa5,sizeof(v));memcpy(snapshot,&v,sizeof(v));
 assert(i9100_gpio_view_native_export(0,&v)==I9100_GPIO_ARGUMENT&&!memcmp(&v,snapshot,sizeof(v)));
 assert(i9100_gpio_view_native_export(&h,0)==I9100_GPIO_ARGUMENT);
 i9100_native_parent_hold cold={};cold.self=(uintptr_t)&cold;
 assert(i9100_gpio_view_native_export(&cold,&v)==I9100_GPIO_ARGUMENT&&!memcmp(&v,snapshot,sizeof(v)));
 i9100_native_parent_hold noctx=h;noctx.context=0;
 assert(i9100_gpio_view_native_export(&noctx,&v)==I9100_GPIO_ARGUMENT&&!memcmp(&v,snapshot,sizeof(v)));
 i9100_native_parent_hold badself=h;badself.self++;
 assert(i9100_gpio_view_native_export(&badself,&v)==I9100_GPIO_ARGUMENT&&!memcmp(&v,snapshot,sizeof(v)));
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!active_allocations);
}
static void copied_put()
{
 setup();i9100_peripheral_native *c=parent();i9100_native_parent_hold h={};i9100_gpio_view v;
 assert(!i9100_peripheral_native_hold_get(c,&h));
 i9100_native_parent_hold copy;memcpy(&copy,&h,sizeof(copy));
 assert(i9100_gpio_view_native_export(&copy,&v)==I9100_GPIO_ARGUMENT);
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(i9100_gpio_view_native_export(&h,&v)==I9100_GPIO_ARGUMENT);
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!active_allocations);
}
static void spans()
{
 setup();i9100_peripheral_native *c=parent();i9100_native_parent_hold h={};i9100_gpio_view v;
 assert(!i9100_peripheral_native_hold_get(c,&h));
 /* Misaligned and exclusive-end-wrapping pointers are rejected by the
  * span checks before any typed dereference. */
 i9100_native_parent_hold *mis_h=(i9100_native_parent_hold *)((char *)&h+1U);
 assert(i9100_gpio_view_native_export(mis_h,&v)==I9100_GPIO_ARGUMENT);
 i9100_gpio_view *mis_v=(i9100_gpio_view *)((char *)&v+1U);
 assert(i9100_gpio_view_native_export(&h,mis_v)==I9100_GPIO_ARGUMENT);
 i9100_native_parent_hold *wrap_h=(i9100_native_parent_hold *)(~(uintptr_t)0-8U);
 assert(i9100_gpio_view_native_export(wrap_h,&v)==I9100_GPIO_ARGUMENT);
 i9100_gpio_view *wrap_v=(i9100_gpio_view *)(~(uintptr_t)0-16U);
 assert(i9100_gpio_view_native_export(&h,wrap_v)==I9100_GPIO_ARGUMENT);
 /* A corrupted context pointer is rejected on its own natural alignment
  * or exclusive end before any member read. */
 i9100_peripheral_native *real=h.context;
 h.context=(i9100_peripheral_native *)((char *)real+1U);
 assert(i9100_gpio_view_native_export(&h,&v)==I9100_GPIO_ARGUMENT);
 h.context=(i9100_peripheral_native *)(~(uintptr_t)0-16U);
 assert(i9100_gpio_view_native_export(&h,&v)==I9100_GPIO_ARGUMENT);
 h.context=real;
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!active_allocations);
}
static void aliases()
{
 setup();i9100_peripheral_native *c=parent();i9100_native_parent_hold h={};i9100_gpio_view v;
 assert(!i9100_peripheral_native_hold_get(c,&h));
 /* Any byte intersection between hold, out and the full private context
  * is rejected; a parent-tail hold fails before context use. */
 i9100_native_parent_hold *tail=(i9100_native_parent_hold *)((char *)c+8U);
 assert(i9100_gpio_view_native_export(tail,&v)==I9100_GPIO_ARGUMENT);
 i9100_gpio_view *in_ctx=(i9100_gpio_view *)c;
 assert(i9100_gpio_view_native_export(&h,in_ctx)==I9100_GPIO_ARGUMENT);
 assert(i9100_gpio_view_native_export(&h,(i9100_gpio_view *)&h)==I9100_GPIO_ARGUMENT);
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!active_allocations);
}
static void irq_off()
{
 setup();i9100_peripheral_native *c=parent();i9100_native_parent_hold h={};i9100_gpio_view v;
 uint8_t snapshot[sizeof(v)];
 assert(!i9100_peripheral_native_hold_get(c,&h));
 memset(&v,0x5a,sizeof(v));memcpy(snapshot,&v,sizeof(v));
 assert(ml_set_interrupts_enabled(0)==1);
 assert(i9100_gpio_view_native_export(&h,&v)==I9100_GPIO_ARGUMENT&&!memcmp(&v,snapshot,sizeof(v)));
 assert(ml_set_interrupts_enabled(1)==0);
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!active_allocations);
}
static void lifecycle_destroy()
{
 setup();i9100_peripheral_native *c=parent();i9100_native_parent_hold h={};i9100_gpio_view v;
 assert(!i9100_peripheral_native_hold_get(c,&h));
 assert(!i9100_gpio_view_native_export(&h,&v));
 assert(i9100_peripheral_native_destroy(&c)==I9100_GPIO_BUSY&&c&&c->children==1U);
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!active_allocations);
}
static void alloc_fail()
{
 setup();i9100_peripheral_native *c=0;fail_alloc=2U;
 assert(i9100_peripheral_native_create(1,&c)==I9100_GPIO_BUSY&&!c&&!active_allocations);
 setup();fail_alloc=1U;
 assert(i9100_peripheral_native_create(1,&c)==I9100_GPIO_BUSY&&!c&&!active_allocations);
}
static void timing_and_locks()
{
 setup();i9100_peripheral_native *c=parent();i9100_native_parent_hold h={};i9100_gpio_view v;
 assert(!i9100_peripheral_native_hold_get(c,&h));
 assert(!i9100_gpio_view_native_export(&h,&v));
 /* now_ns may legally return 0; values follow the real model clock. */
 ns=0;assert(v.now_ns(v.cookie)==0U);
 ns=777;assert(v.now_ns(v.cookie)==777U);
 assert(!v.delay_us(v.cookie,0)&&!v.delay_us(v.cookie,100000U));
 uint64_t mark=ns;assert(v.delay_us(v.cookie,100001U)&&ns==mark);
 assert(ml_set_interrupts_enabled(0)==1);
 assert(v.delay_us(v.cookie,100)&&ns==mark);
 assert(ml_set_interrupts_enabled(1)==0);
 /* A (caller lock) is observably distinct from B (broker gpio_lock):
  * B held through the broker io lock while A still acquires. */
 IOLock *a=IOLockAlloc();assert(a);
 assert(!v.broker->io.lock(v.broker->io.cookie));
 assert(IOLockTryLock(a));v.broker->io.unlock(v.broker->io.cookie);
 IOLockUnlock(a);IOLockFree(a);
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!active_allocations);
}
static void reserved_claim()
{
 setup();i9100_peripheral_native *c=parent();i9100_native_parent_hold h={};i9100_gpio_view v;
 assert(!i9100_peripheral_native_hold_get(c,&h));
 assert(!i9100_gpio_view_native_export(&h,&v));
 unsigned before=barriers;
 i9100_gpio_lease lease={};
 assert(i9100_gpio_claim(v.broker,I9100_GPK2,(1U<<2),&lease)==I9100_GPIO_RESERVED&&!lease.active);
 assert(i9100_gpio_claim(v.broker,I9100_GPK2,(1U<<5),&lease)==I9100_GPIO_RESERVED&&!lease.active);
 assert(barriers==before);
 assert(!i9100_peripheral_native_hold_put(&h));
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!active_allocations);
}
static void preflight()
{
 setup();i9100_peripheral_native *c=parent();i9100_native_parent_hold h={};i9100_gpio_view v;
 uint8_t snap[sizeof(*c)];memcpy(snap,c,sizeof(*c));
 /* Pure parent-domain preflight, callable with or without a hold:
  * every malformed parent/span is refused before any touch; a legal
  * span outside the object passes; zero MMIO/alloc/hold/side effect. */
 unsigned b0=barriers;
 assert(i9100_peripheral_native_span_check(0,&v,4)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_span_check(c,0,4)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_span_check(c,&v,0)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_span_check((i9100_peripheral_native *)((char *)c+1),&v,4)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_span_check((i9100_peripheral_native *)(~(uintptr_t)0-8U),&v,4)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_span_check(c,(void *)(~(uintptr_t)0-2U),8)==I9100_GPIO_ARGUMENT);
 /* inside or partially crossing the real parent domain: refused */
 assert(i9100_peripheral_native_span_check(c,&c->uart.owner,sizeof(void *))==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_span_check(c,(char *)c+4U,4)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_span_check(c,(char *)c+sizeof(*c)-2U,4)==I9100_GPIO_ARGUMENT);
 assert(i9100_peripheral_native_span_check(c,c,sizeof(*c))==I9100_GPIO_ARGUMENT);
 /* legal spans fully outside the parent: pass; arg alignment is the
  * caller's own business, not the preflight's */
 assert(!i9100_peripheral_native_span_check(c,&v,sizeof(v)));
 assert(!i9100_peripheral_native_span_check(c,(char *)&v+1U,3));
 assert(barriers==b0&&!memcmp(snap,c,sizeof(*c))&&c->children==0);
 /* the result is identical whether or not a hold is live */
 assert(!i9100_peripheral_native_hold_get(c,&h)&&c->children==1U);
 assert(i9100_peripheral_native_span_check(c,&c->clocks,4)==I9100_GPIO_ARGUMENT);
 assert(!i9100_peripheral_native_span_check(c,&h,sizeof(h)));
 assert(ml_set_interrupts_enabled(0)==1);
 assert(i9100_peripheral_native_span_check(c,&v,sizeof(v))==I9100_GPIO_ARGUMENT);
 assert(ml_set_interrupts_enabled(1)==0);
 assert(barriers==b0);
 assert(!i9100_peripheral_native_hold_put(&h));
 /* hold_get/put legitimately touched children; every other byte proves
  * the preflight itself wrote nothing */
 assert(!memcmp(snap,c,sizeof(*c))&&c->children==0);
 assert(!i9100_peripheral_native_destroy(&c)&&!c&&!active_allocations);
}
int main()
{
 happy();puts("PASS happy");
 preflight();puts("PASS preflight");
 disabled0();puts("PASS disabled0");
 cold_inputs();puts("PASS cold_inputs");
 copied_put();puts("PASS copied_put");
 spans();puts("PASS spans");
 aliases();puts("PASS aliases");
 irq_off();puts("PASS irq_off");
 lifecycle_destroy();puts("PASS lifecycle_destroy");
 alloc_fail();puts("PASS alloc_fail");
 timing_and_locks();puts("PASS timing_and_locks");
 reserved_claim();puts("PASS reserved_claim");
 puts("i9100_gpio_view_native_test OK");return 0;
}
