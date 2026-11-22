/* Shared USB-PHY domain integration for the CDC device path.
 * Inserted into pexpert/arm/i9100_usbcdc.c by the (unapplied)
 * i9100_hsic_shared_integration.patch - an OPT-IN binding: until
 * i9100_usb_phy_attach() is called with the real provider's participant
 * ops + registered CDC actor, every helper degrades to "unbound" and
 * the device path keeps its unconditional behaviour.
 *
 * Semantics against the REAL provider (i9100_usb_phy_shared.c):
 *  - claim/validate/release are try-only; this code is reachable from
 *    MCT/IRQ-adjacent contexts, so a refused claim NEVER sleeps, never
 *    waits on a lock and never spins - it bumps the externally visible
 *    i9100_usb_phy_deferred counter and the caller retries through the
 *    existing bounded MCT/progress path.
 *  - A logical transaction spans the whole shared-write sequence:
 *    grant -> per-write admission -> last shared write all run under
 *    the SAME held lease; only then is mode/config allowed to advance.
 *  - Detach first blocks new users, then reports BUSY while any
 *    in-flight user holds the domain; it never frees a live root. */
#ifdef I9100_PHY_TEST_MODEL
#include "../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_usb_phy_shared.h"
#else
#include "../../iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/i9100_usb_phy_shared.h"
#endif

/* Register accessors for the bound device profile.  Production binds
 * them to the usbcdc.c register views (UPHYREG, the PMU window and
 * i9100_usb_spin); the model suite may predefine the same hooks so the
 * EXACT read-modify-write sequence runs against its register file with
 * fault injection - it is never a shadow copy of the writes. */
#ifndef I9100_UPHY_RD
#define I9100_UPHY_RD(off) UPHYREG(off)
#define I9100_UPHY_WR(off,v) (UPHYREG(off)=(v))
#endif
#ifndef I9100_UPHY_PMU_RD
#define I9100_UPHY_PMU_RD(off) \
	(i9100_pmu_map?*(volatile unsigned int*)(i9100_pmu_map+(off)):0U)
#endif
#ifndef I9100_UPHY_PMU_WR
static void i9100_usb_pmu_set(unsigned int off,unsigned int bits);
#define I9100_UPHY_PMU_WR(off,v) i9100_usb_pmu_set((off),(v))
#endif
#ifndef I9100_UPHY_SPIN
#define I9100_UPHY_SPIN(us) i9100_usb_spin(us)
#endif
/* R028 real controller quiesce: production binds this to the
 * concrete DWC2 shutdown the integration patch adds to usbcdc.c
 * (mask core+endpoint interrupts, assert SFTDIS, retire enabled
 * endpoints with readback - all bounded, while the lifecycle usbotg
 * clock is still held and proven).  The standalone model TUs bind
 * the hook to a model file running the same bounded sequence; the
 * production body itself is compiled/probed on the real patched
 * source - never a faked callback success. */
#ifndef I9100_UPHY_QUIESCE
static int i9100_usbcdc_quiesce(void);
#define I9100_UPHY_QUIESCE() i9100_usbcdc_quiesce()
#endif

/* Device-domain ownmasks for the shared Exynos4210 PHY file, per the
 * vendor regs-usb-phy.h/regs-usb-phy-4210.h map: the CDC path owns
 * ONLY the PHY0 device fields - PHY1_STD/HSIC0/HSIC1 PHYPWR bits,
 * PHY1_COMMON_ON_N, the host reset fields and the host PMU word
 * (0x708) belong to the HSIC/EHCI peer and are NEVER written here.
 * CLKSEL[1:0] is a COMMON field: both factory profiles select the
 * 24M source, so a consistent select is rewritten inside our mask
 * while a conflicting foreign select under a peer-owned domain is
 * refused with zero related writes - the device path never
 * reprograms another participant's frequency. */
#define I9100_UPHY_PHYPWR_OFF	0x00U
#define I9100_UPHY_PHYCLK_OFF	0x04U
#define I9100_UPHY_RSTCON_OFF	0x08U
#define I9100_UPHY_PHYTUNE_OFF	0x24U
#define I9100_UPHY_PMU_OTG	0x704U
#define I9100_UPHY_DEV_PHYPWR	0x3fU /* PHY0[5:0]: FORCE_SUSPEND(0),
	ANALOG_POWERDOWN(3), OTG_DISABLE(4), SLEEP(5) + vendor-reserved
	device bits 1-2 - the factory profile parks the whole field at 0 */
#define I9100_UPHY_DEV_PHYPWR_VALUE	0U
#define I9100_UPHY_DEV_RSTCON	0x7U /* PHY0 SWRST[2:0] device bits */
#define I9100_UPHY_CLKSEL_MASK	0x3U
#define I9100_UPHY_CLKSEL_24M	0x3U
#define I9100_UPHY_DEV_PHYCLK	(1U<<4) /* PHY0_COMMON_ON_N - the
	only device-exclusive PHYCLK bit; ID_PULLUP(2) stays preserved */

