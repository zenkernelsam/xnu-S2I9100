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
/* Bind the include's register hooks to the facade register file: the
 * EXACT own-mask stores run against m->phy/m->pmu with fault
 * injection counting through phy_reads. */
#define I9100_UPHY_RD(o) uphy_rd(m,(o))
#define I9100_UPHY_WR(o,v) uphy_wr(m,(o),(v))
#define I9100_UPHY_PMU_RD(o) m->pmu[(o)/4U]
#define I9100_UPHY_PMU_WR(o,v) (m->pmu[(o)/4U]|=(v))
#define I9100_UPHY_SPIN(us) (m->spin_us+=(us))
#define I9100_UPHY_QUIESCE() i9100_model_quiesce(m)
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
	i9100_usb_phy_otg_life=0;i9100_usb_phy_reset_debt=0;
	i9100_usb_phy_epoch=i9100_usb_phy_dev_epoch=0;
	i9100_usb_phy_live=0;i9100_usb_phy_hw_silent=0;
	i9100_usb_phy_dirty=0;
	i9100_usb_phy_stage=I9100_UPHY_BOUND;
	i9100_usb_phy_cdc_lease=(struct i9100_usb_phy_lease){0,0,0,0};
	cdc_mode=cdc_enum=cdc_configured=cdc_reset_calls=0;
	/* A quiet device reports its AHB master idle - the default a
	 * healthy session leaves behind; a scenario clears the bit to
	 * inject a bus that never drains before the clock drops. */
	m->cdc_ureg[UPHY_UREG_GRSTCTL/4]=UPHY_UREG_AHBIDLE;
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
	/* the transaction hold is retired but the LIFECYCLE access clock
	 * stays armed for the running device - only detach releases it. */
	assert((m->cmu_fsys&(1U<<13))&&!(m->cmu_fsys&(1U<<12))&&
		i9100_usb_phy_otg_life==1&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1);
	assert(!i9100_usb_phy_detach());
	assert((m->cmu_fsys&(3U<<12))==0&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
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
/* 8. Gate store/readback failure: a dropped arm makes acquire report
 * IO and commits NO refs - nothing fakes an owned gate; after repair a
 * clean acquire/release pair unwinds. */
static void gate_write_failure(void)
{
	setup_all(0);m->fail_gate=1;
	assert(i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBHOST)
		==I9100_HSIC_IO); /* arm store dropped -> readback fails */
	assert(!m->cdc.clock_held[I9100_UPHY_CLK_USBHOST]&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBHOST]);
	m->fail_gate=0;
	/* repair path: clean acquire/check/release */
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBHOST));
	assert(!i9100_usb_phy_shared_clk.check(&m->cdc,I9100_UPHY_CLK_USBHOST));
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBHOST));
	/* restore failure keeps held+ref for same-owner retry */
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBHOST));
	m->fail_gate_rel=m->gate_writes+1;
	assert(i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBHOST)
		==I9100_HSIC_IO);
	assert(m->cdc.clock_held[I9100_UPHY_CLK_USBHOST]&&
		m->root.gate_ref[I9100_UPHY_CLK_USBHOST]==1&&
		(m->cmu_fsys&(1U<<12)));
	m->fail_gate_rel=0;
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBHOST));
	assert(!m->cdc.clock_held[I9100_UPHY_CLK_USBHOST]&&
		!(m->cmu_fsys&(1U<<12)));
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
	/* closing also refuses new transactions and new clock leases */
	assert(i9100_usb_phy_shared_txn.claim(&m->cdc,&m->cdc_lease)
		==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_BUSY);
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
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==2); /* life + txn */
	assert(!i9100_usb_shared_end());
	assert(!i9100_usb_phy_cdc_lease.active&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1); /* life stays */
	assert((m->cmu_fsys&(1U<<13))&&m->gate_writes>=1);
	assert(!i9100_usb_phy_detach()); /* full drain: life too */
	assert(!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]&&
		!(m->cmu_fsys&(1U<<13)));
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
/* 16. Integration IO propagates through shared_begin's clock+claim
 * sandwich without leaking either side: a dropped arm store makes the
 * acquire readback fail, the claim never happens and nothing leaks. */
