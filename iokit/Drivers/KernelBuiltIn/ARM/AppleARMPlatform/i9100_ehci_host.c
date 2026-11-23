/* SPDX-License-Identifier: BSD-2-Clause */
/* Default-OFF EHCI async/control core.  Borrows an enabled
 * i9100_hsic_host via its child API; owns no MMIO/clock/IRQ/PHY lease.
 * Every register access is usbhost-qualified by the parent per access.
 * Scope: async schedule + control transfers, high-speed, 32-bit DMA32
 * (buf_hi pinned 0), polled completion, no periodic schedule. */
#include "i9100_ehci_host.h"
#include <string.h>

#define EOPS(e,o)         ((e)->ops+(o))
#define IAAD_NS           (5ULL*1000*1000ULL)   /* bounded IAA doorbell */
#define ASS_NS            (20ULL*1000*1000ULL)  /* async stat handshake */
#define HALT_NS           (5ULL*1000*1000ULL)   /* halt handshake 2ms+bias */
#define RESET_NS          (300ULL*1000*1000ULL) /* vendor ~250ms bound */
#define PRST_NS           (80ULL*1000*1000ULL)  /* port reset ~50ms+bias */
#define POLL_STEP_US      20U

static int valid(struct i9100_ehci_host *e)
{return e&&e->self==(uintptr_t)e;}
/* A ready-to-mutate controller: identity + real init + enabled +
 * not closed + a published incarnation.  Diagnostics/cleanup gate
 * on valid() only; every mutating/credentialed entry (reserve,
 * receipt, payload, submit, cancel, poll, port ops) gates on this,
 * so a disabled/partial/closed object can never mint a new
 * reservation or a writable payload.  The same check is repeated
 * inside the lock: a race that flips enabled/closed between the
 * gate and enter() must still refuse. */
static int ready(struct i9100_ehci_host *e)
{return valid(e)&&e->initialized&&e->enabled&&!e->closed&&e->incarnation;}
static int enter(struct i9100_ehci_host *e)
{return e->io.lock(e->io.cookie)?I9100_EHCI_BUSY:0;}
static void leave(struct i9100_ehci_host *e){e->io.unlock(e->io.cookie);}
static void latch(struct i9100_ehci_host *e,int err)
{if(!e->error)e->error=err;}

static int e_rd(struct i9100_ehci_host *e,unsigned off,uint32_t *out)
{
	int rc=i9100_hsic_host_child_read(e->host,e,off,out);
	if(!rc&&*out==0xffffffffU){rc=I9100_EHCI_IO;latch(e,rc);}
	else if(rc)latch(e,rc);
	return rc;
}
static int e_wr(struct i9100_ehci_host *e,unsigned off,uint32_t v)
{
	int rc=i9100_hsic_host_child_write(e->host,e,off,v);
	if(rc)latch(e,rc);
	return rc;
}
/* Bounded poll of a masked register field; the unreadable all-ones
 * check happens inside e_rd before every mask test (a pulled-up dead
 * bus must never satisfy a wait). */
static int e_wait(struct i9100_ehci_host *e,unsigned off,
	uint32_t mask,uint32_t want,uint64_t budget_ns)
{
	uint64_t start=e->io.now_ns(e->io.cookie),dl=start+budget_ns;
	unsigned spins=0,limit=(unsigned)(budget_ns/
		((uint64_t)POLL_STEP_US*1000ULL))+2U;
	for(;;){
		uint32_t v;int rc=e_rd(e,off,&v);if(rc)return rc;
		if((v&mask)==want)return 0;
		/* A frozen, backwards or overflowing monotonic source and a
		 * delay that does not actually delay must still bound the
		 * wait: the spin budget is the worst-case poll count the
		 * nominal cadence allows, independent of the clock. */
		if(++spins>=limit)return I9100_EHCI_TIMEOUT;
		if(e->io.now_ns(e->io.cookie)>=dl)return I9100_EHCI_TIMEOUT;
		e->io.delay_us(e->io.cookie,POLL_STEP_US);
	}
}
/* W1C status clear: only interrupt-class bits are ever written back;
 * read-only schedule-state bits (ASS/PSS/HALT/RECL) are never part of
 * a read-modify-write. */
static int sts_clear(struct i9100_ehci_host *e,uint32_t bits)
{return e_wr(e,EOPS(e,I9100_EHCI_USBSTS),bits&I9100_EHCI_STS_W1C);}

static uint32_t qh_pa(struct i9100_ehci_host *e,unsigned s)
{return e->desc->physical+s*I9100_EHCI_SLOT;}
static uint8_t *qh_cp(struct i9100_ehci_host *e,unsigned s)
{return (uint8_t *)(uintptr_t)e->desc->cpu+s*I9100_EHCI_SLOT;}
static uint32_t td_pa(struct i9100_ehci_host *e,unsigned s)
{return e->desc->physical+(I9100_EHCI_TD0+s)*I9100_EHCI_SLOT;}
static uint8_t *td_cp(struct i9100_ehci_host *e,unsigned s)
{return (uint8_t *)(uintptr_t)e->desc->cpu+(I9100_EHCI_TD0+s)*I9100_EHCI_SLOT;}
static void wr32(uint8_t *p,unsigned w,uint32_t v)
{((volatile uint32_t *)p)[w]=v;}
static uint32_t rd32(const uint8_t *p,unsigned w)
{return ((volatile uint32_t *)p)[w];}

/* qTD slot constructor: buf[0] keeps the raw start (12-bit current
 * offset), buf[1..4] successive 4KiB page bases, buf_hi pinned 0. */
static int td_build(struct i9100_ehci_host *e,unsigned s,
	uint32_t next,uint32_t alt,uint32_t token,
	uint32_t addr,unsigned len)
{
	uint8_t *p=td_cp(e,s);
	uint32_t page=addr&~0xfffU;
	unsigned i;
	if(len>0x5000U)return I9100_EHCI_ARGUMENT;
	wr32(p,0,next);wr32(p,1,alt);wr32(p,2,token);wr32(p,3,addr);
	for(i=1;i<5;i++){page+=0x1000U;wr32(p,3+i,page);}
	for(i=0;i<5;i++)wr32(p,8+i,0);
	return 0;
}
static int td_alloc(struct i9100_ehci_host *e)
{
	unsigned i;
	for(i=0;i<I9100_EHCI_MAX_TD;i++)
		if(!(e->td_used&(1U<<i))){e->td_used|=1U<<i;return (int)i;}
	return -1;
}
static void td_free(struct i9100_ehci_host *e,unsigned s)
{e->td_used&=~(1U<<s);}

/* QH info1: dev[6:0] ep[11:8] eps HS=2 [13:12] dtc[14] mps[26:16].
 * The c-flag[27] belongs to full/low-speed endpoints routed through a
 * transaction translator only - a high-speed QH must NEVER set it.
 * QH_HEAD bit15 is set only on the async head, never on xfer QHs.
 * dtc=1 (control) = toggle carried by each qTD; dtc=0 (bulk) = the
 * QH overlay keeps the running toggle across qTDs and the qTD's own
 * dt bit is ignored. */
static uint32_t qh_info1(unsigned dev,unsigned ep,unsigned mps,
	unsigned dtc)
{return (dev&0x7fU)|((ep&0xfU)<<8)|(2U<<12)|((dtc&1U)<<14)|
	((mps&0x7ffU)<<16);}

static void qh_clear_overlay(struct i9100_ehci_host *e,unsigned s)
{
	uint8_t *p=qh_cp(e,s);
	unsigned i;
	wr32(p,3,0);                    /* hw_current */
	wr32(p,4,I9100_EHCI_LIST_END);  /* overlay qtd_next */
	wr32(p,5,I9100_EHCI_LIST_END);  /* overlay alt_next */
	wr32(p,6,0);                    /* overlay token: inactive */
	for(i=0;i<10;i++)wr32(p,7+i,0); /* overlay buf/hi */
}

/* Publish a completed xfer QH after the async head: body writes are
 * ordered before the head link becomes visible. */
static void async_link(struct i9100_ehci_host *e,unsigned s)
{
	uint8_t *head=qh_cp(e,0),*qh=qh_cp(e,s);
	wr32(qh,0,rd32(head,0));
	__sync_synchronize();
	wr32(head,0,qh_pa(e,s)|I9100_EHCI_TYPE_QH);
	__sync_synchronize();
}
/* Splice a xfer QH out of the ring (walk from head).  The caller must
 * still doorbell IAAD before the slot may be reused - hardware may be
 * mid-traversal until IAA lands. */
static int async_unlink(struct i9100_ehci_host *e,unsigned s)
{
	uint32_t target=qh_pa(e,s);
	uint8_t *prev=qh_cp(e,0);
	unsigned hops=0;
	for(;;){
		uint32_t nx=rd32(prev,0),d;
		if(nx&I9100_EHCI_LIST_END)return -1;
		if((nx&~0x1fU)==target)break;
		d=(nx&~0x1fU)-e->desc->physical;
		if(d%I9100_EHCI_SLOT||d/I9100_EHCI_SLOT>=I9100_EHCI_TD0)
			return -1;
		prev=qh_cp(e,d/I9100_EHCI_SLOT);
		if(++hops>I9100_EHCI_MAX_XFER+1)return -1;
	}
	wr32(prev,0,rd32(qh_cp(e,s),0));
	__sync_synchronize();
	return 0;
}
/* Freshness attribution: a stale STS_IAA left by an earlier doorbell
 * must never count as THIS unlink's acknowledgement.  Consume the old
 * W1C event first, ring the doorbell, then wait for the bit that only
 * this doorbell can raise. */
static int iaa_doorbell(struct i9100_ehci_host *e)
{
	uint32_t cmd;int rc;
	rc=e_rd(e,EOPS(e,I9100_EHCI_USBSTS),&cmd);if(rc)return rc;
	if(cmd&I9100_EHCI_STS_IAA){ /* consume stale event first */
		rc=sts_clear(e,I9100_EHCI_STS_IAA);if(rc)return rc;
		/* A store that "wrote" is not a store that landed: prove by
		 * bounded readback that the stale event is actually gone.
		 * If it still reads set, the write was lost - the bit must
		 * NOT be counted as this doorbell's acknowledgement, and
		 * the debt stays owned for same-owner recovery. */
		rc=e_wait(e,EOPS(e,I9100_EHCI_USBSTS),
			I9100_EHCI_STS_IAA,0,IAAD_NS);
		if(rc)return rc;
	}
	rc=e_rd(e,EOPS(e,I9100_EHCI_USBCMD),&cmd);if(rc)return rc;
	rc=e_wr(e,EOPS(e,I9100_EHCI_USBCMD),cmd|I9100_EHCI_CMD_IAAD);
	if(rc)return rc;
	rc=e_wait(e,EOPS(e,I9100_EHCI_USBSTS),I9100_EHCI_STS_IAA,
		I9100_EHCI_STS_IAA,IAAD_NS);
	if(rc)return rc;
	return sts_clear(e,I9100_EHCI_STS_IAA|I9100_EHCI_STS_INT);
}
/* Quiescence proof: an already-stopped HC cannot produce an IAA ack,
 * and does not need one - it provably does not traverse anything.
 * Proof is register-truth, not a software flag: clock/owner live
 * (the e_rd itself), no RUN/ASE/PSE/RESET outstanding in USBCMD,
 * STS_HALT set, no ASS/PSS schedule state.  Any missing fact is an
 * error that retains, never an assumption. */
