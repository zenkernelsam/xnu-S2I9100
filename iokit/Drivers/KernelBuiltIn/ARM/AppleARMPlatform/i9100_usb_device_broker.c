/* SPDX-License-Identifier: BSD-2-Clause */
/* Default-OFF USB device broker over the real enumeration cache
 * and the generic EHCI bulk engine.  Device identity is never
 * caller-supplied: every credential carries the EN-verified
 * (dev_key, device_epoch) pair, and every new-work call re-reads
 * the live binding before touching the controller.  Failure at
 * any stage rolls back exactly - an EN child hold, an endpoint
 * registration and a receipt are never silently dropped. */
#include "i9100_usb_device_broker.h"
#include <string.h>

/* Broker principal stamp: 'B' tag + 24-bit serial.  Issued
 * atomically (concurrent opens cannot collide); bounded -
 * exhaustion refuses instead of wrapping into an aliased
 * credential. */
#define UDB_OWNER_MAGIC 0x42000000U /* "B" tag, low24 = serial */
#define UDB_OWNER_BOUND 0xffffffU
static unsigned bk_seq;
/* Saturated bounded issuer (same rule as the HC's
 * next_incarnation): a CAS claims the next serial only while it
 * still fits the bound - past it the counter never advances, so
 * an old owner can never be re-issued and repeated inits keep
 * refusing without touching identity or resources. */
static int bk_issue(unsigned *out)
{
	unsigned old;
	for(;;){
		old=bk_seq;
		if(old>=UDB_OWNER_BOUND)return I9100_EHCI_BUSY;
		if(__sync_bool_compare_and_swap(&bk_seq,old,old+1)){
			*out=old+1;return 0;}
	}
}

static int bvalid(struct i9100_usb_device_broker *b)
{return b&&b->self==(uintptr_t)b;}

/* Request qualification: only a receipt THIS broker issued and
 * still journals is ours - a valid parent-HC token, a stale
 * entry from a dead instance or a foreign reservation is
 * I9100_EHCI_OWNER and never touches the HC path. */
static int journal_find(struct i9100_usb_device_broker *b,
	uint64_t tok)
{
	unsigned i;
	/* A zero token is never ours: empty slots also read tok==0,
	 * so matching it would counterfeit a receipt we never issued. */
	if(!tok)return -1;
	for(i=0;i<I9100_UDB_MAX_REQ;i++)
		if(b->req[i].tok==tok)return (int)i;
	return -1;
}
static void journal_clear(struct i9100_usb_device_broker *b,int i)
{b->req[i].tok=0;b->req[i].owner=0;b->req[i].pipe=0xff;
 b->req[i].dir=0;b->req[i].epoch=0;b->req[i].submitted=0;}
/* Work lease wrapper: begin() serializes the live-binding check
 * AND the following real HC publish against any invalidate - it
 * returns with the EN lock still held; end() finishes the hold
 * with EN's unconditional unlock, which cannot be refused or
 * lost.  Called ONLY with b->io.lock held, so every path is
 * broker-lock -> en-lock -> ehci-lock, never reversed. */
static int work_begin(struct i9100_usb_device_broker *b)
{return i9100_usb_enum_work_begin(b->en,b->dev_key,b->dev_gen);}
static void work_end(struct i9100_usb_device_broker *b)
{(void)i9100_usb_enum_work_end(b->en);}
/* New-work gate shared by reserve/payload/submit/clear-halt.
 * The EN-session protocol seal is checked inside THIS broker
 * lock domain (its read is a plain atomic word) AND again
 * authoritatively inside the EN lease by work_begin - a seal
 * published without any lock can never be missed by either. */
static int new_work_gate(struct i9100_usb_device_broker *b)
{
	if(!b->initialized||b->closed||b->closing||!b->enabled||
		!b->valid||i9100_usb_enum_protocol_sealed(b->en))
		return I9100_ENUM_STATE;
	return work_begin(b);
}