static void begin_partial_failure(void)
{
	setup_all(0);assert(attach()==0);
	m->fail_gate=1; /* usbotg arm dropped -> acquire readback fails */
	assert(i9100_usb_shared_begin()==I9100_HSIC_IO);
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
/* 18. A fabricated actor object that COPIES a registered one (live/self/
 * root all plausible) still has no actor_slots entry: claim, validate,
 * release, clock acquire/check/release and delete all refuse. */
static void fabricated_actor(void)
{
	setup_all(0);
	struct i9100_usb_phy_actor fake=m->cdc; /* byte copy */
	fake.self=(uintptr_t)&fake; /* looks live, points at root */
	struct i9100_usb_phy_lease l={0};
	assert(i9100_usb_phy_shared_txn.claim(&fake,&l)==I9100_HSIC_OWNER);
	assert(!l.active&&m->root.generation==0&&!m->root.txn);
	assert(i9100_usb_phy_shared_clk.acquire(&fake,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_OWNER);
	assert(i9100_usb_phy_shared_clk.check(&fake,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_OWNER);
	assert(i9100_usb_phy_shared_clk.release(&fake,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_OWNER);
	assert(i9100_usb_phy_shared_txn.validate(&fake,&m->cdc_lease)
		==I9100_HSIC_OWNER);
	assert(i9100_usb_phy_shared_txn.release(&fake,&m->cdc_lease)
		==I9100_HSIC_OWNER);
	assert(i9100_usb_phy_actor_del(&m->root,&fake)==I9100_HSIC_OWNER);
	assert(m->root.actors==2&&!(m->cmu_fsys&(3U<<12)));
}
/* 19. ABA: delete then re-add the same actor OBJECT gives it a fresh
 * registration; a stale copy of the deleted actor still cannot act and
 * cannot decrement registry counts. */
static void aba_generation(void)
{
	setup_all(0);
	struct i9100_usb_phy_actor stale=m->cdc; /* live snapshot */
	stale.self=(uintptr_t)&stale; /* passes the shape checks */
	assert(!i9100_usb_phy_actor_del(&m->root,&m->cdc));
	assert(m->root.actors==1);
	/* the snapshot is a foreign object now: no slot, no counts */
	assert(i9100_usb_phy_actor_del(&m->root,&stale)==I9100_HSIC_OWNER);
	assert(i9100_usb_phy_shared_txn.claim(&stale,&m->cdc_lease)
		==I9100_HSIC_OWNER);
	assert(i9100_usb_phy_shared_clk.acquire(&stale,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_OWNER);
	assert(m->root.actors==1&&!m->root.txn);
	assert(!i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_CDC,
		(uintptr_t)&m->cdc,&m->cdc));
	assert(m->root.actors==2);
	assert(!i9100_usb_phy_shared_txn.claim(&m->cdc,&m->cdc_lease));
	assert(!i9100_usb_phy_shared_txn.release(&m->cdc,&m->cdc_lease));
}
/* 20. Registry capacity: the 4-slot table refuses a 5th actor honestly;
 * claim refuses when the generation counter would wrap. */
static void registry_limits(void)
{
	setup_all(0);
	struct i9100_usb_phy_actor a3={0},a4={0},a5={0};
	assert(!i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_CDC,
		(uintptr_t)&a3,&a3));
	assert(!i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_CDC,
		(uintptr_t)&a4,&a4));
	assert(i9100_usb_phy_actor_add(&m->root,I9100_UPHY_CLIENT_CDC,
		(uintptr_t)&a5,&a5)==I9100_HSIC_BUSY); /* table full */
	m->root.generation=0xffffffffU;
	assert(i9100_usb_phy_shared_txn.claim(&m->cdc,&m->cdc_lease)
		==I9100_HSIC_STATE);
}
/* 21. Per-actor refcount ceiling: 0xffff holds refuse further acquires
 * honestly instead of wrapping. */
static void refcount_ceiling(void)
{
	setup_all(0);
	m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]=0xffff;
	assert(i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_BUSY);
	assert(m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]==0xffff&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
}
/* 22. CDC end retry: a BUSY transaction release leaves an explicit
 * HANDBACK stage - lease live, clock held, user slot occupied; detach
 * actively retries the owed handback and stays BUSY while it cannot
 * complete (actor binding survives); once the contention clears the
 * SAME detach drains and unbinds at once. */
static void cdc_end_retry(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_shared_begin());
	m->locked=1; /* permanently contended: every release BUSY */
	assert(i9100_usb_shared_end()==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_stage==I9100_UPHY_HANDBACK);
	assert(i9100_usb_phy_cdc_lease.active&&i9100_usb_phy_otg_held&&
		i9100_usb_phy_users==1&&m->root.txn==&i9100_usb_phy_cdc_lease);
	assert(i9100_usb_phy_detach()==I9100_HSIC_BUSY); /* drain retried */
	assert(i9100_usb_phy_actor==(void *)&m->cdc); /* still bound */
	m->locked=0;
	assert(i9100_usb_phy_detach()==0); /* drains + unbinds itself */
	assert(!i9100_usb_phy_actor);
}
/* 23. Closing is not unbound: detach with a HANDBACK residue services
 * it actively and completes; a new begin() on a CLOSING binding sees
 * BUSY through the barrier - never acts as unbound. */
static void closing_begin_busy(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_shared_begin());
	assert(i9100_usb_phy_detach()==I9100_HSIC_BUSY); /* ACTIVE lives */
	assert(i9100_usb_phy_closing&&i9100_usb_phy_cdc_lease.active);
	m->fail_lock=m->locks+1;
	assert(i9100_usb_shared_end()==I9100_HSIC_BUSY); /* owe handback */
	assert(i9100_usb_phy_stage==I9100_UPHY_HANDBACK);
	m->fail_lock=0;
	assert(i9100_usb_phy_detach()==0); /* drains the owed handback */
	assert(!i9100_usb_phy_actor&&!i9100_usb_phy_cdc_lease.active);
	/* re-attach after a clean detach still works */
	assert(attach()==0&&cdc_hardinit(m)==0&&cdc_mode==CDC_OURS);
}
/* 24. Nested/concurrent begin on an ACTIVE transaction: strict BUSY
 * with zero shared writes - the outer lease, generation, user slot
 * and clock refs are preserved untouched; the SAME lease still
 * validates and a clean end unwinds once. */
static void nested_begin_strict(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_shared_begin());
	struct i9100_usb_phy_lease saved=i9100_usb_phy_cdc_lease;
	unsigned gen=m->root.generation,wr=m->gate_writes;
	assert(i9100_usb_shared_begin()==I9100_HSIC_BUSY);
	assert(m->root.generation==gen&&i9100_usb_phy_users==1&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==2&&
		m->gate_writes==wr);
	assert(i9100_usb_phy_stage==I9100_UPHY_ACTIVE);
	/* the SAME live slot still qualifies for its real owner */
	assert(saved.generation==i9100_usb_phy_cdc_lease.generation&&
		!i9100_usb_phy_shared_txn.validate(&m->cdc,
			&i9100_usb_phy_cdc_lease));
	assert(!i9100_usb_shared_end());
	assert(i9100_usb_phy_stage==I9100_UPHY_BOUND);
}
/* 25. Detach actively drains a HANDBACK residue: a failed end() leaves
 * the owed handback; detach closes the barrier, retries the same
 * lease/clock/user order and finishes; a second detach is a clean
 * no-op.  A persistently failing release keeps BUSY + everything. */
