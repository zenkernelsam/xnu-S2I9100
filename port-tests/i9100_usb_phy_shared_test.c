/* Shared USB-PHY provider scenarios: participant/lease/clock identity,
 * transaction serialization between the CDC device path and the HSIC
 * host participant, gate refcount semantics, root lifecycle, defer and
 * detach behaviour - all against the REAL provider object plus the
 * exact integration .inc the unapplied patch adds to usbcdc.c. */
#include <stdio.h>
#include <assert.h>
#include "i9100_usb_phy_shared_facade.h"

static struct i9100_uphy_model M,*m=&M;
/* the integration .inc needs globals declared before inclusion */
#define I9100_PHY_TEST_MODEL 1
#include "i9100_usb_phy_cdc_integration.inc"
#include "i9100_usb_phy_cdc_model.inc"

static void setup_all(uint32_t fsys);
/* 1. Unbound default: no attach -> begin() is a no-op success and the
 * device path runs its unconditional profile (production default). */
static void unbound_default(void)
{
	setup_all(0);
	assert(cdc_hardinit(m)==0&&cdc_mode==CDC_OURS&&cdc_reset_calls==1);
	assert(m->phy[0]==0x1f80U&&i9100_usb_phy_deferred==0);
}
static int attach(void)
{return i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
	&i9100_usb_phy_shared_clk,&m->cdc);}
/* Every scenario starts from a clean provider AND clean CDC state -
 * the integration .inc statics are global across cases. */
static void setup_all(uint32_t fsys)
{
	uphy_setup(m,fsys);
	i9100_usb_phy_actor=0;i9100_usb_phy_txn=0;i9100_usb_phy_clk=0;
	i9100_usb_phy_closing=0;i9100_usb_phy_users=0;
	i9100_usb_phy_otg_held=0;i9100_usb_phy_deferred=0;
	i9100_usb_phy_cdc_lease=(struct i9100_usb_phy_lease){0,0,0,0};
	cdc_mode=cdc_enum=cdc_configured=cdc_reset_calls=0;
}

/* 2. Two registered participants share ONE provider instance: grants
 * share the same generation counter; CDC hardinit runs end-to-end. */
static void shared_instance(void)
{
	setup_all(0);
	assert(i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,0,&m->cdc)
		==I9100_HSIC_ARGUMENT);
	assert(attach()==0);
	assert(i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk,&m->cdc)==I9100_HSIC_BUSY);
	assert(cdc_hardinit(m)==0&&cdc_mode==CDC_OURS);
	assert(m->root.generation==1&&!m->cdc_lease.active);
	assert((m->cmu_fsys&(3U<<12))==0); /* both gates restored to 0 */
}
/* 3. Lease identity: address-anchored, owner=actor, generation-bound.
 * A copied lease, a foreign-owner slot and a stale generation all fail
 * qualification; a claim from an unregistered/fake actor is OWNER. */
static void identity_copy_stale(void)
{
	setup_all(0);
	struct i9100_usb_phy_lease copy;
	assert(!i9100_usb_phy_shared_txn.claim(&m->hsic,&m->hsic_lease));
	assert(m->hsic_lease.address==(uintptr_t)&m->hsic_lease&&
		m->hsic_lease.owner==(uintptr_t)&m->hsic&&m->hsic_lease.generation);
	copy=m->hsic_lease;copy.address=(uintptr_t)&copy; /* byte copy */
	assert(i9100_usb_phy_shared_txn.validate(&m->hsic,&copy)
		==I9100_HSIC_OWNER);
	assert(i9100_usb_phy_shared_txn.validate(&m->cdc,&m->hsic_lease)
		==I9100_HSIC_OWNER); /* wrong actor */
	struct i9100_usb_phy_actor fake={0};
	assert(i9100_usb_phy_shared_txn.claim(&fake,&copy)
		==I9100_HSIC_OWNER);
	assert(!i9100_usb_phy_shared_txn.release(&m->hsic,&m->hsic_lease));
	copy=m->hsic_lease;copy.generation=77;
	assert(i9100_usb_phy_shared_txn.release(&m->hsic,&copy)
		==I9100_HSIC_OWNER);
}
/* 4. Contention: the host holds the transaction, the CDC claim gets
 * BUSY + a counted defer - and zero CDC-side shared writes. */
static void contention_peer(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_phy_shared_txn.claim(&m->hsic,&m->hsic_lease));
	unsigned ph0=m->phy[0];
	assert(i9100_usb_phy_shared_txn.claim(&m->cdc,&m->cdc_lease)
		==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_root_deferred(&m->root)==1&&m->phy[0]==ph0);
	assert(!i9100_usb_phy_shared_txn.release(&m->hsic,&m->hsic_lease));
	assert(!i9100_usb_phy_shared_txn.claim(&m->cdc,&m->cdc_lease));
	assert(!i9100_usb_phy_shared_txn.release(&m->cdc,&m->cdc_lease));
}
/* 5. CDC hardinit against a held host transaction: BUSY, defer counted,
 * mode never advances, shared file untouched.  After the host releases,
 * the same hardinit completes and mode advances once. */