int i9100_usb_broker_init(struct i9100_usb_device_broker *b,
	int enabled,struct i9100_usb_enum *en,
	const struct i9100_usb_broker_io *io)
{
	struct i9100_usb_enum_binding s;
	unsigned p,d;int rc,first=0;
	if(!b||!en||!io||!io->lock||!io->unlock||!io->now_ns||
		!io->delay_us)return I9100_ENUM_ARGUMENT;
	if(bvalid(b)&&b->initialized)return I9100_ENUM_STATE;
	memset(b,0,sizeof(*b));
	b->self=(uintptr_t)b;b->en=en;b->ehci=en->ehci;b->io=*io;
	b->enabled=enabled==1;
	/* A disabled attach takes no principal: the bounded owner
	 * space is only burned by a broker that may actually bind. */
	if(b->enabled){
		unsigned seq;
		rc=bk_issue(&seq);
		if(rc)return rc; /* saturated - never re-issues an
		                  * old owner */
		b->owner=(uintptr_t)(UDB_OWNER_MAGIC|seq);
	}
	b->initialized=1;
	if(!b->enabled)return 0;
	/* Pin the REAL EN first: its own child hold is independent
	 * of the EHCI consumer lease - while it lives, EN cannot be
	 * closed or re-enumerated underneath this binding. */
	rc=i9100_usb_enum_child_hold(en);
	if(rc){b->initialized=0;return rc;}
	b->child_hold=1;
	/* Read the actual configured cache - the only source of
	 * device identity this broker will ever trust. */
	rc=i9100_usb_enum_binding(en,&s);
	if(rc)goto fail_hold;
	if(!s.valid){rc=I9100_ENUM_STATE;goto fail_hold;}
	if(!s.address||s.address>127U){rc=I9100_ENUM_STATE;
		goto fail_hold;}
	b->dev_key=s.dev_key;b->dev_gen=s.dev_gen;
	b->address=s.address;b->prof=s.xmm;
	/* Construction is itself a qualification transaction: the
	 * work lease serializes endpoint registration against an
	 * invalidate landing between the binding snapshot and the
	 * last ep_open publish. */
	rc=i9100_usb_enum_work_begin(en,b->dev_key,b->dev_gen);
	if(rc)goto fail_hold;
	/* Register the six real pipes under the EN-verified
	 * (dev_key,epoch) identity.  A malformed cache (missing or
	 * duplicate endpoints) refuses through ep_open's own gates;
	 * any failure rolls back exactly what was opened. */
	for(p=0;p<I9100_UDB_NPIPES;p++){
		unsigned ie=b->prof.pipes[p].in_endpoint&0x7fU;
		unsigned oe=b->prof.pipes[p].out_endpoint&0x7fU;
		unsigned mps=b->prof.pipes[p].max_packet;
		for(d=0;d<2;d++){
			unsigned epn=d?ie:oe;
			rc=i9100_ehci_ep_open(b->ehci,b->dev_key,
				b->dev_gen,b->address,epn,d,mps,b->owner,
				&b->ep[p][d]);
			if(rc){
				first=rc;goto fail_eps;
			}
			b->ep_reg[p][d]=1;b->bound++;
		}
	}
	(void)i9100_usb_enum_work_end(en);
	b->valid=1;
	return 0;
fail_eps:
	/* exact rollback: every registration this object made is
	 * closed with its own credential.  A rollback failure keeps
	 * the object initialized with its remaining debt - the same
	 * owner finishes through i9100_usb_broker_close(). */
	for(p=0;p<I9100_UDB_NPIPES;p++)for(d=0;d<2;d++)
		if(b->ep_reg[p][d]){
			int c=i9100_ehci_ep_close(b->ehci,b->ep[p][d],
				b->owner);
			if(!c||c==I9100_EHCI_OWNER||
				c==I9100_EHCI_ARGUMENT){
				b->ep_reg[p][d]=0;b->ep[p][d]=0;
				b->bound--;}
		}
	(void)i9100_usb_enum_work_end(en);
	if(b->bound)return first;
fail_hold:
	b->child_hold=0;
	if(i9100_usb_enum_child_release(en)){b->child_hold=1;
		return first?first:rc;}
	b->initialized=0;
	return first?first:rc;
}

int i9100_usb_broker_reserve(struct i9100_usb_device_broker *b,
	uintptr_t owner,uint64_t *token)
{
	uint64_t tok;int rc,i;
	if(!token)return I9100_ENUM_ARGUMENT;
	*token=0;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	/* Journal admission BEFORE the parent reservation: the
	 * bounded journal is the only authority over which receipts
	 * are ours - if no slot is free we refuse here so no HC
	 * token is ever taken without a record. */
	for(i=0;i<(int)I9100_UDB_MAX_REQ;i++)
		if(!b->req[i].tok)break;
	if(i==(int)I9100_UDB_MAX_REQ){
		b->io.unlock(b->io.cookie);return I9100_EHCI_BUSY;}
	rc=new_work_gate(b);
	if(rc){b->io.unlock(b->io.cookie);return rc;}
	rc=i9100_ehci_reserve(b->ehci,&tok);
	if(rc<0){work_end(b);b->io.unlock(b->io.cookie);return rc;}
	b->req[i].tok=tok;b->req[i].owner=owner;
	b->req[i].pipe=0xff;b->req[i].dir=0;b->req[i].epoch=0;
	b->req[i].submitted=0;
	work_end(b);
	*token=tok;b->io.unlock(b->io.cookie);
	return 0;
}

