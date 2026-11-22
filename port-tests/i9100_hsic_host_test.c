/* SPDX-License-Identifier: BSD-2-Clause */
/* i9100_hsic_host core scenarios against the array-hardware facade.
 * R019 contract: full provider + BOTH clock leases (usbhost for EHCI,
 * usbotg PHY-access for the shared PHY regfile - PMU 0x708 is analog
 * power only, never an access gate), per-access domain qualification,
 * drained teardown phase (restore done -> release/clock handback only,
 * no powered-down re-qualification), held-lease reuse for cleanup
 * retry, HCHalted+full silence proof, strict capability qualification
 * (HCC/HCS/cap 0xffffffff refused), monotonic-time delay checks and
 * exact field restore.  The review-probe harness reuses
 * setup()/init_ok()/enable_ok()/close_ok() and the m/h/io globals. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "i9100_hsic_host_facade.h"

static struct i9100_hsic_model m;
static struct i9100_hsic_host h;
static struct i9100_hsic_host_io io;
static void setup(void)
{hsic_model_cold(&m);hsic_io_make(&io,&m);memset(&h,0,sizeof(h));}

static int init_ok(void)
{return i9100_hsic_host_init(&h,1,&io,1);}
static int enable_ok(void)
{return i9100_hsic_host_enable(&h);}
static int close_ok(void)
{return i9100_hsic_host_close(&h);}

static unsigned wr_idx(unsigned win,unsigned off)
{
	for(unsigned i=0;i<m.log_n;i++)
		if(m.log[i].win==win&&m.log[i].off==off)return i;
	return 0xffffffffU;
}
#define REG(w,o) (m.regs[(w)][(o)/4U])

/* 1. Default OFF: no IO, DISABLED on enable, close clean. */
static void default_off(void)
{
	setup();
	assert(i9100_hsic_host_init(&h,0,&io,1)==I9100_HSIC_DISABLED);
	assert(m.writes==0&&m.reads==0);
	assert(enable_ok()==I9100_HSIC_DISABLED);
	assert(close_ok()==0);
	assert(m.writes==0);
}

/* 2. Missing resources -> NOT_READY, zero writes AND zero gated reads. */
static void missing_callbacks(void)
{
	setup();hsic_io_make(&io,&m);io.shared=0;
	assert(init_ok()==0);
	assert(enable_ok()==I9100_HSIC_NOT_READY);
	assert(m.writes==0&&m.reads==0&&m.claim_calls==0&&!h.fault);
	assert(close_ok()==0);

	/* review-probe F1: all clock/irq callbacks NULL, provider present */
	setup();io.clock_acquire=0;io.clock_release=0;io.clock_check=0;
	io.irq_in_use=0;
	assert(init_ok()==0);
	assert(enable_ok()==I9100_HSIC_NOT_READY);
	assert(m.writes==0&&m.reads==0&&m.claim_calls==0&&m.clock_calls==0);
	assert(!h.fault&&!h.configured);
	/* io is copied at init: close, re-wire, re-init, then enable */
	assert(close_ok()==0);
	setup();assert(init_ok()==0);
	assert(enable_ok()==0&&close_ok()==0);

	/* partial provider tables are equally not-ready */
	setup();{struct i9100_hsic_shared_ops s=hsic_shared_ops;s.validate=0;
		io.shared=&s;assert(init_ok()==0);
		assert(enable_ok()==I9100_HSIC_NOT_READY&&!h.fault&&m.reads==0);}
	setup();{struct i9100_hsic_shared_ops s=hsic_shared_ops;s.release=0;
		io.shared=&s;assert(init_ok()==0);
		assert(enable_ok()==I9100_HSIC_NOT_READY&&m.writes==0);}
	setup();io.clock_check=0;assert(init_ok()==0);
	assert(enable_ok()==I9100_HSIC_NOT_READY&&m.reads==0);
	setup();io.clock_release=0;assert(init_ok()==0);
	assert(enable_ok()==I9100_HSIC_NOT_READY&&m.writes==0);
	setup();io.irq_in_use=0;assert(init_ok()==0);
	assert(enable_ok()==I9100_HSIC_NOT_READY&&m.reads==0);
	/* the usbotg PHY-access clock is equally required: without it the
	 * PHY regfile cannot be qualified and no read may be issued */
	setup();io.phy_acquire=0;assert(init_ok()==0);
	assert(enable_ok()==I9100_HSIC_NOT_READY&&m.reads==0&&m.phy_calls==0);
	setup();io.phy_check=0;assert(init_ok()==0);
	assert(enable_ok()==I9100_HSIC_NOT_READY&&m.reads==0);
	setup();io.phy_release=0;assert(init_ok()==0);
	assert(enable_ok()==I9100_HSIC_NOT_READY&&m.writes==0);
}

/* 3. Cold-adoption guard: powered host PHY -> STATE, retryable.  The
 * PHYPWR probe is a REAL read under the held usbotg access clock - an
 * APD-clear (powered) foreign PHY is refused even while PMU 0x708 analog
 * host power is off, never judged from a gated all-ones read. */
static void cold_reject(void)
{
	setup();assert(init_ok()==0);
	REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)&=~I9100_HSIC_STD_APD;
	assert(enable_ok()==I9100_HSIC_STATE);
	assert(m.writes==0&&!h.fault&&!m.clock_held&&!m.phy_held);
	REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)|=I9100_HSIC_STD_APD;
	assert(enable_ok()==0);
	assert(h.configured&&h.state==I9100_HSIC_ACTIVE);
	assert(m.clock_held&&m.phy_held&&!m.active_lease.active);
	assert(close_ok()==0);
}

