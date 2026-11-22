#ifndef I9100_USB_PHY_SHARED_H
#define I9100_USB_PHY_SHARED_H
/* Shared USB-PHY domain provider for Exynos4210 (i9100): ONE serializing
 * instance owned by the real registered participants - the CDC device
 * path (pexpert/arm/i9100_usbcdc.c whole-word PHYPWR/PHYCLK/RSTCON
 * writes) and the HSIC host layer (i9100_hsic_host RMW transactions).
 *
 * Lease model: the provider issues identity into a LONG-LIVED slot the
 * client owns (e.g. &h->lease) - address = the slot itself, owner = the
 * registered actor, generation = a root counter bumped per grant.  A
 * client identity is the provider-registered actor, never an arbitrary
 * uintptr.  claim/validate/release are strictly non-blocking (try-lock
 * only): MCT/CDC IRQ-context callers get BUSY and count the defer; they
 * never sleep, never wait on a lock, never spin recursively.  A logical
 * transaction may span several concrete MMIO steps - grant, admit and
 * the last shared write are all qualified against the SAME held lease.
 *
 * Clock gates are refcounted leases per actor: usbotg is shared with
 * the CDC path (multiple concurrent holders), usbhost is the EHCI gate.
 * The first acquire arms the gate; the LAST release restores the gate
 * value the provider sampled at registration (a firmware-inherited "on"
 * is preserved, never forced off).  Root close first blocks new actors/
 * transactions and reports BUSY while any actor hold, transaction or
 * clock lease is still live. */
#include <stdint.h>
#include "i9100_hsic_host.h" /* shared I9100_HSIC_* error codes */
#ifdef __cplusplus
extern "C" {
#endif

enum i9100_uphy_client { I9100_UPHY_CLIENT_CDC=1,
	I9100_UPHY_CLIENT_HSIC=2 };
enum i9100_uphy_clock { I9100_UPHY_CLK_USBHOST=0,
	I9100_UPHY_CLK_USBOTG=1, I9100_UPHY_CLK_COUNT=2 };

/* Long-lived lease object owned by the client; the provider writes
 * identity into it at claim().  address == the slot's own address. */
struct i9100_usb_phy_lease {
	unsigned active,generation;
	uintptr_t owner,address;
};

/* Participant ops (what the provider hands each actor).  The actor
 * token is the provider-registered identity - call sites hand their
 * actor pointer, not raw provider state. */
struct i9100_usb_phy_ops {
	int (*claim)(void *actor,struct i9100_usb_phy_lease *slot);
	int (*validate)(void *actor,const struct i9100_usb_phy_lease *lease);
	int (*release)(void *actor,struct i9100_usb_phy_lease *lease);
};
struct i9100_usb_phy_clock_ops {
	int (*acquire)(void *actor,unsigned which);
	/* check(): 0 = held AND gate proven on; STATE = held but the gate
	 * reads deasserted; IO = the gate cell is unreadable.  An
	 * unregistered/not-held actor answers OWNER. */
	int (*check)(void *actor,unsigned which);
	int (*release)(void *actor,unsigned which);
	/* refs(): the provider's exact live refcount for `which` held by
	 * actors OTHER than the caller - the real "peer owns this domain"
	 * fact a participant needs before touching a COMMON field (e.g.
	 * the shared CLKSEL).  The caller's own holds are excluded, so a
	 * participant that legitimately holds the domain itself (the
	 * usbotg PHY-access clock is shared) still sees only the peer
	 * count; ARGUMENT on a bad clock id, OWNER on an unregistered
	 * actor, BUSY while the provider gate cannot be taken.  The answer
	 * is a non-negative refcount, never a fabricated boolean. */
	int (*refs)(void *actor,unsigned which);
};
extern const struct i9100_usb_phy_ops i9100_usb_phy_shared_txn;
extern const struct i9100_usb_phy_clock_ops i9100_usb_phy_shared_clk;

/* Provider io: injected machine-level primitives.  lock() is a TRY lock
 * (0 = taken, nonzero = busy/none) that must work with interrupts masked
 * (CDC/MCT callers); gate_read/gate_set hit the real CMU FSYS gate cell
 * in production or the model in tests.  Gate ops use exact-bit semantics
 * (bit index in `which` maps to the vendor bit): gate_read returns 0 or
 * 1 for a proven state and >=2 (e.g. an all-ones word) for an UNREADABLE
 * cell - an unprovable bit is a fault, never a silent "on".  irq_status
 * is an optional read-only GIC/registry admission for the EHCI line:
 * 0 = quiet, >0 = busy/foreign, <0 = unreadable (callers see the exact
 * code propagated); NULL means the platform never bound admission
 * evidence and the query answers NOT_READY instead of pretending
 * silence. */
struct i9100_usb_phy_root_io {
	void *cookie;
	int (*lock)(void *cookie); void (*unlock)(void *cookie);
	uint64_t (*now_ns)(void *cookie);
	uint32_t (*gate_read)(void *cookie,unsigned which);
	void (*gate_set)(void *cookie,unsigned which,unsigned on);
	int (*irq_status)(void *cookie);
};

struct i9100_usb_phy_actor {
	uintptr_t self,root;
	uintptr_t reg_self; /* the identity registered at actor_add */
	unsigned client,live;
	unsigned clock_held[I9100_UPHY_CLK_COUNT];
};
struct i9100_usb_phy_root {
	uintptr_t self;
	struct i9100_usb_phy_root_io io;
	unsigned live,closing,generation;
	struct i9100_usb_phy_lease *txn;
	uintptr_t txn_owner;
	unsigned actors,deferred;
	uintptr_t actor_ids[4];  /* registered self identities (dup refuse) */
	uintptr_t actor_slots[4];/* the actual registered actor objects */
	/* Per-gate: refcount, armed-by-us flag and the firmware value
	 * sampled at first registration (restored on the last release). */
	unsigned gate_ref[I9100_UPHY_CLK_COUNT];
	uint32_t gate_home[I9100_UPHY_CLK_COUNT];
};

int i9100_usb_phy_root_init(struct i9100_usb_phy_root *r,
	const struct i9100_usb_phy_root_io *io);
int i9100_usb_phy_actor_add(struct i9100_usb_phy_root *r,unsigned client,
	uintptr_t self,struct i9100_usb_phy_actor *actor);
/* actor must be a LIVE registered slot; `self` must match the actor's
 * registered identity (duplicate/foreign owners refused). */
int i9100_usb_phy_actor_del(struct i9100_usb_phy_root *r,
	struct i9100_usb_phy_actor *actor);
/* Close blocks new actors/transactions first; BUSY while any actor,
 * txn or clock lease is live.  On success the root is a tombstone. */
int i9100_usb_phy_root_close(struct i9100_usb_phy_root *r);
unsigned i9100_usb_phy_root_deferred(const struct i9100_usb_phy_root *r);
#ifdef __cplusplus
}
#endif
#endif
