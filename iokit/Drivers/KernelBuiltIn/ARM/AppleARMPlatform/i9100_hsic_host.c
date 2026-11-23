#include "i9100_hsic_host.h"
#include <string.h>

#define PHY_RD(h,o) ((h)->io.read32((h)->io.cookie,I9100_HSIC_PHY,(o)))
#define PMU_RD(h,o) ((h)->io.read32((h)->io.cookie,I9100_HSIC_PMU,(o)))
#define EHC_RD(h,o) ((h)->io.read32((h)->io.cookie,I9100_HSIC_EHCI,(o)))
#define G2_RD(h,o)  ((h)->io.read32((h)->io.cookie,I9100_HSIC_GPIO2,(o)))
#define EHC_WR(h,o,v) ((h)->io.write32((h)->io.cookie,I9100_HSIC_EHCI,(o),(v)))

static int valid(const struct i9100_hsic_host *h)
{return h&&h->initialized==1&&h->self==(uintptr_t)h;}

static int io_ok(const struct i9100_hsic_host_io *io)
{return io&&io->cookie&&io->lock&&io->unlock&&io->now_ns&&io->delay_us
	&&io->read32&&io->write32;}

/* Fault latch keeps the FIRST error: later cleanup-stage faults (e.g.
 * STATE from a lost lease) must not overwrite the original cause. */
static int set_fault(struct i9100_hsic_host *h,int e)
{h->fault=1;if(!h->error)h->error=e;return e;}

/* Required-provider qualification: shared claim/validate/release, BOTH
 * clock leases (usbhost for EHCI, usbotg PHY-access for the PHY regfile)
 * and the IRQ-owner probe must all exist.  Missing pieces -> NOT_READY
 * before any register access. */
static int qualified(const struct i9100_hsic_host *h)
{
	const struct i9100_hsic_shared_ops *s=h->io.shared;
	if(!s||!s->claim||!s->validate||!s->release)return 0;
	return h->io.clock_acquire&&h->io.clock_check&&
		h->io.clock_release&&h->io.phy_acquire&&
		h->io.phy_check&&h->io.phy_release&&h->io.phy_refs&&
		h->io.irq_in_use;
}

/* Per-domain access qualification, checked immediately before EVERY
 * actual read/write (not once per transaction - a clock lease may be
 * stolen mid-transaction):
 *   EHCI window      -> usbhost clock_held && clock_check()==0
 *   PHY window       -> usbotg access phy_held && phy_check()==0
 *   PMU/GPIO2 windows-> always reachable plain registers
 * An unqualified access is a strict fault, never a silent gated read:
 * a 0xffffffff bus-return must never be mistaken for a real register
 * value (in particular never for "host powered down/cold"). */
static int dom_check(struct i9100_hsic_host *h,unsigned w)
{
	if(w==I9100_HSIC_EHCI){
		if(!h->clock_held)return set_fault(h,I9100_HSIC_NOT_READY);
		return h->io.clock_check(h->io.cookie);
	}
	if(w==I9100_HSIC_PHY){
		if(!h->phy_held)return set_fault(h,I9100_HSIC_NOT_READY);
		return h->io.phy_check(h->io.cookie);
	}
	return 0;
}

/* Qualified read/write: the access is only issued after its domain
 * clock proof. */
static int q_rd(struct i9100_hsic_host *h,unsigned w,unsigned o,uint32_t *out)
{
	int e=dom_check(h,w);
	if(e)return e;
	*out=h->io.read32(h->io.cookie,w,o);
	return 0;
}
static int q_wr(struct i9100_hsic_host *h,unsigned w,unsigned o,uint32_t v)
{
	int e=dom_check(h,w);
	if(e)return e;
	h->io.write32(h->io.cookie,w,o,v);
	return 0;
}

/* Field ledger.  Every host/shared bit the module changes is recorded:
 * saved = pre-state, wrt = last value we wrote, modified = still owed a
 * restore to saved, tracked = included in foreign-drift checks. */
enum { F_ETC, F_PMU, F_PHYCLK, F_PHYPWR, F_PHY1CON, F_RSTCON, F_INSN,
	F_COUNT };
struct hsic_field { unsigned window,offset; uint32_t mask;
	unsigned shared,restore; };
static const struct hsic_field hsic_fields[F_COUNT] = {
	{ I9100_HSIC_GPIO2, I9100_HSIC_ETC6PUD, I9100_HSIC_OVERCUR_MASK, 1, 1 },
	/* Vendor exynos_usb_phy_control() writes the whole PMU word (=1)
	 * because the factory sequence owns that page alone; this module
	 * only owns the analog host-power switch bit0.  Saving, writing and
	 * restoring under the exact owned mask keeps every neighboring PMU
	 * bit (device 0x704, other clock/power bits) untouched - unknown
	 * bits are never cleared or adopted as ours. */
	{ I9100_HSIC_PMU,  I9100_HSIC_PMU_HOST, 1U,                   1, 1 },
	{ I9100_HSIC_PHY,  I9100_HSIC_PHYCLK,
	  I9100_HSIC_CLKSEL_MASK|I9100_HSIC_P1_COMMON_N,                1, 1 },
	{ I9100_HSIC_PHY,  I9100_HSIC_PHYPWR,  I9100_HSIC_HOST_MASK,    1, 1 },
	{ I9100_HSIC_PHY,  I9100_HSIC_PHY1CON, I9100_HSIC_FPENABLEN,    1, 1 },
	{ I9100_HSIC_PHY,  I9100_HSIC_RSTCON,
	  I9100_HSIC_LINK_SWRST|I9100_HSIC_PHY1_SWRST,                  1, 1 },
	{ I9100_HSIC_EHCI, I9100_HSIC_INSNREG00, I9100_HSIC_ENA_DMA_INCR,0, 1 },
};
static uint32_t *saved_p(struct i9100_hsic_host *h,unsigned f)
{
	switch(f){
	case F_ETC:return &h->saved_etc;
	case F_PMU:return &h->saved_pmu;
	case F_PHYCLK:return &h->saved_phyclk;
	case F_PHYPWR:return &h->saved_phypwr;
	case F_PHY1CON:return &h->saved_phy1con;
	case F_RSTCON:return &h->saved_rstcon;
	default:return &h->saved_insn;
	}
}
static uint32_t *wrt_p(struct i9100_hsic_host *h,unsigned f)
{
	switch(f){
	case F_ETC:return &h->wrt_etc;
	case F_PMU:return &h->wrt_pmu;
	case F_PHYCLK:return &h->wrt_phyclk;
	case F_PHYPWR:return &h->wrt_phypwr;
	case F_PHY1CON:return &h->wrt_phy1con;
	case F_RSTCON:return &h->wrt_rstcon;
	default:return &h->wrt_insn;
	}
}
static uint32_t *prior_p(struct i9100_hsic_host *h,unsigned f)
{
	switch(f){
	case F_ETC:return &h->prior_etc;
	case F_PMU:return &h->prior_pmu;
	case F_PHYCLK:return &h->prior_phyclk;
	case F_PHYPWR:return &h->prior_phypwr;
	case F_PHY1CON:return &h->prior_phy1con;
	case F_RSTCON:return &h->prior_rstcon;
	default:return &h->prior_insn;
	}
}