static const struct i9100_usb_phy_ops *i9100_usb_phy_txn;
static const struct i9100_usb_phy_clock_ops *i9100_usb_phy_clk;
static void *i9100_usb_phy_actor;                 /* registered CDC actor */
static struct i9100_usb_phy_lease i9100_usb_phy_cdc_lease;
unsigned i9100_usb_phy_deferred;                  /* visible defer count */
static unsigned i9100_usb_phy_closing,i9100_usb_phy_users;
static unsigned i9100_usb_phy_otg_held;
/* F1 lifecycle access-clock: the bound CDC controller needs its usbotg
 * access clock for the WHOLE device-access lifetime - init probing,
 * SNPS/adopt, UWAIT/controller reset, poll/IRQ access and the quiesce
 * path - not just the short shared-PHY-write transaction.  It is
 * acquired once inside the entry gate and released ONLY at detach,
 * after every active access (lease/transaction/users) has retired.
 * end() must never drop it: a running CDC with zero clock is the F1
 * defect this flag closes. */
static unsigned i9100_usb_phy_otg_life;
/* F7 reset ledger: set when the device-reset assert is attempted and
 * cleared only by a proven deassert (own-field readback).  A live debt
 * blocks the full handback - the device may be held in reset, so the
 * lease/clocks/users stay owned until a same-owner cleanup proves the
 * deassert landed. */
static unsigned i9100_usb_phy_reset_debt;
/* R027 runtime proof vs held bookkeeping.  `otg_life` records that a
 * hold EXISTS - possibly a landed-but-unproven cleanup debt - it is
 * NOT a live-clock proof and is never consulted as one.  Every real
 * entry (init/adopt, poll/MCT/IRQ, putc/control/recovery/panic and the
 * quiesce path) re-proves owner + live gate through live_enter()
 * before any UREG/UFIFO/PHY/PMU access; STATE/IO/BUSY never becomes a
 * success and an unproven entry performs zero MMIO.
 * `epoch` increments once per successful attach; `dev_epoch` records
 * which epoch owns the running session.  After a successful detach the
 * binding is NULL while dev_epoch stays stamped - every entry then
 * answers STATE (closed epoch, never a never-bound default init) until
 * a NEW attach lets init adopt the new epoch.
 * `live` counts proven in-flight accesses; it is incremented BEFORE
 * the qualification checks so detach's closing-then-read can never
 * miss a concurrent entry: a poll that slips in before the closing
 * store already counts, one after is refused and decrements. */
static unsigned i9100_usb_phy_epoch,i9100_usb_phy_dev_epoch;
static unsigned i9100_usb_phy_live;
/* R028 hardware-silence fact: set when the binding's detach actually
 * quiesced the controller (real DWC2 mask/SFTDIS/EPDIS sequence).  A
 * stale caller-visible probed flag then means "hardware stopped" -
 * the next init under a new attach must run the full body, never
 * adopt a dead session.  Cleared when init proves a live session
 * (probed) or adopts a still-running one. */
static unsigned i9100_usb_phy_hw_silent;
/* R029 attempt ledger: set the instant this binding's init body is
 * about to touch the controller (UPCGCCTL/SNPS probe, UWAITs, CSFT,
 * endpoint/FIFO programming) - BEFORE the first write attempt, so a
 * fault at ANY later point leaves real evidence.  dev_epoch only
 * proves a session completed adoption; it says nothing about a
 * partial attempt that wrote CSFT and then died.  Cleared when a
 * stamped session takes over the ledger (success) or when the detach
 * quiesce proves the touched hardware silent.  A bound binding that
 * never ran its body keeps 0 - the only true "pre-init shell" that
 * may skip quiesce. */
static unsigned i9100_usb_phy_dirty;
/* Exact transaction stage: BOUND = attached and idle; ACQUIRING = an
 * entry (begin/end/detach cleanup) holds the single short entry gate
 * and may be inside a provider callback - a nested entry sees this
 * stage and is refused BUSY with zero shared writes; ACTIVE = a begin
 * succeeded and its shared MMIO writes are still in flight under the
 * held lease+clock (no second entry may end or drain it); HANDBACK =
 * end() ran the IO-complete transition but the owed lease/clock/user
 * handback is still incomplete - ONLY this stage may be retried by a
 * later begin/detach. */
#define I9100_UPHY_BOUND	0U
#define I9100_UPHY_ACTIVE	1U
#define I9100_UPHY_HANDBACK	2U
#define I9100_UPHY_ACQUIRING	3U
static unsigned i9100_usb_phy_stage;
/* Single-attempt CAS stage claim - the atomic entry gate.  Every
 * entry (attach publish, begin, end, detach drain/unbind) must OWN
 * ACQUIRING before touching shared state, so two callers that both
 * read BOUND cannot both enter: exactly one CAS wins and the other
 * is refused BUSY with zero shared writes.  __atomic_compare_exchange
 * is a real ARM LDREX/STREX sequence - it runs with IRQs masked,
 * never sleeps and never spins; the acquire/release orders make the
 * gate owner's stores visible before the resting stage publishes. */