/* 4. Vendor order + capability capture + lease released + restore. */
static void vendor_sequence(void)
{
	setup();assert(init_ok()==0);
	m.ns=1000;assert(enable_ok()==0);
	assert(wr_idx(I9100_HSIC_GPIO2,I9100_HSIC_ETC6PUD)<
		wr_idx(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST));
	assert(wr_idx(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)<
		wr_idx(I9100_HSIC_PHY,I9100_HSIC_PHYCLK));
	assert(wr_idx(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)<
		wr_idx(I9100_HSIC_PHY,I9100_HSIC_PHYPWR));
	assert(wr_idx(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)<
		wr_idx(I9100_HSIC_PHY,I9100_HSIC_PHY1CON));
	assert(wr_idx(I9100_HSIC_PHY,I9100_HSIC_PHY1CON)<
		wr_idx(I9100_HSIC_PHY,I9100_HSIC_RSTCON));
	/* probe (cap read) precedes the INSNREG write */
	assert(wr_idx(I9100_HSIC_EHCI,I9100_HSIC_INSNREG00)!=0xffffffffU);
	uint32_t e=REG(I9100_HSIC_GPIO2,I9100_HSIC_ETC6PUD);
	assert((e&I9100_HSIC_OVERCUR_MASK)==I9100_HSIC_OVERCUR_MASK);
	assert((e&~I9100_HSIC_OVERCUR_MASK)==
		(0x12345678U&~I9100_HSIC_OVERCUR_MASK));
	assert(REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==1);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)==0);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)&0x83U)==
		I9100_HSIC_CLKSEL_24M);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_RSTCON)&
		(I9100_HSIC_LINK_SWRST|I9100_HSIC_PHY1_SWRST))==0);
	assert(REG(I9100_HSIC_PHY,I9100_HSIC_PHY1CON)&I9100_HSIC_FPENABLEN);
	assert(REG(I9100_HSIC_EHCI,I9100_HSIC_INSNREG00)&I9100_HSIC_ENA_DMA_INCR);
	assert(m.ns==1000+90000U); /* 10us + 80us vendor delays */
	assert(h.caplength==0x20&&h.capversion==0x0100);
	assert(h.hcs_params==0x1113&&h.hcc_params==0xa010);
	assert(h.usbsts&I9100_HSIC_STS_HCH);
	assert(m.clock_held==1&&m.phy_held==1&&!h.lease.active);
	assert(h.generation==1);
	assert(close_ok()==0);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK);
	assert(REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==0);
	assert(!m.clock_held&&!m.phy_held&&!h.initialized&&h.closed);
}

/* 5. Provider busy: BUSY retryable, zero writes, second enable succeeds. */
static void claim_busy(void)
{
	setup();assert(init_ok()==0);
	m.claim_busy=1;
	assert(enable_ok()==I9100_HSIC_BUSY);
	assert(m.writes==0&&!h.fault&&!h.configured);
	m.claim_busy=0;
	assert(enable_ok()==0);
	assert(close_ok()==0);
}

/* 6. Close barrier: every active bit and a missing HCHalted blocks close
 * with resources retained; full silence lets teardown through. */
static void close_barrier(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	static const uint32_t cmd_bits[]={I9100_HSIC_CMD_RUN,
		I9100_HSIC_CMD_RESET,I9100_HSIC_CMD_PSE,I9100_HSIC_CMD_ASE};
	for(unsigned i=0;i<4;i++){
		HSIC_EHCI_CMD(&m)|=cmd_bits[i];
		assert(close_ok()==I9100_HSIC_BUSY);
		assert(h.configured&&m.clock_held);
		HSIC_EHCI_CMD(&m)&=~cmd_bits[i];
	}
	/* zero USBSTS cannot prove silence: HCHalted must be set */
	HSIC_EHCI_STS(&m)=0;
	assert(close_ok()==I9100_HSIC_BUSY&&h.configured);
	HSIC_EHCI_STS(&m)=I9100_HSIC_STS_HCH;
	HSIC_EHCI_STS(&m)|=I9100_HSIC_STS_ASS;
	assert(close_ok()==I9100_HSIC_BUSY);
	HSIC_EHCI_STS(&m)&=~I9100_HSIC_STS_ASS;
	HSIC_EHCI_STS(&m)|=I9100_HSIC_STS_PSS;
	assert(close_ok()==I9100_HSIC_BUSY);
	HSIC_EHCI_STS(&m)&=~I9100_HSIC_STS_PSS;
	assert(close_ok()==0);
	assert(!m.clock_held&&!m.phy_held&&!h.initialized);
}

/* 7. Borrowed IRQ owner blocks close until released. */
static void irq_borrowed(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	m.irq_held=1;
	assert(close_ok()==I9100_HSIC_BUSY&&h.configured);
	m.irq_held=0;
	assert(close_ok()==0);
}

/* 8. Peer CDC clobbers PHYPWR between transactions: close detects drift,
 * refuses to restore over foreign state, retains, same-owner retry. */
static void peer_drift(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	unsigned gen1=h.generation;
	assert(hsic_peer_cdc(&m,0xfeedU,0x1f80U,3U,0U)==0);
	unsigned wr_before=m.writes;
	assert(close_ok()==I9100_HSIC_OWNER);
	assert(h.configured&&m.clock_held&&m.phy_held&&h.initialized);
	assert(m.writes==wr_before);
	assert(h.error==I9100_HSIC_OWNER);
	assert(close_ok()==I9100_HSIC_OWNER);
	assert(m.writes==wr_before);
	assert(m.active_lease.generation==gen1+3U);
	/* a cooperative peer leaving the domain as we wrote it lets close
	 * finish through the normal restore path */
	assert(hsic_peer_cdc(&m,0xfeedU,h.wrt_phypwr,h.wrt_phyclk,0U)==0);
	assert(close_ok()==0);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK);
}