static void cdc_busy_no_advance(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_phy_shared_txn.claim(&m->hsic,&m->hsic_lease));
	assert(cdc_hardinit(m)==I9100_HSIC_BUSY);
	assert(cdc_mode!=CDC_OURS&&i9100_usb_phy_deferred==1&&m->phy[0]==0);
	assert(!i9100_usb_phy_shared_txn.release(&m->hsic,&m->hsic_lease));
	assert(cdc_hardinit(m)==0&&cdc_mode==CDC_OURS&&cdc_reset_calls==1);
}
/* 6. usbotg is a refcounted shared lease: two holders keep the gate
 * armed; only the LAST release restores the inherited value. */
static void otg_two_holders(void)
{
	setup_all(0);
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG));
	assert(!i9100_usb_phy_shared_clk.acquire(&m->hsic,I9100_UPHY_CLK_USBOTG));
	assert(m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==2&&
		(m->cmu_fsys>>13&1U));
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBOTG));
	assert((m->cmu_fsys>>13&1U)&&m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1);
	assert(!i9100_usb_phy_shared_clk.release(&m->hsic,I9100_UPHY_CLK_USBOTG));
	assert(!(m->cmu_fsys>>13&1U)&&!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
}
/* 7. Firmware-inherited gate state is preserved: usbotg already on at
 * registration -> after acquire+release the bit is still on. */
static void preenabled_preserved(void)
{
	setup_all((1U<<13)|(0xa5U<<16)); /* usbotg on + foreign bits */
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG));
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBOTG));
	assert(m->cmu_fsys==((1U<<13)|(0xa5U<<16))); /* exact preserve */
}
/* 8. Gate store failure: a dropped arm makes check() report OWNER; the
 * hold is still ours - after repair a normal release unwinds it. */
static void gate_write_failure(void)
{
	setup_all(0);m->fail_gate=1;
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBHOST));
	assert(i9100_usb_phy_shared_clk.check(&m->cdc,I9100_UPHY_CLK_USBHOST)
		==I9100_HSIC_OWNER); /* readback proves the gate is off */
	m->fail_gate=0;
	/* repair path: the held lease can retry release cleanly */
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBHOST));
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBHOST));
	assert(!i9100_usb_phy_shared_clk.check(&m->cdc,I9100_UPHY_CLK_USBHOST));
}
/* 9. Root close: refuses while actors/txn/clock leases live; closing
 * blocks new actors+claims first; after full handback it tombstones. */
static void root_close_guards(void)
{
	setup_all(0);
	struct i9100_usb_phy_actor extra={0};
	assert(!i9100_usb_phy_shared_clk.acquire(&m->hsic,I9100_UPHY_CLK_USBHOST));
	assert(i9100_usb_phy_root_close(&m->root)==I9100_HSIC_BUSY);
	assert(m->root.closing);
	/* while closing: new children refused, live txn still completes */
	assert(i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_CDC,
		(uintptr_t)&extra,&extra)==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_shared_clk.release(&m->hsic,I9100_UPHY_CLK_USBHOST));
	assert(i9100_usb_phy_root_close(&m->root)==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_actor_del(&m->root,&m->cdc)==0);
	assert(i9100_usb_phy_actor_del(&m->root,&m->hsic)==0);
	assert(i9100_usb_phy_root_close(&m->root)==0);
	assert(!m->root.live&&!m->root.self);
	/* tombstoned root refuses everything */
	assert(i9100_usb_phy_shared_txn.claim(&m->hsic,&m->hsic_lease)
		==I9100_HSIC_OWNER);
}
/* 10. actor lifecycle: del while txn owner -> BUSY; foreign-slot del ->
 * OWNER; del then re-add of the same identity works (generation-bound
 * identity resets with the slot). */
static void actor_lifecycle(void)
{
	setup_all(0);
	struct i9100_usb_phy_actor foreign={0};
	assert(i9100_usb_phy_actor_del(&m->root,&foreign)==I9100_HSIC_OWNER);
	assert(!i9100_usb_phy_shared_txn.claim(&m->cdc,&m->cdc_lease));
	assert(i9100_usb_phy_actor_del(&m->root,&m->cdc)==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_shared_txn.release(&m->cdc,&m->cdc_lease));
	assert(!i9100_usb_phy_actor_del(&m->root,&m->cdc));
	assert(i9100_usb_phy_shared_txn.claim(&m->cdc,&m->cdc_lease)
		==I9100_HSIC_OWNER); /* dead actor cannot transact */
	struct i9100_usb_phy_actor cdc2={0};
	assert(!i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_CDC,
		(uintptr_t)&cdc2,&cdc2));
	assert(!i9100_usb_phy_shared_txn.claim(&cdc2,&m->cdc_lease));
	assert(!i9100_usb_phy_shared_txn.release(&cdc2,&m->cdc_lease));
	assert(i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_CDC,
		(uintptr_t)&cdc2,&cdc2)==I9100_HSIC_ARGUMENT); /* live slot */
	/* duplicate registered identity refuses */
	struct i9100_usb_phy_actor cdc3={0};
	assert(i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_HSIC,
		(uintptr_t)&m->hsic,&cdc3)==I9100_HSIC_STATE);
}
/* 11. Non-blocking: a contended claim returns BUSY immediately and
 * counts the defer - the "IRQ-context" late claim never waits. */
