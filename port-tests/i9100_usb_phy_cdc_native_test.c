/* Real caller-path CDC shared-domain scenarios: the PATCHED
 * pexpert/arm/i9100_usbcdc.c (git-apply of the unapplied
 * i9100_hsic_shared_integration.patch into a retained out/ copy)
 * compiled for the host and driven through the REAL public entries
 * i9100_usbcdc_init/poll - not a mirrored helper.  The shared USB-PHY
 * provider is the real i9100_usb_phy_shared.c over a fixed CMU FSYS
 * model; every assertion observes the production state machine
 * (probed/mode/configured/deferred/lease/users) instead of a copy. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#include <pthread.h>
typedef uintptr_t vm_offset_t;
typedef int boolean_t;
#define FALSE 0
#define BOARD_CONFIG_EXYNOS4210_I9100 1
#define I9100_USB_SIM 1
static uint32_t regs[0x1000], rx[128];
static unsigned rx_pos;
static boolean_t interrupts = 1;
static boolean_t ml_set_interrupts_enabled(boolean_t state)
{ boolean_t old = interrupts; interrupts = state; return old; }
static vm_offset_t ml_io_map(vm_offset_t p, unsigned n)
{ (void)p; (void)n; return 1; }
/* Unqualified-access counter: when ureg_guard is set, a UREG access
 * made while the usbotg CMU gate reads 0 is counted - the exact
 * "clock-less MMIO" fact the contract scenarios assert zero of. */
static unsigned ureg_guard, ureg_accesses;
static unsigned ureg_gate_held(void);
static uint32_t *ureg_addr(unsigned off)
{ if (ureg_guard && !ureg_gate_held()) ureg_accesses++; return &regs[off / 4]; }
#define UREG(off) (*ureg_addr(off))
#define URXFIFO() rx[rx_pos++]
static uint32_t phy_file[512], pmu_file[1024];
static uint64_t fake_ticks;
#define UCTL_NOW() fake_ticks
#define UCTL_ACK_TICKS 12000000U
#define I9100_MCT_HZ 24000000U
static int fake_timebase_ready;
static unsigned fake_panic_seconds = 180, fake_panic_calls;
#define I9100_SIM_PANIC_SECONDS fake_panic_seconds
#define I9100_SIM_PANIC_TRIGGER() (++fake_panic_calls)
#define UCTL_TIMEBASE_READY() fake_timebase_ready
static unsigned wait_calls, reset_calls, fail_wait, pmu_count, barriers, halts, ep_stuck;
static uint32_t i9100_ram_start = 0x40000000U, i9100_ram_bytes;
static int fake_wait(volatile unsigned int *, unsigned int, unsigned int);
#define UWAIT(r, m, v) fake_wait((r), (m), (v))
#define UPMU_WRITE(off, value) do { pmu_file[(off) / 4] = (value); pmu_count++; } while (0)
#define UCTL_BARRIER() (++barriers)
#define UCTL_HALT() (++halts)
static int PE_parse_boot_argn(const char *s, void *p, unsigned n)
{ (void)s; (void)p; (void)n; return 0; }
static unsigned i9ctl_thread_dump(char *p, unsigned n, const char *want)
{ (void)want; const char s[] = "thread fixture\n"; if(n < sizeof(s))return 0; memcpy(p,s,sizeof(s)-1);return sizeof(s)-1; }
static unsigned i9ctl_ports_dump(char *p, unsigned n, const char *want)
{ (void)want; const char s[] = "port fixture\n"; if(n < sizeof(s))return 0; memcpy(p,s,sizeof(s)-1);return sizeof(s)-1; }
/* The checker git-applies the unapplied integration patch into this
 * retained out/ copy: the included file IS the production caller. */
#include "cdc-copy/pexpert/arm/i9100_usbcdc.c"