/* 9. Stale lease: provider invalidated mid-enable -> OWNER fault, no
 * writes leak, restart blocked, retained clock torn down by close. */
static void stale_lease(void)
{
	setup();assert(init_ok()==0);
	m.stolen=1;
	assert(enable_ok()==I9100_HSIC_OWNER);
	assert(h.fault&&h.error==I9100_HSIC_OWNER);
	assert(m.writes==0);
	assert(enable_ok()==I9100_HSIC_STATE);
	assert(close_ok()==0);
	m.stolen=0;
}

/* 10. Dropped shared write -> IO fault, rollback restores written fields,
 * untouched fields stay untouched. */
static void readback_fail(void)
{
	setup();assert(init_ok()==0);
	m.drop_write=3; /* 3rd write = PHYCLK */
	assert(enable_ok()==I9100_HSIC_IO);
	assert(h.fault&&h.error==I9100_HSIC_IO);
	/* PMU/ETC restores landed; PHYCLK never written (write dropped) */
	assert(wr_idx(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)!=0xffffffffU);
	assert(REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==0);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)&0x83U)==
		I9100_HSIC_P1_COMMON_N);
	assert(REG(I9100_HSIC_PHY,I9100_HSIC_PHY1CON)==0);
	assert(!m.clock_held&&!m.phy_held&&!h.lease.active);
	assert(enable_ok()==I9100_HSIC_STATE);
	assert(close_ok()==0);
}

/* 11. Clock-gate failure before claim -> error, nothing held/written;
 * the already-acquired PHY access clock is handed back on the way out. */
static void clock_fail(void)
{
	setup();assert(init_ok()==0);
	m.fail_clock=1;
	assert(enable_ok()!=0);
	assert(!m.clock_held&&!m.phy_held&&!h.lease.active);
	assert(h.error!=0);
	assert(m.writes==0&&m.claim_calls==0);
	assert(close_ok()==0);
}

/* 12. Clock-release failure on the DRAINED teardown path -> cleanup_
 * error, clock + object retained for repair; the retry skips all domain
 * qualification and finishes the handback only. */
static void clock_release_fail(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	m.fail_clock_rel=1;
	assert(close_ok()!=0);
	assert(h.configured&&h.drained); /* hardware quiesced, lease/clock held */
	assert(m.clock_held==1);
	assert(h.cleanup_error!=0);
	unsigned rd=m.reads,wr=m.writes;
	m.fail_clock_rel=0;
	assert(close_ok()==0);
	assert(m.reads==rd&&m.writes==wr); /* no domain access on retry */
	assert(!m.clock_held&&!m.phy_held&&!h.initialized);
}

/* 13. Claim failure injected at provider -> IO propagated, no state. */
static void provider_fail(void)
{
	setup();assert(init_ok()==0);
	m.fail_claim=1;
	assert(enable_ok()==I9100_HSIC_IO);
	assert(h.fault);
	assert(m.writes==0&&!h.lease.active&&!m.clock_held);
	assert(close_ok()==0);
}

/* 14. Byte-copy guard + generation isolation. */
static void byte_copy(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	struct i9100_hsic_host cp=h;
	assert(i9100_hsic_host_enable(&cp)==I9100_HSIC_ARGUMENT);
	assert(i9100_hsic_host_close(&cp)==I9100_HSIC_ARGUMENT);
	struct i9100_hsic_host_status st;
	assert(i9100_hsic_host_status(&cp,&st)==I9100_HSIC_ARGUMENT);
	assert(close_ok()==0);
}

/* 15. Partial claim: provider returns BUSY but hands out a valid lease.
 * The module keeps it as an obligation; retry reuses that same lease and
 * completes, close tears down cleanly. */
static void partial_claim(void)
{
	setup();assert(init_ok()==0);
	m.partial_claim=1;
	assert(enable_ok()==I9100_HSIC_BUSY);
	assert(h.lease.active&&m.active_lease.active);
	assert(h.lease.owner==(uintptr_t)&m.hsic_actor&&
		h.lease.address==(uintptr_t)&h.lease);
	m.partial_claim=0;
	assert(enable_ok()==0); /* reuses the held lease, no new claim */
	assert(m.claim_calls==1&&h.configured);
	assert(close_ok()==0);
	assert(!m.active_lease.active&&!h.lease.active);
}

/* 16. Release BUSY at end of enable (review probe F3): lease retained,
 * configured=1, enable returns BUSY; close reuses the SAME held lease
 * and finishes - no unconditional new claim. */
static void release_retry(void)
{
	setup();assert(init_ok()==0);
	m.release_once=1;
	assert(enable_ok()==I9100_HSIC_BUSY);
	assert(h.configured&&h.lease.active&&m.active_lease.active);
	unsigned claims=m.claim_calls;
	assert(close_ok()==0);
	assert(m.claim_calls==claims); /* reused held lease, zero re-claim */
	assert(!m.active_lease.active&&!m.clock_held&&!m.phy_held&&h.closed);
}

/* 17. Per-field restore: every modified field returns to its saved value;
 * unwritten bits and device-domain bits are preserved exactly. */