static int sched_stopped(struct i9100_ehci_host *e,int *stopped)
{
	uint32_t cmd,sts;int rc;
	rc=e_rd(e,EOPS(e,I9100_EHCI_USBCMD),&cmd);if(rc)return rc;
	rc=e_rd(e,EOPS(e,I9100_EHCI_USBSTS),&sts);if(rc)return rc;
	*stopped=!(cmd&(I9100_EHCI_CMD_RUN|I9100_EHCI_CMD_ASE|
		I9100_EHCI_CMD_PSE|I9100_EHCI_CMD_RESET))&&
		(sts&I9100_EHCI_STS_HALT)&&
		!(sts&(I9100_EHCI_STS_ASS|I9100_EHCI_STS_PSS));
	return 0;
}

/* Latch the pending verdict once, BEFORE any handback step: the
 * terminal state/first error/residual then survives a failed IAA
 * retry - a retried retire must never re-read the async head's
 * overlay (qh_slot is already 0 by then) looking for a verdict.
 * The IN byte count is latched here too, straight from the data
 * qTD's hardware length field (bytes the HC still owed = bytes it
 * never delivered): a SETUP-stage failure leaves the data qTD
 * untouched so received==0, a STATUS-stage failure still counts a
 * completed DATA stage, a short or partially-executed stage counts
 * exactly the bytes written.  The initial residual of ZERO must
 * never be mistaken for "everything arrived". */
static void xfer_verdict(struct i9100_ehci_host *e,unsigned slot,
	unsigned final_state,int err,unsigned residual)
{
	struct i9100_ehci_xsw *x=&e->x[slot];
	if(!x->pend_state){unsigned left=x->data_len;
		x->pend_state=final_state;
		x->pend_error=err;x->residual=residual;
		if(x->data_is_in&&x->data_len&&x->ntd>x->data_td)
			left=I9100_EHCI_TOK_LEN_GET(
				rd32(td_cp(e,x->td_slot[x->data_td]),2));
		x->received=x->data_is_in&&left<x->data_len?
			x->data_len-left:0;
		/* A stalled bulk transfer halts its endpoint pipe: the
		 * endpoint keeps the last proven overlay toggle and
		 * refuses new data until a real CLEAR_FEATURE lands. */
		if(x->bulk&&final_state==I9100_EHCI_X_STALL&&
			x->ep_idx<I9100_EHCI_MAX_EP&&
			e->ep[x->ep_idx].registered)
			e->ep[x->ep_idx].halted=1;
		/* A DONE clear-halt request resets its endpoint: real
		 * CLEAR_FEATURE status landed -> DATA0 + unhalted. */
		if(final_state==I9100_EHCI_X_DONE&&
			x->ch_ep<I9100_EHCI_MAX_EP){
			struct i9100_ehci_ep *p=&e->ep[x->ch_ep];
			if(p->registered&&p->generation==x->ch_gen){
				p->halted=0;p->dt=0;p->dt_known=1;}
		}
	}
}
/* Retire an xfer: unlink its QH, prove IAA, reclaim descriptor slots,
 * hand the data buffer back to the CPU, publish the latched verdict.
 * Every step is independently retryable; nothing is reclaimed before
 * the step that proves the HC cannot still touch it. */
static int xfer_retire(struct i9100_ehci_host *e,unsigned slot)
{
	struct i9100_ehci_xsw *x=&e->x[slot];
	int rc;
	if(!x->pend_state)return I9100_EHCI_STATE;
	if(x->qh_slot){
		rc=async_unlink(e,x->qh_slot);
		if(rc){latch(e,I9100_EHCI_STATE);return I9100_EHCI_STATE;}
		x->qh_slot=0;x->need_iaa=1;
	}
	if(x->need_iaa){
		int stopped=0;
		rc=sched_stopped(e,&stopped);
		if(rc){latch(e,rc);return rc;}
		/* A stopped schedule needs no doorbell - and could not
		 * answer one.  A live one gets a fresh, attributed IAA. */
		if(!stopped){rc=iaa_doorbell(e);
			if(rc){latch(e,rc);return rc;}}
		x->need_iaa=0;
	}
	if(e->data[slot]->state==I9100_DMA_DEVICE)
		rc=i9100_dma_complete(e->data[slot]);
	else if(e->data[slot]->state==I9100_DMA_QUARANTINED)
		rc=i9100_dma_abort(e->data[slot]);
	else rc=0;
	if(rc){latch(e,I9100_EHCI_IO);return rc;}
	/* Final bulk truth: only after the unlink+IAA proof (the HC
	 * can never touch the descriptors again) and a fresh CPU view
	 * of the pool are the DATA qTD's live length and the overlay
	 * toggle authoritative.  A packet ACKed between the last poll
	 * read and the IAA still counts - the verdict was latched at
	 * detect time, the BYTE COUNT is finalised here.  A failed
	 * refresh keeps the whole debt linked for a same-owner retry
	 * and leaves the endpoint toggle UNKNOWN rather than guessed. */
	if(x->bulk){
		unsigned rem=x->data_len;
		rc=i9100_dma_refresh(e->desc);
		if(rc){
			if(x->ep_idx<I9100_EHCI_MAX_EP&&
				e->ep[x->ep_idx].registered)
				e->ep[x->ep_idx].dt_known=0;
			latch(e,I9100_EHCI_IO);return rc;}
		/* Authoritative progress for the DATA qTD (U1/Linux
		 * ehci-q.c:452-456): while the QH is provably idle and
		 * hw_current still names THIS data qTD, the overlay is the
		 * newer copy of the SAME qTD - and it may already be
		 * halted/completed (INACTIVE).  The overlay is selected
		 * when the qTD's own memory token is still ACTIVE (the
		 * qTD is unretired) and hw_current matches precisely; the
		 * overlay's own ACTIVE bit is NOT required - a halted
		 * overlay is still the newest truth.  A retired qTD's
		 * written-back memory token is final; a never-fetched
		 * qTD's cleared overlay (0) is never read as "delivered";
		 * a STATUS/ZLP/other qTD's overlay never counts as this
		 * qTD's progress. */
		if(x->ntd>x->data_td){
			uint32_t hwcur=rd32(qh_cp(e,x->qhs),3)&~0x1fU;
			uint32_t ov=rd32(qh_cp(e,x->qhs),6);
			uint32_t dtok=rd32(td_cp(e,x->td_slot[x->data_td]),2);
			if(hwcur==(td_pa(e,x->td_slot[x->data_td])&~0x1fU)&&
				(dtok&I9100_EHCI_TOK_ACTIVE)&&ov)dtok=ov;
			rem=I9100_EHCI_TOK_LEN_GET(dtok);}
		x->residual=rem;
		if(x->data_is_in)
			x->received=rem<x->data_len?x->data_len-rem:0;
		if(x->ep_idx<I9100_EHCI_MAX_EP&&
			e->ep[x->ep_idx].registered){
			e->ep[x->ep_idx].dt=
				(rd32(qh_cp(e,x->qhs),6)&I9100_EHCI_TOK_DT)?1U:0U;
			e->ep[x->ep_idx].dt_known=1;}
	}
	/* Descriptor debt is released only after every read that
	 * needed it - the data qTD above is the last consumer. */
	{unsigned i;for(i=0;i<x->ntd;i++)td_free(e,x->td_slot[i]);}
	x->ntd=0;
	x->state=x->pend_state;
	x->first_error=x->pend_error;
	return 0;
}

static int io_ok(const struct i9100_ehci_io *io)
{return io&&io->cookie&&io->lock&&io->unlock&&io->now_ns&&io->delay_us;}

/* Controller lifetime epoch: a process-global, never-reset counter.
 * Each legitimate init CAS-claims the next incarnation - a closed and
 * reopened controller at the same address can never be confused with
 * its predecessor, and two controllers sharing low pointer bits can
 * never alias.  32-bit CAS compiles to inline LDREX/STREX on ARMv7 -
 * no libatomic call.  Exhaustion refuses init rather than wrap. */
static volatile unsigned res_epoch;
#define I9100_EHCI_EPOCH_MAX 0xffffU
static int next_incarnation(unsigned *out)
{
	unsigned old;
	for(;;){
		old=res_epoch;
		if(old>=I9100_EHCI_EPOCH_MAX)return I9100_EHCI_BUSY;
		if(__sync_bool_compare_and_swap(&res_epoch,old,old+1)){
			*out=old+1;return 0;
		}
	}
}

int i9100_ehci_init(struct i9100_ehci_host *e,int enabled,
	struct i9100_hsic_host *host,const struct i9100_ehci_io *io,
	struct i9100_dma_buffer *desc,
	struct i9100_dma_buffer *const data[I9100_EHCI_MAX_XFER],
	int verified)
{
	uint32_t cap,hcs;
	unsigned i;
	int rc;
	if(!e||!io_ok(io)||!desc||!data)return I9100_EHCI_ARGUMENT;
	if(e->self==(uintptr_t)e&&e->initialized)return I9100_EHCI_STATE;
	if(desc->bytes<I9100_EHCI_POOL_BYTES||
		(desc->physical&(I9100_EHCI_SLOT-1))||
		(desc->cpu&(I9100_EHCI_SLOT-1)))
		return I9100_EHCI_ARGUMENT;
	memset(e,0,sizeof(*e));
	e->self=(uintptr_t)e;e->io=*io;e->desc=desc;e->initialized=1;
	for(i=0;i<I9100_EHCI_MAX_XFER;i++){
		if(!data[i]||data[i]->bytes<I9100_EHCI_DATA_BYTES||
			(data[i]->physical&0xfffU))
		{e->initialized=0;return I9100_EHCI_ARGUMENT;}
		e->data[i]=data[i];
	}
	if(!verified||enabled!=1||!host)
	{e->enabled=0;return I9100_EHCI_DISABLED;}
	/* Borrow the enabled host: child registration pins its clocks and
	 * refuses host close for our whole lifetime. */
	rc=i9100_hsic_host_child_open(host,e);
	if(rc){e->initialized=0;
		return rc==I9100_HSIC_NOT_READY?I9100_EHCI_NOT_READY:rc;}
	e->host=host;
	rc=enter(e);if(rc){e->initialized=0;
		i9100_hsic_host_child_close(host,e);return rc;}
	rc=e_rd(e,0,&cap); /* capability dword: caplength | HCIVER<<16 */
	if(!rc){
		e->ops=cap&0xffU;
		if(!e->ops||e->ops>0x40U||
			((cap>>16)&0xffffU)!=I9100_HSIC_HCIVERSION)
			rc=I9100_EHCI_IO;
	}
	if(!rc)rc=e_rd(e,4,&hcs); /* HCSPARAMS, absolute cap offset 4 */
	if(!rc){
		e->n_ports=hcs&0xfU;
		if(e->n_ports<I9100_HSIC_MIN_PORTS)rc=I9100_EHCI_IO;
	}
	for(i=0;i<I9100_EHCI_TD0;i++){e->qh_phys[i]=qh_pa(e,i);
		e->qh_cpu[i]=qh_cp(e,i);}
	for(i=0;i<I9100_EHCI_MAX_TD;i++){e->td_phys[i]=td_pa(e,i);
		e->td_cpu[i]=td_cp(e,i);}
	leave(e);
	if(rc){latch(e,rc);return rc;} /* child stays: same-owner retry */
	/* Publish the fresh incarnation only now: data, verified/host,
	 * child registration and the capability reads all passed, so
	 * disabled/invalid/caps-failed inits never consume an epoch and
	 * a repeated disabled call can never drain the counter.  A
	 * failed claim retains every borrowed resource for cleanup. */
	rc=next_incarnation(&e->incarnation);
	if(rc){latch(e,rc);return rc;}
	e->enabled=1;
	return 0;
}