static void detach_drains_handback(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_shared_begin());
	m->fail_lock=m->locks+1;
	assert(i9100_usb_shared_end()==I9100_HSIC_BUSY); /* owe handback */
	m->fail_lock=0;
	assert(i9100_usb_phy_detach()==0); /* drains + unbinds at once */
	assert(!i9100_usb_phy_actor&&!i9100_usb_phy_users&&
		!i9100_usb_phy_otg_held&&!m->root.txn);
	assert(i9100_usb_phy_detach()==0); /* idempotent */
	/* persistent failure on the clock leg: the transaction release
	 * is not the last holder (the lifecycle clock keeps the gate
	 * armed) so it never touches the faulted gate - end() succeeds
	 * and the owed gate leg moves to the full drain's LIFECYCLE
	 * release, which keeps IO + the life hold live for retries. */
	assert(attach()==0&&i9100_usb_shared_begin()==0);
	m->fault_from=m->gate_reads+1; /* every later gate read faults */
	assert(!i9100_usb_shared_end());
	assert(!i9100_usb_phy_cdc_lease.active&&!i9100_usb_phy_otg_held&&
		!i9100_usb_phy_users&&i9100_usb_phy_otg_life==1&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1);
	assert(i9100_usb_phy_detach()==I9100_HSIC_IO); /* life leg owed */
	assert(i9100_usb_phy_otg_life==1&&i9100_usb_phy_actor&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1);
	m->fault_from=0;
	assert(i9100_usb_phy_detach()==0); /* drain finishes, unbinds */
	assert(!i9100_usb_phy_otg_life&&!i9100_usb_phy_actor&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
}
/* 26. Handback-then-acquire: a previous failed end leaves HANDBACK;
 * the next begin() finishes ONLY the owed handback first, then runs
 * the fresh clock+claim acquire - one lease, one user, new gen. */
static void begin_drains_then_acquires(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_shared_begin());
	m->fail_lock=m->locks+1;
	assert(i9100_usb_shared_end()==I9100_HSIC_BUSY);
	m->fail_lock=0;
	unsigned gen=m->root.generation;
	assert(!i9100_usb_shared_begin()); /* drain, then real acquire */
	assert(i9100_usb_phy_stage==I9100_UPHY_ACTIVE&&
		i9100_usb_phy_users==1&&m->root.generation==gen+1);
	assert(!i9100_usb_shared_end());
}
/* 27. Unreadable gate cell on acquire: an all-ones FSYS word and an
 * injected faulted read both refuse IO - never treated as "on" - and
 * commit no references. */
static void gate_unreadable_acquire(void)
{
	setup_all(0xffffffffU); /* all-ones cell: fault, not "on" */
	assert(i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_IO);
	assert(!m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
	setup_all(0);
	m->fault_from=1; /* the very first sample read faults */
	assert(i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_IO);
	assert(!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
}
/* 28. Arm readback fault with unprovable rollback: the store may have
 * landed but cannot be proven and even the rollback read is faulted -
 * the provider keeps an explicit cleanup duty (held+ref) for the
 * same-owner release retry instead of silently dropping the bit. */
static void arm_fault_hold_cleanup(void)
{
	setup_all(0);
	m->fault_from=2; /* sample read ok, arm readback + rollback reads fault */
	assert(i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_IO);
	assert(m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]==1&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1);
	m->fault_from=0; /* cell heals: same-owner release retries restore */
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBOTG));
	assert(!m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
}
/* 29. Peer-stolen gate: a foreign owner re-clears the bit between our
 * arm and the readback -> acquire fails IO with NO leak (the rollback
 * proves the bit back at its sampled home).  peer_on makes a release
 * unprovable the same way and keeps the hold for retry. */
static void gate_peer_steal(void)
{
	setup_all(0);
	m->peer_off=1U<<I9100_UPHY_CLK_USBOTG;
	assert(i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_IO); /* stolen before readback */
	assert(!m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]&&
		!(m->cmu_fsys&(1U<<13))); /* provably back at home */
	m->peer_off=0;
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG));
	m->peer_on=1U<<I9100_UPHY_CLK_USBOTG; /* peer re-arms our clear */
	assert(i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_IO);
	assert(m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]==1); /* kept for retry */
	m->peer_on=0;
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBOTG));
}
/* 30. check() is three-way: 0 held+proven-on, STATE held-but-deasserted,
 * IO unreadable - and OWNER for a foreign actor. */
static void check_three_way(void)
{
	setup_all(0);
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG));
	assert(!i9100_usb_phy_shared_clk.check(&m->cdc,I9100_UPHY_CLK_USBOTG));
	m->cmu_fsys&=~(1U<<13); /* foreign deassert */
	assert(i9100_usb_phy_shared_clk.check(&m->cdc,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_STATE);
	m->fault_from=m->gate_reads+1;
	assert(i9100_usb_phy_shared_clk.check(&m->cdc,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_IO);
	m->fault_from=0;m->cmu_fsys|=1U<<13;
	assert(!i9100_usb_phy_shared_clk.check(&m->cdc,I9100_UPHY_CLK_USBOTG));
	struct i9100_usb_phy_actor fake=m->hsic;fake.self=(uintptr_t)&fake;
	assert(i9100_usb_phy_shared_clk.check(&fake,I9100_UPHY_CLK_USBOTG)
		==I9100_HSIC_OWNER);
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,I9100_UPHY_CLK_USBOTG));
}
/* 31. Acquire-callback reentry: a second begin inside the provider's
 * clock-acquire callback window sees ACQUIRING and is refused BUSY
 * with zero shared writes - the outer transaction completes alone,
 * never unwinding inner resources. */
static int(*reentry_real_acq)(void *,unsigned);
static unsigned reentry_done;
static int reentry_rc;
static int acquire_inject_begin(void *a,unsigned w)
{
	if(!reentry_done){reentry_done=1;reentry_rc=i9100_usb_shared_begin();}
	return reentry_real_acq(a,w);
}
static void acquire_window_reentry(void)
{
	setup_all(0);
	struct i9100_usb_phy_clock_ops gate=i9100_usb_phy_shared_clk;
	reentry_real_acq=gate.acquire;gate.acquire=acquire_inject_begin;
	reentry_done=0;reentry_rc=0;
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,&gate,&m->cdc));
	assert(!i9100_usb_shared_begin());
	assert(reentry_rc==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_stage==I9100_UPHY_ACTIVE&&
		i9100_usb_phy_users==1&&i9100_usb_phy_otg_held==1&&
		i9100_usb_phy_cdc_lease.active&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==2); /* life + txn */
	assert(!i9100_usb_shared_end());
}
/* 32. Detach during the ACQUIRING drain window: an end() that fails
 * its clock release leaves HANDBACK; a nested detach inside the retry
 * drain's release callback is refused BUSY - only the gate owner may
 * finish the owed handback. */