static void field_restore(void)
{
	setup();
	REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)|=0x3fU;
	REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)|=(1U<<4)|0x30U;
	REG(I9100_HSIC_GPIO2,I9100_HSIC_ETC6PUD)|=0x1ffU;
	uint32_t s_pwr=REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR);
	uint32_t s_clk=REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK);
	uint32_t s_etc=REG(I9100_HSIC_GPIO2,I9100_HSIC_ETC6PUD);
	uint32_t s_con=REG(I9100_HSIC_PHY,I9100_HSIC_PHY1CON);
	uint32_t s_rst=REG(I9100_HSIC_PHY,I9100_HSIC_RSTCON);
	assert(init_ok()==0&&enable_ok()==0&&close_ok()==0);
	assert(REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)==s_pwr);
	assert(REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)==s_clk);
	assert(REG(I9100_HSIC_PHY,I9100_HSIC_PHY1CON)==s_con);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_RSTCON)&
		(I9100_HSIC_LINK_SWRST|I9100_HSIC_PHY1_SWRST))==
		(s_rst&(I9100_HSIC_LINK_SWRST|I9100_HSIC_PHY1_SWRST)));
	assert(REG(I9100_HSIC_GPIO2,I9100_HSIC_ETC6PUD)==s_etc);
	assert(REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==0);
	assert((REG(I9100_HSIC_EHCI,I9100_HSIC_INSNREG00)&
		I9100_HSIC_ENA_DMA_INCR)==0);
}

/* 18. Restore write failure during close: PHY exit must not drop the
 * clock - clock and lease stay held for the retry that finishes. */
static void phy_exit_keeps_clock(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	/* first write inside close is the PHYPWR restore (shared txn):
	 * enable consumed 8 writes; drop the next one */
	m.drop_from=m.writes+1;
	assert(close_ok()!=0);
	assert(h.clock_held&&m.clock_held&&m.phy_held);
	assert(h.lease.active||h.modified); /* resources retained */
	m.drop_from=0;
	assert(close_ok()==0);
	assert(!m.clock_held&&!m.phy_held&&h.closed);
}

/* 19. Capability qualification: misaligned/oversized caplength, wrong
 * version, too few ports, unreachable window all refused; a running HC
 * at cold is refused without writes. */
static void cap_qualification(void)
{
	setup();assert(init_ok()==0);
	/* misaligned caplength */
	REG(I9100_HSIC_EHCI,0)=0x01000021U;
	assert(enable_ok()==I9100_HSIC_STATE&&m.writes==0);
	/* operational regs escape the window */
	REG(I9100_HSIC_EHCI,0)=0x010000f0U;
	assert(enable_ok()==I9100_HSIC_STATE);
	/* unsupported version */
	REG(I9100_HSIC_EHCI,0)=0x02000020U;
	assert(enable_ok()==I9100_HSIC_STATE);
	/* N_PORTS=2 -> port index 2 (HSIC) does not exist */
	REG(I9100_HSIC_EHCI,0)=0x01000020U;
	REG(I9100_HSIC_EHCI,4)=0x00001112U;
	assert(enable_ok()==I9100_HSIC_STATE);
	REG(I9100_HSIC_EHCI,4)=0x00001113U;
	assert(enable_ok()==0&&close_ok()==0);

	/* unreachable/garbage window is an IO fault, not a retry */
	setup();assert(init_ok()==0);
	REG(I9100_HSIC_EHCI,0)=0xffffffffU;
	assert(enable_ok()==I9100_HSIC_IO&&h.fault);
	assert(m.writes==0);
	assert(close_ok()==0);

	/* HCS/HCC all-ones are unreachable garbage too: HCS 0xffffffff
	 * would otherwise pass the N_PORTS mask check */
	setup();assert(init_ok()==0);
	REG(I9100_HSIC_EHCI,4)=0xffffffffU;
	assert(enable_ok()==I9100_HSIC_IO&&m.writes==0);
	REG(I9100_HSIC_EHCI,4)=0x00001113U;
	REG(I9100_HSIC_EHCI,8)=0xffffffffU;
	assert(enable_ok()==I9100_HSIC_IO&&m.writes==0);
	REG(I9100_HSIC_EHCI,8)=0x0000a010U;
	assert(enable_ok()==0&&close_ok()==0);

	/* already-running HC at cold: refuse, zero shared writes */
	setup();assert(init_ok()==0);
	HSIC_EHCI_CMD(&m)|=I9100_HSIC_CMD_RUN;
	HSIC_EHCI_STS(&m)&=~I9100_HSIC_STS_HCH;
	assert(enable_ok()==I9100_HSIC_STATE&&m.writes==0&&!h.fault);
	HSIC_EHCI_CMD(&m)&=~I9100_HSIC_CMD_RUN;
	HSIC_EHCI_STS(&m)|=I9100_HSIC_STS_HCH;
	assert(enable_ok()==0&&close_ok()==0);
}

/* 20. init refuses a live handle; status is locked, alias-safe and never
 * writes *out on failure; a closed handle is tombstoned. */