/* Vendor-bounded HC reset (~250ms) then async head publish + RUN|ASE
 * with bounded ASS proof. */
static int hc_reset(struct i9100_ehci_host *e)
{
	uint32_t cmd;int rc;
	rc=e_rd(e,EOPS(e,I9100_EHCI_USBCMD),&cmd);if(rc)return rc;
	if(cmd&I9100_EHCI_CMD_RUN){
		rc=e_wr(e,EOPS(e,I9100_EHCI_USBCMD),
			cmd&~I9100_EHCI_CMD_RUN);
		if(rc)return rc;
		rc=e_wait(e,EOPS(e,I9100_EHCI_USBSTS),I9100_EHCI_STS_HALT,
			I9100_EHCI_STS_HALT,HALT_NS);
		if(rc)return rc;
	}
	rc=e_wr(e,EOPS(e,I9100_EHCI_USBCMD),
		(cmd&~(I9100_EHCI_CMD_RUN|I9100_EHCI_CMD_ASE|
		I9100_EHCI_CMD_PSE|I9100_EHCI_CMD_IAAD))|
		I9100_EHCI_CMD_RESET);
	if(rc)return rc;
	return e_wait(e,EOPS(e,I9100_EHCI_USBCMD),I9100_EHCI_CMD_RESET,
		0,RESET_NS);
}

int i9100_ehci_enable(struct i9100_ehci_host *e)
{
	int rc;
	if(!valid(e))return I9100_EHCI_ARGUMENT;
	if(!e->enabled||e->closed)return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	if(e->running){leave(e);return 0;}
	rc=hc_reset(e);
	if(!rc)rc=i9100_dma_prepare(e->desc,I9100_DMA_BIDIRECTIONAL);
	if(!rc){
		uint8_t *head=e->qh_cpu[0];
		qh_clear_overlay(e,0);
		wr32(head,0,qh_pa(e,0)|I9100_EHCI_TYPE_QH);
		wr32(head,1,I9100_EHCI_QH_HEAD);
		wr32(head,2,1U<<30);
		wr32(head,6,I9100_EHCI_TOK_HALT); /* overlay: halted, empty */
		__sync_synchronize();
		rc=e_wr(e,EOPS(e,I9100_EHCI_SEGMENT),0); /* DMA32 only */
	}
	if(!rc)rc=e_wr(e,EOPS(e,I9100_EHCI_PERIODIC),0);
	if(!rc)rc=e_wr(e,EOPS(e,I9100_EHCI_FRINDEX),0);
	if(!rc)rc=e_wr(e,EOPS(e,I9100_EHCI_ASYNCLIST),qh_pa(e,0));
	if(!rc)rc=e_wr(e,EOPS(e,I9100_EHCI_USBINTR),0); /* polled only */
	if(!rc)rc=e_wr(e,EOPS(e,I9100_EHCI_CFGFLAG),1);
	if(!rc)rc=sts_clear(e,I9100_EHCI_STS_W1C);
	if(!rc){rc=e_wr(e,EOPS(e,I9100_EHCI_USBCMD),
		I9100_EHCI_CMD_RUN|I9100_EHCI_CMD_ASE);
		/* The write reached the bus: the HC may already be running
		 * even if the ASS handshake below never lands.  This
		 * ledger, not `running`, decides whether close() owes a
		 * real stop proof. */
		if(!rc)e->issued=1;}
	if(!rc)rc=e_wait(e,EOPS(e,I9100_EHCI_USBSTS),
		I9100_EHCI_STS_ASS|I9100_EHCI_STS_HALT,
		I9100_EHCI_STS_ASS,ASS_NS);
	if(rc){latch(e,rc);leave(e);return rc;} /* retain: same-owner retry */
	e->running=1;e->halted=0;e->generation++;
	leave(e);return 0;
}

uint8_t *i9100_ehci_data_cpu(struct i9100_ehci_host *e,unsigned slot,
	uint32_t *phys)
{
	if(!valid(e)||slot>=I9100_EHCI_MAX_XFER)return 0;
	if(e->data[slot]->state!=I9100_DMA_CPU)return 0;
	if(phys)*phys=e->data[slot]->physical;
	return (uint8_t *)(uintptr_t)e->data[slot]->cpu;
}

/* Stage layout: the SETUP packet lives inside the descriptor pool
 * (QH slot tail, the only bidirectional window); the data page then
 * carries exactly one direction and its guard direction is honest. */
#define QH_SETUP_OFF 68U /* bytes past the 17-word hardware prefix */

/* Receipt validation, INSIDE the lock the caller holds: the token
 * must be the exact receipt this slot's live reservation issued -
 * magic, slot, incarnation, generation all encoded in res_tok -
 * plus a full-pointer owner match.  A stale, forged, foreign or
 * same-low-8bit-address token can never name another live
 * reservation; a closed/reopened controller's old receipt fails
 * because the new incarnation mints a different res_tok. */
static int res_check(struct i9100_ehci_host *e,uint64_t tok,unsigned *out)
{
	unsigned slot;
	if((tok>>48)!=I9100_EHCI_RES_MAGIC)return I9100_EHCI_ARGUMENT;
	slot=(unsigned)(tok&0xffU);
	if(slot>=I9100_EHCI_MAX_XFER)return I9100_EHCI_ARGUMENT;
	if(e->x[slot].state!=I9100_EHCI_X_RESERVED||
		e->x[slot].res_tok!=tok||
		e->x[slot].res_owner!=(uintptr_t)e)
		return I9100_EHCI_STATE;
	*out=slot;return 0;
}

/* Reserve, not merely report: the returned slot is pinned to
 * X_RESERVED and its receipt carries slot+generation+owner, so a
 * later credentialed submit provably binds the payload staged HERE -
 * a reap, cancel or another producer can never silently substitute
 * a different buffer underneath it. */
int i9100_ehci_reserve(struct i9100_ehci_host *e,uint64_t *token)
{
	unsigned slot;int rc;
	if(!valid(e))return I9100_EHCI_ARGUMENT;
	if(!ready(e))return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	if(!ready(e)){leave(e);return I9100_EHCI_DISABLED;}
	/* Exhaustion refuses BEFORE touching anything: no wrap to zero,
	 * no slot/state/owner/counter mutation. */
	if(e->res_seq>=I9100_EHCI_RES_GEN_MAX){
		leave(e);return I9100_EHCI_BUSY;
	}
	for(slot=0;slot<I9100_EHCI_MAX_XFER;slot++)
		if(e->x[slot].state==I9100_EHCI_X_FREE){
			struct i9100_ehci_xsw *x=&e->x[slot];
			x->state=I9100_EHCI_X_RESERVED;
			x->reserved=1;x->staged=0;
			x->res_gen=++e->res_seq;
			x->res_owner=(uintptr_t)e;
			x->res_tok=I9100_EHCI_RES_TOKEN(e,slot,x->res_gen);
			if(token)*token=x->res_tok;
			leave(e);return (int)slot;
		}
	leave(e);return I9100_EHCI_BUSY;
}
int i9100_ehci_next_free(struct i9100_ehci_host *e)
{
	return i9100_ehci_reserve(e,0);
}
uint64_t i9100_ehci_receipt(struct i9100_ehci_host *e,unsigned slot)
{
	if(!valid(e)||!ready(e)||slot>=I9100_EHCI_MAX_XFER)return 0;
	if(e->x[slot].state!=I9100_EHCI_X_RESERVED||
		e->x[slot].res_owner!=(uintptr_t)e)return 0;
	return e->x[slot].res_tok;
}

/* The staging window is bound to the receipt: an OUT payload may
 * be staged only on a live reservation the token names.  Anything
 * else - never-reserved, cancelled, reaped, foreign, forged - is
 * refused and touches nothing. */
uint8_t *i9100_ehci_payload(struct i9100_ehci_host *e,uint64_t token,
	unsigned *max)
{
	uint8_t *cpu;unsigned slot;int rc;
	if(!ready(e))return 0;
	rc=enter(e);if(rc)return 0; /* BUSY: never acquired - never unlock */
	if(!ready(e)){leave(e);return 0;}
	if(res_check(e,token,&slot)){leave(e);return 0;}
	cpu=i9100_ehci_data_cpu(e,slot,0);
	if(cpu){e->x[slot].staged=1;if(max)*max=I9100_EHCI_STAGE_MAX;}
	leave(e);
	return cpu?cpu+I9100_EHCI_STAGE_OFF:0;
}

/* Locked control submit: the caller already holds the core lock and
 * has done the stateless argument checks.  Identity (receipt or the
 * anonymous-FREE rule), staged authority, descriptor build and the
 * ch_ep/ch_gen clear-halt binding all happen in THIS lock hold - a
 * submit can never observe a slot/endpoint state that changed
 * between a check and the publish. */
