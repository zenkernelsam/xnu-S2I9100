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
	struct i9100_usb_enum_result r;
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
 * owner to retry. */
int i9100_usb_enum_close(struct i9100_usb_enum *en);

#ifdef __cplusplus
}
#endif
#endif