static void init_status_guards(void)
{
	setup();assert(init_ok()==0);
	/* re-init on a live handle is refused, nothing clobbered */
	assert(i9100_hsic_host_init(&h,1,&io,1)==I9100_HSIC_STATE);
	assert(h.initialized&&h.enabled);
	/* aliased status output is refused outright - both directions:
	 * out inside h, or h inside out's range */
	assert(i9100_hsic_host_status(&h,
		(struct i9100_hsic_host_status *)(((char *)&h)+8))
		==I9100_HSIC_ARGUMENT);
	assert(i9100_hsic_host_status(&h,
		(struct i9100_hsic_host_status *)(((char *)&h)-8))
		==I9100_HSIC_ARGUMENT);
	/* an invalid handle's status must not touch *out either */
	struct i9100_hsic_host dead;memset(&dead,0,sizeof(dead));
	struct i9100_hsic_host_status st;memset(&st,0xa5,sizeof(st));
	assert(i9100_hsic_host_status(&dead,&st)==I9100_HSIC_ARGUMENT);
	assert(st.initialized==0xa5a5a5a5U&&st.error==(int)0xa5a5a5a5);
	/* status while the core lock is held -> BUSY, out untouched */
	m.locked=1;
	assert(i9100_hsic_host_status(&h,&st)==I9100_HSIC_BUSY);
	assert(st.initialized==0xa5a5a5a5U);
	m.locked=0;
	assert(i9100_hsic_host_status(&h,&st)==0&&st.initialized==1);
	/* after close the handle is a tombstone: close idempotent,
	 * re-init refused, status reports invalid */
	assert(close_ok()==0);
	assert(close_ok()==0);
	assert(i9100_hsic_host_init(&h,1,&io,1)==I9100_HSIC_STATE);
	assert(i9100_hsic_host_status(&h,&st)==I9100_HSIC_ARGUMENT);
}

/* 21. Time model: frozen, regressing, short and over-budget delays all
 * fault TIMEOUT instead of silently passing the vendor 10/80us waits. */
static void time_model(void)
{
	unsigned mode;
	for(mode=1;mode<=4;mode++){
		setup();assert(init_ok()==0);
		m.ns=50000000U; /* room to regress */
		m.delay_mode=mode;
		assert(enable_ok()==I9100_HSIC_TIMEOUT);
		assert(h.fault&&h.error==I9100_HSIC_TIMEOUT);
		assert(enable_ok()==I9100_HSIC_STATE);
		close_ok(); /* cleanup may itself fail on a dead clock */
	}
	/* exact timing is the only path allowed through */
	setup();assert(init_ok()==0);
	m.ns=1000;assert(enable_ok()==0);
	assert(m.ns==1000+90000U);
	assert(close_ok()==0);
}

/* 22. validate conventions: nonzero means not-valid.  BUSY is retryable
 * with zero writes; a generic negative is an OWNER fault. */
static void validate_conventions(void)
{
	setup();assert(init_ok()==0);
	m.validate_rc=I9100_HSIC_BUSY;
	assert(enable_ok()==I9100_HSIC_BUSY);
	assert(m.writes==0&&!h.fault);
	m.validate_rc=0;
	assert(enable_ok()==0&&close_ok()==0);

	setup();assert(init_ok()==0);
	m.validate_rc=-7;
	assert(enable_ok()==I9100_HSIC_OWNER);
	assert(h.fault&&m.writes==0);
	m.validate_rc=0;
	assert(close_ok()==0);
}

/* 23. clock_check is used at every gated entry: a dropped gate is caught
 * before silence reads; recovery keeps resources for the same owner. */
static void clock_check_enforced(void)
{
	setup();assert(init_ok()==0);
	m.check_rc=I9100_HSIC_STATE; /* check fails right after acquire */
	assert(enable_ok()==I9100_HSIC_STATE);
	assert(m.writes==0&&m.reads==0&&!m.clock_held);
	m.check_rc=0;
	assert(enable_ok()==0);
	/* gate lost while configured: close cannot even prove silence */
	m.check_rc=I9100_HSIC_IO;m.clock_held=0;
	assert(close_ok()==I9100_HSIC_IO);
	assert(h.configured); /* retained for the same owner's retry */
	m.check_rc=0;m.clock_held=1; /* gate back on for the retry */
	assert(close_ok()==0);
	assert(!m.clock_held&&h.closed);
}

/* 24. Per-transaction budget (review probe F1): the enable deadline
 * never limits a later cleanup - a host parked 100ms closes cleanly, a
 * regressing clock is still refused, and a budget addition that would
 * overflow is an honest TIMEOUT. */
static void per_txn_budget(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	m.ns+=100000000ULL; /* 100ms idle: enable deadline long expired */
	assert(close_ok()==0);
	assert(!h.modified&&!h.clock_held&&!h.phy_held&&
		!h.lease.active&&h.closed);

	setup();assert(init_ok()==0&&enable_ok()==0);
	m.ns-=1; /* clock regressed since the last transaction */
	assert(close_ok()==I9100_HSIC_TIMEOUT);
	assert(h.configured&&m.clock_held&&m.phy_held); /* retained */
	m.ns+=100000000ULL;
	assert(close_ok()==0);

	setup();assert(init_ok()==0);
	m.ns=0xfffffffffffff000ULL; /* deadline add would wrap */
	assert(enable_ok()==I9100_HSIC_TIMEOUT&&h.fault);
	assert(close_ok()==0);
}

/* 25. A validate error is refused-IO, not a release (review probe F2):
 * the held lease keeps its cleanup obligation; the provider only gets
 * its lease back through an explicit same-owner release. */