/* ---- real provider over a fixed CMU FSYS model ------------------- */
struct cdc_phy_model {
	uint32_t cmu_fsys;
	unsigned locked;
	uint64_t ns;
};
static struct cdc_phy_model pmodel;
static unsigned ureg_gate_held(void)
{ return pmodel.cmu_fsys & (1U << 13); }
static int cdc_lock(void *c)
{
	struct cdc_phy_model *p = c;
	if (p->locked) return -1;
	p->locked = 1; return 0;
}
static void cdc_unlock(void *c) { ((struct cdc_phy_model *)c)->locked = 0; }
static uint64_t cdc_now(void *c) { return ((struct cdc_phy_model *)c)->ns; }
static unsigned cdc_bit(unsigned w)
{ return w == I9100_UPHY_CLK_USBHOST ? 12U : 13U; }
static uint32_t cdc_gate_read(void *c, unsigned w)
{ return (((struct cdc_phy_model *)c)->cmu_fsys >> cdc_bit(w)) & 1U; }
static void cdc_gate_set(void *c, unsigned w, unsigned on)
{
	struct cdc_phy_model *p = c;
	if (on) p->cmu_fsys |= 1U << cdc_bit(w); else p->cmu_fsys &= ~(1U << cdc_bit(w));
}
static struct i9100_usb_phy_root cdc_root;
static struct i9100_usb_phy_actor cdc_actor, hsic_actor;
static struct i9100_usb_phy_lease hsic_lease;
static void provider_setup(void)
{
	memset(&pmodel, 0, sizeof(pmodel));
	memset(&cdc_root, 0, sizeof(cdc_root));
	memset(&cdc_actor, 0, sizeof(cdc_actor));
	memset(&hsic_actor, 0, sizeof(hsic_actor));
	memset(&hsic_lease, 0, sizeof(hsic_lease));
	struct i9100_usb_phy_root_io io = {
		&pmodel, cdc_lock, cdc_unlock, cdc_now, cdc_gate_read, cdc_gate_set, 0 };
	assert(!i9100_usb_phy_root_init(&cdc_root, &io));
	assert(!i9100_usb_phy_actor_add(&cdc_root, I9100_UPHY_CLIENT_CDC,
		(uintptr_t)&cdc_actor, &cdc_actor));
	assert(!i9100_usb_phy_actor_add(&cdc_root, I9100_UPHY_CLIENT_HSIC,
		(uintptr_t)&hsic_actor, &hsic_actor));
}
/* Wrapping ops: one forced BUSY on the transaction release to stage a
 * failed end() inside the REAL hardinit. */
static unsigned release_budget;
static int wrap_release(void *a, struct i9100_usb_phy_lease *l)
{
	if (release_budget) { release_budget--; return I9100_HSIC_BUSY; }
	return i9100_usb_phy_shared_txn.release(a, l);
}
static struct i9100_usb_phy_ops wrap_txn;
static void wrap_txn_setup(void)
{ wrap_txn = i9100_usb_phy_shared_txn; wrap_txn.release = wrap_release; }

/* R030: the model stages device-side register FACTS only - the verdict
 * always belongs to the REAL production bounded wait (the actual caller
 * must exercise its unreadable/timeout rule, never a fake that quietly
 * rejects or accepts on its own). */
static int i9100_usb_wait(volatile unsigned int *r, unsigned int m,
	unsigned int v);
