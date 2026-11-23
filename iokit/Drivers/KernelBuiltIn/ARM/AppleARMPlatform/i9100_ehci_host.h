/* SPDX-License-Identifier: BSD-2-Clause */
/* Default-OFF EHCI async/control core for the Exynos4210 integrated HSIC
 * host.  This module borrows the already-enabled i9100_hsic_host owner
 * (child API): it owns no MMIO window, clock, IRQ or shared-PHY lease of
 * its own, and every register access re-qualifies the usbhost clock
 * through the parent per access.  Initial scope is explicit: async
 * schedule + control transfers only, high-speed, 32-bit DMA (extended
 * address words pinned zero), no periodic/Isochronous/FSTN, no IRQ
 * arming (polled completion), no enumeration policy - VID/PID classes
 * including modem boot IDs are decided above this layer. */
#ifndef I9100_EHCI_HOST_H
#define I9100_EHCI_HOST_H
#include "i9100_hsic_host.h"
#include "i9100_dma_guard.h"
#ifdef __cplusplus
extern "C" {
#endif

enum i9100_ehci_error {
	I9100_EHCI_ARGUMENT  = -970,
	I9100_EHCI_DISABLED  = -971,
	I9100_EHCI_BUSY      = -972,
	I9100_EHCI_IO        = -973,
	I9100_EHCI_TIMEOUT   = -974,
	I9100_EHCI_OWNER     = -975,
	I9100_EHCI_STATE     = -976,
	I9100_EHCI_NOT_READY = -977,
	I9100_EHCI_STALL     = -978,
	I9100_EHCI_SHORT     = -979,
	I9100_EHCI_CANCELLED = -980,
};

/* Descriptor layouts - the hardware prefix only; all software
 * accounting (slot state, deadline, result) lives OUTSIDE DMA memory. */
struct i9100_ehci_qtd_hw { /* 13 words, 32-byte hardware alignment */
	uint32_t next;      /* bit0 terminate */
	uint32_t alt_next;  /* bit0 terminate */
	uint32_t token;     /* dt31 cerr29:28 pid9:8 status7:0 len30:16 */
	uint32_t buf[5];    /* 4KiB page pointers, low12 = current offset */
	uint32_t buf_hi[5]; /* 32-bit/DMA32 design: must stay 0 */
};
struct i9100_ehci_qh_hw { /* 17 words */
	uint32_t next;      /* bit0 terminate, bits2:1 type (01=QH) */
	uint32_t info1;     /* nakrl28:31 c27 mps26:16 dtc14 eps13:12
	                     * epnum11:8 i15?->HEAD bit15 devaddr6:0 */
	uint32_t info2;     /* mult31:30 port22:16 hub15:8 uframec7:2 smask7:0 */
	uint32_t current;   /* current qTD pointer (HW) */
	uint32_t qtd_next,alt_next,token,buf[5],buf_hi[5]; /* overlay */
};
#define I9100_EHCI_SLOT     128U /* uniform stride: >=17 words, 32B align */
#define I9100_EHCI_MAX_XFER 4U   /* finite transfer slots */
#define I9100_EHCI_MAX_TD   24U  /* qTD slots */
/* pool: slot0 = async head QH, slots 1..MAX_XFER = xfer QHs, then TDs */
#define I9100_EHCI_TD0      (1U+I9100_EHCI_MAX_XFER)
#define I9100_EHCI_POOL_BYTES (I9100_EHCI_SLOT*(I9100_EHCI_TD0+I9100_EHCI_MAX_TD))
#define I9100_EHCI_DATA_BYTES 4096U /* one page per transfer slot */
#define I9100_EHCI_MAX_EP   8U    /* logical bulk endpoint slots */

/* token fields */
#define I9100_EHCI_TOK_LEN(x)   (((x)&0x7fffU)<<16)
#define I9100_EHCI_TOK_LEN_GET(t) (((t)>>16)&0x7fffU)
#define I9100_EHCI_TOK_CERR(x)  (((x)&3U)<<10)
#define I9100_EHCI_TOK_PID_OUT  (0U<<8)
#define I9100_EHCI_TOK_PID_IN   (1U<<8)
#define I9100_EHCI_TOK_PID_SETUP (2U<<8)
#define I9100_EHCI_TOK_IOC      (1U<<15)
#define I9100_EHCI_TOK_DT       (1U<<31)
#define I9100_EHCI_TOK_ACTIVE   (1U<<7)
#define I9100_EHCI_TOK_HALT     (1U<<6)
#define I9100_EHCI_TOK_DBE      (1U<<5)
#define I9100_EHCI_TOK_BABBLE   (1U<<4)
#define I9100_EHCI_TOK_XACT     (1U<<3)
#define I9100_EHCI_TOK_MME      (1U<<2)
#define I9100_EHCI_TOK_STALL    I9100_EHCI_TOK_HALT /* HC halt w/o err = stall */
#define I9100_EHCI_LIST_END     1U
#define I9100_EHCI_TYPE_QH      (1U<<1)
#define I9100_EHCI_QH_HEAD      (1U<<15) /* bit15 of info1 */

/* Operational-register offsets (from caplength base) */
#define I9100_EHCI_USBCMD    0x00U
#define I9100_EHCI_USBSTS    0x04U
#define I9100_EHCI_USBINTR   0x08U
#define I9100_EHCI_FRINDEX   0x0cU
#define I9100_EHCI_SEGMENT   0x10U
#define I9100_EHCI_PERIODIC  0x14U
#define I9100_EHCI_ASYNCLIST 0x18U
#define I9100_EHCI_CFGFLAG   0x40U
#define I9100_EHCI_PORTSC0   0x44U
#define I9100_EHCI_CMD_RUN   (1U<<0)
#define I9100_EHCI_CMD_RESET (1U<<1)
#define I9100_EHCI_CMD_PSE   (1U<<4)
#define I9100_EHCI_CMD_ASE   (1U<<5)
#define I9100_EHCI_CMD_IAAD  (1U<<6)
#define I9100_EHCI_STS_INT   (1U<<0)
#define I9100_EHCI_STS_ERR   (1U<<1)
#define I9100_EHCI_STS_PCD   (1U<<2)
#define I9100_EHCI_STS_FLR   (1U<<3)
#define I9100_EHCI_STS_FATAL (1U<<4)
#define I9100_EHCI_STS_IAA   (1U<<5)
#define I9100_EHCI_STS_W1C   0x3fU
#define I9100_EHCI_STS_HALT  (1U<<12)
#define I9100_EHCI_STS_RECL  (1U<<13)
#define I9100_EHCI_STS_PSS   (1U<<14)
#define I9100_EHCI_STS_ASS   (1U<<15)
#define I9100_EHCI_PSC_CCS   (1U<<0)
#define I9100_EHCI_PSC_CSC   (1U<<1)
#define I9100_EHCI_PSC_PE    (1U<<2)
#define I9100_EHCI_PSC_PEC   (1U<<3)
#define I9100_EHCI_PSC_OC    (1U<<4)
#define I9100_EHCI_PSC_OCC   (1U<<5)
#define I9100_EHCI_PSC_RESUME (1U<<6)
#define I9100_EHCI_PSC_SUSPEND (1U<<7)
#define I9100_EHCI_PSC_RESET (1U<<8)
#define I9100_EHCI_PSC_POWER (1U<<12)
#define I9100_EHCI_PSC_OWNER (1U<<13)

struct i9100_ehci_io {
	void *cookie;
	int (*lock)(void *cookie);          /* 0 = own serialized section */
	void (*unlock)(void *cookie);
	uint64_t (*now_ns)(void *cookie);
	void (*delay_us)(void *cookie,unsigned us);
};

enum i9100_ehci_xstate {
	I9100_EHCI_X_FREE=0, I9100_EHCI_X_LINKED, I9100_EHCI_X_DONE,
	I9100_EHCI_X_SHORT, I9100_EHCI_X_STALL, I9100_EHCI_X_ERROR,
	I9100_EHCI_X_TIMEOUT, I9100_EHCI_X_CANCELLED,
	I9100_EHCI_X_RESERVED /* caller pinned the slot, not yet submitted */
};

struct i9100_ehci_xsw { /* software side, not DMA */
	unsigned state;              /* enum i9100_ehci_xstate */
	unsigned qh_slot;            /* 0 when unlinked */
	unsigned need_iaa;           /* unlinked, IAA proof still owed */
	unsigned td_slot[4],ntd;     /* qTD slots, chain order */
	unsigned data_is_in,data_len,residual;
	unsigned received;           /* IN bytes actually written by the
	                              * data qTD (data_len - its live
	                              * residual), latched at verdict:
	                              * a SETUP-stage failure = 0, a
	                              * STATUS-stage failure still counts
	                              * the completed DATA stage. */
	unsigned pend_state;         /* verdict owed once IAA/reclaim lands */
	unsigned spins;              /* consecutive non-advancing-clock polls */
	unsigned reserved;           /* slot pinned by i9100_ehci_next_free */
	unsigned res_gen;            /* per-reservation generation stamp */
	unsigned staged;             /* OUT payload staged via payload() */
	uintptr_t res_owner;         /* controller that issued the receipt */
	uint64_t res_tok;            /* exact issued receipt (opaque id) */
	uint64_t deadline_ns;
	uint64_t last_ns;            /* previous poll observation for stall detect */
	int first_error,pend_error;
	uint8_t dev,ep;
	/* generic-bulk binding (0 when the transfer is a control
	 * exchange): bulk=1 marks PID-data-only chain on a DTC=0 QH;
	 * data_td is the index of the DATA-stage qTD inside td_slot[]
	 * (control data is 1, bulk data is 0); ep_idx names the owning
	 * endpoint registration for toggle/halt/invalidate accounting;
	 * qhs is the QH slot kept for post-IAA overlay readback;
	 * ch_ep/ch_gen mark an endpoint clear-halt request so a DONE
	 * status verdict can reset that endpoint's toggle. */
	unsigned bulk;
	unsigned data_td;
	unsigned qhs;
	uint8_t ep_idx,ch_ep;
	unsigned ch_gen;
};

struct i9100_ehci_host {
	uintptr_t self;
	unsigned initialized,enabled,running,closed;
	unsigned halted;             /* schedule provably quiesced */
	unsigned issued;             /* RUN/ASE may have reached the HC */
	struct i9100_hsic_host *host;/* enabled owner we borrow */
	struct i9100_ehci_io io;
	struct i9100_dma_buffer *desc;/* BIDIRECTIONAL descriptor pool */
	struct i9100_dma_buffer *data[I9100_EHCI_MAX_XFER];
	uint32_t ops;                /* operational base = caplength */
	uint32_t n_ports;
	uint32_t td_used;            /* bitmask over MAX_TD slots */
	uint32_t qh_phys[I9100_EHCI_TD0]; /* phys of slot i */
	uint8_t *qh_cpu[I9100_EHCI_TD0];
	uint32_t td_phys[I9100_EHCI_MAX_TD];
	uint8_t *td_cpu[I9100_EHCI_MAX_TD];
	struct i9100_ehci_xsw x[I9100_EHCI_MAX_XFER];
	int error;                   /* first latched error */
	unsigned generation;
	unsigned incarnation;        /* controller lifetime epoch (per init) */
	unsigned res_seq;            /* reservation generation source */
	unsigned consumers;          /* attached consumer holds (enum) */
	uint32_t reset_debt;         /* per-port: RESET may still be
	                              * asserted - recorded when the
	                              * assert write landed and cleared
	                              * only by deassert+readback proof */
	/* Generic bulk endpoint registry: bounded, owner-scoped
	 * registrations a future device-broker pins BEFORE any bulk
	 * submit.  Each entry keeps its own toggle/halt state so the
	 * finite transfer slots may be shared without leaking one
	 * endpoint's data-toggle into another. */
	struct i9100_ehci_ep {
		unsigned registered;  /* slot occupied - close() retains */
		unsigned live;        /* device binding admits new data */
		unsigned generation;  /* per-registration handle stamp */
		uintptr_t owner;      /* registering principal (broker) */
		uint64_t dev_key;     /* upper-layer device identity */
		unsigned dev_gen;     /* upper-layer device generation */
		unsigned dev,epnum,dir,mps;
		unsigned dt;          /* last proven overlay toggle */
		unsigned dt_known;    /* 0 = never proven -> refuse data */
		unsigned halted;      /* stalled pipe until clear-halt */
	} ep[I9100_EHCI_MAX_EP];
	unsigned ep_seq;             /* handle generation source */
	/* Physical pipe memory: a closed logical registration leaves
	 * its last PROVEN wire state (toggle/halt) here, keyed by the
	 * physical identity (dev_key,dev_gen,dev,epnum,dir).  A
	 * logical close+reopen of the same pipe inherits the real
	 * device-side state instead of guessing DATA0; a new verified
	 * device generation has no entry and starts clean. */
	struct i9100_ehci_ep_phys {
		unsigned valid;
		uint64_t dev_key;
		unsigned dev_gen,dev,epnum,dir;
		unsigned dt,dt_known,halted;
	} ep_phys[I9100_EHCI_MAX_EP];
	unsigned ep_phys_ovf;        /* a close once found no slot -
	                              * some pipe's proven state was
	                              * dropped; later no-match opens
	                              * must report dt UNKNOWN, not a
	                              * guessed DATA0 */
	/* Physical-port enumeration grant: the wire port is a single
	 * shared resource - while one enumerator owns it, a second
	 * EN object's reset/re-address sequence is BUSY before the
	 * first register write, so address-6 reuse can never
	 * collide with the old binding's live debt. */
	uintptr_t enum_port[I9100_HSIC_MIN_PORTS];
	/* USB device-address grant: every port on this controller is
	 * the SAME shared bus - a configured device address may be
	 * owned by exactly one enumerator at a time, on ANY port.
	 * The fixed CP address behind a live binding is claimed
	 * controller-wide, so a second device on another port can
	 * never be configured onto an address that still answers. */
	uintptr_t enum_addr[128];
};

struct i9100_ehci_status {
	unsigned initialized,enabled,running,closed,halted;
	unsigned n_ports,ops;
	unsigned active,linked_free_td;
	int error;
	unsigned xstate[I9100_EHCI_MAX_XFER];
};

int i9100_ehci_init(struct i9100_ehci_host *e,int enabled,
	struct i9100_hsic_host *host,const struct i9100_ehci_io *io,
	struct i9100_dma_buffer *desc,
	struct i9100_dma_buffer *const data[I9100_EHCI_MAX_XFER],
	int verified);
/* bring HC up: hc reset handshake, async head publish, RUN|ASE,
 * bounded ASS handshake.  Idempotent. */
int i9100_ehci_enable(struct i9100_ehci_host *e);
/* CPU view of a slot's data buffer while it is in CPU state (payload
 * staging for OUT / payload readback for IN).  NULL while handed to
 * the device. */
uint8_t *i9100_ehci_data_cpu(struct i9100_ehci_host *e,unsigned slot,
	uint32_t *phys);
/* Reservation capability: a 64-bit receipt encoding the slot, the
 * per-reservation generation, and the issuing controller's lifetime
 * incarnation - a global epoch minted only by a legitimate init, so
 * a closed/reopened controller can never re-issue an old receipt.
 * Staging, identity-bound submit and credentialed release all verify
 * it INSIDE the lock against the slot's stored res_tok - a stale,
 * forged, foreign or same-low-8bit-address token can never name
 * another owner's live reservation. */
#define I9100_EHCI_RES_MAGIC 0xEC57ULL
#define I9100_EHCI_RES_GEN_MAX 0xffffffU   /* exhaustion refuses, no wrap */
#define I9100_EHCI_RES_TOKEN(e,slot,gen) \
	((I9100_EHCI_RES_MAGIC<<48)| \
	 ((uint64_t)((e)->incarnation&0xffffU)<<32)| \
	 ((uint64_t)((gen)&I9100_EHCI_RES_GEN_MAX)<<8)|(uint64_t)(slot))
/* Atomically pin the lowest FREE slot into X_RESERVED and issue its
 * receipt into *token (NULL = slot only; the receipt can be fetched
 * later with i9100_ehci_receipt).  Returns the slot id or an error. */
int i9100_ehci_reserve(struct i9100_ehci_host *e,uint64_t *token);
/* Convenience reservation (slot only); pair with i9100_ehci_receipt
 * to obtain the submit capability. */
int i9100_ehci_next_free(struct i9100_ehci_host *e);
/* The current live receipt for a reserved slot, or 0 when the slot
 * is not a valid reservation of THIS controller. */
uint64_t i9100_ehci_receipt(struct i9100_ehci_host *e,unsigned slot);
/* Stage an OUT payload on a live reservation: token must be the
 * current receipt - stale, foreign or forged tokens are refused and
 * never touch another owner's buffer.  Returns cpu+STAGE_OFF with
 * *max=STAGE_MAX. */
uint8_t *i9100_ehci_payload(struct i9100_ehci_host *e,uint64_t token,
	unsigned *max);
#define I9100_EHCI_STAGE_OFF 0x100U
#define I9100_EHCI_STAGE_MAX (I9100_EHCI_DATA_BYTES-I9100_EHCI_STAGE_OFF)
/* Submit a control transfer: setup8 = raw 8-byte SETUP packet;
 * data_is_in/data_len describe the optional data stage (bytes already
 * staged in the slot data buffer for OUT).  With at most one
 * outstanding reservation the binding is unambiguous and this entry
 * consumes it; with TWO OR MORE it cannot know whose staged payload
 * it would send and refuses - multi-producer callers must use
 * i9100_ehci_control_on().  This anonymous path never consumes a
 * reservation: any outstanding X_RESERVED refuses it, and an
 * OUT-with-data submit additionally requires a staged payload.
 * Returns the slot id or a negative error; transfer advances via
 * i9100_ehci_poll(). */
int i9100_ehci_control(struct i9100_ehci_host *e,unsigned dev,unsigned ep,
	unsigned mps,const uint8_t setup8[8],unsigned data_is_in,
	unsigned data_len,unsigned timeout_us);
/* Identity-bound submit: `token` must be the LIVE receipt this
 * caller's reservation issued (slot + generation + owner verified
 * inside the lock).  Stale, copied-after-cancel, foreign-controller
 * or forged tokens are refused and never consume another owner's
 * staged data, slot, TDs or frames. */
int i9100_ehci_control_on(struct i9100_ehci_host *e,uint64_t token,
	unsigned dev,unsigned ep,unsigned mps,const uint8_t setup8[8],
	unsigned data_is_in,unsigned data_len,unsigned timeout_us);
int i9100_ehci_poll(struct i9100_ehci_host *e);
/* Release a reservation or cancel an in-flight transfer by slot. */
int i9100_ehci_cancel(struct i9100_ehci_host *e,unsigned slot);
/* Credentialed release: token must be the live receipt of THIS
 * controller's slot - a stale, foreign or forged token refuses with
 * OWNER and touches nothing.  A RESERVED slot releases to FREE
 * immediately.  A LINKED slot runs the real cancellation: terminal
 * verdict latch -> unlink -> attributed IAA (or quiescence proof) ->
 * DMA handback -> X_CANCELLED terminal that keeps its receipt for
 * collect(); it is never freed without the hardware debt being
 * settled.  A terminal slot refuses with STATE: its uncollected
 * result belongs to the receipt holder and cannot be freed here. */
int i9100_ehci_cancel_on(struct i9100_ehci_host *e,uint64_t token);
/* xfer outcome: state + residual + first_error (0 while LINKED).
 * Diagnostic snapshot only: a terminal state is REAPED to FREE by
 * this read, so a later i9100_ehci_data_cpu() on the slot races a
 * new reservation.  Result-collecting consumers must use
 * i9100_ehci_collect() instead. */
int i9100_ehci_xfer_status(struct i9100_ehci_host *e,unsigned slot,
	struct i9100_ehci_xsw *out);
/* Protected result collect: under the SAME lock hold, verify that
 * `token` is the exact stored receipt of this slot's transfer
 * (slot field, res_owner and res_tok all must agree), then copy the
 * terminal verdict into *verdict and the ACTUALLY DELIVERED IN
 * payload (x->received bytes - the data qTD's real byte count, 0
 * when the data stage never ran, clamped to dstcap) into dst.
 * Only then is the slot reaped to FREE - never freed-then-read.
 * A non-terminal slot (FREE/RESERVED/LINKED) refuses with STATE and
 * reaps nothing; a wrong, stale, foreign or anonymous token is
 * refused with OWNER and touches nothing.  When received>0 a NULL
 * dst or an unavailable CPU view refuses and RETAINS the terminal
 * result - the verdict is never silently dropped.  Results stay
 * collectible after close() (the buffers are CPU-owned again) but
 * never cross to another producer. */
int i9100_ehci_collect(struct i9100_ehci_host *e,uint64_t token,
	struct i9100_ehci_xsw *verdict,uint8_t *dst,unsigned dstcap,
	unsigned *dstlen);
/* Controller-consumer hold: an enumeration layer acquires a hold so
 * a close() of the controller cannot drop a consumer with transfers
 * or uncollected results in flight - close refuses BUSY while any
 * hold lives.  Acquire requires a ready controller; release always
 * succeeds for a valid object (0 when none is held). */
int i9100_ehci_consumer_acquire(struct i9100_ehci_host *e);
int i9100_ehci_consumer_release(struct i9100_ehci_host *e);
int i9100_ehci_port_status(struct i9100_ehci_host *e,unsigned port,uint32_t *out);
int i9100_ehci_port_reset(struct i9100_ehci_host *e,unsigned port);
/* Bounded variant: the WHOLE reset operation (assert pulse + PE
 * wait) must fit inside `budget_us` of real monotonic time.  A
 * frozen/backwards clock, a stuck PE or an exhausted budget is a
 * bounded TIMEOUT with the RESET line deasserted on the way out;
 * a reset that cannot complete never pretends to be ready.  The
 * classic entry keeps its original worst-case bound. */
int i9100_ehci_port_reset_budget(struct i9100_ehci_host *e,
	unsigned port,unsigned budget_us);
/* RESET-debt truth + same-owner settlement.  `debt` reports whether
 * our assert may still stand on `port` (deassert never proven);
 * `settle` issues a real deassert + readback under its own bounded
 * budget and clears the bit only on proof - a dead clock or dropped
 * write keeps the debt for a same-owner retry.  Foreign ports are
 * never touched. */
unsigned i9100_ehci_port_reset_debt(struct i9100_ehci_host *e,
	unsigned port);
int i9100_ehci_port_reset_settle(struct i9100_ehci_host *e,
	unsigned port,unsigned budget_us);
/* Physical enumeration-port grant: claim() marks `port` as owned
 * by `owner` and refuses BUSY while another principal holds it;
 * release() drops the grant only for the same owner (idempotent -
 * releasing an unheld or self-held port is a no-op, a foreign
 * owner is STATE).  Pure lock-domain state, zero register I/O. */
int i9100_ehci_enum_port_claim(struct i9100_ehci_host *e,
	unsigned port,uintptr_t owner);
int i9100_ehci_enum_port_release(struct i9100_ehci_host *e,
	unsigned port,uintptr_t owner);
/* Device-address grant on this controller's shared bus: claim()
 * marks `addr` (1..127) as owned and refuses BUSY while another
 * principal holds it - the grant outlives one failed sequence and
 * is surrendered only at the owner's close, so a live binding's
 * address can never be re-assigned to a device on another port.
 * release() drops the grant only for the same owner.  Pure
 * lock-domain state, zero register I/O. */
int i9100_ehci_enum_addr_claim(struct i9100_ehci_host *e,
	unsigned addr,uintptr_t owner);
int i9100_ehci_enum_addr_release(struct i9100_ehci_host *e,
	unsigned addr,uintptr_t owner);
/* Credentialed RESET path: identical to the public budget/settle
 * entries but carries the enumeration-port owner.  While
 * enum_port[port] is granted, only that owner may assert or
 * settle RESET on the port - the uncredentialed entries pass
 * owner 0 and are refused BUSY on a granted port BEFORE any
 * register I/O, so a raw caller can never drive device-state
 * change underneath a live enumeration. */
int i9100_ehci_enum_port_reset_budget(struct i9100_ehci_host *e,
	unsigned port,unsigned budget_us,uintptr_t owner);
int i9100_ehci_enum_port_reset_settle(struct i9100_ehci_host *e,
	unsigned port,unsigned budget_us,uintptr_t owner);
/* Engine-idle probe for the DMA guard: returns 0 only when the HC
 * provably cannot touch the given buffer (desc = pool, data = slot).
 * This is the only legitimate is_idle source for the bound buffers. */
int i9100_ehci_dma_idle(struct i9100_ehci_host *e,unsigned which,unsigned slot);
#define I9100_EHCI_IDLE_DESC 0U
#define I9100_EHCI_IDLE_DATA 1U
int i9100_ehci_status(struct i9100_ehci_host *e,struct i9100_ehci_status *out);
int i9100_ehci_close(struct i9100_ehci_host *e);

/* ---- generic high-speed bulk endpoints (additive, still
 * default-OFF): a bounded registry of owner-scoped endpoint
 * registrations.  Registration is by an upper-layer device
 * key/generation pair (a future broker supplies it - this layer
 * never enumerates), devaddr 1..127, endpoint 1..15, IN or OUT,
 * HS MPS 512.  The returned opaque handle encodes controller
 * incarnation + registration generation + slot index; stale,
 * foreign or forged handles are refused, never aliased.  A live
 * registration pins the controller like a consumer hold: close()
 * retains while any is registered, and endpoint close refuses
 * while its receipts/transfers are still owed - failed close
 * keeps the registration and the borrow. */
#define I9100_EHCI_EP_MAGIC 0xEB6BULL
#define I9100_EHCI_EP_GEN_MAX 0xffffffU
#define I9100_EHCI_EP_TOKEN(e,idx,gen) \
	((I9100_EHCI_EP_MAGIC<<48)| \
	 ((uint64_t)((e)->incarnation&0xffffU)<<32)| \
	 ((uint64_t)((gen)&I9100_EHCI_EP_GEN_MAX)<<8)|(uint64_t)(idx))
struct i9100_ehci_ep_status {
	unsigned registered,live,halted,dt,dt_known;
	unsigned dev,ep,dir,mps,dev_gen;
	uint64_t dev_key;
	uintptr_t owner;
};
/* Register a bulk endpoint.  Fresh registrations start DATA0 with
 * the toggle marked known (a never-used pipe has no proven state
 * to recover).  An identical live (dev_key,dev_gen,dev,ep,dir)
 * registration is a duplicate and refuses. */
int i9100_ehci_ep_open(struct i9100_ehci_host *e,uint64_t dev_key,
	unsigned dev_gen,unsigned dev,unsigned ep,unsigned dir,
	unsigned mps,uintptr_t owner,uint64_t *handle);
/* Snapshot of one registration (handle-verified). */
int i9100_ehci_ep_status(struct i9100_ehci_host *e,uint64_t handle,
	struct i9100_ehci_ep_status *out);
/* Device-binding invalidation for a future broker: every
 * registration carrying `dev_key` stops admitting NEW bulk
 * submits (live -> 0) but keeps its owner, receipts and cleanup
 * rights - retired-path APIs stay legal until the owner collects
 * and closes. */
int i9100_ehci_ep_invalidate(struct i9100_ehci_host *e,
	uint64_t dev_key);
/* Owner-verified close: refuses while the endpoint still owns an
 * in-flight transfer or an uncollected result, and a failed close
 * keeps the registration (and its controller pin) intact. */
int i9100_ehci_ep_close(struct i9100_ehci_host *e,uint64_t handle,
	uintptr_t owner);
/* Credentialed bulk submit on a live reservation: `receipt` is
 * the slot receipt from i9100_ehci_reserve (payload staged via
 * i9100_ehci_payload for OUT), `ep_handle` the live endpoint.
 * Direction comes from the endpoint registration: IN requests
 * must be an MPS multiple (1..3584; zero-length IN is refused),
 * OUT takes the staged length (1..3840; a zero-length OUT is a
 * single zero packet).  Chains are PID data only - no SETUP or
 * STATUS stage - on a DTC=0 QH whose overlay toggle is seeded
 * from the endpoint's proven state and whose final toggle is
 * read back after quiesce/IAA into that same state. */
#define I9100_EHCI_BULK_ZLP 1U /* OUT only: append one zero-length
	* data qTD when the non-empty staged length is a multiple
	* of MPS (vendor URB_ZERO_PACKET semantics); a non-multiple
	* length never appends, and a zero-length OUT transfer is
	* itself the single zero packet. */
int i9100_ehci_bulk_on(struct i9100_ehci_host *e,uint64_t receipt,
	uint64_t ep_handle,unsigned data_len,unsigned flags,
	unsigned timeout_us);
/* Endpoint-halt recovery through the REAL control path: submits
 * CLEAR_FEATURE(ENDPOINT_HALT) for this endpoint on EP0 as a
 * credentialed control transfer (the receipt stays the caller's
 * to collect).  Only when that transfer's status stage lands
 * DONE does the endpoint's toggle reset to DATA0 and the halt
 * clear - a failed or stalled request changes nothing and is
 * never retried implicitly. */
int i9100_ehci_ep_clear_halt(struct i9100_ehci_host *e,
	uint64_t receipt,uint64_t ep_handle,unsigned timeout_us);

#ifdef __cplusplus
}
#endif
#endif