/* Monotonic clock + transaction deadline.  A frozen, regressing or
 * over-budget time source is an honest TIMEOUT fault. */
static int check_ns(struct i9100_hsic_host *h)
{
	uint64_t t=h->io.now_ns(h->io.cookie);
	if(t<h->last_ns||(h->deadline_ns&&t>h->deadline_ns))
		return set_fault(h,I9100_HSIC_TIMEOUT);
	h->last_ns=t;
	return 0;
}

/* Every explicit bounded transaction (enable, each close/cleanup retry)
 * arms a FRESH budget: the enable deadline must never masquerade as a
 * whole-resource-lifetime limit.  A regressing clock or a budget
 * addition that would overflow is an honest TIMEOUT fault, not a hidden
 * extension. */
static int budget_begin(struct i9100_hsic_host *h)
{
	uint64_t t=h->io.now_ns(h->io.cookie);
	if(t<h->last_ns||t>0xffffffffffffffffULL-I9100_HSIC_TXN_BUDGET_NS)
		return set_fault(h,I9100_HSIC_TIMEOUT);
	h->last_ns=t;h->deadline_ns=t+I9100_HSIC_TXN_BUDGET_NS;
	return 0;
}

/* delay_us is void: verify elapsed time through now_ns.  The delay must
 * cover at least the requested time and keep the transaction inside its
 * budget; overshoot is tolerated. */
static int hs_delay(struct i9100_hsic_host *h,unsigned us)
{
	uint64_t t0=h->io.now_ns(h->io.cookie),t1;
	if(t0<h->last_ns)return set_fault(h,I9100_HSIC_TIMEOUT);
	h->io.delay_us(h->io.cookie,us);
	t1=h->io.now_ns(h->io.cookie);
	if(t1<t0||t1-t0<(uint64_t)us*1000ULL)
		return set_fault(h,I9100_HSIC_TIMEOUT);
	h->last_ns=t1;
	return check_ns(h);
}

/* Lease helpers.  A held lease is reused for cleanup retry - never
 * silently re-claimed while still registered as ours. */
static int lease_valid(struct i9100_hsic_host *h)
{
	int e=h->io.shared->validate(h->io.shared_cookie,&h->lease);
	if(!e)return 0;
	if(e==I9100_HSIC_BUSY)return I9100_HSIC_BUSY;
	/* A validation error means "IO is not proven serialized" - NOT "the
	 * lease is gone".  The provider may only be transiently unable to
	 * answer; destroying our copy would strand its still-live lease.
	 * Keep owner/generation/address intact: normal IO is refused here,
	 * an explicit same-owner release() can still hand it back. */
	return set_fault(h,I9100_HSIC_OWNER);
}

static int txn_begin(struct i9100_hsic_host *h)
{
	const struct i9100_hsic_shared_ops *s=h->io.shared;
	int e;
	if(!s||!s->claim)return I9100_HSIC_NOT_READY;
	if(h->lease.active)return lease_valid(h);
	/* The provider issues identity directly into the long-lived slot
	 * &h->lease: owner = our registered actor (shared_cookie), address
	 * = the slot itself.  A partial claim may still have left a live
	 * lease there - it is kept as a cleanup obligation. */
	e=s->claim(h->io.shared_cookie,&h->lease);
	if(e){
		if(e==I9100_HSIC_BUSY)return e;
		return set_fault(h,e);
	}
	if(!h->lease.active||h->lease.address!=(uintptr_t)&h->lease||
		h->lease.owner!=(uintptr_t)h->io.shared_cookie||
		!h->lease.generation){
		/* The claim reported success but the slot is not a sane live
		 * lease issued to us: zero it so nothing stale is ever
		 * validate()d or release()d as ours. */
		h->lease=(struct i9100_hsic_shared_lease){0,0,0,0};
		return set_fault(h,I9100_HSIC_IO);
	}
	return 0;
}

static int txn_end(struct i9100_hsic_host *h)
{
	int e;
	if(!h->lease.active)return 0;
	e=h->io.shared->release(h->io.shared_cookie,&h->lease);
	if(e)return e; /* lease stays held for a same-owner retry */
	h->lease.active=0;
	return 0;
}

/* Peer-domain fact for the common CLKSEL: usbotg refs held by actors
 * OTHER than this host - the provider's real "a peer device is running
 * on the shared PHY" count (our own PHY-access hold is excluded).  A
 * negative answer is an honest "unprovable" verdict, never guessed. */
static int phy_peer_refs(struct i9100_hsic_host *h)
{
	return h->io.phy_refs?h->io.phy_refs(h->io.cookie):
		I9100_HSIC_NOT_READY;
}
/* Common-CLKSEL admission for the enable direction - checked under the
 * held lease BEFORE the first shared store of the transaction.  The
 * factory profile wants the shared select at 24M (the same value the
 * device profile uses): a live select already matching is ours to
 * rewrite; a DIFFERENT live select under a peer-held usbotg domain is a
 * foreign running frequency - refused with zero related stores.  An
 * unreadable/all-ones PHYCLK is an IO fault, never a valid select. */