static unsigned ahb_unreadable;
static int fake_wait(volatile unsigned int *r, unsigned int mask, unsigned int value)
{
	wait_calls++;
	if (wait_calls == fail_wait) return -1;
	if (r == &UGRSTCTL && mask == UGRST_CSFT) {
		/* CSFT is a self-clearing command: a healthy core retires
		 * it by itself (and the reset wipes the device file, then
		 * reports the AHB master idle) - this synthesis is a
		 * hardware fact, not a fake verdict. */
		reset_calls++;
		memset(&regs[0x800 / 4], 0, 0x800);
		UGINTSTS = 0;
		*r = ((*r & ~mask) | value) | UGRST_AHBIDLE;
		return 0;
	}
	if (mask == UGRST_TXFFLSH || mask == UGRST_RXFFLSH) {
		/* TX/RXFLSH are device-side flush acks on GRSTCTL. */
		*r = (*r & ~mask) | value;
	}
	if (mask == UEPCTL_EPENA && r != &UGRSTCTL && !ep_stuck) {
		/* EPDIS->EPENA is an endpoint ack; ep_stuck injects the
		 * core that never retires EPENA.  The r!=&UGRSTCTL guard
		 * is REQUIRED: UEPCTL_EPENA and UGRST_AHBIDLE are both
		 * bit31 - an AHB-idle wait must never reach this synth. */
		*r = (*r & ~mask) | value;
	}
	if (ahb_unreadable && r == &UGRSTCTL)
		*r = 0xffffffffU; /* register file went unreadable - a
		 * hardware fact the PRODUCTION wait must reject, not a
		 * fake verdict */
	return i9100_usb_wait(r, mask, value);
}
/* Fresh cold-boot device state: maps present, nothing probed. */
static void usb_fixture(void)
{
	memset(regs, 0, sizeof(regs)); memset(rx, 0, sizeof(rx)); rx_pos = 0;
	memset(phy_file, 0, sizeof(phy_file)); memset(pmu_file, 0, sizeof(pmu_file));
	interrupts = 1; fake_ticks = I9100_MCT_HZ; fake_timebase_ready = 1;
	wait_calls = reset_calls = fail_wait = pmu_count = barriers = halts = 0;
	i9100_usb_map = 1; i9100_phy_map = (vm_offset_t)phy_file;
	i9100_pmu_map = (vm_offset_t)pmu_file;
	i9100_usb_mode = USB_DEAD; i9100_usb_probed = 0; i9100_usb_in = 0;
	i9100_usb_busy1 = i9100_usb_configured = i9100_usb_hostopen = 0;
	i9100_usb_enum = 0; i9100_usb_disconnect_at = 0; i9100_usb_reconn = 0;
	i9100_usb_reset_errors = 0;
	UGSNPSID = 0x4f54280a; UGUSBCFG = 0x540f; UGRSTCTL = UGRST_AHBIDLE;
	provider_setup();
	/* the .inc statics live in this TU across scenarios: reset all
	 * binding/lease state alongside the fresh provider root */
	i9100_usb_phy_deferred = 0;
	i9100_usb_phy_txn = 0; i9100_usb_phy_clk = 0; i9100_usb_phy_actor = 0;
	i9100_usb_phy_users = i9100_usb_phy_otg_held = i9100_usb_phy_closing = 0;
	i9100_usb_phy_otg_life = i9100_usb_phy_reset_debt = 0;
	i9100_usb_phy_epoch = i9100_usb_phy_dev_epoch = 0;
	i9100_usb_phy_live = 0; i9100_usb_phy_hw_silent = 0;
	i9100_usb_phy_dirty = 0; ep_stuck = 0; ahb_unreadable = 0;
	ureg_guard = ureg_accesses = 0;
	i9100_usb_phy_stage = I9100_UPHY_BOUND;
	i9100_usb_phy_cdc_lease = (struct i9100_usb_phy_lease){0, 0, 0, 0};
	release_budget = 0;
}
/* 1. Default OFF: no attach -> the unbound unconditional path runs. */
static void unbound_default(void)
{
	usb_fixture();
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS);
	assert(phy_file[0] == 0x1f80U && phy_file[0x24 / 4] == 0x001819bbU);
	assert(!i9100_usb_phy_deferred && reset_calls == 1 &&
		!(pmodel.cmu_fsys & (3U << 12)));
}
/* 2. Attached: the REAL init runs the shared transaction end-to-end -
 * usbotg gate armed then restored, PHY writes inside the lease, mode
 * advances only after the transaction closes. */
static void attached_end_to_end(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS);
	/* bound path: device PHYPWR field parked at 0 (own-mask store,
	 * not the unconditional 0x1f80 word), own PHYTUNE + the common
	 * 24M select landed inside the CDC write authority. */
	assert(phy_file[0] == 0 && phy_file[0x24 / 4] == 0x001819bbU);
	assert((phy_file[0x04 / 4] & 0x13U) == 0x3U &&
		pmu_file[0x704 / 4] == 1U);
	assert(reset_calls == 1);
	/* the transaction hold is retired at end(); the LIFECYCLE access
	 * clock stays armed for the running device - detach releases it. */
	assert((pmodel.cmu_fsys & (1U << 13)) &&
		!(pmodel.cmu_fsys & (1U << 12)) && i9100_usb_phy_otg_life == 1);
	assert(cdc_root.generation == 1 && !i9100_usb_phy_deferred);
	assert(i9100_usb_phy_detach() == 0);
	assert(!(pmodel.cmu_fsys & (3U << 12)));
}
/* 3. Contention: an HSIC participant holds the transaction - init sees
 * BUSY through the real claim, deferred counts, probed/mode do not
 * advance; releasing the peer lets the same real path complete. */
