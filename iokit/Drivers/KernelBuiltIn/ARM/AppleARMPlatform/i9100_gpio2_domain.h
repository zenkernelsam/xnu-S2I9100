/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_GPIO2_DOMAIN_H
#define I9100_GPIO2_DOMAIN_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Default-OFF shared write-window foundation for the GT-I9100 GPIO2
 * block banks GPK2 (offset 0x80) and GPK3 (offset 0xa0), CON/DAT/PUD/DRV
 * only. This module is a pure field primitive plus a fixed topology
 * evaluation: it does NOT map hardware, register an IOService, own a
 * timer or IRQ, relax any bank reserved_mask, or claim that production
 * writers (IOS7I9100SDMMC start, broker SDIO3 claim, sleep paths) are
 * inside any shared lock - every writer that has not explicitly opted
 * into the caller-provided lock remains outside the domain and
 * production coverage stays UNKNOWN.
 *
 * Ownership model: the caller supplies ONE io {cookie, thread_ok,
 * lock, unlock, read32, write32}. thread_ok is a pure context gate
 * (nonzero = IRQ-off/ISR/wrong thread) that must run BEFORE the lock;
 * lock/unlock is the COMMON serialization the adapter pair shares (two
 * different virtual mappings of the same physical bank must still
 * funnel into one lock for mutual exclusion; this module cannot verify
 * that, only serialize through what it is given). The caller also
 * declares the callback-parent extent [cookie_parent, +len) that
 * completely covers io->cookie's target domain (an opaque lock pointer
 * may live inside it; the module never guesses opaque sizes). A NULL
 * cookie requires parent 0/0. Each field window is a single bounded
 * trylock: latest read -> masked write -> owned-field readback ->
 * unlock, or zero MMIO on failure, and the busy window spans every
 * callback INCLUDING unlock - no module entry may run a second
 * callback or mutate/shutdown the object until the window closes.
 * Caller serialization is single-threaded by contract; in_window is a
 * reentry flag, not a cross-thread synchronization primitive.
 * A lease/mask here represents only this module's actual owned window
 * fields from the fixed contract below; it never proves a legacy
 * writer is inside the domain.
 *
 * Fixed GT-I9100 (non U1_NA_SPR/U1_NA_USCC) writer contract, width4
 * non-INTERNAL-CD: SD2 setup on GPK2 pins {0,1,3,4,5,6}, SDIO3 on GPK3
 * pins {0,1,3,4,5,6}, ALS i2c11 bitbang on pin 2 of either bank. Pin 7
 * (bank reserved bit) and width8 neighbor-bank writes are never in any
 * contract. */
enum i9100_gdom_error { I9100_GDOM_OK=0,I9100_GDOM_ARGUMENT=-610,
 I9100_GDOM_DISABLED=-611,I9100_GDOM_BUSY=-612,I9100_GDOM_IO=-613,
 I9100_GDOM_STATE=-614,I9100_GDOM_UNKNOWN=-615 };
enum i9100_gdom_bank { I9100_GDOM_BANK_GPK2=0,I9100_GDOM_BANK_GPK3=1,
 I9100_GDOM_BANK_COUNT=2 };
enum i9100_gdom_writer { I9100_GDOM_W_SD2_SETUP=0,
 I9100_GDOM_W_SDIO3_SETUP=1,I9100_GDOM_W_ALS_PIN2=2,
 I9100_GDOM_W_COUNT=3 };
enum i9100_gdom_profile { I9100_GDOM_PROFILE_GT_I9100=0,
 I9100_GDOM_PROFILE_INTERNAL_CD=1,I9100_GDOM_PROFILE_U1_NA=2,
 I9100_GDOM_PROFILE_WIDTH8=3 };
enum i9100_gdom_verdict { I9100_GDOM_V_COMPATIBLE=0,
 I9100_GDOM_V_NEEDS_SERIALIZATION=1,I9100_GDOM_V_UNKNOWN=2 };