static int phy_clksel_ready(struct i9100_hsic_host *h)
{
	uint32_t cur;int e,r;
	e=q_rd(h,I9100_HSIC_PHY,I9100_HSIC_PHYCLK,&cur);
	if(e)return e;
	if(cur==0xffffffffU)return set_fault(h,I9100_HSIC_IO);
	if((cur&I9100_HSIC_CLKSEL_MASK)!=I9100_HSIC_CLKSEL_24M){
		r=phy_peer_refs(h);
		if(r<0)return r; /* peer fact unprovable: refuse */
		if(r>0)return I9100_HSIC_STATE; /* peer owns the domain */
	}
	return 0;
}
/* Effective write mask for the PHYCLK field: CLKSEL is COMMON - only
 * written while the live select already matches the target (a rewrite
 * inside our mask) or while no peer owns the device domain.  Enable
 * (restore=0): a conflicting select under a live peer is a refusal, an
 * unprovable peer fact an error.  Restore (restore=1): the peer's live
 * select is preserved and only our own P1_COMMON_N bit is restored -
 * close must never flip a running peer's frequency back to the saved
 * historical value; the same narrowing applies when the peer fact
 * cannot be proven. */
static int phyclk_mask(struct i9100_hsic_host *h,uint32_t target,
	uint32_t cur,int restore,uint32_t *mask)
{
	uint32_t m=hsic_fields[F_PHYCLK].mask;
	int r;
	if((cur&I9100_HSIC_CLKSEL_MASK)==(target&I9100_HSIC_CLKSEL_MASK))
		{*mask=m;return 0;}
	r=phy_peer_refs(h);
	if(r<0){if(!restore)return r;m&=~I9100_HSIC_CLKSEL_MASK;}
	else if(r>0){
		if(!restore)return I9100_HSIC_STATE;
		m&=~I9100_HSIC_CLKSEL_MASK;
	}
	*mask=m;return 0;
}
/* Shared-domain write, only while the provider lease validates.  The
 * field ledger records the ATTEMPT: saved is captured lazily from the
 * pre-write read (a PHY-domain read before PMU host power is gated and
 * would return garbage, never real state), wrt gets the attempted word,
 * modified/tracked are marked BEFORE the store.  A store may partially
 * land even when its readback fails: on mismatch the field becomes
 * suspect and stays owed - never silently "never written".  `restore`
 * narrows the common-CLKSEL bits of a PHYCLK store when a peer owns
 * them (see phyclk_mask); every other field uses its full ownmask. */
static int sh_write(struct i9100_hsic_host *h,unsigned f,uint32_t target,
	int restore)
{
	const struct hsic_field *fl=&hsic_fields[f];
	uint32_t cur,want,mask=fl->mask;
	int e;
	if(!fl->shared||!h->lease.active)
		return set_fault(h,I9100_HSIC_STATE);
	e=check_ns(h);if(e)return e;
	e=lease_valid(h);if(e)return e;
	e=q_rd(h,fl->window,fl->offset,&cur);if(e)return e;
	if(f==F_PHYCLK){e=phyclk_mask(h,target,cur,restore,&mask);if(e)return e;}
	want=(cur&~mask)|(target&mask);
	if(!(h->seen&(1U<<f))){*saved_p(h,f)=cur;h->seen|=1U<<f;}
	*wrt_p(h,f)=want;
	*prior_p(h,f)=cur;
	h->tracked|=1U<<f;
	if(fl->restore)h->modified|=1U<<f;
	e=q_wr(h,fl->window,fl->offset,want);if(e)return e;
	e=q_rd(h,fl->window,fl->offset,&cur);if(e)return e;
	if((cur&mask)!=(target&mask)){
		h->suspect|=1U<<f;
		return set_fault(h,I9100_HSIC_IO);
	}
	h->suspect&=~(1U<<f);
	return 0;
}

/* Own-window (EHCI) write; not part of the shared lease but ledgered and
 * gated by the clock like every EHCI access.  Same attempt/suspect
 * accounting as sh_write. */
static int own_write(struct i9100_hsic_host *h,unsigned f,uint32_t target)
{
	const struct hsic_field *fl=&hsic_fields[f];
	uint32_t cur,want;
	int e=check_ns(h);
	if(e)return e;
	e=q_rd(h,fl->window,fl->offset,&cur);if(e)return e;
	want=(cur&~fl->mask)|(target&fl->mask);
	if(!(h->seen&(1U<<f))){*saved_p(h,f)=cur;h->seen|=1U<<f;}
	*wrt_p(h,f)=want;
	*prior_p(h,f)=cur;
	if(fl->restore)h->modified|=1U<<f;
	e=q_wr(h,fl->window,fl->offset,want);if(e)return e;
	e=q_rd(h,fl->window,fl->offset,&cur);if(e)return e;
	if((cur&fl->mask)!=(target&fl->mask)){
		h->suspect|=1U<<f;
		return set_fault(h,I9100_HSIC_IO);
	}
	h->suspect&=~(1U<<f);
	return 0;
}

/* Clock gates: acquire once, then the matching check() proves every
 * gated-domain access.  0 = held and on.  clock_* is the usbhost gate
 * (EHCI), phy_* is the usbotg PHY-access clock (shared with CDC). */
static int clock_on(struct i9100_hsic_host *h)
{
	int e;
	if(!h->io.clock_acquire||!h->io.clock_check||!h->io.clock_release)
		return I9100_HSIC_NOT_READY;
	if(h->clock_held)return h->io.clock_check(h->io.cookie);
	e=h->io.clock_acquire(h->io.cookie);
	if(e)return e;
	h->clock_held=1;
	e=h->io.clock_check(h->io.cookie);
	if(e){
		int ce=h->io.clock_release(h->io.cookie);
		if(!ce)h->clock_held=0;
		return e;
	}
	return 0;
}