static void busy_no_advance(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	assert(!i9100_usb_phy_shared_txn.claim(&hsic_actor, &hsic_lease));
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 0 && i9100_usb_mode == USB_DEAD);
	assert(i9100_usb_phy_deferred == 1 && !phy_file[0] && !reset_calls);
	assert(!i9100_usb_phy_shared_txn.release(&hsic_actor, &hsic_lease));
	i9100_usbcdc_init(); /* real retry from the poll path */
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS &&
		phy_file[0] == 0 && phy_file[0x24 / 4] == 0x001819bbU &&
		reset_calls == 1);
	assert(i9100_usb_phy_detach() == 0);
}
/* 4. Failed end inside hardinit: release refusal keeps the live lease,
 * clock and user slot; the real path defers and does NOT advance
 * probed; the next init drains the owed handback then completes. */
static void end_failure_drain(void)
{
	usb_fixture();
	wrap_txn_setup();
	assert(!i9100_usb_phy_attach(&wrap_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	release_budget = 1;
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 0 && i9100_usb_mode == USB_DEAD);
	assert(i9100_usb_phy_cdc_lease.active && i9100_usb_phy_otg_held &&
		i9100_usb_phy_users == 1 && cdc_root.txn != 0);
	assert((pmodel.cmu_fsys & (1U << 13)) && i9100_usb_phy_deferred == 1);
	i9100_usbcdc_init(); /* begin drains the owed handback, then runs */
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS);
	assert(!i9100_usb_phy_cdc_lease.active && !i9100_usb_phy_users &&
		(pmodel.cmu_fsys & (1U << 13))); /* lifecycle clock held */
	assert(!(pmodel.cmu_fsys & (1U << 12)));
	assert(i9100_usb_phy_detach() == 0);
	assert(!(pmodel.cmu_fsys & (3U << 12)));
}
/* 5. Controller-reset failure propagates: a failed AHBIDLE wait leaves
 * probed unset with the transaction properly closed (no leaked lease);
 * the same real path succeeds once the wait recovers. */
static void reset_failure_propagates(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	fail_wait = 1;
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 0 && i9100_usb_mode == USB_DEAD);
	assert(!i9100_usb_phy_cdc_lease.active && !i9100_usb_phy_otg_held &&
		(pmodel.cmu_fsys & (1U << 13))); /* lifecycle still armed */
	assert(!(pmodel.cmu_fsys & (1U << 12)));
	fail_wait = 0;
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS);
	assert(i9100_usb_phy_detach() == 0);
}
/* 6. Closing barrier on the real path: an ACTIVE transaction makes
 * detach BUSY without touching the in-flight work; once the caller's
 * own end moves the stage to HANDBACK, detach actively drains the owed
 * handback and unbinds at once; afterwards the unbound path resumes. */
static void closing_real_path(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	/* stage an ACTIVE residue: the transaction lives mid-flight */
	assert(!i9100_usb_shared_begin());
	assert(i9100_usb_phy_detach() == I9100_HSIC_BUSY); /* preserved */
	assert(i9100_usb_phy_stage == I9100_UPHY_ACTIVE &&
		i9100_usb_phy_cdc_lease.active && i9100_usb_phy_users == 1);
	assert(i9100_usb_shared_begin() == I9100_HSIC_BUSY); /* nested */
	/* the owner's own end drains the owed handback... */
	assert(!i9100_usb_shared_end());
	/* ...and a closing barrier on a second attach cycle refuses */
	assert(i9100_usb_phy_detach() == 0);
	assert(!i9100_usb_phy_actor);
	/* R028: the ended binding is a CLOSED epoch, not never-bound -
	 * init/poll answer STATE with zero MMIO; only a NEW attach
	 * re-owns the binding and lets init adopt the fresh epoch. */
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 0 && i9100_usb_mode == USB_DEAD);
	ureg_guard = 1;
	i9100_usbcdc_poll();
	assert(!ureg_accesses);
	ureg_guard = 0;
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS &&
		i9100_usb_phy_dev_epoch == i9100_usb_phy_epoch);
	assert(i9100_usb_phy_detach() == 0);
}
/* 7. Masked-interrupt context: the provider's try-lock contract never
 * depends on IRQ state; the real init completes with interrupts off. */
