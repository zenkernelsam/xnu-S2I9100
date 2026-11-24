/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef I9100_GPIO_VIEW_NATIVE_H
#define I9100_GPIO_VIEW_NATIVE_H
#include "i9100_gpio_broker.h"
#ifdef __cplusplus
extern "C" {
#endif
struct i9100_native_parent_hold;
struct i9100_peripheral_native;
/* Passive read-only GPIO broker view exported from a live native parent
 * hold. The view adds NO reference: the caller's existing parent hold pins
 * the private context (children>0 so destroy reports BUSY) and must stay
 * owned until every borrower (split/bridge/poll) is closed and destroyed
 * and no callback can still run; the fixed shutdown order is
 * poll_stop->bus_close->split_destroy->poll_destroy->no-callback->hold_put.
 * The view is dead after hold_put; it carries no generation and cannot
 * detect a forged owned field, UAF, or ABA - that stays the caller's
 * serialized duty. A view is not a GPIO claim, owner, or device
 * registration: reserved banks (GPK2 0x7f, GPX0.18, SD) stay unchanged.
 * Extents name the caller-declared parents consumers must verify:
 * broker covers the whole live broker object; broker_io and cookie both
 * cover the whole private native context because broker->io.cookie and the
 * exported timing cookie are that same context. Timing numbers
 * (half_us/poll_bound/stretch_ns/transfer_ns) stay caller-supplied and
 * bounded; delay_us rejects >100000us or IRQ-off and now_ns may legally
 * return 0. Export performs zero GPIO/MMIO/allocation/provider callbacks;
 * the only runtime query is the interrupt-enable thread gate plus atomic
 * children liveness. */
struct i9100_gpio_view {
 struct i9100_gpio_broker *broker;
 uintptr_t broker_base;  uint32_t broker_bytes;
 uintptr_t broker_io_base; uint32_t broker_io_bytes;
 uintptr_t cookie_base;  uint32_t cookie_bytes;
 void *cookie;
 uint64_t (*now_ns)(void *);
 int (*delay_us)(void *,uint32_t);
};
/* Export from a live hold. Zero on success fills every field. Any
 * invalid input returns I9100_GPIO_ARGUMENT leaving out bytes unchanged;
 * a structurally valid hold whose context reports no live children
 * returns I9100_GPIO_OWNER. The hold is not consumed. */
int i9100_gpio_view_native_export(const struct i9100_native_parent_hold *,
                                  struct i9100_gpio_view *);
/* Pure span preflight against the real private parent domain: only this
 * TU knows sizeof(i9100_peripheral_native), so callers that must prove
 * an output/config span lies completely outside the parent object BEFORE
 * taking a hold or allocating can ask here. The parent pointer itself is
 * verified (non-NULL, naturally aligned, non-wrapping exclusive end);
 * the arg span must be non-NULL, non-empty, non-wrapping and must not
 * intersect the parent domain by even one byte. Zero allocation, hold,
 * MMIO, callback and output writes - the only runtime query is the
 * interrupt-enable thread gate. The caller keeps the serialized
 * live-parent duty; this cannot detect a forged pointer or UAF. */
int i9100_peripheral_native_span_check(struct i9100_peripheral_native *,
                                       const void *,uint32_t);
#ifdef __cplusplus
}
#endif
#endif