uint8_t *i9100_usb_broker_payload(struct i9100_usb_device_broker *b,
	uint64_t token,unsigned *cap)
{
	uint8_t *r;int rc;
	if(cap)*cap=0;
	if(!bvalid(b))return 0;
	rc=b->io.lock(b->io.cookie);if(rc)return 0;
	/* Only a receipt this instance issued and still journals is
	 * ours - a structurally valid parent-HC token proves nothing. */
	if(journal_find(b,token)<0){b->io.unlock(b->io.cookie);
		return 0;}
	rc=new_work_gate(b);
	if(rc){b->io.unlock(b->io.cookie);return 0;}
	r=i9100_ehci_payload(b->ehci,token,cap);
	work_end(b);
	b->io.unlock(b->io.cookie);
	return r;
}

int i9100_usb_broker_submit(struct i9100_usb_device_broker *b,
	uint64_t token,unsigned pipe,unsigned dir,
	unsigned data_len,unsigned flags,unsigned timeout_us)
{
	int rc,i;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(pipe>=I9100_UDB_NPIPES||dir>1U){b->io.unlock(b->io.cookie);
		return I9100_ENUM_ARGUMENT;}
	if(!b->initialized||b->closed||!b->enabled){
		b->io.unlock(b->io.cookie);return I9100_ENUM_STATE;}
	i=journal_find(b,token);
	if(i<0){b->io.unlock(b->io.cookie);return I9100_EHCI_OWNER;}
	rc=new_work_gate(b);
	if(rc){b->io.unlock(b->io.cookie);return rc;}
	/* Immutable accepted attribution: a receipt already published
	 * (in-flight, retired or simply uncollected) can never be
	 * re-submitted or re-attributed - the refusal happens on THIS
	 * broker's transaction state, before any HC operation, and
	 * leaves pipe/dir/epoch/owner exactly as accepted.  Only a
	 * never-published reservation may carry a new attempt. */
	if(b->req[i].submitted){work_end(b);b->io.unlock(b->io.cookie);
		return I9100_EHCI_STATE;}
	if(!b->ep_reg[pipe][dir]){work_end(b);b->io.unlock(b->io.cookie);
		return I9100_ENUM_STATE;}
	/* Exact attribution BEFORE the publish: even a failed first
	 * submit leaves the record identifying pipe/direction/epoch
	 * so the result can never be reconstructed from a later
	 * device. */
	b->req[i].pipe=pipe;b->req[i].dir=dir;
	b->req[i].epoch=b->dev_gen;
	rc=i9100_ehci_bulk_on(b->ehci,token,b->ep[pipe][dir],
		data_len,flags,timeout_us);
	/* HC publish success returns the slot number (0..N), not 0:
	 * any non-negative rc is a real publication - journal it
	 * submitted and normalize the broker API to 0 on success.
	 * Negative stays the original error. */
	if(rc>=0){b->req[i].submitted=1;rc=0;}
	work_end(b);
	b->io.unlock(b->io.cookie);
	return rc;
}

int i9100_usb_broker_clear_halt(struct i9100_usb_device_broker *b,
	uint64_t token,unsigned pipe,unsigned dir,
	unsigned timeout_us)
{
	int rc,i;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(pipe>=I9100_UDB_NPIPES||dir>1U){b->io.unlock(b->io.cookie);
		return I9100_ENUM_ARGUMENT;}
	if(!b->initialized||b->closed||!b->enabled){
		b->io.unlock(b->io.cookie);return I9100_ENUM_STATE;}
	i=journal_find(b,token);
	if(i<0){b->io.unlock(b->io.cookie);return I9100_EHCI_OWNER;}
	rc=new_work_gate(b);
	if(rc){b->io.unlock(b->io.cookie);return rc;}
	/* Same immutability rule as submit: a receipt that already
	 * carries a published transaction cannot be repurposed for
	 * CLEAR_FEATURE - refused on the transaction state alone,
	 * zero HC operations. */
	if(b->req[i].submitted){work_end(b);b->io.unlock(b->io.cookie);
		return I9100_EHCI_STATE;}
	if(!b->ep_reg[pipe][dir]){work_end(b);b->io.unlock(b->io.cookie);
		return I9100_ENUM_STATE;}
	/* CLEAR_FEATURE is journaled exactly like bulk work: pipe,
	 * direction, epoch and owner are bound to the receipt before
	 * the control publish so its result carries real
	 * attribution, not a reconstructed guess.  A successful
	 * publish marks the receipt submitted - it keeps journal,
	 * endpoint and debt until its real terminal collect. */
	b->req[i].pipe=pipe;b->req[i].dir=dir;
	b->req[i].epoch=b->dev_gen;
	rc=i9100_ehci_ep_clear_halt(b->ehci,token,b->ep[pipe][dir],
		timeout_us);
	/* Same convention as submit: the generic control path returns
	 * the slot it published on - non-negative is success, mark
	 * the receipt submitted and normalize the API to 0. */
	if(rc>=0){b->req[i].submitted=1;rc=0;}
	work_end(b);
	b->io.unlock(b->io.cookie);
	return rc;
}