static void masked_context(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	interrupts = 0;
	i9100_usbcdc_init();
	interrupts = 1;
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS &&
		!i9100_usb_phy_deferred);
	assert(i9100_usb_phy_detach() == 0);
}
/* 8. Active host coexistence - the R024 review probe: the HSIC peer
 * holds BOTH clocks and its register fields are live (host PHYPWR
 * bits, the common 24M select + PHY1_COMMON_ON_N, host reset fields,
 * the host PMU word); the host already ran its own transaction.
 * The patched CDC init must land its own device fields while every
 * host bit survives - the write authority never crosses domains. */
static void active_host_coexist(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	assert(!i9100_usb_phy_shared_clk.acquire(&hsic_actor,
		I9100_UPHY_CLK_USBHOST));
	assert(!i9100_usb_phy_shared_clk.acquire(&hsic_actor,
		I9100_UPHY_CLK_USBOTG));
	assert(!i9100_usb_phy_shared_txn.claim(&hsic_actor, &hsic_lease));
	uint32_t before = phy_file[0] = 0x1f80U; /* host PHYPWR live */
	phy_file[0x04 / 4] = 0x83U; /* host: 24M select + P1_COMMON_ON_N */
	phy_file[0x08 / 4] = 0x1f8U; /* host PHY1/link reset fields */
	pmu_file[0x708 / 4] = 1U; /* host analog power - never ours */
	assert(!i9100_usb_phy_shared_txn.release(&hsic_actor, &hsic_lease));
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS);
	/* every host bit survived the CDC device profile verbatim */
	assert((phy_file[0] & 0x1fc0U) == (before & 0x1fc0U));
	assert((phy_file[0x04 / 4] & 0x80U) == 0x80U &&
		(phy_file[0x04 / 4] & 3U) == 3U);
	assert((phy_file[0x08 / 4] & 0x1f8U) == 0x1f8U);
	assert(pmu_file[0x708 / 4] == 1U && pmu_file[0x704 / 4] == 1U);
	assert(phy_file[0x24 / 4] == 0x001819bbU); /* own tune landed */
	assert(cdc_root.gate_ref[I9100_UPHY_CLK_USBHOST] == 1 &&
		cdc_root.gate_ref[I9100_UPHY_CLK_USBOTG] == 2); /* peer + life */
	assert(cdc_root.generation == 2 && reset_calls == 1);
	assert(!i9100_usb_phy_shared_clk.release(&hsic_actor,
		I9100_UPHY_CLK_USBHOST));
	assert(!i9100_usb_phy_shared_clk.release(&hsic_actor,
		I9100_UPHY_CLK_USBOTG));
	assert(i9100_usb_phy_detach() == 0);
}
/* 9. CLKSEL conflict under a peer-owned domain, real caller: the host
 * holds usbhost AND runs a foreign clock select -> the real init
 * refuses inside the profile's write authority BEFORE any store,
 * defers visibly and never advances; after the peer drops the domain
 * the same real path completes and takes the common select. */
static void clksel_conflict_real(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	assert(!i9100_usb_phy_shared_clk.acquire(&hsic_actor,
		I9100_UPHY_CLK_USBHOST));
	phy_file[0x04 / 4] = 0x0U; /* host runs a non-24M select */
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 0 && i9100_usb_mode == USB_DEAD);
	assert(i9100_usb_phy_deferred == 1 && !reset_calls);
	assert(!phy_file[0] && !phy_file[0x04 / 4] && !phy_file[0x24 / 4] &&
		!pmu_file[0x704 / 4]); /* zero related writes */
	assert(!i9100_usb_phy_shared_clk.release(&hsic_actor,
		I9100_UPHY_CLK_USBHOST));
	i9100_usbcdc_init(); /* domain free: the select is now ours */
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS &&
		(phy_file[0x04 / 4] & 3U) == 3U);
	assert(i9100_usb_phy_detach() == 0);
}
/* 10. Acquire-window reentry on the real caller path: a nested begin
 * inside the provider's clock-acquire callback sees the CAS entry
 * gate already owned and is refused BUSY with zero shared writes -
 * the outer real init completes alone. */