static int clock_off(struct i9100_hsic_host *h)
{
	int e;
	if(!h->clock_held)return 0;
	e=h->io.clock_release(h->io.cookie);
	if(e)return e;
	h->clock_held=0;
	return 0;
}

static int phy_on(struct i9100_hsic_host *h)
{
	int e;
	if(!h->io.phy_acquire||!h->io.phy_check||!h->io.phy_release)
		return I9100_HSIC_NOT_READY;
	if(h->phy_held)return h->io.phy_check(h->io.cookie);
	e=h->io.phy_acquire(h->io.cookie);
	if(e)return e;
	h->phy_held=1;
	e=h->io.phy_check(h->io.cookie);
	if(e){
		int ce=h->io.phy_release(h->io.cookie);
		if(!ce)h->phy_held=0;
		return e;
	}
	return 0;
}

static int phy_off(struct i9100_hsic_host *h)
{
	int e;
	if(!h->phy_held)return 0;
	e=h->io.phy_release(h->io.cookie);
	if(e)return e;
	h->phy_held=0;
	return 0;
}

/* Vendor exynos4_usb_phy1_init() order, per-field ledgered. */
static int phy1_init_seq(struct i9100_hsic_host *h)
{
	int e;
	e=sh_write(h,F_ETC,I9100_HSIC_OVERCUR_MASK,0);if(e)return e;
	e=sh_write(h,F_PMU,1U,0);if(e)return e;
	e=sh_write(h,F_PHYCLK,I9100_HSIC_CLKSEL_24M,0);if(e)return e;
	e=sh_write(h,F_PHYPWR,0,0);if(e)return e;
	e=sh_write(h,F_PHY1CON,I9100_HSIC_FPENABLEN,0);if(e)return e;
	e=sh_write(h,F_RSTCON,I9100_HSIC_LINK_SWRST|I9100_HSIC_PHY1_SWRST,0);
	if(e)return e;
	e=hs_delay(h,10);if(e)return e;
	e=sh_write(h,F_RSTCON,0,0);if(e)return e;
	return hs_delay(h,80);
}

/* EHCI capability qualification.  0 = qualified; <0 refusal.
 * cap==0xffffffff means the window is unreachable/garbage; a zero cap at
 * cold means the HC is simply unpowered (callers handle it).  caplength
 * must be dword-aligned and keep the operational regs inside the 256-byte
 * window; version must be EHCI 1.0; N_PORTS must cover port index 2. */
static int ehci_qual(struct i9100_hsic_host *h,uint32_t cap,int cold_check)
{
	uint32_t cl=cap&0xffU,ver=(cap>>16)&0xffffU,hcs,hcc;
	int e;
	if(cap==0xffffffffU)return I9100_HSIC_IO;
	if(!cl||(cl&3U)||cl+0x20U>0x100U)return I9100_HSIC_STATE;
	if(ver!=I9100_HSIC_HCIVERSION)return I9100_HSIC_STATE;
	e=q_rd(h,I9100_HSIC_EHCI,4,&hcs);if(e)return e;
	if(hcs==0xffffffffU)return I9100_HSIC_IO;
	if((hcs&0xfU)<I9100_HSIC_MIN_PORTS)return I9100_HSIC_STATE;
	e=q_rd(h,I9100_HSIC_EHCI,8,&hcc);if(e)return e;
	if(hcc==0xffffffffU)return I9100_HSIC_IO;
	if(cold_check){
		uint32_t cmd,sts;
		e=q_rd(h,I9100_HSIC_EHCI,cl+I9100_HSIC_USBCMD,&cmd);
		if(e)return e;
		e=q_rd(h,I9100_HSIC_EHCI,cl+I9100_HSIC_USBSTS,&sts);
		if(e)return e;
		if(cmd==0xffffffffU||sts==0xffffffffU)return I9100_HSIC_IO;
		if((cmd&I9100_HSIC_CMD_ACTIVE)||
			!(sts&I9100_HSIC_STS_HCH)||
			(sts&(I9100_HSIC_STS_ASS|I9100_HSIC_STS_PSS)))
			return I9100_HSIC_STATE;
	}
	h->caplength=cl;h->capversion=ver;
	h->hcs_params=hcs;h->hcc_params=hcc;
	return 0;
}

/* Write-authority admission, re-proven AFTER the real provider lease is
 * held and inside the same transaction as the shared writes it guards.
 * The pre-claim cold probe cannot see a peer that powered the host PHY
 * or started the HC in the claim window; the held lease makes this the
 * last honest look before a single shared/host write.  A refusal only
 * hands back our own lease/clocks through the unified cleanup - foreign
 * state is never powered down or restored over.  A pre-set PMU host bit
 * is not disqualifying by itself (the analog switch is ledgered through
 * saved_pmu); the cold criteria are the PHYPWR power-down bits, a
 * halted/schedule-free HC and an unborrowed IRQ owner. */
static int admit(struct i9100_hsic_host *h)
{
	uint32_t v;
	int e;
	e=q_rd(h,I9100_HSIC_PHY,I9100_HSIC_PHYPWR,&v);if(e)return e;
	if(v==0xffffffffU)return set_fault(h,I9100_HSIC_IO);
	if(!(v&I9100_HSIC_STD_APD))return I9100_HSIC_STATE;
	e=q_rd(h,I9100_HSIC_PMU,I9100_HSIC_PMU_HOST,&v);if(e)return e;
	if(v==0xffffffffU)return set_fault(h,I9100_HSIC_IO);
	e=q_rd(h,I9100_HSIC_EHCI,0,&v);if(e)return e;
	if(v==0xffffffffU)return set_fault(h,I9100_HSIC_IO);
	if(v){e=ehci_qual(h,v,1);if(e)return e;}
	e=h->io.irq_in_use?h->io.irq_in_use(h->io.cookie):0;
	if(e<0)return e;
	if(e)return I9100_HSIC_STATE;
	/* Common-CLKSEL admission LAST, still inside the held lease and
	 * before a single shared store: a live conflicting select owned
	 * by a peer device refuses the whole enable; an equal select
	 * coexists. */
	return phy_clksel_ready(h);
}

