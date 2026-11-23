/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_EHCI_HOST_NATIVE_H
#define I9100_EHCI_HOST_NATIVE_H
#include "i9100_ehci_host.h"
#include "i9100_hsic_host_native.h"
#include "i9100_peripheral_native.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct i9100_ehci_host_native i9100_ehci_host_native;
/* EHCI schedule owner adapter.  Borrows an already-open HSIC host
 * native (child registration on its core object - the host refuses
 * close while we live), owns a single 4KiB descriptor pool plus one
 * 4KiB data page per transfer slot, all through the real
 * i9100_dma_native allocator + guard.  Default OFF, opt-in only, no
 * self-registration, no IRQ arming, polled completion.
 * The engine_idle callback handed to every buffer is a lock-free
 * proof (schedule-halted + no linked QH / slot unlinked) - it is
 * invoked under the guard's lock and must never take the core lock. */
int i9100_ehci_host_native_open(int enabled,i9100_peripheral_native *parent,
	i9100_hsic_host_native *hsic,int verified,
	i9100_ehci_host_native **out);
int i9100_ehci_host_native_enable(i9100_ehci_host_native *);
/* CPU view of a slot's data page for payload staging/readback; NULL
 * while the buffer is device-owned. */
uint8_t *i9100_ehci_host_native_data(i9100_ehci_host_native *,
	unsigned slot,uint32_t *phys);
/* Data-stage payload area bound to a live reservation receipt
 * (see i9100_ehci_payload). */
uint8_t *i9100_ehci_host_native_payload(i9100_ehci_host_native *,
	uint64_t token,unsigned *max);
int i9100_ehci_host_native_next_free(i9100_ehci_host_native *);
/* Atomic reserve + receipt; fetch an existing reservation's receipt
 * with native_receipt. */
int i9100_ehci_host_native_reserve(i9100_ehci_host_native *,uint64_t *);
int i9100_ehci_host_native_receipt(i9100_ehci_host_native *,
	unsigned slot,uint64_t *);
int i9100_ehci_host_native_control(i9100_ehci_host_native *,
	unsigned dev,unsigned ep,unsigned mps,const uint8_t setup8[8],
	unsigned data_is_in,unsigned data_len,unsigned timeout_us);
/* Identity-bound submit on a caller-pinned reservation receipt
 * (see i9100_ehci_control_on): required whenever two or more
 * reservations could be outstanding. */
int i9100_ehci_host_native_control_on(i9100_ehci_host_native *,
	uint64_t token,unsigned dev,unsigned ep,unsigned mps,
	const uint8_t setup8[8],unsigned data_is_in,unsigned data_len,
	unsigned timeout_us);
/* Credentialed release of a reservation by its live receipt. */
int i9100_ehci_host_native_cancel_on(i9100_ehci_host_native *,
	uint64_t token);
int i9100_ehci_host_native_poll(i9100_ehci_host_native *);
int i9100_ehci_host_native_cancel(i9100_ehci_host_native *,unsigned slot);
int i9100_ehci_host_native_xfer(i9100_ehci_host_native *,unsigned slot,
	struct i9100_ehci_xsw *);
/* Protected collect (see i9100_ehci_collect): verdict + payload
 * copied inside the receipt's lock, then the slot reaps. */
int i9100_ehci_host_native_collect(i9100_ehci_host_native *,
	uint64_t token,struct i9100_ehci_xsw *verdict,
	uint8_t *dst,unsigned dstcap,unsigned *dstlen);
/* Controller-consumer hold passthrough (see
 * i9100_ehci_consumer_acquire/release). */
int i9100_ehci_host_native_consumer_acquire(i9100_ehci_host_native *);
int i9100_ehci_host_native_consumer_release(i9100_ehci_host_native *);
/* Borrowed core for in-process consumers (enumeration): the pointer
 * is stable for the object's lifetime; every call still runs the
 * core's own lock + lifecycle gates.  NULL when the object is dead.
 * DIAGNOSTIC ONLY - it is never a lifetime guarantee: consumers must
 * first take a real borrow (or hold the lifecycle lock) so a
 * concurrent close() reports BUSY instead of freeing the object. */
struct i9100_ehci_host *i9100_ehci_host_native_core(
	i9100_ehci_host_native *);
int i9100_ehci_host_native_borrow(i9100_ehci_host_native *);
void i9100_ehci_host_native_unborrow(i9100_ehci_host_native *);
int i9100_ehci_host_native_port(i9100_ehci_host_native *,unsigned port,
	uint32_t *);
int i9100_ehci_host_native_port_reset(i9100_ehci_host_native *,unsigned port);
unsigned i9100_ehci_host_native_port_reset_debt(i9100_ehci_host_native *,
	unsigned port);
int i9100_ehci_host_native_port_reset_settle(i9100_ehci_host_native *,
	unsigned port,unsigned budget_us);
/* Bounded variant: the whole reset (pulse + PE wait) must fit inside
 * `budget_us` of real monotonic time; frozen clocks, stuck PE and an
 * exhausted budget are bounded TIMEOUTs. */
int i9100_ehci_host_native_port_reset_budget(i9100_ehci_host_native *,
	unsigned port,unsigned budget_us);
int i9100_ehci_host_native_status(i9100_ehci_host_native *,
	struct i9100_ehci_status *);
/* Generic bulk endpoint passthroughs - same contracts as the C
 * entries (see i9100_ehci_host.h): opaque endpoint handles,
 * credentialed submits, owner-verified close, real CLEAR_FEATURE
 * recovery. */
int i9100_ehci_host_native_ep_open(i9100_ehci_host_native *,
	uint64_t dev_key,unsigned dev_gen,unsigned dev,unsigned ep,
	unsigned dir,unsigned mps,uintptr_t owner,uint64_t *handle);
int i9100_ehci_host_native_ep_status(i9100_ehci_host_native *,
	uint64_t handle,struct i9100_ehci_ep_status *out);
int i9100_ehci_host_native_ep_invalidate(i9100_ehci_host_native *,
	uint64_t dev_key);
int i9100_ehci_host_native_ep_close(i9100_ehci_host_native *,
	uint64_t handle,uintptr_t owner);
int i9100_ehci_host_native_bulk_on(i9100_ehci_host_native *,
	uint64_t receipt,uint64_t ep_handle,unsigned data_len,
	unsigned flags,unsigned timeout_us);
int i9100_ehci_host_native_ep_clear_halt(i9100_ehci_host_native *,
	uint64_t receipt,uint64_t ep_handle,unsigned timeout_us);
int i9100_ehci_host_native_close(i9100_ehci_host_native **);
#ifdef __cplusplus
}
#endif
#endif