int i9100_usb_broker_poll(struct i9100_usb_device_broker *b)
{
	int rc;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!b->initialized||b->closed){b->io.unlock(b->io.cookie);
		return I9100_ENUM_STATE;}
	rc=i9100_ehci_poll(b->ehci);
	b->io.unlock(b->io.cookie);
	return rc;
}

int i9100_usb_broker_cancel(struct i9100_usb_device_broker *b,
	uint64_t token)
{
	int rc,i;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!b->initialized||b->closed||!b->enabled){
		b->io.unlock(b->io.cookie);return I9100_ENUM_STATE;}
	/* Old credentials keep settlement rights: the journal is the
	 * ONLY proof a receipt is ours - foreign or dead-instance
	 * tokens are refused without touching the parent request,
	 * its data or its debt. */
	i=journal_find(b,token);
	if(i<0){b->io.unlock(b->io.cookie);return I9100_EHCI_OWNER;}
	rc=i9100_ehci_cancel_on(b->ehci,token);
	/* Paired release: a RESERVED (never published) receipt whose
	 * HC cancel succeeded frees its journal slot in the same
	 * hold - a submitted one keeps the slot until its terminal
	 * result is collected. */
	if(!rc&&!b->req[i].submitted)journal_clear(b,i);
	b->io.unlock(b->io.cookie);
	return rc;
}

int i9100_usb_broker_collect(struct i9100_usb_device_broker *b,
	uint64_t token,struct i9100_usb_broker_result *out,
	uint8_t *dst,unsigned cap,unsigned *n)
{
	int rc,i;
	if(!out)return I9100_ENUM_ARGUMENT;
	memset(out,0,sizeof(*out));
	if(n)*n=0;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!b->initialized||b->closed||!b->enabled){
		b->io.unlock(b->io.cookie);return I9100_ENUM_STATE;}
	i=journal_find(b,token);
	if(i<0){b->io.unlock(b->io.cookie);return I9100_EHCI_OWNER;}
	/* Attribution is bound to the record BEFORE the HC reap so
	 * a result is reported with its real pipe/direction/epoch/
	 * owner - never reconstructed from whatever device lives
	 * now. */
	out->pipe=b->req[i].pipe;
	out->dir=b->req[i].dir;
	out->epoch=b->req[i].epoch;
	out->owner=b->req[i].owner;
	rc=i9100_ehci_collect(b->ehci,token,&out->xfer,dst,cap,n);
	if(!rc||rc==I9100_EHCI_OWNER)journal_clear(b,i);
	b->io.unlock(b->io.cookie);
	return rc;
}

int i9100_usb_broker_status(struct i9100_usb_device_broker *b,
	unsigned pipe,unsigned dir,struct i9100_ehci_ep_status *out)
{
	int rc;
	if(!out)return I9100_ENUM_ARGUMENT;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(pipe>=I9100_UDB_NPIPES||dir>1U){b->io.unlock(b->io.cookie);
		return I9100_ENUM_ARGUMENT;}
	if(!b->initialized||b->closed||!b->ep_reg[pipe][dir]){
		b->io.unlock(b->io.cookie);return I9100_ENUM_STATE;}
	rc=i9100_ehci_ep_status(b->ehci,b->ep[pipe][dir],out);
	b->io.unlock(b->io.cookie);
	return rc;
}