static int i9100_usb_phy_gate(unsigned expected)
{
	return __atomic_compare_exchange_n(&i9100_usb_phy_stage,
		&expected,I9100_UPHY_ACQUIRING,0,
		__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)?0:I9100_HSIC_BUSY;
}
/* Claim ACQUIRING from one of the acceptable resting stages read
 * under acquire order: BOUND or HANDBACK may be entered (a refused
 * attempt or a non-resting stage both answer BUSY). */
static int i9100_usb_phy_enter(void)
{
	unsigned exp=__atomic_load_n(&i9100_usb_phy_stage,__ATOMIC_ACQUIRE);
	if(exp!=I9100_UPHY_BOUND&&exp!=I9100_UPHY_HANDBACK)
		return I9100_HSIC_BUSY;
	return i9100_usb_phy_gate(exp)?I9100_HSIC_BUSY:0;
}
/* Publish the resting stage with release order - every store the
 * gate owner made is visible before the next entrant acquires. */
static void i9100_usb_phy_publish(unsigned stage)
{
	__atomic_store_n(&i9100_usb_phy_stage,stage,__ATOMIC_RELEASE);
}
/* Optional lifecycle hook: production glue (e.g. the native provider
 * bridge) registers it so the attach/detach transitions of this binding
 * are observable while the CDC context lives.  The binding never
 * depends on the hook being installed. */
static void (*i9100_usb_phy_attached)(void);
static void (*i9100_usb_phy_detached)(void);
#ifdef __cplusplus
extern "C"
#endif
void i9100_usb_phy_bind_hooks(void (*attached)(void),void (*detached)(void))
{
	i9100_usb_phy_attached=attached;i9100_usb_phy_detached=detached;
}

/* Runtime access proof, evaluated at EVERY real entry before any
 * controller/shared I/O - completely nonblocking (atomic counter,
 * flag reads, the provider's try-lock check; a contended check just
 * refuses this access).  `init` is the epoch-adopting variant used by
 * the init/adopt path: it may run under a new epoch because init is
 * precisely what stamps dev_epoch; every other entry must match the
 * running session's epoch.  Refusals: unbound-after-close and
 * bound-without-proof answer STATE, a closing barrier BUSY, an
 * unreadable/negative provider fact propagates - never folded to a
 * false "fine".  Success keeps one live count; live_exit() retires it.
 * Rules: never-bound (!actor && dev_epoch==0) keeps the legacy
 * unconditional path; bound pre-first-init entries are allowed through
 * only so the gated init inside can run (the leaf entries all self
 * -qualify again); a bound session requires a live-checked hold. */
static __attribute__((unused)) int i9100_usb_phy_live_enter(int init)
{
	struct i9100_usb_phy_actor *a;int e=0;
	__atomic_fetch_add(&i9100_usb_phy_live,1U,__ATOMIC_ACQ_REL);
	a=(struct i9100_usb_phy_actor *)i9100_usb_phy_actor;
	/* R028 closed-epoch semantics: an ended binding (actor NULL) is
	 * CLOSED, never never-bound - the only never-bound session is
	 * epoch 0 (the defaultOFF unconditional path).  A closed epoch
	 * refuses EVERY entry - init/poll/stats/putc/control/panic -
	 * until a NEW attach re-owns the binding; "attached once but
	 * never init'd" is closed by its epoch stamp, not by dev_epoch. */
	if(!a){
		e=(i9100_usb_phy_epoch||i9100_usb_phy_dev_epoch)?
			I9100_HSIC_STATE:0;
		if(!e)return 0; /* never-bound success keeps the count -
		 * the caller's live_exit is the pair; decrementing here
		 * too would underflow the in-flight ledger. */
		goto out;
	}
	if(i9100_usb_phy_closing){e=I9100_HSIC_BUSY;goto out;}
	/* A leaf entry must belong to the session the CURRENT epoch
	 * adopted: dev_epoch==0 (bound but never adopted) fails this
	 * comparison too - the pre-init "shell" may never reach MMIO.
	 * Only the init variant may run under an unadopted epoch, which
	 * is precisely what stamps dev_epoch. */
	if(!init&&i9100_usb_phy_dev_epoch!=i9100_usb_phy_epoch)
		{e=I9100_HSIC_STATE;goto out;}
	/* A hold flag alone is NOT proof: a live session must re-check
	 * the actual gate every entry.  A flagged-but-unproven debt
	 * (partial acquire) fails here until repair, never falls
	 * through to register access. */
	if(i9100_usb_phy_otg_life){
		/* A pending reset/handback debt refuses every LEAF entry;
		 * the init variant is the qualified repair path - it still
		 * must prove the live gate below before touching anything. */
		if(i9100_usb_phy_reset_debt&&!init)
			{e=I9100_HSIC_STATE;goto out;}
		if(i9100_usb_phy_clk&&i9100_usb_phy_clk->check)
			e=i9100_usb_phy_clk->check(a,I9100_UPHY_CLK_USBOTG);
	}else if(init||i9100_usb_phy_dev_epoch)e=I9100_HSIC_STATE;
	if(e)goto out;
	return 0;
out:__atomic_fetch_sub(&i9100_usb_phy_live,1U,__ATOMIC_ACQ_REL);return e;
}
static __attribute__((unused)) void i9100_usb_phy_live_exit(void)
{__atomic_fetch_sub(&i9100_usb_phy_live,1U,__ATOMIC_ACQ_REL);}
/* A bound session that was never adopted under the CURRENT epoch:
 * fresh attach, re-attach after detach, or a running pre-binding/
 * loader session (the caller's probed flag set before this binding
 * existed).  The only lawful reach to hardware is the init entry -
 * it holds the clock, re-proves the gate and stamps dev_epoch;
 * leaf entries answer STATE through live_enter until then. */
