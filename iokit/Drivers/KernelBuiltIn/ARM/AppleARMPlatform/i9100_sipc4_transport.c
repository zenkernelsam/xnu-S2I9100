/* SPDX-License-Identifier: BSD-2-Clause */
/* Default-OFF bounded SIPC4 message transport over the approved
 * USB device broker.  See i9100_sipc4_transport.h for the wire,
 * lifetime and backpressure contract.  Lock order is strictly
 * transport io.lock -> broker io.lock -> en -> ehci; no public
 * entry point re-enters its own lock, no callback runs under a
 * lock, and an unlock/lock refusal never clears a token or drops
 * a borrow. */
#include <stdint.h>
#include <string.h>
#include "i9100_sipc4_transport.h"

#define S4T_TIMEOUT_US  1000000U
#define S4T_MPS         512U        /* HS bulk max packet */
#define S4T_OWNER_MAGIC 0x54000000U /* "T" tag, low24 = serial */
#define S4T_OWNER_BOUND 0xffffffU
#define S4T_ISSUE_BOUND 0xffffffffULL

static unsigned s4t_seq;   /* global saturating incarnation issuer */

static int tvalid(const struct i9100_sipc4_transport *t)
{
	return t!=0&&t->self==(uintptr_t)t;
}

/* Every enabled attach claims one serial from a non-reusable,
 * saturating issuer.  It is the instance's incarnation for job
 * ids AND its owner principal for broker receipts - pointer
 * reuse or close/reinit can never recreate these credentials. */
