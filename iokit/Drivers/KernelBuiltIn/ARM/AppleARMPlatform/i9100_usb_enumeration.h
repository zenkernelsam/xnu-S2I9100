/* SPDX-License-Identifier: BSD-2-Clause */
/* Default-OFF USB enumeration consumer for the i9100 EHCI control
 * core.  This module is a BORROWING consumer: it holds a consumer
 * lease on an already-enabled i9100_ehci_host (close of the
 * controller refuses while the lease lives), drives the real
 * reservation/receipt/collect interfaces and runs a bounded
 * standard enumeration sequence against ONE physical HSIC port:
 *
 *   PORTSC qualify (CCS + !OC + EHCI owner) -> real port reset ->
 *   address0 MPS64 GET_DESCRIPTOR(device,8) -> GET_DESCRIPTOR(18)
 *   -> SET_ADDRESS -> >=2ms settle -> device-18B @new addr ->
 *   GET_DESCRIPTOR(config header 9B) -> GET_DESCRIPTOR(full
 *   wTotalLength, bounded) -> parse/validate -> policy configure
 *   -> optional strings (independent failure, never faked).
 *
 * VID/PID classes (including modem boot 058b:0041 and maintenance
 * CDC 0525:a4a7) are RECORDED for the layer above - this module
 * never refuses, downloads firmware to, or issues CP service to any
 * device.  A configuration is SET_CONFIGURATIONed only when the
 * descriptor set parses as complete and structurally safe.
 * Default OFF, no self-registration, no bulk/interrupt/IRQ. */