static int(*reentry_real_rel)(void *,unsigned);
static int release_inject_detach(void *a,unsigned w)
{
	if(!reentry_done){reentry_done=1;reentry_rc=i9100_usb_phy_detach();}
	return reentry_real_rel(a,w);
}
static void detach_during_acquiring_drain(void)
{
	setup_all(0);
	struct i9100_usb_phy_clock_ops gate=i9100_usb_phy_shared_clk;
	reentry_real_rel=gate.release;gate.release=release_inject_detach;
	reentry_done=0;reentry_rc=0;
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,&gate,&m->cdc));
	assert(!i9100_usb_shared_begin());
	m->fail_lock=m->locks+1;
	assert(i9100_usb_shared_end()==I9100_HSIC_BUSY); /* owe handback */
	m->fail_lock=0;
	assert(!i9100_usb_shared_end()); /* retry drain: inner detach BUSY */
	assert(reentry_rc==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_users&&!i9100_usb_phy_otg_held&&
		!i9100_usb_phy_cdc_lease.active);
	assert(!i9100_usb_phy_detach());
}
/* 33. End during the ACQUIRING drain window: a nested end inside the
 * same release callback is refused BUSY instead of double-draining. */
static int release_inject_end(void *a,unsigned w)
{
	if(!reentry_done){reentry_done=1;reentry_rc=i9100_usb_shared_end();}
	return reentry_real_rel(a,w);
}
static void end_during_acquiring_drain(void)
{
	setup_all(0);
	struct i9100_usb_phy_clock_ops gate=i9100_usb_phy_shared_clk;
	reentry_real_rel=gate.release;gate.release=release_inject_end;
	reentry_done=0;reentry_rc=0;
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,&gate,&m->cdc));
	assert(!i9100_usb_shared_begin());
	m->fail_lock=m->locks+1;
	assert(i9100_usb_shared_end()==I9100_HSIC_BUSY);
	m->fail_lock=0;
	assert(!i9100_usb_shared_end());
	assert(reentry_rc==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_stage==I9100_UPHY_BOUND);
	assert(!i9100_usb_phy_detach());
}
/* 34. Attach-callback reentry: a begin inside the attached() hook is
 * refused BUSY while the binding is still being published. */
static void hook_begin(void){reentry_rc=i9100_usb_shared_begin();}
static void attach_hook_reentry(void)
{
	setup_all(0);reentry_rc=0;
	i9100_usb_phy_bind_hooks(hook_begin,0);
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk,&m->cdc));
	assert(reentry_rc==I9100_HSIC_BUSY);
	i9100_usb_phy_bind_hooks(0,0);
	assert(i9100_usb_phy_stage==I9100_UPHY_BOUND);
	assert(!i9100_usb_shared_begin()); /* clean after attach returns */
	assert(!i9100_usb_shared_end());
}
/* 35. Bound profile over a LIVE host: the HSIC peer holds usbhost and
 * its register fields are running (PHYPWR host bits, P1_COMMON_ON_N,
 * host reset fields, the host PMU word).  The bound CDC hardinit must
 * land its OWN device fields while every host bit survives - and the
 * common 24M CLKSEL it already agrees with is rewritten, not stolen. */
static void bound_profile_preserves_host(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_phy_shared_clk.acquire(&m->hsic,I9100_UPHY_CLK_USBHOST));
	assert(i9100_usb_phy_shared_clk.refs(&m->cdc,I9100_UPHY_CLK_USBHOST)==1);
	m->phy[0]=0x1f80U;   /* host PHYPWR bits live, device field 0 */
	m->phy[0x04/4U]=0x83U; /* host: CLKSEL=24M + PHY1_COMMON_ON_N */
	m->phy[0x08/4U]=0x1f8U;/* host reset/link-reset fields */
	m->pmu[0x708/4U]=1U; /* host analog power word - never ours */
	assert(cdc_hardinit(m)==0&&cdc_mode==CDC_OURS);
	assert(m->phy[0]==0x1f80U);           /* host field preserved */
	assert((m->phy[0x04/4U]&0x83U)==0x83U);/* CLKSEL kept + P1_COMMON */
	assert((m->phy[0x08/4U]&0x1f8U)==0x1f8U);/* host resets untouched */
	assert(m->phy[9]==0x001819bbU);       /* own PHYTUNE landed */
	assert(m->pmu[0x708/4U]==1U&&m->pmu[0x704/4U]==1U);
	assert(!i9100_usb_phy_shared_clk.release(&m->hsic,I9100_UPHY_CLK_USBHOST));
}
/* 36. CLKSEL conflict under a peer-owned domain: the host holds
 * usbhost AND runs a non-24M select -> the bound profile refuses
 * inside its write authority with ZERO related stores, defers and
 * never advances; once the peer releases the domain the SAME profile
 * completes and reprograms the common select. */
static void bound_clksel_conflict(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_phy_shared_clk.acquire(&m->hsic,I9100_UPHY_CLK_USBHOST));
	m->phy[0x04/4U]=0x0U; /* host runs a foreign clock select */
	assert(cdc_hardinit(m)==I9100_HSIC_STATE);
	assert(cdc_mode!=CDC_OURS&&i9100_usb_phy_deferred==1);
	assert(m->phy[0]==0&&m->phy[0x04/4U]==0&&m->phy[9]==0&&
		!m->pmu[0x704/4U]); /* zero related writes */
	assert(!i9100_usb_phy_cdc_lease.active&&!i9100_usb_phy_users);
	/* peer drops the domain: the conflicting select is now ours */
	assert(!i9100_usb_phy_shared_clk.release(&m->hsic,I9100_UPHY_CLK_USBHOST));
	assert(cdc_hardinit(m)==0&&cdc_mode==CDC_OURS);
	assert((m->phy[0x04/4U]&0x3U)==0x3U); /* the 24M select landed */
}
/* 37. Own-store readback fault: the profile's every store proves its
 * own field.  A readback that lies is an honest IO error - the caller
 * never advances, the transaction still unwinds, and the next retry
 * over the healed cell completes idempotently. */