#define I9100_GDOM_BANK_BASE(bank) ((bank)?0xa0U:0x80U)
#define I9100_GDOM_BANK_SPAN 0x10U
#define I9100_GDOM_EXTENT_BASE 0x80U
#define I9100_GDOM_EXTENT_END 0xb0U
struct i9100_gdom_io {
 void *cookie;
 int (*thread_ok)(void *); /* pure context gate: 0 usable, nonzero
                            * IRQ-off/ISR/wrong-thread - no MMIO */
 int (*lock)(void *); /* one bounded trylock: 0 acquired, nonzero busy */
 void (*unlock)(void *);
 uint32_t (*read32)(void *,unsigned offset);
 void (*write32)(void *,unsigned offset,uint32_t value);
};
struct i9100_gdom_eval {
 uint32_t masks[4];      /* writer's owned field masks on the bank    */
 uint32_t peer_masks[4]; /* union of the other registered writers     */
 unsigned verdict;       /* enum i9100_gdom_verdict                   */
 unsigned peer_external; /* nonzero: peer writers are not proven to be
                          * inside this module's lock domain - field
                          * topology only, production coverage UNKNOWN */
};
struct i9100_gdom_receipt {
 unsigned offset;
 uint32_t mask,value,prior,read_back;
 int result;
 unsigned write_issued,terminal;
};
struct i9100_gpio2_domain {
 struct i9100_gdom_io io;
 const struct i9100_gdom_io *io_desc;
 void *parent;unsigned parent_len;
 unsigned extent_base,extent_len;
 unsigned enabled,in_window,faulted,ops,participant,self;
 struct i9100_gdom_receipt last;
};
struct i9100_gdom_status {
 unsigned enabled,in_window,faulted,ops,participant;
 struct i9100_gdom_receipt last;
};
/* Pure topology/field evaluation. Only PROFILE_GT_I9100 resolves the
 * real contract; INTERNAL_CD moves pin 2 into the host mask and yields
 * NEEDS_SERIALIZATION where it overlaps another registered writer;
 * U1_NA and WIDTH8 are not this board and return UNKNOWN. A writer/bank
 * pair with no registered fields (SD2 on GPK3, unknown writer ids) is
 * UNKNOWN. verdict==COMPATIBLE means field masks are disjoint from the
 * registered peers on the same bank - it is NOT an authorization to
 * issue a production claim or bypass any reserved_mask; peer_external
 * always reports the peers are outside this module's lock domain.
 * out must satisfy its own type align/end span check. */
int i9100_gdom_eval(unsigned profile,unsigned bank,unsigned writer,
                    struct i9100_gdom_eval *out);
/* Pure validation only; performs no io callbacks and leaves d/io
 * bytes untouched on rejection. Every pointer is checked for its real
 * type alignment and exclusive-end wrap BEFORE any dereference: d must
 * be domain-aligned and caller-zeroed (self==0; an initialized object
 * cannot be re-inited), io must be a real aligned descriptor that does
 * NOT overlap d, the declared parent extent must be naturally
 * pointer-aligned, at least sizeof(void*) long, and must not intersect
 * d or io either - a cookie parent or io descriptor inside the domain
 * object is an alias and is rejected. io->cookie is checked as a real
 * pointer-sized word first: it must be naturally pointer-aligned and
 * its own exclusive end must not wrap; only then is it required to lie
 * fully inside the validated parent (containment by difference, never
 * by adding a possibly wrapping cookie end; NULL cookie requires
 * 0/0). extent must be
 * exactly one whole bank window {0x80,0x10} / {0xa0,0x10} or the pair
 * {0x80,0x30}; partial-bank or hole-spanning extents are rejected. */
int i9100_gpio2_domain_init(struct i9100_gpio2_domain *d,
                            const struct i9100_gdom_io *io,
                            void *cookie_parent,unsigned cookie_parent_len,
                            unsigned extent_base,unsigned extent_len,
                            unsigned participant);
/* enable(1) requires initialized, not faulted; enable(0) requires no
 * window in flight. BUSY while any callback is in flight; no io
 * callbacks are issued by either direction. */
int i9100_gpio2_domain_enable(struct i9100_gpio2_domain *d,unsigned on);
/* One owned field window. offset must be 4-aligned, inside the caller
 * extent and inside one of the two bank spans; mask must be nonzero and
 * a subset of the writer's fixed owned mask for that bank word
 * (mask outside the contract - including pin 7 or a width8 neighbor
 * field - is UNKNOWN); value must have no bits outside mask. out, when
 * non-NULL, must satisfy the real receipt align/end span and must not
 * intersect d, the io descriptor or the declared parent extent - all
 * checked before the phase gates and before any callback. The window
 * runs thread_ok then a single trylock then read->masked
 * write->owned-field readback->unlock while in_window stays set for
 * the whole callback sequence; a re-entered entry returns BUSY without
 * a second callback. Lock failure returns BUSY with zero MMIO; a
 * readback mismatch records write_issued and latches the terminal
 * fault (no fake rollback or retry) - further windows return STATE
 * until an explicit disabled reset. The caller-visible receipt and the
 * internal copy are written only after unlock has returned. */
int i9100_gpio2_domain_field(struct i9100_gpio2_domain *d,unsigned writer,
                             unsigned offset,uint32_t mask,uint32_t value,
                             struct i9100_gdom_receipt *out);
/* Explicit re-init of a latched fault: requires disabled and no window
 * in flight; clears faulted and the recorded last receipt only. */
int i9100_gpio2_domain_reset(struct i9100_gpio2_domain *d);
/* Bounded close: requires no window in flight (else BUSY - a callback
 * that re-enters cannot tear the object down); zeroes the whole object
 * so it can be re-inited. Returns with no writes in flight by contract
 * - the io pointer is dropped, not called. */
int i9100_gpio2_domain_shutdown(struct i9100_gpio2_domain *d);
/* Write-free snapshot: allowed while a window is in flight; out must
 * satisfy its real align/end span and not intersect d, io or the
 * declared parent extent; a local snapshot is copied out last. */
int i9100_gpio2_domain_status(const struct i9100_gpio2_domain *d,
                              struct i9100_gdom_status *out);
#ifdef __cplusplus
}
#endif
#endif