static int control_locked(struct i9100_ehci_host *e,
	const uint64_t *token,unsigned dev,unsigned ep,unsigned mps,
	const uint8_t setup8[8],unsigned data_is_in,unsigned data_len,
	unsigned timeout_us,unsigned ch_ep,unsigned ch_gen)
{
	struct i9100_ehci_xsw *x;
	uint8_t *qh;
	uint32_t dp,tok,spid;
	unsigned was_staged;
	unsigned slot,i,qhs,ntd,need;
	int tds[4]={0,0,0,0},rc,ntake=0;
	if(!ready(e))return I9100_EHCI_DISABLED;
	if(e->error)return e->error;
	if(!e->running)return I9100_EHCI_STATE;
	/* Publishing RAM descriptors is also a host access: prove the
	 * borrowed clock/engine is live BEFORE any slot is taken or
	 * the data page changes ownership. */
	{uint32_t v;rc=e_rd(e,EOPS(e,I9100_EHCI_USBSTS),&v);
	 if(rc)return rc;}
	/* Slot identity: a credentialed submit verifies the receipt in
	 * THIS lock hold (magic/slot/owner/live-RESERVED/generation all
	 * must agree).  The anonymous convenience path NEVER consumes a
	 * reservation - it cannot prove whose staged payload it would
	 * send, so any live X_RESERVED refuses it; it only takes an
	 * anonymous FREE slot. */
	if(token){
		rc=res_check(e,*token,&slot);
		if(rc)return rc;
	}else{
		for(i=0;i<I9100_EHCI_MAX_XFER;i++)
			if(e->x[i].state==I9100_EHCI_X_RESERVED)
				return I9100_EHCI_ARGUMENT;
		for(slot=0;slot<I9100_EHCI_MAX_XFER;slot++)
			if(e->x[slot].state==I9100_EHCI_X_FREE)break;
		if(slot==I9100_EHCI_MAX_XFER)return I9100_EHCI_BUSY;
	}
	x=&e->x[slot];
	/* An OUT data stage must come from a staged reservation: never
	 * ship an unstaged buffer's contents.  The reservation survives
	 * a refusal so the caller can stage and retry. */
	if(data_len&&!data_is_in&&!x->staged)return I9100_EHCI_ARGUMENT;
	was_staged=x->staged;
	x->reserved=0;x->staged=0;
	ntd=data_len?3U:2U; /* setup + optional data + status */
	need=ntd;
	for(i=0;i<need;i++){int t=td_alloc(e);
		if(t<0)goto unwind;tds[i]=t;ntake++;}
	qhs=slot+1; /* xfer slot s owns QH slot s+1 exclusively */
	memcpy(qh_cp(e,qhs)+QH_SETUP_OFF,setup8,8);
	rc=i9100_dma_prepare(e->data[slot],
		(data_len&&data_is_in)?I9100_DMA_FROM_DEVICE:I9100_DMA_TO_DEVICE);
	if(rc)goto unwind;
	dp=e->data[slot]->physical;
	/* SETUP qTD: 8-byte OUT of the descriptor-pool stage, DATA0 */
	tok=I9100_EHCI_TOK_LEN(8)|I9100_EHCI_TOK_CERR(3)|
		I9100_EHCI_TOK_PID_SETUP|I9100_EHCI_TOK_ACTIVE;
	rc=td_build(e,tds[0],0,I9100_EHCI_LIST_END,tok,
		qh_pa(e,qhs)+QH_SETUP_OFF,8);
	if(rc)goto abort_dma;
	if(data_len){
		/* DATA qTD: requested direction, DATA1 start; alt_next
		 * jumps to the STATUS qTD so a short data stage still
		 * executes status (it must never HALT). */
		tok=I9100_EHCI_TOK_LEN(data_len)|I9100_EHCI_TOK_CERR(3)|
			(data_is_in?I9100_EHCI_TOK_PID_IN:I9100_EHCI_TOK_PID_OUT)|
			I9100_EHCI_TOK_DT|I9100_EHCI_TOK_ACTIVE;
		rc=td_build(e,tds[1],0,td_pa(e,tds[ntd-1]),tok,
			dp+I9100_EHCI_STAGE_OFF,data_len);
		if(rc)goto abort_dma;
	}
	/* STATUS qTD: len 0, opposite direction of the data stage;
	 * a no-data control takes an IN status. */
	spid=(data_len&&data_is_in)?I9100_EHCI_TOK_PID_OUT:
		I9100_EHCI_TOK_PID_IN;
	tok=I9100_EHCI_TOK_CERR(0)|spid|I9100_EHCI_TOK_IOC|
		I9100_EHCI_TOK_DT|I9100_EHCI_TOK_ACTIVE;
	rc=td_build(e,tds[ntd-1],0,I9100_EHCI_LIST_END,tok,
		dp+I9100_EHCI_STAGE_OFF,0);
	if(rc)goto abort_dma;
	for(i=0;i+1<ntd;i++)wr32(td_cp(e,tds[i]),0,td_pa(e,tds[i+1]));
	wr32(td_cp(e,tds[ntd-1]),0,I9100_EHCI_LIST_END);
	wr32(td_cp(e,tds[ntd-1]),1,I9100_EHCI_LIST_END);
	qh=qh_cp(e,qhs);
	qh_clear_overlay(e,qhs);
	wr32(qh,1,qh_info1(dev,ep,mps,1));
	wr32(qh,2,1U<<30);
	/* qh_update contract: overlay qtd_next points at the chain
	 * head and the overlay token stays INACTIVE - only a real HC
	 * fetch copies the qTD into the overlay and marks it active.
	 * Pre-staging ACTIVE would fake a fetch that never happened. */
	wr32(qh,4,td_pa(e,tds[0]));
	__sync_synchronize();
	x->qh_slot=qhs;x->qhs=qhs;x->ntd=ntd;
	for(i=0;i<ntd;i++)x->td_slot[i]=(unsigned)tds[i];
	x->dev=(uint8_t)dev;x->ep=(uint8_t)ep;
	x->data_is_in=data_is_in;x->data_len=data_len;
	x->bulk=0;x->data_td=data_len?1U:0U;
	x->ep_idx=I9100_EHCI_MAX_EP;x->ch_ep=(uint8_t)ch_ep;
	x->ch_gen=ch_gen;
	x->residual=0;x->received=0;x->first_error=0;x->pend_state=0;
	x->pend_error=0;x->spins=0;
	x->deadline_ns=e->io.now_ns(e->io.cookie)+
		(uint64_t)timeout_us*1000ULL;
	x->state=I9100_EHCI_X_LINKED;
	async_link(e,qhs);
	return (int)slot;
abort_dma:
	i9100_dma_abort(e->data[slot]);
unwind:
	for(i=0;i<(unsigned)ntake;i++)td_free(e,(unsigned)tds[i]);
	/* the reservation belongs to the caller: on a failed submit it
	 * survives so the same slot can be retried or released via
	 * cancel/close - it is never silently freed or reassigned. */
	if(e->x[slot].state!=I9100_EHCI_X_FREE&&
		e->x[slot].state!=I9100_EHCI_X_LINKED){
		e->x[slot].state=I9100_EHCI_X_RESERVED;
		e->x[slot].reserved=1;
		e->x[slot].staged=was_staged;
	}
	return rc?rc:I9100_EHCI_BUSY;
}

static int do_control(struct i9100_ehci_host *e,const uint64_t *token,
	unsigned dev,unsigned ep,unsigned mps,const uint8_t setup8[8],
	unsigned data_is_in,unsigned data_len,unsigned timeout_us,
	unsigned ch_ep,unsigned ch_gen)
{
	unsigned wlen;int rc;
	if(!valid(e)||!setup8||dev>127||ep>15||mps!=64||
		data_is_in>1||data_len>I9100_EHCI_STAGE_MAX||!timeout_us)
		return I9100_EHCI_ARGUMENT;
	if(!ready(e))return I9100_EHCI_DISABLED;
	/* The packet defines the transfer: wLength must equal the data
	 * stage length and bmRequestType bit7 its direction - a
	 * contradictory request is rejected before touching a slot. */
	wlen=(unsigned)setup8[6]|((unsigned)setup8[7]<<8);
	if(wlen!=data_len||(data_len&&((setup8[0]>>7)&1U)!=data_is_in))
		return I9100_EHCI_ARGUMENT;
	if(!e->enabled||e->closed)return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	rc=control_locked(e,token,dev,ep,mps,setup8,data_is_in,data_len,
		timeout_us,ch_ep,ch_gen);
	leave(e);return rc;
}

int i9100_ehci_control(struct i9100_ehci_host *e,unsigned dev,unsigned ep,
	unsigned mps,const uint8_t setup8[8],unsigned data_is_in,
	unsigned data_len,unsigned timeout_us)
{
	return do_control(e,0,dev,ep,mps,setup8,data_is_in,data_len,
		timeout_us,I9100_EHCI_MAX_EP,0);
}

int i9100_ehci_control_on(struct i9100_ehci_host *e,uint64_t token,
	unsigned dev,unsigned ep,unsigned mps,const uint8_t setup8[8],
	unsigned data_is_in,unsigned data_len,unsigned timeout_us)
{
	return do_control(e,&token,dev,ep,mps,setup8,data_is_in,
		data_len,timeout_us,I9100_EHCI_MAX_EP,0);
}

int i9100_ehci_cancel_on(struct i9100_ehci_host *e,uint64_t token)
{
	struct i9100_ehci_xsw *x;unsigned slot;int rc;
	if(!valid(e))return I9100_EHCI_ARGUMENT;
	if(!token||(token&0xffU)>=I9100_EHCI_MAX_XFER||
		((token>>48)&0xffffU)!=I9100_EHCI_RES_MAGIC)
		return I9100_EHCI_ARGUMENT;
	if(!ready(e))return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	if(!ready(e)){leave(e);return I9100_EHCI_DISABLED;}
	slot=(unsigned)(token&0xffU);x=&e->x[slot];
	/* Exact live-receipt identity inside this lock hold: a stale,
	 * foreign, forged or same-low-8bit token never names another
	 * owner's reservation, transfer or result - there is simply no
	 * live transfer under this receipt to cancel. */
	if(x->res_tok!=token||x->res_owner!=(uintptr_t)e)
		{leave(e);return I9100_EHCI_STATE;}
	if(x->state==I9100_EHCI_X_RESERVED){
		x->state=I9100_EHCI_X_FREE;x->reserved=0;
		x->staged=0;x->res_owner=0;x->res_tok=0;
		leave(e);return 0;
	}
	if(x->state!=I9100_EHCI_X_LINKED){
		/* A terminal result still belongs to this receipt: only
		 * collect() may reap it - never a bare free. */
		leave(e);return I9100_EHCI_STATE;
	}
	/* Real cancellation: latch the verdict, unlink the QH, prove
	 * IAA (or HC quiescence), hand the DMA buffers back.  On an
	 * IAA/guard failure the whole debt - receipt, slot state,
	 * pend verdict - stays owned for a same-owner retry. */
	xfer_verdict(e,slot,I9100_EHCI_X_CANCELLED,
		I9100_EHCI_CANCELLED,x->residual);
	rc=xfer_retire(e,slot);
	leave(e);return rc;
}

/* Per-qTD chain verdict: walk the transfer's OWN descriptor chain in
 * order.  A qTD token is authoritative memory the HC wrote back.
 * ACTIVE = in flight; HALT with hardware error bits = transaction
 * error; HALT without error bits = STALL regardless of direction;
 * a retired IN token with residual bytes = short data stage (the
 * chain still owes its STATUS qTD before any terminal verdict). */