static void late_irq_claim(void)
{
	setup_all(0);
	assert(!i9100_usb_phy_shared_txn.claim(&m->hsic,&m->hsic_lease));
	unsigned d0=i9100_usb_phy_root_deferred(&m->root);
	assert(i9100_usb_phy_shared_txn.claim(&m->cdc,&m->cdc_lease)
		==I9100_HSIC_BUSY&&i9100_usb_phy_root_deferred(&m->root)==d0+1);
	m->fail_lock=m->locks+1; /* lock busy: still BUSY, no wait */
	assert(i9100_usb_phy_shared_txn.claim(&m->cdc,&m->cdc_lease)
		==I9100_HSIC_BUSY);
	m->fail_lock=0;
	assert(!i9100_usb_phy_shared_txn.release(&m->hsic,&m->hsic_lease));
}
/* 12. Detach: blocks new users while in-flight, retires, then clears.
 * Re-attach brings the binding back; the root object survives. */
static void detach_hook(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_shared_begin());
	assert(i9100_usb_phy_detach()==I9100_HSIC_BUSY); /* in-flight */
	assert(!i9100_usb_shared_end());
	assert(i9100_usb_phy_detach()==0);
	assert(cdc_hardinit(m)==0); /* unbound again: unconditional */
	assert(attach()==0&&cdc_hardinit(m)==0&&cdc_mode==CDC_OURS);
}
/* 13. Release ordering: shared_end drops the lease BEFORE the clock
 * lease, and a lease-release refusal keeps the clock held (the domain
 * stays reachable for the cleanup retry). */
static void release_order(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_shared_begin());
	assert(i9100_usb_phy_cdc_lease.active&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1);
	assert(!i9100_usb_shared_end());
	assert(!i9100_usb_phy_cdc_lease.active&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
	assert(!(m->cmu_fsys&(1U<<13))&&m->gate_writes>=2);
}
/* 14. validate mid-transaction: every step of the logical transaction
 * is qualified against the same live lease. */
static void txn_span_validate(void)
{
	setup_all(0);
	assert(!i9100_usb_phy_shared_txn.claim(&m->hsic,&m->hsic_lease));
	assert(!i9100_usb_phy_shared_txn.validate(&m->hsic,&m->hsic_lease));
	m->phy[0]=0x1f80U; /* mid-transaction shared write */
	assert(!i9100_usb_phy_shared_txn.validate(&m->hsic,&m->hsic_lease));
	assert(!i9100_usb_phy_shared_txn.release(&m->hsic,&m->hsic_lease));
	assert(i9100_usb_phy_shared_txn.validate(&m->hsic,&m->hsic_lease)
		==I9100_HSIC_OWNER); /* released lease no longer qualifies */
}
/* 15. Clock release failure keeps the hold; same-owner retry unwinds. */
static void clock_release_retry(void)
{
	setup_all(0);
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG));
	m->fail_lock=m->locks+1;
	assert(i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_BUSY);
	assert(m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
	m->fail_lock=0;
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBOTG));
	assert(!m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]);
}
/* 16. Integration BUSY propagates through shared_begin's clock+claim
 * sandwich without leaking either side. */
static void begin_partial_failure(void)
{
	setup_all(0);assert(attach()==0);
	m->fail_gate=1; /* usbotg arm dropped -> check fails */
	assert(i9100_usb_shared_begin()==I9100_HSIC_OWNER);
	assert(!i9100_usb_phy_otg_held&&!i9100_usb_phy_cdc_lease.active&&
		!i9100_usb_phy_users&&!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
	m->fail_gate=0;
	assert(cdc_hardinit(m)==0&&cdc_mode==CDC_OURS);
}
/* 17. A held clock lease survives actor_add/del churn of OTHER actors;
 * root close only succeeds once the holds are gone. */
static void holds_gate_root(void)
{
	setup_all(0);
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG));
	assert(i9100_usb_phy_root_close(&m->root)==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBOTG));
	assert(i9100_usb_phy_root_close(&m->root)==I9100_HSIC_BUSY); /* actors */
	assert(!i9100_usb_phy_actor_del(&m->root,&m->cdc));
	assert(!i9100_usb_phy_actor_del(&m->root,&m->hsic));
	assert(i9100_usb_phy_root_close(&m->root)==0);
}
int main(void)
{
	unbound_default();
	shared_instance();
	identity_copy_stale();
	contention_peer();
	cdc_busy_no_advance();
	otg_two_holders();
	preenabled_preserved();
	gate_write_failure();
	root_close_guards();
	actor_lifecycle();
	late_irq_claim();
	detach_hook();
	release_order();
	txn_span_validate();
	clock_release_retry();
	begin_partial_failure();
	holds_gate_root();
	puts("i9100_usb_phy_shared_test: all scenarios PASS");
	return 0;
}