/* Vendor phy_delay: <=200x1us for the powered capability word, then
 * qualify.  Probe happens BEFORE the INSNREG write. */
static int ehci_power_probe(struct i9100_hsic_host *h)
{
	uint32_t cap=0;
	unsigned tries;
	int e;
	for(tries=0;tries<200U;tries++){
		e=q_rd(h,I9100_HSIC_EHCI,0,&cap);if(e)return e;
		if(cap)break;
		e=hs_delay(h,1);if(e)return e;
	}
	if(!cap)return set_fault(h,I9100_HSIC_TIMEOUT);
	e=ehci_qual(h,cap,0);
	if(e==I9100_HSIC_IO)return set_fault(h,e);
	return e;
}

/* Post-init capability snapshot for status. */
static int capture_op(struct i9100_hsic_host *h)
{
	uint32_t op=h->caplength;
	int e=q_rd(h,I9100_HSIC_EHCI,op+I9100_HSIC_USBCMD,&h->usbcmd);
	if(e)return e;
	return q_rd(h,I9100_HSIC_EHCI,op+I9100_HSIC_USBSTS,&h->usbsts);
}

/* Foreign-drift check: any field still owed a restore - shared-domain
 * AND the own-window INSNREG - that no longer reads what WE last wrote
 * is foreign change, including our own partial restore (which updates
 * wrt and is therefore never misread as drift).  modified, not tracked,
 * is the gate: a field already restored to saved is legitimately not
 * our value any more, and a written EHCI field needs the same
 * current/prior/written qualification as the shared ones. */
static int foreign_drift(struct i9100_hsic_host *h,int *drifted)
{
	unsigned f;
	*drifted=0;
	for(f=0;f<F_COUNT;f++){
		const struct hsic_field *fl=&hsic_fields[f];
		uint32_t cur,em=fl->mask;
		int e;
		if(!(h->modified&(1U<<f)))continue;
		e=q_rd(h,fl->window,fl->offset,&cur);if(e)return e;
		/* A peer's CLKSEL is not our field: while a peer owns the
		 * usbotg domain, drift on the common select bits is theirs,
		 * not foreign interference with our write.  An unprovable
		 * peer fact retains everything (error) rather than possibly
		 * masking a real foreign change. */
		if(f==F_PHYCLK&&
			(cur&I9100_HSIC_CLKSEL_MASK)!=
				(*wrt_p(h,f)&I9100_HSIC_CLKSEL_MASK)){
			int r=phy_peer_refs(h);
			if(r<0)return r;
			if(r>0)em&=~I9100_HSIC_CLKSEL_MASK;
		}
		if((cur&em)==(*wrt_p(h,f)&em))continue;
		/* a suspect field may legitimately still read its pre-store
		 * value: the attempt failed, but nothing foreign landed. */
		if((h->suspect&(1U<<f))&&
			(cur&em)==(*prior_p(h,f)&em))continue;
		*drifted=1;
		return 0;
	}
	return 0;
}

/* Restore every still-modified shared field to its saved value, in
 * vendor phy1_exit order: the powered PHY-regfile fields first (their
 * power-down bits only make sense while the analog host power is still
 * applied), the GPIO window, and the PMU host-power bit LAST.  A field
 * already reading its saved value is cleared without a
 * redundant write.  A suspect field is only restored when the surviving
 * value is provably ours (reads back == attempted wrt); if it reads
 * neither wrt nor saved the surviving bits cannot be proven ours, so it
 * is retained as an honest OWNER instead of blind-restoring over what
 * may be foreign data. */
static const unsigned char restore_order[] =
	{F_RSTCON,F_PHY1CON,F_PHYPWR,F_PHYCLK,F_ETC,F_PMU};
static int restore_seq(struct i9100_hsic_host *h)
{
	unsigned i;
	int e,first=0;
	for(i=0;i<sizeof(restore_order);i++){
		unsigned f=restore_order[i];
		const struct hsic_field *fl=&hsic_fields[f];
		uint32_t cur,em;
		if(!(h->modified&(1U<<f)))continue;
		/* Vendor phy1_exit order: host analog power (PMU 0x708) is only
		 * dropped after every powered PHY field has been restored.  Keep
		 * the domain powered while a restore is still owed so the next
		 * retry can still write the power-down bits. */
		if(f==F_PMU&&first)continue;
		e=q_rd(h,fl->window,fl->offset,&cur);
		if(e){if(!first)first=e;continue;}
		/* For the common PHYCLK the restore acts only on the bits we
		 * own right now: a peer's live CLKSEL is never part of the
		 * "still owed" comparison - we restore our own P1_COMMON_N
		 * and leave the peer's frequency exactly as it runs. */
		em=fl->mask;
		if(f==F_PHYCLK){
			e=phyclk_mask(h,*saved_p(h,f),cur,1,&em);
			if(e){if(!first)first=e;continue;}
		}
		if((cur&em)==(*saved_p(h,f)&em)){
			h->modified&=~(1U<<f);h->suspect&=~(1U<<f);continue;
		}
		if((h->suspect&(1U<<f))&&(cur&em)!=(*wrt_p(h,f)&em)&&
			(cur&em)!=(*prior_p(h,f)&em)){
			if(!first)first=I9100_HSIC_OWNER;
			continue;
		}
		e=sh_write(h,f,*saved_p(h,f),1);
		if(!e)h->modified&=~(1U<<f);
		else if(!first)first=e;
	}
	return first;
}

/* INSNREG gets the same provable-ours restore as the shared fields: a
 * field already reading saved is cleared without a redundant write; a
 * suspect surviving word is only overwritten when it proves to be our
 * attempt (wrt) or the pre-store value (prior) - anything else is an
 * honest OWNER retain, never a blind cover of foreign bits. */