int i9100_usb_broker_binding(struct i9100_usb_device_broker *b,
	struct i9100_usb_broker_binding *out)
{
	int rc;
	if(!out)return I9100_ENUM_ARGUMENT;
	memset(out,0,sizeof(*out));
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!b->initialized||b->closed){b->io.unlock(b->io.cookie);
		return I9100_ENUM_STATE;}
	/* Snapshot only: validity, key and generation as THIS
	 * instance accepted them - the caller still has to
	 * re-qualify every commit through the work lease.  The
	 * EN-session protocol seal is folded INTO the snapshot
	 * (read inside this same lock hold), so a new transport
	 * or child instance on the sealed epoch observes
	 * valid==0 even while b->valid itself is still live -
	 * first-lock refusal can never leave the door open. */
	out->valid=b->valid&&!i9100_usb_enum_protocol_sealed(b->en);
	out->dev_key=b->dev_key;out->dev_gen=b->dev_gen;
	b->io.unlock(b->io.cookie);
	return 0;
}

int i9100_usb_broker_work_begin(struct i9100_usb_device_broker *b,
	uint64_t dev_key,unsigned dev_gen)
{
	int rc;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	/* Sealed gate: admission is decided inside ONE ordered
	 * domain - this broker's io lock plus the EN lease, both
	 * held until work_end.  The probe lease below is taken
	 * with the broker lock FREE so a real invalidate can
	 * still commit its ordered gate (`valid` is written
	 * under io.lock before any EN quiesce); the locked
	 * re-check then observes every seal that landed during
	 * that acquire - a flag read in the same lock domain can
	 * never miss a completed write.  A refused probe keeps
	 * the caller's exact BUSY/STATE retry semantics and
	 * holds nothing on the way out. */
	rc=i9100_usb_enum_work_begin(b->en,dev_key,dev_gen);
	if(rc)return rc;
	(void)i9100_usb_enum_work_end(b->en);
	rc=b->io.lock(b->io.cookie);
	if(rc)return I9100_EHCI_BUSY;
	if(!b->initialized||b->closed||b->closing||!b->enabled||
		!b->valid||b->dev_key!=dev_key||b->dev_gen!=dev_gen||
		i9100_usb_enum_protocol_sealed(b->en)){
		b->io.unlock(b->io.cookie);return I9100_ENUM_STATE;}
	/* Gate open under the broker lock: take the real lease in
	 * the same broker->EN order every internal op uses - an
	 * invalidate either committed before this check (seen
	 * above) or serializes after the caller's commit. */
	rc=i9100_usb_enum_work_begin(b->en,dev_key,dev_gen);
	if(rc){b->io.unlock(b->io.cookie);return rc;}
	return 0;
}

int i9100_usb_broker_work_end(struct i9100_usb_device_broker *b)
{
	int rc;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	/* Infallible release: a successful begin left the EN
	 * lease and the broker lock held - this drops both
	 * exactly once, in unwind order; no acquire, no
	 * refusal, no lost lease. */
	rc=i9100_usb_enum_work_end(b->en);
	b->io.unlock(b->io.cookie);
	return rc;
}

int i9100_usb_broker_invalidate(struct i9100_usb_device_broker *b)
{
	int rc,r1=0,r2=0;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!b->initialized||b->closed){b->io.unlock(b->io.cookie);
		return I9100_ENUM_STATE;}
	/* Ordered barrier: the new-submit door closes first inside
	 * this same lock domain (broker flag + EN binding + every
	 * endpoint's live flag); in-flight and uncollected work is
	 * untouched - the old owner keeps settling it. */
	b->valid=0;
	r1=i9100_usb_enum_invalidate(b->en);
	if(b->bound)r2=i9100_ehci_ep_invalidate(b->ehci,b->dev_key);
	b->io.unlock(b->io.cookie);
	return r1?r1:r2;
}