#ifndef I9100_USB_ENUMERATION_H
#define I9100_USB_ENUMERATION_H
#include "i9100_ehci_host.h"
#include "i9100_modem_sipc4.h"
#ifdef __cplusplus
extern "C" {
#endif

enum i9100_usb_enum_error {
	I9100_ENUM_ARGUMENT = -990,
	I9100_ENUM_STATE    = -991,
	I9100_ENUM_NO_DEVICE= -992, /* no device connect-qualified */
	I9100_ENUM_OVERCURRENT=-993,/* OC/OCC on the port */
	I9100_ENUM_NO_CONFIG= -994, /* descriptor set unusable/unsafe */
	I9100_ENUM_REFUSED  = -995, /* policy: do not configure */
	I9100_ENUM_PARSE    = -996, /* descriptor boundary violation */
};

enum i9100_usb_enum_phase {
	I9100_ENUM_IDLE=0,
	I9100_ENUM_PORT,     /* PORTSC qualify */
	I9100_ENUM_RESET,    /* real reset + PE proof */
	I9100_ENUM_DEV8,     /* device desc first 8B @addr0 */
	I9100_ENUM_SETADDR,  /* SET_ADDRESS + settle */
	I9100_ENUM_DEV18,    /* device desc 18B @new address */
	I9100_ENUM_CFGHDR,   /* config header 9B */
	I9100_ENUM_CFGFULL,  /* full config wTotalLength */
	I9100_ENUM_WALK,     /* descriptor walk/validation */
	I9100_ENUM_STRINGS,  /* optional lang/product */
	I9100_ENUM_CONFIGURE,/* SET_CONFIGURATION */
	I9100_ENUM_DONE,
	I9100_ENUM_FAILED,
};

enum i9100_usb_enum_profile {
	I9100_ENUM_PROF_NONE=0,
	I9100_ENUM_PROF_NORMAL, /* XMM6260 main 1519:0020 */
	I9100_ENUM_PROF_BOOT,   /* XMM6260 IMC boot 058b:0041 */
	I9100_ENUM_PROF_MAINT,  /* maintenance CDC 0525:a4a7 */
	I9100_ENUM_PROF_UNKNOWN,
};

#define I9100_ENUM_CFG_CAP    512U   /* raw config blob bound */
#define I9100_ENUM_STR_CAP    64U
#define I9100_ENUM_MAX_EP     16U
#define I9100_ENUM_MAX_INTF   8U
#define I9100_ENUM_SETTLE_US  2000U  /* >=2ms address settle */
#define I9100_ENUM_RESET_US   55000U /* ~50ms reset + margin */
#define I9100_ENUM_XFER_US    50000U /* per-control budget */

/* Parsed endpoint/interface view (bounds-verified, never aliases
 * DMA memory).  Interfaces are recorded PER DESCRIPTOR - an
 * (number,alt) pair is unique by construction; endpoints carry the
 * alternate they belong to so a legal alt0/alt1 endpoint reuse is
 * representable while an active-alternate conflict still refuses. */
struct i9100_usb_enum_ep {
	uint8_t addr,attr;uint16_t mps;uint8_t intf,alt;
};
struct i9100_usb_enum_intf {
	uint8_t number,alt,class_,sub,proto,num_eps;
};
struct i9100_usb_enum_result {
	unsigned phase;          /* terminal phase */
	unsigned fail_phase;     /* phase that latched `error` */
	int error;               /* first SUBJECT error (0 on DONE) */
	uint8_t address;         /* effective device address */
	uint16_t vid,pid;        /* recorded - classification is up */
	unsigned profile;        /* enum i9100_usb_enum_profile */
	uint8_t dev_desc[18];    /* full device descriptor */
	unsigned dev_desc_len;
	uint8_t cfg_raw[I9100_ENUM_CFG_CAP]; /* full config set */
	unsigned cfg_len;
	uint8_t cfg_value;       /* chosen bConfigurationValue */
	unsigned n_intf;
	struct i9100_usb_enum_intf intf[I9100_ENUM_MAX_INTF];
	unsigned n_ep;
	struct i9100_usb_enum_ep ep[I9100_ENUM_MAX_EP];
	unsigned cdc_union_present; /* CS_INTERFACE UNION count */
	uint8_t cdc_data_intf;   /* first UNION bSlaveInterface0 */
	unsigned configured;     /* SET_CONFIGURATION status landed */
	/* real XMM6260 three-pipe profile: bound and cached BEFORE any
	 * SET_CONFIGURATION - a VID/PID match alone never configures */
	struct i9100_xmm_profile xmm;
	unsigned xmm_ok;
	/* optional strings: independent - a failure only marks them.
	 * str_lang holds the device-advertised LANGID table up to
	 * STR_CAP: the bounded header read proves the real bLength,
	 * then the full table is fetched at that real length. */
	unsigned str_lang_len;
	uint8_t str_lang[I9100_ENUM_STR_CAP];
	uint16_t str_langid;     /* LANGID the device advertises */
	unsigned str_product_len;
	uint8_t str_product[I9100_ENUM_STR_CAP];
	int str_error;           /* 0 = strings collected */
};

struct i9100_usb_enum_io {
	void *cookie;
	int (*lock)(void *cookie);   /* consumer serialization */
	void (*unlock)(void *cookie);
	uint64_t (*now_ns)(void *cookie);
	void (*delay_us)(void *cookie,unsigned us);
};

struct i9100_usb_enum {
	uintptr_t self;
	struct i9100_ehci_host *ehci; /* borrowed, consumer-held */
	struct i9100_usb_enum_io io;
	unsigned initialized,closed,enabled;
	unsigned held;               /* consumer lease on ehci */
	unsigned running;            /* an enumerate() is active */
	uint64_t tok;                /* in-flight reservation receipt */
	int slot;                    /* in-flight slot or -1 */
	int cleanup_error;           /* last failed cleanup attempt */
	int debt_port;               /* port this object may owe a RESET
	                              * deassert on (-1 = none) */
	uint64_t deadline_ns;
	/* Device lifetime: `dev_key` is THIS enumerator's own issued
	 * identity (never a caller-supplied value); `device_epoch`
	 * advances each time a SET_CONFIGURATION status actually
	 * lands, so a re-enumerated device cannot alias the previous
	 * generation's credentials; `device_valid` is the live binding
	 * flag cleared before anything that changes device state;
	 * `children` is the enumerator's OWN child-hold count (the
	 * device broker pins it here - distinct from the EHCI
	 * consumer lease in `held`). */
	uint64_t dev_key;
	unsigned device_epoch;
	unsigned device_valid;
	unsigned children;
	/* `workers` is the transitory work-lease count: a consumer's
	 * binding check and its real HC publish are serialized against
	 * invalidate/re-enumerate inside THIS lock domain (lease
	 * granted only for a live binding+epoch).  `claimed_port` is
	 * the physical port grant taken on the controller (-1 none) -
	 * a second EN object on the same wire port is refused before
	 * it can write RESET.  `claimed_addr` is the controller-wide
	 * device-address grant (-1 none): every port shares the bus,
	 * so the configured address is exclusive on ANY port. */
	unsigned workers;
	int claimed_port;
	int claimed_addr;
	/* `closing` is the one-way terminal-lifecycle gate: set
	 * inside the EN lock hold the instant i9100_usb_enum_close
	 * passes its admission check and begins releasing identity
	 * (receipt, RESET debt, address, port, consumer lease).  A
	 * close that fails halfway leaves a partially released
	 * object - with closing set it can never bind, hold
	 * children, lease workers or re-enumerate; only a same-owner
	 * close retry may finish it.  The early children/workers
	 * BUSY never sets it, so a refused close with nothing
	 * released keeps the live binding fully usable. */
	unsigned closing;
	/* Protocol quarantine seal - the SESSION-domain atomic
	 * gate: a framed-protocol consumer (SIPC4 transport) that
	 * observes a truncated OUT stream publishes it here with
	 * ONE atomic word write that no lock can refuse, so the
	 * admission door closes even while every deeper lock is
	 * contended.  The word may only ever be written with the
	 * CURRENT device_epoch - the protocol_seal entry refuses
	 * any supplied generation that does not equal the live
	 * epoch, so a stale/closed credential or a future value can
	 * neither demote it nor pre-seal an unrelated session, and
	 * it can never be bypassed by a new broker, transport or
	 * child instance on the SAME epoch.  The word is a
	 * monotone high-water mark: every committed CAS strictly
	 * increases it toward the live epoch, and the credential
	 * is re-proven inside the same loop iteration that
	 * publishes, so no delayed CAS can ever land a stale
	 * value over a newer sealed epoch.  Only an explicit new
	 * qualified session restores: a really landed
	 * SET_CONFIGURATION advances device_epoch, so a stale seal
	 * stops matching the live epoch automatically - there is
	 * no clear, reset, re-enumerate or field overwrite done on
	 * behalf of the seal itself.  Both proto_seal and
	 * device_epoch are accessed ONLY through __atomic builtins
	 * (acquire loads, ACQ_REL CAS, release epoch store) - one
	 * shared synchronization discipline for the lock-free
	 * writer, the lock-free reader and every in-lock check;
	 * no volatile, no plain word. */
	unsigned proto_seal;
	struct i9100_usb_enum_result r;
};

/* Snapshot of the live device binding a broker may trust: `valid`
 * is set ONLY when the enumeration really completed with a landed
 * configuration and the XMM three-pipe profile - every field is
 * copied out of the real result cache, never fabricated. */
struct i9100_usb_enum_binding {
	unsigned valid;
	uint64_t dev_key;
	unsigned dev_gen;      /* == device_epoch at snapshot */
	uint8_t address;
	uint16_t vid,pid;
	unsigned profile;
	struct i9100_xmm_profile xmm;
};

/* Attach: `enabled!=1` performs a full disabled attach (no consumer
 * lease, no port I/O) - the object stays diagnosable and safely
 * closeable.  A ready enabled attach takes the consumer hold. */
int i9100_usb_enum_init(struct i9100_usb_enum *en,int enabled,
	struct i9100_ehci_host *ehci,const struct i9100_usb_enum_io *io);
/* Bounded synchronous enumeration on physical port index `port`
 * (vendor CP port = index 1).  Drives reserve->payload->control_on->
 * poll->collect with real receipts only; every transfer is bounded
 * by its own budget and `deadline_us` bounds the whole sequence.
 * Result lands in en->r either way (error is latched, no fake). */
int i9100_usb_enumerate(struct i9100_usb_enum *en,unsigned port,
	unsigned deadline_us);
/* Stop the in-flight sequence: only THIS consumer's reservation is
 * cancelled (receipt-bound); foreign producers are untouched. */
int i9100_usb_enum_cancel(struct i9100_usb_enum *en);
/* Close: cancel own in-flight transfer, release the consumer lease.
 * Safe to repeat; a failed cleanup keeps the object for the same
 * owner to retry.  A live child hold (device broker) refuses the
 * close - the broker must fully unbind first. */
int i9100_usb_enum_close(struct i9100_usb_enum *en);

/* Read the REAL configured-device cache: `out->valid` only when a
 * DONE sequence landed SET_CONFIGURATION on a NORMAL-profile
 * device with a proven XMM three-pipe cache and the binding was
 * not invalidated.  Callers never pass identity in - the result
 * cache is the only source. */
int i9100_usb_enum_binding(struct i9100_usb_enum *en,
	struct i9100_usb_enum_binding *out);
/* The enumerator's own child hold (device broker): while held,
 * enumerate() and close() refuse with BUSY - no reset/re-
 * configuration and no free of the EN/EHCI while a broker uses
 * the binding.  Independent of the EHCI consumer lease. */
int i9100_usb_enum_child_hold(struct i9100_usb_enum *en);
int i9100_usb_enum_child_release(struct i9100_usb_enum *en);
/* Ordered first half of any device-state change: drop the live
 * binding flag so nothing new binds/submits on the stale epoch.
 * Old credentials keep their settlement rights - this flag only
 * closes the door on NEW work.  Idempotent. */
int i9100_usb_enum_invalidate(struct i9100_usb_enum *en);
/* Qualification work lease: work_begin() takes the EN lock AND
 * KEEPS IT - the lease IS that ordered hold.  Under it the call
 * verifies the binding is live and still (dev_key,dev_gen), then
 * pins one worker; a concurrent invalidate/re-enumerate/close
 * cannot even enter the lock domain until work_end().  The
 * caller's subsequent real HC publish therefore runs inside the
 * same lock hold that proved the binding - the release is the
 * unconditional unlock in work_end(), which cannot be refused
 * and can never be lost.  Old-owner settlement
 * (collect/cancel/status/close) does NOT need the lease. */
int i9100_usb_enum_work_begin(struct i9100_usb_enum *en,
	uint64_t dev_key,unsigned dev_gen);
int i9100_usb_enum_work_end(struct i9100_usb_enum *en);

/* Protocol quarantine seal (see `proto_seal` above): publish
 * the sealed session epoch with one unconditional atomic word
 * transition - NO lock is taken, so the gate lands even when
 * every deeper lock is refused.  The supplied dev_gen MUST
 * equal the live device_epoch or the call refuses with
 * I9100_ENUM_STATE: stale, closed, zero and future
 * credentials can never unseal the live gate or pre-seal an
 * unrelated epoch; same-epoch sealing is idempotent.  A seal
 * that lands after a caller's B+EN lease was already granted
 * still refuses the NEXT admission - the in-flight unit of
 * work keeps its settlement rights and completes.
 * `sealed` reports whether the LIVE session epoch is the
 * sealed one; callers wanting authority check it inside
 * their own lock domain.  Neither API performs any teardown,
 * clear, reset or re-enumeration - settlement rights of old
 * credentials are untouched, and only a genuinely new
 * qualified session (device_epoch advancing on a landed
 * SET_CONFIGURATION, saturating at ~0U instead of wrapping)
 * restores admission. */
int i9100_usb_enum_protocol_seal(struct i9100_usb_enum *en,
	unsigned dev_gen);
int i9100_usb_enum_protocol_sealed(struct i9100_usb_enum *en);

#ifdef __cplusplus
}
#endif
#endif
