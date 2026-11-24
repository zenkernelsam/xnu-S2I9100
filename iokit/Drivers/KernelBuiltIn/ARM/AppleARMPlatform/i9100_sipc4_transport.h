/* SPDX-License-Identifier: BSD-2-Clause */
/* Default-OFF bounded SIPC4 message transport: connects the real
 * i9100_modem_sipc4 wire codec to the approved USB device broker.
 *
 * The transport invents NOTHING about the device: every endpoint,
 * key and epoch comes from the broker's EN-verified cache, the
 * wire format is the reviewed SIPC4 v4.0/4.1/4.2 codec
 * (aligned 0/1 is an explicit config), and the three logical
 * roles are the EN-cached FMT/RAW/RFS pipes.  RFS is receive
 * only - an OUT job on it is refused outright; this package
 * never writes firmware/NV/RFS, never powers or resets the CP,
 * and creates no RIL/network service.
 *
 * Lifetime: attach pins the broker via the paired broker child
 * hold BEFORE any broker state is read, and keeps the pin until
 * a fully clean close - a direct broker close while a transport
 * lives reports BUSY and releases nothing.  A failed attach
 * rolls back exactly (or stays retained for the same owner).
 *
 * TX policy (reviewed wire contract): a logical job is a copied,
 * encoded frame (used bytes include padding; the largest legal
 * wire image is 4098/4100).  Segments crossing transfer
 * boundaries are MPS multiples, at most 3584 bytes, and never
 * carry ZLP; only the final segment may raise the explicit
 * URB_ZERO_PACKET flag, and only when its actual length is a
 * non-zero multiple of 512.  A job advances by the real
 * completed byte count - a short/error/STALL/cancelled segment
 * terminates it with its partial count and first error; never
 * re-sent, never silently continued.  Queue full is host BUSY.
 * Any job that published wire bytes and ends WITHOUT a clean
 * full frame seals the whole binding (see `quarantine` below):
 * the peer parser is desynchronised and NO principal on this
 * device epoch may restart the stream - never by a new send,
 * a new transport instance, or a close/re-init.  A job that
 * never published a single byte is a clean withdraw and never
 * seals; a fully clean completion never seals either.
 *
 * RX policy: each pipe owns an independent parser+epoch and one
 * armed IN transfer (512-multiple, at most 3584).  Collected
 * bytes are fed to the real parser; the frame view is COPIED
 * into the bounded message queue before any next feed.  A full
 * queue retains the exact un-consumed remainder, never swallows
 * a tail, and no new IN is armed until space exists.  Split and
 * merged frames, 16KiB FMT reassembly and the existing
 * interleaved-fragment-ID failure all keep their meaning.  The
 * cumulative delivered/dropped wire audit saturates at UINT_MAX
 * with an explicit audit_sat flag (a documented lower bound,
 * conservation exact until then) - it never silently wraps.
 *
 * Pump: bounded step driver - at most 3 armed RX receipts plus
 * 1 published TX receipt are ever in flight (the controller's
 * four request slots), each work item counts against the
 * caller's budget; there is no unbounded ZLP/BUSY/NAK loop.
 *
 * Invalidation/close: the new-submit door and parser delivery
 * stop first; armed receipts keep settling under the device
 * generation they were issued for; delivered messages keep
 * their provenance and stay collectable.  Close is BUSY while
 * any receipt, un-settled job or un-collected result lives;
 * the same owner may always finish it.  Default OFF. */