static void validate_keeps_lease(void)
{
	setup();assert(init_ok()==0);
	m.validate_rc=(unsigned)-7;
	assert(enable_ok()==I9100_HSIC_OWNER);
	assert(h.fault&&m.writes==0);
	/* cleanup handed the provider lease back: nothing strands */
	assert(!m.active_lease.active&&!h.lease.active&&!m.clock_held);
	m.validate_rc=0;
	assert(close_ok()==0);

	/* validate error + refused release: the lease stays ours, and a
	 * later release completes the handback */
	setup();assert(init_ok()==0);
	m.validate_rc=(unsigned)-7;m.fail_release=1;
	assert(enable_ok()==I9100_HSIC_OWNER);
	assert(h.lease.active&&m.active_lease.active);
	assert(h.lease.owner==(uintptr_t)&m.hsic_actor&&
		h.lease.generation==1&&
		h.lease.address==(uintptr_t)&h.lease);
	m.validate_rc=0;
	assert(close_ok()==I9100_HSIC_BUSY); /* release still refused */
	assert(h.lease.active&&m.active_lease.active&&
		m.clock_held&&m.phy_held);
	m.fail_release=0;
	assert(close_ok()==0);
	assert(!h.lease.active&&!m.active_lease.active&&
		!m.clock_held&&!m.phy_held);
}

/* 26. A TIMEOUT inside the vendor reset delay leaves RSTCON asserted
 * (review probe F3): the asserted bits are ours and get deasserted by
 * cleanup before the clock is released. */
static void reset_recovers(void)
{
	setup();assert(init_ok()==0);
	m.delay_mode=1; /* freeze the clock at the 10us assert wait */
	assert(enable_ok()==I9100_HSIC_TIMEOUT);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_RSTCON)&
		(I9100_HSIC_LINK_SWRST|I9100_HSIC_PHY1_SWRST))==0);
	assert(REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==0);
	assert(!h.modified&&!m.clock_held&&!m.phy_held&&
		!m.active_lease.active);
	m.delay_mode=0;
	assert(close_ok()==0);
}

/* 27. A store may partially land even when its readback fails: the
 * surviving bits are suspect and cleanup refuses to blind-restore over
 * them until the value is provably ours (== the attempted write). */
static void partial_store(void)
{
	setup();assert(init_ok()==0);
	m.partial_write=3; /* PHYCLK store lands low byte only */
	assert(enable_ok()==I9100_HSIC_IO);
	assert(h.suspect&(1U<<2)); /* F_PHYCLK */
	assert(h.modified&(1U<<2));
	/* surviving bits are neither our attempt nor saved: no blind
	 * restore; close reports OWNER and retains the domain powered */
	assert(close_ok()==I9100_HSIC_OWNER);
	assert(h.modified&(1U<<2)&&m.clock_held&&m.phy_held);
	/* prove the surviving masked bits are ours, then close finishes */
	REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)=
		(REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)&~0x83U)|
		(h.wrt_phyclk&0x83U);
	assert(close_ok()==0);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)&0x83U)==0x80U);
	assert(!m.clock_held&&!m.phy_held&&h.closed);
}

/* 28. Guarded domains in the model: the PHY regfile only answers while
 * the usbotg access clock is on, the EHCI window only while the usbhost
 * gate is held.  PMU 0x708 is analog power - it NEVER gates a register
 * read.  A fully clocked enable/close issues zero gated accesses; after
 * teardown both gated domains go unreachable again. */
static void domain_gating(void)
{
	setup();assert(init_ok()==0);
	assert(enable_ok()==0);
	/* every access was clock-qualified: no gated access was needed */
	assert(m.gated_reads==0&&!m.gated_writes);
	assert(m.phy_held&&m.clock_held);
	assert(close_ok()==0);
	assert(!m.phy_held&&!m.phy_gate&&!m.clock_held);
	/* unclocked the PHY file is unreachable - never a real value */
	assert(io.read32(io.cookie,I9100_HSIC_PHY,I9100_HSIC_PHYPWR)
		==0xffffffffU&&m.gated_reads==1);
	unsigned w0=m.gated_writes;
	io.write32(io.cookie,I9100_HSIC_PHY,I9100_HSIC_PHYPWR,0);
	assert(m.gated_writes==w0+1);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)&I9100_HSIC_HOST_MASK)
		==I9100_HSIC_HOST_MASK);
	/* PMU 0x708 and GPIO2 are plain registers: never gated */
	assert(io.read32(io.cookie,I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==0
		&&m.gated_reads==1);
	assert(io.read32(io.cookie,I9100_HSIC_EHCI,0)==0xffffffffU
		&&m.gated_reads==2);
}

/* 29. A failed IRQ-owner query propagates as a real error; a garbage
 * claim out-lease is never adopted as ours. */
static void query_and_claim_guards(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	m.irq_rc=-7;
	assert(close_ok()==-7);
	assert(h.configured&&m.clock_held);
	m.irq_rc=0;
	assert(close_ok()==0);

	setup();assert(init_ok()==0);
	m.claim_bad_out=1; /* success rc but garbage lease object */
	assert(enable_ok()==I9100_HSIC_IO);
	assert(h.fault&&!h.lease.active&&!m.active_lease.active);
	assert(m.writes==0);
	assert(close_ok()==0);
}

/* 30. Drained teardown (R018-F1 review probe): a release BUSY at the
 * very end of close retains the SAME lease plus clocks plus configured;
 * the retry does not re-run HC/PHY qualification on the powered-down
 * domain - zero reads, zero writes, zero re-claim, and the same lease
 * is handed back before the object is freed. */