static int scan_chain(struct i9100_ehci_host *e,unsigned slot)
{
	struct i9100_ehci_xsw *x=&e->x[slot];
	unsigned i,data_idx=x->data_td;
	/* pass 1: a HALTED qTD anywhere is a terminal event - the HC
	 * executes strictly in order, so a halt can only be real; an
	 * earlier ACTIVE token is just a not-yet-written-back stage. */
	for(i=0;i<x->ntd;i++){
		uint32_t tok=rd32(td_cp(e,x->td_slot[i]),2);
		if(tok&I9100_EHCI_TOK_HALT){
			if(tok&(I9100_EHCI_TOK_XACT|I9100_EHCI_TOK_DBE|
				I9100_EHCI_TOK_BABBLE|I9100_EHCI_TOK_MME))
				xfer_verdict(e,slot,I9100_EHCI_X_ERROR,
					I9100_EHCI_IO,x->residual);
			else
				xfer_verdict(e,slot,I9100_EHCI_X_STALL,
					I9100_EHCI_STALL,x->residual);
			return 1;
		}
		/* clean stage completion: bank a short data-stage
		 * residual; the STATUS qTD still must execute. */
		if(!(tok&I9100_EHCI_TOK_ACTIVE)&&i==data_idx){
			unsigned left=I9100_EHCI_TOK_LEN_GET(tok);
			if(left)x->residual=left;
		}
	}
	/* pass 2: any still-ACTIVE qTD keeps the transfer in flight */
	for(i=0;i<x->ntd;i++)
		if(rd32(td_cp(e,x->td_slot[i]),2)&I9100_EHCI_TOK_ACTIVE)
			return 0;
	/* every qTD retired: a short control data stage reports
	 * X_SHORT with the residual preserved; a clean full chain is
	 * X_DONE.  A bulk IN short packet is a NORMAL completion -
	 * the verdict is X_DONE with the honest residual count. */
	xfer_verdict(e,slot,
		x->residual&&!x->bulk?
			I9100_EHCI_X_SHORT:I9100_EHCI_X_DONE,
		x->residual&&!x->bulk?I9100_EHCI_SHORT:0,x->residual);
	return 1;
}

int i9100_ehci_poll(struct i9100_ehci_host *e)
{
	unsigned slot;
	int rc;
	if(!valid(e))return I9100_EHCI_ARGUMENT;
	if(!ready(e))return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	if(!ready(e)){leave(e);return I9100_EHCI_DISABLED;}
	if(!e->running&&!e->issued){leave(e);return I9100_EHCI_STATE;}
	/* Coherent ownership proof: refresh the still-device-owned pool
	 * before ANY token read in this pass. */
	rc=i9100_dma_refresh(e->desc);
	if(rc){latch(e,I9100_EHCI_IO);leave(e);return I9100_EHCI_IO;}
	for(slot=0;slot<I9100_EHCI_MAX_XFER;slot++){
		struct i9100_ehci_xsw *x=&e->x[slot];
		if(x->state!=I9100_EHCI_X_LINKED)continue;
		if(!x->pend_state&&!scan_chain(e,slot)){
			/* A healthy monotonic clock answers to the absolute
			 * deadline ONLY - poll cadence must never shorten it.
			 * A clock that does not advance between polls (frozen,
			 * backwards, overflowed) is bounded separately by a
			 * large consecutive-stall budget. */
			uint64_t now=e->io.now_ns(e->io.cookie);
			if(now<=x->last_ns)x->spins++;else x->spins=0;
			x->last_ns=now;
			if(now>=x->deadline_ns||x->spins>=65536U)
				xfer_verdict(e,slot,I9100_EHCI_X_TIMEOUT,
					I9100_EHCI_TIMEOUT,x->residual);
			else continue;
		}
		rc=xfer_retire(e,slot);
		if(rc){leave(e);return rc;}
	}
	leave(e);return 0;
}

int i9100_ehci_cancel(struct i9100_ehci_host *e,unsigned slot)
{
	struct i9100_ehci_xsw *x;
	int rc;
	if(!valid(e)||slot>=I9100_EHCI_MAX_XFER)return I9100_EHCI_ARGUMENT;
	if(!ready(e))return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	if(!ready(e)){leave(e);return I9100_EHCI_DISABLED;}
	x=&e->x[slot];
	/* A pinned-but-never-submitted reservation carries no hardware
	 * debt: no QH was linked, the data page never left CPU ownership -
	 * release it straight back to FREE. */
	if(x->state==I9100_EHCI_X_RESERVED){
		x->state=I9100_EHCI_X_FREE;x->reserved=0;
		x->staged=0;x->res_owner=0;x->res_tok=0;
		leave(e);return 0;
	}
	if(x->state!=I9100_EHCI_X_LINKED){leave(e);return I9100_EHCI_STATE;}
	xfer_verdict(e,slot,I9100_EHCI_X_CANCELLED,
		I9100_EHCI_CANCELLED,x->residual);
	rc=xfer_retire(e,slot);
	leave(e);return rc;
}

int i9100_ehci_xfer_status(struct i9100_ehci_host *e,unsigned slot,
	struct i9100_ehci_xsw *out)
{
	if(!valid(e)||slot>=I9100_EHCI_MAX_XFER||!out)
		return I9100_EHCI_ARGUMENT;
	*out=e->x[slot];
	/* A terminal state is reaped by the reader: the slot returns to
	 * FREE so the finite queue can accept new work - its receipt
	 * dies with it.  RESERVED is not terminal - a read must never
	 * unpin someone else's staging. */
	if(e->x[slot].state>=I9100_EHCI_X_DONE&&
		e->x[slot].state<I9100_EHCI_X_RESERVED){
		e->x[slot].state=I9100_EHCI_X_FREE;
		e->x[slot].reserved=0;e->x[slot].staged=0;
		e->x[slot].res_owner=0;e->x[slot].res_tok=0;}
	return 0;
}

/* Protected collect: identity + verdict + payload copied inside ONE
 * lock hold, then and only then the slot reaps - a result can never
 * belong to a slot's next owner. */
int i9100_ehci_collect(struct i9100_ehci_host *e,uint64_t token,
	struct i9100_ehci_xsw *verdict,uint8_t *dst,unsigned dstcap,
	unsigned *dstlen)
{
	struct i9100_ehci_xsw *x;uint8_t *cpu;
	unsigned slot,n;int rc;
	if(!valid(e)||!verdict)return I9100_EHCI_ARGUMENT;
	if(!token||(token&0xffU)>=I9100_EHCI_MAX_XFER||
		((token>>48)&0xffffU)!=I9100_EHCI_RES_MAGIC)
		return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	slot=(unsigned)(token&0xffU);x=&e->x[slot];
	if(x->res_tok!=token||x->res_owner!=(uintptr_t)e)
		{leave(e);return I9100_EHCI_OWNER;}
	if(x->state<I9100_EHCI_X_DONE||x->state>=I9100_EHCI_X_RESERVED)
		{leave(e);return I9100_EHCI_STATE;}
	*verdict=*x;
	/* Honest byte count: `received` is what the data qTD proved it
	 * wrote - 0 when the DATA stage never ran (SETUP failure), the
	 * full length on a clean stage, the exact partial count on a
	 * short or halted one.  Never the optimistic data_len-0. */
	n=x->data_is_in?x->received:0;
	if(n&&!dst){leave(e);return I9100_EHCI_ARGUMENT;} /* retain */
	if(n>dstcap)n=dstcap;
	if(n){
		cpu=i9100_ehci_data_cpu(e,slot,0);
		if(!cpu){leave(e);return I9100_EHCI_IO;} /* retain */
		memcpy(dst,cpu+I9100_EHCI_STAGE_OFF,n);
	}
	if(dstlen)*dstlen=n;
	x->state=I9100_EHCI_X_FREE; /* reap AFTER the protected copy */
	x->reserved=0;x->staged=0;
	x->res_owner=0;x->res_tok=0;
	leave(e);return 0;
}

int i9100_ehci_consumer_acquire(struct i9100_ehci_host *e)
{
	int rc;
	if(!valid(e))return I9100_EHCI_ARGUMENT;
	if(!ready(e))return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	if(!ready(e)){leave(e);return I9100_EHCI_DISABLED;}
	e->consumers++;
	leave(e);return 0;
}

int i9100_ehci_consumer_release(struct i9100_ehci_host *e)
{
	int rc;
	if(!valid(e))return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	if(e->consumers)e->consumers--;
	leave(e);return 0;
}

/* ---- generic bulk endpoints --------------------------------------
 * Handle truth inside the lock: magic + incarnation + generation +
 * slot index must all agree with a REGISTERED endpoint, so a stale,
 * foreign or forged handle never names another owner's pipe. */
static int ep_check(struct i9100_ehci_host *e,uint64_t h,unsigned *out)
{
	unsigned idx;
	if((h>>48)!=I9100_EHCI_EP_MAGIC)return I9100_EHCI_ARGUMENT;
	idx=(unsigned)(h&0xffU);
	if(idx>=I9100_EHCI_MAX_EP)return I9100_EHCI_ARGUMENT;
	if(((h>>32)&0xffffU)!=(e->incarnation&0xffffU))
		return I9100_EHCI_OWNER;
	if(!e->ep[idx].registered||
		e->ep[idx].generation!=((h>>8)&I9100_EHCI_EP_GEN_MAX))
		return I9100_EHCI_STATE;
	*out=idx;return 0;
}
/* A transfer slot still owes this endpoint: in-flight, or a terminal
 * result not yet collected (its receipt names the owner).  Both
 * binding forms count - a bulk data chain (ep_idx) AND a clear-halt
 * control stamped ch_ep/ch_gen at submit. */
static int ep_in_use(struct i9100_ehci_host *e,unsigned idx)
{
	unsigned i;
	for(i=0;i<I9100_EHCI_MAX_XFER;i++){
		const struct i9100_ehci_xsw *x=&e->x[i];
		if(x->state==I9100_EHCI_X_FREE||
			x->state==I9100_EHCI_X_RESERVED)continue;
		if(x->bulk&&x->ep_idx==(uint8_t)idx)return 1;
		if(x->ch_ep==(uint8_t)idx&&
			x->ch_gen==e->ep[idx].generation)return 1;
	}
	return 0;
}
/* One wire actor per physical pipe - the SAME criterion gates both
 * submission directions: a LINKED bulk data chain blocks a new
 * clear-halt, and a LINKED credentialed clear-halt control (stamped
 * ch_ep/ch_gen at submit) blocks new bulk DATA.  Without the second
 * half a bulk QH could publish while the CLEAR_FEATURE is still on
 * the wire and reset/reorder the toggle under the running QH.  A
 * retired (non-LINKED) transfer no longer occupies the wire; its
 * uncollected result still pins the endpoint via ep_in_use. */
static int ep_wire_busy(struct i9100_ehci_host *e,unsigned idx)
{
	unsigned i;
	for(i=0;i<I9100_EHCI_MAX_XFER;i++){
		const struct i9100_ehci_xsw *w=&e->x[i];
		if(w->state!=I9100_EHCI_X_LINKED)continue;
		if(w->bulk&&w->ep_idx==(uint8_t)idx)return 1;
		if(w->ch_ep==(uint8_t)idx&&
			w->ch_gen==e->ep[idx].generation)return 1;
	}
	return 0;
}