static int s4t_issue(unsigned *out)
{
	unsigned old;
	for(;;){
		/* One real atomic discipline for the shared global:
		 * a plain-word read here races the CAS below (multiple
		 * transports hold independent io.locks, so nothing
		 * serializes them) - same __atomic contract as the
		 * EN-session seal words, no volatile, no runtime call. */
		old=__atomic_load_n(&s4t_seq,__ATOMIC_ACQUIRE);
		if(old>=S4T_OWNER_BOUND)return I9100_EHCI_BUSY;
		if(__atomic_compare_exchange_n(&s4t_seq,&old,old+1,1,
			__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
			*out=old+1;return 0;}
	}
}

static int tx_find(const struct i9100_sipc4_transport *t,
	uint64_t job)
{
	unsigned i;
	for(i=0;i<I9100_S4T_MAX_TX;i++)
		if(t->tx[i].state!=I9100_S4T_TX_FREE&&
			t->tx[i].id==job)return (int)i;
	return -1;
}

/* Issue the next per-queue insertion serial.  The issuer is
 * uint32-bounded AND provably strict-FIFO: hitting the bound
 * renumbers the <=4 live entries compactly in their current
 * order, so a serial can never wrap to zero or alias a live
 * entry - queue order is exact, holes and cross-pipe reaps
 * included. */
static unsigned rxq_next_seq(struct i9100_sipc4_transport *t)
{
	unsigned i,j,n=0;
	unsigned idx[I9100_S4T_MAX_RXMSG];
	if(t->rxq_seq!=~0U)return ++t->rxq_seq;
	for(i=0;i<I9100_S4T_MAX_RXMSG;i++)
		if(t->rxq[i].used)idx[n++]=i;
	for(i=1;i<n;i++){
		unsigned x=idx[i];
		for(j=i;j&&t->rxq[idx[j-1]].seq>t->rxq[x].seq;j--)
			idx[j]=idx[j-1];
		idx[j]=x;
	}
	for(i=0;i<n;i++)t->rxq[idx[i]].seq=i+1;
	t->rxq_seq=n;
	return ++t->rxq_seq;
}

/* THE one accumulation point for cumulative wire audit: a
 * counter that cannot represent the true total pins at
 * UINT_MAX and latches its audit_sat bit - the value stays a
 * documented lower bound, never a wrapped lie.  Conservation
 * (input = held + pending + delivered + dropped) is exact
 * until the pin; live gauges (held, pending_len) are bounded
 * by the staging buffers and never reach this helper. */
static void s4t_wire_acc(unsigned *ctr,unsigned *sat,
	unsigned bit,unsigned n)
{
	if(n>~(unsigned)0-*ctr){*ctr=~(unsigned)0;*sat|=bit;}
	else *ctr+=n;
}

/* One-way protocol quarantine (see header): the OUT stream to
 * the CP is a framed protocol, and a truncated frame leaves
 * the peer waiting for a tail that can never arrive - a later
 * frame would be consumed AS that tail.  The conservative
 * whole-binding seal is now TWO ordered things: FIRST the
 * EN-session protocol gate (`proto_seal`), ONE atomic word
 * publish that NO lock can refuse - it lands unconditionally
 * before any teardown attempt, so a refused FIRST broker lock
 * can never leave the epoch admitted, and every admission
 * path (new transport init/binding snapshot, work lease,
 * reserve, payload, submit, clear-halt, child pin, a new
 * broker on the same EN epoch) refuses the sealed epoch
 * inside its own lock domain.  SECOND the real ordered
 * broker_invalidate teardown.  Unstarted jobs get an explicit
 * terminal result for their own owners; published and
 * uncollected work keeps settling under the same owner.
 * `seal_pending` carries the teardown debt and clears ONLY
 * on a fully-completed invalidate - a refused first lock, a
 * deep EN/HC BUSY or any unknown/nonzero outcome keeps it
 * open for step_seal/close to retry the REAL quiesce. */
static void s4t_seal(struct i9100_sipc4_transport *t,int reason)
{
	unsigned i;int rc;
	if(!t->quarantine){t->quarantine=1;t->seal_reason=reason;}
	for(i=0;i<I9100_S4T_MAX_TX;i++)
		if(t->tx[i].state==I9100_S4T_TX_QUEUED){
			if(!t->tx[i].error)
				t->tx[i].error=I9100_S4T_SEALED;
			t->tx[i].state=I9100_S4T_TX_DONE;
		}
	/* Gate first, unconditionally: the atomic session seal
	 * cannot be refused by any lock, so the epoch is closed
	 * to new admissions the instant this returns - even if
	 * the very first broker lock below is denied. */
	(void)i9100_usb_broker_protocol_seal(t->bk);
	t->seal_pending=1;
	rc=i9100_usb_broker_invalidate(t->bk);
	if(!rc)t->seal_pending=0;
}

/* THE one DONE transition point: a job whose publish FACT is
 * real - a receipt was actually submitted to the HC (seg_len)
 * or bytes were acked (sent) - and did NOT complete its full
 * frame cleanly (a terminal error, or fewer bytes than the
 * wire image) truncates the protocol stream - seal the
 * binding once.  A submitted receipt with ZERO acked bytes is
 * still published fact: the actual wire bytes are unknown
 * (confirm failure, I/O timeout, STALL/SHORT prefix, a dead
 * tail ZLP) and the peer may have consumed a prefix, so it
 * seals conservatively.  A fully ACKed clean frame never
 * seals; a job that provably never submitted a receipt is a
 * clean withdraw and never seals.
 * firsterror/completed/owner are never touched here. */
static void s4t_tx_done(struct i9100_sipc4_transport *t,
	unsigned i)
{
	t->tx[i].state=I9100_S4T_TX_DONE;
	if((t->tx[i].sent||t->tx[i].seg_len)&&
		(t->tx[i].error||t->tx[i].sent<t->tx[i].wire_len))
		s4t_seal(t,t->tx[i].error);
}

/* Feed `n` wire bytes into pipe `p`'s independent parser; each
 * completed frame is delivered under the broker qualification
 * lease - work_begin keeps the EN lock held until the queue
 * insert commits, and an invalidate only completes through
 * enum_invalidate inside that same lock domain, so the
 * delivery is provably before a COMPLETED invalidate.
 * Qualification is tried BEFORE a single byte is consumed: a
 * TRANSIENT lease BUSY returns 0 consumed - the exact input
 * retries under a later lease, a complete frame can never be
 * swallowed by temporary congestion, and the same bytes can
 * only ever be fed once.  A REAL refusal (dead binding /
 * stopped delivery / oversize frame) still consumes - the
 * generation is gone for good - and every such byte is counted
 * in rx[p].dropped, an audit in BYTE units, never frame
 * counts.  Returns bytes consumed; the caller stores the
 * unconsumed tail as pending residue. */
static unsigned rx_feed(struct i9100_sipc4_transport *t,
	unsigned p,const uint8_t *buf,unsigned n)
{
	struct i9100_sipc_frame f;
	unsigned pos=0,c,i,span;int rc,rc2,lease;
	if(t->valid&&t->rx[p].armed){
		rc2=i9100_usb_broker_work_begin(t->bk,t->dev_key,
			t->dev_gen);
		if(rc2==I9100_EHCI_BUSY)return 0;
		lease=rc2?1:0;
	}else	lease=1;
	while(pos<n&&t->rxq_len<I9100_S4T_MAX_RXMSG){
		c=0;
		rc=i9100_sipc4_feed(&t->rx[p].p,buf+pos,n-pos,&c,&f);
		pos+=c;
		/* Every consumed WIRE byte is held until its frame
		 * resolves - the parser staging (p.used) and the FMT
		 * reassembly bytes are the SAME wire input, never two
		 * countable quantities. */
		t->rx[p].held+=c;
		if(rc<0){t->rx[p].fault=1;
			if(!t->rx[p].error)t->rx[p].error=rc;
			s4t_wire_acc(&t->rx[p].dropped,
				&t->rx[p].audit_sat,
				I9100_S4T_SAT_DROPPED,t->rx[p].held);
			t->rx[p].held=0;
			break;}
		if(rc==1){
			/* A completed frame transfers its whole wire
			 * span - every record byte+terminator+padding
			 * since the last resolution - to delivered or
			 * dropped exactly once.  Payload length is never
			 * the accounting unit. */
			span=t->rx[p].held;t->rx[p].held=0;
			if(!lease&&f.length<=I9100_S4T_MSG_MAX){
				for(i=0;i<I9100_S4T_MAX_RXMSG;i++)
					if(!t->rxq[i].used)break;
				t->rxq[i].used=1;t->rxq[i].pipe=p;
				t->rxq[i].format=f.format;
				t->rxq[i].channel=f.channel;
				t->rxq[i].control=f.control;
				t->rxq[i].command=f.command;
				t->rxq[i].epoch=t->rx[p].tok_epoch;
				t->rxq[i].seq=rxq_next_seq(t);
				t->rxq[i].dev_key=t->dev_key;
				t->rxq[i].src=t->cred;
				t->rxq[i].length=f.length;
				memcpy(t->rxq[i].data,f.bytes,f.length);
				t->rxq_len++;
				s4t_wire_acc(&t->rx[p].delivered,
					&t->rx[p].audit_sat,
					I9100_S4T_SAT_DELIVERED,span);
			}else	s4t_wire_acc(&t->rx[p].dropped,
					&t->rx[p].audit_sat,
					I9100_S4T_SAT_DROPPED,span);
		}
		if(!c&&rc==0)break;
	}
	if(!lease)(void)i9100_usb_broker_work_end(t->bk);
	return pos;
}

int i9100_sipc4_transport_init(struct i9100_sipc4_transport *t,
	int enabled,struct i9100_usb_device_broker *bk,
	unsigned version,int aligned,uintptr_t consumer,
	const struct i9100_sipc4_transport_io *io)
{
	struct i9100_usb_broker_binding bs;
	unsigned p,seq;int rc,r2;
	if(!t||!bk||!io||!io->lock||!io->unlock)
		return I9100_ENUM_ARGUMENT;
	if(version!=40U&&version!=41U&&version!=42U)
		return I9100_ENUM_ARGUMENT;
	if(aligned!=0&&aligned!=1)return I9100_ENUM_ARGUMENT;
	/* consumer is the sole RX/result principal - zero can
	 * never reap, so an ownerless attach is refused. */
	if(!consumer)return I9100_ENUM_ARGUMENT;
	if(tvalid(t)&&t->initialized&&!t->closed)
		return I9100_ENUM_STATE;
	memset(t,0,sizeof(*t));
	t->self=(uintptr_t)t;t->bk=bk;t->io=*io;
	t->enabled=enabled==1;t->version=version;
	t->aligned=(unsigned)aligned;t->consumer=consumer;
	t->initialized=1;
	/* Disabled attach: diagnosable shell, full configured
	 * defaults, zero broker contact - default OFF stays OFF. */
	if(!t->enabled)return 0;
	/* Pin the REAL broker first - a held child blocks its
	 * close, so the binding fields we read next stay stable. */
	rc=i9100_usb_broker_child_hold(bk);
	if(rc){t->initialized=0;return rc;}
	t->child_pin=1;
	rc=s4t_issue(&seq);
	if(!rc){
		t->job_gen=seq;
		t->cred=(uintptr_t)(S4T_OWNER_MAGIC|seq);
		/* Capture the real EN-verified identity for this
		 * instance - every later admission re-qualifies
		 * through the broker work lease. */
		rc=i9100_usb_broker_binding(bk,&bs);
	}
	if(!rc&&bs.valid){t->dev_key=bs.dev_key;t->dev_gen=bs.dev_gen;}
	else	if(!rc)rc=I9100_ENUM_STATE;
	if(!rc){
		for(p=0;p<3U;p++){
			rc=i9100_sipc4_init(&t->rx[p].p,
				(enum i9100_sipc_format)(p+1),
				version,aligned);
			if(!rc)rc=i9100_sipc4_enable(&t->rx[p].p,1);
			if(rc)break;
			t->rx[p].armed=1;
		}
		t->valid=1;
		return 0;
	}
	/* A failed enabled attach still owns the child pin if the
	 * release is refused - the object stays for its owner. */
	r2=i9100_usb_broker_child_release(bk);
	if(r2){if(rc>0)rc=-999;return rc;}
	memset(t,0,sizeof(*t));
	return rc;
}

int i9100_sipc4_transport_send(struct i9100_sipc4_transport *t,
	uintptr_t owner,unsigned pipe,unsigned channel,
	unsigned control,const uint8_t *payload,unsigned length,
	uint64_t *job)
{
	unsigned i,used;int rc;
	if(!tvalid(t)||!job)return I9100_ENUM_ARGUMENT;
	*job=0;
	if(!owner)return I9100_ENUM_ARGUMENT;
	rc=t->io.lock(t->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(pipe>=3U||!payload||!length){
		t->io.unlock(t->io.cookie);return I9100_ENUM_ARGUMENT;}
	if(!t->initialized||t->closed||t->closing||!t->enabled||
		!t->valid){
		t->io.unlock(t->io.cookie);return I9100_ENUM_STATE;}
	/* Sealed protocol session: the epoch's admission gate was
	 * dropped - either this transport's own quarantine or the
	 * shared EN-session atomic seal (a foreign instance on
	 * the same epoch that truncated its stream).  No new job,
	 * no new wire, explicit terminal reason. */
	if(t->quarantine||i9100_usb_broker_protocol_sealed(t->bk)){
		t->io.unlock(t->io.cookie);
		return I9100_S4T_SEALED;}
	if(pipe==2U){t->io.unlock(t->io.cookie);
		return I9100_ENUM_STATE;}   /* RFS is receive-only */
	if(t->tx_issue>=S4T_ISSUE_BOUND){
		/* Issuance bound exhausted: permanent refusal - an
		 * id NEVER wraps or aliases an older generation. */
		t->io.unlock(t->io.cookie);return I9100_EHCI_BUSY;}
	for(i=0;i<I9100_S4T_MAX_TX;i++)
		if(t->tx[i].state==I9100_S4T_TX_FREE)break;
	if(i==I9100_S4T_MAX_TX){t->io.unlock(t->io.cookie);
		return I9100_EHCI_BUSY;}
	/* The queue commit is serialized against parent detach:
	 * the qualification lease keeps the EN lock held until the
	 * job record is journalized - a completed invalidate can
	 * never be followed by a granted lease, so this enqueue
	 * provably lands pre-invalidate or is refused. */
	rc=i9100_usb_broker_work_begin(t->bk,t->dev_key,t->dev_gen);
	if(rc){t->io.unlock(t->io.cookie);return rc;}
	rc=i9100_sipc4_encode((enum i9100_sipc_format)(pipe+1),
		channel,control,payload,length,(int)t->aligned,
		t->tx[i].wire,sizeof(t->tx[i].wire),&used);
	if(!rc){
		t->tx[i].state=I9100_S4T_TX_QUEUED;
		t->tx[i].id=((uint64_t)t->job_gen<<32)|
			(uint32_t)++t->tx_issue;
		t->tx[i].owner=owner;t->tx[i].pipe=pipe;
		t->tx[i].channel=channel;t->tx[i].control=control;
		t->tx[i].wire_len=used;t->tx[i].sent=0;
		t->tx[i].tok=0;t->tx[i].seg_len=0;
		t->tx[i].error=0;
		*job=t->tx[i].id;
	}
	(void)i9100_usb_broker_work_end(t->bk);
	t->io.unlock(t->io.cookie);
	return rc;
}

int i9100_sipc4_transport_tx_cancel(struct i9100_sipc4_transport *t,
	uint64_t job,uintptr_t owner)
{
	int i,rc;
	if(!tvalid(t))return I9100_ENUM_ARGUMENT;
	rc=t->io.lock(t->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!t->initialized||t->closed||!t->enabled){
		t->io.unlock(t->io.cookie);return I9100_ENUM_STATE;}
	i=tx_find(t,job);
	if(i<0||t->tx[i].owner!=owner){
		t->io.unlock(t->io.cookie);return I9100_EHCI_OWNER;}
	if(t->tx[i].state==I9100_S4T_TX_QUEUED){
		if(t->tx[i].sent){
			/* Real wire bytes already published: the job
			 * can never vanish silently - it terminates
			 * with its partial result for the same owner. */
			if(!t->tx[i].error)
				t->tx[i].error=I9100_EHCI_CANCELLED;
			s4t_tx_done(t,(unsigned)i);
			t->io.unlock(t->io.cookie);
			return I9100_ENUM_STATE;
		}
		/* Never-published, receipt-free job: withdraw. */
		memset(&t->tx[i],0,sizeof(t->tx[i]));
		t->io.unlock(t->io.cookie);
		return 0;
	}
	if(t->tx[i].state==I9100_S4T_TX_CLEAN){
		/* Discharge the EXACT held reservation first; a
		 * refusal keeps job+tok for a later retry.  Once the
		 * receipt debt is gone the publishing fact decides:
		 * wire bytes already went out -> the job terminates
		 * with its partial completed count and first error
		 * for the same owner; a never-published cleanup job
		 * withdraws in place. */
		rc=i9100_usb_broker_cancel(t->bk,t->tx[i].tok);
		if(rc&&rc!=I9100_EHCI_OWNER){
			t->io.unlock(t->io.cookie);return rc;}
		t->tx[i].tok=0;
		if(t->tx[i].sent){
			if(!t->tx[i].error)
				t->tx[i].error=I9100_EHCI_CANCELLED;
			s4t_tx_done(t,(unsigned)i);
			t->io.unlock(t->io.cookie);
			return I9100_ENUM_STATE;
		}
		memset(&t->tx[i],0,sizeof(t->tx[i]));
		t->io.unlock(t->io.cookie);
		return 0;
	}
	t->io.unlock(t->io.cookie);
	return I9100_ENUM_STATE;   /* LIVE or DONE */
}

int i9100_sipc4_transport_tx_collect(struct i9100_sipc4_transport *t,
	uint64_t job,uintptr_t owner,struct i9100_s4t_tx_result *out)
{
	int i,rc;
	if(!tvalid(t)||!out)return I9100_ENUM_ARGUMENT;
	memset(out,0,sizeof(*out));
	rc=t->io.lock(t->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!t->initialized||t->closed||!t->enabled){
		t->io.unlock(t->io.cookie);return I9100_ENUM_STATE;}
	i=tx_find(t,job);
	if(i<0||t->tx[i].owner!=owner){
		t->io.unlock(t->io.cookie);return I9100_EHCI_OWNER;}
	if(t->tx[i].state!=I9100_S4T_TX_DONE){
		t->io.unlock(t->io.cookie);return I9100_EHCI_BUSY;}
	out->pipe=t->tx[i].pipe;out->channel=t->tx[i].channel;
	out->control=t->tx[i].control;
	out->wire_len=t->tx[i].wire_len;
	out->completed=t->tx[i].sent;
	out->epoch=t->tx[i].epoch;
	out->dev_key=t->dev_key;
	out->owner=t->tx[i].owner;
	out->error=t->tx[i].error;
	memset(&t->tx[i],0,sizeof(t->tx[i]));
	t->io.unlock(t->io.cookie);
	return 0;
}

/* One bounded unit: reap the first LIVE receipt that finished,
 * or discharge one CLEAN reservation's held token.  Returns 1
 * on a real state change; a NAK-ed collect or refused cancel
 * is attempted-but-unchanged work and returns 0, so the pump
 * moves on to other pipes instead of blocking on this slot. */
static int step_settle_tx(struct i9100_sipc4_transport *t)
{
	unsigned i,got;int rc;
	for(i=0;i<I9100_S4T_MAX_TX;i++){
		struct i9100_usb_broker_result br;
		int done;
		if(t->tx[i].state==I9100_S4T_TX_CLEAN&&
			t->tx[i].tok){
			rc=i9100_usb_broker_cancel(t->bk,t->tx[i].tok);
			if(rc&&rc!=I9100_EHCI_OWNER)return 0;
			t->tx[i].tok=0;
			s4t_tx_done(t,i);
			return 1;
		}
		if(t->tx[i].state!=I9100_S4T_TX_LIVE||
			!t->tx[i].tok)continue;
		rc=i9100_usb_broker_collect(t->bk,t->tx[i].tok,&br,
			0,0,0);
		if(rc){
			if(!t->valid||t->closing){
				rc=i9100_usb_broker_cancel(t->bk,
					t->tx[i].tok);
				return !rc||rc==I9100_EHCI_OWNER?1:0;
			}
			return 0;
		}
		t->tx[i].tok=0;t->tx_live--;
		got=br.xfer.residual<=t->tx[i].seg_len?
			t->tx[i].seg_len-br.xfer.residual:0;
		t->tx[i].sent+=got;
		t->tx[i].epoch=br.epoch;
		done=br.xfer.state==I9100_EHCI_X_DONE;
		if(done&&got==t->tx[i].seg_len){
			if(t->tx[i].sent>=t->tx[i].wire_len)
				s4t_tx_done(t,i);
			else if(!t->valid||t->closing){
				if(!t->tx[i].error)
					t->tx[i].error=I9100_ENUM_STATE;
				s4t_tx_done(t,i);
			}else	t->tx[i].state=I9100_S4T_TX_QUEUED;
		}else{
			if(!t->tx[i].error)
				t->tx[i].error=br.xfer.state==
					I9100_EHCI_X_STALL?
					I9100_EHCI_STALL:
					br.xfer.state==
					I9100_EHCI_X_CANCELLED?
					I9100_EHCI_CANCELLED:
					I9100_EHCI_IO;
			s4t_tx_done(t,i);
		}
		return 1;
	}
	return 0;
}

/* One bounded unit: discharge the protocol seal's teardown
 * debt.  The admission gate itself is already published
 * (the EN-session atomic word needed no lock); this retries
 * the REAL ordered teardown - broker valid flip + EN binding
 * invalidate + HC endpoint quiesce - until it truly
 * completes.  ONLY rc==0 proves the whole parent invalidate
 * discharged: a refused first lock, deep BUSY or any
 * unknown/nonzero outcome keeps the debt open.  Counts as
 * progress only when the debt actually clears. */
static int step_seal(struct i9100_sipc4_transport *t)
{
	int rc;
	if(!t->seal_pending)return 0;
	rc=i9100_usb_broker_invalidate(t->bk);
	if(!rc){t->seal_pending=0;return 1;}
	return 0;
}

/* One bounded unit: reap one armed RX receipt (round-robin
 * cursor), feeding its real bytes into that pipe's parser, or
 * discharge one held (never-submitted) reservation. */
static int step_settle_rx(struct i9100_sipc4_transport *t)
{
	unsigned k,p;int rc;
	for(k=0;k<3U;k++){
		struct i9100_usb_broker_result br;
		unsigned n=0;
		p=(t->rx_settle+k)%3U;
		if(!t->rx[p].tok)continue;
		t->rx_settle=(p+1U)%3U;
		if(!t->rx[p].submitted){
			rc=i9100_usb_broker_cancel(t->bk,t->rx[p].tok);
			if(rc&&rc!=I9100_EHCI_OWNER)return 0;
			t->rx[p].tok=0;
			return 1;
		}
		rc=i9100_usb_broker_collect(t->bk,t->rx[p].tok,&br,
			t->rx[p].staging,sizeof(t->rx[p].staging),&n);
		if(rc){
			if(!t->valid||t->closing||t->rx[p].fault){
				rc=i9100_usb_broker_cancel(t->bk,
					t->rx[p].tok);
				return !rc||rc==I9100_EHCI_OWNER?1:0;
			}
			return 0;
		}
		t->rx[p].tok=0;t->rx[p].submitted=0;
		/* Any non-clean terminal state still records its
		 * first fault BEFORE the bytes are fed - STALL/IO/
		 * timeout keep their error and real HC state+epoch;
		 * CANCELLED stays a clean discharge.  Whatever the
		 * state, a real received PREFIX is never discarded:
		 * n>0 bytes go through the same bounded feed path,
		 * where complete frames deliver, residue stays
		 * byte-accounted in the parser/pending, and only
		 * undeliverable output counts in dropped. */
		if(br.xfer.state!=I9100_EHCI_X_DONE&&
			br.xfer.state!=I9100_EHCI_X_SHORT&&
			br.xfer.state!=I9100_EHCI_X_CANCELLED){
			t->rx[p].fault=1;
			if(!t->rx[p].error)
				t->rx[p].error=br.xfer.state==
					I9100_EHCI_X_STALL?
					I9100_EHCI_STALL:I9100_EHCI_IO;
			if(!t->rx[p].err_state){
				t->rx[p].err_state=br.xfer.state;
				t->rx[p].err_epoch=br.epoch;
			}
		}
		if(n){
			unsigned u;
			u=rx_feed(t,p,t->rx[p].staging,n);
			if(u<n){
				memcpy(t->rx[p].pending,
					t->rx[p].staging+u,n-u);
				t->rx[p].pending_len+=n-u;
			}
		}
		return 1;
	}
	return 0;
}

/* One bounded unit: publish the next segment of the oldest
 * queued job.  A receipt is accounted the instant reserve
 * succeeds; a refused payload/submit keeps the EXACT token and
 * latches the first error - CLEAN holds the reservation for
 * settle-side retry, DONE waits for owner collect; neither
 * silently re-reserves nor re-publishes. */
static int step_publish_tx(struct i9100_sipc4_transport *t)
{
	unsigned i,j,seg,zlp,cap,best;uint64_t tok=0;uint8_t *dst;
	int rc,rc2,held;
	if(t->tx_live||!t->valid||t->closing||t->quarantine)return 0;
	/* Per-pipe frame continuity + accepted order: a job that
	 * already put wire bytes out (sent>0 or a published
	 * seg_len) owns its OUT pipe until terminal - a newer job
	 * must never insert its frame between that prefix and the
	 * tail.  Unstarted jobs publish strictly in accepted order
	 * (lowest issued job id), never in array slot order - a
	 * freed lower slot must not let a later frame cut in. */
	best=I9100_S4T_MAX_TX;
	for(i=0;i<I9100_S4T_MAX_TX;i++){
		if(t->tx[i].state!=I9100_S4T_TX_QUEUED)continue;
		held=0;
		for(j=0;j<I9100_S4T_MAX_TX;j++){
			if(j==i)continue;
			if(t->tx[j].state==I9100_S4T_TX_FREE||
				t->tx[j].state==I9100_S4T_TX_DONE)continue;
			if(t->tx[j].pipe!=t->tx[i].pipe)continue;
			if(t->tx[j].sent||t->tx[j].seg_len){held=1;break;}
		}
		if(held)continue;
		if(best==I9100_S4T_MAX_TX||t->tx[i].id<t->tx[best].id)
			best=i;
	}
	if(best==I9100_S4T_MAX_TX)return 0;
	i=best;
	seg=t->tx[i].wire_len-t->tx[i].sent;
	zlp=0;
	if(seg>I9100_S4T_SEG_MAX)seg=I9100_S4T_SEG_MAX;
	if(seg==t->tx[i].wire_len-t->tx[i].sent&&
		seg%S4T_MPS==0)zlp=1;
	rc=i9100_usb_broker_reserve(t->bk,t->cred,&tok);
	if(rc==I9100_EHCI_BUSY){
		/* Shared-HC software backpressure: other owners can
		 * legally occupy every request slot.  The job stays
		 * QUEUED - no first error, no receipt, no wire -
		 * and this is NO progress, so the pump moves on.
		 * Bounded: the admission count has an explicit
		 * ceiling that turns permanent starvation into a
		 * terminal first error - never unbounded waiting. */
		if(++t->tx[i].bp>=I9100_S4T_BP_LIMIT){
			if(!t->tx[i].error)t->tx[i].error=rc;
			s4t_tx_done(t,i);
			return 1;
		}
		return 0;
	}
	if(rc){
		/* A real refusal (dead binding/STATE/argument) is
		 * terminal at once: first error, no debt, no
		 * implicit retry. */
		if(!t->tx[i].error)t->tx[i].error=rc;
		s4t_tx_done(t,i);
		return 1;
	}
	t->tx[i].bp=0;
	t->tx[i].tok=tok;
	dst=i9100_usb_broker_payload(t->bk,tok,&cap);
	if(!dst||cap<seg)rc=I9100_EHCI_IO;
	else{
		memcpy(dst,t->tx[i].wire+t->tx[i].sent,seg);
		rc=i9100_usb_broker_submit(t->bk,tok,t->tx[i].pipe,
			I9100_UDB_OUT,seg,zlp?I9100_UDB_ZLP:0,
			S4T_TIMEOUT_US);
	}
	if(rc){
		if(!t->tx[i].error)t->tx[i].error=rc;
		rc2=i9100_usb_broker_cancel(t->bk,tok);
		if(!rc2||rc2==I9100_EHCI_OWNER){t->tx[i].tok=0;
			s4t_tx_done(t,i);}
		else	t->tx[i].state=I9100_S4T_TX_CLEAN;
		return 1;
	}
	t->tx[i].seg_len=seg;t->tx[i].epoch=t->bk->dev_gen;
	t->tx[i].state=I9100_S4T_TX_LIVE;t->tx_live++;
	return 1;
}

/* One bounded unit: drain one pipe's retained parser residue -
 * bytes are re-fed straight from the per-pipe buffer (no IRQ
 * stack staging). */
static int step_drain_rx(struct i9100_sipc4_transport *t)
{
	unsigned p,u,n;
	for(p=0;p<3U;p++){
		if(!t->rx[p].pending_len)continue;
		if(t->rxq_len>=I9100_S4T_MAX_RXMSG)return 0;
		n=t->rx[p].pending_len;
		u=rx_feed(t,p,t->rx[p].pending,n);
		if(u<n)memmove(t->rx[p].pending,t->rx[p].pending+u,
			n-u);
		t->rx[p].pending_len=n-u;
		/* A transient qualification BUSY consumed nothing -
		 * it is no progress AND it must not starve another
		 * pipe's retained residue. */
		if(u)return 1;
	}
	return 0;
}

/* One bounded unit: arm one IN receipt, pipes tried
 * round-robin so a busy/faulted pipe never starves the others.
 * The token is tracked the instant reserve succeeds; a refused
 * submit faults the pipe - it NEVER implicitly re-arms - and
 * the held reservation is exact-cancelled or kept for settle. */
static int step_arm_rx(struct i9100_sipc4_transport *t)
{
	unsigned k,p;uint64_t tok=0;int rc,rc2;
	if(!t->valid||t->closing)return 0;
	if(t->rxq_len>=I9100_S4T_MAX_RXMSG)return 0;
	for(k=0;k<3U;k++){
		p=(t->rx_rotate+k)%3U;
		if(t->rx[p].tok||t->rx[p].fault||
			t->rx[p].pending_len)continue;
		rc=i9100_usb_broker_reserve(t->bk,t->cred,&tok);
		if(rc==I9100_EHCI_BUSY){
			/* Software backpressure on a shared HC: keep
			 * the pipe un-armed, unfaulted and retryable;
			 * the explicit bound terminalizes permanent
			 * starvation instead of spinning forever. */
			if(++t->rx[p].bp>=I9100_S4T_BP_LIMIT){
				t->rx[p].fault=1;
				if(!t->rx[p].error)t->rx[p].error=rc;
				return 1;
			}
			return 0;
		}
		if(rc){
			if(!t->rx[p].error)t->rx[p].error=rc;
			t->rx[p].fault=1;
			return 1;
		}
		t->rx[p].bp=0;
		t->rx[p].tok=tok;
		rc=i9100_usb_broker_submit(t->bk,tok,p,I9100_UDB_IN,
			I9100_S4T_RX_CHUNK,0,S4T_TIMEOUT_US);
		if(rc){
			if(!t->rx[p].error)t->rx[p].error=rc;
			t->rx[p].fault=1;
			rc2=i9100_usb_broker_cancel(t->bk,tok);
			if(!rc2||rc2==I9100_EHCI_OWNER)t->rx[p].tok=0;
			return 1;
		}
		t->rx[p].submitted=1;t->rx[p].tok_epoch=t->bk->dev_gen;
		t->rx_rotate=(p+1U)%3U;
		return 1;
	}
	return 0;
}

int i9100_sipc4_transport_pump(struct i9100_sipc4_transport *t,
	unsigned budget)
{
	unsigned done=0;int rc,progress;
	if(!tvalid(t))return I9100_ENUM_ARGUMENT;
	rc=t->io.lock(t->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!t->initialized||t->closed){t->io.unlock(t->io.cookie);
		return I9100_ENUM_STATE;}
	/* Disabled attach is a diagnosable shell: pump must not
	 * acquire parent locks or inspect parent state. */
	if(!t->enabled){t->io.unlock(t->io.cookie);
		return I9100_ENUM_STATE;}
	if(!budget){t->io.unlock(t->io.cookie);return 0;}
	(void)i9100_usb_broker_poll(t->bk);
	/* Round-robin over ALL steps every round; a step counts
	 * one budget unit only on a real state change, so a
	 * NAK-ed direction can't starve the others and nothing
	 * loops unbounded inside one pump call. */
	while(done<budget){
		progress=0;
		if(step_seal(t)){progress=1;done++;
			if(done>=budget)break;}
		if(step_settle_tx(t)){progress=1;done++;
			if(done>=budget)break;}
		if(step_settle_rx(t)){progress=1;done++;
			if(done>=budget)break;}
		if(step_publish_tx(t)){progress=1;done++;
			if(done>=budget)break;}
		if(step_drain_rx(t)){progress=1;done++;
			if(done>=budget)break;}
		if(step_arm_rx(t)){progress=1;done++;}
		if(!progress)break;
	}
	t->io.unlock(t->io.cookie);
	return (int)done;
}

int i9100_sipc4_transport_recv(struct i9100_sipc4_transport *t,
	uintptr_t consumer,unsigned pipe,
	struct i9100_s4t_message *meta,uint8_t *dst,unsigned cap,
	unsigned *n)
{
	unsigned i;int rc,best=-1;
	if(n)*n=0;
	if(!tvalid(t)||!consumer)return I9100_ENUM_ARGUMENT;
	if(pipe>=3U)return I9100_ENUM_ARGUMENT;
	rc=t->io.lock(t->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!t->initialized||t->closed||!t->enabled){
		t->io.unlock(t->io.cookie);return I9100_ENUM_STATE;}
	if(consumer!=t->consumer){
		t->io.unlock(t->io.cookie);return I9100_EHCI_OWNER;}
	/* Oldest delivered message for this pipe: delivery order
	 * is the per-entry serial, holes from out-of-order reaps
	 * never swallow a different pipe's message or fake a
	 * full queue. */
	for(i=0;i<I9100_S4T_MAX_RXMSG;i++)
		if(t->rxq[i].used&&t->rxq[i].pipe==pipe&&
			(best<0||t->rxq[i].seq<t->rxq[best].seq))
			best=(int)i;
	if(best<0){t->io.unlock(t->io.cookie);
		return I9100_EHCI_BUSY;}
	i=(unsigned)best;
	if(!dst||cap<t->rxq[i].length){t->io.unlock(t->io.cookie);
		return I9100_SIPC_OVERFLOW;}
	if(meta){
		meta->pipe=t->rxq[i].pipe;
		meta->format=t->rxq[i].format;
		meta->channel=t->rxq[i].channel;
		meta->control=t->rxq[i].control;
		meta->command=t->rxq[i].command;
		meta->epoch=t->rxq[i].epoch;
		meta->dev_key=t->rxq[i].dev_key;
		meta->src=t->rxq[i].src;
		meta->length=t->rxq[i].length;
	}
	memcpy(dst,t->rxq[i].data,t->rxq[i].length);
	if(n)*n=t->rxq[i].length;
	t->rxq[i].used=0;t->rxq_len--;
	t->io.unlock(t->io.cookie);
	return 0;
}

int i9100_sipc4_transport_invalidate(struct i9100_sipc4_transport *t)
{
	unsigned i;int rc;
	if(!tvalid(t))return I9100_ENUM_ARGUMENT;
	rc=t->io.lock(t->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!t->initialized||t->closed){t->io.unlock(t->io.cookie);
		return I9100_ENUM_STATE;}
	if(!t->enabled||!t->valid){t->io.unlock(t->io.cookie);
		return 0;}
	/* Ordered one-way gate: new sends and new parser
	 * deliveries stop NOW - the broker work lease refuses
	 * qualification under the same identity.  Live receipts
	 * still settle (the device may complete them), queued
	 * never-published jobs terminate for their owners, and
	 * delivered messages stay collectable with their real
	 * generation.  Parser residue can never complete a frame
	 * once delivery stopped - it is released and counted. */
	t->valid=0;
	for(i=0;i<3U;i++){
		t->rx[i].armed=0;
		if(t->rx[i].pending_len){
			s4t_wire_acc(&t->rx[i].dropped,
				&t->rx[i].audit_sat,
				I9100_S4T_SAT_DROPPED,
				t->rx[i].pending_len);
			t->rx[i].pending_len=0;
		}
		/* Staged-but-undelivered wire bytes release once -
		 * `held` already IS the exact wire residue (parser
		 * used + FMT reassembly are the same bytes, never
		 * two quantities). */
		s4t_wire_acc(&t->rx[i].dropped,&t->rx[i].audit_sat,
			I9100_S4T_SAT_DROPPED,t->rx[i].held);
		t->rx[i].held=0;
		t->rx[i].p.used=0;t->rx[i].p.fragment_bytes=0;
		t->rx[i].p.fragment_active=0;
	}
	for(i=0;i<I9100_S4T_MAX_TX;i++)
		if(t->tx[i].state==I9100_S4T_TX_QUEUED){
			if(!t->tx[i].error)
				t->tx[i].error=I9100_ENUM_STATE;
			s4t_tx_done(t,i);
		}
	t->io.unlock(t->io.cookie);
	return 0;
}

int i9100_sipc4_transport_close(struct i9100_sipc4_transport *t)
{
	unsigned i;int rc,r2;
	if(!t)return I9100_ENUM_ARGUMENT;
	/* Unattached or already-released object: close is
	 * idempotent success - there is nothing to unwind. */
	if(!tvalid(t))return 0;
	rc=t->io.lock(t->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!t->initialized||t->closed){t->io.unlock(t->io.cookie);
		return 0;}
	/* A disabled attach holds no broker pin and no parser -
	 * it closes trivially. */
	if(!t->enabled){t->closed=1;t->io.unlock(t->io.cookie);
		return 0;}
	if(!t->closing){
		t->closing=1;t->valid=0;
		for(i=0;i<3U;i++){
			t->rx[i].armed=0;
			if(t->rx[i].pending_len){
				s4t_wire_acc(&t->rx[i].dropped,
					&t->rx[i].audit_sat,
					I9100_S4T_SAT_DROPPED,
					t->rx[i].pending_len);
				t->rx[i].pending_len=0;
			}
			s4t_wire_acc(&t->rx[i].dropped,
				&t->rx[i].audit_sat,
				I9100_S4T_SAT_DROPPED,t->rx[i].held);
			t->rx[i].held=0;
			t->rx[i].p.used=0;
			t->rx[i].p.fragment_bytes=0;
			t->rx[i].p.fragment_active=0;
		}
		/* Queued-never-published jobs terminate for their
		 * owners - refusing to admit while counting them as
		 * debt would deadlock close. */
		for(i=0;i<I9100_S4T_MAX_TX;i++)
			if(t->tx[i].state==I9100_S4T_TX_QUEUED){
				if(!t->tx[i].error)
					t->tx[i].error=I9100_ENUM_STATE;
				s4t_tx_done(t,i);
			}
	}
	/* The seal's teardown debt is explicit close debt too:
	 * retry the real ordered invalidate until the deeper
	 * quiesce TRULY completes - a refused lock, deep BUSY or
	 * any nonzero outcome keeps everything for a same-owner
	 * retry. */
	if(t->seal_pending){
		rc=i9100_usb_broker_invalidate(t->bk);
		if(!rc)t->seal_pending=0;
	}
	if(t->seal_pending){t->io.unlock(t->io.cookie);
		return I9100_EHCI_BUSY;}
	/* Every real debt is explicit: job slots (live, cleanup
	 * or un-collected terminal), held/armed receipts, and
	 * delivered-but-uncollected queue messages - the
	 * registered consumer drains them through recv. */
	for(i=0;i<I9100_S4T_MAX_TX;i++)
		if(t->tx[i].state){t->io.unlock(t->io.cookie);
			return I9100_EHCI_BUSY;}
	for(i=0;i<3U;i++)
		if(t->rx[i].tok){t->io.unlock(t->io.cookie);
			return I9100_EHCI_BUSY;}
	if(t->rxq_len){t->io.unlock(t->io.cookie);
		return I9100_EHCI_BUSY;}
	/* Fully clean: the paired broker child pin leaves with
	 * the same pairing discipline the EN children use. */
	if(t->child_pin){
		r2=i9100_usb_broker_child_release(t->bk);
		if(r2){t->io.unlock(t->io.cookie);return r2;}
		t->child_pin=0;
	}
	t->enabled=0;t->closed=1;
	t->io.unlock(t->io.cookie);
	return 0;
}