static int insn_restore(struct i9100_hsic_host *h)
{
	const struct hsic_field *fl=&hsic_fields[F_INSN];
	uint32_t cur;
	int e;
	if(!(h->modified&(1U<<F_INSN)))return 0;
	e=q_rd(h,fl->window,fl->offset,&cur);if(e)return e;
	if((cur&fl->mask)==(h->saved_insn&fl->mask)){
		h->modified&=~(1U<<F_INSN);h->suspect&=~(1U<<F_INSN);
		return 0;
	}
	if((h->suspect&(1U<<F_INSN))&&
		(cur&fl->mask)!=(h->wrt_insn&fl->mask)&&
		(cur&fl->mask)!=(h->prior_insn&fl->mask))
		return I9100_HSIC_OWNER;
	e=own_write(h,F_INSN,h->saved_insn);
	if(!e)h->modified&=~(1U<<F_INSN);
	return e;
}

/* EHCI silence proof.  1 = silent, 0 = busy, <0 error. */
static int ehci_silent(struct i9100_hsic_host *h)
{
	uint32_t cap,cl,op,cmd,sts,hcs;
	int e;
	e=q_rd(h,I9100_HSIC_EHCI,0,&cap);if(e)return e;
	if(!cap||cap==0xffffffffU)return I9100_HSIC_IO;
	cl=cap&0xffU;
	if(!cl||(cl&3U)||cl+0x20U>0x100U)return I9100_HSIC_IO;
	if(cl!=h->caplength||((cap>>16)&0xffffU)!=h->capversion)
		return I9100_HSIC_IO;
	e=q_rd(h,I9100_HSIC_EHCI,4,&hcs);if(e)return e;
	if(hcs==0xffffffffU)return I9100_HSIC_IO;
	if((hcs&0xfU)<I9100_HSIC_MIN_PORTS)return I9100_HSIC_IO;
	op=cl;
	e=q_rd(h,I9100_HSIC_EHCI,op+I9100_HSIC_USBCMD,&cmd);if(e)return e;
	e=q_rd(h,I9100_HSIC_EHCI,op+I9100_HSIC_USBSTS,&sts);if(e)return e;
	if(cmd==0xffffffffU||sts==0xffffffffU)return I9100_HSIC_IO;
	if(cmd&I9100_HSIC_CMD_ACTIVE)return 0;
	if(!(sts&I9100_HSIC_STS_HCH))return 0;
	if(sts&(I9100_HSIC_STS_ASS|I9100_HSIC_STS_PSS))return 0;
	e=h->io.irq_in_use?h->io.irq_in_use(h->io.cookie):0;
	if(e<0)return e; /* a failed query is an error, not silence */
	if(e)return 0;  /* a borrowed IRQ owner is busy, not silent */
	return 1;
}

int i9100_hsic_host_init(struct i9100_hsic_host *h,int enabled,
	const struct i9100_hsic_host_io *io,int verified)
{
	if(!h||!io_ok(io)||(uintptr_t)h==(uintptr_t)io->cookie)
		return I9100_HSIC_ARGUMENT;
	/* Refuse to clobber a live or tombstoned handle: re-init would
	 * silently abandon held clock/provider resources. */
	if(h->self==(uintptr_t)h&&
		(h->initialized||h->configured||h->closed||h->lease.active||
		 h->clock_held))
		return I9100_HSIC_STATE;
	memset(h,0,sizeof(*h));
	h->self=(uintptr_t)h;
	h->io=*io;
	h->initialized=1;
	h->state=I9100_HSIC_OFF;
	if(!verified||enabled!=1){h->enabled=0;return I9100_HSIC_DISABLED;}
	if(h->io.lock(h->io.cookie)){h->initialized=0;return I9100_HSIC_BUSY;}
	h->enabled=1;
	/* No register access at init: gated-domain reads need a clock and
	 * shared writes need a provider lease - both only live in
	 * enable()/close(). */
	h->io.unlock(h->io.cookie);
	return 0;
}

int i9100_hsic_host_enable(struct i9100_hsic_host *h)
{
	uint32_t cap;
	int e,ce;
	if(!valid(h))return I9100_HSIC_ARGUMENT;
	if(!h->enabled||h->closed)return I9100_HSIC_DISABLED;
	if(h->fault)return I9100_HSIC_STATE;
	if(h->configured)return 0;
	if(h->io.lock(h->io.cookie))return I9100_HSIC_BUSY;
	h->closing=0;
	/* F1: full resource qualification before any domain access. */
	if(!qualified(h)){h->io.unlock(h->io.cookie);return I9100_HSIC_NOT_READY;}
	/* Vendor order: the PHY-access clock (usbotg) comes up first - the
	 * cold PHYPWR probe below reads the shared regfile while the analog
	 * host power is still off - then the usbhost gate for EHCI. */
	e=phy_on(h);
	if(e){h->error=e;h->io.unlock(h->io.cookie);return e;}
	e=clock_on(h);
	if(e){int ce2=phy_off(h);if(ce2)h->cleanup_error=ce2;
		h->error=e;h->io.unlock(h->io.cookie);return e;}
	e=budget_begin(h);if(e)goto fail;
	/* Cold PHY (vendor exynos4210_usb_phy1_is_on): PHYPWR is an honest
	 * real read under the held access clock - all-ones means the regfile
	 * is still unreachable even with the clock, a powered host PHY (APD
	 * clear) is a foreign runner, both refused.  Never judge cold from
	 * a gated/garbage read. */
	e=q_rd(h,I9100_HSIC_PHY,I9100_HSIC_PHYPWR,&cap);
	if(e)goto fail;
	if(cap==0xffffffffU){e=set_fault(h,I9100_HSIC_IO);goto fail;}
	if(!(cap&I9100_HSIC_STD_APD)){
		e=I9100_HSIC_STATE;goto fail;
	}
	/* Cold EHCI: a live capability word with a running/active HC is a
	 * foreign user - refuse instead of adopting or resetting it. */
	e=q_rd(h,I9100_HSIC_EHCI,0,&cap);
	if(e)goto fail;
	if(cap==0xffffffffU){e=set_fault(h,I9100_HSIC_IO);goto fail;}
	if(cap){e=ehci_qual(h,cap,1);if(e)goto fail;}
	e=txn_begin(h);if(e)goto fail;
	/* F1: admission is re-proven with the write authority actually
	 * held - a peer that raced the claim grant is refused before the
	 * first shared/host write, not adopted. */
	e=admit(h);
	if(!e)e=phy1_init_seq(h);
	if(!e)e=ehci_power_probe(h);
	if(!e)e=own_write(h,F_INSN,I9100_HSIC_ENA_DMA_INCR);
	if(!e)e=capture_op(h);
	if(!e){
		h->configured=1;h->state=I9100_HSIC_ACTIVE;
		h->generation=h->lease.generation;
		e=txn_end(h);
		if(e){h->cleanup_error=e;h->io.unlock(h->io.cookie);return e;}
		h->io.unlock(h->io.cookie);
		return 0;
	}
	/* Unified cleanup for every post-claim failure: restore the fields
	 * we actually wrote, try to drop the lease, keep the clocks only
	 * while shared work is still pending.  First error stays in ->error,
	 * cleanup failures land in ->cleanup_error; resources that could not
	 * be released stay held for the same owner's close(). */
	if(!h->fault)h->error=e;
	ce=restore_seq(h);
	{int re=txn_end(h);if(re)h->cleanup_error=re;}
	if(!h->lease.active&&!h->modified&&h->clock_held){
		int ce2=clock_off(h);if(ce2)h->cleanup_error=ce2;
	}
	if(!h->lease.active&&!h->modified&&h->phy_held){
		int ce2=phy_off(h);if(ce2)h->cleanup_error=ce2;
	}
	if(ce&&!h->cleanup_error)h->cleanup_error=ce;
	if(h->fault)h->state=I9100_HSIC_FAILED;
	h->io.unlock(h->io.cookie);
	return e;
fail:
	{int ce2=clock_off(h);if(ce2)h->cleanup_error=ce2;}
	{int ce2=phy_off(h);if(ce2)h->cleanup_error=ce2;}
	h->error=e;
	h->io.unlock(h->io.cookie);
	return e;
}