static void close_release_teardown(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	m.release_once=m.release_calls+1;
	assert(close_ok()==I9100_HSIC_BUSY);
	assert(h.configured&&h.drained&&h.lease.active&&
		m.active_lease.active&&m.clock_held&&m.phy_held);
	unsigned rd=m.reads,wr=m.writes,gr=m.gated_reads,cc=m.claim_calls;
	assert(close_ok()==0);
	assert(m.reads==rd&&m.writes==wr&&m.gated_reads==gr&&
		m.claim_calls==cc);
	assert(!h.configured&&!h.lease.active&&!m.active_lease.active&&
		!m.clock_held&&!m.phy_held&&h.closed);
}

/* 31. Persistent release failure is an honest retain, not a wedge:
 * every retry re-offers the SAME lease until the provider accepts;
 * repair releases everything. */
static void release_persistent(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	m.fail_release=1;
	assert(close_ok()==I9100_HSIC_BUSY);
	assert(h.lease.active&&m.active_lease.active&&h.drained);
	unsigned claims=m.claim_calls;
	assert(close_ok()==I9100_HSIC_BUSY);
	assert(m.claim_calls==claims&&h.lease.active);
	m.fail_release=0;
	assert(close_ok()==0);
	assert(!m.active_lease.active&&!m.clock_held&&!m.phy_held);
}

/* 32. PHY-access clock required: without the usbotg callbacks enable
 * refuses NOT_READY with zero IO; acquire/check failures are strict
 * errors, never an assumed-open gate. */
static void phy_clock_required(void)
{
	setup();io.phy_acquire=0;assert(init_ok()==0);
	assert(enable_ok()==I9100_HSIC_NOT_READY&&m.reads==0);
	assert(close_ok()==0);

	setup();assert(init_ok()==0);
	m.fail_phy=1;
	assert(enable_ok()!=0&&m.reads==0&&m.writes==0&&
		!m.phy_held&&!m.clock_held);
	m.fail_phy=0;
	assert(enable_ok()==0&&close_ok()==0);

	setup();assert(init_ok()==0);
	m.phy_check_rc=I9100_HSIC_STATE;
	assert(enable_ok()==I9100_HSIC_STATE);
	assert(m.reads==0&&m.writes==0&&!m.phy_held&&!m.phy_gate);
	m.phy_check_rc=0;
	assert(enable_ok()==0&&close_ok()==0);
}

/* 33. A stolen PHY gate mid-close: the PHY domain refuses access with
 * the exact error BEFORE any read is issued (zero gated reads), the
 * whole object is retained, and the same-owner retry completes once
 * the gate is back. */
static void phy_stolen_domain(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	m.phy_stolen=1;
	unsigned rd=m.reads,wr=m.writes;
	assert(close_ok()==I9100_HSIC_OWNER);
	assert(m.writes==wr&&m.gated_reads==0);
	assert(h.configured&&h.phy_held&&m.phy_held);
	m.phy_stolen=0;
	assert(close_ok()==0);
	assert(!m.clock_held&&!m.phy_held&&h.closed);
	(void)rd;
}

/* 34. PMU 0x708 is analog power only: with it off and the usbotg access
 * clock held, PHYPWR reads are REAL values - an APD-clear (powered,
 * foreign) PHY is refused as STATE, an all-ones regfile is an IO fault
 * (never "cold"), and a powered-down PHY enables normally. */
static void pmu_off_real_read(void)
{
	setup();assert(init_ok()==0);
	REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)&=~I9100_HSIC_STD_APD;
	assert(enable_ok()==I9100_HSIC_STATE&&m.writes==0);
	assert(!m.phy_held&&!m.clock_held);
	assert(close_ok()==0);

	setup();assert(init_ok()==0);
	REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)=0xffffffffU;
	assert(enable_ok()==I9100_HSIC_IO&&h.fault);
	assert(close_ok()==0);

	setup();assert(init_ok()==0);
	assert(REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==0);
	assert(enable_ok()==0);
	assert(REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==1);
	assert(close_ok()==0);
	assert(REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==0);
}

/* 35. Claim-window race (R019-F1 review probe): a peer powers the host
 * PHY and starts the HC between our pre-claim cold probe and the claim
 * grant.  Admission is re-proven with the real lease held - refused
 * STATE with zero shared/host writes, the foreign RUN/powered state is
 * left untouched, and only our own lease/clocks are handed back. */
static int race_claim(void *c,struct i9100_hsic_shared_lease *l)
{
	int e=hsic_claim(c,l);
	if(!e){
		REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)&=~I9100_HSIC_STD_APD;
		REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)|=1U;
		HSIC_EHCI_CMD(&m)|=I9100_HSIC_CMD_RUN;
		HSIC_EHCI_STS(&m)&=~I9100_HSIC_STS_HCH;
	}
	return e;
}
static const struct i9100_hsic_shared_ops race_ops=
	{race_claim,hsic_validate,hsic_release};
static void claim_race_admit(void)
{
	setup();io.shared=&race_ops;assert(init_ok()==0);
	assert(enable_ok()==I9100_HSIC_STATE);
	assert(m.writes==0&&!h.configured);
	assert(HSIC_EHCI_CMD(&m)&I9100_HSIC_CMD_RUN); /* peer untouched */
	assert(!(REG(I9100_HSIC_PHY,I9100_HSIC_PHYPWR)&I9100_HSIC_STD_APD));
	assert(!m.active_lease.active&&!m.clock_held&&!m.phy_held);
}

/* 36. PMU host power owns exactly bit0 (R019-F2): a foreign 0x100 in
 * the same word survives enable AND close - saved/written/restored all
 * run under the owned mask, never whole-word. */