static __attribute__((unused)) int i9100_usb_phy_adopt_pending(void)
{
	return i9100_usb_phy_actor!=0&&
		i9100_usb_phy_dev_epoch!=i9100_usb_phy_epoch;
}

/* Opt-in registration performed by platform glue once the shared
 * provider root + a CDC actor exist.  All three handles are required;
 * a partial attach is refused and leaves the path unbound. */
int i9100_usb_phy_attach(const struct i9100_usb_phy_ops *txn,
	const struct i9100_usb_phy_clock_ops *clk,void *actor)
{
	if(i9100_usb_phy_actor)return I9100_HSIC_BUSY;
	if(!txn||!txn->claim||!txn->validate||!txn->release||!clk||
		!clk->acquire||!clk->check||!clk->release||!clk->refs||!actor)
		return I9100_HSIC_ARGUMENT;
	/* The attach publish takes the same CAS entry gate: a racing
	 * attach or a live entry sees ACQUIRING and is refused rather
	 * than publishing half a binding into an active transaction. */
	if(i9100_usb_phy_gate(I9100_UPHY_BOUND))return I9100_HSIC_BUSY;
	/* F3: inside the gate re-verify every protected premise - the
	 * pre-gate read of actor is NOT the guarantee.  A happens-before
	 * attach may already have won and published its binding; the CAS
	 * only serializes simultaneous writers, it cannot replace the
	 * in-gate re-check of actor/closing/resting state. */
	if(i9100_usb_phy_actor||i9100_usb_phy_closing){
		i9100_usb_phy_publish(I9100_UPHY_BOUND);
		return I9100_HSIC_BUSY;
	}
	i9100_usb_phy_txn=txn;i9100_usb_phy_clk=clk;
	/* The attached() hook is a callback window: ACQUIRING stays
	 * published so a nested begin inside the hook is refused rather
	 * than starting a transaction before this attach fully
	 * returned; the actor store lands last, inside the gate. */
	i9100_usb_phy_actor=actor;
	i9100_usb_phy_epoch++; /* a new binding epoch - the running
	 * session may only be adopted by a fresh init under it */
	if(i9100_usb_phy_attached)i9100_usb_phy_attached();
	i9100_usb_phy_publish(I9100_UPHY_BOUND);
	return 0;
}

/* Resting stage for the exact owed state: live handback DEBT is a
 * retryable HANDBACK, a fully retired account settles BOUND.  The
 * lifecycle clock is NOT debt - a bound-and-running device holds it
 * legitimately, so it never forces HANDBACK. */
static unsigned i9100_usb_phy_rest(void)
{
	return (i9100_usb_phy_cdc_lease.active||i9100_usb_phy_otg_held||
		i9100_usb_phy_users||i9100_usb_phy_reset_debt)?
		I9100_UPHY_HANDBACK:I9100_UPHY_BOUND;
}
static int i9100_usb_phy_clksel_ready(void);
static int i9100_usb_phy_own_write(unsigned off,uint32_t mask,uint32_t v);
/* Owed handback kernel, invoked ONLY under the ACQUIRING entry gate.
 * Order: a live reset debt is serviced FIRST (the lease it needs is
 * still held, eligibility is re-proven on every attempt - never a
 * blind write), then lease (stop shared IO), the transaction clock,
 * the user slot and - only for a full drain - the F1 lifecycle clock
 * LAST, after every active access has retired.  `full` is set by
 * detach; end() drains only the transaction level, so a running CDC
 * keeps its access clock.  Any step refusal preserves every still-held
 * resource for an explicit same-owner retry. */
