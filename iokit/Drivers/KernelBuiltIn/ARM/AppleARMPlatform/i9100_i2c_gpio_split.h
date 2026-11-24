/* SPDX-License-Identifier: BSD-2-Clause
 * Split-bank open-drain I2C bitbang on the GPIO broker. Default OFF:
 * init() validates arguments only and performs no MMIO; explicit
 * open() claims the pin lease(s). Same-bank wiring uses one merged
 * lease; cross-bank wiring takes two leases in ascending bank order.
 * Reuses i9100_i2c_timing/i9100_i2c_message and the i2c/gpio error
 * enums unchanged - no public broker or board-profile changes.
 * Every pointer argument must be naturally aligned for its declared
 * type (checked by pure address arithmetic before any typed read; uint8
 * payloads carry no alignment duty). A NULL io/timing cookie requires
 * its extent to be exactly 0/0; a non-NULL cookie must name a real
 * void*-aligned parent object inside the declared extent.
 * Serial-caller contract: a caller thread serializes all entry points;
 * callbacks are reentrancy-guarded by the busy flag set before the
 * first external callback and cleared by a plain write on exit. The
 * guard reports reentry; it does not claim detection of UAF across
 * unsynchronized owners. */
#ifndef I9100_I2C_GPIO_SPLIT_H
#define I9100_I2C_GPIO_SPLIT_H
#include "i9100_gpio_broker.h"
#include "i9100_i2c_gpio.h"
#ifdef __cplusplus
extern "C" {
#endif
enum i9100_i2c_split_state {
 I9100_I2C_SPLIT_OFF=0,     /* held==0: after init or a fully cleaned close */
 I9100_I2C_SPLIT_OPEN=1,    /* held==need: all leases held, transfers allowed */
 I9100_I2C_SPLIT_PENDING=2, /* held!=0 with cleanup debt; close only */
 I9100_I2C_SPLIT_FAULT=3    /* transfer-time hard fault; close only */
};
struct i9100_i2c_split_pins {unsigned sda_bank,sda_pin,scl_bank,scl_pin;};
struct i9100_i2c_split_extent {
 uintptr_t broker_base,broker_bytes;     /* covers the whole live broker */
 uintptr_t broker_io_base,broker_io_bytes;/* covers broker->io.cookie's declared parent; 0/0 iff NULL */
 uintptr_t cookie_base,cookie_bytes;     /* covers timing.cookie's declared parent; 0/0 iff NULL */
};
struct i9100_i2c_split_status {
 unsigned state,need,held,busy,valid;
 int error,cleanup_error;
};
struct i9100_i2c_gpio_split {
 struct i9100_gpio_broker *broker;
 struct i9100_gpio_lease lease[2]; /* [0]=lower bank, [1]=higher bank */
 struct i9100_i2c_timing timing;
 struct i9100_i2c_split_extent extent;
 unsigned sda_bank,sda_pin,scl_bank,scl_pin;
 unsigned sda_lease,scl_lease;     /* lease index per line */
 unsigned lbank[2],lmask[2];       /* ascending-bank claim plan */
 unsigned need,held,state,busy,valid;
 unsigned sda_dead,scl_dead;       /* pin lost owner: no new MMIO on that line */
 int error,cleanup_error;          /* first business error vs last cleanup receipt */
 uint64_t started,last_now;
};
int i9100_i2c_split_init(struct i9100_i2c_gpio_split *,struct i9100_gpio_broker *,
                         const struct i9100_i2c_split_pins *,const struct i9100_i2c_timing *,
                         const struct i9100_i2c_split_extent *);
int i9100_i2c_split_open(struct i9100_i2c_gpio_split *);
int i9100_i2c_split_transfer(struct i9100_i2c_gpio_split *,const struct i9100_i2c_message *,
                             unsigned,unsigned *);
int i9100_i2c_split_recover(struct i9100_i2c_gpio_split *); /* explicit <=9-clock recovery */
int i9100_i2c_split_close(struct i9100_i2c_gpio_split *);   /* idempotent; HIGH_Z only */
int i9100_i2c_split_destroy(struct i9100_i2c_gpio_split *);
int i9100_i2c_split_status(struct i9100_i2c_gpio_split *,struct i9100_i2c_split_status *);
#ifdef __cplusplus
}
#endif
#endif