static int (*reenter_acq)(void *, unsigned);
static int reenter_rc;
static int acq_reenter(void *a, unsigned w)
{
	int e = reenter_acq(a, w);
	if (!e && !reenter_rc) reenter_rc = 1 + i9100_usb_shared_begin();
	return e;
}
static void acquire_window_reentry_real(void)
{
	usb_fixture();
	struct i9100_usb_phy_clock_ops gate = i9100_usb_phy_shared_clk;
	reenter_acq = gate.acquire; gate.acquire = acq_reenter;
	reenter_rc = 0;
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&gate, &cdc_actor));
	i9100_usbcdc_init();
	assert(reenter_rc == 1 + I9100_HSIC_BUSY); /* inner refused */
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS);
	assert(cdc_root.generation == 1 && !i9100_usb_phy_users);
	assert(i9100_usb_phy_detach() == 0);
}
/* 11. Real concurrency on the CAS entry gate: two threads enter the
 * shared domain at once - exactly one CAS wins ACTIVE and the loser
 * is BUSY; the account is consistent (one user, one lease, one ref)
 * and the winner's end unwinds once. */
static int race_rc[2];
static void *race_begin(void *p)
{ race_rc[*(int *)p] = i9100_usb_shared_begin(); return 0; }
static void concurrent_begin_cas(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	pthread_t t; int a = 0, b = 1; race_rc[0] = race_rc[1] = -1;
	assert(!pthread_create(&t, 0, race_begin, &a));
	race_begin(&b);
	assert(!pthread_join(t, 0));
	assert((race_rc[0] == 0) != (race_rc[1] == 0)); /* exactly one */
	assert(race_rc[0] == 0 || race_rc[0] == I9100_HSIC_BUSY);
	assert(race_rc[1] == 0 || race_rc[1] == I9100_HSIC_BUSY);
	assert(i9100_usb_phy_users == 1 && i9100_usb_phy_cdc_lease.active &&
		cdc_root.generation == 1 &&
		cdc_root.gate_ref[I9100_UPHY_CLK_USBOTG] == 2); /* life + txn */
	assert(!i9100_usb_shared_end());
	assert(i9100_usb_phy_detach() == 0);
}
/* 12. R028 real controller quiesce on the PRODUCTION path: an
 * adopted session with a live endpoint is left silent (all interrupt
 * masks dropped, SFTDIS asserted, EPENA retired) BEFORE the clock and
 * binding are released - the patched i9100_usbcdc_quiesce() runs the
 * real register sequence against this file, never a faked success. */
static void detach_quiesce_real(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	i9100_usbcdc_init();
	assert(i9100_usb_probed && i9100_usb_mode == USB_OURS);
	i9100_usb_busy1 = 1;
	UDIEPCTL(1) |= UEPCTL_EPENA;
	UGINTMSK = 0x800c3810U;
	assert(!i9100_usb_phy_detach());
	assert((UDCTL & UDCTL_SFTDIS) && !UGINTMSK && !UDIEPMSK &&
		!UDOEPMSK && !UDAINTMSK && !(UDIEPCTL(1) & UEPCTL_EPENA));
	assert(i9100_usb_phy_hw_silent && !i9100_usb_phy_actor &&
		!(pmodel.cmu_fsys & (3U << 12)));
}
/* 13. R028 closed epoch on the real path: attach -> detach before
 * ANY init still closes the epoch - every public leaf (poll and a
 * bare init attempt) then makes ZERO register accesses and never
 * falls into the never-bound unconditional path. */
static void closed_before_init_real(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	assert(!i9100_usb_phy_detach());
	assert(i9100_usb_phy_epoch == 1 && !i9100_usb_phy_dev_epoch);
	ureg_guard = 1;
	i9100_usbcdc_poll();
	i9100_usbcdc_init();
	ureg_guard = 0;
	assert(!ureg_accesses && !i9100_usb_probed &&
		i9100_usb_mode == USB_DEAD && i9100_usb_phy_deferred);
}
/* 14. R028 qualified debt repair on the real caller: a pending reset
 * debt blocks every leaf but is serviced by the init entry itself
 * once the provider fault is repaired - prove held+live gate, owed
 * deassert/handback, then the ordinary body completes. */