static int i9100_usb_shared_drain(int full)
{
	int e;
	if(i9100_usb_phy_reset_debt){
		e=i9100_usb_phy_clksel_ready();
		if(!e)e=i9100_usb_phy_own_write(I9100_UPHY_RSTCON_OFF,
			I9100_UPHY_DEV_RSTCON,0U);
		if(e)return e; /* keep everything: still in reset */
		i9100_usb_phy_reset_debt=0;
	}
	if(i9100_usb_phy_cdc_lease.active&&i9100_usb_phy_actor){
		e=i9100_usb_phy_txn->release(i9100_usb_phy_actor,
			&i9100_usb_phy_cdc_lease);
		if(e)return e;
	}
	if(i9100_usb_phy_otg_held){
		e=i9100_usb_phy_clk->release(i9100_usb_phy_actor,
			I9100_UPHY_CLK_USBOTG);
		if(e)return e;
		i9100_usb_phy_otg_held=0;
	}
	if(i9100_usb_phy_users)i9100_usb_phy_users--;
	if(full&&i9100_usb_phy_otg_life){
		e=i9100_usb_phy_clk->release(i9100_usb_phy_actor,
			I9100_UPHY_CLK_USBOTG);
		if(e)return e; /* lifecycle clock stays held for retry */
		i9100_usb_phy_otg_life=0;
	}
	return 0;
}
static int i9100_usb_shared_end(void);
/* Detach: latch the closing barrier first so no new entry starts; an
 * ACTIVE or ACQUIRING transaction is owned by its in-flight caller and
 * is only reported BUSY - never ended on its behalf.  A HANDBACK stage
 * (end() already moved the IO-complete boundary) is serviced right
 * here under the same entry gate: the owed lease/clock/user handback
 * is retried; when the provider clears it the binding drops for good.
 * A still-owed handback keeps BUSY and preserves every resource for
 * the next retry; only a fully retired binding unbinds - the provider
 * root object stays owned by its registrar, never freed here. */
int i9100_usb_phy_detach(void)
{
	int e;
	i9100_usb_phy_closing=1;
	if(i9100_usb_phy_enter())
		return I9100_HSIC_BUSY; /* live entry: preserve it */
	/* Closing barrier is latched: no new live_enter can qualify.
	 * If a proven access is still in flight, releasing its clock
	 * underneath it is the R026 defect - answer BUSY, keep the
	 * whole binding and let the caller retry once it retired. */
	if(__atomic_load_n(&i9100_usb_phy_live,__ATOMIC_ACQUIRE)){
		i9100_usb_phy_publish(i9100_usb_phy_rest());
		return I9100_HSIC_BUSY;
	}
	/* R028 real device quiesce BEFORE any release: a session that
	 * owns the controller under THIS epoch is left silent (interrupt
	 * masks dropped, SFTDIS asserted, enabled endpoints retired with
	 * readback) while its lifecycle clock is still held AND proven.
	 * A bound-but-never-adopted binding owns no hardware - nothing
	 * to stop; an unadopted/foreign session is left alone.  An
	 * unprovable clock or any quiesce fault preserves the entire
	 * binding for a same-owner retry - never a claimed success over
	 * a still-running device. */
	/* R029: the quiesce gate is the TOUCH ledger, not the success
	 * ledger - dev_epoch==epoch covers a running/adopted session,
	 * i9100_usb_phy_dirty covers an init attempt that touched the
	 * controller but never stamped (a failed UWAIT can leave CSFT
	 * asserted with probed/dev_epoch still 0 - that hardware is
	 * ours to stop or prove, never "pre-init nothing happened"). */
	if(i9100_usb_phy_actor&&((i9100_usb_phy_dev_epoch&&
		i9100_usb_phy_dev_epoch==i9100_usb_phy_epoch)||
		i9100_usb_phy_dirty)){
		e=I9100_HSIC_STATE;
		if(i9100_usb_phy_otg_life){
			e=0;
			if(i9100_usb_phy_clk->check)
				e=i9100_usb_phy_clk->check(i9100_usb_phy_actor,
					I9100_UPHY_CLK_USBOTG);
		}
		if(!e)e=I9100_UPHY_QUIESCE();
		if(e){i9100_usb_phy_publish(i9100_usb_phy_rest());return e;}
		i9100_usb_phy_hw_silent=1; /* hardware stopped: a stale
		 * caller probed flag must never be adopted as live - the
		 * next init re-runs the full body. */
		i9100_usb_phy_dirty=0; /* the attempt residue is retired -
		 * proven silent; a stamp or a retry owns the ledger next */
	}
	if(i9100_usb_phy_users||i9100_usb_phy_otg_held||
		i9100_usb_phy_cdc_lease.active||i9100_usb_phy_reset_debt||
		i9100_usb_phy_otg_life){
		e=i9100_usb_shared_drain(1); /* full drain: lifecycle last */
		if(e){i9100_usb_phy_publish(i9100_usb_phy_rest());return e;}
	}
	/* Fully retired: unbind inside the SAME gate hold so a racing
	 * begin can never observe a half-cleared binding, then publish
	 * the resting stage before the detached hook runs. */
	i9100_usb_phy_actor=0;i9100_usb_phy_txn=0;i9100_usb_phy_clk=0;
	i9100_usb_phy_closing=0;i9100_usb_phy_dirty=0;
	i9100_usb_phy_publish(I9100_UPHY_BOUND);
	if(i9100_usb_phy_detached)i9100_usb_phy_detached();
	return 0;
}

