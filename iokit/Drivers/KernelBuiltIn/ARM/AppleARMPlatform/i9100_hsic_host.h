#ifndef I9100_HSIC_HOST_H
#define I9100_HSIC_HOST_H
/* Exynos4210 HSIC host resource layer for the XMM6260 link (EHCI port2/HSIC0).
 * Vendor basis (a0346556 fixed tree):
 *  - dev-ehci.c: EHCI mem 0x12580000 SZ_256, IRQ_USB_HOST=SPI70 -> GIC ID 102
 *  - regs-usb-phy.h + regs-usb-phy-4210.h: PHY file 0x125B0000
 *      PHYPWR+0: PHY0[5:0] device, PHY1_STD[8:6], HSIC0[10:9], HSIC1[12:11]
 *      PHYCLK+4: CLKSEL[1:0] (24M=3), PHY0_COMMON_ON_N bit4, PHY1_COMMON_ON_N bit7
 *      RSTCON+8: PHY0[2:0], PHY1_SWRST_MASK 0x7<<3, HOST_LINK_PORT_SWRST 0xf<<6
 *      PHY1CON+0x34 FPENABLEN bit0
 *  - regs-pmu-4210.h: S5P_USBOTG_PHY_CONTROL +0x704 (device/CDC),
 *      S5P_USBHOST_PHY_CONTROL +0x708 (host)
 *  - clock-exynos4.c: "usbhost" CLKGATE_IP_FSYS 0x0C940 bit12 (EHCI)
 *      "usbotg" bit13 - on 4210 the vendor exynos_usb_phy_clock_enable()
 *      uses usbotg as the PHY REGISTER-ACCESS clock (setup-usb-phy.c);
 *      it is shared with the CDC device path, never owned exclusively
 *  - setup-usb-phy.c: ETC6PUD GPIO2(0x11000000)+0x228, XuhostOVERCUR bits[15:14]
 *  - regs-usb-host.h: INSNREG00 = ehci_base+0x90, ENA_DMA_INCR 0xf<<22
 * All PHYPWR/PHYCLK/RSTCON writes of the device CDC path
 * (pexpert/arm/i9100_usbcdc.c: whole-word 0x1f80/3/1/0) are a SHARED domain:
 * this module may only touch them while an explicit injectable provider
 * lease proves serialization.  Reachability is per-domain: the EHCI block
 * sits behind the "usbhost" gate, the PHY regfile behind the usbotg
 * PHY-access clock.  PMU 0x708 is the ANALOG host-power switch only -
 * the vendor host init reads PHYPWR while PMU 0x708 is still off, so
 * PMU off must never be treated as "register file unreachable".  Every
 * read/write is issued only while the matching clock lease is held and
 * its check() confirms it.  Default OFF, no IRQ arming, no schedule run.
 *
 * Callback convention (uniform with the rest of the project): every
 * function pointer returns 0 on success; nonzero is an error code (the
 * I9100_HSIC_* values are preferred but any nonzero is honoured).  The
 * "check"-style callbacks follow the same rule:
 *   shared->validate: 0 = the lease object is the live provider lease.
 *   clock_check:      0 = the usbhost clock gate is still held and on.
 *   irq_in_use:       0 = no IRQ owner is currently borrowed.
 * claim() fills *out with the provider lease object.  On a partial claim
 * failure the provider may still have filled a valid lease (out->active,
 * out->owner, out->generation): the module keeps that lease as a cleanup
 * obligation instead of dropping it.  A validate() error means the module
 * may not issue IO - it does NOT mean the lease is released: the held
 * lease, its owner and generation are retained until an explicit
 * release() reports them back to the provider. */
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum i9100_hsic_error { I9100_HSIC_ARGUMENT=-940,I9100_HSIC_DISABLED=-941,
	I9100_HSIC_BUSY=-942,I9100_HSIC_IO=-943,I9100_HSIC_TIMEOUT=-944,
	I9100_HSIC_OWNER=-945,I9100_HSIC_STATE=-946,I9100_HSIC_NOT_READY=-947 };
enum i9100_hsic_state { I9100_HSIC_OFF=0,I9100_HSIC_ACTIVE=1,
	I9100_HSIC_FAILED=2,I9100_HSIC_CLOSING=3 };

/* Register windows supplied by the caller/native adapter. */
enum i9100_hsic_window { I9100_HSIC_EHCI=0,I9100_HSIC_PHY=1,
	I9100_HSIC_PMU=2,I9100_HSIC_GPIO2=3,I9100_HSIC_WCOUNT=4 };
#define I9100_HSIC_EHCI_PA	0x12580000U	/* +0x100 */
#define I9100_HSIC_PHY_PA	0x125B0000U	/* PHY regfile */
#define I9100_HSIC_PMU_PA	0x10020000U	/* +0x708 used */
#define I9100_HSIC_GPIO2_PA	0x11000000U	/* ETC6PUD +0x228 */