static void bound_store_readback_fault(void)
{
	setup_all(0);assert(attach()==0);
	/* profile read order: phyclk-elig(1), phypwr pre/post(2,3),
	 * phyclk recheck(4)+pre/post(5,6), rstcon pairs(7,8 / 9,10),
	 * tune pre/post(11,12) -> corrupt the tune READBACK (#12). */
	m->fault_read=12;m->corrupt=1U;
	assert(cdc_hardinit(m)==I9100_HSIC_IO);
	assert(cdc_mode!=CDC_OURS&&i9100_usb_phy_deferred==1);
	assert(m->phy[9]==0x001819bbU); /* the store itself landed */
	assert(i9100_usb_phy_stage==I9100_UPHY_BOUND&&
		!i9100_usb_phy_cdc_lease.active);
	m->fault_read=0;
	assert(cdc_hardinit(m)==0&&cdc_mode==CDC_OURS);
}
/* 38. Atomic entry gate: while ACQUIRING is held every entry refuses
 * BUSY - begin, end, detach and even a fresh attach - and nothing
 * touches shared state.  Releasing the gate restores service. */
static void entry_gate_atomic(void)
{
	setup_all(0);
	i9100_usb_phy_stage=I9100_UPHY_ACQUIRING; /* gate owner in flight */
	assert(i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk,&m->cdc)==I9100_HSIC_BUSY);
	i9100_usb_phy_stage=I9100_UPHY_BOUND;
	assert(attach()==0);
	i9100_usb_phy_stage=I9100_UPHY_ACQUIRING;
	assert(i9100_usb_shared_begin()==I9100_HSIC_BUSY);
	assert(i9100_usb_shared_end()==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_detach()==I9100_HSIC_BUSY);
	assert(!i9100_usb_phy_users&&!i9100_usb_phy_cdc_lease.active&&
		m->root.generation==0);
	i9100_usb_phy_stage=I9100_UPHY_BOUND;
	i9100_usb_phy_closing=0; /* lift the barrier the refused detach latched */
	assert(!i9100_usb_shared_begin()); /* service resumes */
	assert(!i9100_usb_shared_end());
}
/* 39. All-ones PHYCLK is UNREADABLE, not a valid select: the bound
 * profile refuses IO before the first store - zero related writes,
 * the caller defers and never advances. */
static void clksel_allones_refuse(void)
{
	setup_all(0);assert(attach()==0);
	m->phy[0x04/4U]=0xffffffffU; /* unreadable cell */
	assert(cdc_hardinit(m)==I9100_HSIC_IO);
	assert(cdc_mode!=CDC_OURS&&i9100_usb_phy_deferred==1);
	assert(!m->phy[0]&&m->phy[0x04/4U]==0xffffffffU&&!m->phy[9]&&
		!m->pmu[0x704/4U]); /* zero related stores */
	assert(!i9100_usb_phy_cdc_lease.active&&!i9100_usb_phy_users);
	assert(i9100_usb_phy_detach()==0);
}
/* 40. Lifecycle clock across transactions: the bound device keeps its
 * usbotg access clock ARMED between transactions (never released at
 * end); only the full detach drain hands it back - one arm store for
 * the whole binding epoch. */
static void lifecycle_clock_epoch(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_shared_begin());assert(!i9100_usb_shared_end());
	unsigned wr=m->gate_writes;
	assert((m->cmu_fsys&(1U<<13))&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1&&
		i9100_usb_phy_otg_life==1);
	assert(!i9100_usb_shared_begin());assert(!i9100_usb_shared_end());
	/* second transaction reuses the same lifecycle hold - no new arm */
	assert(m->gate_writes==wr&&i9100_usb_phy_otg_life==1&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1);
	assert(!i9100_usb_phy_detach());
	assert(!i9100_usb_phy_otg_life&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]&&
		!(m->cmu_fsys&(1U<<13)));
}
/* 41. Failed acquire preserves an OLD hold: the actor already owns a
 * legitimate usbotg ref from outside the transaction; a begin that
 * dies at the claim step releases ONLY the holds it created - the
 * pre-existing hold, refcount and lease state are untouched. */
static void acquire_preserves_old_hold(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_phy_shared_clk.acquire(&m->cdc,I9100_UPHY_CLK_USBOTG));
	assert(m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]==1&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1); /* old hold */
	/* the host holds the shared transaction: the claim leg refuses
	 * BUSY and the attempt must unwind ONLY what it created. */
	assert(!i9100_usb_phy_shared_txn.claim(&m->hsic,&m->hsic_lease));
	assert(i9100_usb_shared_begin()==I9100_HSIC_BUSY);
	assert(m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]==1&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1&& /* preserved */
		!i9100_usb_phy_otg_held&&!i9100_usb_phy_otg_life&&
		!i9100_usb_phy_users&&!i9100_usb_phy_cdc_lease.active);
	assert(!i9100_usb_phy_shared_txn.release(&m->hsic,&m->hsic_lease));
	assert(!i9100_usb_shared_begin()); /* retry works over old hold */
	assert(m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==3);
	assert(!i9100_usb_shared_end());
	assert(m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==2);/* old + life */
	assert(!i9100_usb_phy_shared_clk.release(&m->cdc,
		I9100_UPHY_CLK_USBOTG)); /* caller retires its own hold */
	assert(!i9100_usb_phy_detach());
}
/* 42. Attach happens-before: a bound actor stays bound - the in-gate
 * re-check refuses a second attach BUSY without rebinding anything;
 * after a real detach the same slot can bind a fresh actor. */
static void attach_happens_before(void)
{
	setup_all(0);assert(attach()==0);
	assert(i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk,&m->hsic)==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_actor==(void *)&m->cdc&&
		!m->hsic.clock_held[I9100_UPHY_CLK_USBOTG]);
	assert(i9100_usb_phy_detach()==0);
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk,&m->hsic)); /* fresh actor binds */
	assert(i9100_usb_phy_actor==(void *)&m->hsic);
	assert(i9100_usb_phy_detach()==0);
}
/* 43. Runtime proof, not a held flag: after a proven init the live
 * gate drops under the held ref - every non-init entry must refuse
 * the provider's real error with zero MMIO while the hold itself
 * stays owned; healing the gate re-proves the same entry. */