/* Begin a shared-domain transaction.  The entry gate is published
 * BEFORE any provider callback: a nested or concurrent begin inside
 * the clock/claim window sees ACQUIRING and is refused BUSY with zero
 * shared writes - it can never drain or end the outer lease, and the
 * outer never unwinds the inner one's resources.  A HANDBACK stage
 * (end() already moved the IO-complete boundary) is finished first
 * under the same gate - the exact owed lease/clock/user order - before
 * a closing check refuses new work and the real acquire sequence runs:
 * clock lease first (the usbotg access clock is what makes the shared
 * PHY file reachable), then the serializing claim into the long-lived
 * CDC slot.  A closing binding is BUSY, never "unbound": the in-flight
 * barrier keeps protection until the last user retires.  A failed
 * compensating clock release keeps the real held flag and user slot in
 * HANDBACK for an explicit later cleanup. */
/* F1 lifecycle access clock, U1 gadget order: the bound device's
 * usbotg hold comes up BEFORE the first controller touch (SNPS/adopt
 * probing, hardinit UWAITs, poll/IRQ, quiesce) and stays for the whole
 * binding epoch - end() never releases it; only the full detach drain
 * hands it back once the caller is silent.  Unbound callers are a
 * no-op.  On a provider refusal the caller must NOT touch registers;
 * a partially-landed hold keeps its flag as owed debt for the drain. */
static int i9100_usb_phy_access(void)
{
	struct i9100_usb_phy_actor *a=
		(struct i9100_usb_phy_actor *)i9100_usb_phy_actor;
	unsigned hb;int e;
	if(!a||i9100_usb_phy_otg_life)return 0;
	if(!i9100_usb_phy_clk||!i9100_usb_phy_clk->acquire)return 0;
	/* The provider callback runs under the same CAS entry gate as
	 * begin/end/detach: a nested begin inside the acquire window is
	 * refused BUSY, never a competing transaction. */
	if(i9100_usb_phy_enter())return I9100_HSIC_BUSY;
	a=(struct i9100_usb_phy_actor *)i9100_usb_phy_actor;
	if(!a){i9100_usb_phy_publish(I9100_UPHY_BOUND);return 0;}
	hb=a->clock_held[I9100_UPHY_CLK_USBOTG];
	e=i9100_usb_phy_clk->acquire(a,I9100_UPHY_CLK_USBOTG);
	if(a->clock_held[I9100_UPHY_CLK_USBOTG]>hb)
		i9100_usb_phy_otg_life=1;
	i9100_usb_phy_publish(i9100_usb_phy_rest());
	return e;
}

static int i9100_usb_shared_begin(void)
{
	struct i9100_usb_phy_actor *a=
		(struct i9100_usb_phy_actor *)i9100_usb_phy_actor;
	int e;
	unsigned hb;   /* actor's held count at entry - per-attempt ledger */
	unsigned got_life=0,got_txn=0; /* holds THIS attempt created */
	if(!a)return 0; /* never attached: unbound */
	if(i9100_usb_phy_enter()) /* CAS gate BEFORE any provider callback */
		return I9100_HSIC_BUSY; /* ACTIVE/ACQUIRING: strict refusal */
	/* F3: re-read the binding inside the gate - the pre-gate actor
	 * read is not a guarantee; an in-gate NULL binding degrades to
	 * unbound instead of running provider calls on a dead actor. */
	a=(struct i9100_usb_phy_actor *)i9100_usb_phy_actor;
	if(!a){i9100_usb_phy_publish(I9100_UPHY_BOUND);return 0;}
	if(i9100_usb_phy_cdc_lease.active||i9100_usb_phy_otg_held||
		i9100_usb_phy_users||i9100_usb_phy_reset_debt){
		e=i9100_usb_shared_drain(0); /* owed handback, never ACTIVE */
		if(e){i9100_usb_phy_publish(i9100_usb_phy_rest());return e;}
	}
	if(i9100_usb_phy_closing)
		{i9100_usb_phy_publish(I9100_UPHY_BOUND);return I9100_HSIC_BUSY;}
	if(i9100_usb_phy_users>=0xffffU)
		{i9100_usb_phy_publish(I9100_UPHY_BOUND);return I9100_HSIC_BUSY;}
	/* F4: the cleanup duty of a failed attempt belongs to THIS
	 * attempt only.  `hb` is the actor's live hold count before any
	 * acquire - the delta after a failure is exactly what this
	 * attempt owes, verifiable from the actor accounting.  An OLD
	 * hold (an earlier lifecycle hold or a legitimate lease the same
	 * actor took outside) is never released by a failed attempt. */
	hb=a->clock_held[I9100_UPHY_CLK_USBOTG];
	i9100_usb_phy_users++;
	/* F1: the long access-clock, acquired once per binding epoch and
	 * released only by a full detach drain - the running device must
	 * never lose its clock at end()/between transactions.  When the
	 * caller already raised it through i9100_usb_phy_access() this is
	 * a no-op; begin() also covers callers that skip the access hook. */
	if(!i9100_usb_phy_otg_life){
		e=i9100_usb_phy_clk->acquire(a,I9100_UPHY_CLK_USBOTG);
		if(a->clock_held[I9100_UPHY_CLK_USBOTG]>hb)
			{i9100_usb_phy_otg_life=1;got_life=1;}
		if(e)goto fail; /* partial-landed refs stay flagged */
	}
	e=i9100_usb_phy_clk->acquire(a,I9100_UPHY_CLK_USBOTG);
	if(a->clock_held[I9100_UPHY_CLK_USBOTG]>(unsigned)(hb+got_life)){
		i9100_usb_phy_otg_held=1;got_txn=1;
	}
	if(e)goto fail;
	e=i9100_usb_phy_clk->check(a,I9100_UPHY_CLK_USBOTG);
	if(e)goto fail;
	e=i9100_usb_phy_txn->claim(a,&i9100_usb_phy_cdc_lease);
	if(e)goto fail;
	i9100_usb_phy_publish(I9100_UPHY_ACTIVE);
	return 0;
fail:
	/* Release ONLY the holds this attempt created (got_life/got_txn),
	 * newest first - an old hold (an earlier lifecycle hold or a
	 * legitimate same-actor lease from outside) is never consumed by
	 * a failed attempt.  A refused release keeps its flag as real
	 * HANDBACK debt; the original error `e` is the answer, never the
	 * cleanup result. */
	if(got_txn&&
		!i9100_usb_phy_clk->release(a,I9100_UPHY_CLK_USBOTG))
		i9100_usb_phy_otg_held=0;
	if(got_life&&
		!i9100_usb_phy_clk->release(a,I9100_UPHY_CLK_USBOTG))
		i9100_usb_phy_otg_life=0;
	if(i9100_usb_phy_users)i9100_usb_phy_users--;
	i9100_usb_phy_publish(i9100_usb_phy_rest());
	return e;
}