int i9100_ehci_ep_open(struct i9100_ehci_host *e,uint64_t dev_key,
	unsigned dev_gen,unsigned dev,unsigned ep,unsigned dir,
	unsigned mps,uintptr_t owner,uint64_t *handle)
{
	unsigned i;int rc;
	if(!valid(e)||!handle||!owner)return I9100_EHCI_ARGUMENT;
	if(!dev||dev>127||!ep||ep>15||dir>1||mps!=512U)
		return I9100_EHCI_ARGUMENT;
	if(!ready(e))return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	if(!ready(e)){leave(e);return I9100_EHCI_DISABLED;}
	if(e->ep_seq>=I9100_EHCI_EP_GEN_MAX)
		{leave(e);return I9100_EHCI_BUSY;}
	for(i=0;i<I9100_EHCI_MAX_EP;i++)
		if(e->ep[i].registered&&e->ep[i].dev_key==dev_key&&
			e->ep[i].dev_gen==dev_gen&&e->ep[i].dev==dev&&
			e->ep[i].epnum==ep&&e->ep[i].dir==dir&&
			e->ep[i].live)
			{leave(e);return I9100_EHCI_STATE;}
	/* Physical pipe exclusivity: the wire endpoint is (dev,ep,dir) -
	 * a second LOGICAL registration on it, however keyed, would run
	 * its own QH/overlay against the same pipe and break the
	 * one-transfer ordering proof.  An INVALIDATED old binding
	 * still owns its physical debt until closed, so a foreign owner
	 * is BUSY - never a silent second tenant. */
	for(i=0;i<I9100_EHCI_MAX_EP;i++)
		if(e->ep[i].registered&&e->ep[i].dev==dev&&
			e->ep[i].epnum==ep&&e->ep[i].dir==dir)
			{leave(e);return I9100_EHCI_BUSY;}
	for(i=0;i<I9100_EHCI_MAX_EP;i++)
		if(!e->ep[i].registered)break;
	if(i==I9100_EHCI_MAX_EP){leave(e);return I9100_EHCI_BUSY;}
	{struct i9100_ehci_ep *p=&e->ep[i];
	p->registered=1;p->live=1;p->generation=++e->ep_seq;
	p->owner=owner;p->dev_key=dev_key;p->dev_gen=dev_gen;
	p->dev=dev;p->epnum=ep;p->dir=dir;p->mps=mps;
	/* Same physical pipe reopened inside the same verified device
	 * generation: inherit its last proven wire state (a device at
	 * DATA1 does NOT reset just because a registration closed).
	 * No entry = fresh pipe -> DATA0, UNLESS the bounded history
	 * ever overflowed: an evicted/unbanked state can never be told
	 * apart from a fresh one, so it is honestly UNKNOWN and the
	 * owner recovers through a real CLEAR_FEATURE - never guessed. */
	p->dt=0;p->dt_known=e->ep_phys_ovf?0:1;p->halted=0;
	{unsigned ph;for(ph=0;ph<I9100_EHCI_MAX_EP;ph++)
		if(e->ep_phys[ph].valid&&
			e->ep_phys[ph].dev_key==dev_key&&
			e->ep_phys[ph].dev_gen==dev_gen&&
			e->ep_phys[ph].dev==dev&&
			e->ep_phys[ph].epnum==ep&&
			e->ep_phys[ph].dir==dir){
			p->dt=e->ep_phys[ph].dt;
			p->dt_known=e->ep_phys[ph].dt_known;
			p->halted=e->ep_phys[ph].halted;break;}}
	e->consumers++;            /* pin the controller */
	*handle=I9100_EHCI_EP_TOKEN(e,i,p->generation);}
	leave(e);return 0;
}

int i9100_ehci_ep_status(struct i9100_ehci_host *e,uint64_t handle,
	struct i9100_ehci_ep_status *out)
{
	unsigned idx;int rc;
	if(!valid(e)||!out)return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	rc=ep_check(e,handle,&idx);
	if(!rc){struct i9100_ehci_ep *p=&e->ep[idx];
		out->registered=p->registered;out->live=p->live;
		out->halted=p->halted;out->dt=p->dt;
		out->dt_known=p->dt_known;out->dev=p->dev;
		out->ep=p->epnum;out->dir=p->dir;out->mps=p->mps;
		out->dev_gen=p->dev_gen;out->dev_key=p->dev_key;
		out->owner=p->owner;}
	leave(e);return rc;
}

int i9100_ehci_ep_invalidate(struct i9100_ehci_host *e,uint64_t dev_key)
{
	unsigned i;int rc;
	if(!valid(e))return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	for(i=0;i<I9100_EHCI_MAX_EP;i++)
		if(e->ep[i].registered&&e->ep[i].dev_key==dev_key)
			e->ep[i].live=0;
	leave(e);return 0;
}

int i9100_ehci_ep_close(struct i9100_ehci_host *e,uint64_t handle,
	uintptr_t owner)
{
	unsigned idx,i;int rc;
	if(!valid(e))return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	rc=ep_check(e,handle,&idx);
	if(rc){leave(e);return rc;}
	if(e->ep[idx].owner!=owner){leave(e);return I9100_EHCI_OWNER;}
	/* an owed transfer or uncollected result keeps the
	 * registration - and the controller pin - alive */
	if(ep_in_use(e,idx)){leave(e);return I9100_EHCI_BUSY;}
	/* Closing is a LOGICAL act only: the device-side pipe keeps
	 * whatever toggle/halt state the last transfer proved.  Bank it
	 * so a later open of the same physical pipe does not guess
	 * DATA0 at a device that is really at DATA1. */
	for(i=0;i<I9100_EHCI_MAX_EP;i++)
		if(!e->ep_phys[i].valid||
			(e->ep_phys[i].dev_key==e->ep[idx].dev_key&&
			e->ep_phys[i].dev_gen==e->ep[idx].dev_gen&&
			e->ep_phys[i].dev==e->ep[idx].dev&&
			e->ep_phys[i].epnum==e->ep[idx].epnum&&
			e->ep_phys[i].dir==e->ep[idx].dir))break;
	if(i<I9100_EHCI_MAX_EP){
		e->ep_phys[i].valid=1;
		e->ep_phys[i].dev_key=e->ep[idx].dev_key;
		e->ep_phys[i].dev_gen=e->ep[idx].dev_gen;
		e->ep_phys[i].dev=e->ep[idx].dev;
		e->ep_phys[i].epnum=e->ep[idx].epnum;
		e->ep_phys[i].dir=e->ep[idx].dir;
		e->ep_phys[i].dt=e->ep[idx].dt;
		e->ep_phys[i].dt_known=e->ep[idx].dt_known;
		e->ep_phys[i].halted=e->ep[idx].halted;
	}else e->ep_phys_ovf=1; /* bounded history full: this pipe's
	                       * proven state is dropped - a later
	                       * no-match open must answer UNKNOWN */
	memset(&e->ep[idx],0,sizeof(e->ep[idx]));
	if(e->consumers)e->consumers--;
	leave(e);return 0;
}

/* Credentialed bulk submit: the receipt names the slot, the handle
 * names the endpoint; both are proven inside ONE lock hold before a
 * single descriptor word is written. */
int i9100_ehci_bulk_on(struct i9100_ehci_host *e,uint64_t receipt,
	uint64_t ep_handle,unsigned data_len,unsigned flags,
	unsigned timeout_us)
{
	struct i9100_ehci_xsw *x;
	struct i9100_ehci_ep *p;
	uint8_t *qh;
	uint32_t dp,tok;
	unsigned slot,i,qhs,ntd,zlp,ep_idx;
	int tds[4]={0,0,0,0},rc,ntake=0;
	if(!valid(e)||!receipt||!timeout_us||
		(flags&~I9100_EHCI_BULK_ZLP))
		return I9100_EHCI_ARGUMENT;
	if(!ready(e))return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	if(!ready(e)){leave(e);return I9100_EHCI_DISABLED;}
	if(e->error){leave(e);return e->error;}
	if(!e->running){leave(e);return I9100_EHCI_STATE;}
	rc=ep_check(e,ep_handle,&ep_idx);
	if(rc){leave(e);return rc;}
	p=&e->ep[ep_idx];
	/* device-binding gates: only a live, unhalted, toggle-proven
	 * endpoint admits a NEW submit; the retired path never does. */
	if(!p->live){leave(e);return I9100_EHCI_STATE;}
	if(p->halted){leave(e);return I9100_EHCI_STALL;}
	if(!p->dt_known){leave(e);return I9100_EHCI_STATE;}
	if(flags&I9100_EHCI_BULK_ZLP&&p->dir)
		{leave(e);return I9100_EHCI_ARGUMENT;}
	if(p->dir){ /* IN: request is an MPS multiple, 1..3584 */
		if(!data_len||data_len%512U||data_len>3584U)
			{leave(e);return I9100_EHCI_ARGUMENT;}
	}else{ /* OUT: staged length, 0..3840 */
		if(data_len>I9100_EHCI_STAGE_MAX)
			{leave(e);return I9100_EHCI_ARGUMENT;}
	}
	{uint32_t v;rc=e_rd(e,EOPS(e,I9100_EHCI_USBSTS),&v);
	 if(rc){leave(e);return rc;}}
	rc=res_check(e,receipt,&slot);
	if(rc){leave(e);return rc;}
	x=&e->x[slot];
	/* One physical pipe, one wire order: a second independent QH
	 * for the SAME endpoint would seed the same overlay toggle and
	 * interleave packets on the wire - and a bulk QH publishing
	 * while a CLEAR_FEATURE is still LINKED could collide with the
	 * toggle reset itself.  The shared wire-busy criterion covers
	 * BOTH bound forms (bulk ep_idx and clear-halt ch_ep/ch_gen);
	 * BUSY keeps this reservation pinned - a different endpoint
	 * keeps its own slot/QH/toggle and runs concurrently. */
	if(ep_wire_busy(e,ep_idx)){leave(e);return I9100_EHCI_BUSY;}
	if(data_len&&!p->dir&&!x->staged)
		{leave(e);return I9100_EHCI_ARGUMENT;}
	zlp=0;
	if(!p->dir&&(flags&I9100_EHCI_BULK_ZLP)&&data_len&&
		!(data_len%512U))zlp=1;
	ntd=1U+zlp;
	for(i=0;i<ntd;i++){int t=td_alloc(e);
		if(t<0)goto unwind;tds[i]=t;ntake++;}
	qhs=slot+1;
	rc=i9100_dma_prepare(e->data[slot],
		p->dir?I9100_DMA_FROM_DEVICE:I9100_DMA_TO_DEVICE);
	if(rc)goto unwind;
	dp=e->data[slot]->physical;
	/* DATA qTD: the only stage - PID per direction, NO dt bit
	 * seed (DTC=0 keeps the QH overlay's running toggle), IOC
	 * only when it terminates the chain. */
	tok=I9100_EHCI_TOK_LEN(data_len)|I9100_EHCI_TOK_CERR(3)|
		(p->dir?I9100_EHCI_TOK_PID_IN:I9100_EHCI_TOK_PID_OUT)|
		I9100_EHCI_TOK_ACTIVE|
		(zlp?0:I9100_EHCI_TOK_IOC);
	rc=td_build(e,tds[0],zlp?td_pa(e,tds[1]):0,
		I9100_EHCI_LIST_END,tok,
		dp+I9100_EHCI_STAGE_OFF,data_len);
	if(rc)goto abort_dma;
	if(zlp){
		/* terminating zero packet: a second, empty OUT data
		 * qTD that flips the toggle one last time. */
		tok=I9100_EHCI_TOK_CERR(3)|I9100_EHCI_TOK_PID_OUT|
			I9100_EHCI_TOK_IOC|I9100_EHCI_TOK_ACTIVE;
		rc=td_build(e,tds[1],0,I9100_EHCI_LIST_END,tok,
			dp+I9100_EHCI_STAGE_OFF,0);
		if(rc)goto abort_dma;
		wr32(td_cp(e,tds[0]),0,td_pa(e,tds[1]));
	}
	qh=qh_cp(e,qhs);
	qh_clear_overlay(e,qhs);
	wr32(qh,1,qh_info1(p->dev,p->epnum,p->mps,0));
	wr32(qh,2,1U<<30);
	/* Seed the overlay's toggle with the endpoint's proven state:
	 * only bit31 - the HC manages it per-packet from here. */
	wr32(qh,6,p->dt?I9100_EHCI_TOK_DT:0U);
	wr32(qh,4,td_pa(e,tds[0]));
	__sync_synchronize();
	x->qh_slot=qhs;x->qhs=qhs;x->ntd=ntd;
	for(i=0;i<ntd;i++)x->td_slot[i]=(unsigned)tds[i];
	x->dev=(uint8_t)p->dev;x->ep=(uint8_t)p->epnum;
	x->data_is_in=p->dir;x->data_len=data_len;
	x->bulk=1;x->data_td=0;x->ep_idx=(uint8_t)ep_idx;
	x->ch_ep=I9100_EHCI_MAX_EP;x->ch_gen=0;
	x->residual=0;x->received=0;x->first_error=0;x->pend_state=0;
	x->pend_error=0;x->spins=0;
	x->deadline_ns=e->io.now_ns(e->io.cookie)+
		(uint64_t)timeout_us*1000ULL;
	/* A successful submit CONSUMES the reservation and its staged
	 * authority: nothing downstream may reuse this slot's stage as
	 * implicit proof, and a later reap/cancel/re-reserve starts
	 * clean - a stale staged flag can never authorise an anonymous
	 * control OUT on a freed slot. */
	x->reserved=0;x->staged=0;
	x->state=I9100_EHCI_X_LINKED;
	async_link(e,qhs);
	leave(e);
	return (int)slot;
abort_dma:
	i9100_dma_abort(e->data[slot]);
unwind:
	for(i=0;i<(unsigned)ntake;i++)td_free(e,(unsigned)tds[i]);
	leave(e);return rc?rc:I9100_EHCI_BUSY;
}

