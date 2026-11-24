/* SPDX-License-Identifier: BSD-2-Clause */
/* Default-OFF USB device broker: binds ONE real configured
 * enumeration result to the generic EHCI bulk engine.
 *
 * The broker never accepts caller-supplied device identity: open
 * reads i9100_usb_enum_binding() and proceeds only when the
 * enumerator really completed (phase DONE, no error, landed
 * SET_CONFIGURATION, xmm_ok, NORMAL profile, live generation).
 * FMT/RAW/RFS bulk IN+OUT endpoints and their MPS come from that
 * cached profile - nothing is hard-coded or invented.
 *
 * Construction order: pin the real EN (its own child hold,
 * independent of the EHCI consumer lease) -> read the binding ->
 * register all six endpoints on the controller with the
 * EN-verified (dev_key, generation) identity.  ANY allocation,
 * lock, profile or registration failure rolls back exactly (or
 * keeps a retained object the same owner can finish closing) -
 * a half-open broker never drops the EN pin, an endpoint
 * registration or a receipt.
 *
 * The 6 logical pipes share the controller's 8 endpoint
 * registrations and 4 in-flight transfer receipts.  New
 * reserve/payload/submit/clear-halt calls require the live
 * binding and epoch; after invalidation those return STATE while
 * old-owner status/collect/cancel/close keep working - results
 * carry the epoch they were issued under, never claimed as the
 * new device.  No callbacks are invoked under any lock, no lock
 * ordering is reversed, and no public method is re-entered while
 * its own lock is held.
 *
 * Raw bounded bulk only: RX is an MPS(512) multiple up to 3584,
 * OUT up to 3840 with the explicit ZLP option.  The broker does
 * NOT parse SIPC4, never writes firmware/NV/RFS, and creates no
 * userspace or iOS network service.  Default OFF, no
 * self-registration. */