/* End the transaction: the IO-complete boundary is crossed by taking
 * the same entry gate (ACTIVE -> ACQUIRING, or a retryable HANDBACK),
 * then the exact lease/clock/user reverse order runs under it.  Any
 * release refusal publishes HANDBACK and keeps the whole owed state
 * live so an explicit same-owner retry can finish the cleanup; a
 * fully retired account settles BOUND. */
static int i9100_usb_shared_end(void)
{
	int e;
	unsigned exp=__atomic_load_n(&i9100_usb_phy_stage,__ATOMIC_ACQUIRE);
	if(exp==I9100_UPHY_ACQUIRING)
		return I9100_HSIC_BUSY; /* another entry owns the gate */
	if(i9100_usb_phy_gate(exp))
		return I9100_HSIC_BUSY; /* lost the single CAS attempt */
	/* F3 in-gate note: a NULL binding still drains anything live -
	 * detach already unbinds under the gate, so a detached-mid-flight
	 * caller cannot observe half state. */
	e=i9100_usb_shared_drain(0); /* transaction level: life stays */
	i9100_usb_phy_publish(i9100_usb_phy_rest());
	return e;
}

/* R028 qualified debt service - the ONLY path allowed to advance
 * while a pending reset/handback debt blocks normal access; the
 * init/adopt entry calls it BEFORE any controller body so owed
 * cleanup retires before ordinary UREG/enumeration proceeds.  It
 * takes the same CAS entry gate, re-verifies the binding and the
 * held lifecycle clock, re-proves the live gate, then runs the
 * exact owed handback (proven deassert -> lease -> txn clock ->
 * user slot; the F1 lifecycle hold stays) - never a blind deassert:
 * the drain's own per-write validate is the proof.  Nothing owed is
 * a fast no-op; any refusal preserves every still-held resource for
 * the same-owner retry. */
static __attribute__((unused)) int i9100_usb_phy_repair(void)
{
	struct i9100_usb_phy_actor *a;int e;
	if(!i9100_usb_phy_reset_debt&&!i9100_usb_phy_cdc_lease.active&&
		!i9100_usb_phy_otg_held&&!i9100_usb_phy_users)return 0;
	if(i9100_usb_phy_enter())return I9100_HSIC_BUSY;
	a=(struct i9100_usb_phy_actor *)i9100_usb_phy_actor;
	e=I9100_HSIC_STATE;
	if(a&&i9100_usb_phy_otg_life){
		e=0;
		if(i9100_usb_phy_clk&&i9100_usb_phy_clk->check)
			e=i9100_usb_phy_clk->check(a,I9100_UPHY_CLK_USBOTG);
	}
	if(!e)e=i9100_usb_shared_drain(0);
	i9100_usb_phy_publish(i9100_usb_phy_rest());
	return e;
}