#define I9100_HSIC_PHYPWR	0x00U
#define I9100_HSIC_PHYCLK	0x04U
#define I9100_HSIC_RSTCON	0x08U
#define I9100_HSIC_PHY1CON	0x34U
#define I9100_HSIC_PMU_HOST	0x708U
#define I9100_HSIC_ETC6PUD	0x228U

#define I9100_HSIC_STD_MASK	(0x7U<<6)	/* PHY1 STD sleep/pd/suspend */
#define I9100_HSIC_HSIC0_MASK	(0x3U<<9)	/* HSIC0 sleep/force_suspend */
#define I9100_HSIC_HSIC1_MASK	(0x3U<<11)	/* HSIC1 sleep/force_suspend */
#define I9100_HSIC_HOST_MASK	(I9100_HSIC_STD_MASK|I9100_HSIC_HSIC0_MASK|I9100_HSIC_HSIC1_MASK)
#define I9100_HSIC_STD_APD	(1U<<7)		/* host-phy-is-on probe bit */
#define I9100_HSIC_CLKSEL_MASK	0x3U
#define I9100_HSIC_CLKSEL_24M	0x3U
#define I9100_HSIC_P1_COMMON_N	(1U<<7)
#define I9100_HSIC_LINK_SWRST	(0xfU<<6)
#define I9100_HSIC_PHY1_SWRST	(0x7U<<3)
#define I9100_HSIC_FPENABLEN	(1U<<0)
#define I9100_HSIC_OVERCUR_MASK	(0x3U<<14)	/* ETC6PUD[15:14] pull-up */
#define I9100_HSIC_INSNREG00	0x90U
#define I9100_HSIC_ENA_DMA_INCR	(0xfU<<22)

/* EHCI operational qualification (offset = caplength byte of cap reg).
 * Vendor waits <=200x1us for the powered capability word. */
#define I9100_HSIC_USBCMD	0x00U
#define I9100_HSIC_USBSTS	0x04U
#define I9100_HSIC_CMD_RUN	(1U<<0)
#define I9100_HSIC_CMD_RESET	(1U<<1)
#define I9100_HSIC_CMD_PSE	(1U<<4)
#define I9100_HSIC_CMD_ASE	(1U<<5)
#define I9100_HSIC_CMD_ACTIVE	(I9100_HSIC_CMD_RUN|I9100_HSIC_CMD_RESET|\
	I9100_HSIC_CMD_PSE|I9100_HSIC_CMD_ASE)
#define I9100_HSIC_STS_HCH	(1U<<12)
#define I9100_HSIC_STS_PSS	(1U<<14)
#define I9100_HSIC_STS_ASS	(1U<<15)
#define I9100_HSIC_HCIVERSION	0x0100U	/* EHCI 1.0 only */
#define I9100_HSIC_MIN_PORTS	3U	/* total PORTSC capability is 3 */
/* Vendor CP_PORT=2 selects port_status[CP_PORT-1]: the modem is array
 * index 1 - numbering and index must not be conflated. */
#define I9100_HSIC_MODEM_PORT	1U
#define I9100_HSIC_CHILD_MAX	4U
/* Engineering bound: vendor delays are 10+80us, the power-on probe is
 * bounded by 200us; the whole shared transaction must finish inside this
 * budget or the sequence is treated as a stalled clock/IO fault. */
#define I9100_HSIC_TXN_BUDGET_NS (10ULL*1000*1000ULL) /* 10 ms */

/* Explicit injectable shared-domain lease, issued by the real shared
 * USB-PHY provider (i9100_usb_phy_shared) or an equivalent model.  The
 * provider writes identity directly into the caller's LONG-LIVED slot
 * (&h->lease) - address = the slot itself, owner = the registered
 * participant actor, generation = the provider grant counter.  Lease
 * identity is therefore address-anchored and non-copyable. */
struct i9100_hsic_shared_lease { unsigned active,generation;
	uintptr_t owner,address; };
struct i9100_hsic_shared_ops {
	int (*claim)(void *actor,struct i9100_hsic_shared_lease *slot);
	int (*validate)(void *actor,const struct i9100_hsic_shared_lease *lease);
	int (*release)(void *actor,struct i9100_hsic_shared_lease *lease);
};