static void runtime_gate_proof(void)
{
	setup_all(0);assert(attach()==0);
	assert(cdc_init(m)==0&&cdc_mode==CDC_OURS);
	assert(i9100_usb_phy_dev_epoch==1&&i9100_usb_phy_otg_life);
	m->cmu_fsys&=~(1U<<13); /* gate drops under the held ref */
	assert(i9100_usb_phy_live_enter(0)==I9100_HSIC_STATE);
	assert(i9100_usb_phy_otg_life==1&& /* hold kept, proof refused */
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1);
	m->cmu_fsys|=(1U<<13); /* gate heals */
	assert(!i9100_usb_phy_live_enter(0));
	assert(i9100_usb_phy_live==1);
	i9100_usb_phy_live_exit();
	assert(!i9100_usb_phy_detach());
}
/* 44. Closed epoch is silent: a successful detach retires the binding
 * - the stamped dev_epoch keeps every entry refused STATE (closed,
 * never a never-bound default init) until a NEW attach lets init
 * adopt the new epoch. */
static void closed_epoch_silent(void)
{
	setup_all(0);assert(attach()==0);
	assert(cdc_init(m)==0&&i9100_usb_phy_dev_epoch==1);
	assert(!i9100_usb_phy_detach());
	assert(i9100_usb_phy_live_enter(0)==I9100_HSIC_STATE);
	assert(i9100_usb_phy_live_enter(1)==I9100_HSIC_STATE);
	assert(i9100_usb_phy_live==0);
	/* re-attach: a fresh epoch may re-init and adopt the session */
	assert(attach()==0&&i9100_usb_phy_epoch==2);
	assert(cdc_init(m)==0&&cdc_mode==CDC_OURS&&
		i9100_usb_phy_dev_epoch==2);
	assert(!i9100_usb_phy_live_enter(0));i9100_usb_phy_live_exit();
	assert(!i9100_usb_phy_detach());
}
/* 45. Partial life is pending repair, not proof: a landed-but-unproven
 * hold flag refuses the init entry AND any session entry until the
 * real gate proves live again - zero register access across first
 * and retry entries; the debt itself stays drainable. */