#ifndef I9100_SIPC4_TRANSPORT_H
#define I9100_SIPC4_TRANSPORT_H
#include "i9100_usb_device_broker.h"
#include "i9100_modem_sipc4.h"
#ifdef __cplusplus
extern "C" {
#endif

#define I9100_S4T_MAX_TX     4U    /* bounded logical TX queue */
#define I9100_S4T_MAX_RXMSG  4U    /* bounded delivered queue */
#define I9100_S4T_WIRE_MAX   4100U /* encoded frame + padding */
#define I9100_S4T_RX_CHUNK   3584U /* armed IN length (7x512) */
#define I9100_S4T_OUT_STAGE  3840U /* stage-buffer OUT limit */
#define I9100_S4T_SEG_MAX    3584U /* non-final segment cap */
#define I9100_S4T_MSG_MAX    16384U /* FMT reassembly ceiling */
/* Software backpressure is transient, never a terminal error -
 * but it is also never unbounded: this many CONSECUTIVE refused
 * reserves on one job/pipe turns the wait into a recorded first
 * error so a permanently starved principal cannot spin forever
 * without the failure becoming explicit. */
#define I9100_S4T_BP_LIMIT   4096U
/* Explicit terminal reason for quarantine work: a refused new
 * send AND the first error of jobs terminalized by the seal
 * itself - a distinct transport-level code, never a faked
 * EHCI STALL/IO hardware outcome. */
#define I9100_S4T_SEALED     (-926)
/* rx[p].audit_sat bits: a cumulative wire counter that can no
 * longer represent its true total pins at UINT_MAX and latches
 * its bit - the value is a documented lower bound, never a
 * wrapped lie.  `held`/`pending_len` are bounded live residues
 * and always stay exact. */
#define I9100_S4T_SAT_DELIVERED 1U
#define I9100_S4T_SAT_DROPPED   2U

enum i9100_s4t_tx_state {I9100_S4T_TX_FREE=0,I9100_S4T_TX_QUEUED,
	I9100_S4T_TX_LIVE,I9100_S4T_TX_CLEAN,I9100_S4T_TX_DONE};

/* Terminal TX job result, retained for the job's own owner. */
struct i9100_s4t_tx_result {
	unsigned pipe,channel,control;
	unsigned wire_len;    /* total encoded bytes for the job */
	unsigned completed;   /* bytes really ACKed on the wire */
	unsigned epoch;       /* device generation segments used */
	uint64_t dev_key;     /* real device key at send time */
	uintptr_t owner;      /* principal stamped at send */
	int error;            /* first terminal error, 0 clean */
};

/* A delivered inbound message: metadata only - payload is
 * copied to the caller's buffer by recv.  `src` is the broker
 * receipt owner whose transfer delivered the bytes and `epoch`
 * the generation it was armed under - never a new device's
 * attribution. */
struct i9100_s4t_message {
	unsigned pipe,format,channel,control,command;
	unsigned epoch;
	uint64_t dev_key;     /* real device key at delivery commit */
	uintptr_t src;
	uint32_t length;
};

struct i9100_sipc4_transport_io {
	void *cookie;
	int (*lock)(void *cookie);    /* transport serialization cell */
	void (*unlock)(void *cookie);
};

struct i9100_sipc4_transport {
	uintptr_t self;
	struct i9100_usb_device_broker *bk; /* child-pinned */
	struct i9100_sipc4_transport_io io;
	unsigned initialized,closed,enabled,closing;
	unsigned valid;            /* admits new TX/RX deliveries */
	unsigned child_pin;        /* broker child hold taken */
	uintptr_t consumer;        /* sole RX/result principal */
	uintptr_t cred;            /* issued owner stamped on receipts */
	unsigned version,aligned;
	unsigned job_gen;          /* this instance's incarnation */
	uint64_t dev_key;          /* frozen binding identity */
	unsigned dev_gen;
	uint64_t tx_issue;         /* per-instance low-32 job counter */
	unsigned rxq_len,rxq_seq;  /* live message count, insert serial */
	unsigned tx_live;          /* published receipts (<=1) */
	unsigned rx_rotate;        /* arm round-robin cursor */
	unsigned rx_settle;        /* settle round-robin cursor */
	/* One-way protocol quarantine: a job that put real wire
	 * bytes out and ended WITHOUT a clean full frame leaves
	 * the peer's parser waiting for a tail that can never
	 * arrive.  Recovery is deliberately NOT modelled (no
	 * resend, no padded tail, no CLR/reset/re-enumerate -
	 * real CP parser resync is unverified hardware): the
	 * conservative WHOLE-BINDING seal drops broker `valid`
	 * through the broker's own ordered invalidate, so no
	 * principal on this device epoch - a new transport, a
	 * close/re-init, any owner - can restart the stream;
	 * only a genuinely new qualified session (real
	 * broker/EN re-init, new dev_gen) admits again.
	 * `seal_pending` is the outstanding teardown debt:
	 * pump/close retry the real invalidate until it fully
	 * discharges - even when EN/HC quiesce is BUSY the
	 * broker's own `valid` flag already flipped under its
	 * lock, so the admission gate is sealed immediately
	 * while the cleanup debt stays honestly open. */
	unsigned quarantine;       /* truncation observed, 1-way */
	unsigned seal_pending;     /* broker teardown debt open */
	int seal_reason;           /* triggering first error */
	struct {
		unsigned state;
		uint64_t id;
		uintptr_t owner;
		unsigned pipe,channel,control;
		uint8_t wire[I9100_S4T_WIRE_MAX];
		unsigned wire_len,sent;
		uint64_t tok;          /* in-flight receipt or 0 */
		unsigned seg_len;      /* published segment length */
		unsigned epoch;        /* generation tok issued for */
		unsigned bp;           /* consecutive reserve BUSY count */
		int error;
	} tx[I9100_S4T_MAX_TX];
	struct {
		struct i9100_sipc4 p;
		unsigned armed;        /* parser accepts delivery */
		uint64_t tok;
		unsigned submitted;    /* tok really reached the wire */
		unsigned tok_epoch;
		unsigned fault;
		int error;
		unsigned err_state;    /* HC xfer state of first fault */
		unsigned err_epoch;    /* broker epoch of first fault */
		/* Exact wire-byte ledger: every byte fed to the parser
		 * is `held` until its frame resolves; a completed frame
		 * transfers its FULL wire span (records+terminator+
		 * padding, never payload) to `delivered` (enqueued) or
		 * `dropped` (undeliverable) exactly once; a parser
		 * fault transfers the staged residue to `dropped`;
		 * close/invalidate release `held`+`pending` once.
		 * `dropped` is therefore undeliverable WIRE bytes,
		 * never payload and never counted twice. */
		unsigned held;         /* fed, not-yet-terminal wire */
		unsigned delivered;    /* wire committed: saturating */
		unsigned dropped;      /* undeliverable wire: saturating */
		unsigned audit_sat;    /* SAT_DELIVERED|SAT_DROPPED */
		unsigned bp;           /* consecutive reserve BUSY count */
		uint8_t staging[I9100_S4T_RX_CHUNK];
		uint8_t pending[I9100_S4T_RX_CHUNK];
		unsigned pending_len;
	} rx[3];
	struct {
		unsigned used,pipe,format,channel,control,command,
			epoch,seq;
		uint64_t dev_key;
		uintptr_t src;
		uint32_t length;
		uint8_t data[I9100_S4T_MSG_MAX];
	} rxq[I9100_S4T_MAX_RXMSG];
};

/* Attach.  `enabled!=1` is a full disabled attach (no broker
 * contact).  An enabled attach takes the paired broker child
 * hold first - while it lives a direct broker close reports
 * BUSY and keeps everything - then arms the three per-pipe
 * parsers with (version, aligned).  `consumer` is the single
 * principal allowed to collect RX messages; TX job results are
 * collected by each job's own send owner.  Failure rolls back
 * exactly; a retained object finishes through close. */
int i9100_sipc4_transport_init(struct i9100_sipc4_transport *t,
	int enabled,struct i9100_usb_device_broker *bk,
	unsigned version,int aligned,uintptr_t consumer,
	const struct i9100_sipc4_transport_io *io);
/* Queue a copied, encoded TX job.  pipe 0..2 maps to the
 * EN-cached FMT/RAW/RFS roles; RFS (2) is receive-only and is
 * refused.  The encode runs at call time (real used bytes
 * including padding); a full queue is host BUSY and publishes
 * nothing.  The commit is serialized against parent detach: it
 * lands only while the binding qualification lease holds
 * (work_begin keeps the EN lock until work_end).  *job is a REQUIRED
 * out-argument checked before any mutation; the issued id is
 * (this instance's incarnation << 32) | a non-wrapping per
 * instance serial - saturation keeps refusing, and an id from
 * any other instance (close/reinit or allocator reuse) never
 * matches a slot here. */
int i9100_sipc4_transport_send(struct i9100_sipc4_transport *t,
	uintptr_t owner,unsigned pipe,unsigned channel,
	unsigned control,const uint8_t *payload,unsigned length,
	uint64_t *job);
/* Withdraw a job: only a never-published, receipt-free QUEUED
 * job is withdrawn in place; a job that already published real
 * wire bytes can never disappear silently - cancel terminates
 * it as DONE with its partial completed count and a CANCELLED
 * first error for the same owner's collect.  A CLEAN job's held
 * receipt is exact-cancelled inline; failure keeps the job. */
int i9100_sipc4_transport_tx_cancel(
	struct i9100_sipc4_transport *t,uint64_t job,
	uintptr_t owner);
/* Terminal job result for the job's own owner only: foreign,
 * zero or stale ids are refused and consume nothing; a live
 * job reports BUSY.  Success frees the slot. */
int i9100_sipc4_transport_tx_collect(
	struct i9100_sipc4_transport *t,uint64_t job,
	uintptr_t owner,struct i9100_s4t_tx_result *out);
/* Bounded step driver for workloop (non-IRQ) context: each
 * budget unit is ONE real state change (a reaped receipt, a
 * published segment, an armed IN, a drained pending run, a
 * discharged cleanup) - an attempted-but-failed collect or a
 * BUSY reserve is no progress and never masks later steps, so
 * all three RX pipes and the TX path advance under sustained
 * NAK.  Round-robin: each step gets one bounded attempt per
 * round while progress is made and budget remains; budget==0
 * and a disabled attach touch no parent state. */
int i9100_sipc4_transport_pump(struct i9100_sipc4_transport *t,
	unsigned budget);
/* Collect the oldest queued message on pipe for `consumer`
 * only: a foreign principal, a small dst or an empty queue
 * consume nothing.  meta receives full provenance. */
int i9100_sipc4_transport_recv(struct i9100_sipc4_transport *t,
	uintptr_t consumer,unsigned pipe,
	struct i9100_s4t_message *meta,uint8_t *dst,unsigned cap,
	unsigned *n);
/* Ordered detach barrier: inside the transport lock the
 * new-submit door and parser delivery stop; armed receipts
 * keep settling under their issued generation (old-owner
 * collect/cancel still works), queued-never-published jobs
 * terminate STATE for their owners, and already-queued
 * messages stay collectable with their old attribution. */
int i9100_sipc4_transport_invalidate(
	struct i9100_sipc4_transport *t);
/* Close: one-way gate first, then every real debt must be
 * clean - in-flight receipts (settle via pump + collect),
 * un-published or live jobs (owner cancels/collects),
 * un-collected terminal results AND delivered-but-uncollected
 * queue messages (the registered consumer drains them through
 * recv; nothing is silently discarded).  Only parser residue
 * that can never form a frame after the gate closed is released
 * and counted in rx[].dropped.  BUSY keeps the object and the
 * broker child pin for the same owner; only a fully clean
 * object releases the pin. */
int i9100_sipc4_transport_close(struct i9100_sipc4_transport *t);

#ifdef __cplusplus
}
#endif
#endif