/* CLEAR_FEATURE(ENDPOINT_HALT) through the real credentialed control
 * path: the request rides an ordinary EP0 control transfer whose
 * receipt stays the caller's; only a DONE verdict (the status stage
 * really landed) flips the endpoint back to DATA0/unhalted - and the
 * ch_ep/ch_gen binding is stamped inside the SAME lock hold, before
 * the chain goes live, so a fast HC can never complete unmarked. */
int i9100_ehci_ep_clear_halt(struct i9100_ehci_host *e,uint64_t receipt,
	uint64_t ep_handle,unsigned timeout_us)
{
	uint8_t setup8[8];
	unsigned idx;int rc;
	if(!valid(e)||!timeout_us)return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	/* ONE lock hold binds everything: handle magic/generation, the
	 * endpoint's live binding, the pinned dev/ep/dir identity and
	 * the credentialed control submit itself.  An unlocked window
	 * here could retarget a stale handle's request at a freshly
	 * re-registered pipe - the setup bytes are built from the entry
	 * verified in THIS hold. */
	rc=ep_check(e,ep_handle,&idx);
	if(!rc&&!e->ep[idx].live)rc=I9100_EHCI_STATE;
	/* One wire actor at a time: a CLEAR_FEATURE racing in-flight
	 * bulk DATA on the same physical pipe could reset the toggle
	 * under the running QH - and a second clear-halt could reorder
	 * the reset itself.  The shared wire-busy criterion covers
	 * both bound forms; BUSY keeps the caller's reservation
	 * pinned untouched. */
	if(!rc&&ep_wire_busy(e,idx))rc=I9100_EHCI_BUSY;
	if(!rc){
		struct i9100_ehci_ep *p=&e->ep[idx];
		setup8[0]=0x02; /* host->device, standard, endpoint */
		setup8[1]=0x01; /* CLEAR_FEATURE */
		setup8[2]=0x00;setup8[3]=0x00; /* ENDPOINT_HALT */
		setup8[4]=(uint8_t)(p->epnum|(p->dir?0x80U:0x00U));
		setup8[5]=0x00;setup8[6]=0x00;setup8[7]=0x00;
		rc=control_locked(e,&receipt,p->dev,0,64,setup8,0,0,
			timeout_us,idx,p->generation);
	}
	leave(e);return rc;
}

int i9100_ehci_port_status(struct i9100_ehci_host *e,unsigned port,
	uint32_t *out)
{
	int rc;
	if(!valid(e)||!out||port>=I9100_HSIC_MIN_PORTS)
		return I9100_EHCI_ARGUMENT;
	if(!ready(e))return I9100_EHCI_DISABLED;
	if(!e->enabled)return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	if(!ready(e)){leave(e);return I9100_EHCI_DISABLED;}
	rc=e_rd(e,EOPS(e,I9100_EHCI_PORTSC0+4*port),out);
	leave(e);return rc;
}

/* Locked reset-debt settle: the caller already holds the core lock.
 * A single bounded rd -> deassert-write -> rd proof attempt; clears
 * our port's bit only on real readback.  Shared by the budget
 * reset's own cleanup, the public settle entry and controller
 * close's in-lock debt barrier - never re-enters the lock. */
static int port_reset_settle_locked(struct i9100_ehci_host *e,
	unsigned port)
{
	uint32_t psc;int rc;
	if(!(e->reset_debt&(1U<<port)))return 0;
	rc=e_rd(e,EOPS(e,I9100_EHCI_PORTSC0+4*port),&psc);
	if(!rc)rc=e_wr(e,EOPS(e,I9100_EHCI_PORTSC0+4*port),
		(psc|I9100_EHCI_PSC_CSC|I9100_EHCI_PSC_PEC|
		I9100_EHCI_PSC_OCC)&~I9100_EHCI_PSC_RESET&
		~I9100_EHCI_PSC_OWNER);
	if(!rc)rc=e_rd(e,EOPS(e,I9100_EHCI_PORTSC0+4*port),&psc);
	if(!rc&&!(psc&I9100_EHCI_PSC_RESET))
		e->reset_debt&=~(1U<<port);
	else if(!rc)rc=I9100_EHCI_STATE; /* wrote but cannot prove */
	return rc;
}

int i9100_ehci_enum_port_reset_budget(struct i9100_ehci_host *e,
	unsigned port,unsigned budget_us,uintptr_t owner)
{
	uint32_t psc;int rc;
	uint64_t start,dl,last;unsigned stall;
	if(!valid(e)||port>=I9100_HSIC_MIN_PORTS)return I9100_EHCI_ARGUMENT;
	if(!ready(e))return I9100_EHCI_DISABLED;
	if(!e->enabled||!e->running)return I9100_EHCI_DISABLED;
	/* The spec pulse alone needs a real 50ms; a budget that cannot
	 * even cover it is refused BEFORE any register I/O - a 0/1us
	 * caller never gets a read or a write. */
	if(budget_us<=50000U)return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	if(!ready(e)){leave(e);return I9100_EHCI_DISABLED;}
	/* RESET drives a device-state change: while the wire port is
	 * granted to an enumerator, only that owner may pulse it - a
	 * raw or foreign caller is refused inside this same lock hold,
	 * before the first read or write. */
	if(e->enum_port[port]&&e->enum_port[port]!=owner){
		leave(e);return I9100_EHCI_BUSY;}
	start=e->io.now_ns(e->io.cookie);
	dl=start+(uint64_t)budget_us*1000ULL;
	rc=e_rd(e,EOPS(e,I9100_EHCI_PORTSC0+4*port),&psc);
	/* PORT_RESET is a host-driven bit8 pulse, not a PE write: assert
	 * it, W1C-clear the change bits, then hold the line a REAL 50ms
	 * measured from the monotonic clock.  A frozen clock is a
	 * bounded stall refusal; ANY backwards step (now<start or
	 * now<last) is an immediate failure - unsigned delta arithmetic
	 * never wraps a rewind into a completed pulse.  OWNER is never
	 * touched - the port stays routed to EHCI. */
	if(!rc){
		rc=e_wr(e,EOPS(e,I9100_EHCI_PORTSC0+4*port),
			(psc|I9100_EHCI_PSC_CSC|I9100_EHCI_PSC_PEC|
			I9100_EHCI_PSC_OCC|I9100_EHCI_PSC_RESET)&
			~I9100_EHCI_PSC_OWNER);
		/* possibly asserted even if the write errored: a posted
		 * write dropped on a dying clock cannot be proven absent.
		 * Debt owed until deassert + readback proof, on every
		 * exit path, and only ever on OUR port. */
		e->reset_debt|=1U<<port;
	}
	for(last=start,stall=0;!rc;){
		uint64_t now=e->io.now_ns(e->io.cookie);
		if(now<start||now<last){rc=I9100_EHCI_TIMEOUT;break;}
		if(now>=dl||stall>=256U){rc=I9100_EHCI_TIMEOUT;break;}
		if(now-start>=50000000ULL)break;
		if(now<=last)stall++;else stall=0;
		last=now;
		e->io.delay_us(e->io.cookie,1000);
	}
	/* Once we may have asserted, a deassert is owed on EVERY path -
	 * success or failure.  The bit only clears when the write
	 * applies AND the readback proves RESET released; a refused
	 * write or an unreadable bus keeps the debt for a same-owner
	 * settle, and the FIRST error stays latched. */
	if(e->reset_debt&(1U<<port)){
		int drc=port_reset_settle_locked(e,port);
		if(!rc)rc=drc;
	}
	if(!rc&&(psc&I9100_EHCI_PSC_CCS)){
		uint64_t now=e->io.now_ns(e->io.cookie);
		uint64_t left=now>=dl||now<start?0:dl-now;
		rc=left?e_wait(e,EOPS(e,I9100_EHCI_PORTSC0+4*port),
			I9100_EHCI_PSC_PEC|I9100_EHCI_PSC_PE,
			I9100_EHCI_PSC_PEC|I9100_EHCI_PSC_PE,
			left<PRST_NS?left:PRST_NS):I9100_EHCI_TIMEOUT;
	}
	if(!rc)rc=e_wr(e,EOPS(e,I9100_EHCI_PORTSC0+4*port),
		I9100_EHCI_PSC_PEC|I9100_EHCI_PSC_CSC|
		I9100_EHCI_PSC_OCC); /* W1C acknowledge */
	if(rc){latch(e,rc);leave(e);return rc;}
	rc=e_rd(e,EOPS(e,I9100_EHCI_PORTSC0+4*port),&psc);
	leave(e);return rc;
}