static int after_reset_fail(void *a, const struct i9100_usb_phy_lease *l)
{
	if (phy_file[0x08 / 4] & 1U) return I9100_HSIC_IO; /* RSTCON assert landed */
	return i9100_usb_phy_shared_txn.validate(a, l);
}
static void reset_repair_real(void)
{
	usb_fixture(); wrap_txn_setup();
	wrap_txn.validate = after_reset_fail;
	assert(!i9100_usb_phy_attach(&wrap_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	i9100_usbcdc_init();
	assert(!i9100_usb_probed && i9100_usb_phy_reset_debt &&
		i9100_usb_phy_cdc_lease.active && i9100_usb_phy_otg_life);
	ureg_guard = 1;
	i9100_usb_poll(); /* leaf refused while the debt is live */
	assert(!ureg_accesses);
	ureg_guard = 0;
	wrap_txn.validate = i9100_usb_phy_shared_txn.validate;
	i9100_usbcdc_init(); /* the init entry repairs then proceeds */
	assert(!i9100_usb_phy_reset_debt && !i9100_usb_phy_cdc_lease.active &&
		i9100_usb_probed && i9100_usb_mode == USB_OURS);
	assert(i9100_usb_phy_detach() == 0);
}
/* 15. R028 late attach / pending adopt: a session already running
 * unbound is adopted under the binding epoch ONLY through the init
 * entry (hold clock -> prove gate -> stamp) - leaf shells never get
 * raw MMIO; a gate fault before the first bound access makes zero
 * unqualified accesses, then the adopt re-acquires the clock and
 * inherits the live session (probed/busy state untouched). */
static void late_attach_real(void)
{
	usb_fixture();
	pmodel.cmu_fsys |= 1U << 13; /* firmware-running CDC session */
	i9100_usbcdc_init();
	assert(i9100_usb_probed && i9100_usb_mode == USB_OURS);
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	pmodel.cmu_fsys &= ~(1U << 13); /* gate drops before adopt */
	ureg_guard = 1;
	i9100_usbcdc_poll();
	assert(!ureg_accesses); /* every access was qualified or none */
	/* the init entry re-acquired the clock and stamped the epoch:
	 * the running session is adopted, not re-probed from scratch. */
	assert(i9100_usb_phy_otg_life && (pmodel.cmu_fsys & (1U << 13)) &&
		i9100_usb_phy_dev_epoch == i9100_usb_phy_epoch);
	ureg_guard = 0;
	assert(i9100_usb_phy_detach() == 0);
}
/* 16. AHB-busy detach on the REAL caller: the quiesce's mask/SFTDIS/
 * EPENA readbacks all pass yet a busy AHB master (AHBIDLE clear - a
 * live bus fact fake_wait refuses to synthesise) fails the bounded
 * proof and preserves gate+actor; the drained bus then closes clean. */
static void ahb_busy_close_real(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	i9100_usbcdc_init(); /* bound init adopts and stamps the epoch */
	assert(i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS);
	UGRSTCTL &= ~UGRST_AHBIDLE; /* controller reports a busy master */
	assert(i9100_usb_phy_detach() != 0);
	assert((pmodel.cmu_fsys & (1U << 13)) && i9100_usb_phy_actor);
	UGRSTCTL |= UGRST_AHBIDLE;
	assert(!i9100_usb_phy_detach());
	assert(!(pmodel.cmu_fsys & (3U << 12)) && i9100_usb_phy_hw_silent);
}
/* 17. Partial CSFT residue on the REAL caller: a failed second UWAIT
 * leaves the core reset asserted with probed/dev_epoch still 0 - the
 * dirty ledger routes detach through the real quiesce (CSFT bounded
 * completion, then the ordinary silent sequence) rather than the
 * "nothing was touched" skip. */
static void partial_csft_close_real(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	fail_wait = 2;
	i9100_usbcdc_init();
	assert(!i9100_usb_probed && (UGRSTCTL & UGRST_CSFT) &&
		i9100_usb_phy_dirty && !i9100_usb_phy_dev_epoch);
	fail_wait = 0;
	assert(i9100_usb_phy_detach() == 0);
	assert(!(UGRSTCTL & UGRST_CSFT) && i9100_usb_phy_hw_silent &&
		!i9100_usb_phy_dirty && !(pmodel.cmu_fsys & (3U << 12)));
}
/* 18. A failed re-init never stamps the NEW epoch: closed -> attach ->
 * real UWAIT fault keeps dev_epoch at the previous stamp, hw_silent
 * and dirty stay, leaf entries refuse with zero UREG; after the fault
 * lifts the SAME init repairs and stamps - no manual probed edit. */
static void failed_reinit_real(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 1);
	assert(i9100_usb_phy_detach() == 0 && i9100_usb_phy_hw_silent);
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	fail_wait = wait_calls + 1U;
	i9100_usbcdc_init();
	assert(i9100_usb_phy_dev_epoch != i9100_usb_phy_epoch &&
		i9100_usb_phy_hw_silent && i9100_usb_phy_dirty);
	/* leaf entries refuse outright while the session is unadopted:
	 * dev_epoch!=epoch is the exact live_enter refusal - and the
	 * deferred counter observed the failed attempt honestly. */
	assert(i9100_usb_phy_live_enter(0) == I9100_HSIC_STATE);
	assert(i9100_usb_phy_deferred);
	fail_wait = 0;
	i9100_usbcdc_init();
	assert(i9100_usb_phy_dev_epoch == i9100_usb_phy_epoch &&
		i9100_usb_probed == 1 && i9100_usb_mode == USB_OURS &&
		!i9100_usb_phy_dirty);
	assert(i9100_usb_phy_detach() == 0);
}
/* 19. Stuck endpoint ack on the REAL caller: EPDIS is a device-side
 * command - ep_stuck keeps EPENA set and the bounded wait fails the
 * quiesce (never a software ~EPENA); the ack returns and the same
 * owner retries to a clean close. */
static void ep_stuck_close_real(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 1);
	ep_stuck = 1;
	assert(i9100_usb_phy_detach() != 0);
	assert((pmodel.cmu_fsys & (1U << 13)) && i9100_usb_phy_actor);
	ep_stuck = 0;
	assert(i9100_usb_phy_detach() == 0);
	assert(!(pmodel.cmu_fsys & (3U << 12)) && i9100_usb_phy_hw_silent);
}
/* 20. Unreadable register file at the FIRST quiesce read: an all-ones
 * GRSTCTL is a bus fault, never a status value - the detach refuses
 * with the binding, lifecycle clock and actor intact until the bus
 * answers again, then the same owner retries to a clean close. */