int i9100_usb_broker_close(struct i9100_usb_device_broker *b)
{
	unsigned p,d,i;int rc;
	if(bvalid(b)&&b->closed&&!b->initialized)return 0;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	/* A pinned consumer (SIPC4 transport child hold) blocks the
	 * release path ENTIRELY and before the closing gate: the
	 * refusal leaves this broker fully usable - new work,
	 * settlement and future holds all keep their semantics. */
	if(b->children){b->io.unlock(b->io.cookie);
		return I9100_EHCI_BUSY;}
	/* One-way admission gate: even when a later debt check makes
	 * this close BUSY, no new request can be reserved, staged,
	 * submitted or cleared on this instance again - settlement
	 * (cancel/collect/status/close) keeps working. */
	b->closing=1;
	/* Journal debt first: a RESERVED-but-never-submitted receipt
	 * has no endpoint binding yet is still ours - it blocks
	 * close exactly like in-flight or uncollected work, and a
	 * BUSY close keeps EVERYTHING (journal, registrations,
	 * child hold) accessible for the same owner to settle. */
	for(i=0;i<I9100_UDB_MAX_REQ;i++)
		if(b->req[i].tok){
			b->io.unlock(b->io.cookie);
			return I9100_EHCI_BUSY;}
	/* Unwind registrations with our own credential: an endpoint
	 * that still owns in-flight work or an uncollected result
	 * refuses - keep EVERYTHING (child hold included) for the
	 * same owner to retry. */
	for(p=0;p<I9100_UDB_NPIPES;p++)for(d=0;d<2;d++)
		if(b->ep_reg[p][d]){
			rc=i9100_ehci_ep_close(b->ehci,b->ep[p][d],
				b->owner);
			if(rc&&rc!=I9100_EHCI_OWNER&&
				rc!=I9100_EHCI_ARGUMENT){
				b->io.unlock(b->io.cookie);return rc;}
			b->ep_reg[p][d]=0;b->ep[p][d]=0;b->bound--;
		}
	b->bound=0;b->valid=0;
	if(b->child_hold){
		rc=i9100_usb_enum_child_release(b->en);
		if(rc){b->io.unlock(b->io.cookie);return rc;}
		b->child_hold=0;
	}
	b->enabled=0;b->initialized=0;b->closed=1;
	b->io.unlock(b->io.cookie);
	return 0;
}

int i9100_usb_broker_child_hold(struct i9100_usb_device_broker *b)
{
	int rc;
	if(!bvalid(b)||!b->initialized||b->closed||b->closing)
		return I9100_ENUM_STATE;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!b->initialized||b->closed||b->closing){
		b->io.unlock(b->io.cookie);return I9100_ENUM_STATE;}
	/* A sealed session epoch refuses NEW child pins in the
	 * same lock hold the pin is taken under - a transport
	 * instance can never be pinned onto a sealed binding. */
	if(i9100_usb_enum_protocol_sealed(b->en)){
		b->io.unlock(b->io.cookie);return I9100_ENUM_STATE;}
	if(b->children==~0U){b->io.unlock(b->io.cookie);
		return I9100_EHCI_BUSY;}
	b->children++;
	b->io.unlock(b->io.cookie);
	return 0;
}

int i9100_usb_broker_child_release(struct i9100_usb_device_broker *b)
{
	int rc;
	if(!bvalid(b))return I9100_ENUM_ARGUMENT;
	rc=b->io.lock(b->io.cookie);if(rc)return I9100_EHCI_BUSY;
	if(!b->children){b->io.unlock(b->io.cookie);
		return I9100_ENUM_STATE;}
	b->children--;
	b->io.unlock(b->io.cookie);
	return 0;
}

/* Publish the EN-session protocol seal for THIS broker's bound
 * epoch: one atomic word write through to `en->proto_seal` -
 * no broker lock, no EN lock, no HC touch, so a refused first
 * lock can never delay it.  The gate is session-wide: every
 * admission path (binding snapshot, work lease, reserve,
 * payload, submit, clear-halt, child pin, new broker on the
 * same EN epoch) refuses under its own lock domain.  This is
 * a GATE only - real teardown remains the ordered
 * broker_invalidate path, and only a genuinely new qualified
 * EN session/epoch reopens admission. */
int i9100_usb_broker_protocol_seal(struct i9100_usb_device_broker *b)
{
	if(!bvalid(b)||!b->en)return I9100_ENUM_ARGUMENT;
	/* Own lifetime first: a fully closed instance is a dead
	 * credential and may not drive the session gate at all.
	 * The EN entry then independently verifies that this
	 * broker's bound generation IS the live epoch - a stale
	 * or already-superseded binding can neither unseal the
	 * live gate nor pre-seal another session, so the gate is
	 * only ever set by a credential of the current session. */
	if(b->closed)return I9100_ENUM_STATE;
	return i9100_usb_enum_protocol_seal(b->en,b->dev_gen);
}

/* Lock-free read of the same gate for this broker's session
 * epoch; authoritative checks also run inside the broker and
 * EN lock domains (new_work_gate, work_begin, binding). */
int i9100_usb_broker_protocol_sealed(struct i9100_usb_device_broker *b)
{
	if(!bvalid(b)||!b->en)return 0;
	return i9100_usb_enum_protocol_sealed(b->en);
}