#ifndef I9100_USB_DEVICE_BROKER_H
#define I9100_USB_DEVICE_BROKER_H
#include "i9100_usb_enumeration.h"
#ifdef __cplusplus
extern "C" {
#endif

enum i9100_usb_broker_pipe {
	I9100_UDB_FMT=0,  /* xmm pipes[0] */
	I9100_UDB_RAW,    /* xmm pipes[1] */
	I9100_UDB_RFS,    /* xmm pipes[2] */
	I9100_UDB_NPIPES
};
enum i9100_usb_broker_dir {I9100_UDB_OUT=0,I9100_UDB_IN=1};

/* The controller's registration and in-flight ceilings this
 * object consumes: 8 endpoint registrations (6 used), 4 shared
 * in-flight receipts. */
#define I9100_UDB_MAX_EP  8U
#define I9100_UDB_MAX_REQ I9100_EHCI_MAX_XFER
#define I9100_UDB_ZLP     I9100_EHCI_BULK_ZLP

struct i9100_usb_broker_io {
	void *cookie;
	int (*lock)(void *cookie);   /* broker serialization cell */
	void (*unlock)(void *cookie);
	uint64_t (*now_ns)(void *cookie);
	void (*delay_us)(void *cookie,unsigned us);
};

/* Result of a broker-issued request: the REAL HC verdict plus
 * the attribution recorded at submit time.  `epoch` is the
 * device generation the request was bound to - an invalidated
 * generation still reports its old epoch, never the new one. */
struct i9100_usb_broker_result {
	struct i9100_ehci_xsw xfer;
	unsigned pipe,dir;
	unsigned epoch;
	uintptr_t owner;     /* owner recorded at reserve time */
};

struct i9100_usb_device_broker {
	uintptr_t self;
	struct i9100_usb_enum *en;     /* pinned via EN child hold */
	struct i9100_ehci_host *ehci;  /* EN's borrowed controller */
	struct i9100_usb_broker_io io;
	unsigned initialized,closed,enabled;
	unsigned closing;              /* one-way close-admission gate */
	unsigned child_hold;           /* EN pin taken */
	/* `children` counts OTHER objects pinning THIS broker (the
	 * SIPC4 transport's lifetime hold): a hold is admitted only
	 * on an initialized, unclosed, un-closing object; a live
	 * child makes close() return BUSY before the closing gate
	 * is ever set, so a refused close with children leaves the
	 * broker fully usable for its pinned consumer. */
	unsigned children;
	unsigned bound;                /* endpoints registered */
	unsigned valid;                /* binding admits new work */
	uintptr_t owner;               /* broker's HC credential */
	uint64_t dev_key;unsigned dev_gen;
	uint8_t address;
	struct i9100_xmm_profile prof; /* real cached pipe layout */
	uint64_t ep[I9100_UDB_NPIPES][2]; /* HC endpoint handles */
	unsigned ep_reg[I9100_UDB_NPIPES][2]; /* registration state */
	/* request attribution journal: the ONLY proof a receipt is
	 * this instance's.  `submitted` marks a receipt published to
	 * the HC - its terminal result must still be collected; an
	 * unsubmitted one is freed in-place by a paired cancel.
	 * Entries survive invalidation so a late collect still
	 * reports its real origin; the journal is bounded and a
	 * full journal refuses reserve before any HC token moves. */
	struct {uint64_t tok;uintptr_t owner;
		unsigned pipe,dir,epoch,submitted;}
		req[I9100_UDB_MAX_REQ];
};

/* Attach.  `enabled!=1` performs a full disabled attach (no EN
 * contact, zero I/O) - the object stays diagnosable and safely
 * closeable.  An enabled attach pins `en` via the enumerator's
 * child hold, validates the real configured binding and
 * registers the six bulk endpoints.  Failure rolls back exactly;
 * if a rollback step itself fails the object stays initialized
 * with its debt so the same owner can finish via close. */
int i9100_usb_broker_init(struct i9100_usb_device_broker *b,
	int enabled,struct i9100_usb_enum *en,
	const struct i9100_usb_broker_io *io);
/* Credentialed request path - all require the live binding and
 * epoch, and refuse STATE after invalidation or close.
 * `owner` is the caller's principal recorded for late collect. */
int i9100_usb_broker_reserve(struct i9100_usb_device_broker *b,
	uintptr_t owner,uint64_t *token);
/* Staging area for an OUT reservation (see i9100_ehci_payload). */
uint8_t *i9100_usb_broker_payload(struct i9100_usb_device_broker *b,
	uint64_t token,unsigned *cap);
/* Submit a staged reservation on pipe 0..2 dir IN/OUT: raw
 * bounded bulk (IN 512-multiple 1..3584, OUT <=3840, explicit
 * ZLP flag on OUT multiples only).  Returns 0 on a real publish
 * (the HC's slot number is normalized - this API never leaks a
 * positive slot), negative on any refusal.  A receipt that
 * already published is STATE and keeps its first attribution. */
int i9100_usb_broker_submit(struct i9100_usb_device_broker *b,
	uint64_t token,unsigned pipe,unsigned dir,
	unsigned data_len,unsigned flags,unsigned timeout_us);
/* Real CLEAR_FEATURE(ENDPOINT_HALT) recovery on a bound pipe;
 * refused once the binding is invalid.  Same return convention
 * as submit: 0 on a real publish (any slot), negative on
 * refusal - a published receipt journals until its collect. */
int i9100_usb_broker_clear_halt(struct i9100_usb_device_broker *b,
	uint64_t token,unsigned pipe,unsigned dir,
	unsigned timeout_us);
/* Poll the real engine. */
int i9100_usb_broker_poll(struct i9100_usb_device_broker *b);
/* Old-owner settlement - legal while the object lives, even
 * after invalidation: verdict + attribution + payload copy. */
int i9100_usb_broker_cancel(struct i9100_usb_device_broker *b,
	uint64_t token);
int i9100_usb_broker_collect(struct i9100_usb_device_broker *b,
	uint64_t token,struct i9100_usb_broker_result *out,
	uint8_t *dst,unsigned cap,unsigned *n);
/* Endpoint snapshot (handle-verified at the HC layer). */
int i9100_usb_broker_status(struct i9100_usb_device_broker *b,
	unsigned pipe,unsigned dir,struct i9100_ehci_ep_status *out);
/* Frozen binding identity as the broker accepted it - a
 * lock-internal snapshot for attach-time identity capture.
 * OBSERVATION ONLY: an invalidate may land the instant after
 * the read; every admission must re-qualify through the work
 * lease below. */
struct i9100_usb_broker_binding {
	unsigned valid;
	uint64_t dev_key;
	unsigned dev_gen;
};
int i9100_usb_broker_binding(struct i9100_usb_device_broker *b,
	struct i9100_usb_broker_binding *out);
/* Qualification lease for an in-process consumer (the SIPC4
 * transport) - sealed gate, one ordered domain: a probe EN
 * lease is taken with the broker lock FREE (a real invalidate
 * can still commit `valid` under io.lock), then the admission
 * flags are re-checked INSIDE b->io.lock, and the real EN
 * lease is taken in broker->EN order; both stay held until
 * work_end, so the gate either committed before the check
 * (observed, refused) or serializes after the caller's commit.
 * Lock order is io.lock -> en-lock -> ehci-lock, exactly like
 * every internal op.  work_end releases the EN lease then the
 * broker lock, infallibly and exactly once. */
int i9100_usb_broker_work_begin(struct i9100_usb_device_broker *b,
	uint64_t dev_key,unsigned dev_gen);
int i9100_usb_broker_work_end(struct i9100_usb_device_broker *b);
/* Ordered detach/device-change barrier: inside this broker's
 * lock domain the binding first stops admitting NEW submits and
 * clear-halts (EN binding invalidated, endpoint live flags
 * dropped); the old requests keep settling through their owner
 * until collected/cancelled.  Returns after the doors close -
 * old work is the owner's to drain, never freed under it. */
int i9100_usb_broker_invalidate(struct i9100_usb_device_broker *b);
/* Close: one-way admission gate first (no new work ever after),
 * then EVERY real debt must be clean - any journaled receipt
 * (reserved, in-flight or terminal-uncollected), endpoint
 * registrations, the EN child hold.  A debt makes this BUSY and
 * everything stays retained and settleable for the same owner;
 * only a fully clean object releases the EN pin. */
int i9100_usb_broker_close(struct i9100_usb_device_broker *b);
/* Paired lifetime pin for an in-process consumer that borrows
 * the broker object itself (the SIPC4 transport): the hold is
 * refused on a dead/closed/closing object and saturates at ~0U;
 * while any hold lives, close() returns BUSY BEFORE sealing -
 * the broker stays fully usable, nothing is released, and no
 * child reference can leak through a half-released object. */
int i9100_usb_broker_child_hold(struct i9100_usb_device_broker *b);
int i9100_usb_broker_child_release(struct i9100_usb_device_broker *b);

/* EN-session protocol seal: publish the quarantine gate for
 * this broker's bound epoch with ONE atomic word write that no
 * lock can refuse - it lands even when the FIRST broker lock
 * acquisition fails, so a same-epoch transport/broker/child
 * instance can never bypass it.  Every admission path (this
 * object's binding snapshot, work_begin, reserve, payload,
 * submit, clear-halt, child hold, and the EN work lease /
 * binding / child hold underneath) refuses the sealed epoch
 * inside its own lock domain; old credentials keep settlement
 * rights (cancel/collect/status/close) and the ordered
 * teardown is still the real broker_invalidate.  One-way and
 * monotonic within the epoch - only a genuinely new qualified
 * EN session (a landed SET_CONFIGURATION advancing the epoch)
 * reopens admission; there is no unseal API. */
int i9100_usb_broker_protocol_seal(struct i9100_usb_device_broker *b);
int i9100_usb_broker_protocol_sealed(struct i9100_usb_device_broker *b);

#ifdef __cplusplus
}
#endif
#endif