int i9100_hsic_host_close(struct i9100_hsic_host *h)
{
	int e,s,re;
	/* Tombstone: a fully-closed handle answers idempotently. */
	if(h&&h->self==(uintptr_t)h&&h->closed&&!h->initialized&&
		!h->configured&&!h->clock_held&&!h->phy_held&&!h->lease.active)
		return 0;
	if(!valid(h))return I9100_HSIC_ARGUMENT;
	if(h->io.lock(h->io.cookie))return I9100_HSIC_BUSY;
	/* A live child owns the schedule/EHCI window: releasing clocks or
	 * restoring PHY under it would strand in-flight descriptors. */
	if(h->children){h->io.unlock(h->io.cookie);return I9100_HSIC_BUSY;}
	if(!h->configured&&!h->clock_held&&!h->phy_held&&
		!h->lease.active&&!h->modified){
		h->enabled=0;h->initialized=0;h->closed=1;
		h->io.unlock(h->io.cookie);return 0;
	}
	h->closing=1;
	/* Each close/cleanup attempt is its own bounded transaction with a
	 * fresh budget - a parked host minutes after enable must still be
	 * closable, and a regressing clock is still caught. */
	e=budget_begin(h);if(e)goto retain;
	if(h->configured){
		if(!h->drained){
			/* Active teardown: EHCI/PHY access needs both clock leases
			 * back; missing providers or a dropped gate mean we cannot
			 * even prove silence - retain everything for the retry. */
			if(!qualified(h)){e=I9100_HSIC_NOT_READY;goto retain;}
			e=phy_on(h);if(e)goto retain;
			e=clock_on(h);if(e)goto retain;
			s=ehci_silent(h);
			if(s<=0){e=s?s:I9100_HSIC_BUSY;goto retain;}
			e=txn_begin(h);if(e)goto retain;
			h->state=I9100_HSIC_CLOSING;
			{int d=0;
			 e=foreign_drift(h,&d);
			 if(e){h->error=e;goto retain;}
			 if(d){
				re=txn_end(h);
				h->error=I9100_HSIC_OWNER;h->cleanup_error=re;
				goto retain_owner;
			 }}
			e=restore_seq(h);
			if(!e)e=insn_restore(h);
			if(e){re=txn_end(h);h->error=e;h->cleanup_error=re;
				goto retain_e;}
			h->drained=1; /* hardware quiesced: only handback remains */
		}
		/* Drained teardown: every shared/EHCI field is already restored
		 * to its saved value.  The only remaining obligation is handing
		 * the held provider lease and the clock leases back - the SAME
		 * lease, retried until the provider accepts.  Never re-run
		 * HC/PHY qualification on the powered-down domain, never
		 * re-activate hardware to "clean up", never adopt foreign
		 * state into the shadow ledger. */
		if(h->lease.active){
			if(!h->io.shared||!h->io.shared->release){
				e=I9100_HSIC_NOT_READY;goto retain;}
			e=txn_end(h);if(e){h->cleanup_error=e;goto retain_e;}
		}
		if(h->clock_held){
			e=clock_off(h);if(e){h->cleanup_error=e;goto retain_e;}
		}
		if(h->phy_held){
			e=phy_off(h);if(e){h->cleanup_error=e;goto retain_e;}
		}
		h->configured=0;h->state=I9100_HSIC_OFF;
	}
	/* Residual: shared fields still owed a restore (failed enable) or
	 * held lease/clocks.  Re-claim only when no live lease remains. */
	if(h->modified){
		if(!qualified(h)){e=I9100_HSIC_NOT_READY;goto retain;}
		e=phy_on(h);if(e)goto retain;
		e=clock_on(h);if(e)goto retain;
		e=txn_begin(h);if(e)goto retain;
		{int d=0;
		 e=foreign_drift(h,&d);
		 if(e){re=txn_end(h);h->error=e;h->cleanup_error=re;
			goto retain_e;}
		 if(d){
			re=txn_end(h);h->error=I9100_HSIC_OWNER;
			h->cleanup_error=re;goto retain_owner;}}
		e=restore_seq(h);
		if(!e)e=insn_restore(h);
		if(e){re=txn_end(h);h->error=e;h->cleanup_error=re;
			goto retain_e;}
		e=txn_end(h);if(e){h->cleanup_error=e;goto retain_e;}
	}
	if(h->lease.active){
		e=txn_end(h);if(e){h->error=e;h->cleanup_error=e;goto retain_e;}
	}
	if(h->clock_held){
		e=clock_off(h);
		if(e){h->error=e;h->cleanup_error=e;goto retain_e;}
	}
	if(h->phy_held){
		e=phy_off(h);
		if(e){h->error=e;h->cleanup_error=e;goto retain_e;}
	}
	h->closing=0;
	h->enabled=0;h->initialized=0;h->closed=1;
	h->io.unlock(h->io.cookie);
	return 0;
retain_owner:
	h->state=I9100_HSIC_ACTIVE;
	h->closing=0;h->io.unlock(h->io.cookie);
	return I9100_HSIC_OWNER;
retain_e:
	if(e!=I9100_HSIC_BUSY)h->state=I9100_HSIC_FAILED;
retain:
	h->closing=0;h->io.unlock(h->io.cookie);
	return e;
}