static void partial_life_unproven(void)
{
	setup_all(0);assert(attach()==0);
	/* landed debt: held count exists, the gate cannot prove on */
	i9100_usb_phy_otg_life=1;
	m->cdc.clock_held[I9100_UPHY_CLK_USBOTG]=1;
	m->root.gate_ref[I9100_UPHY_CLK_USBOTG]=1;
	m->cmu_fsys&=~(1U<<13);
	assert(i9100_usb_phy_live_enter(1)==I9100_HSIC_STATE);
	assert(i9100_usb_phy_live_enter(1)==I9100_HSIC_STATE);
	assert(i9100_usb_phy_live==0);
	m->cmu_fsys|=(1U<<13); /* repair: the gate now proves on */
	assert(!i9100_usb_phy_live_enter(1));
	i9100_usb_phy_live_exit();
	assert(!i9100_usb_phy_detach());
	assert(!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
}
/* 46. Detach never releases under an in-flight access: a proven live
 * entry makes detach BUSY while the closing barrier is already
 * latched - new entries refuse immediately - and the retry after
 * the access retires drains the whole epoch. */
static void detach_waits_live(void)
{
	setup_all(0);assert(attach()==0);
	assert(cdc_init(m)==0);
	assert(!i9100_usb_phy_live_enter(0)); /* proven access in flight */
	assert(i9100_usb_phy_detach()==I9100_HSIC_BUSY);
	assert(i9100_usb_phy_closing&&i9100_usb_phy_actor); /* kept */
	assert(i9100_usb_phy_live_enter(0)==I9100_HSIC_BUSY); /* barrier */
	i9100_usb_phy_live_exit(); /* access retires */
	assert(!i9100_usb_phy_detach()); /* retry drains */
	assert(!i9100_usb_phy_actor&&!i9100_usb_phy_otg_life);
}
/* 47. Peer lifecycle independence: an HSIC actor acquiring and fully
 * closing its host domain does not disturb the CDC session - its
 * own entry proof keeps passing under the live gate. */
static void peer_close_keeps_cdc(void)
{
	setup_all(0);assert(attach()==0);
	assert(cdc_init(m)==0);
	assert(!i9100_usb_phy_shared_clk.acquire(&m->hsic,
		I9100_UPHY_CLK_USBHOST));
	assert(!i9100_usb_phy_shared_clk.release(&m->hsic,
		I9100_UPHY_CLK_USBHOST));
	assert(!i9100_usb_phy_live_enter(0));i9100_usb_phy_live_exit();
	assert(cdc_mode==CDC_OURS&&i9100_usb_phy_otg_life==1);
	assert(!i9100_usb_phy_detach());
}
/* 48. Closed-before-init epoch: attach -> detach with NO init still
 * closes the epoch - every leaf AND the init entry answer STATE
 * (the epoch stamp, not dev_epoch, is the bound fact); only a NEW
 * attach re-opens a fresh epoch init may adopt. */
static void closed_before_init(void)
{
	setup_all(0);assert(attach()==0);
	assert(!i9100_usb_phy_detach());
	assert(i9100_usb_phy_epoch==1&&!i9100_usb_phy_dev_epoch);
	assert(i9100_usb_phy_live_enter(0)==I9100_HSIC_STATE);
	assert(i9100_usb_phy_live_enter(1)==I9100_HSIC_STATE);
	assert(cdc_init(m)==I9100_HSIC_STATE&&cdc_mode!=CDC_OURS);
	assert(attach()==0);
	assert(cdc_init(m)==0&&i9100_usb_phy_dev_epoch==2);
	assert(!i9100_usb_phy_detach());
}
/* 49. Unadopted shell never reaches MMIO: a bound-but-never-adopted
 * session (dev_epoch==0) refuses every leaf entry - the init entry
 * is the only lawful path and adopts the epoch on success. */
static void unadopted_shell_refused(void)
{
	setup_all(0);assert(attach()==0);
	assert(i9100_usb_phy_adopt_pending());
	assert(i9100_usb_phy_live_enter(0)==I9100_HSIC_STATE);
	assert(cdc_poll_entry(m)==I9100_HSIC_STATE);
	assert(cdc_init(m)==0); /* init adopts the epoch */
	assert(i9100_usb_phy_dev_epoch==i9100_usb_phy_epoch);
	assert(!i9100_usb_phy_live_enter(0));i9100_usb_phy_live_exit();
	assert(!i9100_usb_phy_detach());
}
/* 50. Qualified debt repair: a pending reset debt refuses leaf and
 * init while the provider fault persists - once repaired the SAME
 * init entry services the owed deassert/handback and the ordinary
 * body then completes (fault -> retained -> repair -> actual init). */
static int val_after_reset(void *a,const struct i9100_usb_phy_lease *l)
{
	if(m->phy[0x08/4]&1U)return I9100_HSIC_IO;
	return i9100_usb_phy_shared_txn.validate(a,l);
}
static void reset_debt_repair(void)
{
	setup_all(0);
	struct i9100_usb_phy_ops txn=i9100_usb_phy_shared_txn;
	txn.validate=val_after_reset;
	assert(!i9100_usb_phy_attach(&txn,&i9100_usb_phy_shared_clk,&m->cdc));
	assert(cdc_init(m)==I9100_HSIC_IO);
	assert(i9100_usb_phy_reset_debt&&i9100_usb_phy_cdc_lease.active);
	assert(i9100_usb_phy_live_enter(0)==I9100_HSIC_STATE); /* leaf */
	txn.validate=i9100_usb_phy_shared_txn.validate; /* repaired */
	assert(cdc_init(m)==0);
	assert(!i9100_usb_phy_reset_debt&&!i9100_usb_phy_cdc_lease.active&&
		cdc_mode==CDC_OURS&&
		i9100_usb_phy_dev_epoch==i9100_usb_phy_epoch);
	assert(!i9100_usb_phy_detach());
}
/* 51. Real quiesce on detach: an adopted session with live endpoint
 * state is left silent (masks dropped, SFTDIS held, EPENA retired)
 * BEFORE the clock/binding release; a faulted quiesce read keeps
 * the whole binding for a same-owner retry - never a claimed
 * success over a running device. */
static void detach_quiesces_device(void)
{
	setup_all(0);assert(attach()==0);
	assert(cdc_init(m)==0);
	m->cdc_ureg[UPHY_UREG_GINTMSK/4]=0x800c3810U;
	m->cdc_ureg[UPHY_UREG_DIEPCTL(1)/4]=UPHY_UREG_EPENA;
	assert(!i9100_usb_phy_detach());
	assert(m->cdc_ureg[UPHY_UREG_DCTL/4]&UPHY_UREG_DCTL_SFTDIS);
	assert(!m->cdc_ureg[UPHY_UREG_GINTMSK/4]&&
		!(m->cdc_ureg[UPHY_UREG_DIEPCTL(1)/4]&UPHY_UREG_EPENA));
	assert(i9100_usb_phy_hw_silent&&!i9100_usb_phy_actor&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
}
static void detach_quiesce_fault_retry(void)
{
	setup_all(0);assert(attach()==0);
	assert(cdc_init(m)==0);
	m->ureg_fault_off=UPHY_UREG_DCTL; /* unreadable DCTL mid-quiesce */
	assert(i9100_usb_phy_detach()==I9100_HSIC_IO);
	assert(i9100_usb_phy_actor&&i9100_usb_phy_otg_life&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1); /* all kept */
	m->ureg_fault_off=0;
	assert(!i9100_usb_phy_detach()); /* same-owner retry succeeds */
	assert(!i9100_usb_phy_actor&&!i9100_usb_phy_otg_life);
}
/* 52. Late attach adoption: a session already running pre-binding
 * (loader/firmware probed it, no hold exists) is adopted only via
 * init - leaf refuses while unadopted; init holds+proves+stamps and
 * inherits the live session WITHOUT re-running hardware init. */
static void late_attach_adopt(void)
{
	setup_all(1U<<13); /* firmware-armed gate */
	cdc_mode=CDC_OURS; /* loader-owned live session */
	assert(attach()==0);
	assert(i9100_usb_phy_live_enter(0)==I9100_HSIC_STATE);
	assert(cdc_init(m)==0); /* adopt: hold+proof+epoch, no body */
	assert(i9100_usb_phy_otg_life&&
		i9100_usb_phy_dev_epoch==i9100_usb_phy_epoch&&
		cdc_reset_calls==0); /* hardware init never re-ran */
	assert(!i9100_usb_phy_live_enter(0));i9100_usb_phy_live_exit();
	assert(!i9100_usb_phy_detach());
}
/* 53. AHB-busy close is preserved, not claimed: masks/SFTDIS/EPENA
 * readbacks only say the endpoint logic stopped - a busy AHB master
 * (AHBIDLE clear, a live bus fact, not a self-clearing completion)
 * fails the bounded proof, keeps clock+actor+life for a same-owner
 * retry; once the bus drains the same detach completes. */
static void ahb_busy_detach_preserved(void)
{
	setup_all(0);assert(attach()==0);
	assert(cdc_init(m)==0);
	m->cdc_ureg[UPHY_UREG_GINTMSK/4]=0x800c3810U;
	m->cdc_ureg[UPHY_UREG_DIEPCTL(1)/4]=UPHY_UREG_EPENA;
	m->cdc_ureg[UPHY_UREG_GRSTCTL/4]&=~UPHY_UREG_AHBIDLE; /* busy */
	assert(i9100_usb_phy_detach()==I9100_HSIC_IO);
	assert(i9100_usb_phy_actor&&i9100_usb_phy_otg_life&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1&&
		i9100_usb_phy_closing); /* latched + preserved */
	m->cdc_ureg[UPHY_UREG_GRSTCTL/4]|=UPHY_UREG_AHBIDLE; /* drains */
	assert(!i9100_usb_phy_detach());
	assert(!i9100_usb_phy_actor&&i9100_usb_phy_hw_silent&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
}
/* 54. Partial-init residue still owns a real quiesce: an init attempt
 * that touched the controller (CSFT left asserted, dev_epoch never
 * stamped) is NOT "pre-init nothing happened" - the dirty ledger
 * routes detach through the same CSFT-completion/silence sequence;
 * a completing reset then a clean detach. */
static int val_fail(void *a,const struct i9100_usb_phy_lease *l)
{
	(void)a;(void)l;return I9100_HSIC_IO;
}
static void partial_init_dirty_close(void)
{
	setup_all(0);
	struct i9100_usb_phy_ops txn=i9100_usb_phy_shared_txn;
	txn.validate=val_fail; /* attempt fault: body invoked, no stamp */
	assert(!i9100_usb_phy_attach(&txn,&i9100_usb_phy_shared_clk,&m->cdc));
	assert(cdc_init(m)!=0);
	assert(i9100_usb_phy_dirty&&!i9100_usb_phy_dev_epoch);
	m->cdc_ureg[UPHY_UREG_GRSTCTL/4]=UPHY_UREG_CSFT|UPHY_UREG_AHBIDLE;
	assert(!i9100_usb_phy_detach()); /* CSFT completes, then silent */
	assert(!(m->cdc_ureg[UPHY_UREG_GRSTCTL/4]&UPHY_UREG_CSFT)&&
		i9100_usb_phy_hw_silent&&!i9100_usb_phy_dirty&&
		!i9100_usb_phy_actor);
}
/* 55. Stuck completions are preserved, not claimed: a hung core reset
 * (csft_stuck) or an endpoint that ignores EPDIS (ep_stuck) fail the
 * bounded quiesce and keep the whole binding - same-owner retries
 * succeed once the device acks again. */
static void stuck_completion_preserved(void)
{
	setup_all(0);assert(attach()==0);
	assert(cdc_init(m)==0);
	m->csft_stuck=1;
	m->cdc_ureg[UPHY_UREG_GRSTCTL/4]=UPHY_UREG_CSFT|UPHY_UREG_AHBIDLE;
	assert(i9100_usb_phy_detach()==I9100_HSIC_IO);
	assert(i9100_usb_phy_actor&&i9100_usb_phy_otg_life);
	m->csft_stuck=0;
	m->ep_stuck=1;
	m->cdc_ureg[UPHY_UREG_DOEPCTL(1)/4]=UPHY_UREG_EPENA;
	assert(i9100_usb_phy_detach()==I9100_HSIC_IO);
	assert(i9100_usb_phy_actor&&i9100_usb_phy_otg_life);
	m->ep_stuck=0;
	assert(!i9100_usb_phy_detach());
	assert(!(m->cdc_ureg[UPHY_UREG_DOEPCTL(1)/4]&UPHY_UREG_EPENA)&&
		!i9100_usb_phy_actor);
}
/* 56. A failed re-init never stamps this epoch: closed -> attach ->
 * init fault keeps dev_epoch at the OLD session's stamp, hw_silent
 * and dirty stay live, every leaf refuses - the fault lifts and the
 * same init entry repairs and stamps without touching probed. */
static void reinit_failure_preserves(void)
{
	setup_all(0);
	struct i9100_usb_phy_ops txn=i9100_usb_phy_shared_txn;
	assert(!i9100_usb_phy_attach(&txn,&i9100_usb_phy_shared_clk,&m->cdc));
	assert(cdc_init(m)==0);cdc_mode=CDC_OURS;
	assert(!i9100_usb_phy_detach());
	assert(i9100_usb_phy_hw_silent&&!i9100_usb_phy_dirty);
	txn.validate=val_fail; /* this attempt will fault mid-init */
	assert(!i9100_usb_phy_attach(&txn,&i9100_usb_phy_shared_clk,&m->cdc));
	assert(cdc_init(m)!=0);
	assert(i9100_usb_phy_dev_epoch!=i9100_usb_phy_epoch&&
		i9100_usb_phy_hw_silent&&i9100_usb_phy_dirty);
	assert(i9100_usb_phy_live_enter(0)==I9100_HSIC_STATE); /* leaf */
	txn.validate=i9100_usb_phy_shared_txn.validate; /* fault lifts */
	assert(cdc_init(m)==0);
	assert(i9100_usb_phy_dev_epoch==i9100_usb_phy_epoch&&
		!i9100_usb_phy_dirty&&!i9100_usb_phy_hw_silent);
	assert(!i9100_usb_phy_detach());
}
/* 57. An all-ones GRSTCTL is a bus fault, never a status word: with
 * the register file unreadable the quiesce's first status read fails
 * before any mask verdict could mistake bit31 for AHB idle - the
 * binding, lifecycle clock and actor stay until the bus answers and
 * the same owner retries to a clean close. */
static void unreadable_status_preserved(void)
{
	setup_all(0);assert(attach()==0);
	assert(cdc_init(m)==0);
	m->ureg_fault_off=UPHY_UREG_GRSTCTL;
	assert(i9100_usb_phy_detach()==I9100_HSIC_IO);
	assert(i9100_usb_phy_actor&&i9100_usb_phy_otg_life&&
		m->root.gate_ref[I9100_UPHY_CLK_USBOTG]==1);
	m->ureg_fault_off=0;
	assert(!i9100_usb_phy_detach());
	assert(!i9100_usb_phy_actor&&i9100_usb_phy_hw_silent&&
		!m->root.gate_ref[I9100_UPHY_CLK_USBOTG]);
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
	fabricated_actor();
	aba_generation();
	registry_limits();
	refcount_ceiling();
	cdc_end_retry();
	closing_begin_busy();
	nested_begin_strict();
	detach_drains_handback();
	begin_drains_then_acquires();
	gate_unreadable_acquire();
	arm_fault_hold_cleanup();
	gate_peer_steal();
	check_three_way();
	acquire_window_reentry();
	detach_during_acquiring_drain();
	end_during_acquiring_drain();
	attach_hook_reentry();
	bound_profile_preserves_host();
	bound_clksel_conflict();
	bound_store_readback_fault();
	entry_gate_atomic();
	clksel_allones_refuse();
	lifecycle_clock_epoch();
	acquire_preserves_old_hold();
	attach_happens_before();
	runtime_gate_proof();
	closed_epoch_silent();
	partial_life_unproven();
	detach_waits_live();
	peer_close_keeps_cdc();
	closed_before_init();
	unadopted_shell_refused();
	reset_debt_repair();
	detach_quiesces_device();
	detach_quiesce_fault_retry();
	late_attach_adopt();
	ahb_busy_detach_preserved();
	partial_init_dirty_close();
	stuck_completion_preserved();
	reinit_failure_preserves();
	unreadable_status_preserved();
	puts("i9100_usb_phy_shared_test: all scenarios PASS");
	return 0;
}