struct i9100_hsic_host_io {
	void *cookie;
	int (*lock)(void *cookie); void (*unlock)(void *cookie);
	uint64_t (*now_ns)(void *cookie); void (*delay_us)(void *cookie,unsigned us);
	uint32_t (*read32)(void *cookie,unsigned window,unsigned offset);
	void (*write32)(void *cookie,unsigned window,unsigned offset,uint32_t value);
	const struct i9100_hsic_shared_ops *shared; void *shared_cookie;
	/* Clock leases: `clock_*` is the CMU usbhost gate for the EHCI
	 * block, `phy_*` is the usbotg PHY-access clock for the shared PHY
	 * register file (shared with the CDC device path - acquire/release
	 * are a refcount-style lease, not exclusive ownership).  Both are
	 * required for enable()/close() plus the IRQ-owner probe: missing
	 * callbacks -> NOT_READY with zero writes and zero gated-domain
	 * reads.  PMU 0x708 is only the analog host-power switch; it is a
	 * plain register, never an access gate. */
	int (*clock_acquire)(void *cookie); int (*clock_release)(void *cookie);
	int (*clock_check)(void *cookie);
	int (*phy_acquire)(void *cookie); int (*phy_release)(void *cookie);
	int (*phy_check)(void *cookie);
	/* phy_refs(cookie): the usbotg-domain refcount held by actors OTHER
	 * than the caller - the real "a peer device is running on the shared
	 * PHY" fact.  Required before touching the COMMON CLKSEL field: a
	 * conflicting select under a live peer is refused outright (the
	 * host never reprograms a peer's running frequency), a matching
	 * select coexists freely, and a close/restore never writes the
	 * common select bits a peer is using.  A negative return is an
	 * honest "unprovable" verdict; NULL means the peer fact cannot be
	 * established and the shared-write path refuses qualification. */
	int (*phy_refs)(void *cookie);
	int (*irq_in_use)(void *cookie); /* 0 = no IRQ owner borrowed */
};

struct i9100_hsic_host {
	uintptr_t self; unsigned initialized,enabled,configured,closing,fault;
	unsigned closed; /* tombstone: close() succeeded, object may be freed */
	unsigned state,generation;
	struct i9100_hsic_host_io io;
	struct i9100_hsic_shared_lease lease;
	int error,cleanup_error;
	/* Per-field accounting: saved = foreign pre-state captured lazily at
	 * the first write (a pre-write read while the access clock is not
	 * yet held is a gated access, not real state), wrt = last value we
	 * attempted to write.
	 * modified = fields still differing from saved and owed a restore
	 *   (and therefore still subject to drift qualification, shared and
	 *   own-window alike);
	 * tracked = shared-domain fields ever written through the lease;
	 * seen = saved has
	 * been captured; suspect = a store was attempted but its readback did
	 * not confirm it - the surviving value may be ours, partially ours or
	 * foreign, so it is retained until a re-read proves ownership. */
	uint32_t saved_etc,saved_pmu,saved_phyclk,saved_phypwr,saved_phy1con;
	uint32_t saved_rstcon,saved_insn;
	uint32_t wrt_etc,wrt_pmu,wrt_phyclk,wrt_phypwr,wrt_phy1con;
	uint32_t wrt_rstcon,wrt_insn;
	/* prior = value read immediately before each attempted store, so a
	 * dropped/partial store can still be told apart from a foreign
	 * change: a suspect field is provably ours only while it reads back
	 * prior (nothing landed) or wrt (fully landed). */
	uint32_t prior_etc,prior_pmu,prior_phyclk,prior_phypwr;
	uint32_t prior_phy1con,prior_rstcon,prior_insn;
	unsigned modified,tracked,seen,suspect;
	uint64_t last_ns,deadline_ns;
	uint32_t caplength,capversion,hcs_params,hcc_params,usbcmd,usbsts;
	unsigned clock_held,phy_held;
	/* Teardown phase: after every shared/EHCI field has been restored to
	 * its saved value the hardware is quiesced (drained=1).  Remaining
	 * close work is pure resource handback - lease release, then the
	 * clocks - and a drained retry must never re-run HC/PHY qualification
	 * on the powered-down domain. */
	unsigned drained;
	/* Borrowed children (EHCI schedule owner etc.) - a live child keeps
	 * every host resource pinned: close() refuses while children>0. */
	void *child_ids[I9100_HSIC_CHILD_MAX];
	unsigned children;
};

struct i9100_hsic_host_status {
	unsigned initialized,enabled,configured,closing,fault,closed,state;
	unsigned generation;
	unsigned clock_held,phy_held,lease_active,lease_generation;
	int error,cleanup_error;
	uint32_t caplength,capversion,hcs_params,hcc_params,usbcmd,usbsts;
};

int i9100_hsic_host_init(struct i9100_hsic_host *h,int enabled,
	const struct i9100_hsic_host_io *io,int verified);
int i9100_hsic_host_enable(struct i9100_hsic_host *h);
int i9100_hsic_host_status(const struct i9100_hsic_host *h,struct i9100_hsic_host_status *out);
int i9100_hsic_host_close(struct i9100_hsic_host *h);
/* Child borrow API for the EHCI schedule owner (i9100_ehci_host): the
 * child borrows the already-enabled host's clock/EHCI window.  Every
 * access passes through the live usbhost qualification (clock_held &&
 * clock_check()==0 per access) and close() refuses while a child is
 * registered.  child_open requires an enabled, non-closing host. */
int i9100_hsic_host_child_open(struct i9100_hsic_host *h,void *id);
int i9100_hsic_host_child_close(struct i9100_hsic_host *h,void *id);
int i9100_hsic_host_child_read(struct i9100_hsic_host *h,void *id,
	unsigned off,uint32_t *out);
int i9100_hsic_host_child_write(struct i9100_hsic_host *h,void *id,
	unsigned off,uint32_t v);
#ifdef __cplusplus
}
#endif
#endif