int i9100_ehci_port_reset_budget(struct i9100_ehci_host *e,
	unsigned port,unsigned budget_us)
{
	/* Uncredentialed caller: refused on a granted port. */
	return i9100_ehci_enum_port_reset_budget(e,port,budget_us,0);
}

unsigned i9100_ehci_port_reset_debt(struct i9100_ehci_host *e,
	unsigned port)
{
	unsigned d;
	if(!valid(e)||port>=I9100_HSIC_MIN_PORTS)return 0;
	if(enter(e))return 1; /* cannot inspect - assume owed */
	d=(e->reset_debt>>port)&1U;
	leave(e);return d;
}

int i9100_ehci_enum_port_reset_settle(struct i9100_ehci_host *e,
	unsigned port,unsigned budget_us,uintptr_t owner)
{
	int rc;
	if(!valid(e)||port>=I9100_HSIC_MIN_PORTS)return I9100_EHCI_ARGUMENT;
	if(!e->initialized||e->closed)return I9100_EHCI_DISABLED;
	rc=enter(e);if(rc)return rc;
	/* Same grant gate as the assert path: deasserting another
	 * enumerator's line is a device-state change too. */
	if(e->enum_port[port]&&e->enum_port[port]!=owner){
		leave(e);return I9100_EHCI_BUSY;}
	(void)budget_us; /* a single bounded deassert + readback
	 * attempt - the caller may retry within ITS budget */
	rc=port_reset_settle_locked(e,port);
	leave(e);return rc;
}

int i9100_ehci_port_reset_settle(struct i9100_ehci_host *e,
	unsigned port,unsigned budget_us)
{
	return i9100_ehci_enum_port_reset_settle(e,port,budget_us,0);
}

int i9100_ehci_port_reset(struct i9100_ehci_host *e,unsigned port)
{
	/* Classic entry: the original worst case - the 50ms pulse plus
	 * the full 80ms PE bias window. */
	return i9100_ehci_enum_port_reset_budget(e,port,130000U,0);
}

/* Wire-port enumeration grant: the physical port and the default
 * device address behind it are a single shared resource.  A second
 * enumerator must be refused BEFORE it can write RESET - pure
 * lock-domain state, no register I/O at all.  The grant outlives
 * one failed sequence and is only surrendered at the owner's
 * close, so a stale binding's live debt can never be re-addressed
 * underneath by a competing EN object. */
int i9100_ehci_enum_port_claim(struct i9100_ehci_host *e,
	unsigned port,uintptr_t owner)
{
	int rc;
	if(!valid(e)||port>=I9100_HSIC_MIN_PORTS||!owner)
		return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	if(e->enum_port[port]&&e->enum_port[port]!=owner)
		{leave(e);return I9100_EHCI_BUSY;}
	e->enum_port[port]=owner;
	leave(e);return 0;
}

int i9100_ehci_enum_port_release(struct i9100_ehci_host *e,
	unsigned port,uintptr_t owner)
{
	int rc;
	if(!valid(e)||port>=I9100_HSIC_MIN_PORTS||!owner)
		return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	if(e->enum_port[port]&&e->enum_port[port]!=owner)
		{leave(e);return I9100_EHCI_STATE;}
	e->enum_port[port]=0;
	leave(e);return 0;
}

/* Shared-bus device-address grant: ports are only wires onto the
 * same address space - while a configured address is owned, no
 * other enumerator may hand it to a device on ANY port.  Pure
 * lock-domain state, zero register I/O. */
int i9100_ehci_enum_addr_claim(struct i9100_ehci_host *e,
	unsigned addr,uintptr_t owner)
{
	int rc;
	if(!valid(e)||!addr||addr>127U||!owner)
		return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	if(e->enum_addr[addr]&&e->enum_addr[addr]!=owner)
		{leave(e);return I9100_EHCI_BUSY;}
	e->enum_addr[addr]=owner;
	leave(e);return 0;
}

int i9100_ehci_enum_addr_release(struct i9100_ehci_host *e,
	unsigned addr,uintptr_t owner)
{
	int rc;
	if(!valid(e)||!addr||addr>127U||!owner)
		return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	if(e->enum_addr[addr]&&e->enum_addr[addr]!=owner)
		{leave(e);return I9100_EHCI_STATE;}
	e->enum_addr[addr]=0;
	leave(e);return 0;
}

/* Engine-idle truth for the DMA guard: the pool is idle only when the
 * async schedule provably stopped AND no xfer QH remains linked; a
 * data slot is idle while its QH slot is unlinked. */
int i9100_ehci_dma_idle(struct i9100_ehci_host *e,unsigned which,
	unsigned slot)
{
	unsigned i;
	if(!valid(e)||!e->initialized)return 0; /* no engine: idle */
	if(which==I9100_EHCI_IDLE_DESC){
		if((e->issued||e->running)&&!e->halted)return 1;
		for(i=0;i<I9100_EHCI_MAX_XFER;i++)
			if(e->x[i].qh_slot||e->x[i].need_iaa)return 1;
		return 0;
	}
	if(which==I9100_EHCI_IDLE_DATA&&slot<I9100_EHCI_MAX_XFER)
		return (e->x[slot].qh_slot||e->x[slot].need_iaa)?1:0;
	return 1;
}

int i9100_ehci_status(struct i9100_ehci_host *e,
	struct i9100_ehci_status *out)
{
	unsigned i;
	if(!valid(e)||!out)return I9100_EHCI_ARGUMENT;
	memset(out,0,sizeof(*out));
	out->initialized=e->initialized;out->enabled=e->enabled;
	out->running=e->running;out->closed=e->closed;
	out->halted=e->halted;out->n_ports=e->n_ports;out->ops=e->ops;
	out->error=e->error;
	for(i=0;i<I9100_EHCI_MAX_XFER;i++){
		out->xstate[i]=e->x[i].state;
		if(e->x[i].state==I9100_EHCI_X_LINKED)out->active++;
	}
	{unsigned f=0;for(i=0;i<I9100_EHCI_MAX_TD;i++)
		if(!(e->td_used&(1U<<i)))f++;
	 out->linked_free_td=f;}
	return 0;
}

int i9100_ehci_close(struct i9100_ehci_host *e)
{
	unsigned i;
	int rc;
	if(valid(e)&&e->closed&&!e->initialized)return 0;
	if(!valid(e))return I9100_EHCI_ARGUMENT;
	rc=enter(e);if(rc)return rc;
	/* A live consumer hold pins the controller's objects: the
	 * controller refuses to tear down underneath a consumer that may
	 * still own in-flight transfers or uncollected results. */
	if(e->consumers){leave(e);return I9100_EHCI_BUSY;}
	/* An unproven RESET release is owed hardware cleanup before the
	 * object may die: settle each recorded port (deassert+readback)
	 * while the controller is still alive; any unprovable line keeps
	 * the object for a same-owner retry. */
	for(i=0;i<I9100_HSIC_MIN_PORTS&&e->reset_debt;i++)
		if(e->reset_debt&(1U<<i)){
			/* already inside the core lock: use the locked
			 * helper, never the public re-entering entry */
			rc=port_reset_settle_locked(e,i);
			if(!rc&&e->reset_debt&(1U<<i))
				rc=I9100_EHCI_STATE;
			if(rc)goto retain;
		}
	/* Retire every linked xfer first: unlink + IAA per transfer. */
	for(i=0;i<I9100_EHCI_MAX_XFER;i++)
		if(e->x[i].state==I9100_EHCI_X_LINKED){
			xfer_verdict(e,i,I9100_EHCI_X_CANCELLED,
				I9100_EHCI_CANCELLED,e->x[i].residual);
			rc=xfer_retire(e,i);
			if(rc)goto retain;
		}
	/* `issued`, not `running`: a failed enable may already have
	 * pushed RUN|ASE to the HC.  Every stop step is attempted and
	 * every proof is required - close only succeeds when the async
	 * and periodic schedules and the run bit are all provably off. */
	if(e->running||e->issued){
		uint32_t cmd;
		int bad=0,step;
		rc=e_rd(e,EOPS(e,I9100_EHCI_USBCMD),&cmd);
		if(!rc)rc=e_wr(e,EOPS(e,I9100_EHCI_USBCMD),
			cmd&~(I9100_EHCI_CMD_ASE|I9100_EHCI_CMD_PSE));
		step=e_wait(e,EOPS(e,I9100_EHCI_USBSTS),
			I9100_EHCI_STS_ASS|I9100_EHCI_STS_PSS,0,ASS_NS);
		if(!bad)bad=rc?rc:step;
		if(!rc)rc=e_rd(e,EOPS(e,I9100_EHCI_USBCMD),&cmd);
		if(!rc)rc=e_wr(e,EOPS(e,I9100_EHCI_USBCMD),
			cmd&~I9100_EHCI_CMD_RUN);
		step=e_wait(e,EOPS(e,I9100_EHCI_USBSTS),
			I9100_EHCI_STS_HALT,I9100_EHCI_STS_HALT,HALT_NS);
		if(!bad)bad=rc?rc:step;
		if(bad){rc=bad;goto retain;}
		e->halted=1;e->running=0;e->issued=0;
	}
	/* Descriptors back to the CPU: is_idle (i9100_ehci_dma_idle) is
	 * now provably 0 - halted schedule, no linked QHs. */
	if(e->desc->state==I9100_DMA_DEVICE)
	{rc=i9100_dma_complete(e->desc);if(rc)goto retain_io;}
	else if(e->desc->state==I9100_DMA_QUARANTINED)
	{rc=i9100_dma_abort(e->desc);if(rc)goto retain_io;}
	for(i=0;i<I9100_EHCI_MAX_XFER;i++){
		struct i9100_dma_buffer *d=e->data[i];
		if(d->state==I9100_DMA_DEVICE)
		{rc=i9100_dma_complete(d);if(rc)goto retain_io;}
		else if(d->state==I9100_DMA_QUARANTINED)
		{rc=i9100_dma_abort(d);if(rc)goto retain_io;}
	}
	rc=i9100_hsic_host_child_close(e->host,e);
	if(rc)goto retain_io;
	e->enabled=0;e->initialized=0;e->closed=1;e->generation++;
	leave(e);return 0;
retain_io:
	latch(e,I9100_EHCI_IO);goto retain;
retain:
	leave(e);return rc;
}