static void unreadable_regs_close_real(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 1);
	UGRSTCTL = 0xffffffffU;
	assert(i9100_usb_phy_detach() != 0);
	assert((pmodel.cmu_fsys & (1U << 13)) && i9100_usb_phy_actor);
	UGRSTCTL = UGRST_AHBIDLE;
	assert(i9100_usb_phy_detach() == 0);
	assert(!(pmodel.cmu_fsys & (3U << 12)) && i9100_usb_phy_hw_silent);
}
/* 21. All-ones INSIDE the production bounded wait: GRSTCTL answers
 * normally for the mask/SFTDIS/EPENA sequence, then the register file
 * goes unreadable exactly while i9100_usb_wait polls AHBIDLE - the
 * (s & m)==v mask check would accept 0xffffffff as idle, so the REAL
 * helper must reject it before the mask verdict; the detach preserves
 * gate+actor and the same owner retries after the bus recovers. */
static void ahb_unreadable_close_real(void)
{
	usb_fixture();
	assert(!i9100_usb_phy_attach(&i9100_usb_phy_shared_txn,
		&i9100_usb_phy_shared_clk, &cdc_actor));
	i9100_usbcdc_init();
	assert(i9100_usb_probed == 1);
	ahb_unreadable = 1;
	assert(i9100_usb_phy_detach() != 0);
	assert((pmodel.cmu_fsys & (1U << 13)) && i9100_usb_phy_actor);
	ahb_unreadable = 0;
	UGRSTCTL = UGRST_AHBIDLE;
	assert(i9100_usb_phy_detach() == 0);
	assert(!(pmodel.cmu_fsys & (3U << 12)) && i9100_usb_phy_hw_silent);
}
int main(void)
{
	unbound_default();
	attached_end_to_end();
	busy_no_advance();
	end_failure_drain();
	reset_failure_propagates();
	closing_real_path();
	masked_context();
	active_host_coexist();
	clksel_conflict_real();
	acquire_window_reentry_real();
	concurrent_begin_cas();
	detach_quiesce_real();
	closed_before_init_real();
	reset_repair_real();
	late_attach_real();
	ahb_busy_close_real();
	partial_csft_close_real();
	failed_reinit_real();
	ep_stuck_close_real();
	unreadable_regs_close_real();
	ahb_unreadable_close_real();
	puts("i9100_usb_phy_cdc_native_test: all scenarios PASS");
	return 0;
}