static void pmu_neighbor_bits(void)
{
	setup();
	REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)=0x100U;
	assert(init_ok()==0&&enable_ok()==0);
	assert(REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==0x101U);
	assert(h.saved_pmu==0x100U);
	assert(close_ok()==0);
	assert(REG(I9100_HSIC_PMU,I9100_HSIC_PMU_HOST)==0x100U);
}

/* 37. INSNREG foreign change (R019-F3): an outside clear of an owned
 * INSNREG bit is drift - close refuses OWNER and retains lease+clocks
 * instead of blind-restoring over it; once the field is repaired to a
 * provable value the same-owner cleanup completes. */
static void insn_foreign(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	REG(I9100_HSIC_EHCI,I9100_HSIC_INSNREG00)&=~(1U<<22);
	assert(close_ok()==I9100_HSIC_OWNER);
	assert(h.configured&&m.clock_held&&m.phy_held);
	assert(h.modified&&(h.modified&(1U<<6))); /* INSN still owed */
	assert((REG(I9100_HSIC_EHCI,I9100_HSIC_INSNREG00)&
		I9100_HSIC_ENA_DMA_INCR)==(0xeU<<22)); /* foreign kept */
	/* repair to a provable value, then the same-owner cleanup ends */
	REG(I9100_HSIC_EHCI,I9100_HSIC_INSNREG00)|=(1U<<22);
	assert(close_ok()==0);
	assert((REG(I9100_HSIC_EHCI,I9100_HSIC_INSNREG00)&
		I9100_HSIC_ENA_DMA_INCR)==0);
	assert(!h.configured&&!m.clock_held&&!m.phy_held&&h.closed);
}

/* 38. Common-CLKSEL admission, conflicting select under a live peer
 * (R026-F2): a peer device holds the usbotg domain while the register
 * runs a non-24M select - enable refuses STATE at admission, inside the
 * held lease, with ZERO shared/host writes and the peer's select
 * untouched. */
static void clksel_peer_conflict(void)
{
	setup();assert(init_ok()==0);
	m.phy_gate=1; /* a peer holds the usbotg access domain */
	assert(enable_ok()==I9100_HSIC_STATE);
	assert(m.writes==0&&!h.configured);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)&I9100_HSIC_CLKSEL_MASK)==0);
	assert(!m.phy_held&&!m.clock_held&&!m.active_lease.active);
	assert(close_ok()==0);
}

/* 39. Equal common select coexists (R026-F2): the same 24M select the
 * peer runs is ours to rewrite - enable proceeds and reprograms only
 * our own fields; the peer's usbotg hold is never consumed. */
static void clksel_peer_equal(void)
{
	setup();assert(init_ok()==0);
	m.phy_gate=1; /* peer holds the domain */
	REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)|=I9100_HSIC_CLKSEL_24M;
	assert(enable_ok()==0);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)&I9100_HSIC_CLKSEL_MASK)
		==I9100_HSIC_CLKSEL_24M);
	assert(m.phy_held==1&&m.phy_gate==2); /* ours + peer, untouched */
	assert(close_ok()==0);
	assert(m.phy_gate==1); /* peer still holds after our teardown */
}

/* 40. Restore preserves a peer's live select (R026-F2): we enable with
 * no peer (24M written), then a peer takes the domain and moves CLKSEL
 * to another source.  Close restores only our own P1_COMMON_N bit - the
 * peer's select is never flipped back to the saved value. */
static void clksel_restore_preserves_peer(void)
{
	setup();assert(init_ok()==0&&enable_ok()==0);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)&I9100_HSIC_CLKSEL_MASK)
		==I9100_HSIC_CLKSEL_24M);
	m.phy_gate++; /* peer joins the domain after our enable */
	REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)=
		(REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)&~I9100_HSIC_CLKSEL_MASK)|0x2U;
	assert(close_ok()==0);
	assert((REG(I9100_HSIC_PHY,I9100_HSIC_PHYCLK)&I9100_HSIC_CLKSEL_MASK)==0x2U);
	assert(!m.phy_held&&m.phy_gate==1); /* peer hold untouched */
}

/* 41. Unprovable peer fact refuses admission (R026-F5): an error from
 * the refs provider is an honest refusal, never treated as "no peer". */
static void clksel_refs_unprovable(void)
{
	setup();assert(init_ok()==0);
	m.phy_refs_rc=I9100_HSIC_IO;
	assert(enable_ok()==I9100_HSIC_IO);
	assert(m.writes==0&&!h.configured&&!m.phy_held&&!m.clock_held);
	assert(close_ok()==0);
}

int main(void)
{
	default_off();
	missing_callbacks();
	cold_reject();
	vendor_sequence();
	claim_busy();
	close_barrier();
	irq_borrowed();
	peer_drift();
	stale_lease();
	readback_fail();
	clock_fail();
	clock_release_fail();
	provider_fail();
	byte_copy();
	partial_claim();
	release_retry();
	field_restore();
	phy_exit_keeps_clock();
	cap_qualification();
	init_status_guards();
	time_model();
	validate_conventions();
	clock_check_enforced();
	per_txn_budget();
	validate_keeps_lease();
	reset_recovers();
	partial_store();
	domain_gating();
	query_and_claim_guards();
	close_release_teardown();
	release_persistent();
	phy_clock_required();
	phy_stolen_domain();
	pmu_off_real_read();
	claim_race_admit();
	pmu_neighbor_bits();
	insn_foreign();
	clksel_peer_conflict();
	clksel_peer_equal();
	clksel_restore_preserves_peer();
	clksel_refs_unprovable();
	puts("i9100_hsic_host_test: all scenarios PASS");
	return 0;
}