/* Software-state snapshot only: every returned value was captured while
 * the hardware was reachable - status performs NO register access and
 * therefore needs no clock/provider qualification; it may be called
 * while resources are parked (clocks released, host power off). */
int i9100_hsic_host_status(const struct i9100_hsic_host *h,
	struct i9100_hsic_host_status *out)
{
	struct i9100_hsic_host_status s;
	/* Errors never touch *out and never modify the handle; an out that
	 * aliases h itself is refused before any copy.  The overlap check is
	 * symmetric: out inside h, or h inside out's range, both refuse. */
	if(!out)return I9100_HSIC_ARGUMENT;
	if(h&&(uintptr_t)out>=(uintptr_t)h&&
		(uintptr_t)out<(uintptr_t)h+sizeof(*h))
		return I9100_HSIC_ARGUMENT;
	if(h&&(uintptr_t)h>=(uintptr_t)out&&
		(uintptr_t)h<(uintptr_t)out+sizeof(*out))
		return I9100_HSIC_ARGUMENT;
	if(!valid(h))return I9100_HSIC_ARGUMENT;
	if(h->io.lock(h->io.cookie))return I9100_HSIC_BUSY;
	memset(&s,0,sizeof(s));
	s.initialized=h->initialized;s.enabled=h->enabled;
	s.configured=h->configured;s.closing=h->closing;s.fault=h->fault;
	s.closed=h->closed;s.state=h->state;s.generation=h->generation;
	s.clock_held=h->clock_held;s.phy_held=h->phy_held;
	s.lease_active=h->lease.active;s.lease_generation=h->lease.generation;
	s.error=h->error;s.cleanup_error=h->cleanup_error;
	s.caplength=h->caplength;s.capversion=h->capversion;
	s.hcs_params=h->hcs_params;s.hcc_params=h->hcc_params;
	s.usbcmd=h->usbcmd;s.usbsts=h->usbsts;
	h->io.unlock(h->io.cookie);
	*out=s;
	return 0;
}

/* ---- Child borrow (EHCI schedule owner) ------------------------------
 * The child (i9100_ehci_host) does not own clocks/provider lease - it
 * borrows the enabled host's usbhost qualification for every EHCI
 * register access.  Registration is bounded by CHILD_MAX and keeps
 * close() BUSY until the child leaves. */
static int child_registered(struct i9100_hsic_host *h,const void *id)
{
	unsigned i;
	for(i=0;i<h->children;i++)if(h->child_ids[i]==id)return 1;
	return 0;
}
int i9100_hsic_host_child_open(struct i9100_hsic_host *h,void *id)
{
	int e;
	if(!valid(h)||!id||id==(void*)h||id==(void*)h->io.cookie)
		return I9100_HSIC_ARGUMENT;
	if(h->io.lock(h->io.cookie))return I9100_HSIC_BUSY;
	if(!h->enabled||h->closed||h->closing||!h->configured)
		e=I9100_HSIC_STATE;
	else if(child_registered(h,id)||h->children>=I9100_HSIC_CHILD_MAX)
		e=I9100_HSIC_BUSY;
	else{h->child_ids[h->children]=id;h->children++;e=0;}
	h->io.unlock(h->io.cookie);
	return e;
}
int i9100_hsic_host_child_close(struct i9100_hsic_host *h,void *id)
{
	unsigned i;
	if(!valid(h)||!id)return I9100_HSIC_ARGUMENT;
	if(h->io.lock(h->io.cookie))return I9100_HSIC_BUSY;
	for(i=0;i<h->children;i++)if(h->child_ids[i]==id)break;
	if(i==h->children){h->io.unlock(h->io.cookie);return I9100_HSIC_ARGUMENT;}
	for(;i+1<h->children;i++)h->child_ids[i]=h->child_ids[i+1];
	h->children--;
	h->io.unlock(h->io.cookie);
	return 0;
}
static int child_gate(struct i9100_hsic_host *h,const void *id,unsigned off)
{
	if(off>=0x100U||(off&3))return I9100_HSIC_ARGUMENT;
	if(!child_registered(h,id))return I9100_HSIC_OWNER;
	return 0;
}
int i9100_hsic_host_child_read(struct i9100_hsic_host *h,void *id,
	unsigned off,uint32_t *out)
{
	int e;
	if(!valid(h)||!id||!out)return I9100_HSIC_ARGUMENT;
	if(h->io.lock(h->io.cookie))return I9100_HSIC_BUSY;
	e=child_gate(h,id,off);
	if(!e)e=q_rd(h,I9100_HSIC_EHCI,off,out); /* live usbhost proof */
	h->io.unlock(h->io.cookie);
	return e;
}
int i9100_hsic_host_child_write(struct i9100_hsic_host *h,void *id,
	unsigned off,uint32_t v)
{
	int e;
	if(!valid(h)||!id)return I9100_HSIC_ARGUMENT;
	if(h->io.lock(h->io.cookie))return I9100_HSIC_BUSY;
	e=child_gate(h,id,off);
	if(!e)e=q_wr(h,I9100_HSIC_EHCI,off,v);
	h->io.unlock(h->io.cookie);
	return e;
}