/* ---- Bound device-domain stores ----------------------------------
 * Every shared store in the bound path runs as ONE admitted write:
 * the live lease is validated first (serialization must still be
 * ours), the read-modify-write touches ONLY the caller's own mask of
 * the real register, and the own field must read back exactly or the
 * store is an honest IO fault - never a claimed success on unproven
 * hardware.  Host/neighbour bits are merged from the live word, so a
 * peer's running fields survive every write. */
static int i9100_usb_phy_own_write(unsigned off,uint32_t mask,uint32_t v)
{
	uint32_t cur;
	int e=i9100_usb_phy_txn->validate(i9100_usb_phy_actor,
		&i9100_usb_phy_cdc_lease);
	if(e)return e;
	cur=I9100_UPHY_RD(off);
	if(cur==0xffffffffU)return I9100_HSIC_IO; /* F5: unreadable */
	I9100_UPHY_WR(off,(cur&~mask)|(v&mask));
	cur=I9100_UPHY_RD(off);
	if(cur==0xffffffffU)return I9100_HSIC_IO; /* F5: unreadable */
	return (cur&mask)==(v&mask)?0:I9100_HSIC_IO;
}
/* CLKSEL eligibility - checked BEFORE any store of the profile.  Our
 * factory source selects the same 24M clock the host profile uses, so
 * a consistent select is ours to rewrite; a conflicting one is ours to
 * program ONLY while no peer owns the host domain.  The provider's
 * live usbhost refcount is the real "domain owned" fact - never a
 * guessed boolean - and an unreadable fact refuses the profile. */
static int i9100_usb_phy_clksel_ready(void)
{
	uint32_t cur=I9100_UPHY_RD(I9100_UPHY_PHYCLK_OFF);
	if(cur==0xffffffffU)return I9100_HSIC_IO; /* F5: unreadable */
	if((cur&I9100_UPHY_CLKSEL_MASK)!=I9100_UPHY_CLKSEL_24M){
		int r=i9100_usb_phy_clk->refs(i9100_usb_phy_actor,
			I9100_UPHY_CLK_USBHOST);
		if(r<0)return r; /* provider fact unreadable: refuse */
		if(r>0)return I9100_HSIC_STATE; /* peer owns the domain */
	}
	return 0;
}
static int i9100_usb_phy_phyclk(void)
{
	int e=i9100_usb_phy_clksel_ready();
	if(e)return e;
	return i9100_usb_phy_own_write(I9100_UPHY_PHYCLK_OFF,
		I9100_UPHY_CLKSEL_MASK|I9100_UPHY_DEV_PHYCLK,
		I9100_UPHY_CLKSEL_24M);
}
/* The bound device profile: the exact factory register sequence
 * (USBOTG PHY power on, PHY0 to normal, the 24M common clock with
 * PHY0 common block enabled, the device reset pulse, the device
 * tune) executed as own-mask stores under the held lease.  The
 * first real error stops the profile and propagates - nothing
 * advances, and a later retry is idempotent over the owned
 * fields; neighbour fields keep their live values throughout. */
static int i9100_usb_phy_device_profile(void)
{
	int e=i9100_usb_phy_txn->validate(i9100_usb_phy_actor,
		&i9100_usb_phy_cdc_lease);
	if(e)return e;
	/* Common-field eligibility FIRST: a refused CLKSEL means zero
	 * related writes - not even the device-own power bit lands. */
	e=i9100_usb_phy_clksel_ready();
	if(e)return e;
	I9100_UPHY_PMU_WR(I9100_UPHY_PMU_OTG,1U);
	if(I9100_UPHY_PMU_RD(I9100_UPHY_PMU_OTG)==0xffffffffU||
		!(I9100_UPHY_PMU_RD(I9100_UPHY_PMU_OTG)&1U))
		return I9100_HSIC_IO;
	e=i9100_usb_phy_own_write(I9100_UPHY_PHYPWR_OFF,
		I9100_UPHY_DEV_PHYPWR,I9100_UPHY_DEV_PHYPWR_VALUE);
	if(e)return e;
	e=i9100_usb_phy_phyclk();
	if(e)return e;
	/* F7: the reset assert enters the ledger BEFORE the store - even
	 * a failed attempt may have left the device held in reset, which
	 * is owed cleanup until a proven deassert clears it. */
	i9100_usb_phy_reset_debt=1;
	e=i9100_usb_phy_own_write(I9100_UPHY_RSTCON_OFF,
		I9100_UPHY_DEV_RSTCON,1U);
	if(e)return e;
	I9100_UPHY_SPIN(20000);
	e=i9100_usb_phy_own_write(I9100_UPHY_RSTCON_OFF,
		I9100_UPHY_DEV_RSTCON,0U);
	if(e)return e;
	i9100_usb_phy_reset_debt=0; /* proven deassert: debt retired */
	I9100_UPHY_SPIN(20000);
	return i9100_usb_phy_own_write(I9100_UPHY_PHYTUNE_OFF,
		0xffffffffU,0x001819bbU);
}
